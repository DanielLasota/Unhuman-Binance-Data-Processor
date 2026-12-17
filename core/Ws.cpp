#include "core/Ws.hpp"
#include "core/FlightRecorder.hpp"
#include "utils/Runtime.hpp"
#include "utils/TimeUtils.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <winsock2.h>
#elif defined(__linux__)
#include "core/TcpDiagnostics.hpp"
#include <openssl/ssl.h>
#include <system_error>
#endif


namespace {
std::string pendingFrame(std::string_view input) {
    if (input.empty())
        return " pendingFrame=none";
    const auto first = static_cast<unsigned char>(input.front());
    auto details = std::format(" frameOpcode={} frameFin={}", first & 15, (first & 128) != 0);
    if (input.size() < 2)
        return details + " frameHeaderComplete=false";
    const auto second = static_cast<unsigned char>(input[1]);
    std::uint64_t length = second & 127;
    const std::size_t header = length == 126 ? 4 : length == 127 ? 10 : 2;
    if ((first & 112) || (second & 128))
        return details + " frameHeaderInvalid=true";
    if (input.size() < header)
        return details + " frameHeaderComplete=false";
    if (header != 2) {
        length = 0;
        for (std::size_t i = 2; i < header; ++i)
            length = length * 256 + static_cast<unsigned char>(input[i]);
    }
    const auto received = std::min<std::uint64_t>(length, input.size() - header);
    return details +
        std::format(
               " frameHeaderComplete=true frameHeaderBytes={} frameExpectedPayloadBytes={}"
               " frameReceivedPayloadBytes={} frameMissingPayloadBytes={}",
               header,
               length,
               received,
               length - received
        );
}

std::string lower(std::string_view value) {
    std::string result(value);
    std::ranges::transform(result, result.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return result;
}
std::string_view trim(std::string_view value) {
    auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}
bool containsToken(std::string_view value, std::string_view expected) {
    while (!value.empty()) {
        auto comma = value.find(',');
        if (lower(trim(value.substr(0, comma))) == expected)
            return true;
        if (comma == std::string_view::npos)
            return false;
        value.remove_prefix(comma + 1);
    }
    return false;
}
}

Ws::Ws(const std::string &url, const std::string &caFile, int connectTimeoutSeconds, std::string context):
    context(std::move(context)),
    deadline(std::chrono::steady_clock::now() + std::chrono::seconds(connectTimeoutSeconds)) {
    initializeNetwork();
    std::string transportUrl = url;
    if (url.starts_with("wss://"))
        transportUrl.replace(0, 3, "https");
    else if (url.starts_with("ws://"))
        transportUrl.replace(0, 2, "http");
    else
        throw std::invalid_argument("WebSocket URL must use ws or wss");
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    if (!parsed || curl_url_set(parsed.get(), CURLUPART_URL, transportUrl.c_str(), 0) != CURLUE_OK)
        throw std::invalid_argument("Invalid WebSocket URL");
    auto part = [&](CURLUPart field) {
        char *value = nullptr;
        auto result = curl_url_get(parsed.get(), field, &value, 0);
        if (result != CURLUE_OK)
            return std::string{};
        std::string text(value);
        curl_free(value);
        return text;
    };
    auto host = part(CURLUPART_HOST);
    if (url.starts_with("ws://") && host != "127.0.0.1" && host != "localhost" && host != "[::1]")
        throw std::invalid_argument("Plaintext WebSocket is limited to loopback fixtures");
    auto port = part(CURLUPART_PORT);
    auto path = part(CURLUPART_PATH);
    auto query = part(CURLUPART_QUERY);
    if (!query.empty())
        path += '?' + query;
    if (!port.empty())
        host += ':' + port;
    std::array<char, 16> nonce;
    secureRandom(nonce.data(), nonce.size());
    auto key = base64({nonce.data(), nonce.size()});
    expectedAccept = websocketAccept(key);
    request = "GET " + path + " HTTP/1.1\r\nHost: " + host +
        "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
        "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    output.reserve(65536);
    handle = curl_easy_init();
    multi = curl_multi_init();
    if (!handle || !multi) {
        if (handle)
            curl_easy_cleanup(handle);
        if (multi)
            curl_multi_cleanup(multi);
        throw std::bad_alloc();
    }
    configureHttp(handle, transportUrl, caFile, connectTimeoutSeconds);
    auto setup = curl_easy_setopt(handle, CURLOPT_CONNECT_ONLY, 1L);
    if (setup == CURLE_OK)
        setup = curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, errorBuffer);
    if (setup != CURLE_OK) {
        curl_multi_cleanup(multi);
        curl_easy_cleanup(handle);
        throw std::runtime_error(
            std::format(
                "Cannot configure WebSocket transport curlCode={} curlError={}",
                static_cast<int>(setup),
                quotedNetworkDetail(curl_easy_strerror(setup))
            )
        );
    }
#ifdef _WIN32
    setup = curl_easy_setopt(
        handle,
        CURLOPT_SOCKOPTFUNCTION,
        +[](void *, curl_socket_t socket, curlsocktype) -> int {
            const int receiveBytes = 2 * 1024 * 1024;
            return setsockopt(
                       socket,
                       SOL_SOCKET,
                       SO_RCVBUF,
                       reinterpret_cast<const char *>(&receiveBytes),
                       sizeof(receiveBytes)
                   ) == 0
                ? CURL_SOCKOPT_OK
                : CURL_SOCKOPT_ERROR;
        }
    );
    if (setup != CURLE_OK) {
        curl_multi_cleanup(multi);
        curl_easy_cleanup(handle);
        throw std::runtime_error(
            std::format(
                "Cannot configure WebSocket receive buffer curlCode={} curlError={}",
                static_cast<int>(setup),
                quotedNetworkDetail(curl_easy_strerror(setup))
            )
        );
    }
#elif defined(__linux__)
    receiveTimestamp.recording = FlightRecorder::active();
    setup = curl_easy_setopt(handle, CURLOPT_SSL_CTX_DATA, &tlsEvents);
    if (setup == CURLE_OK)
        setup = curl_easy_setopt(
            handle,
            CURLOPT_SSL_CTX_FUNCTION,
            +[](CURL *, void *context, void *data) -> CURLcode {
                auto *tls = static_cast<SSL_CTX *>(context);
                SSL_CTX_set_read_ahead(tls, 0);
                static const int index = SSL_CTX_get_ex_new_index(0, nullptr, nullptr, nullptr, nullptr);
                if (index >= 0 && !SSL_CTX_get_info_callback(tls) && SSL_CTX_set_ex_data(tls, index, data) == 1) {
                    static_cast<TlsEvents *>(data)->enabled = true;
                    SSL_CTX_set_info_callback(
                        tls,
                        +[](const SSL *ssl, int where, int value) {
                            if (!(where & SSL_CB_ALERT))
                                return;
                            auto *events = static_cast<TlsEvents *>(SSL_CTX_get_ex_data(SSL_get_SSL_CTX(ssl), index));
                            if (!events)
                                return;
                            if (where & SSL_CB_READ) {
                                events->incoming = value;
                                events->incomingNs = epochNs();
                            } else {
                                events->outgoing = value;
                                events->outgoingNs = epochNs();
                            }
                        }
                    );
                }
                return SSL_CTX_get_read_ahead(tls) == 0 ? CURLE_OK : CURLE_SSL_CONNECT_ERROR;
            }
        );
    if (setup == CURLE_OK)
        setup = curl_easy_setopt(handle, CURLOPT_SOCKOPTDATA, &receiveTimestamp);
    if (setup == CURLE_OK)
        setup = curl_easy_setopt(handle, CURLOPT_SOCKOPTFUNCTION, enableWsTimestamp);
    if (setup != CURLE_OK) {
        curl_multi_cleanup(multi);
        curl_easy_cleanup(handle);
        throw WsTimestampError(
            std::format(
                "Cannot configure WebSocket SO_TIMESTAMPNS_NEW or TLS read-ahead curlCode={} curlError={}",
                static_cast<int>(setup),
                quotedNetworkDetail(curl_easy_strerror(setup))
            )
        );
    }
#endif
    const auto added = curl_multi_add_handle(multi, handle);
    if (added != CURLM_OK) {
        curl_multi_cleanup(multi);
        curl_easy_cleanup(handle);
        throw std::runtime_error(
            std::format(
                "operation=curl_multi_add_handle curlMultiCode={} curlMultiError={}",
                static_cast<int>(added),
                quotedNetworkDetail(curl_multi_strerror(added))
            )
        );
    }
}

Ws::~Ws() {
    if (multi && handle)
        curl_multi_remove_handle(multi, handle);
    if (handle)
        curl_easy_cleanup(handle);
    if (multi)
        curl_multi_cleanup(multi);
}

std::string Ws::transportFailure(std::string_view operation, CURLcode result) const {
    auto details = curlFailure(handle, operation, result);
    if (errorBuffer[0])
        details += std::format(" curlDetail={}", quotedNetworkDetail(std::string_view(errorBuffer)));
    return details;
}

std::string Ws::connectionDetails() const {
    char *local = nullptr;
    char *remote = nullptr;
    long localPort = 0;
    long remotePort = 0;
    curl_easy_getinfo(handle, CURLINFO_LOCAL_IP, &local);
    curl_easy_getinfo(handle, CURLINFO_PRIMARY_IP, &remote);
    curl_easy_getinfo(handle, CURLINFO_LOCAL_PORT, &localPort);
    curl_easy_getinfo(handle, CURLINFO_PRIMARY_PORT, &remotePort);
    auto result = std::format(
        " localIp={} localPort={} remoteIp={} remotePort={}",
        local && *local ? local : "unknown",
        localPort,
        remote && *remote ? remote : "unknown",
        remotePort
    );
#ifdef __linux__
    result += TcpDiagnostics::identity(handle);
    curl_tlssessioninfo *session = nullptr;
    if (state == State::Open && curl_easy_getinfo(handle, CURLINFO_TLS_SSL_PTR, &session) == CURLE_OK && session &&
        session->backend == CURLSSLBACKEND_OPENSSL && session->internals) {
        auto *ssl = static_cast<SSL *>(session->internals);
        result += std::format(" tlsVersion={} cipher={}", SSL_get_version(ssl), SSL_get_cipher_name(ssl));
    }
#endif
    return result;
}

std::string Ws::diagnostics() const {
    constexpr std::array names{"Connecting", "Handshake", "Open", "Closing", "Closed"};
    auto details = std::format(
        "state={} inputSize={} inputCapacity={} fragmentsSize={} fragmentsCapacity={} "
        "outputSize={} outputCapacity={} outputOffset={}",
        names[static_cast<std::size_t>(state)],
        input.size(),
        input.capacity(),
        fragments.size(),
        fragments.capacity(),
        output.size(),
        output.capacity(),
        outputOffset
    );
    details += established.empty() ? connectionDetails() : established;
    details += std::format(
        " ageMs={} lastPlaintextRxNs={} lastMessageRxNs={} lastPingRxNs={} pongQueuedNs={} pongSentNs={}"
        " pongPending={} lastOpcode={} fragmentedOpcode={} peerCloseCode={} localCloseRequested={}",
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count(),
        lastPlaintextNs,
        lastMessageNs,
        lastPingNs,
        pongQueuedNs,
        pongSentNs,
        pongEnd != 0,
        lastOpcode,
        fragmentedOpcode,
        peerCloseCode,
        localCloseRequested
    );
#ifdef __linux__
    details += std::format(
        " lastTcpRxNs={} tlsTracing={} tlsRxAlert={} tlsRxAlertNs={} tlsTxAlert={} tlsTxAlertNs={}",
        receiveTimestamp.ns,
        tlsEvents.enabled,
        tlsEvents.incoming,
        tlsEvents.incomingNs,
        tlsEvents.outgoing,
        tlsEvents.outgoingNs
    );
    details += TcpDiagnostics::snapshot(handle);
#endif
    if (state == State::Open && peerCloseCode < 0)
        details += pendingFrame(input);
    return details;
}

void Ws::validateUpgrade(std::string_view response, std::string_view expectedAccept) {
    auto first = response.find("\r\n");
    if (first == std::string_view::npos ||
        (!response.substr(0, first).starts_with("HTTP/1.1 101 ") && response.substr(0, first) != "HTTP/1.1 101"))
        throw std::runtime_error("WebSocket upgrade rejected");
    std::map<std::string, std::string> headers;
    response.remove_prefix(first + 2);
    while (!response.empty() && !response.starts_with("\r\n")) {
        auto end = response.find("\r\n");
        auto line = response.substr(0, end);
        auto colon = line.find(':');
        if (end == std::string_view::npos || colon == std::string_view::npos)
            throw std::runtime_error("Malformed WebSocket upgrade");
        auto key = lower(trim(line.substr(0, colon)));
        if (!headers.emplace(key, trim(line.substr(colon + 1))).second)
            throw std::runtime_error("Duplicate WebSocket upgrade header");
        response.remove_prefix(end + 2);
    }
    if (lower(headers["upgrade"]) != "websocket" || !containsToken(headers["connection"], "upgrade") ||
        headers["sec-websocket-accept"] != expectedAccept || headers.contains("sec-websocket-extensions") ||
        headers.contains("sec-websocket-protocol"))
        throw std::runtime_error("Invalid WebSocket upgrade response");
}

#ifdef __linux__
void Ws::checkTimestamp() const {
    if (receiveTimestamp.setupError)
        throw WsTimestampError(
            std::format(
                "Cannot enable WebSocket SO_TIMESTAMPNS_NEW socketError={} systemError={}",
                receiveTimestamp.setupError,
                quotedNetworkDetail(std::generic_category().message(receiveTimestamp.setupError))
            )
        );
    if (receiveTimestamp.missing)
        throw WsTimestampError("Missing or invalid WebSocket SO_TIMESTAMPNS_NEW timestamp");
}
#endif

bool Ws::flushOutput() {
    while (outputOffset < output.size()) {
        std::size_t sent = 0;
        auto result = curl_easy_send(handle, output.data() + outputOffset, output.size() - outputOffset, &sent);
#ifdef __linux__
        checkTimestamp();
#endif
        if (result == CURLE_AGAIN)
            return false;
        if (result != CURLE_OK)
            throw std::runtime_error(transportFailure("curl_easy_send", result));
        if (sent == 0)
            throw std::runtime_error("operation=curl_easy_send curlCode=0 sentBytes=0");
        outputOffset += sent;
        if (pongEnd && outputOffset >= pongEnd) {
            pongSentNs = epochNs();
            pongEnd = 0;
        }
    }
    output.clear();
    outputOffset = 0;
    return true;
}

bool Ws::poll(const MessageHandler &handler) {
    if (state == State::Closed)
        return false;
    if ((state == State::Connecting || state == State::Handshake || state == State::Closing) &&
        std::chrono::steady_clock::now() >= deadline)
        throw std::runtime_error("WebSocket handshake/close timeout");
    if (state == State::Connecting) {
        int running = 0;
        const auto connectResult = curl_multi_perform(multi, &running);
#ifdef __linux__
        checkTimestamp();
#endif
        if (connectResult != CURLM_OK)
            throw std::runtime_error(
                std::format(
                    "operation=curl_multi_perform curlMultiCode={} curlMultiError={}",
                    static_cast<int>(connectResult),
                    quotedNetworkDetail(curl_multi_strerror(connectResult))
                )
            );
        int remaining = 0;
        auto *message = curl_multi_info_read(multi, &remaining);
        if (!message)
            return false;
        if (message->msg != CURLMSG_DONE)
            throw std::runtime_error("Unexpected curl_multi_info_read message");
        if (message->data.result != CURLE_OK)
            throw std::runtime_error(transportFailure("connect", message->data.result));
        errorBuffer[0] = 0;
        try {
            established = connectionDetails();
            FlightRecorder::emit("transport", context, established);
        } catch (...) {
        }
        output = request;
        state = State::Handshake;
    }
    bool flushed = flushOutput();
    if (state == State::Closing && flushed) {
        state = State::Closed;
        return false;
    }
    bool progress = false;
    std::array<char, 32768> bytes;
    for (int drain = 0; drain < 32; ++drain) {
        std::size_t count = 0;
        auto result = curl_easy_recv(handle, bytes.data(), bytes.size(), &count);
#ifdef __linux__
        checkTimestamp();
#endif
        if (result == CURLE_AGAIN)
            break;
        if (result != CURLE_OK)
            throw std::runtime_error(transportFailure("curl_easy_recv", result));
        if (count == 0)
            throw std::runtime_error("operation=curl_easy_recv curlCode=0 EOF");
#ifdef __linux__
        if (receiveTimestamp.recording)
            plaintextNs = epochNs();
        const auto ts = receiveTimestamp.ns;
        if (!ts)
            throw WsTimestampError("No kernel timestamp for WebSocket data");
#else
        const auto ts = epochNs();
#endif
        progress = true;
        lastPlaintextNs = ts;
        input.append(bytes.data(), count);
        if (state == State::Handshake) {
            auto end = input.find("\r\n\r\n");
            if (end == std::string::npos) {
                if (input.size() > 16384)
                    throw std::runtime_error("WebSocket upgrade headers too large");
                continue;
            }
            validateUpgrade(std::string_view(input).substr(0, end + 4), expectedAccept);
            input.erase(0, end + 4);
            state = State::Open;
#ifdef __linux__
            try {
                established = connectionDetails();
            } catch (...) {
            }
#endif
            FlightRecorder::emit("connected", context, established);
            if (!context.empty())
                std::cout << std::format("{} {} Connected state=Open{}\n", getUtcIsoTs(), context, established);
        }
        parseFrames(handler, ts);
        if (state == State::Closing)
            break;
    }
    flushOutput();
    return progress;
}

void Ws::sendFrame(std::uint8_t opcode, std::string_view payload) {
    if (payload.size() > 60000 || output.size() + payload.size() + 14 > 65536)
        throw std::runtime_error(
            std::format(
                "WebSocket output limit exceeded payloadBytes={} payloadLimit=60000 outputLimit=65536",
                payload.size()
            )
        );
    output += static_cast<char>(0x80 | opcode);
    if (payload.size() < 126)
        output += static_cast<char>(0x80 | payload.size());
    else {
        output += static_cast<char>(0x80 | 126);
        output += static_cast<char>((payload.size() >> 8) & 255);
        output += static_cast<char>(payload.size() & 255);
    }
    std::array<unsigned char, 4> mask;
    secureRandom(mask.data(), mask.size());
    output.append(reinterpret_cast<const char *>(mask.data()), mask.size());
    auto start = output.size();
    output.resize(start + payload.size());
    for (std::size_t i = 0; i < payload.size(); ++i)
        output[start + i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i & 3]);
}

void Ws::close() {
    localCloseRequested = true;
    if (state != State::Open) {
        state = State::Closed;
        return;
    }
    sendFrame(8, std::string_view("\x03\xe8", 2));
    state = State::Closing;
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    flushOutput();
}

void Ws::parseFrames(const MessageHandler &handler, std::uint64_t ts) {
    std::size_t offset = 0;
    while (input.size() - offset >= 2) {
        auto *data = reinterpret_cast<const unsigned char *>(input.data() + offset);
        bool fin = (data[0] & 128) != 0;
        auto opcode = static_cast<std::uint8_t>(data[0] & 15);
        if ((data[0] & 112) || (data[1] & 128))
            throw std::runtime_error("Unsupported WebSocket RSV/masked server frame");
        std::uint64_t length = data[1] & 127;
        std::size_t header = 2;
        if (length == 126 || length == 127) {
            header += length == 126 ? 2 : 8;
            if (input.size() - offset < header)
                break;
            auto marker = length;
            length = 0;
            for (std::size_t i = 2; i < header; ++i)
                length = (length << 8) | data[i];
            if ((marker == 126 && length < 126) || (marker == 127 && (length < 65536 || (data[2] & 128))))
                throw std::runtime_error("Noncanonical WebSocket length");
        }
        if (opcode >= 8 && (!fin || length > 125))
            throw std::runtime_error("WebSocket frame exceeds limits");
        if (length > input.size() - offset - header)
            break;
        std::string_view payload(input.data() + offset + header, static_cast<std::size_t>(length));
        offset += header + static_cast<std::size_t>(length);
        lastOpcode = opcode;
        if (opcode == 9) {
            lastPingNs = ts;
            sendFrame(10, payload);
            pongQueuedNs = epochNs();
            pongEnd = output.size();
        } else if (opcode == 10) {
        } else if (opcode == 8) {
            if (length == 1)
                throw std::runtime_error("Invalid WebSocket close payload");
            int code = 0;
            if (length >= 2) {
                code = static_cast<unsigned char>(payload[0]) * 256 + static_cast<unsigned char>(payload[1]);
                if (code < 1000 || code >= 5000 || code == 1004 || code == 1005 || code == 1006 || code == 1015 ||
                    (code >= 1016 && code < 3000))
                    throw std::runtime_error(std::format("Invalid WebSocket closeCode={}", code));
            }
            peerCloseCode = code;
            if (FlightRecorder::active()) {
                try {
                    FlightRecorder::emit(
                        "peerClose",
                        context,
                        std::format(
                            "code={} reason={}",
                            code,
                            quotedNetworkDetail(code ? payload.substr(2) : std::string_view{})
                        )
                    );
                } catch (...) {
                }
            }
            if (!context.empty())
                std::cout << std::format(
                    "{} {} Peer close closeCode={} closeReason={} {}\n",
                    getUtcIsoTs(),
                    context,
                    code ? std::to_string(code) : "none",
                    quotedNetworkDetail(code ? payload.substr(2) : std::string_view{}),
                    diagnostics()
                );
            sendFrame(8, payload);
            state = State::Closing;
            deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            break;
        } else if (opcode == 0 || opcode == 1 || opcode == 2) {
            if ((opcode == 0 && fragmentedOpcode == 0) || (opcode != 0 && fragmentedOpcode != 0))
                throw std::runtime_error("Invalid WebSocket fragmentation");
            if (opcode != 0 && fin) {
                lastMessageNs = ts;
                handler(payload, ts);
            } else {
                if (opcode != 0)
                    fragmentedOpcode = opcode;
                fragments.append(payload);
                if (fin) {
                    lastMessageNs = ts;
                    handler(fragments, ts);
                    fragments.clear();
                    fragmentedOpcode = 0;
                }
            }
        } else
            throw std::runtime_error("Unknown WebSocket opcode");
    }
    input.erase(0, offset);
}
