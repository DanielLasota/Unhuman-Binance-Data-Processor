#include "core/Dpdk.hpp"
#include "utils/Runtime.hpp"
#include <rte_eal.h>
#include <rte_ethdev.h>
#include <rte_mbuf_dyn.h>
#include <rte_thash.h>
#include <rte_timer.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <linux/capability.h>
#include <sys/psx_syscall.h>
#include <sys/syscall.h>
#include <algorithm>
#include <bit>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <thread>


namespace {
std::uint16_t read16(const unsigned char *p) {
    return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}

std::uint32_t readIp(const unsigned char *p) {
    std::uint32_t ip;
    std::memcpy(&ip, p, sizeof(ip));
    return ip;
}

bool kernelNicReady(const Nic &nic) {
    ifaddrs *list{};
    if (getifaddrs(&list))
        return false;
    const std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> owner(list, freeifaddrs);
    for (auto *item = list; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET ||
            reinterpret_cast<sockaddr_in *>(item->ifa_addr)->sin_addr.s_addr != inet_addr(nic.address.c_str()))
            continue;
        const auto path = std::filesystem::path("/sys/class/net") / item->ifa_name;
        std::string mac;
        std::ifstream(path / "address") >> mac;
        std::error_code error;
        return mac == nic.mac && std::filesystem::canonical(path / "device", error).filename() == nic.pci &&
            std::filesystem::canonical(path / "device/driver", error).filename() == "ena";
    }
    return false;
}

int onReset(std::uint16_t, rte_eth_event_type, void *arg, void *) {
    static_cast<std::atomic<bool> *>(arg)->store(true, std::memory_order_release);
    return 0;
}

void deliver(PacketLink &link, const unsigned char *data, std::uint16_t size, std::uint64_t ns, unsigned queue) {
    auto *packet = link.rx.reserve();
    if (!packet) {
        link.rxMissed.store(link.rxMissed.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        if (!link.rxBusySince)
            link.rxBusySince = rte_get_timer_cycles();
        return;
    }
    link.rxBusySince = 0;
    if (read16(data + 12) == 0x0800)
        ++link.rxQueues[queue];
    packet->ns = ns;
    packet->size = size;
    std::memcpy(packet->bytes.data(), data, size);
    link.rx.publish();
}
}

bool Dpdk::start(const sCfg &cfg) {
    const auto &nic = cfg.dpdkNic;
    std::error_code error;
    const auto pci = std::filesystem::path("/sys/bus/pci/devices") / nic.pci;
    if (!kernelNicReady(cfg.nonDpdkNic) || nic.pci == cfg.nonDpdkNic.pci ||
        std::filesystem::canonical(pci / "driver", error).filename() != "vfio-pci") {
        std::cout << "Expected distinct kernel ENA and VFIO-bound data ENA\n";
        return false;
    }
    address = inet_addr(nic.address.c_str());
    gateway = inet_addr(nic.gateway.c_str());
    netmask = htonl(0xffffffffU << (32 - nic.prefix));
    if (getentropy(nextPort.data(), sizeof(nextPort)))
        return false;
    std::array<std::string, 10> args{
        "unhuman",
        "--lcores=0@" + std::to_string(cfg.dpdkCpu),
        "--proc-type=primary",
        "--file-prefix=unhuman",
        "--no-telemetry",
        "--no-shconf",
        "--huge-dir=/dev/hugepages/unhuman",
        "--log-level=pmd.net.ena.*:info",
        "-a",
        nic.pci + ",llq_policy=1"
    };
    std::array<char *, 11> argv{};
    for (std::size_t i = 0; i < args.size(); ++i)
        argv[i] = args[i].data();
    if (rte_eal_init(args.size(), argv.data()) < 0)
        return false;
    initialized = true;
    rte_eth_dev_info info{};
    rte_ether_addr hw{};
    std::array<char, RTE_ETHER_ADDR_FMT_SIZE> text{};
    if (rte_eth_dev_count_avail() != 1 || rte_eth_dev_get_port_by_name(nic.pci.c_str(), &port) ||
        rte_eth_dev_info_get(port, &info) || std::string_view(info.driver_name) != "net_ena" ||
        rte_eth_macaddr_get(port, &hw))
        return false;
    rte_ether_format_addr(text.data(), text.size(), &hw);
    std::cout << "ENA " << nic.pci << " MAC " << text.data() << " queues " << info.max_rx_queues << '/'
              << info.max_tx_queues << " max descriptors " << info.rx_desc_lim.nb_max << '/' << info.tx_desc_lim.nb_max
              << " RETA " << info.reta_size << " RX/TX offloads 0x" << std::hex << info.rx_offload_capa << "/0x"
              << info.tx_offload_capa << std::dec << std::endl;
    if (strcasecmp(nic.mac.c_str(), text.data()) || !(info.rx_offload_capa & RTE_ETH_RX_OFFLOAD_TIMESTAMP) ||
        rte_mbuf_dyn_rx_timestamp_register(&timestampOffset, &timestampFlag)) {
        std::cout << "ENA identity or mandatory hardware RX timestamp check failed\n";
        return false;
    }
    std::copy_n(hw.addr_bytes, mac.size(), mac.begin());
    rte_eth_conf config{};
    config.rxmode.mtu = 1500;
    config.rxmode.offloads = RTE_ETH_RX_OFFLOAD_TIMESTAMP |
        (info.rx_offload_capa & (RTE_ETH_RX_OFFLOAD_IPV4_CKSUM | RTE_ETH_RX_OFFLOAD_TCP_CKSUM));
    if (info.max_rx_queues >= 4 && info.max_tx_queues >= 4 &&
        (info.flow_type_rss_offloads & RTE_ETH_RSS_NONFRAG_IPV4_TCP)) {
        queues = 4;
        config.rxmode.mq_mode = RTE_ETH_MQ_RX_RSS;
        config.rxmode.offloads |= info.rx_offload_capa & RTE_ETH_RX_OFFLOAD_RSS_HASH;
        config.rx_adv_conf.rss_conf.rss_hf = RTE_ETH_RSS_NONFRAG_IPV4_TCP;
    }
    std::uint16_t rx = 4096, tx = 1024;
    if (rte_eth_dev_configure(port, queues, queues, &config) || rte_eth_dev_adjust_nb_rx_tx_desc(port, &rx, &tx))
        return false;
    const int node = rte_eth_dev_socket_id(port);
    pool = rte_pktmbuf_pool_create("Unhuman", 32767, 256, 0, RTE_MBUF_DEFAULT_BUF_SIZE, node);
    if (!pool)
        return false;
    for (unsigned q = 0; q < queues; ++q)
        if (rte_eth_rx_queue_setup(port, q, rx, node, nullptr, pool) ||
            rte_eth_tx_queue_setup(port, q, tx, node, nullptr))
            return false;
    if (rte_eth_dev_callback_register(port, RTE_ETH_EVENT_INTR_RESET, onReset, &reset) || rte_eth_dev_start(port))
        return false;
    started = true;
    rte_eth_stats initial{};
    if (rte_eth_stats_get(port, &initial))
        return false;
    rxBase = initial.ipackets;
    txBase = initial.opackets;
    const bool mapped = queues > 1 && readRss(info.reta_size, info.hash_key_size);
    maintenanceTicks = std::max<std::uint64_t>(1, rte_get_timer_hz() / 1000);
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
    __user_cap_data_struct caps[2]{};
    if (psx_set_sensitivity(PSX_ERROR) ||
        psx_syscall3(SYS_capset, reinterpret_cast<long>(&header), reinterpret_cast<long>(caps), 0)) {
        std::cout << "Cannot drop device initialization capabilities\n";
        return false;
    }
    std::cout << "ENA running queues=" << queues << " RX/TX=" << rx << '/' << tx << " RSS readback=" << mapped
              << " HW timestamp offset=" << timestampOffset << " flag=" << timestampFlag
              << " RX count=" << rte_eth_rx_queue_count(port, 0)
              << " RX descriptor=" << rte_eth_rx_descriptor_status(port, 0, 0)
              << " TX descriptor=" << rte_eth_tx_descriptor_status(port, 0, 0) << " timerHz=" << rte_get_timer_hz()
              << std::endl;
    return true;
}

bool Dpdk::readRss(std::uint16_t retaSize, std::uint16_t keySize) {
    if (!std::has_single_bit(retaSize) || keySize < 16 || keySize > sizeof(rssKey))
        return false;
    std::vector<rte_eth_rss_reta_entry64> table((retaSize + 63) / 64);
    for (auto &entry : table)
        entry.mask = UINT64_MAX;
    rte_eth_rss_conf conf{};
    conf.rss_key = reinterpret_cast<unsigned char *>(rssKey.data());
    conf.rss_key_len = keySize;
    if (rte_eth_dev_rss_reta_query(port, table.data(), retaSize) || rte_eth_dev_rss_hash_conf_get(port, &conf) ||
        !(conf.rss_hf & RTE_ETH_RSS_NONFRAG_IPV4_TCP))
        return false;
    for (unsigned i = 0; i < retaSize; ++i)
        reta.push_back(table[i / 64].reta[i % 64]);
    return true;
}

void Dpdk::configure(PacketLink &link, unsigned slot) {
    link.address = address;
    link.gateway = gateway;
    link.netmask = netmask;
    link.mac = mac;
    for (int attempt = 0; attempt < 16; ++attempt) {
        link.port = static_cast<std::uint16_t>(32768 + (nextPort[slot]++ % 4096) * 8 + slot);
        if (reta.empty())
            break;
        std::array<std::uint32_t, 3> tuple{ntohl(link.peer), ntohl(address), (443U << 16) | link.port};
        const auto hash =
            rte_softrss(tuple.data(), tuple.size(), reinterpret_cast<const unsigned char *>(rssKey.data()));
        if (reta[hash & (reta.size() - 1)] == slot / 2)
            break;
    }
}

void Dpdk::attach(unsigned slot, PacketLink *link) {
    auto &entry = slots[slot];
    entry.requested.store(link, std::memory_order_release);
    while (entry.active.load(std::memory_order_acquire) != link)
        std::this_thread::yield();
}

void Dpdk::sync() {
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto *link = slots[i].requested.load(std::memory_order_acquire);
        if (links[i] != link) [[unlikely]] {
            links[i] = link;
            for (auto *worker : links) {
                if (!worker || worker->cpu < 0)
                    continue;
                const bool shared = std::ranges::any_of(links, [&](const auto *other) {
                    return other && other != worker && other->cpu == worker->cpu;
                });
                worker->sharedCpu.store(shared, std::memory_order_relaxed);
            }
            slots[i].active.store(link, std::memory_order_release);
        }
    }
}

void Dpdk::quiesce() {
    sync();
    for (auto *link : links) {
        if (!link)
            continue;
        if (link->error.load(std::memory_order_relaxed) == ClientStatus::Ok)
            link->error.store(ClientStatus::Device, std::memory_order_release);
        for (int i = 0; i < 16 && link->tx.front(); ++i) {
            ++link->txUnsent;
            link->tx.pop();
        }
    }
}

void Dpdk::receive(rte_mbuf *packet, unsigned queue) {
    const auto ns = (packet->ol_flags & timestampFlag)
        ? *RTE_MBUF_DYNFIELD(packet, timestampOffset, const rte_mbuf_timestamp_t *)
        : 0;
    if (!clockNs)
        clockNs = epochNs();
    if (ns < clockNs - 10000000000ULL || ns > clockNs + 1000000000ULL) {
        ++badStamp;
        return;
    }
    if (!firstStamp)
        firstStamp = ns;
    const auto size = rte_pktmbuf_pkt_len(packet);
    if (size < 42 || size > 1514 || !rte_pktmbuf_is_contiguous(packet) ||
        (packet->ol_flags & (RTE_MBUF_F_RX_IP_CKSUM_BAD | RTE_MBUF_F_RX_L4_CKSUM_BAD))) {
        ++filtered;
        return;
    }
    const auto *data = rte_pktmbuf_mtod(packet, const unsigned char *);
    const auto type = read16(data + 12);
    if (type == 0x0806 && readIp(data + 38) == address && readIp(data + 28) == gateway) {
        ++arp;
        for (auto *link : links)
            if (link)
                deliver(*link, data, size, ns, queue);
        return;
    }
    const unsigned header = (data[14] & 15) * 4;
    if (type == 0x0800 && (data[14] >> 4) == 4 && header >= 20 && size >= 34 + header && data[23] == 6 &&
        !(read16(data + 20) & 0x3fff) && readIp(data + 30) == address && read16(data + 14 + header) == 443) {
        const auto destination = read16(data + 16 + header);
        auto *link = links[destination & 7];
        if (link && link->port == destination && readIp(data + 26) == link->peer) {
            ++tcpRx;
            ipVerified += (packet->ol_flags & RTE_MBUF_F_RX_IP_CKSUM_MASK) == RTE_MBUF_F_RX_IP_CKSUM_GOOD;
            tcpVerified += (packet->ol_flags & RTE_MBUF_F_RX_L4_CKSUM_MASK) == RTE_MBUF_F_RX_L4_CKSUM_GOOD;
            rssPackets += (packet->ol_flags & RTE_MBUF_F_RX_RSS_HASH) != 0;
            deliver(*link, data, size, ns, queue);
            if (link->sharedCpu.load(std::memory_order_relaxed)) {
                for (auto *other : links)
                    if (other && other != link && other->cpu == link->cpu)
                        other->peerRx.store(tcpRx, std::memory_order_relaxed);
            }
            return;
        }
    }
    ++filtered;
}

bool Dpdk::transmit(PacketLink &link, unsigned queue) {
    for (int i = 0; i < 16; ++i) {
        auto *frame = link.tx.front();
        if (!frame)
            break;
        const auto *data = frame->bytes.data();
        if (frame->size < 42 || frame->size > frame->bytes.size() ||
            !((read16(data + 12) == 0x0806 && readIp(data + 28) == address &&
               (readIp(data + 38) == gateway || readIp(data + 38) == address)) ||
              (read16(data + 12) == 0x0800 && frame->size >= 54 && data[14] == 0x45 && data[23] == 6 &&
               readIp(data + 26) == address && readIp(data + 30) == link.peer && read16(data + 34) == link.port &&
               read16(data + 36) == 443)))
            return false;
        auto *packet = rte_pktmbuf_alloc(pool);
        if (!packet)
            return false;
        auto *destination = rte_pktmbuf_append(packet, frame->size);
        if (!destination) {
            rte_pktmbuf_free(packet);
            return false;
        }
        std::memcpy(destination, data, frame->size);
        if (rte_eth_tx_burst(port, queue, &packet, 1) != 1) {
            rte_pktmbuf_free(packet);
            ++link.txBusy;
            const auto now = rte_get_timer_cycles();
            if (!link.busySince)
                link.busySince = now;
            return now - link.busySince < rte_get_timer_hz() / 10;
        }
        link.busySince = 0;
        if (read16(data + 12) == 0x0800) {
            if (data[47] & 2)
                ++synTx;
            if ((data[47] & 0x17) == 0x10) {
                const unsigned window = read16(data + 48);
                ++link.acks;
                link.minAdvertised = std::min(link.minAdvertised, window);
                link.zeroWindow += !window && !link.blocked;
                link.blocked = !window;
            }
        }
        ++sent[queue];
        ++link.txPackets;
        link.tx.pop();
    }
    return true;
}

bool Dpdk::poll() {
    const auto now = rte_get_timer_cycles();
    if (now >= nextMaintenance) {
        if (nextMaintenance)
            maxGapTicks = std::max(maxGapTicks, now - nextMaintenance + maintenanceTicks);
        clockNs = epochNs();
        nextMaintenance = now + maintenanceTicks;
        rte_timer_manage();
        if (reset.load(std::memory_order_acquire))
            return false;
        for (auto *link : links) {
            if (!link || !link->rxBusySince)
                continue;
            if (link->rx.reserve())
                link->rxBusySince = 0;
            else if (now - link->rxBusySince >= rte_get_timer_hz() / 10) {
                link->error.store(ClientStatus::PacketFull, std::memory_order_release);
                return false;
            }
        }
        for (unsigned q = 0; q < queues; ++q) {
            const auto count = rte_eth_tx_done_cleanup(port, q, 0);
            if (count >= 0)
                cleaned += count;
            else if (count != -ENOTSUP)
                return false;
        }
        if (now >= nextPoolCheck) {
            minMbufs = std::min(minMbufs, rte_mempool_avail_count(pool));
            nextPoolCheck = now + rte_get_timer_hz();
        }
    }
    sync();
    for (unsigned q = 0; q < queues; ++q) {
        rte_mbuf *packets[16];
        const auto count = rte_eth_rx_burst(port, q, packets, 16);
        for (unsigned i = 0; i < count; ++i) {
            receive(packets[i], q);
            rte_pktmbuf_free(packets[i]);
            if (badStamp) {
                while (++i < count)
                    rte_pktmbuf_free(packets[i]);
                return false;
            }
        }
    }
    for (unsigned i = 0; i < links.size(); ++i)
        if (links[i] && !transmit(*links[i], (i / 2) % queues))
            return false;
    return true;
}

void Dpdk::report() {
    rte_eth_stats stats{};
    if (!rte_eth_stats_get(port, &stats))
        std::cout << "ENA rxDelta=" << stats.ipackets - rxBase << " txDelta=" << stats.opackets - txBase
                  << " ARP=" << arp << " TCP=" << tcpRx << " SYN=" << synTx << " txQueues=[" << sent[0] << ','
                  << sent[1] << ',' << sent[2] << ',' << sent[3] << "] missed=" << stats.imissed
                  << " errors=" << stats.ierrors << '/' << stats.oerrors << " noMbuf=" << stats.rx_nombuf
                  << " filtered=" << filtered << " firstRxNs=" << firstStamp << " invalidRxNs=" << badStamp
                  << " reset=" << reset.load() << " mbufAvailable=" << rte_mempool_avail_count(pool) << std::endl;
    std::cout << "ENA TCP IPgood=" << ipVerified << " TCPgood=" << tcpVerified << " withRSS=" << rssPackets
              << " txCleanup=" << cleaned << " minMbufsSampled=" << (nextPoolCheck ? minMbufs : 0)
              << " maxMaintenanceGapNs=" << static_cast<std::uint64_t>(maxGapTicks * 1e9 / rte_get_timer_hz())
              << std::endl;
    const int count = rte_eth_xstats_get_names(port, nullptr, 0);
    if (count <= 0)
        return;
    std::vector<rte_eth_xstat_name> names(count);
    std::vector<rte_eth_xstat> values(count);
    if (rte_eth_xstats_get_names(port, names.data(), count) != count ||
        rte_eth_xstats_get(port, values.data(), count) != count)
        return;
    for (const auto &value : values) {
        if (value.id >= names.size())
            continue;
        const std::string_view name(names[value.id].name);
        if (name.contains("allowance") || name.contains("csum_good") ||
            (value.value &&
             (name.contains("drop") || name.contains("error") || name.contains("available") || name.contains("bad") ||
              name.contains("fail"))))
            std::cout << "ENA " << name << '=' << value.value << '\n';
    }
}

Dpdk::~Dpdk() {
    if (started) {
        report();
        rte_eth_dev_stop(port);
        rte_eth_dev_callback_unregister(port, RTE_ETH_EVENT_INTR_RESET, onReset, &reset);
    }
    if (initialized) {
        if (rte_eth_dev_is_valid_port(port))
            rte_eth_dev_close(port);
        if (pool)
            rte_mempool_free(pool);
        rte_eal_cleanup();
    }
}
