#!/usr/bin/env bash
set -Eeuo pipefail

project=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
state=/run/unhuman-dpdk
huge=/dev/hugepages/unhuman
timer=unhuman-dpdk-rollback
unsafeFile=/sys/module/vfio/parameters/enable_unsafe_noiommu_mode
lab="$project/build/dpdk"
cfg=${2:-"${HOME:-/root}/.config/ubdp/LinuxDpdk.json"}

fail() {
    echo "$*" >&2
    exit 1
}

requireRoot() {
    [[ $EUID == 0 ]] || fail "Run this operation via sudo"
    export PATH=/usr/sbin:/usr/bin:/sbin:/bin
    umask 077
    exec 9>/run/unhuman-dpdk.lock
    flock -w 10 9 || fail "Another operation is in progress"
}

deviceFor() {
    local path="/sys/bus/pci/devices/$1/net/*"
    local -a devices
    mapfile -t devices < <(compgen -G "$path")
    [[ ${#devices[@]} == 1 ]] || return 1
    basename "${devices[0]}"
}

checkPci() {
    [[ $1 =~ ^[a-f0-9]{4}:[a-f0-9]{2}:[01][a-f0-9]\.[0-7]$ ]] || fail "Invalid PCI BDF"
    [[ $(cat "/sys/bus/pci/devices/$1/vendor") == 0x1d0f ]] || fail "Not an AWS device"
    [[ $(cat "/sys/bus/pci/devices/$1/device") =~ ^0xec2[01]$ ]] || fail "Not ENA"
}

driverFor() {
    local driver
    driver=$(readlink -e "/sys/bus/pci/devices/$1/driver") || return 1
    basename "$driver"
}

singleMember() {
    local pci=$1
    local -a devices=("$pci"/iommu_group/devices/*)
    [[ -L $pci/iommu_group && ${#devices[@]} == 1 && ${devices[0]} -ef $pci ]]
}

isolatedGroup() {
    singleMember "$1" && [[ (! -e $unsafeFile || $(cat "$unsafeFile") == N) &&
        (! -e $1/iommu_group/name || $(cat "$1/iommu_group/name") != vfio-noiommu) ]]
}

vfioGroup() {
    local pci=$1 mode=$2 group
    group=$(basename "$(readlink -e "$pci/iommu_group")")
    [[ $group =~ ^[0-9]+$ ]] || fail "Invalid VFIO group"
    case $mode in
        safe) isolatedGroup "$pci" || fail "Unsafe VFIO state or changed IOMMU membership" ;;
        temporary|noiommu)
            singleMember "$pci" && [[ $(cat "$unsafeFile") == Y &&
                $(cat "$pci/iommu_group/name") == vfio-noiommu ]] || fail "Unexpected no-IOMMU group"
            group="noiommu-$group"
            ;;
        *) fail "Unknown VFIO mode" ;;
    esac
    [[ -c /dev/vfio/$group && -c /dev/vfio/vfio ]] || fail "VFIO group device missing"
    echo "$group"
}

deploymentMode() {
    if [[ $# == 2 && -n $2 ]]; then
        echo safe
    elif [[ $# == 3 && -n $2 && $3 == --accept-unsafe-noiommu ]]; then
        echo noiommu
    else
        fail "Supply a configuration path and optionally --accept-unsafe-noiommu"
    fi
}

identity() {
    local name=$1 bdf mac addr
    bdf=$(basename "$(readlink -f "/sys/class/net/$name/device")")
    checkPci "$bdf"
    [[ $(driverFor "$bdf") == ena ]] || fail "Expected kernel ena for $name"
    mac=$(cat "/sys/class/net/$name/address")
    addr=$(ip -j -4 addr show dev "$name" | jq -er '.[0].addr_info | select(length==1) | .[0]')
    jq -n --arg pci "$bdf" --arg mac "$mac" --argjson addr "$addr" \
        '{pci:$pci,mac:$mac,address:$addr.local,prefix:$addr.prefixlen}'
}

discover() {
    local primary secondary route private public path
    route=$(ip -j -4 route get 1.1.1.1)
    primary=$(jq -er '.[0].dev' <<<"$route")
    local -a names=()
    for path in /sys/class/net/*; do
        [[ -e "$path/device/driver" && $(basename "$path") != "$primary" ]] || continue
        if [[ $(basename "$(readlink "$path/device/driver")") == ena ]]; then
            names+=("$(basename "$path")")
        fi
    done
    [[ ${#names[@]} == 1 ]] || fail "Require exactly one secondary ENA"
    secondary=${names[0]}
    public=$(identity "$primary")
    private=$(identity "$secondary")
    local gateway
    gateway=$(ip -j -4 route show default dev "$secondary" | jq -er 'select(length==1) | .[0].gateway')
    jq -n --argjson primary "$public" --argjson secondary "$private" --arg gateway "$gateway" \
        '{dpdk_nic:($secondary + {gateway:$gateway}),non_dpdk_nic:($primary | del(.prefix))}'
}

nicNode() {
    local node
    node=$(cat "/sys/bus/pci/devices/$1/numa_node")
    if [[ $node == -1 && ! -d /sys/devices/system/node/node1 ]]; then node=0; fi
    [[ $node =~ ^[0-9]+$ && -d /sys/devices/system/node/node$node ]] || fail "Unknown ENA NUMA node"
    echo "$node"
}

pageCounter() {
    local node
    node=$(nicNode "$1")
    echo "/sys/devices/system/node/node$node/hugepages/hugepages-2048kB/nr_hugepages"
}

barMemoryType() {
    local end
    printf -v end '0x%016x' "$(($2 + 1))"
    awk -v range="$1-$end]" '$1=="PAT:" && $2=="[mem" && $3==range {seen[$4]=1}
        END {if (length(seen)==1) {for (type in seen) print type} else print "unknown"}'
}

inspectBar() {
    local pci=$1 first last type=unknown list=/sys/kernel/debug/x86/pat_memtype_list
    if [[ -r $list ]] && read -r first last _ < <(sed -n '3p' "/sys/bus/pci/devices/$pci/resource") &&
        [[ $first =~ ^0x[[:xdigit:]]{16}$ && $last =~ ^0x[[:xdigit:]]{16}$ ]] && ((first)); then
        type=$(barMemoryType "$first" "$last" < "$list") || type=unknown
    fi
    echo "ENA $pci driver=$(driverFor "$pci") BAR2 PAT=$type"
}

mapCpus() {
    awk -F, -v node="${1:-0}" '!/^#/ && $4+0==node { if (!seen[$2,$3]++) print $1; else siblings[++n]=$1 }
            END { for(i=1;i<=n;i++) print siblings[i] }' |
        jq -es 'if length >= 6 then
            {downstreamCpu:.[5], qFeederCpu:(.[6] // .[5]), dpdkCpu:.[4], ingressCpus:[.[0],.[2],.[0],.[1],.[3],.[0]]}
        elif length >= 4 then
            {downstreamCpu:.[0], qFeederCpu:(.[4] // .[0]), dpdkCpu:.[1], ingressCpus:[.[2],.[2],.[2],.[3],.[3],.[3]]}
        else error("At least four online CPUs are required") end'
}

initConfig() {
    local source=${1:-"$project/bin/LinuxCfg.json"} actual cpus output node
    umask 077
    actual=$(discover)
    if [[ -e $cfg ]]; then
        jq -e --argjson actual "$actual" '.dpdk_nic==$actual.dpdk_nic and .non_dpdk_nic==$actual.non_dpdk_nic' \
            "$cfg" >/dev/null || fail "Existing file has different NICs. Choose a new config path"
        echo "Existing configuration preserved in $cfg"
        return
    fi
    node=$(nicNode "$(jq -er .dpdk_nic.pci <<<"$actual")")
    cpus=$(LC_ALL=C lscpu -b -p=CPU,CORE,SOCKET,NODE | mapCpus "$node")
    mkdir -p "$(dirname "$cfg")"
    if [[ -n ${1:-} ]]; then
        [[ $(realpath "$(dirname "$source")") == "$(realpath "$(dirname "$cfg")")" ]] ||
            fail "Keep migrated settings next to the original for relative credentials"
    fi
    output=$(jq -e --argjson actual "$actual" --argjson cpus "$cpus" '
        . + $actual | .sCfg += $cpus | .sCfg.immediateAck = (.sCfg.immediateAck // false) |
        del(.sCfg.srbCapacityBytes)' "$source")
    (set -o noclobber; printf '%s\n' "$output" > "$cfg")
    echo "Created $cfg (SRB 1 MiB per CID). Verify placement against lscpu -e"
    echo "$cpus"
}

checkConfig() {
    if [[ $EUID != 0 && -x $lab/release/ConfigurationTest ]]; then
        LD_LIBRARY_PATH="/opt/intel/oneapi/compiler/2025.3/lib" "$lab/release/ConfigurationTest" "$cfg"
    else
        echo "Full application validation requires a Release build and the application account"
    fi
}

checkSessions() {
    local sockets sshPeer sshLocal
    sockets=$(ss -Htn state established)
    [[ "$sockets" != *"$address:"* && "$sockets" != *"%$data"* ]] || fail "TCP session on secondary ENI"
    [[ -z $(ip -6 -o addr show dev "$data" scope global) ]] || fail "Unexpected global IPv6 on secondary ENI"
    if [[ -n ${SSH_CONNECTION:-} ]]; then
        read -r sshPeer _ sshLocal _ <<<"$SSH_CONNECTION"
        [[ "$sshLocal" == "$primaryIp" && $(ip -j route get "$sshPeer" | jq -er '.[0].dev') == "$primary" ]] ||
            fail "SSH is not on the primary"
    fi
}

preflight() {
    local actual token idx key mac
    actual=$(discover)
    jq -e --argjson actual "$actual" '.dpdk_nic==$actual.dpdk_nic and .non_dpdk_nic==$actual.non_dpdk_nic' \
        "$cfg" >/dev/null || fail "JSON differs from the attached ENA pair"
    bdf=$(jq -er '.dpdk_nic.pci' <<<"$actual")
    kernelBdf=$(jq -er '.non_dpdk_nic.pci' <<<"$actual")
    data=$(deviceFor "$bdf")
    primary=$(deviceFor "$kernelBdf")
    [[ "$bdf" != "$kernelBdf" && "$primary" != "$data" ]] || fail "Refusing primary ENA"
    token=$(curl -fsS --noproxy '*' --max-time 3 -X PUT -H 'X-aws-ec2-metadata-token-ttl-seconds: 30' \
        http://169.254.169.254/latest/api/token)
    for key in non_dpdk_nic dpdk_nic; do
        mac=$(jq -er ".$key.mac" <<<"$actual")
        idx=$(curl -fsS --noproxy '*' --max-time 3 -H "X-aws-ec2-metadata-token: $token" \
            "http://169.254.169.254/latest/meta-data/network/interfaces/macs/$mac/device-number")
        [[ "$key:$idx" == non_dpdk_nic:0 || "$key:$idx" == dpdk_nic:1 ]] || fail "Unexpected EC2 ENI device number"
    done
    address=$(jq -er '.dpdk_nic.address' <<<"$actual")
    primaryIp=$(jq -er '.non_dpdk_nic.address' <<<"$actual")
    checkSessions
    local cpus cpu node
    node=$(nicNode "$bdf")
    cpus=$(jq -er '.sCfg | (if has("qFeederCpu") then .qFeederCpu else .downstreamCpu end) as $feeder |
        select((.ingressCpus|length)==6 and .dpdkCpu!=.downstreamCpu and .dpdkCpu!=$feeder) |
        [.dpdkCpu,.downstreamCpu,$feeder,.ingressCpus[]] | unique[]' "$cfg") || fail "Invalid CPU mapping"
    while read -r cpu; do
        [[ "$cpu" =~ ^[0-9]+$ && -d /sys/devices/system/cpu/cpu$cpu &&
            (! -f /sys/devices/system/cpu/cpu$cpu/online || $(cat "/sys/devices/system/cpu/cpu$cpu/online") == 1) ]] ||
            fail "Offline CPU $cpu"
    done <<<"$cpus"
    cpu=$(jq -er .sCfg.dpdkCpu "$cfg")
    [[ -d /sys/devices/system/cpu/cpu$cpu/node$node ]] || fail "PMD CPU must be on ENA node $node"
    restored "$data" "$address" "$primary" || fail "Secondary source route unavailable"
    [[ $(cat "/sys/bus/pci/devices/$bdf/driver_override") == '(null)' ]] || fail "Existing PCI override"
    systemctl is-active --quiet systemd-networkd || fail "Rollback requires Amazon Linux systemd-networkd"
    [[ $(findmnt -n -o FSTYPE /dev/hugepages) == hugetlbfs && ! -e $huge ]] || fail "Check hugetlbfs"
    [[ $(awk '/Hugepagesize:/{print $2}' /proc/meminfo) == 2048 ]] || fail "Require 2 MiB hugepages"
    [[ $(ip -j -4 route get 169.254.169.254 | jq -er '.[0].dev') == "$primary" ]] ||
        fail "IMDS must use the primary ENI"
    echo "Verified primary $primary $kernelBdf and secondary $data $bdf on node $node"
}

sameNetwork() {
    jq -es --arg dev "$1" --arg ip "$2" '
        def routes($nic): map(select(.dev==$nic) | del(.dev,.expires,.age)) | sort;
        def rules: map(select(.src==$ip or .src==($ip+"/32"))) | sort;
        (.[0] | map(select(.prefsrc==$ip) | .dev) | unique) as $before |
        length==4 and ($before|length)==1 and
        (.[0] | routes($before[0])) == (.[2] | routes($dev)) and
        (.[1] | rules) == (.[3] | rules)' >/dev/null
}

restored() {
    local name=$1 address=$2 primary=$3
    ip -j -4 addr show dev "$name" | jq -e --arg ip "$address" 'any(.[0].addr_info[]?; .local==$ip)' >/dev/null &&
        ip -j -4 route show default dev "$name" | jq -e --arg ip "$address" 'any(.[]; .prefsrc==$ip)' >/dev/null &&
        [[ $(ip -4 -j route get 1.1.1.1 | jq -er '.[0].dev') == "$primary" ]] &&
        [[ $(ip -4 -j route get 1.1.1.1 from "$address" | jq -er '.[0].dev') == "$name" ]] || return 1
    if [[ -f $state/routes ]]; then
        { cat "$state/routes" "$state/rules"; ip -j route show table all; ip -j rule; } |
            sameNetwork "$name" "$address"
    fi
}

waitForNetwork() {
    local consecutive=0
    for _ in {1..30}; do
        if restored "$@"; then
            consecutive=$((consecutive + 1))
            if ((consecutive == 4)); then return 0; fi
        else
            consecutive=0
        fi
        sleep 1
    done
    return 1
}

rollback() {
    if [[ ! -f $state/device ]]; then
        echo "No active binding"
        return
    fi
    local bdf kernelBdf originalPages mode address driver name module primary counter
    read -r bdf kernelBdf originalPages mode address <"$state/device"
    checkPci "$bdf"
    checkPci "$kernelBdf"
    [[ $bdf != "$kernelBdf" && $(driverFor "$kernelBdf") == ena ]] || fail "Unexpected kernel ENA"
    primary=$(deviceFor "$kernelBdf")
    if [[ $(systemctl show unhuman-dpdk.service -p LoadState --value) != not-found ]]; then
        systemctl stop unhuman-dpdk.service
    fi
    if [[ ($mode == temporary || $mode == noiommu) && -f $unsafeFile ]]; then
        echo 0 > "$unsafeFile"
        [[ $(cat "$unsafeFile") == N ]] || fail "Cannot disable unsafe VFIO"
    fi
    local pci="/sys/bus/pci/devices/$bdf"
    driver=$(driverFor "$bdf" || true)
    if [[ $driver == vfio-pci ]]; then
        echo "$bdf" > "$pci/driver/unbind"
    fi
    printf '\n' > "$pci/driver_override"
    if [[ ! -L "$pci/driver" ]]; then
        modprobe ena
        echo "$bdf" > /sys/bus/pci/drivers_probe
    fi
    [[ $(driverFor "$bdf") == ena ]] || fail "Cannot restore kernel ENA"
    udevadm settle --timeout=10
    name=$(deviceFor "$bdf")
    if [[ -d "$huge" ]]; then
        find "$huge" -maxdepth 1 -type f -name 'unhuman*' -delete
        rmdir "$huge"
    fi
    counter=$(pageCounter "$bdf")
    if [[ -f $state/pages && $(cat "$counter") == "$(cat "$state/pages")" ]]; then
        echo "$originalPages" > "$counter"
        [[ $(cat "$counter") == "$originalPages" ]] || fail "Hugepage release incomplete"
    fi
    for module in vfio_pci vfio_pci_core vfio_iommu_type1 vfio irqbypass; do
        if [[ -e $state/new-$module && -d /sys/module/$module ]]; then
            rmmod "$module" || echo "Still in use: $module"
        fi
    done
    if ! waitForNetwork "$name" "$address" "$primary"; then
        [[ $(deviceFor "$bdf") == "$name" && $(driverFor "$bdf") == ena && "$name" != "$primary" &&
            $(ip -4 -j route get 1.1.1.1 | jq -er '.[0].dev') == "$primary" &&
            -z $(ip route show default dev "$name") && -z $(ip -4 -o addr show dev "$name") ]] ||
            fail "Inspect the secondary ENA configuration and retry rollback"
        echo "$bdf" > "$pci/driver/unbind"
        udevadm settle --timeout=10 || true
        sleep 2
        echo "$bdf" > /sys/bus/pci/drivers_probe
        udevadm settle --timeout=10
        name=$(deviceFor "$bdf")
        waitForNetwork "$name" "$address" "$primary" || fail "DHCP is pending, inspect networkctl status $name"
    fi
    ip route get 1.1.1.1
    ip -br address show dev "$name"
    systemctl stop "$timer.timer" 2>/dev/null || true
    find "$state" -maxdepth 1 -type f -delete
    rmdir "$state"
    echo "Rollback complete"
}

failedBind() {
    local rc=$?
    trap - EXIT
    if ((rc)); then rollback; fi
    exit "$rc"
}

bindNic() {
    local mode=$1 uid=${SUDO_UID:?Use sudo from the application account}
    [[ "$uid" != 0 ]] || fail "Run from a non-root application account"
    if [[ -f $state/device ]]; then
        [[ $mode == safe || $mode == noiommu ]] || fail "Existing state requires rollback"
        requireBound "$mode"
        echo "Already bound. Existing rollback state remains unchanged."
        return
    fi
    [[ -n ${2:-} ]] || fail "Supply an explicit configuration path for binding"
    [[ $(systemctl show unhuman-dpdk.service -p LoadState --value) == not-found ]] ||
        fail "Existing service requires inspection"
    preflight
    local pci="/sys/bus/pci/devices/$bdf" group module originalPages pages counter
    case $mode in
        safe) isolatedGroup "$pci" || fail "Default binding requires a dedicated IOMMU group and safe VFIO" ;;
        temporary|noiommu)
            [[ ! -L $pci/iommu_group && ! -d /sys/module/vfio ]] || fail "Require unused VFIO and absent IOMMU"
            echo "WARNING: VFIO no-IOMMU ($mode), DMA is unisolated, kernel taint can persist until reboot"
            ;;
        *) fail "Unknown binding mode" ;;
    esac
    counter=$(pageCounter "$bdf")
    originalPages=$(cat "$counter")
    pages=$((originalPages + 128))
    [[ $(awk '/MemAvailable:/{print $2}' /proc/meminfo) -gt 1048576 ]] || fail "Insufficient free memory"
    install -d -m 700 "$state"
    install -m 700 "$0" "$state/Rollback.sh"
    echo "$bdf $kernelBdf $originalPages $mode $address" > "$state/device"
    sha256sum < "$cfg" | cut -d' ' -f1 > "$state/configHash"
    for module in vfio_pci vfio_pci_core vfio_iommu_type1 vfio irqbypass; do
        [[ -d /sys/module/$module ]] || touch "$state/new-$module"
    done
    ip -j route show table all > "$state/routes"
    ip -j rule > "$state/rules"
    trap failedBind EXIT
    systemd-run --quiet --unit="$timer" --on-active=180s --timer-property=AccuracySec=1s \
        /bin/bash "$state/Rollback.sh" rollback
    systemctl is-active --quiet "$timer.timer"
    echo "$pages" > "$state/pages"
    echo "$pages" > "$counter"
    cat "$counter" > "$state/pages"
    [[ $(cat "$state/pages") == "$pages" ]] || fail "Hugepage reservation incomplete"
    install -d -m 700 -o "$uid" "$huge"
    modprobe vfio-pci
    if [[ $mode != safe ]]; then
        [[ ! -L $pci/iommu_group && $(cat "$unsafeFile") == N ]] || fail "Unexpected VFIO module options or IOMMU"
        echo 1 > "$unsafeFile"
        [[ $(cat "$unsafeFile") == Y ]] || fail "Cannot enable no-IOMMU"
    else
        isolatedGroup "$pci" || fail "Check VFIO module options and IOMMU membership"
    fi
    [[ $(driverFor "$bdf") == ena && $(deviceFor "$kernelBdf") == "$primary" ]] || fail "ENI changed"
    checkSessions
    echo vfio-pci > "$pci/driver_override"
    ip link set dev "$data" down
    echo "$bdf" > "$pci/driver/unbind"
    echo "$bdf" > /sys/bus/pci/drivers_probe
    udevadm settle --timeout=10
    [[ $(driverFor "$bdf") == vfio-pci ]] || fail "VFIO binding failed"
    group=$(vfioGroup "$pci" "$mode")
    setfacl -m "u:$uid:rw" "/dev/vfio/$group"
    [[ $(ip -j -4 route get 1.1.1.1 | jq -er '.[0].dev') == "$primary" &&
        ! -d /sys/class/net/$data && $(deviceFor "$kernelBdf") == "$primary" ]] || fail "Primary route changed"
    ip -br address
    trap - EXIT
    echo "Bound $bdf only. Automatic rollback in 180 seconds."
}

requireBound() {
    local expected=$1 bdf kernelBdf mode
    [[ -f $state/device ]] || fail "Use bind first"
    read -r bdf kernelBdf _ mode _ < "$state/device"
    [[ $expected == "$mode" && "$bdf" != "$kernelBdf" && $(driverFor "$bdf") == vfio-pci &&
        $(driverFor "$kernelBdf") == ena && $(stat -c %u "$huge") == "${SUDO_UID:-0}" &&
        $(ip -j -4 route get 1.1.1.1 | jq -er '.[0].dev') == "$(deviceFor "$kernelBdf")" &&
        $(sha256sum < "$cfg" | cut -d' ' -f1) == "$(cat "$state/configHash")" ]] ||
        fail "Unexpected binding, account, configuration or primary route"
    vfioGroup "/sys/bus/pci/devices/$bdf" "$expected" >/dev/null
    if [[ $expected == temporary || ! -f $state/confirmed ]]; then
        systemctl is-active --quiet "$timer.timer" || fail "No active rollback timer"
    fi
}

receivingClients() {
    awk '$2=="Receiving" && $3=="|" && $4=="Client" && $5 ~ /^[0-3]$/ && $6 ~ /^cid=(true|false)$/ &&
             $7 ~ /^pid=[1-9][0-9]*$/ {active[$5,$6]=substr($7,5)}
         $2=="Closed" && $3=="|" && $4=="Client" {delete active[$5,$6]}
         END {for(pair in active) {split(pair, fields, SUBSEP); print fields[1],active[pair]}}'
}

trialConfig() {
    jq -e '.saveTarget=="json" and .blobConnParamsEnv==null and .blobConnParams==null and
        (.sCfg.snapshots==false or (.sCfg.snapshots==true and (.time.snapshotIntervalSeconds|type)=="number"
        and .time.snapshotIntervalSeconds>=20 and
        ([.instruments[] | if type=="array" then . else .pairs end | length] | add)<=2))' >/dev/null
}

unprivileged() {
    awk '/^Cap(Inh|Prm|Eff|Amb):/ && $2 ~ /^0+$/ {count++}
        /^NoNewPrivs:/ && $2=="1" {locked++}
        END {exit !(locked && locked==ARGC-1 && count==4*locked)}' "$@"
}

verifyReceivers() {
    local invocation group parent pid lane clients status descriptor target
    systemctl is-active --quiet unhuman-dpdk.service
    invocation=$(systemctl show unhuman-dpdk.service -p InvocationID --value)
    group=$(systemctl show unhuman-dpdk.service -p ControlGroup --value)
    parent=$(systemctl show unhuman-dpdk.service -p MainPID --value)
    [[ $invocation =~ ^[a-f0-9]{32}$ && $group == /* && $parent =~ ^[1-9][0-9]*$ ]] ||
        fail "Missing service invocation"
    unprivileged /proc/"$parent"/task/*/status || fail "Check parent thread privileges"
    clients=$(journalctl "_SYSTEMD_INVOCATION_ID=$invocation" --no-pager -o cat | receivingClients)
    [[ $(awk '{print $1}' <<<"$clients" | sort -u | paste -sd, -) == 0,1,2,3 ]] ||
        fail "Four active lanes must have published data before disarming rollback"
    while read -r lane pid; do
        status=/proc/$pid/status
        grep -qx "$pid" "/sys/fs/cgroup$group/cgroup.procs" &&
            grep -Eq "^PPid:[[:space:]]+$parent$" "$status" &&
            grep -Eq '^Name:[[:space:]]+UnhumanClient$' "$status" &&
            unprivileged "$status" ||
            fail "Check process identity and privileges for Client $lane"
        for descriptor in /proc/"$pid"/fd/*; do
            target=$(readlink "$descriptor") || fail "Cannot inspect Client $lane"
            [[ $target != socket:* ]] || fail "Unexpected socket in Client $lane"
        done
        echo "Verified market data Client $lane PID $pid"
    done <<<"$clients"
    [[ $(systemctl show unhuman-dpdk.service -p InvocationID --value) == "$invocation" ]] ||
        fail "Service restarted during verification"
}

buildDpdk() {
    local path="$lab/downloads/dpdk-26.11" archive="$lab/downloads/dpdk.tar.xz"
    mkdir -p "$lab/downloads"
    if [[ ! -f "$archive" ]]; then
        curl --retry 3 -fsSL https://fast.dpdk.org/rel/dpdk-26.11.tar.xz -o "$archive.part"
        mv "$archive.part" "$archive"
    fi
    echo "392b7be5d830ecd6842ce12f5dbd530f8211c20efebc65e7992dfe15ee32ed33  $archive" | sha256sum -c -
    if [[ ! -d "$path" ]]; then
        tar -xf "$archive" -C "$lab/downloads"
    fi
    if [[ ! -x $lab/venv/bin/meson ]]; then
        python3 -m venv "$lab/venv"
        "$lab/venv/bin/pip" install meson==1.9.1 pyelftools==0.32
    fi
    export PATH="$lab/venv/bin:$PATH"
    local -a args=()
    if [[ -f $lab/dpdk-build/build.ninja ]]; then args+=(--reconfigure); fi
    CC=gcc14-gcc meson setup "${args[@]}" "$lab/dpdk-build" "$path" --prefix="$lab/install" --libdir=lib \
        -Dbuildtype=release -Dmax_numa_nodes=detect -Denable_libs=timer \
        -Denable_drivers=bus/pci,bus/vdev,mempool/ring,net/ena,net/ring -Ddisable_apps='*'
    ninja -C "$lab/dpdk-build" -j 3 install
}

audit() {
    uname -a
    cat /sys/devices/virtual/dmi/id/product_name /etc/os-release
    lscpu -e
    cat /sys/devices/system/clocksource/clocksource0/current_clocksource
    printf 'Kernel taint = %s\n' "$(cat /proc/sys/kernel/tainted)"
    if [[ -r $state/device ]]; then
        awk '{print "Binding", $1, "mode=" $4}' "$state/device"
        if [[ -f $state/confirmed ]]; then echo "Binding confirmed"; else echo "Rollback pending"; fi
    fi
    if [[ -f $unsafeFile ]]; then printf 'VFIO no-IOMMU = %s\n' "$(cat "$unsafeFile")"; fi
    if [[ -x "$lab/venv/bin/meson" ]]; then
        PKG_CONFIG_PATH="$lab/install/lib/pkgconfig" pkg-config --modversion libdpdk || true
    fi
    grep -E 'HugePages|Hugepagesize|MemAvailable' /proc/meminfo
    ip -br address
    ip route show table all
    ip rule
    ss -Htn state established | awk '{print $3}' | sort | uniq -c
    chronyc tracking || true
    for path in /sys/bus/pci/devices/*; do
        [[ $(cat "$path/vendor") == 0x1d0f && $(cat "$path/device") =~ ^0xec2[01]$ ]] || continue
        local pci name option
        pci=$(basename "$path")
        echo "$pci driver=$(driverFor "$pci") group=$(readlink "$path/iommu_group" || echo none)"
        inspectBar "$pci"
        name=$(deviceFor "$pci") || continue
        cat "/sys/class/net/$name/address"
        for option in -i -g -l -T -k -x -S; do
            ethtool "$option" "$name" | sed '/RSS hash key:/{N;d;}' || true
        done
    done
    systemctl status "$timer.timer" unhuman-dpdk.service --no-pager || true
    ps -C UnhumanClient -o comm,pid,ppid,psr,pcpu,rss,etime || true
}

if [[ ${BASH_SOURCE[0]} != "$0" ]]; then return 0; fi
case ${1:-status} in
    status|audit) audit ;;
    init) initConfig "${3:-}" ;;
    install)
        sudo dnf install -y jq ethtool pciutils iproute acl kmod util-linux gcc14 gcc14-c++ \
            ninja-build python3-pip pkgconf-pkg-config libcap-devel
        if [[ -d /sys/devices/system/node/node1 ]]; then sudo dnf install -y numactl-devel; fi
        bash "$project/install.sh"
        buildDpdk
        ;;
    build)
        buildDpdk
        bash "$project/scripts/BuildLinux.sh" "${2:-Release}"
        ;;
    check)
        checkConfig
        preflight
        isolatedGroup "/sys/bus/pci/devices/$bdf" ||
            echo "Default binding blocked. Verify dedicated IOMMU group and safe VFIO as root." >&2
        ;;
    bind)
        mode=$(deploymentMode "$@")
        requireRoot
        bindNic "$mode" "$cfg"
        ;;
    bind-trial)
        [[ ${3:-} == --temporary-unsafe-noiommu ]] || fail "Explicit temporary no-IOMMU authorization required"
        requireRoot
        bindNic temporary "${2:-}"
        ;;
    rollback) requireRoot; rollback ;;
    verify-bound)
        requireRoot
        requireBound "${3:-safe}"
        if systemctl is-active --quiet unhuman-dpdk.service; then inspectBar "$(jq -er .dpdk_nic.pci "$cfg")"; fi
        ;;
    confirm)
        mode=$(deploymentMode "$@")
        requireRoot
        requireBound "$mode"
        verifyReceivers
        inspectBar "$(jq -er .dpdk_nic.pci "$cfg")"
        if [[ ! -f $state/confirmed ]]; then
            systemctl stop "$timer.timer"
            ! systemctl is-active --quiet "$timer.service" || fail "Rollback already started"
            touch "$state/confirmed"
        fi
        echo "Confirmed $mode binding. Use rollback to stop and restore ENA."
        ;;
    run|trial)
        [[ $EUID != 0 ]] || fail "Use the unprivileged application account"
        cfg=$(realpath -e "$cfg")
        binary="$lab/release/UnhumanBinanceDataProcessor"
        [[ -x "$binary" ]] || fail "Build Release first"
        checkConfig
        cpu=$(jq -er '.sCfg.downstreamCpu' "$cfg")
        [[ $cpu =~ ^[0-9]+$ ]] || fail "Invalid CPU"
        options=(--property=Type=exec --property=Restart=on-failure --property=RestartSec=1s
            --property=StartLimitIntervalSec=120s --property=StartLimitBurst=4 --property=TimeoutStopSec=150s)
        program=("$binary" "$cfg")
        if [[ $1 == trial ]]; then
            [[ ${3:-} == --temporary-unsafe-noiommu ]] || fail "Temporary no-IOMMU requires explicit authorization"
            trialConfig < "$cfg" ||
                fail "Trial requires local JSON and at most two symbols for a snapshot test"
            sudo bash "$project/dpdk.sh" bind-trial "$cfg" "$3"
            trap 'sudo bash "$project/dpdk.sh" rollback' EXIT
            mode=temporary
            options=(--pipe --wait --property=RuntimeMaxSec=50s --property=TimeoutStopSec=10s)
            program=(/usr/bin/timeout --foreground --preserve-status --kill-after=8s 35s "$binary" "$cfg")
        else
            mode=$(deploymentMode "$@")
        fi
        sudo bash "$project/dpdk.sh" verify-bound "$cfg" "$mode"
        if [[ $mode != safe ]]; then
            options+=(--property='AmbientCapabilities=CAP_SYS_RAWIO CAP_SYS_ADMIN'
                --property='CapabilityBoundingSet=CAP_SYS_RAWIO CAP_SYS_ADMIN')
        fi
        launch=(sudo systemd-run --uid="$(id -u)" --gid="$(id -g)" --unit=unhuman-dpdk --collect \
            --working-directory="$project/bin" --property=CPUAffinity="$cpu" --property=LimitMEMLOCK=infinity \
            --property=KillMode=mixed \
            --property=NoNewPrivileges=yes --property=LimitCORE=0 \
            --setenv="LD_LIBRARY_PATH=$lab/install/lib:/opt/intel/oneapi/compiler/2025.3/lib" \
            "${options[@]}" "${program[@]}")
        if [[ $1 == trial ]]; then
            umask 077
            report=$(mktemp "$lab/trial.XXXXXXXX")
            echo "Trial report $report"
            "${launch[@]}" 2>&1 | tee "$report"
            awk '/Closed [|] Client / && /messages=[1-9]/ {lanes[$5]=1} END {exit length(lanes)!=4}' "$report" ||
                fail "Trial incomplete. Require four WSS lanes with market data"
        else
            "${launch[@]}"
        fi
        ;;
    *) fail "Usage: dpdk.sh install|build|init|audit|check|bind|run|confirm|rollback|trial [config] [mode flag]" ;;
esac
