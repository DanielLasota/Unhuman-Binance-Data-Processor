#!/usr/bin/env bash
set -euo pipefail

sudo dnf install -y git gcc gcc-c++ gcc14 gcc14-c++ binutils make ninja-build \
    openssl openssl-devel ca-certificates python3 python3-pip tar gzip xz unzip jq nano tmux
sudo update-ca-trust

sudo tee /etc/yum.repos.d/oneAPI.repo >/dev/null <<'EOF'
[oneAPI]
name=Intel oneAPI repository
baseurl=https://yum.repos.intel.com/oneapi
enabled=1
gpgcheck=1
repo_gpgcheck=1
gpgkey=https://yum.repos.intel.com/intel-gpg-keys/GPG-PUB-KEY-INTEL-SW-PRODUCTS.PUB
EOF
sudo dnf -y --disablerepo='*' --enablerepo=oneAPI makecache --refresh
sudo dnf install -y intel-oneapi-compiler-dpcpp-cpp-2025.3

tools="$HOME/.local/share/ubdp-build-tools"
python3 -m venv "$tools"
"$tools/bin/python" -m pip install cmake==4.1.2

cd "$(dirname "$0")"
[[ -f scripts/BuildLinux.sh && -f dpdk.sh ]] || exit 1

cfg="$HOME/.config/ubdp"
install -d -m 700 "$cfg"
umask 077
if [[ ! -s "$cfg/backblaze.env" ]]; then
    printf '%s\n' BACKBLAZE_{ACCESS_KEY_ID,SECRET_ACCESS_KEY,ENDPOINT_URL,BUCKET_NAME}= > "$cfg/backblaze.env"
fi
chmod 600 "$cfg/backblaze.env"
if [[ ! -e "$cfg/LinuxDpdk.json" ]]; then
    if [[ -f "$cfg/LinuxCfg.json" ]]; then
        bash dpdk.sh init "$cfg/LinuxDpdk.json" "$cfg/LinuxCfg.json"
    else
        bash dpdk.sh init "$cfg/LinuxDpdk.json"
        jq '.blobConnParamsEnv="backblaze.env"' "$cfg/LinuxDpdk.json" > "$cfg/LinuxDpdk.tmp"
        mv "$cfg/LinuxDpdk.tmp" "$cfg/LinuxDpdk.json"
    fi
fi

printf 'cd "%s"\nnano "%s/backblaze.env"\nbash dpdk.sh build Release\n' "$PWD" "$cfg"
