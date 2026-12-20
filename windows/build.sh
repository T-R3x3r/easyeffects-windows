#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

cd "$(dirname "$0")/.."
jobs="${EE_JOBS:-3}"
[[ $MSYSTEM == UCRT64 ]] || { echo "Use an MSYS2 UCRT64 shell." >&2; exit 1; }

# GCC uses Windows paths for __FILE__, including for headers in the private
# MSYS2 installation. Keep diagnostics useful without shipping the build path.
path_maps="-ffile-prefix-map=$(cygpath -am .)=. -ffile-prefix-map=$(cygpath -am /ucrt64)=ucrt64"

case "$1" in
  dependencies)
    packages=(
      gcc cmake ninja pkgconf extra-cmake-modules qt6-base qt6-declarative
      qt6-graphs qt6-svg qt6-tools kcolorscheme kconfig kconfigwidgets kcoreaddons
      ki18n kiconthemes kirigami kirigami-addons qqc2-desktop-style breeze-icons
      breeze tbb gsl lilv lv2 libebur128 fftw speexdsp nlohmann-json libmysofa
      libbs2b libsndfile rnnoise soundtouch libsamplerate webrtc-audio-processing-1
      dlfcn ladspa-sdk miniaudio make meson abseil-cpp opusfile gettext-tools
      liblo libxml2 fluidsynth nsis
    )
    pacman -S --needed --noconfirm make patch diffutils which perl unzip dos2unix git \
      gettext tar autoconf automake libtool "${packages[@]/#/mingw-w64-ucrt-x86_64-}"
    ;;
  plugins)
    cd build/vendor
    (
      cd lsp
      CFLAGS="$path_maps" CXXFLAGS="$path_maps" \
        make config FEATURES="lv2 ui" PLATFORM=Windows ARCHITECTURE=x86_64
      make -j"$jobs"
      make install
    )
    (
      cd fat1.lv2
      make -j"$jobs" XWIN=x86_64-w64-mingw32 CC=gcc CXX=g++ STRIP=strip \
        BUILDOPENGL=no BUILDJACKAPP=no fat1_VERSION=0.8.11 \
        build/manifest.ttl build/fat1.ttl build/presets.ttl build/fat1.dll
    )
    (
      cd mda-lv2-1.2.10
      meson setup out -Dtests=disabled --buildtype=release
      meson compile -C out -j "$jobs" Loudness
    )
    (
      cd zam-plugins
      make -C plugins/ZaMaximX2 -j"$jobs" lv2_sep
      make -C dpf/utils/lv2-ttl-generator
      cd bin/ZaMaximX2.lv2
      ../../dpf/utils/lv2_ttl_generator.exe ZaMaximX2_dsp.dll
    )
    (
      cd calf
      cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release -DWANT_GUI=OFF \
        -DWANT_LV2_GUI=OFF -DWANT_JACK=OFF -DWANT_LASH=OFF -DWANT_SORDI=OFF \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
      cmake --build out -j "$jobs" --target calfmakerdf
      mkdir -p out/calf.lv2
      ./out/src/calfmakerdf.exe -m ttl -d . -p out/calf.lv2
    )
    (
      cd rakarrack-plus
      cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
      cmake --build out -j "$jobs"
    )
    ;;
  app)
    cmake -S . -B build/w -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $path_maps" -DBUILD_TESTING=ON \
      -DFETCHCONTENT_SOURCE_DIR_ZITA="$PWD/build/vendor/zita-convolver-4.0.3" \
      -DCMAKE_INSTALL_PREFIX="$PWD/build/install"
    cmake --build build/w -j "$jobs"
    ctest --test-dir build/w --output-on-failure
    pacman -Q | grep '^mingw-w64-ucrt-x86_64-' > build/msys-packages.txt
    ;;
  installer)
    makensis windows/installer.nsi
    ;;
  *)
    echo "Expected dependencies, plugins, app or installer." >&2
    exit 1
    ;;
esac
