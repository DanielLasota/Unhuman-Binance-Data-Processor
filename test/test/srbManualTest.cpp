#include "core/SRB.hpp"
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>


int main() {
    SRB srb(4096);

    constexpr std::string_view trade1 = R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000000000,"s":"BTCUSDT","t":1,"p":"65000.00","q":"0.001","T":1700000000000000,"m":false,"M":true}})";
    constexpr std::string_view trade2 = R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000001000,"s":"BTCUSDT","t":2,"p":"65001.00","q":"0.002","T":1700000000001000,"m":true,"M":true}})";
    constexpr std::string_view trade3 = R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000002000,"s":"BTCUSDT","t":3,"p":"65002.00","q":"0.003","T":1700000000002000,"m":false,"M":true}})";
    constexpr std::string_view trade4 = R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000003000,"s":"BTCUSDT","t":4,"p":"65003.00","q":"0.004","T":1700000000003000,"m":true,"M":true}})";
    constexpr std::string_view trade5 = R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1700000000004000,"s":"BTCUSDT","t":5,"p":"65004.00","q":"0.005","T":1700000000004000,"m":false,"M":true}})";

    if (!srb.putNowait(trade1, 1700000000000000000ULL, false) ||
        !srb.putNowait(trade2, 1700000000001000000ULL, false) ||
        !srb.putNowait(trade3, 1700000000002000000ULL, false) ||
        !srb.putNowait(trade4, 1700000000003000000ULL, false) ||
        !srb.putNowait(trade5, 1700000000004000000ULL, false)) {
        std::cout << "SRB is full\n";
        return 1;
    }

    srb.close();
    std::cout << "Added 5 synthetic trades. Reading SRB in FIFO order:\n";

    std::string msg;
    std::uint64_t ts = 0;
    bool cid = false;
    int count = 0;
    while (srb.getNowait(msg, ts, cid)) {
        ++count;
        std::cout << "Message " << count << ": ts (epoch ns)=" << ts << ", cid=" << cid << '\n';
        std::cout << msg << '\n';
    }

    std::cout << "Read " << count << " messages. SRB empty: " << std::boolalpha << srb.empty() << '\n';
    return count == 5 && srb.empty() ? 0 : 1;
}
