cmake_minimum_required(VERSION 3.28)

project(easyeffects VERSION 8.3.3  LANGUAGES CXX C)

set(APPLICATION_DOMAIN "easyeffects")
set(COMPONENT_NAME "easyeffects")
set(ORGANIZATION_NAME "WWMM")
set(ORGANIZATION_DOMAIN "com.github.wwmm")

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(QT_MAJOR_VERSION 6)

set(QT_QML_GENERATE_QMLLS_INI ON)

option(ENABLE_DEVEL "Whether to use development build mode, with .Devel appended to the application ID. For Flatpak builds, user data for development builds is stored separately from stable builds." OFF)
option(ENABLE_RNNOISE "Whether to use RRNNoise for noise cancellation" ON)
option(ENABLE_LIBPORTAL "Use libportal. At this moment libportal is only used in Flatpak builds (requires libportal and libportal-qt6)" OFF)
option(ENABLE_LIBCPP_WORKAROUNDS "Enabled Workarounds for systems that use libc++ instead of stdc++" OFF)
option(ENABLE_SANITIZER "Enable the compiler's sanitizer" OFF)

if(ENABLE_DEVEL)
    message(STATUS "Using development build mode with .Devel appended to the application ID.")
    set(APPLICATION_ID "com.github.wwmm.easyeffects.Devel")
    set(APPLICATION_NAME "Easy Effects (Devel)")
else()
    message(STATUS "Using stable build mode with the standard application ID")
    set(APPLICATION_ID "com.github.wwmm.easyeffects")
    set(APPLICATION_NAME "Easy Effects")
endif()

find_package(ECM REQUIRED NO_MODULE)

set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMFindQmlModule)
include(ECMQmlModule)

find_package(Qt${QT_MAJOR_VERSION} REQUIRED NO_MODULE COMPONENTS
    Core
    DBus
    Graphs
    Gui
    Network
    Qml
    Quick
    QuickControls2
    Widgets
)

find_package(KF6 REQUIRED COMPONENTS
    ColorScheme
    Config
    ConfigWidgets
    CoreAddons
    I18n
    IconThemes
    Kirigami
    KirigamiAddons
    QQC2DesktopStyle
)

ecm_find_qmlmodule(org.kde.kirigami REQUIRED)

qt_policy(SET QTP0001 NEW)

ki18n_install(po)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(TBB REQUIRED)
find_package(GSL REQUIRED)
# find_package(SoundTouch REQUIRED) # As of SoundTouch 2.4.0 its cmake files are bugged

if(WIN32)
    if(NOT MINGW)
        message(FATAL_ERROR "Use the MSYS2 UCRT64 toolchain described in windows/README.md")
    endif()
    include(windows/Dependencies.cmake)
else()
    pkg_check_modules(LIBPIPEWIRE libpipewire-0.3>=1.0.6 IMPORTED_TARGET REQUIRED)
    pkg_check_modules(LIBWEBRTC webrtc-audio-processing-2 IMPORTED_TARGET REQUIRED)
endif()
pkg_check_modules(LIBLILV lilv-0>=0.24 IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBEBUR128 libebur128>=1.2.6 IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBFFTW3 fftw3 IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBFFTW3f fftw3f IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBSPEEXDSP speexdsp IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBNLOHMANNJSON nlohmann_json IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBMYSOFA libmysofa IMPORTED_TARGET REQUIRED)
if(WIN32)
    # libmysofa.pc uses the MSYS mount point even for native CMake.
    find_path(MYSOFA_HEADERS mysofa.h REQUIRED)
    set_property(TARGET PkgConfig::LIBMYSOFA PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${MYSOFA_HEADERS}")
endif()
pkg_check_modules(LIBGSL gsl IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBBS2B libbs2b IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBSNDFILE sndfile IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBRNNOISE rnnoise IMPORTED_TARGET)
pkg_check_modules(LIBSOUNDTOUCH soundtouch IMPORTED_TARGET REQUIRED)
pkg_check_modules(LIBPORTAL libportal IMPORTED_TARGET)
pkg_check_modules(LIBPORTALQT libportal-qt6 IMPORTED_TARGET)

file(GLOB KCFG_FILES ${PROJECT_SOURCE_DIR}/src/contents/kcfg/*.kcfg)
file(GLOB KCFGC_FILES ${PROJECT_SOURCE_DIR}/src/contents/kcfg/*.kcfgc)

if(NOT WIN32)
    find_library(LIBZITACONVOLVER NAMES zita-convolver)
    find_path(LIBZITACONVOLVER_INCLUDE_DIRS NAMES zita-convolver.h)
endif()

add_subdirectory(src)

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)

include(CTest)

if(BUILD_TESTING)
    add_executable(hearing_profile_test util/tests/hearing_profile.cpp)
    target_include_directories(hearing_profile_test PRIVATE src)
    add_test(NAME hearing-profile COMMAND hearing_profile_test)

    add_executable(plugin_labels_test util/tests/plugin_labels.cpp)
    target_include_directories(plugin_labels_test PRIVATE src)
    target_link_libraries(plugin_labels_test PRIVATE PkgConfig::LIBNLOHMANNJSON)
    add_test(NAME plugin-labels COMMAND plugin_labels_test)

    if(WIN32)
        add_executable(windows_audio_queue_test util/tests/windows_audio_queue.cpp)
        target_include_directories(windows_audio_queue_test PRIVATE src)
        add_test(NAME windows-audio-queue COMMAND windows_audio_queue_test)
        set_tests_properties(windows-audio-queue PROPERTIES TIMEOUT 20)

        add_executable(windows_defaults_test util/tests/windows_defaults.cpp)
        target_include_directories(windows_defaults_test PRIVATE src)
        target_link_libraries(windows_defaults_test PRIVATE Qt6::Core)
        add_test(NAME windows-defaults COMMAND windows_defaults_test)

        # Manual integration test requiring an active Windows playback device.
        add_executable(windows_session_test util/tests/windows_session.cpp
            src/windows/audio_sessions.cpp src/windows/default_device.cpp src/windows/wasapi.cpp)
        target_compile_definitions(windows_session_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_include_directories(windows_session_test PRIVATE src)
        target_compile_options(windows_session_test PRIVATE -fexceptions)
        target_link_libraries(windows_session_test PRIVATE Qt6::Core ole32 uuid propsys runtimeobject avrt miniaudio winmm)
    endif()
endif()
