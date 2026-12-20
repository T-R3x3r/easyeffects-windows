# Easy Effects for Windows

An unofficial x64 port of [Easy Effects](https://github.com/wwmm/easyeffects) 8.3.3, based on [dbfbd9a](https://github.com/wwmm/easyeffects/commit/dbfbd9a59d8b46d691174aa0a0cffc228158ba42). The Windows changes began on 20 December 2026. This fork keeps the original Qt Quick / Kirigami interface, input and output chains, plugin controls, preset format and spectrum display. Windows Core Audio and WASAPI replace PipeWire on Windows. Linux builds still use PipeWire.

## Run it

Get the installer or portable ZIP from [Windows releases](https://github.com/T-R3x3r/easyeffects-windows/releases). To verify a download, run `Get-FileHash .\EasyEffects-Setup-x64.exe -Algorithm SHA256` in PowerShell in your download folder, substituting the ZIP name if needed. Compare the result with the matching line in the release's `SHA256SUMS.txt`.

Use Windows 11 x64. Run `EasyEffects-Setup-x64.exe` for a per-user installation, or extract **the entire** `EasyEffects-Windows-x64.zip` and open `EasyEffects\EasyEffects.exe`. Keep its DLLs, plugins and data beside it. The portable and installed versions use the same per-user settings. These are unsigned development builds.

**Try it first with a file.** Choose **Output → Add effect → Equalizer**. Open **Routing → Playback**, select your speakers or headphones under **Listen on**, then choose **Open audio** and select a WAV, MP3 or FLAC file. Return to **Output effects**. Move a band, or switch **Effects** off and on to compare. No virtual device is required for this. You can also use **Routing → Test signal** at low volume.

Audio capture starts off. **Stop all** on the routing page stops audio devices, file playback and test signals. The **Effects** button bypasses processing while audio keeps flowing. Routes only start on launch if you explicitly enable **Resume routes on startup**. File playback, test signals and headphone monitoring never resume automatically.

## Process desktop sound

[WASAPI loopback](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording) copies a playback device's mix. Audio still plays at the original device. Use a separate path to avoid hearing the dry and processed signals together. The app rejects direct feedback loops.

### With a virtual cable

A virtual cable gives you an intermediate playback device even on a laptop with just one pair of speakers. The standard **VB-CABLE** driver by **VB-Audio** is an independent optional package. It is donationware from [www.vb-cable.com](https://www.vb-cable.com/). Donations and license purchases are welcome. Read [VB-Audio’s terms](https://vb-audio.com/Services/licensing.htm) before use, particularly for professional deployment.

Use **Routing → Set up a virtual cable** for the original ZIP and vendor site. If you choose to install it, extract the entire `Optional\VBCABLE_Driver_Pack46.zip`, review the vendor readme, run `VBCABLE_Setup_x64.exe` as administrator and reboot. Check your Windows playback and recording defaults after installing a driver. The Easy Effects setup and uninstaller do not install or remove drivers. Starting a route leaves Windows defaults alone. Changing them requires a separate confirmation.

1. In **Routing → Playback**, explicitly choose your physical headphones or speakers under **Listen on**.
2. Under **Capture from**, select **Loopback · CABLE Input** or choose **Use detected virtual cable** when available. Turn on **Process playback**. Alternatively, capture **Input · CABLE Output**. The app can match the playback side automatically when there is one unambiguous cable pair.
3. For selected apps, play something in the app, then use **Players → App device** to route it to the loopback device. Alternatively, set the app's output to **CABLE Input** in Windows **Volume Mixer**.
4. For apps that follow the Windows default, choose **Use for Windows apps…** and review the confirmation. If the shortcut is unavailable, choose **CABLE Input** as the default output in Windows Sound settings. For a manual switch, choose the physical device again in Windows before you close Easy Effects to get direct sound back.

The cable's **Input** is a Windows playback device. Its **Output** is a Windows recording device. One path through the cable is enough. Leave Windows' own **Listen to this device** option off.

### Temporary Windows defaults

The optional **Use for Windows apps…** shortcut appears on a running route with a detected cable pair. Explicitly select a physical device under **Listen on** or **Microphone** first. Confirm the cable name and choose whether to include the default for calls. The change is per-user. It affects apps that follow Windows defaults, including apps opened later. Apps with their own device choices can still bypass it.

Use **Restore Windows default**, stop that route, or quit Easy Effects to restore the previous devices. Hiding the window with the background service enabled keeps audio active. This choice never resumes on startup. A second Easy Effects process waits on a private pipe while a temporary default is active so it can also attempt to restore the devices if the main app terminates unexpectedly.

This option uses an undocumented Windows interface. If the previous device is disconnected, Windows shuts down, or both processes terminate together, you may need to select your devices again in **Sound settings**. Easy Effects leaves later manual changes alone. The Windows Volume Mixer saves separate per-app choices independently.

### With a spare playback device

Send an application to an unused playback endpoint in **Volume Mixer**. In Easy Effects, use **Loopback** for that endpoint under **Capture from** and choose a different, audible endpoint under **Listen on**. Enable **Process playback**. An endpoint that disappears when unplugged cannot be used. Muting the source in software may also mute the captured signal.

Windows saves per-app device choices. Use **App device → Use Windows default** to clear a choice or **Bypass effects** to go straight to your physical device. Restart the affected app if it keeps using its old device. Some apps choose an endpoint directly. Use their settings in that case. The in-app device selector uses an undocumented Windows interface that may vary by OS build. Windows **Volume Mixer** remains available independently.

## Process your microphone

1. On **Input**, add an effect such as **Noise Reduction** or **Gate**.
2. In **Routing → Microphone**, select the physical microphone and enable **Process microphone**. Windows must allow desktop apps to access the microphone.
3. For local listening, wear headphones, start with a low monitor volume and enable **Monitor with headphones**. Leave monitoring off when using loudspeakers.
4. To send processed audio to a call or recording, choose the playback end of a virtual cable under **Send audio to**. In the receiving app select that cable's recording end as its microphone. Set **Apps record from** to that recording end if using the **Recorders** device menu. To offer it to apps using the Windows default, review **Use for Windows apps…** on the Microphone tab.
5. Use **Include processed playback** only when you want to share your desktop mix too. Turn **Process microphone** off to share just the playback mix. While sharing, headphone monitoring is mixed after the output effects to avoid sending the mic twice. Keep the receiving call out of the mix to avoid echo.

By default, an effect’s external sidechain can reuse a source you have already enabled. To let detectors or presets open other recording devices, enable **Allow effects to open additional sidechain inputs**. Echo cancellation uses a loopback reference from the listening device.

Use two independent paths for simultaneous desktop capture and microphone export. Never send processed audio back to a device you are capturing. The app checks endpoint IDs and common cable pairs, but cannot detect every external mixer or physical connection.

## Presets, settings and limitations

- Enable **Preferences → Experimental Features → Global shortcuts** to use **Ctrl+Shift+F9** for bypass, **Ctrl+Shift+F10** for microphone monitoring and **Ctrl+Shift+F11** for playback sharing. Use headphones for monitoring and select a microphone destination before sharing. Switching destinations turns sharing off.
- **Presets** saves and loads the upstream JSON format. Imported presets referencing impulse responses or noise models also need their original files. Set up per-device autoload rules again on Windows because WASAPI endpoint IDs differ from Linux node names.
- Settings live under `%LOCALAPPDATA%\easyeffects`. Presets, impulses and user models use `%APPDATA%\easyeffects`. Uninstall preserves them.
- Processing is stereo float at 48 kHz in 256-frame blocks. Shared mode converts device formats. Independent devices add buffering and can drift. Virtual cables and some effects add latency. The footer shows the effects’ reported delay, excluding device and cable buffering.
- All 33 effects have their regular Easy Effects controls. For a separate plugin window, enable **Preferences → Experimental Features → Native window of effects**, then choose **Show native window** on a supported effect. The 11 LSP effects and the ZaMaximX2 Maximizer include Windows editors. Close the editor to sync parameter changes back to Easy Effects. The Maximizer editor uses OpenGL.
- Linux-only plugin windows, PipeWire graph tools, Linux portals and Linux device profiles are unavailable on Windows.
- Windows exclusive-mode and protected streams may be unavailable to loopback. Windows does not provide a built-in Easy Effects virtual microphone or transparent system insert. The routing instructions above are required for other apps.
- If a device disconnects, select an available device and click **Refresh**. Check Windows shared mode, the Volume Mixer and microphone privacy settings if audio does not start. If **Listen on** follows the Windows default, make sure that default is different from the capture device.

## Build from source

Start in a short checkout path without spaces on an NTFS volume. Some upstream Makefiles use unquoted paths. The packaged app itself supports paths with spaces.

Install Git for Windows, Python 3.11 or newer, Visual Studio 2022 with the Desktop development with C++ workload and x64 redistributable files, and stable Rust with the `x86_64-pc-windows-msvc` toolchain. Use a current Windows PowerShell or PowerShell 7 shell with `git`, `python`, `cargo`, `curl.exe` and `tar.exe` on PATH. The build downloads several gigabytes and needs room for the toolchain and intermediate objects.

```powershell
git -c core.longpaths=true clone https://github.com/T-R3x3r/easyeffects-windows.git
Set-Location easyeffects-windows
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\windows\build.ps1 -Jobs 3
```

The script verifies the MSYS2 base archive, installs the UCRT64 dependencies in `build\msys64`, downloads pinned effect sources, applies the Windows patches, compiles the plugins and app, runs tests, and packages `dist\EasyEffects`, a ZIP, an NSIS installer and SHA-256 checksums. Existing output folders are preserved. A subsequent build uses a timestamped subdirectory. MSYS2 is rolling release, so toolchain versions may differ. The exact package inventory is written to `build\msys-packages.txt`.

- `-NativeTest` uses the Windows Qt platform and tests the embedded LV2 editor windows in a desktop session. The default tests run offscreen.
- `-SourceBundle` collects the sources matching a clean Git build alongside the binaries.
- `-WasapiTest` adds a silent integration test using the default playback device. It needs a working Windows audio service and an active output.
- `-SkipPlugins` reuses a complete previous plugin build. `-SkipInstaller` omits NSIS.
- `-WithoutCable` omits the independent optional VB-Audio ZIP.
- `-MsysRoot C:\msys64` uses an existing prepared MSYS2 installation. Run `bash windows/build.sh dependencies` in its UCRT64 shell first. Only the default private installation is bootstrapped automatically.
- If the MSVC redistributable directory is elsewhere, set `VCToolsRedistDir` to the MSVC redistributable version directory containing `x64\Microsoft.VC*.CRT`.

The compiler maps local paths in diagnostics to relative paths. Packaging stops if it finds the checkout, home directory, Cargo directory or toolchain prefix in a staged file. When upgrading an existing build from before this change, rebuild the plugins in a fresh build directory so object files with old paths are discarded.

To check the portable build after extraction run

```powershell
python windows/check.py dist/EasyEffects --native --wasapi
```

The test harness removes development directories from PATH, uses a Qt test profile, checks the controls and bypass for each effect, imports a generated impulse, checks preset restoration, and sends commands to a running test instance. Logs and app-window images are saved under `build\windows-check`. The optional WASAPI test processes generated data and writes silence to the playback device. The test suite does not record your microphone or change the Windows defaults. It runs the default switching and rollback checks with simulated devices, including the subprocess that handles restoration.

### Checking per-app controls

Run `./build/w/bin/windows_session_test.exe` from an MSYS2 UCRT64 shell with the built DLLs on PATH. It creates a separate silent child with a nonpersistent playback session. It checks enumeration, mute, volume and the availability of the Windows endpoint interface. Passing `--test-assignment` additionally assigns the child to its current output, reads back the endpoint ID and removes the assignment. It only does this when the test program has no prior multimedia override. It never routes other applications. A separate `--loopback` mode counts frames from a silent WASAPI stream on a spare non-default output with no active sessions. It ignores all sample values and skips recording devices. With enough available outputs it exercises capture, monitoring and transmission with separate clocks.

## Source and notices

The package includes `licenses\SOURCES.txt` with the build revision, external sources and package versions. To collect corresponding sources for a clean build, run `python windows/source_bundle.py dist/EasyEffects` from its matching Git checkout. This requires the original build inputs, Rust crate cache and MSYS2 keyring. It downloads about 1.5 GB of signed MSYS2 source packages. The resulting ZIP also includes the application source, build scripts, pinned effect sources, model and Rust crate archives. The independently supplied VB-Audio ZIP stays separate from the source bundle.

[Windows fork and build scripts](https://github.com/T-R3x3r/easyeffects-windows) · [Upstream](https://github.com/wwmm/easyeffects) · [Third-party notices](THIRD-PARTY.md)

Easy Effects is copyright Wellington Wallace and the Easy Effects contributors. The fork is distributed under the GNU General Public License, version 3 or later. See `LICENSE` in the source or `LICENSE.txt` in the package. External components retain their own licenses. This port is maintained independently of upstream.
