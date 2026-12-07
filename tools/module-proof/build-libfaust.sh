#!/usr/bin/env bash
# ilanaModule step 0 on Linux: build libfaust (interpreter + LLVM backends,
# static, LLVM linked shared) from source into ext/faust. Needs llvm-18-dev.
#   tools/module-proof/build-libfaust.sh
#   cmake -B build-proof -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DILANA_MODULE_PROOF=ON -DILANA_FAUST_DIR=$PWD/ext/faust
set -euo pipefail
cd "$(dirname "$0")/../.."
ver="${FAUST_VERSION:-2.95.5}"
[ -d ext/faust ] || git clone --depth 1 -b "$ver" https://github.com/grame-cncm/faust ext/faust
b=ext/faust/build/backends/ilana.cmake
sed -e 's/^set ( CPP_BACKEND .*/set ( CPP_BACKEND OFF CACHE STRING "" FORCE )/' \
    -e 's/^set ( INTERP_BACKEND .*/set ( INTERP_BACKEND STATIC CACHE STRING "" FORCE )/' \
    -e 's/^set ( INTERP_COMP_BACKEND .*/set ( INTERP_COMP_BACKEND OFF CACHE STRING "" FORCE )/' \
    -e 's/^set ( LLVM_BACKEND .*/set ( LLVM_BACKEND STATIC CACHE STRING "" FORCE )/' \
    ext/faust/build/backends/interp.cmake > "$b"
PATH="/usr/lib/llvm-18/bin:$PATH" cmake -S ext/faust/build -B ext/faust-build -DCMAKE_BUILD_TYPE=Release -C "$b" \
    -DINCLUDE_EXECUTABLE=OFF -DINCLUDE_STATIC=ON -DINCLUDE_DYNAMIC=OFF -DINCLUDE_OSC=OFF -DINCLUDE_HTTP=OFF \
    -DINCLUDE_EMCC=OFF -DINCLUDE_WASM_GLUE=OFF -DLINK_LLVM_STATIC=OFF -DINCLUDE_LLVM_STATIC_IN_ARCHIVE=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
cmake --build ext/faust-build --target staticlib --parallel "$(nproc)"
ls -la ext/faust/build/lib/libfaust.a
