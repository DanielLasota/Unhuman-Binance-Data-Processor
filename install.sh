#!/usr/bin/env bash
set -euo pipefail

sudo dnf install -y git gcc gcc-c++ gcc14 gcc14-c++ binutils make ninja-build \
    openssl openssl-devel ca-certificates python3 python3-pip tar gzip unzip nano
sudo yum install -y tmux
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
if [[ ! -f scripts/BuildLinux.sh ]]; then
    cd "$HOME"
    repo=Unhuman-Binance-Data-Processor
    if [[ -d "$repo/.git" ]]; then
        git -C "$repo" pull --ff-only
    else
        git clone "https://github.com/DanielLasota/$repo.git"
    fi
    cd "$repo"
fi

cfg="$HOME/.config/ubdp"
install -d -m 700 "$cfg"
umask 077
if [[ ! -s "$cfg/backblaze.env" ]]; then
    printf '%s\n' BACKBLAZE_{ACCESS_KEY_ID,SECRET_ACCESS_KEY,ENDPOINT_URL,BUCKET_NAME}= > "$cfg/backblaze.env"
fi
chmod 600 "$cfg/backblaze.env"
if [[ ! -e "$cfg/LinuxCfg.json" ]]; then
    sed '1a\  "blobConnParamsEnv": "backblaze.env",' bin/LinuxCfg.json > "$cfg/LinuxCfg.json"
fi

sudo python3 - "${1:-enp39s0}" <<'PY'
import ctypes, fcntl, socket, struct, sys

cfg = (ctypes.c_int * 3)(0, 0, 1)
ifr = struct.pack("16sP", sys.argv[1].encode(), ctypes.addressof(cfg)).ljust(40, b"\0")
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    fcntl.ioctl(sock, 0x89B0, ifr)
print("RX configuration:", cfg[2])
if cfg[2] != 1:
    sys.exit("Failed to enable RX timestamps for all packets")
PY

printf 'cd "%s"\nnano "%s/backblaze.env"\nbash scripts/BuildLinux.sh Release\n' "$PWD" "$cfg"
