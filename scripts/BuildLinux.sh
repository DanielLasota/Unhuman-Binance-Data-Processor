#!/usr/bin/env bash
set -eo pipefail

if [[ "$(uname -s)" != Linux || "$(uname -m)" != x86_64 ]]; then
    printf '%s\n' 'BuildLinux.sh requires Linux x86_64 and the Linux Intel oneAPI compiler.' >&2
    exit 1
fi

profile=${1:-Release}
case "$profile" in
    Debug|Release) ;;
    *) printf '%s\n' 'Usage: bash scripts/BuildLinux.sh [Debug|Release]' >&2; exit 1 ;;
esac

projectDir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
buildDir="$projectDir/build/dpdk/${profile,,}"

if ! command -v icpx >/dev/null && [[ -f /opt/intel/oneapi/compiler/2025.3/env/vars.sh ]]; then
    source /opt/intel/oneapi/compiler/2025.3/env/vars.sh
fi
set -u
export PATH="$HOME/.local/share/ubdp-build-tools/bin:$PATH"

export PKG_CONFIG_PATH="$projectDir/build/dpdk/install/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
export LD_LIBRARY_PATH="$projectDir/build/dpdk/install/lib:${LD_LIBRARY_PATH:-}"

for tool in cmake ctest ninja icx icpx; do
    if ! command -v "$tool" >/dev/null; then
        printf 'Missing tool: %s. Install prerequisites and initialize the Intel environment.\n' "$tool" >&2
        exit 1
    fi
done

compilerOptions=()
if command -v gcc14-g++ >/dev/null; then
    gccInstallDir=$(dirname -- "$(gcc14-g++ -print-libgcc-file-name)")
    compilerOptions+=("-DCMAKE_C_FLAGS=--gcc-install-dir=$gccInstallDir")
    compilerOptions+=("-DCMAKE_CXX_FLAGS=--gcc-install-dir=$gccInstallDir")
fi

cmake -S "$projectDir" -B "$buildDir" -G Ninja \
    -DCMAKE_C_COMPILER=icx \
    -DCMAKE_CXX_COMPILER=icpx \
    -DCMAKE_BUILD_TYPE="$profile" \
    -DBUILD_TESTING=ON \
    "${compilerOptions[@]}"
cmake --build "$buildDir" --parallel 1
ctest --test-dir "$buildDir" --output-on-failure --no-tests=error \
    -E 'Benchmark$'
dependencies=$(ldd "$buildDir/UnhumanBinanceDataProcessor")
printf '%s\n' "$dependencies"
if [[ "$dependencies" == *"not found"* ]]; then
    printf '%s\n' 'Install the missing runtime libraries before launching the sink.' >&2
    exit 1
fi
