// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <thread>
#include "windows/audio_queue.hpp"

namespace {
int errors = 0;

void check(bool valid, const char* message) {
  if (!valid) {
    std::cerr << message << '\n';
    ++errors;
  }
}

template <size_t n>
auto packet(size_t first) {
  std::array<float, 2 * n> result;
  for (size_t i = 0; i < n; ++i) {
    result[2 * i] = static_cast<float>(first + i);
    result[2 * i + 1] = -result[2 * i];
  }
  return result;
}

void exactReads() {
  win_audio::AudioQueue<8> queue;
  std::array<float, 16> result;
  check(queue.push(packet<6>(1).data(), 6), "First packet rejected");
  check(!queue.push(packet<3>(80).data(), 3), "Overrun replaced live frames");
  check(queue.pop(result.data(), 3, false) == 3, "Short first read");
  check(queue.push(packet<5>(7).data(), 5), "Failed wraparound write");
  check(queue.available() == 8, "Unexpected capacity");
  check(queue.pop(result.data(), 8, false) == 8 && result == packet<8>(4), "Wrong interleaving or wraparound");
  check(queue.push(packet<2>(55).data(), 2), "Short packet rejected");
  check(queue.pop(result.data(), 8, false) == 2, "Wrong final packet length");
  check(result[0] == 55 && result[3] == -56 && std::all_of(result.begin() + 4, result.end(), [](auto f) {
    return f == 0;
  }), "Underrun included stale samples");
}

void liveReads() {
  win_audio::AudioQueue<128> queue;
  std::array<float, 16> result;
  result.fill(1);
  queue.push(packet<16>(1).data(), 16);
  check(queue.pop(result.data(), 8) == 0 && result == std::array<float, 16>{} && queue.available() == 16,
        "Expected silence while priming");
  queue.push(packet<8>(17).data(), 8);
  check(queue.pop(result.data(), 8) == 8 && result == packet<8>(1), "Incorrect first block after priming");
  queue.push(packet<80>(25).data(), 80);
  queue.pop(result.data(), 8);
  check(queue.available() == 16 && result == packet<8>(81), "A delayed device did not catch up");
  queue.pop(result.data(), 8);
  queue.pop(result.data(), 8);
  check(result[2] > 97.99F && result[2] < 98.F && result[3] == -result[2], "Slow clock drift handling");
  queue.pop(result.data(), 8);
  check(queue.available() == 0 && result.back() == 0, "No silence on starvation");
  queue.push(packet<64>(1).data(), 64);
  queue.pop(result.data(), 8);
  check(result[2] > 2.F && result[2] < 2.01F && result[3] == -result[2], "Fast clock drift handling");
}

void concurrentAccess() {
  constexpr size_t frames = 100000;
  win_audio::AudioQueue<256> queue;
  std::jthread producer([&] {
    for (size_t i = 0; i < frames; i += 25) {
      auto data = packet<25>(i);
      while (!queue.push(data.data(), 25)) {
        std::this_thread::yield();
      }
    }
  });
  std::array<float, 62> received;
  for (size_t i = 0; i < frames;) {
    const auto count = queue.pop(received.data(), 31, false);
    if (!count) {
      std::this_thread::yield();
    }
    const auto expected = packet<31>(i);
    check(std::equal(received.begin(), received.begin() + 2 * count, expected.begin()), "Reordered stereo samples");
    i += count;
  }
  check(queue.available() == 0, "Frames left after draining the queue");
}
}  // namespace

int main() {
  exactReads();
  liveReads();
  concurrentAccess();
  return errors != 0;
}
