#include "core/Tcp.hpp"
#include <lwip/etharp.h>
#include <lwip/init.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/stats.h>
#include <lwip/timeouts.h>
#include <netif/ethernet.h>
#include <algorithm>
#include <memory>
#include <new>


using namespace std::chrono_literals;

extern "C" u32_t sys_now() {
    return static_cast<u32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count()
    );
}

Tcp::Tcp(PacketLink &link):
    link(link),
    backlog(new (std::nothrow) Backlog) {
    if (!backlog)
        result = ClientStatus::TcpMemory;
}

void Tcp::initialize() {
    lwip_init();
    ip4_addr_t address{link.address}, mask{link.netmask}, gateway{link.gateway};
    if (!netif_add(
            &device,
            &address,
            &mask,
            &gateway,
            this,
            [](netif *nic) -> err_t {
                nic->name[0] = 'e';
                nic->name[1] = 'n';
                nic->mtu = 1500;
                nic->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
                nic->hwaddr_len = 6;
                std::memcpy(nic->hwaddr, static_cast<Tcp *>(nic->state)->link.mac.data(), 6);
                nic->output = etharp_output;
                nic->linkoutput = transmit;
                return ERR_OK;
            },
            ethernet_input
        )) {
        result = ClientStatus::Configuration;
        return;
    }
    netif_set_default(&device);
    netif_set_link_up(&device);
    netif_set_up(&device);
    lastCheck = Clock::now();
}

Tcp::~Tcp() {
    finish();
    for (; head != tail; ++head)
        pbuf_free(segments[head % segments.size()].data);
    if (device.input)
        netif_remove(&device);
}

void Tcp::finish() {
    if (device.input) {
        link.peakPbufs = lwip_stats.memp[MEMP_PBUF_POOL]->max;
        link.retransmissions = lwip_stats.mib2.tcpretranssegs;
        link.tcpDrops = lwip_stats.tcp.drop;
    }
    if (!pcb)
        return;
    tcp_arg(pcb, nullptr);
    tcp_recv(pcb, nullptr);
    tcp_err(pcb, nullptr);
    if (!established || tcp_close(pcb) != ERR_OK)
        tcp_abort(pcb);
    pcb = nullptr;
    established = false;
}

void Tcp::configure(tcp_pcb *connection) {
    pcb = connection;
    tcp_arg(pcb, this);
    tcp_recv(pcb, receive);
    tcp_err(pcb, [](void *arg, err_t) {
        auto &tcp = *static_cast<Tcp *>(arg);
        tcp.pcb = nullptr;
        tcp.established = false;
        tcp.result = ClientStatus::Disconnected;
    });
    tcp_nagle_disable(pcb);
    ip_set_option(pcb, SOF_KEEPALIVE);
    pcb->keep_idle = 30000;
    pcb->keep_intvl = 5000;
    pcb->keep_cnt = 3;
}

bool Tcp::connect() {
    initialize();
    if (result != ClientStatus::Ok)
        return false;
    auto *connection = tcp_new();
    if (!connection)
        return false;
    configure(connection);
    lastCheck = Clock::now();
    ip_addr_t remote{link.peer};
    return tcp_bind(pcb, netif_ip_addr4(&device), link.port) == ERR_OK &&
        tcp_connect(pcb, &remote, 443, [](void *arg, tcp_pcb *peer, err_t error) -> err_t {
            auto &tcp = *static_cast<Tcp *>(arg);
            tcp.established = error == ERR_OK;
            tcp.link.receiveScale = peer->flags & TF_WND_SCALE ? peer->rcv_scale : 0;
            tcp.link.sack = peer->flags & TF_SACK;
            return error;
        }) == ERR_OK;
}

err_t Tcp::transmit(netif *device, pbuf *data) {
    auto &tcp = *static_cast<Tcp *>(device->state);
    auto *packet = tcp.link.tx.reserve();
    if (!packet || data->tot_len > packet->bytes.size()) {
        tcp.result = ClientStatus::PacketFull;
        return ERR_MEM;
    }
    packet->size = data->tot_len;
    if (pbuf_copy_partial(data, packet->bytes.data(), data->tot_len, 0) != data->tot_len) {
        tcp.result = ClientStatus::TcpMemory;
        return ERR_BUF;
    }
    tcp.link.tx.publish();
    return ERR_OK;
}

bool Tcp::buffer(pbuf *data) {
    if (!backlog || data->tot_len > TCP_WND - buffered)
        return false;
    unsigned offset = 0;
    while (offset < data->tot_len) {
        const auto pos = (start + buffered + offset) % TCP_WND;
        const auto bytes = static_cast<u16_t>(std::min<unsigned>(data->tot_len - offset, TCP_WND - pos));
        if (pbuf_copy_partial(data, backlog->bytes.data() + pos, bytes, offset) != bytes)
            return false;
        std::fill_n(backlog->stamps.data() + pos, bytes, incoming);
        offset += bytes;
    }
    buffered += data->tot_len;
    link.peakBuffered = std::max(link.peakBuffered, buffered);
    pbuf_free(data);
    return true;
}

int Tcp::drain(char *destination, int count) {
    const auto bytes = std::min<unsigned>(count, buffered);
    const auto first = std::min(bytes, TCP_WND - start);
    std::memcpy(destination, backlog->bytes.data() + start, first);
    if (first != bytes)
        std::memcpy(destination + first, backlog->bytes.data(), bytes - first);
    lastRead = backlog->stamps[(start + bytes - 1) % TCP_WND];
    start = (start + bytes) % TCP_WND;
    buffered -= bytes;
    return bytes;
}

err_t Tcp::receive(void *arg, tcp_pcb *pcb, pbuf *data, err_t error) {
    auto &tcp = *static_cast<Tcp *>(arg);
    if (!data) {
        tcp.eof = true;
        return ERR_OK;
    }
    if (error != ERR_OK || !tcp.incoming || tcp.tail - tcp.head == tcp.segments.size()) {
        tcp.result = tcp.incoming ? ClientStatus::TcpMemory : ClientStatus::Timestamp;
        return ERR_MEM;
    }
    static_assert(PBUF_POOL_SIZE / 2 > TCP_OOSEQ_MAX_PBUFS);
    if (tcp.buffered || lwip_stats.memp[MEMP_PBUF_POOL]->used >= PBUF_POOL_SIZE / 2) [[unlikely]] {
        if (!tcp.buffer(data)) {
            tcp.result = ClientStatus::TcpMemory;
            return ERR_MEM;
        }
    } else {
        tcp.segments[tcp.tail++ % tcp.segments.size()] = {data, tcp.incoming};
    }
    if (tcp.link.immediateAck)
        tcp_ack_now(pcb);
    else if (pcb->flags & TF_ACK_DELAY)
        tcp.ackDue = Clock::now() + 50us;
    tcp.link.minWindow = std::min(tcp.link.minWindow, pcb->rcv_wnd);
    return ERR_OK;
}

int Tcp::read(BIO *bio, char *destination, int count) {
    BIO_clear_retry_flags(bio);
    auto &tcp = *static_cast<Tcp *>(BIO_get_data(bio));
    if (count <= 0)
        return 0;
    if (tcp.head == tcp.tail && !tcp.buffered) {
        if (tcp.eof || !tcp.pcb)
            return 0;
        BIO_set_retry_read(bio);
        return -1;
    }
    const int limit = std::min(count, 65535);
    int copied = 0;
    while (copied < limit && tcp.head != tcp.tail) {
        auto &[data, ns] = tcp.segments[tcp.head % tcp.segments.size()];
        const auto bytes = static_cast<u16_t>(std::min(limit - copied, data->tot_len - tcp.offset));
        if (pbuf_copy_partial(data, destination + copied, bytes, tcp.offset) != bytes) {
            tcp.result = ClientStatus::TcpMemory;
            return -1;
        }
        copied += bytes;
        tcp.lastRead = ns;
        tcp.offset += bytes;
        if (tcp.offset == data->tot_len) {
            pbuf_free(data);
            tcp.offset = 0;
            ++tcp.head;
        }
    }
    if (copied < limit && tcp.buffered) [[unlikely]]
        copied += tcp.drain(destination + copied, limit - copied);
    auto *pcb = tcp.pcb;
    if (!pcb) [[unlikely]]
        return copied;
    const bool wasLow = pcb->rcv_ann_wnd < pcb->mss;
    tcp_recved(pcb, static_cast<u16_t>(copied));
    if (wasLow && pcb->rcv_ann_wnd >= pcb->mss &&
        TCP_SEQ_GT(pcb->rcv_nxt + pcb->rcv_ann_wnd, pcb->rcv_ann_right_edge)) {
        tcp_ack_now(pcb);
        tcp_output(pcb);
    }
    return copied;
}

int Tcp::write(BIO *bio, const char *source, int count) {
    BIO_clear_retry_flags(bio);
    auto &tcp = *static_cast<Tcp *>(BIO_get_data(bio));
    if (!tcp.pcb || count <= 0)
        return 0;
    const auto bytes = static_cast<u16_t>(std::min<int>(count, tcp_sndbuf(tcp.pcb)));
    const auto error = bytes ? tcp_write(tcp.pcb, source, bytes, TCP_WRITE_FLAG_COPY) : ERR_MEM;
    if (error == ERR_MEM) {
        BIO_set_retry_write(bio);
        return -1;
    }
    if (error != ERR_OK || tcp_output(tcp.pcb) != ERR_OK) {
        if (tcp.result == ClientStatus::Ok)
            tcp.result = ClientStatus::Disconnected;
        return -1;
    }
    return bytes;
}

BIO *Tcp::makeBio() {
    static const std::unique_ptr<BIO_METHOD, decltype(&BIO_meth_free)> method(
        []() -> BIO_METHOD * {
            auto *type = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "Unhuman TCP");
            if (type && BIO_meth_set_read(type, read) && BIO_meth_set_write(type, write) &&
                BIO_meth_set_ctrl(type, [](BIO *bio, int cmd, long, void *) -> long {
                    if (cmd == BIO_CTRL_EOF) {
                        const auto &tcp = *static_cast<Tcp *>(BIO_get_data(bio));
                        return tcp.eof && tcp.head == tcp.tail && !tcp.buffered;
                    }
                    return cmd == BIO_CTRL_FLUSH;
                }))
                return type;
            BIO_meth_free(type);
            return nullptr;
        }(),
        BIO_meth_free
    );
    BIO *bio = method ? BIO_new(method.get()) : nullptr;
    if (bio) {
        BIO_set_data(bio, this);
        BIO_set_init(bio, 1);
    }
    return bio;
}

void Tcp::serviceTimers() {
    const auto now = Clock::now();
    if (pcb && (pcb->flags & TF_ACK_DELAY) && now >= ackDue) {
        tcp_ack_now(pcb);
        tcp_output(pcb);
    }
    if (now - lastCheck >= 100us) {
        const auto gap = std::chrono::duration_cast<std::chrono::nanoseconds>(now - lastCheck).count();
        link.maxTimerGapNs = std::max<std::uint64_t>(link.maxTimerGapNs, gap);
        ++link.timerChecks;
        lastCheck = now;
        sys_check_timeouts();
    }
}

bool Tcp::poll() {
    serviceTimers();
    bool progress = false;
    for (int i = 0; i < 16 && result == ClientStatus::Ok; ++i) {
        auto *packet = link.rx.front();
        if (!packet || (i == 0 && !link.tx.reserve<64>()))
            break;
        incoming = packet->ns;
        if (!incoming || packet->size < 14 || packet->size > packet->bytes.size()) {
            result = incoming ? ClientStatus::Protocol : ClientStatus::Timestamp;
            break;
        }
        auto *data = pbuf_alloc(PBUF_RAW, packet->size, PBUF_POOL);
        if (!data || data->len != packet->size) {
            if (data)
                pbuf_free(data);
            result = ClientStatus::TcpMemory;
            break;
        }
        std::memcpy(data->payload, packet->bytes.data(), packet->size);
        link.rx.pop();
        if (device.input(data, &device) != ERR_OK) {
            pbuf_free(data);
            result = ClientStatus::TcpMemory;
        }
        progress = true;
    }
    return progress;
}
