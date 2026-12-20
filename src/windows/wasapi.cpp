// SPDX-License-Identifier: GPL-3.0-or-later
#include "wasapi.hpp"
#include <miniaudio/miniaudio.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include "audio_queue.hpp"

namespace win_audio {

void Block::read(const float* interleaved) {
  for (size_t i = 0; i < frames; ++i) {
    left[i] = interleaved[2 * i];
    right[i] = interleaved[2 * i + 1];
  }
}

void Block::write(float* interleaved) const {
  for (size_t i = 0; i < frames; ++i) {
    interleaved[2 * i] = std::isfinite(left[i]) ? std::clamp(left[i], -1.F, 1.F) : 0.F;
    interleaved[2 * i + 1] = std::isfinite(right[i]) ? std::clamp(right[i], -1.F, 1.F) : 0.F;
  }
}

void Block::mix(const Block& other, float gain) {
  for (size_t i = 0; i < frames; ++i) {
    left[i] += gain * other.left[i];
    right[i] += gain * other.right[i];
  }
}

struct Engine::Impl {
  struct Device {
    Impl* engine;
    ma_device handle{};
    ma_device_id id{};
    AudioQueue<8192> queue;
    std::atomic<uint64_t> captured{};
    bool initialized = false;
    bool master = false;
    bool secondary = false;

    explicit Device(Impl* owner) : engine(owner) {}
    ~Device() {
      if (initialized) {
        ma_device_uninit(&handle);
      }
    }

    static void callback(ma_device* handle, void* output, const void* input, ma_uint32 count) {
      auto& device = *static_cast<Device*>(handle->pUserData);
      auto& engine = *device.engine;
      auto* out = static_cast<float*>(output);
      auto* in = static_cast<const float*>(input);
      if (engine.closing || engine.lost || count != frames) {
        if (out) {
          std::fill_n(out, count * 2, 0.0F);
        }
        if (count != frames) {
          engine.lost = true;
        }
        return;
      }
      if (device.master) {
        if (in) device.captured.fetch_add(count, std::memory_order_relaxed);
        try {
          engine.processBlock(in, out);
        } catch (...) {
          // A plugin must never unwind into the WASAPI thread.
          engine.lost = true;
          if (out) {
            std::fill_n(out, count * 2, 0.0F);
          }
        }
      } else if (device.secondary) {
        device.queue.pop(out, count);
      } else if (in) {
        if (device.queue.push(in, count)) {
          device.captured.fetch_add(count, std::memory_order_relaxed);
        }
      }
    }

    ma_result open(const QString& name, ma_device_type type) {
      if (name.isEmpty() || name.size() >= qsizetype(std::size(id.wasapi))) {
        return MA_INVALID_ARGS;
      }
      std::copy_n(name.utf16(), name.size(), id.wasapi);
      auto config = ma_device_config_init(type);
      config.sampleRate = sampleRate;
      config.periodSizeInFrames = frames;
      config.periods = 3;
      config.wasapi.usage = ma_wasapi_usage_pro_audio;
      config.wasapi.noAutoStreamRouting = MA_TRUE;
      config.dataCallback = callback;
      config.pUserData = this;
      config.notificationCallback = [](const ma_device_notification* event) {
        auto& self = *static_cast<Device*>(event->pDevice->pUserData);
        if (event->type == ma_device_notification_type_stopped && !self.engine->closing) {
          self.engine->lost = true;
        }
      };
      if (type == ma_device_type_playback) {
        config.playback.pDeviceID = &id;
        config.playback.channels = 2;
        config.playback.format = ma_format_f32;
      } else {
        config.capture.pDeviceID = &id;
        config.capture.channels = 2;
        config.capture.format = ma_format_f32;
      }
      const auto result = ma_device_init(&engine->context, &config, &handle);
      initialized = result == MA_SUCCESS;
      return result;
    }
  };

  ma_context context{};
  bool initialized{};
  std::atomic<bool> closing{}, lost{}, eof{}, finished{};
  std::atomic<uint64_t> samples{};
  std::vector<std::unique_ptr<Device>> inputs;
  std::vector<Block> blocks;
  std::unique_ptr<Device> speakers, send;
  Process callback;
  ma_decoder decoder{};
  bool decoding{};
  AudioQueue<65536> fileQueue;
  std::jthread reader;

  ~Impl() {
    closing = true;
    // Stop the clock first. Its callback may still reference every other device.
    auto* clock = speakers ? speakers.get() : send ? send.get() : inputs.empty() ? nullptr : inputs.front().get();
    if (clock && clock->initialized) {
      ma_device_stop(&clock->handle);
    }
    speakers.reset();
    send.reset();
    inputs.clear();
    if (reader.joinable()) {
      reader.request_stop();
      reader.join();
    }
    if (decoding) {
      ma_decoder_uninit(&decoder);
    }
    if (initialized) {
      ma_context_uninit(&context);
    }
  }

  void readFile(std::stop_token token) {
    constexpr size_t chunk = 2048;
    std::array<float, 2 * chunk> data{};
    while (!token.stop_requested()) {
      ma_uint64 n = 0;
      const auto result = ma_decoder_read_pcm_frames(&decoder, data.data(), chunk, &n);
      if (result != MA_SUCCESS && result != MA_AT_END) {
        lost = true;
        return;
      }
      while (n && !fileQueue.push(data.data(), n)) {
        if (token.stop_requested()) {
          return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
      }
      if (result == MA_AT_END || n == 0) {
        eof = true;
        return;
      }
    }
  }

  void processBlock(const float* input, float* output) {
    std::array<float, frames * 2> scratch{};
    for (size_t i = 0; i < inputs.size(); ++i) {
      if (inputs[i]->master) {
        blocks[i].read(input);
      } else {
        inputs[i]->queue.pop(scratch.data(), frames);
        blocks[i].read(scratch.data());
      }
    }
    Block file, monitor, transmit;
    if (decoding) {
      if (fileQueue.pop(scratch.data(), frames, false) == 0 && eof) {
        finished = true;
      }
      file.read(scratch.data());
    }
    callback(blocks, file, monitor, transmit);
    if (speakers) {
      monitor.write(output);
    }
    if (send) {
      if (send->master) {
        transmit.write(output);
      } else {
        transmit.write(scratch.data());
        send->queue.push(scratch.data(), frames);
      }
    }
    samples.fetch_add(frames, std::memory_order_relaxed);
  }

  QString open(const Route& route, Process process) {
    callback = std::move(process);
    const auto api = ma_backend_wasapi;
    auto result = ma_context_init(&api, 1, nullptr, &context);
    if (result != MA_SUCCESS) {
      return QStringLiteral("WASAPI could not start. Check the Windows Audio service.");
    }
    initialized = true;
    if (!route.file.isEmpty()) {
      const auto config = ma_decoder_config_init(ma_format_f32, 2, sampleRate);
      if (ma_decoder_init_file_w(route.file.toStdWString().c_str(), &config, &decoder) != MA_SUCCESS) {
        return QStringLiteral("Unable to open this audio file. Try a WAV, MP3 or FLAC file.");
      }
      decoding = true;
      reader = std::jthread([this](std::stop_token token) { readFile(token); });
    }
    auto failure = [&result](const QString& name) {
      return QStringLiteral("%1 failed (%2). Check the device, shared mode and Windows privacy settings.")
          .arg(name, QString::fromUtf8(ma_result_description(result)));
    };
    blocks.resize(route.sources.size());
    for (const auto& source : route.sources) {
      auto& device = inputs.emplace_back(std::make_unique<Device>(this));
      result = device->open(source.id, source.loopback ? ma_device_type_loopback : ma_device_type_capture);
      if (result != MA_SUCCESS) {
        return failure(source.loopback ? QStringLiteral("Playback capture") : QStringLiteral("Audio input"));
      }
    }
    if (!route.send.isEmpty()) {
      send = std::make_unique<Device>(this);
      result = send->open(route.send, ma_device_type_playback);
      if (result != MA_SUCCESS) {
        return failure(QStringLiteral("Microphone destination"));
      }
    }
    if (!route.speakers.isEmpty()) {
      speakers = std::make_unique<Device>(this);
      result = speakers->open(route.speakers, ma_device_type_playback);
      if (result != MA_SUCCESS) {
        return failure(QStringLiteral("Playback device"));
      }
    }
    if (!speakers && !send && inputs.empty()) {
      return QStringLiteral("Choose an audio device first.");
    }
    Device* master = speakers ? speakers.get() : send ? send.get() : inputs.front().get();
    master->master = true;
    if (send && !send->master) {
      send->secondary = true;
      result = ma_device_start(&send->handle);
      if (result != MA_SUCCESS) {
        return failure(QStringLiteral("Microphone destination"));
      }
    }
    for (const auto& device : inputs) {
      if (!device->master) {
        result = ma_device_start(&device->handle);
        if (result != MA_SUCCESS) {
          return failure(QStringLiteral("Audio capture"));
        }
      }
    }
    result = ma_device_start(&master->handle);
    if (result != MA_SUCCESS) {
      return failure(QStringLiteral("Audio engine"));
    }
    return {};
  }
};

Engine::Engine() = default;
Engine::~Engine() = default;

QString Engine::start(const Route& route, Process process) {
  stop();
  auto next = std::make_unique<Impl>();
  auto error = next->open(route, std::move(process));
  if (error.isEmpty()) {
    impl = std::move(next);
  }
  return error;
}

void Engine::stop() {
  impl.reset();
}

bool Engine::ended() const {
  return impl && impl->finished.load();
}

bool Engine::failed() const {
  return impl && impl->lost.load();
}

uint64_t Engine::captured(size_t index) const {
  return impl && index < impl->inputs.size() ? impl->inputs[index]->captured.load() : 0;
}

uint64_t Engine::processed() const {
  return impl ? impl->samples.load() : 0;
}

}  // namespace win_audio
