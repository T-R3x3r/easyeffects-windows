# SPDX-License-Identifier: GPL-3.0-or-later
# MSYS2 provides winpthreads and FFTW, but does not package zita-convolver.
pkg_check_modules(LIBWEBRTC webrtc-audio-processing-1 IMPORTED_TARGET REQUIRED)
pkg_check_modules(SAMPLERATE samplerate IMPORTED_TARGET REQUIRED)

include(FetchContent)
FetchContent_Declare(zita
    URL https://kokkinizita.linuxaudio.org/linuxaudio/downloads/zita-convolver-4.0.3.tar.bz2
    URL_HASH SHA256=9aa11484fb30b4e6ef00c8a3281eebcfad9221e3937b1beb5fe21b748d89325f
)
FetchContent_MakeAvailable(zita)
set(LIBZITACONVOLVER_INCLUDE_DIRS "${zita_BINARY_DIR}")
file(MAKE_DIRECTORY "${zita_BINARY_DIR}")
file(READ "${zita_SOURCE_DIR}/source/zita-convolver.h" zita_header)
string(REPLACE "defined(__linux__)" "defined(__MINGW32__)" zita_header "${zita_header}")
file(CONFIGURE OUTPUT "${zita_BINARY_DIR}/zita-convolver.h" CONTENT "${zita_header}" @ONLY)
configure_file("${zita_SOURCE_DIR}/source/zita-convolver.cc" "${zita_BINARY_DIR}/zita-convolver.cc" COPYONLY)
add_library(ee_zita STATIC "${zita_BINARY_DIR}/zita-convolver.cc")
kde_target_enable_exceptions(ee_zita PRIVATE)
target_link_libraries(ee_zita PRIVATE PkgConfig::LIBFFTW3f Threads::Threads)
set(LIBZITACONVOLVER ee_zita)
