// SPDX-License-Identifier: GPL-3.0-or-later
#include "wasapi.hpp"
#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <QFileInfo>
#include <algorithm>
#include <cmath>

namespace win_audio {
namespace {
using Microsoft::WRL::ComPtr;

struct Apartment {
  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ~Apartment() {
    if (SUCCEEDED(initialized)) {
      CoUninitialize();
    }
  }
};

auto enumerator() {
  ComPtr<IMMDeviceEnumerator> devices;
  CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices));
  return devices;
}

QString takeString(wchar_t* value) {
  const auto result = QString::fromWCharArray(value);
  CoTaskMemFree(value);
  return result;
}

QString idOf(IMMDevice* device) {
  wchar_t* id = nullptr;
  return device && SUCCEEDED(device->GetId(&id)) ? takeString(id) : QString{};
}

QString nameOf(IMMDevice* device) {
  // PKEY_Device_FriendlyName (declared but not defined by some MinGW SDKs).
  constexpr PROPERTYKEY friendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
  ComPtr<IPropertyStore> store;
  PROPVARIANT value{};
  QString name;
  if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store)) &&
      SUCCEEDED(store->GetValue(friendlyName, &value)) && value.vt == VT_LPWSTR) {
    name = QString::fromWCharArray(value.pwszVal);
  }
  PropVariantClear(&value);
  return name;
}

QString binaryOf(DWORD pid) {
  if (pid == 0) {
    return {};
  }
  const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) {
    return {};
  }
  wchar_t buffer[4096];
  DWORD length = std::size(buffer);
  QString path;
  if (QueryFullProcessImageNameW(process, 0, buffer, &length)) {
    path = QString::fromWCharArray(buffer, length);
  }
  CloseHandle(process);
  return QFileInfo(path).fileName();
}

template <class Visitor>
bool visit(IMMDeviceEnumerator* devices, const QString& id, Visitor visitor) {
  ComPtr<IMMDevice> device;
  ComPtr<IAudioSessionManager2> manager;
  ComPtr<IAudioSessionEnumerator> items;
  int count = 0;
  if (!devices || FAILED(devices->GetDevice(id.toStdWString().c_str(), &device)) ||
      FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(manager.GetAddressOf()))) ||
      FAILED(manager->GetSessionEnumerator(&items)) || FAILED(items->GetCount(&count))) {
    return false;
  }
  for (int i = 0; i < count; ++i) {
    ComPtr<IAudioSessionControl> control;
    ComPtr<IAudioSessionControl2> session;
    ComPtr<ISimpleAudioVolume> volume;
    LPWSTR instance = nullptr;
    DWORD pid = 0;
    AudioSessionState state;
    if (FAILED(items->GetSession(i, &control)) || FAILED(control.As(&session)) || FAILED(control.As(&volume)) ||
        FAILED(session->GetProcessId(&pid)) || pid == GetCurrentProcessId() ||
        FAILED(session->GetState(&state)) || state == AudioSessionStateExpired ||
        FAILED(session->GetSessionInstanceIdentifier(&instance))) {
      continue;
    }
    const auto key = takeString(instance);
    if (visitor(key, pid, state, volume.Get())) {
      return true;
    }
  }
  return false;
}

// Optional, explicit per-application endpoint selection. The two Windows
// versions expose the same method at slot 19 after IInspectable. Query the
// known interfaces only and fall back to the Volume Mixer when unavailable.
// ABI reference: File-New-Project/EarTrumpet, Interop/MMDeviceAPI.
struct AudioPolicy : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE addContextVolume() = 0;
  virtual HRESULT STDMETHODCALLTYPE removeContextVolume() = 0;
  virtual HRESULT STDMETHODCALLTYPE addRinger() = 0;
  virtual HRESULT STDMETHODCALLTYPE removeRinger() = 0;
  virtual HRESULT STDMETHODCALLTYPE setGroupGain() = 0;
  virtual HRESULT STDMETHODCALLTYPE getGroupGain() = 0;
  virtual HRESULT STDMETHODCALLTYPE getActiveGroup() = 0;
  virtual HRESULT STDMETHODCALLTYPE getGroups() = 0;
  virtual HRESULT STDMETHODCALLTYPE getContext() = 0;
  virtual HRESULT STDMETHODCALLTYPE setGroupMute() = 0;
  virtual HRESULT STDMETHODCALLTYPE getGroupMute() = 0;
  virtual HRESULT STDMETHODCALLTYPE setRinger() = 0;
  virtual HRESULT STDMETHODCALLTYPE getRinger() = 0;
  virtual HRESULT STDMETHODCALLTYPE setChatApp() = 0;
  virtual HRESULT STDMETHODCALLTYPE resetChatApp() = 0;
  virtual HRESULT STDMETHODCALLTYPE getChatApp() = 0;
  virtual HRESULT STDMETHODCALLTYPE getChatApps() = 0;
  virtual HRESULT STDMETHODCALLTYPE addChatContext() = 0;
  virtual HRESULT STDMETHODCALLTYPE removeChatContext() = 0;
  virtual HRESULT STDMETHODCALLTYPE setEndpoint(UINT32 pid, EDataFlow flow, ERole role, HSTRING device) = 0;
};

}  // namespace

std::vector<Endpoint> endpoints() {
  Apartment com;
  auto devices = enumerator();
  std::vector<Endpoint> result;
  if (!devices) {
    return result;
  }
  for (auto flow : {eRender, eCapture}) {
    ComPtr<IMMDeviceCollection> collection;
    ComPtr<IMMDevice> preferred;
    devices->GetDefaultAudioEndpoint(flow, eMultimedia, &preferred);
    const auto current = idOf(preferred.Get());
    UINT count = 0;
    if (FAILED(devices->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) ||
        FAILED(collection->GetCount(&count))) {
      continue;
    }
    for (UINT n = 0; n < count; ++n) {
      ComPtr<IMMDevice> device;
      if (FAILED(collection->Item(n, &device))) {
        continue;
      }
      Endpoint endpoint;
      endpoint.id = idOf(device.Get());
      if (endpoint.id.isEmpty()) {
        continue;
      }
      endpoint.label = nameOf(device.Get());
      endpoint.capture = flow == eCapture;
      endpoint.isDefault = endpoint.id == current;
      ComPtr<IAudioClient> stream;
      WAVEFORMATEX* format = nullptr;
      if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                     reinterpret_cast<void**>(stream.GetAddressOf()))) &&
          SUCCEEDED(stream->GetMixFormat(&format))) {
        endpoint.rate = format->nSamplesPerSec;
        endpoint.channels = format->nChannels;
        CoTaskMemFree(format);
      }
      result.push_back(std::move(endpoint));
    }
  }
  std::ranges::sort(result, {}, &Endpoint::id);
  return result;
}

std::vector<Session> sessions(const std::vector<Endpoint>& devices) {
  Apartment com;
  auto all = enumerator();
  std::vector<Session> result;
  for (const auto& device : devices) {
    visit(all.Get(), device.id, [&](const QString& id, DWORD pid, AudioSessionState state, ISimpleAudioVolume* volume) {
      BOOL mute = false;
      float level = 0;
      if (FAILED(volume->GetMute(&mute)) || FAILED(volume->GetMasterVolume(&level))) {
        return false;
      }
      const auto binary = binaryOf(pid);
      auto name = QFileInfo(binary).completeBaseName();
      if (name.isEmpty()) {
        name = pid ? QStringLiteral("Process %1").arg(pid) : QStringLiteral("System sounds");
      }
      result.push_back({id, device.id, name, binary, pid, state == AudioSessionStateActive, !!mute, level});
      return false;
    });
  }
  return result;
}

bool setVolume(const Session& session, float value) {
  Apartment com;
  return std::isfinite(value) && visit(enumerator().Get(), session.endpoint,
      [&](const QString& id, DWORD pid, AudioSessionState, ISimpleAudioVolume* volume) {
        return id == session.id && pid == session.pid &&
               SUCCEEDED(volume->SetMasterVolume(std::clamp(value, 0.0F, 1.0F), nullptr));
      });
}

bool setMute(const Session& session, bool state) {
  Apartment com;
  return visit(enumerator().Get(), session.endpoint,
      [&](const QString& id, DWORD pid, AudioSessionState, ISimpleAudioVolume* volume) {
        return id == session.id && pid == session.pid && SUCCEEDED(volume->SetMute(state, nullptr));
      });
}

QString routeApplication(uint32_t pid, bool capture, const QString& device) {
  if (pid == 0 || pid == GetCurrentProcessId()) {
    return QStringLiteral("This session cannot be moved.");
  }
  constexpr IID ids[] = {
      {0xab3d4648, 0xe242, 0x459f, {0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24}},
      {0x2a59116d, 0x6c4f, 0x45e0, {0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58}}};
  const auto initialized = RoInitialize(RO_INIT_SINGLETHREADED);
  ComPtr<AudioPolicy> policy;
  HSTRING className = nullptr;
  constexpr wchar_t name[] = L"Windows.Media.Internal.AudioPolicyConfig";
  auto hr = WindowsCreateString(name, std::size(name) - 1, &className);
  if (SUCCEEDED(hr)) {
    for (const auto& iid : ids) {
      hr = RoGetActivationFactory(className, iid, reinterpret_cast<void**>(policy.GetAddressOf()));
      if (SUCCEEDED(hr)) {
        break;
      }
    }
  }
  WindowsDeleteString(className);
  HSTRING target = nullptr;
  if (SUCCEEDED(hr) && !device.isEmpty()) {
    const auto path = QStringLiteral("\\\\?\\SWD#MMDEVAPI#") + device +
        (capture ? QStringLiteral("#{2eef81be-33fa-4800-9670-1cd474972c3f}")
                 : QStringLiteral("#{e6327cad-dcec-4949-ae8a-991e976a79d2}"));
    hr = WindowsCreateString(path.toStdWString().c_str(), path.size(), &target);
  }
  for (const auto role : {eMultimedia, eConsole}) {
    if (SUCCEEDED(hr) && policy) {
      hr = policy->setEndpoint(pid, capture ? eCapture : eRender, role, target);
    }
  }
  policy.Reset();
  WindowsDeleteString(target);
  if (SUCCEEDED(initialized)) {
    RoUninitialize();
  }
  return FAILED(hr) ? QStringLiteral("Windows could not move this app (0x%1). Use the Volume Mixer instead.")
                          .arg(uint32_t(hr), 8, 16, QLatin1Char('0')) : QString{};
}

}  // namespace win_audio
