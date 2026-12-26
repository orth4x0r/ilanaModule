#!/usr/bin/env bash
# ilanaModule on macOS (roadmap step 5): build the plugin (VST3 + AU +
# Standalone, Release) for this Mac's chip, run the canvas and engine tests,
# and optionally install.
#
#   tools/build-module-mac.sh [--install]
#
# Needs Xcode's command line tools and CMake (brew install cmake ninja).
# The compiler (split blocks, CODE boxes) needs libfaust: the official Faust
# dmg's lib/libfaustwithllvm.a, fetched once into ext/faust-mac (about 210 MB
# download). --install copies the VST3 and AU into ~/Library/Audio/Plug-Ins
# and Faust's libraries into ~/Library/ilanaModule/faustlibraries (for CODE
# boxes that import("stdfaust.lib")).
set -euo pipefail
FAUST_VERSION="${FAUST_VERSION:-2.95.5}"
repo="$(cd "$(dirname "$0")/.." && pwd)"
cd "$repo"
install=0
[ "${1:-}" = "--install" ] && install=1

arch="$(uname -m)"                       # arm64 or x86_64
dmgArch=$([ "$arch" = "arm64" ] && echo arm64 || echo x64)
faustDir="$repo/ext/faust-mac"
if [ ! -f "$faustDir/lib/libfaustwithllvm.a" ]; then
    mkdir -p "$repo/ext"
    dmg="$repo/ext/Faust-$FAUST_VERSION-$dmgArch.dmg"
    if [ ! -f "$dmg" ]; then
        url="https://github.com/grame-cncm/faust/releases/download/$FAUST_VERSION/Faust-$FAUST_VERSION-$dmgArch.dmg"
        echo "Downloading $url ..."
        curl -L --fail -o "$dmg" "$url"
    fi
    mnt="$(mktemp -d)"
    hdiutil attach -nobrowse -readonly -mountpoint "$mnt" "$dmg" >/dev/null
    # The dmg holds a Faust-<version> folder with include/, lib/ and share/.
    src="$(find "$mnt" -maxdepth 3 -name libfaustwithllvm.a -path '*/lib/*' | head -1)"
    if [ -z "$src" ]; then hdiutil detach "$mnt" >/dev/null; echo "libfaustwithllvm.a not found in $dmg"; exit 1; fi
    top="$(dirname "$(dirname "$src")")"
    mkdir -p "$faustDir"
    cp -R "$top/include" "$top/lib" "$faustDir/"
    [ -d "$top/share" ] && cp -R "$top/share" "$faustDir/"
    hdiutil detach "$mnt" >/dev/null
    xattr -cr "$faustDir" 2>/dev/null || true   # (a downloaded library may carry the quarantine flag)
fi

gen=()
command -v ninja >/dev/null && gen=(-G Ninja)
cmake -B build-module "${gen[@]}" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$arch" \
      -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DILANA_CLAP=OFF -DILANA_FAUST_DIR="$faustDir"
cmake --build build-module --config Release --parallel \
      --target ilanaModule_VST3 ilanaModule_AU ilanaModule_Standalone ilanaModuleUiTest ilanaModuleEngineTest ilanaModulePluginTest

export ILM_FAUST_LIB="$faustDir/share/faust"
ui="$(find build-module -name ilanaModuleUiTest -type f -perm -u+x | head -1)"
engine="$(find build-module -name ilanaModuleEngineTest -type f -perm -u+x | head -1)"
"$engine"
"$ui"

vst3="$(find build-module -type d -name ilanaModule.vst3 -path '*Release*' | head -1)"
au="$(find build-module -type d -name ilanaModule.component -path '*Release*' | head -1)"
"$(find build-module -name ilanaModulePluginTest -type f -perm -u+x | head -1)" "$vst3"   # (the finished plugin has the compiler)
echo "Built: $vst3"
echo "Built: $au"
if [ $install = 1 ]; then
    mkdir -p ~/Library/Audio/Plug-Ins/VST3 ~/Library/Audio/Plug-Ins/Components ~/Library/ilanaModule
    rm -rf ~/Library/Audio/Plug-Ins/VST3/ilanaModule.vst3 ~/Library/Audio/Plug-Ins/Components/ilanaModule.component
    cp -R "$vst3" ~/Library/Audio/Plug-Ins/VST3/
    cp -R "$au" ~/Library/Audio/Plug-Ins/Components/
    [ -d "$faustDir/share/faust" ] && rm -rf ~/Library/ilanaModule/faustlibraries && cp -R "$faustDir/share/faust" ~/Library/ilanaModule/faustlibraries
    # (Unsigned local builds: clear the quarantine flag and ad-hoc sign so hosts load them.)
    xattr -cr ~/Library/Audio/Plug-Ins/VST3/ilanaModule.vst3 ~/Library/Audio/Plug-Ins/Components/ilanaModule.component || true
    codesign --force --deep --sign - ~/Library/Audio/Plug-Ins/VST3/ilanaModule.vst3 ~/Library/Audio/Plug-Ins/Components/ilanaModule.component >/dev/null 2>&1 || true
    killall -9 AudioComponentRegistrar 2>/dev/null || true   # (Logic rescans the AU)
    echo "Installed into ~/Library/Audio/Plug-Ins (VST3 and Components)."
fi
