#include "BenchmarkCpus.hpp"
#include "core/PointerVector.hpp"
#include "utils/Runtime.hpp"
#include "CompilerInfo.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string_view>


int main() try {
    pinThread(benchmarkCpu("client_cpu"));
    std::cout << "Compiler command (CMake, PointerVectorBenchmark.cpp):" << compilerCommand << '\n' << std::flush;
    constexpr std::string_view messages[] = {
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600000000,"s":"BTCUSDT","t":4098000000,"p":"68245.13","q":"0.10000000","T":1793793599999958,"m":true,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600000137,"s":"ETHUSDT","t":4098000001,"p":"2481.20","q":"3.10173123","T":1793793600000095,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600000274,"s":"BNBUSDT","t":4098000002,"p":"571.027","q":"6.10346246","T":1793793600000232,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600000411,"s":"SOLUSDT","t":4098000003,"p":"164.034","q":"9.10519369","T":1793793600000369,"m":true,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600000548,"s":"XRPUSDT","t":4098000004,"p":"0.50041","q":"12.10692492","T":1793793600000506,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600000685,"s":"ADAUSDT","t":4098000005,"p":"0.35048","q":"15.10865615","T":1793793600000643,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600000822,"s":"DOGEUSDT","t":4098000006,"p":"0.150055","q":"18.11038738","T":1793793600000780,"m":true,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600000959,"s":"AVAXUSDT","t":4098000007,"p":"24.0062","q":"2.11211861","T":1793793600000917,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600001096,"s":"LINKUSDT","t":4098000008,"p":"11.0069","q":"5.11384984","T":1793793600001054,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600001233,"s":"LTCUSDT","t":4098000009,"p":"67.076","q":"8.11558107","T":1793793600001191,"m":true,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600001370,"s":"BTCUSDT","t":4098000010,"p":"68245.83","q":"11.11731230","T":1793793600001328,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600001507,"s":"ETHUSDT","t":4098000011,"p":"2481.90","q":"14.11904353","T":1793793600001465,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600001644,"s":"BNBUSDT","t":4098000012,"p":"571.097","q":"17.12077476","T":1793793600001602,"m":true,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600001781,"s":"SOLUSDT","t":4098000013,"p":"164.104","q":"1.12250599","T":1793793600001739,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600001918,"s":"XRPUSDT","t":4098000014,"p":"0.50111","q":"4.12423722","T":1793793600001876,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600002055,"s":"ADAUSDT","t":4098000015,"p":"0.35118","q":"7.12596845","T":1793793600002013,"m":true,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600002192,"s":"DOGEUSDT","t":4098000016,"p":"0.150125","q":"10.12769968","T":1793793600002150,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600002329,"s":"AVAXUSDT","t":4098000017,"p":"24.0132","q":"13.12943091","T":1793793600002287,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600002466,"s":"LINKUSDT","t":4098000018,"p":"11.0139","q":"16.13116214","T":1793793600002424,"m":true,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600002603,"s":"LTCUSDT","t":4098000019,"p":"67.146","q":"0.13289337","T":1793793600002561,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600002740,"s":"BTCUSDT","t":4098000020,"p":"68245.53","q":"3.13462460","T":1793793600002698,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600002877,"s":"ETHUSDT","t":4098000021,"p":"2481.60","q":"6.13635583","T":1793793600002835,"m":true,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600003014,"s":"BNBUSDT","t":4098000022,"p":"571.167","q":"9.13808706","T":1793793600002972,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600003151,"s":"SOLUSDT","t":4098000023,"p":"164.174","q":"12.13981829","T":1793793600003109,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600003288,"s":"XRPUSDT","t":4098000024,"p":"0.50181","q":"15.14154952","T":1793793600003246,"m":true,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600003425,"s":"ADAUSDT","t":4098000025,"p":"0.35188","q":"18.14328075","T":1793793600003383,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600003562,"s":"DOGEUSDT","t":4098000026,"p":"0.150195","q":"2.14501198","T":1793793600003520,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600003699,"s":"AVAXUSDT","t":4098000027,"p":"24.0202","q":"5.14674321","T":1793793600003657,"m":true,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600003836,"s":"LINKUSDT","t":4098000028,"p":"11.0209","q":"8.14847444","T":1793793600003794,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600003973,"s":"LTCUSDT","t":4098000029,"p":"67.216","q":"11.15020567","T":1793793600003931,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600004110,"s":"BTCUSDT","t":4098000030,"p":"68245.23","q":"14.15193690","T":1793793600004068,"m":true,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600004247,"s":"ETHUSDT","t":4098000031,"p":"2481.30","q":"17.15366813","T":1793793600004205,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600004384,"s":"BNBUSDT","t":4098000032,"p":"571.237","q":"1.15539936","T":1793793600004342,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600004521,"s":"SOLUSDT","t":4098000033,"p":"164.244","q":"4.15713059","T":1793793600004479,"m":true,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600004658,"s":"XRPUSDT","t":4098000034,"p":"0.50251","q":"7.15886182","T":1793793600004616,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600004795,"s":"ADAUSDT","t":4098000035,"p":"0.35258","q":"10.16059305","T":1793793600004753,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600004932,"s":"DOGEUSDT","t":4098000036,"p":"0.150265","q":"13.16232428","T":1793793600004890,"m":true,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600005069,"s":"AVAXUSDT","t":4098000037,"p":"24.0272","q":"16.16405551","T":1793793600005027,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600005206,"s":"LINKUSDT","t":4098000038,"p":"11.0279","q":"0.16578674","T":1793793600005164,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600005343,"s":"LTCUSDT","t":4098000039,"p":"67.286","q":"3.16751797","T":1793793600005301,"m":true,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600005480,"s":"BTCUSDT","t":4098000040,"p":"68245.93","q":"6.16924920","T":1793793600005438,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600005617,"s":"ETHUSDT","t":4098000041,"p":"2481.00","q":"9.17098043","T":1793793600005575,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600005754,"s":"BNBUSDT","t":4098000042,"p":"571.307","q":"12.17271166","T":1793793600005712,"m":true,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600005891,"s":"SOLUSDT","t":4098000043,"p":"164.314","q":"15.17444289","T":1793793600005849,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600006028,"s":"XRPUSDT","t":4098000044,"p":"0.50321","q":"18.17617412","T":1793793600005986,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600006165,"s":"ADAUSDT","t":4098000045,"p":"0.35328","q":"2.17790535","T":1793793600006123,"m":true,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600006302,"s":"DOGEUSDT","t":4098000046,"p":"0.150335","q":"5.17963658","T":1793793600006260,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600006439,"s":"AVAXUSDT","t":4098000047,"p":"24.0342","q":"8.18136781","T":1793793600006397,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600006576,"s":"LINKUSDT","t":4098000048,"p":"11.0349","q":"11.18309904","T":1793793600006534,"m":true,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600006713,"s":"LTCUSDT","t":4098000049,"p":"67.356","q":"14.18483027","T":1793793600006671,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600006850,"s":"BTCUSDT","t":4098000050,"p":"68245.63","q":"17.18656150","T":1793793600006808,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600006987,"s":"ETHUSDT","t":4098000051,"p":"2481.70","q":"1.18829273","T":1793793600006945,"m":true,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600007124,"s":"BNBUSDT","t":4098000052,"p":"571.377","q":"4.19002396","T":1793793600007082,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600007261,"s":"SOLUSDT","t":4098000053,"p":"164.384","q":"7.19175519","T":1793793600007219,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600007398,"s":"XRPUSDT","t":4098000054,"p":"0.50391","q":"10.19348642","T":1793793600007356,"m":true,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600007535,"s":"ADAUSDT","t":4098000055,"p":"0.35398","q":"13.19521765","T":1793793600007493,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600007672,"s":"DOGEUSDT","t":4098000056,"p":"0.150405","q":"16.19694888","T":1793793600007630,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600007809,"s":"AVAXUSDT","t":4098000057,"p":"24.0412","q":"0.19868011","T":1793793600007767,"m":true,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600007946,"s":"LINKUSDT","t":4098000058,"p":"11.0419","q":"3.20041134","T":1793793600007904,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600008083,"s":"LTCUSDT","t":4098000059,"p":"67.426","q":"6.20214257","T":1793793600008041,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600008220,"s":"BTCUSDT","t":4098000060,"p":"68245.33","q":"9.20387380","T":1793793600008178,"m":true,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600008357,"s":"ETHUSDT","t":4098000061,"p":"2481.40","q":"12.20560503","T":1793793600008315,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600008494,"s":"BNBUSDT","t":4098000062,"p":"571.447","q":"15.20733626","T":1793793600008452,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600008631,"s":"SOLUSDT","t":4098000063,"p":"164.454","q":"18.20906749","T":1793793600008589,"m":true,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600008768,"s":"XRPUSDT","t":4098000064,"p":"0.50461","q":"2.21079872","T":1793793600008726,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600008905,"s":"ADAUSDT","t":4098000065,"p":"0.35468","q":"5.21252995","T":1793793600008863,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600009042,"s":"DOGEUSDT","t":4098000066,"p":"0.150475","q":"8.21426118","T":1793793600009000,"m":true,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600009179,"s":"AVAXUSDT","t":4098000067,"p":"24.0482","q":"11.21599241","T":1793793600009137,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600009316,"s":"LINKUSDT","t":4098000068,"p":"11.0489","q":"14.21772364","T":1793793600009274,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600009453,"s":"LTCUSDT","t":4098000069,"p":"67.496","q":"17.21945487","T":1793793600009411,"m":true,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600009590,"s":"BTCUSDT","t":4098000070,"p":"68245.03","q":"1.22118610","T":1793793600009548,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600009727,"s":"ETHUSDT","t":4098000071,"p":"2481.10","q":"4.22291733","T":1793793600009685,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600009864,"s":"BNBUSDT","t":4098000072,"p":"571.517","q":"7.22464856","T":1793793600009822,"m":true,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600010001,"s":"SOLUSDT","t":4098000073,"p":"164.524","q":"10.22637979","T":1793793600009959,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600010138,"s":"XRPUSDT","t":4098000074,"p":"0.50531","q":"13.22811102","T":1793793600010096,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600010275,"s":"ADAUSDT","t":4098000075,"p":"0.35538","q":"16.22984225","T":1793793600010233,"m":true,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600010412,"s":"DOGEUSDT","t":4098000076,"p":"0.150545","q":"0.23157348","T":1793793600010370,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600010549,"s":"AVAXUSDT","t":4098000077,"p":"24.0552","q":"3.23330471","T":1793793600010507,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600010686,"s":"LINKUSDT","t":4098000078,"p":"11.0559","q":"6.23503594","T":1793793600010644,"m":true,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600010823,"s":"LTCUSDT","t":4098000079,"p":"67.566","q":"9.23676717","T":1793793600010781,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600010960,"s":"BTCUSDT","t":4098000080,"p":"68245.73","q":"12.23849840","T":1793793600010918,"m":false,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600011097,"s":"ETHUSDT","t":4098000081,"p":"2481.80","q":"15.24022963","T":1793793600011055,"m":true,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600011234,"s":"BNBUSDT","t":4098000082,"p":"571.587","q":"18.24196086","T":1793793600011192,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600011371,"s":"SOLUSDT","t":4098000083,"p":"164.594","q":"2.24369209","T":1793793600011329,"m":false,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600011508,"s":"XRPUSDT","t":4098000084,"p":"0.50601","q":"5.24542332","T":1793793600011466,"m":true,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600011645,"s":"ADAUSDT","t":4098000085,"p":"0.35608","q":"8.24715455","T":1793793600011603,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600011782,"s":"DOGEUSDT","t":4098000086,"p":"0.150615","q":"11.24888578","T":1793793600011740,"m":false,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600011919,"s":"AVAXUSDT","t":4098000087,"p":"24.0622","q":"14.25061701","T":1793793600011877,"m":true,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600012056,"s":"LINKUSDT","t":4098000088,"p":"11.0629","q":"17.25234824","T":1793793600012014,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600012193,"s":"LTCUSDT","t":4098000089,"p":"67.636","q":"1.25407947","T":1793793600012151,"m":false,"M":true}})",
        R"({"stream":"btcusdt@trade","data":{"e":"trade","E":1793793600012330,"s":"BTCUSDT","t":4098000090,"p":"68245.43","q":"4.25581070","T":1793793600012288,"m":true,"M":true}})",
        R"({"stream":"ethusdt@trade","data":{"e":"trade","E":1793793600012467,"s":"ETHUSDT","t":4098000091,"p":"2481.50","q":"7.25754193","T":1793793600012425,"m":false,"M":true}})",
        R"({"stream":"bnbusdt@trade","data":{"e":"trade","E":1793793600012604,"s":"BNBUSDT","t":4098000092,"p":"571.657","q":"10.25927316","T":1793793600012562,"m":false,"M":true}})",
        R"({"stream":"solusdt@trade","data":{"e":"trade","E":1793793600012741,"s":"SOLUSDT","t":4098000093,"p":"164.664","q":"13.26100439","T":1793793600012699,"m":true,"M":true}})",
        R"({"stream":"xrpusdt@trade","data":{"e":"trade","E":1793793600012878,"s":"XRPUSDT","t":4098000094,"p":"0.50671","q":"16.26273562","T":1793793600012836,"m":false,"M":true}})",
        R"({"stream":"adausdt@trade","data":{"e":"trade","E":1793793600013015,"s":"ADAUSDT","t":4098000095,"p":"0.35678","q":"0.26446685","T":1793793600012973,"m":false,"M":true}})",
        R"({"stream":"dogeusdt@trade","data":{"e":"trade","E":1793793600013152,"s":"DOGEUSDT","t":4098000096,"p":"0.150685","q":"3.26619808","T":1793793600013110,"m":true,"M":true}})",
        R"({"stream":"avaxusdt@trade","data":{"e":"trade","E":1793793600013289,"s":"AVAXUSDT","t":4098000097,"p":"24.0692","q":"6.26792931","T":1793793600013247,"m":false,"M":true}})",
        R"({"stream":"linkusdt@trade","data":{"e":"trade","E":1793793600013426,"s":"LINKUSDT","t":4098000098,"p":"11.0699","q":"9.26966054","T":1793793600013384,"m":false,"M":true}})",
        R"({"stream":"ltcusdt@trade","data":{"e":"trade","E":1793793600013563,"s":"LTCUSDT","t":4098000099,"p":"67.706","q":"12.27139177","T":1793793600013521,"m":true,"M":true}})",
    };
    constexpr std::size_t messageCount = 10000;
    std::array<std::string_view, messageCount> batch;
    for (std::size_t i = 0; i < batch.size(); ++i)
        batch[i] = messages[i % std::size(messages)];
    PointerVector pointerVector;
    std::array<std::int64_t, 10000> samples;
    std::string msg;
    std::uint64_t ts;

    for (int run = -1000; run < static_cast<int>(samples.size()); ++run) {
        const auto start = std::chrono::steady_clock::now();
        for (const auto message : batch)
            pointerVector.putNowait(message, 1793793600000000000ULL);
        const auto end = std::chrono::steady_clock::now();
        if (run >= 0)
            samples[run] = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        for (const auto message : batch) {
            if (!pointerVector.getNowait(msg, ts) || msg != message || ts != 1793793600000000000ULL)
                throw std::runtime_error("Pointer vector benchmark record integrity/count mismatch");
        }
        if (!pointerVector.empty())
            throw std::runtime_error("Pointer vector benchmark unexpected outstanding records");
    }

    std::ranges::sort(samples);
    const auto mean = std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size();
    const auto median = (static_cast<double>(samples[samples.size() / 2 - 1]) + samples[samples.size() / 2]) / 2;
    const auto p99 = samples[samples.size() * 99 / 100];
    std::cout << std::fixed << std::setprecision(3) << "pointerVectorBenchmark: " << messageCount << " trades, 1000 warmup + "
              << samples.size() << " measured runs\n"
              << messageCount << " puts [ns]: min=" << samples.front() << ", median=" << median << ", p99=" << p99
              << ", mean=" << mean << '\n'
              << "Per put (batch time / " << messageCount
              << ") [ns]: min=" << static_cast<double>(samples.front()) / messageCount
              << ", median=" << median / messageCount << ", p99=" << static_cast<double>(p99) / messageCount
              << ", mean=" << mean / messageCount << '\n'
              << "Average throughput [puts/1s]: " << messageCount * 1'000'000'000.0 / mean << '\n';
} catch (const std::exception &error) {
    std::cerr << "PointerVectorBenchmark failed: " << error.what() << '\n';
    return 1;
}
