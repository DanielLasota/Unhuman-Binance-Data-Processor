#include "core/Ws.hpp"
#include "core/Tcp.hpp"
#include "core/Network.hpp"
#include "core/SRB.hpp"
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/x509v3.h>
#include <algorithm>
#include <cctype>
#include <map>


namespace {
constexpr std::size_t maxMessage = SRB::capacity - SRB::metaSize;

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

Ws::Ws(Tcp &tcp, std::string_view url, const std::string &caFile, int connectTimeoutSeconds):
    tcp(&tcp),
    deadline(Clock::now() + std::chrono::seconds(connectTimeoutSeconds)) {
    const auto slash = url.find('/', 6);
    if (!url.starts_with("wss://") || slash == url.npos || url.find_first_of("\r\n") != url.npos ||
        url.contains('\0')) {
        fail(ClientStatus::Configuration);
        return;
    }
    const std::string authority(url.substr(6, slash - 6));
    const auto host = authority.substr(0, authority.find(':'));
    if (host.empty() || (authority != host && authority != host + ":443")) {
        fail(ClientStatus::Configuration);
        return;
    }
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
    if (!context || !SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION) ||
        !(caFile.empty() ? SSL_CTX_set_default_verify_paths(context.get())
                         : SSL_CTX_load_verify_locations(context.get(), caFile.c_str(), nullptr))) {
        fail(ClientStatus::Tls);
        return;
    }
    SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER, nullptr);
    SSL_CTX_set_read_ahead(context.get(), 0);
    tls.reset(SSL_new(context.get()));
    if (!tls || !SSL_set_tlsext_host_name(tls.get(), host.c_str()) || !SSL_set1_host(tls.get(), host.c_str())) {
        fail(ClientStatus::Tls);
        return;
    }
    SSL_set_hostflags(tls.get(), X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    auto *bio = tcp.makeBio();
    std::array<unsigned char, 16> nonce;
    if (!bio || RAND_bytes(nonce.data(), nonce.size()) != 1) {
        BIO_free(bio);
        fail(ClientStatus::Tls);
        return;
    }
    SSL_set_bio(tls.get(), bio, bio);
    SSL_set_connect_state(tls.get());
    const auto key = base64({reinterpret_cast<const char *>(nonce.data()), nonce.size()});
    expectedAccept = websocketAccept(key);
    if (expectedAccept.empty()) {
        fail(ClientStatus::Tls);
        return;
    }
    input.reserve(maxMessage + plaintext.size() + 10);
    fragments.reserve(maxMessage);
    output.reserve(std::max<std::size_t>(65536, url.size() + 256));
    output.append("GET ").append(url.substr(slash)).append(" HTTP/1.1\r\nHost: ").append(authority);
    output.append("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ").append(key);
    output.append("\r\nSec-WebSocket-Version: 13\r\n\r\n");
    if (!tcp.connect())
        fail(ClientStatus::Disconnected);
}

bool Ws::validateUpgrade(std::string_view response, std::string_view expectedAccept) {
    auto first = response.find("\r\n");
    if (first == response.npos || !response.ends_with("\r\n\r\n") ||
        (!response.substr(0, first).starts_with("HTTP/1.1 101 ") && response.substr(0, first) != "HTTP/1.1 101"))
        return false;
    std::map<std::string, std::string> headers;
    response.remove_prefix(first + 2);
    while (!response.starts_with("\r\n")) {
        const auto end = response.find("\r\n");
        const auto line = response.substr(0, end);
        const auto colon = line.find(':');
        if (end == response.npos || !colon || colon == line.npos ||
            line.substr(0, colon).find_first_not_of(
                "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ!#$%&'*+-.^_`|~"
            ) != line.npos ||
            std::ranges::any_of(line, [](unsigned char ch) {
                return (ch < 32 && ch != '\t') || ch == 127;
            }))
            return false;
        if (!headers.emplace(lower(line.substr(0, colon)), trim(line.substr(colon + 1))).second)
            return false;
        response.remove_prefix(end + 2);
    }
    return response == "\r\n" && lower(headers["upgrade"]) == "websocket" &&
        containsToken(headers["connection"], "upgrade") && headers["sec-websocket-accept"] == expectedAccept &&
        !headers.contains("sec-websocket-extensions") && !headers.contains("sec-websocket-protocol");
}

bool Ws::fail(ClientStatus error) {
    result = error;
    state = State::Closed;
    return false;
}

bool Ws::retry(int error) {
    wantWrite = error == SSL_ERROR_WANT_WRITE;
    if (wantWrite || error == SSL_ERROR_WANT_READ)
        return false;
    tlsError = ERR_peek_last_error();
    return fail(error == SSL_ERROR_ZERO_RETURN ? ClientStatus::Disconnected : ClientStatus::Tls);
}

bool Ws::flushOutput() {
    if (output.empty())
        return true;
    std::size_t sent{};
    ERR_clear_error();
    const int rc = SSL_write_ex(tls.get(), output.data() + outputOffset, output.size() - outputOffset, &sent);
    if (!rc)
        return retry(SSL_get_error(tls.get(), rc));
    wantWrite = false;
    outputOffset += sent;
    if (outputOffset != output.size())
        return false;
    output.clear();
    outputOffset = 0;
    return true;
}

bool Ws::poll(const MessageHandler &handler, bool pause) {
    if (state == State::Closed)
        return false;
    const bool packets = tcp->poll();
    if (tcp->status() != ClientStatus::Ok) [[unlikely]] {
        if (tcp->status() != ClientStatus::Disconnected || (state != State::Open && state != State::Closing) ||
            !output.empty() || (!deferred && !tcp->readable() && !SSL_pending(tls.get())))
            return fail(tcp->status());
    }
    if (state != State::Open && Clock::now() >= deadline)
        return fail(ClientStatus::Timeout);
    if (state == State::Connecting) {
        if (!tcp->ready())
            return packets;
        ERR_clear_error();
        const int rc = SSL_connect(tls.get());
        if (rc != 1)
            return retry(SSL_get_error(tls.get(), rc));
        if (SSL_get_verify_result(tls.get()) != X509_V_OK || !SSL_get0_peer_certificate(tls.get()))
            return fail(ClientStatus::Tls);
        state = State::Handshake;
        wantWrite = false;
    }
    if (!flushOutput())
        return packets;
    if (state == State::Shutdown) {
        ERR_clear_error();
        const int rc = SSL_shutdown(tls.get());
        if (rc == 1)
            state = State::Closed;
        else if (rc < 0)
            return retry(SSL_get_error(tls.get(), rc));
        return packets;
    }
    if (pause && pending)
        return packets;
    if (deferred)
        return parseFrames({}, handler, deferredNs) && flushOutput();
    if (!tcp->readable() && !wantWrite && !SSL_pending(tls.get()))
        return packets;
    std::size_t size{};
    ERR_clear_error();
    const int rc = SSL_read_ex(tls.get(), plaintext.data(), plaintext.size(), &size);
    if (!rc) {
        const auto error = SSL_get_error(tls.get(), rc);
        if (error != SSL_ERROR_ZERO_RETURN)
            return retry(error);
        result = ClientStatus::Disconnected;
        state = State::Shutdown;
        deadline = Clock::now() + std::chrono::seconds(2);
        return packets;
    }
    wantWrite = false;
    const auto ts = tcp->timestamp();
    if (!ts)
        return fail(ClientStatus::Timestamp);
    std::string_view bytes(plaintext.data(), size);
    if (state == State::Handshake) {
        input.append(bytes);
        const auto end = input.find("\r\n\r\n");
        if (end == input.npos)
            return input.size() <= 16384 || fail(ClientStatus::Upgrade);
        if (end + 4 > 16384 || !validateUpgrade(std::string_view(input).substr(0, end + 4), expectedAccept))
            return fail(ClientStatus::Upgrade);
        input.erase(0, end + 4);
        bytes = {};
        state = State::Open;
        if (onOpen)
            onOpen();
    }
    if (!parseFrames(bytes, handler, ts))
        return false;
    return flushOutput();
}

bool Ws::sendFrame(std::uint8_t opcode, std::string_view payload) {
    if (payload.size() > 125 || output.size() + payload.size() + 6 > 65536)
        return fail(ClientStatus::Protocol);
    std::array<unsigned char, 4> mask;
    if (RAND_bytes(mask.data(), mask.size()) != 1)
        return fail(ClientStatus::Tls);
    output += static_cast<char>(0x80 | opcode);
    output += static_cast<char>(0x80 | payload.size());
    output.append(reinterpret_cast<const char *>(mask.data()), mask.size());
    for (std::size_t i = 0; i < payload.size(); ++i)
        output += static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i & 3]);
    return true;
}

void Ws::close() {
    if (state == State::Connecting || state == State::Handshake)
        state = State::Closed;
    if (state != State::Open || !flushOutput() || !sendFrame(8, std::string_view("\x03\xe8", 2)))
        return;
    state = State::Closing;
    deadline = Clock::now() + std::chrono::seconds(2);
    flushOutput();
}

bool Ws::handleClose(std::string_view payload) {
    if (payload.size() == 1)
        return fail(ClientStatus::Protocol);
    int code = 0;
    if (!payload.empty()) {
        code = static_cast<unsigned char>(payload[0]) * 256 + static_cast<unsigned char>(payload[1]);
        if (code < 1000 || code >= 5000 || code == 1004 || code == 1005 || code == 1006 || code == 1015 ||
            (code >= 1016 && code < 3000))
            return fail(ClientStatus::Protocol);
    }
    peerClose = code;
    if (onClose)
        onClose(code, payload.empty() ? payload : payload.substr(2));
    if (state != State::Closing) {
        if (!sendFrame(8, payload))
            return false;
        result = ClientStatus::Disconnected;
        deadline = Clock::now() + std::chrono::seconds(2);
    }
    state = State::Shutdown;
    return true;
}

bool Ws::parseFrames(std::string_view bytes, const MessageHandler &handler, std::uint64_t ts) {
    const bool buffered = !input.empty();
    if (buffered) {
        if (!bytes.empty())
            input.append(bytes);
        bytes = input;
    }
    pending = 0;
    deferred = false;
    unsigned budget = 128;
    while (bytes.size() >= 2) {
        if (!budget--) {
            deferred = true;
            deferredNs = ts;
            break;
        }
        const auto *data = reinterpret_cast<const unsigned char *>(bytes.data());
        const bool fin = (data[0] & 128) != 0;
        const auto opcode = static_cast<std::uint8_t>(data[0] & 15);
        const bool control = opcode >= 8;
        if ((data[0] & 112) || (data[1] & 128) || (opcode > 2 && opcode < 8) || opcode > 10 ||
            (!control && ((opcode == 0) != (fragmentedOpcode != 0))) || (control && (!fin || data[1] > 125)))
            return fail(ClientStatus::Protocol);
        std::uint64_t length = data[1];
        std::size_t header = 2;
        if (length >= 126) {
            header += length == 126 ? 2 : 8;
            if (bytes.size() < header)
                break;
            const auto marker = length;
            length = 0;
            for (std::size_t i = 2; i < header; ++i)
                length = (length << 8) | data[i];
            if ((marker == 126 && length < 126) || (marker == 127 && (length < 65536 || (data[2] & 128))))
                return fail(ClientStatus::Protocol);
        }
        if (!control && length > maxMessage - fragments.size())
            return fail(ClientStatus::RingFull);
        if (length > bytes.size() - header)
            break;
        const auto frame = bytes;
        auto payload = bytes.substr(header, length);
        bytes.remove_prefix(header + length);
        if (control) {
            if (opcode == 8)
                return handleClose(payload);
            if (opcode == 9 && (!tcp || tcp->status() != ClientStatus::Disconnected)) {
                if (!sendFrame(10, payload))
                    return false;
                ++pongs;
            }
            continue;
        }
        if (!fin || fragmentedOpcode) {
            if (opcode)
                fragmentedOpcode = opcode;
            fragments.append(payload);
            if (!fin)
                continue;
            payload = fragments;
        }
        if (!handler(payload, ts)) [[unlikely]] {
            pending = payload.size() + SRB::metaSize;
            if (fragmentedOpcode)
                fragments.resize(fragments.size() - length);
            bytes = frame;
            deferred = true;
            deferredNs = ts;
            break;
        }
        if (fragmentedOpcode) {
            fragments.clear();
            fragmentedOpcode = 0;
        }
    }
    if (buffered)
        input.erase(0, input.size() - bytes.size());
    else if (!bytes.empty())
        input.assign(bytes);
    return true;
}
