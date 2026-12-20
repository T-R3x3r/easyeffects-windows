// SPDX-License-Identifier: GPL-3.0-or-later
#include "default_device.hpp"
#include <windows.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include "cable.hpp"

namespace win_audio {

// Optional Windows policy interface, used only inside a dedicated process
// after confirmation. The official IMMDevice API supplies all readbacks.
// ABI reference: LizardByte/Sunshine, src/platform/windows/PolicyConfig.h.
struct EndpointPolicy : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE getMixFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE getDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE resetDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE setDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE getProcessingPeriod() = 0;
  virtual HRESULT STDMETHODCALLTYPE setProcessingPeriod() = 0;
  virtual HRESULT STDMETHODCALLTYPE getShareMode() = 0;
  virtual HRESULT STDMETHODCALLTYPE setShareMode() = 0;
  virtual HRESULT STDMETHODCALLTYPE getPropertyValue() = 0;
  virtual HRESULT STDMETHODCALLTYPE setPropertyValue() = 0;
  virtual HRESULT STDMETHODCALLTYPE setDefaultEndpoint(LPCWSTR endpoint, ERole role) = 0;
};

namespace {
using Microsoft::WRL::ComPtr;
constexpr CLSID clientID{0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
constexpr IID policyID{0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};

struct Apartment {
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  ~Apartment() {
    if (SUCCEEDED(initialized)) CoUninitialize();
  }
};

struct WindowsPolicy {
  Apartment apartment;
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<EndpointPolicy> policy;
  const EDataFlow flow;

  explicit WindowsPolicy(bool recording) : flow(recording ? eCapture : eRender) {
    if (FAILED(apartment.initialized) && apartment.initialized != RPC_E_CHANGED_MODE) return;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&devices)))) return;
    CoCreateInstance(clientID, nullptr, CLSCTX_INPROC_SERVER, policyID,
                     reinterpret_cast<void**>(policy.GetAddressOf()));
  }

  QString current(unsigned role) const {
    ComPtr<IMMDevice> device;
    LPWSTR raw = nullptr;
    if (!devices || FAILED(devices->GetDefaultAudioEndpoint(flow, static_cast<ERole>(role), &device)) ||
        FAILED(device->GetId(&raw))) return {};
    auto id = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return id;
  }

  bool available(const QString& id) const {
    ComPtr<IMMDevice> device;
    ComPtr<IMMEndpoint> endpoint;
    DWORD state = 0;
    EDataFlow direction;
    return devices && policy && !id.isEmpty() &&
           SUCCEEDED(devices->GetDevice(id.toStdWString().c_str(), &device)) &&
           SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE &&
           SUCCEEDED(device.As(&endpoint)) && SUCCEEDED(endpoint->GetDataFlow(&direction)) && direction == flow;
  }

  bool change(unsigned role, const QString& id) const {
    if (!available(id) || FAILED(policy->setDefaultEndpoint(id.toStdWString().c_str(), static_cast<ERole>(role)))) {
      return false;
    }
    for (int i = 0; i < 10; ++i) {
      if (current(role) == id) return true;
      QThread::msleep(15);
    }
    return current(role) == id;
  }
};

bool reply(char code) {
  DWORD sent = 0;
  return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), &code, 1, &sent, nullptr) && sent == 1;
}

// Wait on the parent-owned pipe. A broken pipe is also a request to
// restore. No service, scheduled task or startup entry is created.
template <typename Policy>
int hold(Policy& policy, HANDLE input, const QString& id, bool calls) {
  DefaultSelection transaction(policy);
  const auto result = transaction.apply(id, calls);
  if (result != SwitchResult::active) {
    reply(result == SwitchResult::alreadySelected ? 'S' : result == SwitchResult::restoreFailed ? 'E' : 'F');
    return result == SwitchResult::restoreFailed ? 2 : 0;
  }
  if (reply('A')) {
    char command;
    DWORD count = 0;
    ReadFile(input, &command, 1, &count, nullptr);
  }
  return transaction.restore() ? 0 : 2;
}

struct TestPolicy {
  std::array<QString, 3> roles{"test-console", "test-media", "test-calls"};
  bool available(const QString& id) const { return id.startsWith("test-"); }
  QString current(unsigned role) const { return roles.at(role); }
  bool change(unsigned role, const QString& id) {
    roles.at(role) = id;
    return true;
  }
};
}  // namespace

bool defaultDeviceInterfaceAvailable(bool recording) {
  WindowsPolicy policy(recording);
  return policy.available(policy.current(eMultimedia));
}

int runDefaultDeviceHelper() {
  const auto input = GetStdHandle(STD_INPUT_HANDLE);
  if (GetFileType(input) != FILE_TYPE_PIPE || GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_PIPE) return 1;
  QByteArray request;
  for (;;) {
    DWORD count = 0;
    char c = 0;
    if (!ReadFile(input, &c, 1, &count, nullptr) || count != 1 || request.size() > 4096) return 1;
    if (c == '\n') break;
    request.append(c);
  }
  if (request.size() <= 2 || !QByteArray("RP").contains(request[0]) ||
      !QByteArray("01").contains(request[1])) return 1;
  const bool recording = request[0] == 'R';
  const bool calls = request[1] == '1';
  const auto id = QString::fromUtf8(request.sliced(2));
  if (!qEnvironmentVariableIsEmpty("EE_WINDOWS_TEST")) {
    // All integration tests, including their subprocesses, use only
    // in-memory defaults. The real policy is never created in this branch.
    TestPolicy test;
    const auto original = test.roles;
    const auto result = hold(test, input, id, calls);
    return test.roles == original ? result : 2;
  }
  WindowsPolicy policy(recording);
  const auto devices = endpoints();
  if (!std::ranges::any_of(devices, [&](const Endpoint& device) {
        return device.id == id && device.capture == recording && !cableName(device.label).isEmpty();
      })) {
    reply('F');
    return 0;
  }
  return hold(policy, input, id, calls);
}

SwitchResult DefaultDevice::start(const QString& target, bool recording, bool calls) {
  if (worker || target.isEmpty() || target.contains('\n') || target.contains('\r')) return SwitchResult::unavailable;
  if (QStandardPaths::isTestModeEnabled() && qEnvironmentVariableIsEmpty("EE_WINDOWS_TEST")) {
    return SwitchResult::unavailable;
  }
  worker = std::make_unique<QProcess>();
  worker->start(QCoreApplication::applicationFilePath(), {"--windows-audio-guard"});
  QByteArray request;
  request.append(recording ? 'R' : 'P').append(calls ? '1' : '0').append(target.toUtf8()).append('\n');
  if (worker->waitForStarted(4000) && worker->write(request) == request.size() && worker->waitForReadyRead(5000)) {
    const auto code = worker->read(1);
    if (code == "A" && worker->state() == QProcess::Running) {
      endpoint = target;
      return SwitchResult::active;
    }
    const bool restored = stop();
    if (!restored || code == "E") return SwitchResult::restoreFailed;
    if (code == "S") return SwitchResult::alreadySelected;
    return SwitchResult::unavailable;
  }
  return stop() ? SwitchResult::unavailable : SwitchResult::restoreFailed;
}

bool DefaultDevice::stop() {
  if (!worker) return true;
  worker->closeWriteChannel();
  const bool finished = worker->state() == QProcess::NotRunning || worker->waitForFinished(5000);
  const bool restored = finished && worker->exitStatus() == QProcess::NormalExit && worker->exitCode() == 0;
  endpoint.clear();
  worker.reset();
  return restored;
}

bool DefaultDevice::exited() const {
  return worker && worker->state() == QProcess::NotRunning;
}
}  // namespace win_audio
