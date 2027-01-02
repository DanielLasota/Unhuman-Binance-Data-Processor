#!/usr/bin/env bash
set -Eeuo pipefail

source ./dpdk.sh

for action in bind run confirm; do
    [[ $(deploymentMode "$action" fixture.json) == safe ]]
    [[ $(deploymentMode "$action" fixture.json --accept-unsafe-noiommu) == noiommu ]]
    if (deploymentMode "$action") 2>/dev/null; then exit 1; fi
    if (deploymentMode "$action" fixture.json --accept-unsafe-noiommu extra) 2>/dev/null; then exit 1; fi
    for flag in --temporary-unsafe-noiommu --accept-unsafe-noiommuX temporary noiommu; do
        if (deploymentMode "$action" fixture.json "$flag") 2>/dev/null; then exit 1; fi
    done
done

status=$'CapInh: 0000\nCapPrm: 0000\nCapEff: 0000\nCapAmb: 0000\nNoNewPrivs: 1'
unprivileged <(echo "$status") <(echo "$status")
for field in CapInh CapPrm CapEff CapAmb NoNewPrivs; do
    if unprivileged <(echo "$status") <(sed "/^$field:/s/ .*/ 2/" <<<"$status"); then exit 1; fi
    if unprivileged <(echo "$status") <(sed "/^$field:/d" <<<"$status"); then exit 1; fi
done

(
    fixture=$(mktemp -d)
    pci=$fixture/secondary
    members=$fixture/group/devices
    unsafeFile=$fixture/unsafe
    cleanupGroup() {
        for path in "$pci/iommu_group" "$members/device0" "$members/device1" "$unsafeFile" "$fixture/group/name"; do
            if [[ -L $path || -f $path ]]; then unlink "$path"; fi
        done
        rmdir "$members" "$fixture/group" "$pci" "$fixture/primary" "$fixture"
    }
    trap cleanupGroup EXIT
    mkdir -p "$pci" "$members" "$fixture/primary"
    if isolatedGroup "$pci"; then exit 1; fi
    ln -s "$fixture/group" "$pci/iommu_group"
    if isolatedGroup "$pci"; then exit 1; fi
    ln -s "$fixture/primary" "$members/device0"
    if isolatedGroup "$pci"; then exit 1; fi
    ln -s "$pci" "$members/device1"
    if singleMember "$pci"; then exit 1; fi
    if isolatedGroup "$pci"; then exit 1; fi
    unlink "$members/device0"
    singleMember "$pci"
    isolatedGroup "$pci"
    echo N > "$unsafeFile"
    isolatedGroup "$pci"
    echo vfio-noiommu > "$fixture/group/name"
    if isolatedGroup "$pci"; then exit 1; fi
    echo isolated > "$fixture/group/name"
    isolatedGroup "$pci"
    echo Y > "$unsafeFile"
    if isolatedGroup "$pci"; then exit 1; fi
    : > "$unsafeFile"
    if isolatedGroup "$pci"; then exit 1; fi
)

topology() {
    local sockets=$1 cores=$2 siblings=$3 i j k id=0
    for ((k=0; k<siblings; k++)); do
        for ((j=0; j<sockets; j++)); do
            for ((i=0; i<cores; i++)); do
                echo "$((id++)),$i,$j"
            done
        done
    done
}

topology 1 2 2 | mapCpus | jq -e '.dpdkCpu==1 and .downstreamCpu==0 and .qFeederCpu==0 and .ingressCpus==[2,2,2,3,3,3]'
topology 1 5 1 | mapCpus | jq -e '.qFeederCpu==4'
topology 1 6 1 | mapCpus | jq -e '.qFeederCpu==5'
topology 1 4 2 | mapCpus | jq -e '.dpdkCpu==4 and .downstreamCpu==5 and .qFeederCpu==6 and .ingressCpus==[0,2,0,1,3,0]'
topology 2 4 1 | mapCpus | jq -e '.dpdkCpu==4 and .downstreamCpu==5 and .ingressCpus==[0,2,0,1,3,0]'
topology 2 4 2 | awk -F, '{print $0 "," $3}' | mapCpus 1 |
    jq -e '.dpdkCpu==12 and .downstreamCpu==13 and .qFeederCpu==14 and .ingressCpus==[4,6,4,5,7,4]'
if topology 1 1 2 | mapCpus 2>/dev/null; then exit 1; fi

memoryType() {
    barMemoryType 0x00000002a3000000 0x00000002a30fffff
}

pat='PAT: [mem 0x00000002a3000000-0x00000002a3100000]'
[[ $(memoryType <<<"$pat write-combining") == write-combining ]]
[[ $(memoryType <<<"$pat uncached-minus") == uncached-minus ]]
[[ $(printf '%s\n' "$pat uncached" "$pat write-combining" | memoryType) == unknown ]]
[[ $(memoryType <<<"PAT: [mem 0x00000002a3000000-0x00000002a3010000] write-combining") == unknown ]]

routes='[{"dev":"eth1","dst":"default","prefsrc":"10.1.0.2","metric":513,"expires":100},
    {"dev":"eth1","table":"local","dst":"fe80::1"},{"dev":"eth0","dst":"default"}]'
rules='[{"src":"10.1.0.2","table":"10001"}]'
renamed=$(jq -c 'reverse | map(select(.dev=="eth1") | .dev="ens8" | del(.expires))' <<<"$routes")
printf '%s\n' "$routes" "$rules" "$renamed" "$rules" | sameNetwork ens8 10.1.0.2
if printf '%s\n' "$routes" "$rules" "$renamed" '[]' | sameNetwork ens8 10.1.0.2; then exit 1; fi
for change in 'del(.[0])' '.[1].metric=700' '.[1].dev="eth0"'; do
    if printf '%s\n' "$routes" "$rules" "$(jq "$change" <<<"$renamed")" "$rules" | sameNetwork ens8 10.1.0.2; then
        exit 1
    fi
done

(
    sleep() { [[ $1 == 1 ]]; }
    restored() {
        [[ $* == 'ens8 10.1.0.2 eth0' ]] || exit 1
        calls=$((calls + 1))
        ((calls != 3 && calls != 5))
    }
    calls=0
    waitForNetwork ens8 10.1.0.2 eth0
    [[ $calls == 9 ]]
    restored() { return 1; }
    if waitForNetwork ens8 10.1.0.2 eth0; then exit 1; fi
)

log='t Starting | Client 1 cid=true pid=26
t Receiving | Client 0 cid=false pid=25
t Receiving | Client 0 cid=true pid=27
t Receiving | Client 9 cid=false pid=99
t Receiving | Client 2 cid=false pid=0
t Receiving | Client 3 cid=false pid=12
t Closed | Client 0 cid=false port=123'
[[ $(receivingClients <<<"$log" | sort) == $'0 27\n3 12' ]]

settings='{"saveTarget":"json","time":{"snapshotIntervalSeconds":20},
"instruments":{"spot":{"pairs":["btcusdt"]},"usdMFutures":["btcusdt"]},"sCfg":{"snapshots":true}}'
trialConfig <<<"$settings"
jq '.sCfg.snapshots=false' <<<"$settings" | trialConfig
for change in '.saveTarget="backblaze"' '.blobConnParams={}' '.blobConnParamsEnv="file"' \
    '.time.snapshotIntervalSeconds=19' '.instruments.spot.pairs+=["ethusdt"]'; do
    if jq "$change" <<<"$settings" | trialConfig; then exit 1; fi
done
