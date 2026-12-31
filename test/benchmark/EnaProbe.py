import hashlib
import pathlib
import re
import shutil
import subprocess
import sys


def instrument(archive, tree):
    expected = "392b7be5d830ecd6842ce12f5dbd530f8211c20efebc65e7992dfe15ee32ed33"
    if hashlib.sha256(archive.read_bytes()).hexdigest() != expected:
        sys.exit("Expected the pinned DPDK 26.11 archive")
    if tree == pathlib.Path(__file__).resolve().parents[2] or not (tree / "dpdk.sh").is_file():
        sys.exit("Use an isolated StageProbe source directory")
    downloads = tree / "build/dpdk/downloads"
    downloads.mkdir(parents=True)
    shutil.copyfile(archive, downloads / "dpdk.tar.xz")
    subprocess.run(["tar", "-xf", "dpdk.tar.xz"], cwd=downloads, check=True)
    source = downloads / "dpdk-26.11/drivers/net/ena/ena_ethdev.c"
    text = source.read_text()

    def insert(marker, extra):
        nonlocal text
        if text.count(marker) != 1:
            sys.exit("Unexpected ENA source layout")
        text = text.replace(marker, extra + "\n" + marker)

    insert("static void ena_queue_stop(struct ena_ring *ring)\n{", """
static uint64_t probe[2][4][8193];
static unsigned int refill[4];
""")
    insert("if (ring->type == ENA_RING_TYPE_RX) {\n\t\tena_com_destroy_io_queue", """
    if (ring->id < 4) {
        unsigned int kind = ring->type == ENA_RING_TYPE_RX;
        if (kind)
            PMD_DRV_LOG_LINE(INFO, "ENAPROBE RX q=%u refillThreshold=%u maxFreeBeforeRefill=%u",
                              ring->id, ring->rx_free_thresh, refill[ring->id]);
        for (unsigned int i = 0; i <= 8192; ++i)
            if (probe[kind][ring->id][i])
                PMD_DRV_LOG_LINE(INFO, "ENAPROBE %s q=%u descriptors=%u samples=%" PRIu64,
                                  kind ? "RX" : "TX", ring->id, i, probe[kind][ring->id][i]);
    }
    """)
    insert("aenq_groups = BIT(ENA_ADMIN_LINK_CHANGE) |", """
    PMD_DRV_LOG_LINE(INFO, "ENAPROBE HW timestamp tx=%u rx=%u",
                      adapter->ts.hw_tx_supported, adapter->ts.hw_rx_supported);
    """)
    insert("descs_in_use = rx_ring->ring_size -", """
    if (rx_ring->id < 4 && !ena_com_rx_cq_empty(rx_ring->ena_com_io_cq)) {
        struct ena_com_io_cq cursor = *rx_ring->ena_com_io_cq;
        unsigned int ready = 0;
        while (ready < cursor.q_depth && !ena_com_rx_cq_empty(&cursor)) {
            ena_com_cq_inc_head(&cursor);
            ++ready;
        }
        if (ready <= 8192)
            ++probe[1][rx_ring->id][ready];
    }
    """)
    insert("if (free_queue_entries >= rx_ring->rx_free_thresh) {", """
    if (rx_ring->id < 4 && free_queue_entries > refill[rx_ring->id])
        refill[rx_ring->id] = free_queue_entries;
    """)
    insert("tx_ring->tx_stats.tx_poll++;", """
    if (tx_ring->id < 4 && sent_idx) {
        unsigned int used = ena_com_used_q_entries(tx_ring->ena_com_io_sq);
        if (used <= 8192)
            ++probe[0][tx_ring->id][used];
    }
    """)
    source.write_text(text)
    print("Diagnostic ENA driver only. RX samples walk a private copy of the completion cursor.")


def histogram(path):
    sample = r"ENAPROBE (RX|TX) q=([0-3]) descriptors=(\d+) samples=(\d+)"
    entries = re.findall(sample, path.read_text())
    if not entries:
        sys.exit("No diagnostic descriptor samples")
    print("direction\tqueue\tdescriptors\tsamples")
    for row in sorted(entries, key=lambda entry: (entry[:2], int(entry[2]))):
        print(*row, sep="\t")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: python3 EnaProbe.py dpdk.tar.xz ISOLATED_SOURCE | histogram LOG")
    if sys.argv[1] == "histogram":
        histogram(pathlib.Path(sys.argv[2]))
    else:
        instrument(*(pathlib.Path(value).resolve() for value in sys.argv[1:]))
