// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace win_audio {

// Single producer and single consumer. Each owns one monotonically increasing
// cursor. A full queue drops the incoming packet instead of blocking WASAPI.
template <size_t capacity>
class AudioQueue {
  static_assert(capacity != 0 && (capacity & (capacity - 1)) == 0);

 public:
  [[nodiscard]] size_t available() const {
    const auto r = readPos.load(std::memory_order_acquire);
    return writePos.load(std::memory_order_acquire) - r;
  }

  bool push(const float* src, size_t count) {
    const auto w = writePos.load(std::memory_order_relaxed);
    if (count > capacity - (w - readPos.load(std::memory_order_acquire))) {
      return false;
    }
    for (size_t i = 0; i < count; ++i) {
      auto& frame = data[(w + i) & (capacity - 1)];
      frame[0] = src[2 * i];
      frame[1] = src[2 * i + 1];
    }
    writePos.store(w + count, std::memory_order_release);
    return true;
  }

  // The actual sample rates of independently clocked devices differ by a few
  // ppm even when they have the same nominal rate. Correct slowly outside the
  // scheduling jitter band. Files use exact reads with no clock adjustment.
  size_t pop(float* dest, size_t count, bool live = true) {
    auto r = readPos.load(std::memory_order_relaxed);
    const auto w = writePos.load(std::memory_order_acquire);
    auto buffered = w - r;
    if (live && !primed) {
      if (buffered < 3 * count) {
        std::fill_n(dest, 2 * count, 0.0F);
        return 0;
      }
      primed = true;
    }
    if (live && buffered > 10 * count) {
      r = w - 3 * count;
      buffered = 3 * count;
      fraction = 0;
    }
    const double correction = !live ? 0.0 : buffered > 5 * count ? 0.002 : buffered < 2 * count ? -0.002 : 0.0;
    size_t i = 0;
    while (i < count && r < w) {
      const auto& a = data[r & (capacity - 1)];
      const auto& b = data[std::min(w - 1, r + 1) & (capacity - 1)];
      for (size_t ch = 0; ch < 2; ++ch) {
        dest[2 * i + ch] = a[ch] + static_cast<float>(fraction) * (b[ch] - a[ch]);
      }
      fraction += 1.0 + correction;
      const auto step = static_cast<size_t>(fraction);
      fraction -= static_cast<double>(step);
      r = std::min(w, r + step);
      ++i;
    }
    readPos.store(r, std::memory_order_release);
    if (i < count) {
      std::fill(dest + 2 * i, dest + 2 * count, 0.0F);
      fraction = 0;
      primed = false;
    }
    return i;
  }

 private:
  std::array<std::array<float, 2>, capacity> data{};
  alignas(64) std::atomic<uint64_t> readPos{};
  alignas(64) std::atomic<uint64_t> writePos{};
  double fraction{};
  bool primed{};
};

}  // namespace win_audio
