#!/usr/bin/env bash
set -Eeuo pipefail

source ./dpdk.sh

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

topology 1 2 2 | mapCpus | jq -e '.dpdkCpu==1 and .downstreamCpu==0 and .ingressCpus==[2,2,2,3,3,3]'
topology 1 4 2 | mapCpus | jq -e '.dpdkCpu==4 and .downstreamCpu==5 and .ingressCpus==[0,2,0,1,3,0]'
topology 2 4 1 | mapCpus | jq -e '.dpdkCpu==4 and .downstreamCpu==5 and .ingressCpus==[0,2,0,1,3,0]'
topology 2 4 2 | awk -F, '{print $0 "," $3}' | mapCpus 1 |
    jq -e '.dpdkCpu==12 and .downstreamCpu==13 and .ingressCpus==[4,6,4,5,7,4]'
if topology 1 1 2 | mapCpus 2>/dev/null; then exit 1; fi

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
