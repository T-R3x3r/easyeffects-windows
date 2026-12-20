/**
 * Copyright © 2017-2026 Wellington Wallace
 *
 * This file is part of Easy Effects.
 *
 * Easy Effects is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Easy Effects is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Easy Effects. If not, see <https://www.gnu.org/licenses/>.
 */

#include "local_client.hpp"
#include <qlocalsocket.h>
#include <qobject.h>
#include <qstandardpaths.h>
#include <QDir>
#include <QHash>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include "pipeline_type.hpp"
#include "tags_local_server.hpp"
#include "util.hpp"

LocalClient::LocalClient(QObject* parent) : QObject(parent), client(std::make_unique<QLocalSocket>(this)) {
#ifndef _WIN32
  auto sys_path =
      std::filesystem::exists("/.flatpak-info") ? QStandardPaths::TempLocation : QStandardPaths::RuntimeLocation;

  auto path = QStandardPaths::writableLocation(sys_path) + "/" + tags::local_server::server_name;
#else
  const auto path = QStringLiteral("EasyEffects-%1%2")
                        .arg(qHash(QDir::homePath(), 0))
                        .arg(QStandardPaths::isTestModeEnabled() ? "-test" : "");
#endif

  client->connectToServer(path);

  if (!client->waitForConnected()) {
    util::debug("Could not connect to the local server");
  }
}

void LocalClient::sendCommand(const char* data) {
#ifdef _WIN32
  // An overlapped pipe write can be cancelled if the secondary process
  // exits immediately. Wait until the primary has consumed this request.
  QByteArray message(data);
  if (!message.endsWith('\n')) message.append('\n');
  client->write(message);
  client->flush();
  if (client->bytesAvailable() || client->waitForReadyRead(2000)) {
    client->readAll();
  } else {
    util::warning("The Easy Effects service did not acknowledge the command.");
  }
#else
  client->write(data);
  client->flush();
#endif
}

void LocalClient::show_window() {
  sendCommand(tags::local_server::show_window);
}

void LocalClient::hide_window() {
  sendCommand(tags::local_server::hide_window);
}

void LocalClient::quit_app() {
  sendCommand(tags::local_server::quit_app);
}

void LocalClient::load_preset(PipelineType pipeline_type, std::string preset_name) {
  auto msg = std::format("{}:{}:{}\n", tags::local_server::load_preset,
                         (pipeline_type == PipelineType::input ? "input" : "output"), preset_name);

  sendCommand(msg.c_str());
}

void LocalClient::setMicrophoneMonitoring(const bool& state) {
  auto msg = std::format("{}:{}\n", tags::local_server::microphone_monitoring, static_cast<int>(state));

  sendCommand(msg.c_str());
}

auto LocalClient::getMicrophoneMonitoring() -> QString {
  client->write(tags::local_server::get_microphone_monitoring);
  client->flush();

  if (client->bytesAvailable() || client->waitForReadyRead(2000)) {
    return QString::fromUtf8(client->readAll());
  }

  return "";
}

void LocalClient::toggleMicrophoneMonitoring() {
  sendCommand(tags::local_server::toggle_microphone_monitoring);
}

void LocalClient::setAudioSharing(const bool& state) {
  auto msg = std::format("{}:{}\n", tags::local_server::audio_sharing, static_cast<int>(state));

  sendCommand(msg.c_str());
}

auto LocalClient::getAudioSharing() -> QString {
  client->write(tags::local_server::get_audio_sharing);
  client->flush();

  if (client->bytesAvailable() || client->waitForReadyRead(2000)) {
    return QString::fromUtf8(client->readAll());
  }

  return "";
}

void LocalClient::toggleAudioSharing() {
  sendCommand(tags::local_server::toggle_audio_sharing);
}

void LocalClient::setGlobalBypass(const bool& state) {
  auto msg = std::format("{}:{}\n", tags::local_server::global_bypass, static_cast<int>(state));

  sendCommand(msg.c_str());
}

auto LocalClient::getGlobalBypass() -> QString {
  client->write(tags::local_server::get_global_bypass);
  client->flush();

  if (client->bytesAvailable() || client->waitForReadyRead(2000)) {
    return QString::fromUtf8(client->readAll());
  }

  return "";
}

void LocalClient::toggleGlobalBypass() {
  sendCommand(tags::local_server::toggle_global_bypass);
}

auto LocalClient::getLastLoadedPreset(PipelineType pipeline_type) -> QString {
  auto msg = std::format("{}:{}\n", tags::local_server::get_last_loaded_preset,
                         (pipeline_type == PipelineType::input ? "input" : "output"));

  client->write(msg.c_str());
  client->flush();

  if (client->bytesAvailable() || client->waitForReadyRead(2000)) {
    return QString::fromUtf8(client->readAll());
  }

  return "";
}
