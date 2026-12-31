#include "test/test/IngressFixture.hpp"


class WsTimestampTest : public IngressFixture {
    public:
        static void parser() {
            const std::string header = "HTTP/1.1 101 OK\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
                                       "Sec-WebSocket-Accept: abc\r\n";
            assert(Ws::validateUpgrade(header + "\r\n", "abc"));
            assert(!Ws::validateUpgrade(header + "\r\n", "xyz"));
            assert(!Ws::validateUpgrade(header + "Upgrade: websocket\r\n\r\n", "abc"));
            assert(!Ws::validateUpgrade(header + "Sec-WebSocket-Extensions: x\r\n\r\n", "abc"));
            using namespace std::string_view_literals;
            const Ws::MessageHandler unexpected = [](auto, auto) {
                std::abort();
                return false;
            };
            for (const auto bytes :
                 {"\x81\x80"sv,
                  "\xc1\x00"sv,
                  "\x09\x00"sv,
                  "\x88\x01z"sv,
                  "\x80\x00"sv,
                  "\x83\x00"sv,
                  "\x8b\x00"sv,
                  "\x81\x7e\x00\x01x"sv,
                  "\x81\x7f\x80\0\0\0\0\0\0\0"sv,
                  "\x89\x7e"sv,
                  "\x01\x00\x82\x00"sv,
                  "\x88\x02\x03\xed"sv}) {
                Ws ws;
                assert(!ws.parseFrames(bytes, unexpected, 1) && ws.status() == ClientStatus::Protocol);
            }
            Ws close;
            assert(close.parseFrames("\x88\x03\x03\xe8\xff"sv, unexpected, 1));
            for (std::size_t length : {0, 1, 125, 126, 65535, 65536, 1048564}) {
                Ws ws;
                const std::string payload(length, '\xff');
                auto bytes = frame(payload);
                unsigned messages{};
                for (std::size_t i = 0; i < bytes.size(); i += 1031)
                    assert(ws.parseFrames(
                        std::string_view(bytes).substr(i, 1031),
                        [&](auto text, auto ns) {
                            ++messages;
                            return text == payload && ns == i + 1;
                        },
                        i + 1
                    ));
                assert(messages == 1 && ws.input.empty());
            }
            Ws blocked;
            const auto blockedFrame = "\x01\x02he\x80\x03llo\x81\x02ok"sv;
            assert(blocked.parseFrames(
                blockedFrame,
                [](auto, auto) {
                    return false;
                },
                123
            ));
            assert(blocked.pendingBytes() == 5 + SRB::metaSize && blocked.deferred);
            unsigned resumed{};
            assert(blocked.parseFrames(
                {},
                [&](auto text, auto ns) {
                    return ns == 123 && text == (resumed++ ? "ok" : "hello");
                },
                blocked.deferredNs
            ));
            assert(resumed == 2 && !blocked.pendingBytes() && !blocked.deferred && blocked.fragments.empty());
            Ws overflow;
            assert(!overflow.parseFrames(frame(std::string(SRB::capacity, 'x')), unexpected, 1));
            assert(overflow.status() == ClientStatus::RingFull);
        }

        void backpressure(bool recover) {
            const std::string padding(950000, 'b');
            check(ring.putNowait(padding, 11), "SRB padding");
            start(Market::UsdMFutures, StreamType::DifferenceDepthStream, true);
            const std::string message(8096, 'm');
            const auto bytes = frame(message);
            unsigned sent{};
            until([&] {
                if (sawZero)
                    return true;
                std::size_t count{};
                if (complete(SSL_write_ex(tls.get(), bytes.data(), bytes.size(), &count))) {
                    check(count == bytes.size(), "short write");
                    ++sent;
                }
                return false;
            });
            check(sent > 100, "window too small");
            if (recover) {
                expect(padding, 11);
                send(bytes);
                ++sent;
                for (unsigned i = 0; i < sent; ++i)
                    expect(message, 0);
                until([&] {
                    return reopened;
                });
                check(ring.empty(), "duplicate after zero window");
                disconnect();
            } else {
                const auto untilTime = Clock::now() + 6s;
                while (client->status() == ClientStatus::Ok && Clock::now() < untilTime)
                    pump();
                check(client->status() == ClientStatus::RingFull, "expected explicit SRB pressure failure");
                disconnect(ClientStatus::RingFull);
                expect(padding, 11);
                check(ring.empty(), "overwrote pending data");
            }
            std::cout << "Observed Zero Window after " << sent << " records, recovery=" << recover << std::endl;
        }

        void largeMessage() {
            const std::string padding(600000, 'a');
            check(ring.putNowait(padding, 42), "padding");
            start(Market::UsdMFutures, StreamType::TradeStream, false);
            const std::string message(750000, 'b');
            send(frame(message));
            send(frame("after"));
            const auto end = Clock::now() + 100ms;
            while (Clock::now() < end)
                pump();
            check(client->status() == ClientStatus::Ok, "premature pressure failure");
            expect(padding, 42);
            expect(message, 0);
            expect("after", 0);
            disconnect();
            check(ring.empty(), "extra buffered record");
        }

        void run() {
            using namespace std::string_view_literals;
            start(Market::Spot, StreamType::TradeStream, false);
            send("\x01\x02he\x89\x02pi"sv);
            std::string pong;
            until([&] {
                pong += readTls();
                return pong.size() == 8;
            });
            check(
                static_cast<unsigned char>(pong[0]) == 0x8a && static_cast<unsigned char>(pong[1]) == 0x82 &&
                    (pong[6] ^ pong[2]) == 'p' && (pong[7] ^ pong[3]) == 'i',
                "masked pong"
            );
            check(ring.empty(), "unexpected fragment");
            send("\x80\x03llo\x81\x02ok"sv);
            const auto completion = lastStamp;
            send(frame("third"));
            const auto third = lastStamp;
            check(completion < third, "distinct packets");
            expect("hello", completion);
            expect("ok", completion);
            expect("third", third);
            const std::string large(23000, 'd');
            reorder = true;
            send(frame(large));
            expect(large, 0);
            check(!reorder && !held, "out-of-order test did not run");
            drop = true;
            send(frame(large));
            expect(large, 0);
            check(!drop && retransmitted, "no retransmission");
            check(client->channel.get().rxQueues[3] > 0, "RSS collision routing");
            send(frame("pending"));
            until([&] {
                return !ring.empty();
            });
            disconnect();
            expect("pending", 0);
            check(ring.empty(), "lost/duplicate delivery");
            auto *bad = rte_pktmbuf_alloc(device.pool);
            check(bad, "mbuf");
            device.receive(bad, 0);
            check(device.badStamp == 1, "missing hardware timestamp accepted");
            rte_pktmbuf_free(bad);
            std::cout << "Synthetic timestamps, TCP loss, reordering, fragmentation and masked Pong passed\n";
        }
};

int main(int argc, char **argv) {
    if (argc == 6 && std::string_view(argv[0]) == "UnhumanClient")
        return Client::worker(argv);
    WsTimestampTest::parser();
    pinThread(0);
    WsTimestampTest test;
    if (argc == 2 && std::string_view(argv[1]) == "large")
        test.largeMessage();
    else if (argc == 2)
        test.backpressure(std::string_view(argv[1]) == "recover");
    else
        test.run();
}
