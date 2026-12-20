// SPDX-License-Identifier: GPL-3.0-or-later
// Manual integration test. Only act on a short-lived child of this test.
// No microphone, default endpoint changes or external sessions are involved.
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <QCoreApplication>
#include <QProcess>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include "windows/wasapi.hpp"
#include "windows/default_device.hpp"

namespace {
using Microsoft::WRL::ComPtr;
using namespace win_audio;

int silentChild() {
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDevice> target;
  ComPtr<IAudioClient> stream;
  ComPtr<IAudioRenderClient> writer;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
      FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &target)) ||
      FAILED(target->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(stream.GetAddressOf())))) return 1;
  WAVEFORMATEX* format = nullptr;
  if (FAILED(stream->GetMixFormat(&format))) return 2;
  const auto hr = stream->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
                                     1000000, 0, format, nullptr);
  CoTaskMemFree(format);
  if (FAILED(hr) || FAILED(stream->GetService(IID_PPV_ARGS(&writer)))) return 3;
  UINT32 count = 0;
  if (FAILED(stream->GetBufferSize(&count)) || FAILED(stream->Start())) return 4;
  for (int i = 0; i < 2000; ++i) {
    UINT32 occupied = 0;
    BYTE* output = nullptr;
    if (FAILED(stream->GetCurrentPadding(&occupied))) break;
    if (occupied < count && SUCCEEDED(writer->GetBuffer(count - occupied, &output))) {
      writer->ReleaseBuffer(count - occupied, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    if (i == 4) {
      std::puts("ready");
      std::fflush(stdout);
    }
    DWORD available = 0;
    if (!PeekNamedPipe(GetStdHandle(STD_INPUT_HANDLE), nullptr, 0, nullptr, &available, nullptr) || available) break;
    QThread::msleep(10);
  }
  stream->Stop();
  return 0;
}

// Exercise endpoint loopback only on a spare render device with no active
// sessions. Supply silence and count frames without inspecting or recording
// the mix. Do not select the default endpoint or any recording device.
int loopback() {
  const auto devices = endpoints();
  const auto streams = sessions(devices);
  for (const auto& device : devices) {
    if (device.capture || device.isDefault || std::ranges::any_of(streams, [&](const Session& session) {
          return session.endpoint == device.id && session.active;
        })) continue;

    // Drive the unused endpoint independently. Ignore input values and
    // write zeroes to all outputs, including the second transmit device.
    auto silence = [](std::span<Block>, Block&, Block& speakers, Block& send) {
      speakers = {};
      send = {};
    };
    Engine source;
    Route emitter;
    emitter.speakers = device.id;
    auto error = source.start(emitter, silence);
    if (!error.isEmpty()) {
      std::fprintf(stderr, "Cannot open spare endpoint. %s\n", qPrintable(error));
      continue;
    }
    auto verifyRoute = [&](const char* description, const QString& speakers, const QString& send) {
      Route route;
      route.sources.push_back({device.id, true});
      route.speakers = speakers;
      route.send = send;
      Engine engine;
      const auto problem = engine.start(route, silence);
      if (!problem.isEmpty()) {
        std::fprintf(stderr, "FAIL %s. %s\n", description, qPrintable(problem));
        return false;
      }
      auto complete = [&] {
        return engine.captured(0) >= sampleRate && engine.processed() >= sampleRate &&
               (send.isEmpty() || engine.transmitted() >= sampleRate);
      };
      for (int i = 0; i < 250 && !engine.failed() && !complete(); ++i) QThread::msleep(10);
      const bool success = !engine.failed() && !source.failed() && complete();
      std::printf("%s %s. Processed %llu, received %llu, sent %llu frames.\n",
                  success ? "PASS" : "FAIL", description,
                  static_cast<unsigned long long>(engine.processed()),
                  static_cast<unsigned long long>(engine.captured(0)),
                  static_cast<unsigned long long>(engine.transmitted()));
      engine.stop();
      return success;
    };
    bool success = verifyRoute("Input clock only", {}, {});
    const auto main = std::ranges::find_if(devices, [](const Endpoint& e) { return !e.capture && e.isDefault; });
    if (main != devices.end()) {
      success &= verifyRoute("Loopback with independent output", main->id, {});
      success &= verifyRoute("Transmit clock only", {}, main->id);
      const auto extra = std::ranges::find_if(devices, [&](const Endpoint& e) {
        return !e.capture && !e.isDefault && e.id != device.id &&
               std::ranges::none_of(streams, [&](const Session& s) { return s.endpoint == e.id && s.active; });
      });
      if (extra != devices.end()) success &= verifyRoute("Separate monitor and transmit clocks", main->id, extra->id);
    }
    source.stop();
    return success ? 0 : 1;
  }
  std::fprintf(stderr, "No spare playback device available for loopback testing.\n");
  return 2;
}

int verify(bool testAssignment) {
  QProcess child;
  child.start(QCoreApplication::applicationFilePath(), {"--silent-child"});
  if (!child.waitForReadyRead(5000) || child.readLine().trimmed() != "ready") {
    std::fprintf(stderr, "Cannot start the dedicated silent render session.\n");
    return 2;
  }
  const auto pid = uint32_t(child.processId());
  const auto devices = endpoints();
  auto ownSession = [&]() -> std::optional<Session> {
    for (const auto& session : sessions(devices)) {
      if (session.pid == pid && session.active) return session;
    }
    return {};
  };
  int failures = 0;
  auto check = [&](bool ok, const char* text) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", text);
    if (!ok) ++failures;
    return ok;
  };
  check(defaultDeviceInterfaceAvailable(false), "Read default playback endpoint and query optional policy interface");
  if (std::ranges::any_of(devices, [](const Endpoint& e) { return e.capture && e.isDefault; })) {
    check(defaultDeviceInterfaceAvailable(true), "Read default recording endpoint without opening a stream");
  }
  auto session = ownSession();
  if (check(session.has_value(), "Windows session enumeration")) {
    const auto copy = *session;
    check(setVolume(copy, 0.41F) && setMute(copy, true), "Change private session volume and mute");
    session = ownSession();
    check(session && std::abs(session->volume - 0.41F) < 0.001F && session->mute, "Read changed values");
    check(setMute(copy, copy.mute) && setVolume(copy, copy.volume), "Restore private session");
    auto previous = appEndpoint(pid, false);
    check(previous.has_value(), "Read per-app endpoint selection");
    if (testAssignment && previous && previous->isEmpty()) {
      // Only a test program with no previous override is eligible. Assign
      // the same endpoint it is already playing on, then remove the override.
      const auto error = routeApplication(pid, false, copy.endpoint);
      if (!error.isEmpty()) std::fprintf(stderr, "%s\n", qPrintable(error));
      check(error.isEmpty(), "Select the test app's current endpoint explicitly");
      auto selected = appEndpoint(pid, false);
      check(selected && selected->compare(copy.endpoint, Qt::CaseInsensitive) == 0, "Verify device by endpoint ID");
      const auto removed = routeApplication(pid, false, {});
      check(removed.isEmpty() && appEndpoint(pid, false) == previous, "Remove only the test app's explicit choice");
    }
  }
  check(!routeApplication(GetCurrentProcessId(), false, {}).isEmpty(), "Refuse to move the host");
  check(!routeApplication(0, false, {}).isEmpty(), "Refuse to move system sounds");
  child.write("exit\n");
  child.waitForBytesWritten(1000);
  check(child.waitForFinished(4000) && child.exitCode() == 0, "Silent session shutdown");
  return failures ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  const auto result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(result)) return 2;
  const auto args = app.arguments();
  const auto code = args.contains("--silent-child") ? silentChild() :
                    args.contains("--loopback") ? loopback() : verify(args.contains("--test-assignment"));
  CoUninitialize();
  return code;
}
