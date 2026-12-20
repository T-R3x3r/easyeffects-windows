// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio_manager.hpp"
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <array>
#include <optional>
#include "audio_graph.hpp"
#include "cable.hpp"
#include "default_device.hpp"
#include "db_manager.hpp"
#include "effects_base.hpp"
#include "output_level.hpp"
#include "presets_manager.hpp"
#include "spectrum.hpp"
#include "tags_pipewire.hpp"

namespace pw {

namespace {
using namespace win_audio;

QVariantList deviceList(const std::vector<Endpoint>& devices, std::optional<bool> capture) {
  QVariantList list;
  for (const auto& device : devices) {
    if (capture && device.capture != *capture) {
      continue;
    }
    QString label = device.label;
    if (!capture) {
      label = (device.capture ? Manager::tr("Input · ") : Manager::tr("Loopback · ")) + label;
    }
    if (device.isDefault) {
      label += Manager::tr(" (default)");
    }
    list.append(QVariantMap{{"id", device.id}, {"label", label}, {"capture", device.capture},
                            {"rate", device.rate}, {"channels", device.channels}});
  }
  return list;
}

}  // namespace

struct Manager::State {
  QSettings config{QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/windows.ini",
                   QSettings::IniFormat};
  EffectsBase *input = nullptr, *output = nullptr;
  TestSignals* generator = nullptr;
  std::vector<Endpoint> devices;
  QHash<uint, Session> sessions;
  QHash<QString, uint> ids;
  uint lastId = 0;
  bool sidechains = config.value("sidechains", false).toBool();
  bool resume = config.value("resume", false).toBool();
  bool playback = resume && config.value("playback", false).toBool();
  bool microphone = resume && config.value("microphone", false).toBool();
  QString feed = config.value("feed").toString();
  QString send = config.value("send").toString();
  QString micReturn = config.value("micReturn").toString();
  QString lastOutput, lastInput, file, status, error, appMessage, sidechainWarning;
  QTimer deferred, poll, check;
  std::mutex mutex;
  Graph graph;
  std::array<DefaultDevice, 2> defaults;
  QString defaultWarning;
  std::optional<Route> active;
  Engine engine;

  const Endpoint* pair(const Endpoint* source) const {
    if (!source) return nullptr;
    const auto tag = cableName(source->label);
    if (tag.isEmpty()) return nullptr;
    const Endpoint* match = nullptr;
    for (const auto& device : devices) {
      if (device.capture == source->capture || cableName(device.label) != tag) continue;
      if (match) return nullptr;  // Ambiguous. Require the user's choice.
      match = &device;
    }
    return match;
  }

  const Endpoint* appOutput() const {
    const auto* source = find(feed);
    return source && source->capture ? pair(source) : source;
  }

  const Endpoint* find(const QString& id) const {
    const auto it = std::ranges::find(devices, id, &Endpoint::id);
    return it != devices.end() ? &*it : nullptr;
  }
};

Manager::Manager(QObject* parent) : QObject(parent), model_nodes(this), d(std::make_unique<State>()) {
  d->deferred.setSingleShot(true);
  connect(&d->deferred, &QTimer::timeout, this, &Manager::configure);
  connect(&d->poll, &QTimer::timeout, this, &Manager::refresh);
  connect(&d->check, &QTimer::timeout, this, [this] {
    for (bool recording : {false, true}) {
      if (d->defaults[recording].exited()) restoreDefault(recording);
    }
    if (d->engine.failed()) {
      d->engine.stop();
      d->active.reset();
      d->file.clear();
      reconcileDefaults();
      d->error = tr("An audio device stopped. Check your devices, then click Refresh to reconnect.");
      d->status = tr("Stopped");
      Q_EMIT statusChanged();
    } else if (d->engine.fileFailed()) {
      stopFile();
      d->appMessage = tr("Unable to decode the rest of the audio file.");
      Q_EMIT appMessageChanged();
    } else if (d->engine.ended()) {
      stopFile();
    }
  });
}

Manager::~Manager() {
  stop();
}

void Manager::start(EffectsBase* input, EffectsBase* output, TestSignals* generator) {
  d->input = input;
  d->output = output;
  d->generator = generator;
  const bool testing = QStandardPaths::isTestModeEnabled();
  if (testing) {
    d->playback = d->microphone = d->resume = d->sidechains = false;
    d->feed.clear();
    d->send.clear();
    d->micReturn.clear();
    DbMain::setShowTrayIcon(false);
    DbMain::setXdgGlobalShortcuts(false);
    DbMain::setBypass(false);
    DbStreamOutputs::setUseDefaultOutputDevice(true);
    DbStreamInputs::setUseDefaultInputDevice(true);
    DbStreamOutputs::setPlugins({});
    DbStreamInputs::setPlugins({});
  }
  if (testing || !d->config.contains("initialized")) {
    // Start on the effect controls with room for the Windows navigation
    // labels. After the first run the user's saved size takes precedence.
    if (const auto* screen = QGuiApplication::primaryScreen()) {
      const auto available = screen->availableGeometry().size();
      DbMain::setWidth(testing ? 1024 : std::clamp(available.width() - 48, 640, 1050));
      DbMain::setHeight(testing ? 720 : std::clamp(available.height() - 96, 480, 740));
    }
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    DbStreamInputs::setVisiblePage(1);
    DbStreamInputs::setListenToMicVolume(0.15);
    d->config.setValue("initialized", true);
  }
  DbTestSignals::setEnable(false);
  DbStreamInputs::setListenToMic(false);
  if (!d->resume) DbStreamOutputs::setLinkToVirtualSource(false);
  connect(generator, &TestSignals::testingChanged, this, &Manager::schedule);
  connect(DbTestSignals::self(), &DbTestSignals::enableChanged, this, &Manager::schedule);
  connect(DbStreamInputs::self(), &DbStreamInputs::listenToMicChanged, this, &Manager::schedule);
  connect(DbStreamInputs::self(), &DbStreamInputs::listenToMicVolumeChanged, this, &Manager::schedule);
  connect(DbStreamInputs::self(), &DbStreamInputs::listenToMicIncludesOutputEffectsChanged, this, &Manager::schedule);
  connect(DbStreamOutputs::self(), &DbStreamOutputs::linkToVirtualSourceChanged, this, &Manager::schedule);

  auto outputChanged = [this] { onDeviceChanged(true); };
  auto inputChanged = [this] { onDeviceChanged(false); };
  connect(DbStreamOutputs::self(), &DbStreamOutputs::useDefaultOutputDeviceChanged, this, outputChanged);
  connect(DbStreamOutputs::self(), &DbStreamOutputs::outputDeviceChanged, this, outputChanged);
  connect(DbStreamInputs::self(), &DbStreamInputs::useDefaultInputDeviceChanged, this, inputChanged);
  connect(DbStreamInputs::self(), &DbStreamInputs::inputDeviceChanged, this, inputChanged);

  refresh();
  configure();
  d->poll.start(2500);
  d->check.start(150);
}

void Manager::stop() {
  d->poll.stop();
  d->deferred.stop();
  d->check.stop();
  for (auto& guard : d->defaults) guard.stop();
  d->engine.stop();
  d->active.reset();
  d->graph = {};
  d->input = d->output = nullptr;
  d->generator = nullptr;
}

void Manager::lock() {
  d->mutex.lock();
}

void Manager::unlock() {
  d->mutex.unlock();
}

void Manager::schedule() {
  if (d->input) {
    d->deferred.start(0);
  }
}

void Manager::rebuild() {
  // Unlike endpoint settings, plugin removal cannot be coalesced. The caller
  // is about to destroy the old plugins, so retire the old graph right now.
  if (d->input) {
    configure();
  }
}

void Manager::configure() {
  d->deferred.stop();
  Route route;
  Graph graph;
  QString problem;
  d->sidechainWarning.clear();
  const auto* speakers = d->find(DbStreamOutputs::outputDevice());
  const auto* mic = d->find(DbStreamInputs::inputDevice());
  const auto* feed = d->find(d->feed);
  const auto* send = d->find(d->send);
  const auto monitor = DbStreamInputs::listenToMic();
  const bool useMic = d->microphone || monitor;
  const bool play = d->playback || monitor || !d->file.isEmpty() || d->generator->testing() || DbTestSignals::enable();
  const bool sharing = DbStreamOutputs::linkToVirtualSource() && play && !d->send.isEmpty();
  const bool transmit = (d->microphone || sharing) && !d->send.isEmpty();

  if (play && (!speakers || speakers->capture)) {
    problem = tr("Select an available playback device.");
  } else if (d->playback && !feed) {
    problem = tr("Choose a device to capture audio from.");
  } else if (useMic && (!mic || !mic->capture)) {
    problem = tr("Select an available microphone.");
  } else if (transmit && (!send || send->capture)) {
    problem = tr("The microphone destination is unavailable.");
  } else if (d->playback && feedback(feed, speakers)) {
    problem = tr("Choose different devices for playback capture and listening to avoid feedback.");
  } else if (transmit && ((useMic && feedback(mic, send)) || (d->playback && feedback(feed, send)) ||
                          (play && send == speakers))) {
    problem = tr("The microphone destination would feed audio back into this route. Choose another device.");
  } else if (monitor && feedback(mic, speakers)) {
    problem = tr("Choose a separate device for microphone monitoring to avoid feedback.");
  }

  auto source = [&](const Endpoint* endpoint) -> int {
    if (!endpoint) {
      return -1;
    }
    const Source item{endpoint->id, !endpoint->capture};
    const auto it = std::ranges::find(route.sources, item);
    if (it != route.sources.end()) {
      return static_cast<int>(it - route.sources.begin());
    }
    route.sources.push_back(item);
    return static_cast<int>(route.sources.size()) - 1;
  };

  if (problem.isEmpty() && (play || useMic)) {
    route.file = d->file;
    if (play) {
      route.speakers = speakers->id;
    }
    if (transmit) {
      route.send = send->id;
    }
    if (useMic) {
      graph.microphone = source(mic);
    }
    if (d->playback) {
      graph.feed = source(feed);
    }
    graph.generator = d->generator;
    graph.listenGain = monitor ? static_cast<float>(DbStreamInputs::listenToMicVolume()) : 0.F;
    // When sharing, mix the microphone into the monitor after processing.
    // Including it before the output chain would send the mic twice.
    graph.monitorBeforeEffects = !sharing && DbStreamInputs::listenToMicIncludesOutputEffects();
    graph.sendPlayback = sharing;
    graph.sendMicrophone = d->microphone;

    auto chain = [&](EffectsBase& effects, const QStringList& order, Graph::Chain& stages) {
      auto add = [&](PluginBase* plugin) {
        if (!plugin || !plugin->packageInstalled) {
          return;
        }
        if (plugin->rate != sampleRate || plugin->n_samples != frames) {
          plugin->rate = sampleRate;
          plugin->n_samples = frames;
          plugin->setup();
          if (plugin->enable_probe) {
            plugin->update_probe_links();
            connect(plugin, &PluginBase::probeDeviceChanged, this, &Manager::schedule, Qt::UniqueConnection);
          }
        }
        int sidechain = -1;
        if (plugin->enable_probe && plugin->name == QStringLiteral("echo_canceller")) {
          sidechain = source(speakers);
        } else if (plugin->probe_device) {
          const auto* probe = plugin->probe_device->isEmpty() ? mic : d->find(*plugin->probe_device);
          // A preset with an external sidechain must not open another
          // recording device implicitly. Existing sources may be reused.
          if ((useMic && mic == probe) || (d->playback && feed == probe) || d->sidechains) {
            sidechain = source(probe);
          }
          if (sidechain < 0) {
            d->sidechainWarning = probe ? tr("Enable external sidechain inputs in Routing to use this effect's detector.")
                                        : tr("Select an available sidechain input in the effect settings.");
          }
        }
        stages.push_back({plugin, sidechain});
      };
      if (!DbMain::bypass()) {
        auto& plugins = effects.get_plugins_map();
        for (const auto& name : order) {
          const auto it = plugins.find(name);
          if (it != plugins.end()) {
            add(it->second.get());
          }
        }
      }
      add(effects.output_level.get());
      add(effects.spectrum.get());
    };
    if (useMic) {
      chain(*d->input, DbStreamInputs::plugins(), graph.inputs);
    }
    if (play) {
      chain(*d->output, DbStreamOutputs::plugins(), graph.outputs);
    }
  }

  const bool wanted = problem.isEmpty() && (play || useMic);
  if (!wanted || route != d->active || d->engine.failed()) {
    // Don't wait for the WASAPI thread while holding the callback mutex.
    d->engine.stop();
    d->active.reset();
  }
  {
    std::lock_guard guard(d->mutex);
    d->graph = std::move(graph);
  }
  if (wanted && !d->active) {
    const bool silent = QStandardPaths::isTestModeEnabled();
    problem = d->engine.start(route, [this, silent](std::span<Block> src, Block& player, Block& out, Block& tx) {
      std::unique_lock guard(d->mutex, std::try_to_lock);
      if (guard.owns_lock()) {
        d->graph.process(src, player, out, tx);
        if (silent) {
          out = {};
          tx = {};
        }
      }
    });
    if (problem.isEmpty()) {
      d->active = std::move(route);
    }
  }
  reconcileDefaults();
  d->error = problem;
  if (!problem.isEmpty()) {
    d->status = tr("Stopped");
  } else if (!running()) {
    d->status = tr("Ready");
  } else {
    QStringList active;
    if (d->playback) active << tr("Playback");
    if (useMic) active << tr("Microphone");
    if (sharing) active << tr("Sharing playback");
    if (!d->file.isEmpty()) active << fileName();
    if (d->generator->testing() || DbTestSignals::enable()) active << tr("Test signal");
    d->status = active.join(QStringLiteral(" + ")) + tr(" · 48 kHz");
  }
  Q_EMIT statusChanged();
}

bool Manager::canPlayTest() const {
  const auto* device = d->find(DbStreamOutputs::outputDevice());
  return device && !device->capture && d->error.isEmpty();
}

QVariantList Manager::playbackDevices() const { return deviceList(d->devices, false); }
QVariantList Manager::recordingDevices() const { return deviceList(d->devices, true); }
QVariantList Manager::sources() const { return deviceList(d->devices, {}); }
QString Manager::feed() const { return d->feed; }
QString Manager::sendTo() const { return d->send; }
QString Manager::micReturn() const { return d->micReturn; }
QString Manager::appMessage() const { return d->appMessage; }
bool Manager::playback() const { return d->playback; }
bool Manager::microphone() const { return d->microphone; }
bool Manager::resumeRoutes() const { return d->resume; }
bool Manager::allowSidechains() const { return d->sidechains; }
QString Manager::sidechainWarning() const { return d->sidechainWarning; }
uint64_t Manager::processedFrames() const { return d->engine.processed(); }

QUrl Manager::cablePackage() const {
  const auto file = QCoreApplication::applicationDirPath() + "/Optional/VBCABLE_Driver_Pack46.zip";
  return QFileInfo::exists(file) ? QUrl::fromLocalFile(file) : QUrl{};
}

QString Manager::suggestedCable() const {
  for (const auto& device : d->devices) {
    if (!device.capture && !cableName(device.label).isEmpty() && device.id != d->send &&
        device.id != DbStreamOutputs::outputDevice() && d->pair(&device)) return device.id;
  }
  return {};
}

QVariantMap Manager::playbackCable() const {
  const auto* target = d->appOutput();
  if (!d->playback || !outputActive() || !target || target->capture || !d->pair(target)) return {};
  return {{"id", target->id}, {"label", target->label}};
}

QVariantMap Manager::recordingCable() const {
  const auto* target = d->find(d->micReturn);
  if (!running() || d->active->send.isEmpty() || !target || !target->capture ||
      d->pair(d->find(d->active->send)) != target) return {};
  return {{"id", target->id}, {"label", target->label}};
}

bool Manager::temporaryPlayback() const { return !d->defaults[0].target().isEmpty(); }
bool Manager::temporaryRecording() const { return !d->defaults[1].target().isEmpty(); }
QString Manager::defaultWarning() const { return d->defaultWarning; }

void Manager::switchDefault(bool recording, const QString& confirmed, bool includeCalls) {
  // A stale confirmation must never apply to a new route. A device that
  // follows the Windows default would feed its own signal back into the app.
  if (d->deferred.isActive()) configure();
  const auto available = recording ? recordingCable() : playbackCable();
  const bool followsDefault = recording ? DbStreamInputs::useDefaultInputDevice()
                                        : DbStreamOutputs::useDefaultOutputDevice();
  if (confirmed.isEmpty() || available.value("id").toString() != confirmed || followsDefault ||
      d->defaults[recording].target() == confirmed || QStandardPaths::isTestModeEnabled()) {
    d->appMessage = tr("Choose a specific physical device and start the virtual cable route first.");
    Q_EMIT appMessageChanged();
    return;
  }
  d->defaultWarning.clear();
  const auto result = d->defaults[recording].start(confirmed, recording, includeCalls);
  switch (result) {
    case SwitchResult::active:
      d->appMessage = tr("Windows default changed for this session. Some apps need to be restarted.");
      break;
    case SwitchResult::alreadySelected:
      d->appMessage = tr("This cable is already the Windows default. Your existing choice will be preserved.");
      break;
    case SwitchResult::unavailable:
      d->appMessage = tr("Windows could not switch this device. Choose it manually in Sound settings.");
      break;
    case SwitchResult::restoreFailed:
      d->defaultWarning = tr("Check your default devices in Windows Sound settings. The switch could not be verified.");
      break;
  }
  if (d->defaultWarning.isEmpty()) Q_EMIT appMessageChanged();
  Q_EMIT statusChanged();
  refresh();
}

void Manager::restoreDefault(bool recording) {
  auto& guard = d->defaults[recording];
  if (guard.target().isEmpty()) return;
  if (!guard.stop()) {
    d->defaultWarning = tr("Could not restore a previous Windows device. Check your defaults in Sound settings.");
  }
  Q_EMIT statusChanged();
}

void Manager::reconcileDefaults() {
  const auto& output = d->defaults[0].target();
  const auto& input = d->defaults[1].target();
  if (!output.isEmpty() && (DbStreamOutputs::useDefaultOutputDevice() ||
                            playbackCable().value("id").toString() != output)) restoreDefault(false);
  if (!input.isEmpty() && (DbStreamInputs::useDefaultInputDevice() ||
                           recordingCable().value("id").toString() != input)) restoreDefault(true);
}

bool Manager::running() const { return d->active.has_value(); }
bool Manager::outputActive() const { return d->active && !d->active->speakers.isEmpty(); }
bool Manager::inputActive() const { return d->active && d->graph.microphone >= 0; }
QString Manager::status() const { return d->status; }
QString Manager::error() const { return d->error; }
QString Manager::fileName() const { return QFileInfo(d->file).fileName(); }

void Manager::saveRoutes() {
  d->config.setValue("feed", d->feed);
  d->config.setValue("send", d->send);
  d->config.setValue("micReturn", d->micReturn);
  d->config.setValue("resume", d->resume);
  d->config.setValue("sidechains", d->sidechains);
  d->config.setValue("playback", d->playback);
  d->config.setValue("microphone", d->microphone);
  Q_EMIT routingChanged();
  schedule();
}

void Manager::setFeed(const QString& value) {
  if (d->feed != value) {
    d->feed = value;
    saveRoutes();
  }
}

void Manager::setSendTo(const QString& value) {
  if (d->send != value) {
    d->send = value;
    const auto* match = d->pair(d->find(value));
    d->micReturn = match ? match->id : QString{};
    // A previous choice to share the desktop must not carry over to a
    // different call or recording destination.
    DbStreamOutputs::setLinkToVirtualSource(false);
    saveRoutes();
  }
}

void Manager::setMicReturn(const QString& value) {
  if (d->micReturn != value) {
    d->micReturn = value;
    saveRoutes();
  }
}

void Manager::setPlayback(bool enabled) {
  if (d->playback != enabled) {
    d->playback = enabled;
    saveRoutes();
  }
}

void Manager::setMicrophone(bool enabled) {
  if (!enabled) {
    DbStreamInputs::setListenToMic(false);
  }
  if (d->microphone != enabled) {
    d->microphone = enabled;
    saveRoutes();
  }
}

void Manager::setAllowSidechains(bool enabled) {
  if (d->sidechains != enabled) {
    d->sidechains = enabled;
    saveRoutes();
  }
}

void Manager::setResumeRoutes(bool enabled) {
  if (d->resume != enabled) {
    d->resume = enabled;
    saveRoutes();
  }
}

void Manager::playFile(const QUrl& url) {
  if (url.isLocalFile()) {
    const auto file = url.toLocalFile();
    if (outputActive()) {
      const auto error = d->engine.replaceFile(file);
      if (!error.isEmpty()) {
        d->appMessage = error;
        Q_EMIT appMessageChanged();
        return;
      }
      d->active->file = file;
    }
    d->file = file;
    schedule();
  }
}

void Manager::stopFile() {
  if (d->active && !d->active->file.isEmpty()) {
    d->engine.replaceFile({});
    d->active->file.clear();
  }
  d->file.clear();
  schedule();
}

void Manager::stopAll() {
  d->playback = d->microphone = false;
  d->file.clear();
  d->generator->endTest();
  DbStreamOutputs::setLinkToVirtualSource(false);
  DbTestSignals::setEnable(false);
  DbStreamInputs::setListenToMic(false);
  saveRoutes();
  configure();
}

void Manager::onDeviceChanged(bool output) {
  auto& previous = output ? d->lastOutput : d->lastInput;
  auto current = output ? DbStreamOutputs::outputDevice() : DbStreamInputs::inputDevice();
  const auto useDefault = output ? DbStreamOutputs::useDefaultOutputDevice() : DbStreamInputs::useDefaultInputDevice();
  const auto preferred = output ? defaultOutputDeviceName : defaultInputDeviceName;
  if (useDefault && current != preferred) {
    if (output) {
      DbStreamOutputs::setOutputDevice(preferred);
    } else {
      DbStreamInputs::setInputDevice(preferred);
    }
    return;
  }
  if (current != previous) {
    if (!previous.isEmpty() && DbMain::resetBypassOnDeviceChange()) {
      DbMain::setBypass(false);
    }
    previous = current;
    if (!current.isEmpty() && d->find(current)) {
      presets::Manager::self().autoload(output ? PipelineType::output : PipelineType::input, current, "WASAPI");
    }
  }
  schedule();
}

void Manager::refresh() {
  auto devices = endpoints();
  if (devices != d->devices) {
    d->devices = std::move(devices);
    defaultOutputDeviceName.clear();
    defaultInputDeviceName.clear();
    for (const auto& device : d->devices) {
      if (device.isDefault) {
        (device.capture ? defaultInputDeviceName : defaultOutputDeviceName) = device.id;
      }
    }
    // A user-selected replacement takes precedence over the temporary
    // route. The guard will leave any already changed roles untouched.
    if (temporaryPlayback() && defaultOutputDeviceName != d->defaults[0].target()) restoreDefault(false);
    if (temporaryRecording() && defaultInputDeviceName != d->defaults[1].target()) restoreDefault(true);
    Q_EMIT devicesChanged();
    onDeviceChanged(true);
    onDeviceChanged(false);
  } else if (sender() != &d->poll) {
    schedule();
  }
  updateSessions();
}

void Manager::updateSessions() {
  QSet<QString> keys;
  auto publish = [&](const QString& key, NodeInfo& info) {
    keys.insert(key);
    const bool present = d->ids.contains(key);
    if (!present) {
      d->ids.insert(key, ++d->lastId);
    }
    info.id = info.serial = d->ids.value(key);
    if (present) {
      model_nodes.update_info(info);
    } else {
      model_nodes.append(info);
    }
  };
  namespace media = tags::pipewire::media_class;
  for (const auto& device : d->devices) {
    NodeInfo info;
    info.name = device.id;
    info.description = device.label;
    info.media_class = device.capture ? media::source : media::sink;
    info.device_route_description = info.device_route_name = "WASAPI";
    info.rate = std::max(device.rate, 1);
    info.format = "F32";
    info.n_input_ports = device.capture ? 0 : 2;
    info.n_output_ports = device.capture ? 2 : 0;
    info.device_id = d->ids.value(device.id, d->lastId + 1);
    publish(device.id, info);
  }
  const auto* playbackEndpoint = d->appOutput();
  d->sessions.clear();
  for (auto& session : sessions(d->devices)) {
    const auto* endpoint = d->find(session.endpoint);
    if (!endpoint) {
      continue;
    }
    NodeInfo info;
    info.device_id = d->ids.value(session.endpoint);
    info.name = info.description = info.app_name = session.name;
    info.media_name = endpoint->label;
    info.media_class = endpoint->capture ? media::input_stream : media::output_stream;
    info.app_process_id = QString::number(session.pid);
    info.app_process_binary = session.binary;
    info.state = session.active ? PW_NODE_STATE_RUNNING : PW_NODE_STATE_IDLE;
    info.rate = std::max(endpoint->rate, 1);
    info.format = "WASAPI";
    info.volume = session.volume;
    info.mute = session.mute;
    info.n_volume_channels = std::max(endpoint->channels, 1);
    info.connected = endpoint->capture ? inputActive() && !d->active->send.isEmpty() && endpoint->id == d->micReturn
                                       : outputActive() && d->playback && endpoint == playbackEndpoint;
    publish(session.endpoint + '/' + session.id, info);
    d->sessions.insert(info.id, std::move(session));
  }
  for (auto it = d->ids.begin(); it != d->ids.end();) {
    if (keys.contains(it.key())) {
      ++it;
    } else {
      model_nodes.remove_by_id(it.value());
      it = d->ids.erase(it);
    }
  }
}

void Manager::setNodeMute(uint serial, bool state) {
  const auto it = d->sessions.constFind(serial);
  if (it != d->sessions.cend() && setMute(it.value(), state)) {
    auto info = model_nodes.get_node_by_id(serial);
    info.mute = state;
    model_nodes.update_info(info);
  }
}

void Manager::setNodeVolume(uint serial, uint, float value) {
  const auto it = d->sessions.constFind(serial);
  if (it != d->sessions.cend() && setVolume(it.value(), value)) {
    auto info = model_nodes.get_node_by_id(serial);
    info.volume = std::clamp(value, 0.F, 1.F);
    model_nodes.update_info(info);
  }
}

void Manager::routeStream(uint id, bool enable, bool reset) {
  const auto it = d->sessions.constFind(id);
  if (it == d->sessions.cend()) {
    return;
  }
  const auto* device = d->find(it->endpoint);
  if (!device) {
    return;
  }
  const bool input = device->capture;
  const auto* playbackEndpoint = d->appOutput();
  const auto target = reset ? QString{} : input ? (enable ? d->micReturn : DbStreamInputs::inputDevice())
                         : !enable ? DbStreamOutputs::outputDevice() : playbackEndpoint ? playbackEndpoint->id : QString{};
  const auto* selected = d->find(target);
  if (!reset && (!selected || selected->capture != input)) {
    d->appMessage = input ? tr("Select the recording end of a virtual cable in Audio routing first.")
                          : tr("Choose a loopback playback device in Audio routing or move the app in Volume Mixer.");
  } else if (enable && (!running() || (input ? d->active->send.isEmpty() : !d->playback))) {
    d->appMessage = tr("Start the corresponding route before moving an app.");
  } else {
    d->appMessage = routeApplication(it->pid, input, target);
    if (d->appMessage.isEmpty()) {
      d->appMessage = tr("Windows saved the app device. Restart the app if it hasn't moved.");
      QTimer::singleShot(200, this, &Manager::updateSessions);
    }
  }
  Q_EMIT appMessageChanged();
}

void Manager::connectStreamOutput(uint id) { routeStream(id, true); }
void Manager::connectStreamInput(uint id) { routeStream(id, true); }
void Manager::disconnectStream(uint id) { routeStream(id, false); }
void Manager::resetStream(uint id) { routeStream(id, false, true); }

}  // namespace pw
