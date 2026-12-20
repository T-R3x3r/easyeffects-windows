// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace win_audio {

inline constexpr unsigned sampleRate = 48000;
inline constexpr unsigned frames = 256;

struct Block {
  std::array<float, frames> left{}, right{};
  void read(const float* interleaved);
  void write(float* interleaved) const;
  void mix(const Block& other, float gain);
};

struct Endpoint {
  QString id;
  QString label;
  bool capture{};
  bool isDefault{};
  int rate{};
  int channels{};
  bool operator==(const Endpoint&) const = default;
};

struct Session {
  QString id;
  QString endpoint;
  QString name;
  QString binary;
  uint32_t pid{};
  bool active{};
  bool mute{};
  float volume{};
};

std::vector<Endpoint> endpoints();
std::vector<Session> sessions(const std::vector<Endpoint>& devices);
bool setVolume(const Session& session, float volume);
bool setMute(const Session& session, bool mute);
std::optional<QString> appEndpoint(uint32_t pid, bool capture);
QString routeApplication(uint32_t pid, bool capture, const QString& device);

struct Source {
  QString id;
  bool loopback = false;
  bool operator==(const Source&) const = default;
};

struct Route {
  std::vector<Source> sources;
  QString speakers;
  QString send;
  QString file;
  bool operator==(const Route&) const = default;
};

using Process = std::function<void(std::span<Block> sources, Block& player, Block& speakers, Block& send)>;

// One clock drives the whole graph. Every other endpoint has a bounded queue
// to absorb scheduling jitter and compensate for independent device clocks.
class Engine {
 public:
  Engine();
  ~Engine();
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;
  QString start(const Route& route, Process process);
  void stop();
  QString replaceFile(const QString& path);
  [[nodiscard]] bool fileFailed() const;
  [[nodiscard]] bool ended() const;
  [[nodiscard]] bool failed() const;
  [[nodiscard]] uint64_t processed() const;
  [[nodiscard]] uint64_t captured(size_t index) const;
  [[nodiscard]] uint64_t transmitted() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

}  // namespace win_audio
