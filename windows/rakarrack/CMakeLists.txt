# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.28)
project(RakarrackWindows LANGUAGES CXX)
include(cmake/common_sources.cmake)
add_library(rkrlv2 SHARED LV2_Effects/rkrlv2.C src/strlcpy.C src/Limiter.C src/RecognizeNote.C src/RecChord.C
    ${FX_SOURCES} ${EFX_COMMON_SOURCES})
set_target_properties(rkrlv2 PROPERTIES PREFIX "")
target_compile_definitions(rkrlv2 PRIVATE LV2_SUPPORT=1 VERSION="windows" DATADIR=".")
target_compile_options(rkrlv2 PRIVATE "-iquote${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(rkrlv2 PRIVATE samplerate sndfile fftw3f fftw3)
