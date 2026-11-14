#!/usr/bin/env bash
# Read-only inventory. Does not change IRQ affinity, sysctl, NIC binding, or GRUB.
set -u
section() { printf '\n=== %s ===\n' "$1"; }
run() { if command -v "$1" >/dev/null 2>&1; then "$@" 2>&1 || true; else printf 'Not installed: %s\n' "$1"; fi; }
section 'Kernel and CPU'
run uname -a
run lscpu
run lscpu -e=CPU,CORE,SOCKET,NODE,ONLINE
run numactl --hardware
section 'Network interfaces and route'
run ip -br link
run ip route show default
IFACE="${1:-}"
if [[ -z "$IFACE" ]] && command -v ip >/dev/null 2>&1; then
  IFACE="$(ip -o route show default 2>/dev/null | awk '{print $5; exit}')"
fi
if [[ -n "$IFACE" ]]; then
  section "NIC: $IFACE"
  run ethtool -i "$IFACE"
  run ethtool -l "$IFACE"
  run ethtool -x "$IFACE"
  run ethtool -T "$IFACE"
  run ethtool -k "$IFACE"
  run ethtool -g "$IFACE"
  run ethtool -S "$IFACE"
fi
section 'IRQs and softirqs'
cat /proc/interrupts /proc/softirqs 2>/dev/null || true
section 'Softnet counters (raw; decode for the running kernel version)'
cat /proc/net/softnet_stat 2>/dev/null || true
section 'TCP and socket statistics'
run nstat -az
run ss -tinm
section 'Limits and scheduler snapshot'
run sysctl net.core.rmem_max net.ipv4.tcp_rmem net.core.netdev_max_backlog net.core.netdev_budget net.core.netdev_budget_usecs
run mpstat -P ALL 1 1
run free -h
printf '\nThis inventory is not a throughput benchmark. Review IP addresses before sharing.\n'
