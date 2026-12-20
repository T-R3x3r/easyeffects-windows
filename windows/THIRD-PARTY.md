# Windows build notices

This is a modified version of [Easy Effects](https://github.com/wwmm/easyeffects) by Wellington Wallace and contributors. The Windows port, build changes and bundled patches in [this fork](https://github.com/T-R3x3r/easyeffects-windows) date from 20 December 2026. Easy Effects and the new port code are licensed under GPL-3.0-or-later. Original notices and copyright statements apply. No warranty is provided.

The Windows package includes independent plugin bundles and shared libraries. Their original terms still apply. See the accompanying `licenses` folder, the upstream source files, and the versions and patches recorded in [windows](https://github.com/T-R3x3r/easyeffects-windows/tree/master/windows). The dependencies are built or copied by `build.ps1`, `build.sh`, `fetch.py`, `stage_plugins.py` and `package.py`.

## Audio plugins and processing

| Component and source | Use and changes in this build |
| --- | --- |
| [LSP Plugins](https://github.com/lsp-plugins/lsp-plugins/releases/tag/1.2.37) | LGPL v3. LV2 effects and Windows plugin editors used by Easy Effects. |
| [Calf Studio Gear](https://github.com/calf-studio-gear/calf) | LGPL v2.1. Windows build changes, DSP and LV2 metadata without the GTK front end. |
| [x42 fat1.lv2](https://github.com/x42/fat1.lv2) | Pitch correction. GPL terms in COPYING. LV2 DSP only. |
| [MDA LV2](https://drobilla.net/software/mda-lv2.html) | Loudness. See the GPL, MIT and CC0 notices in LICENSES. Only the Loudness plugin and its metadata are packaged. |
| [ZamAudio](https://github.com/zamaudio/zam-plugins), [DPF](https://github.com/DISTRHO/DPF) and [Pugl](https://github.com/DISTRHO/pugl) | ZaMaximX2 and its Windows OpenGL editor. See COPYING, NOTICE.DPF and the DPF and Pugl notices. |
| [Rakarrack-plus](https://github.com/Stazed/rakarrack-plus) | Stereo harmonizer built with a Windows-specific wrapper and reduced LV2 manifest. See COPYING. |
| [zita-convolver](https://kokkinizita.linuxaudio.org/linuxaudio/) | GPL v3. Convolution library by Fons Adriaensen, built from source with the Windows CMake target. |
| [DeepFilterNet](https://github.com/Rikorose/DeepFilterNet) | MIT or Apache 2.0. LADSPA build modified to keep inference on the worker, stop the worker and join it before DLL unload. |
| [HushMic](https://github.com/Fovty/HushMic) and [DPDFNet](https://github.com/ceva-ip/DPDFNet) | HushMic denoiser under MIT or Apache 2.0 and Ceva's Apache 2.0 model. New Windows LADSPA adapter in `windows/dpdfnet`. The pinned model is embedded in the DLL. |
| [ONNX Runtime](https://github.com/microsoft/onnxruntime/releases/tag/v1.32.0) | MIT, Microsoft Corporation. Unmodified x64 CPU binaries and third-party notices. |

Exact revisions, archive URLs and SHA-256 values are in `windows/fetch.py`. Rust dependency versions are in `windows/DeepFilterNet.lock` and `windows/dpdfnet/Cargo.lock`. Changes to external sources are in `windows/patches` and `windows/rakarrack`. Upstream names identify the original components. Their authors do not maintain this Windows port.

## Runtime and build environment

- [Qt 6](https://www.qt.io/development/open-source-lgpl-obligations), [KDE Frameworks, Kirigami and Breeze](https://invent.kde.org/) supply the application runtime, QML modules, styles, icons and translations. Shared libraries and QML plugins are separate files. The open source licenses for the included modules apply, including GPL v3 and LGPL terms as applicable.
- [MSYS2 UCRT64](https://packages.msys2.org/), [MINGW-packages](https://github.com/msys2/MINGW-packages) and [MSYS2 source archives](https://repo.msys2.org/mingw/sources/) supply the compiler runtime and libraries, including miniaudio, FFTW, libebur128, LV2, Lilv, libbs2b, libmysofa, libsndfile, RNNoise, SoundTouch, SpeexDSP, WebRTC Audio Processing, libsamplerate, GSL and their dependencies. The inventory includes development packages as well as shipped components. The license directory can include additional notices for build tools.
- The [Microsoft Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files) runtime files for ONNX Runtime are supplied under Microsoft's terms. Windows system components remain part of the OS.
- [EarTrumpet](https://github.com/File-New-Project/EarTrumpet) documents the per-app endpoint selection interface used as a reference for the Windows implementation. [Sunshine](https://github.com/LizardByte/Sunshine/blob/master/src/platform/windows/PolicyConfig.h) documents the Windows default endpoint interface.

## Optional, separate VB-CABLE package

VB-CABLE is by VB-Audio, copyright Vincent Burel, and comes from [www.vb-cable.com](https://www.vb-cable.com/). VB-CABLE is a donationware, all participations are welcome. [Support the project or purchase licenses](https://vb-audio.com/Cable/).

The optional `VBCABLE_Driver_Pack46.zip` is the original unmodified package for independent installation. It is supplied alongside the app under [VB-Audio's own terms](https://vb-audio.com/Services/licensing.htm), separately from the GPL code. The ZIP includes the vendor readme and agreement. Professional distributors must check license requirements for deployments where end users cannot identify or support VB-CABLE. No paid cable variants are included. Easy Effects does not run the driver installer.

When redistributing binaries, provide the complete corresponding sources for the exact build, including modifications, scripts and applicable third-party sources, with all required notices. A link to the moving development branch alone is insufficient.
