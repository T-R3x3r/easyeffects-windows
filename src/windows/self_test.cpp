// SPDX-License-Identifier: GPL-3.0-or-later
#include "self_test.hpp"
#include <QApplication>
#include <QDir>
#include <QWidget>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQuickWindow>
#include <QQuickItem>
#include <QStandardPaths>
#include <QTimer>
#include <QDataStream>
#include <QTemporaryDir>
#include <QUuid>
#include <atomic>
#include <cmath>
#include <numbers>
#include <sndfile.h>
#include "easyeffects_db_equalizer.h"
#include "easyeffects_db_convolver.h"
#include "easyeffects_db_deepfilternet.h"
#include "audio_graph.hpp"
#include "default_device.hpp"
#include "db_manager.hpp"
#include "effects_base.hpp"
#include "presets_manager.hpp"
#include "tags_plugin_name.hpp"

// Block only the test thread, never the audio callback. Plugins create their
// external instances on a private worker, so wait behind the queued setup.
struct WindowsPluginTest {
  static void writeBalance(PluginBase& plugin, float value) {
    plugin.lv2_wrapper->set_control_port_value("bal", value);
  }

  static bool prepare(PluginBase& plugin) {
    plugin.rate = win_audio::sampleRate;
    plugin.n_samples = win_audio::frames;
    plugin.setup();
    QMetaObject::invokeMethod(plugin.baseWorker, [] {}, Qt::BlockingQueuedConnection);
    return plugin.packageInstalled && (!plugin.lv2_wrapper || plugin.lv2_wrapper->has_instance());
  }
};

namespace win_audio {
namespace {
void waitForEvents(int ms) {
  QEventLoop loop;
  QTimer::singleShot(ms, &loop, &QEventLoop::quit);
  loop.exec();
}
Block sine(size_t position) {
  Block result;
  for (size_t i = 0; i < frames; ++i) {
    const auto t = 2.0 * std::numbers::pi * static_cast<double>(position + i) / sampleRate;
    result.left[i] = static_cast<float>(0.12 * std::sin(1000 * t));
    result.right[i] = static_cast<float>(0.08 * std::sin(750 * t));
  }
  return result;
}

double energy(const Block& block) {
  double total = 0;
  for (size_t i = 0; i < frames; ++i) {
    total += block.left[i] * block.left[i] + block.right[i] * block.right[i];
  }
  return total;
}

bool writeCompressed(const QString& path, int format) {
  SF_INFO info{};
  info.samplerate = 44100;
  info.channels = 2;
  info.format = format;
  SNDFILE* file = sf_wchar_open(path.toStdWString().c_str(), SFM_WRITE, &info);
  if (!file) return false;
  std::array<float, 2 * frames> data{};
  bool ok = true;
  for (size_t n = 0; n < 128; ++n) {
    auto signal = sine(n * frames);
    signal.write(data.data());
    if (sf_writef_float(file, data.data(), frames) != frames) ok = false;
  }
  return sf_close(file) == 0 && ok;
}

bool writeWave(const QString& path, bool impulse = false, unsigned seconds = 1) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return false;
  QDataStream out(&file);
  out.setByteOrder(QDataStream::LittleEndian);
  const quint32 rate = impulse ? sampleRate : 44100;
  const quint32 samples = impulse ? 4096 : rate * seconds;
  const quint32 size = samples * 2;
  out.writeRawData("RIFF", 4);
  out << quint32(36 + size);
  out.writeRawData("WAVEfmt ", 8);
  out << quint32(16) << quint16(1) << quint16(1) << rate << quint32(rate * 2) << quint16(2) << quint16(16);
  out.writeRawData("data", 4);
  out << size;
  for (unsigned i = 0; i < samples; ++i) {
    out << qint16(impulse ? (i == 0 ? 16384 : 0) : 5000 * std::sin(2 * std::numbers::pi * 1000 * i / rate));
  }
  return out.status() == QDataStream::Ok;
}
}  // namespace

int runTests(QQuickWindow* window, EffectsBase& input, EffectsBase& output) {
  if (!window || !QStandardPaths::isTestModeEnabled()) {
    qCritical() << "The main window did not load";
    return 2;
  }
  const auto mode = qEnvironmentVariable("EE_WINDOWS_TEST");
  const auto dir = QDir(qEnvironmentVariable("EE_TEST_DIR", "."));
  // A completely transparent, off-desktop native test window may not get
  // regular vsync updates. Let Qt finish asynchronous toolbar delegates too.
  QTimer render;
  QObject::connect(&render, &QTimer::timeout, window, [window] {
    if (auto* engine = qmlEngine(window)) {
      if (auto* controller = engine->incubationController()) controller->incubateFor(8);
    }
    window->update();
  });
  render.start(25);
  qInfo() << "TEST PROFILE" << QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  auto& manager = pw::Manager::self();
  qInfo() << "WASAPI enumeration" << manager.playbackDevices().size() << "render"
          << manager.recordingDevices().size() << "capture";
  int failures = 0;
  auto check = [&](bool passed, const QString& name) {
    if (passed) {
      qInfo().noquote() << "PASS" << name;
    } else {
      ++failures;
      qCritical().noquote() << "FAIL" << name;
    }
  };
  auto grab = [&](const QString& name) {
    for (int i = 0; i < 10; ++i) {
      waitForEvents(45);
      if (i % 3 == 0) window->grabWindow();
    }
    const auto image = window->grabWindow();
    check(!image.isNull() && image.save(dir.filePath(name + ".png")), "Window " + name);
  };
  auto visibleItem = [&](const char* name) -> QQuickItem* {
    for (auto* item : window->findChildren<QQuickItem*>(name)) {
      if (item->window() == window && item->isVisible()) return item;
    }
    return nullptr;
  };
  check(!manager.running(), "No auto-started audio");
  if (mode == "defaults") {
    // runDefaultDeviceHelper uses a fake policy for every test subprocess.
    DefaultDevice playback, recording;
    check(playback.start("test-output", false, false) == SwitchResult::active, "Start playback default guard");
    check(recording.start("test-input", true, true) == SwitchResult::active, "Start recording default guard with calls");
    check(playback.target() == "test-output" && !playback.exited(), "Keep playback guard alive");
    check(recording.stop(), "Restore all recording roles on pipe close");
    check(!playback.exited(), "Independent playback guard");
    check(playback.stop() && playback.target().isEmpty(), "Restore playback roles on pipe close");
    check(playback.start("invalid", false, false) == SwitchResult::unavailable, "Refuse an invalid endpoint");
    check(!manager.running(), "No audio stream during the simulated switch");
  } else if (mode == "ipc") {
    auto command = [&](const QStringList& arguments) {
      QProcess secondary;
      secondary.start(QCoreApplication::applicationFilePath(), arguments);
      for (int i = 0; i < 250 && secondary.state() != QProcess::NotRunning; ++i) waitForEvents(20);
      check(secondary.state() == QProcess::NotRunning && secondary.exitStatus() == QProcess::NormalExit &&
                secondary.exitCode() == 0, "Secondary instance " + arguments.join(' '));
      waitForEvents(100);
      return secondary.readAllStandardOutput().trimmed();
    };
    command({"--bypass", "1"});
    check(DbMain::bypass(), "Set global bypass through the Windows named pipe");
    check(command({"--bypass", "3"}) == "1", "Read global bypass");
    command({"--bypass-toggle"});
    check(!DbMain::bypass(), "Toggle global bypass");
    check(command({"--bypass", "3"}) == "2", "Read toggled bypass");
    check(!manager.running(), "Secondary instances do not open audio devices");
  } else if (mode == "ui") {
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    grab("output");
    check(window->findChild<QObject*>("trayIcon"), "System tray component loaded without showing an icon");
    auto dialog = [&](const char* loaderName, const QString& label) {
      auto* loader = window->findChild<QObject*>(loaderName);
      if (loader) loader->setProperty("active", true);
      QObject* item = nullptr;
      for (int i = 0; loader && !item && i < 80; ++i) {
        waitForEvents(25);
        item = loader->property("item").value<QObject*>();
      }
      check(item, label + " dialog loaded");
      if (!item) return;
      if (label == "preferences") {
        // Kirigami opens its desktop preferences in another QQuickWindow.
        waitForEvents(450);
        auto* config = qobject_cast<QQuickWindow*>(item->property("configViewItem").value<QObject*>());
        check(config && config->isVisible() && config->grabWindow().save(dir.filePath("preferences.png")),
              "Desktop preferences window opened");
        if (config) config->close();
      } else {
        grab(label);
        check(item->property("visible").toBool(), label + " dialog opened");
        QMetaObject::invokeMethod(item, "close");
      }
      waitForEvents(250);
      loader->setProperty("active", false);
      waitForEvents(100);
    };
    // Never pop up a separate native preferences window during a silent run.
    if (QGuiApplication::platformName() == "offscreen") dialog("preferencesSheetLoader", "preferences");
    dialog("presetsDialogLoader", "presets");
    auto* addButton = visibleItem("addEffectButton");
    check(addButton && QMetaObject::invokeMethod(addButton, "click"), "Open the Add effect picker");
    for (int i = 0; i < 80 && !visibleItem("effectChoices"); ++i) waitForEvents(25);
    auto* choices = visibleItem("effectChoices");
    auto* effects = window->findChild<QObject*>("effectPicker");
    if (choices && effects) {
      check(choices->property("count").toInt() >= 33, "All effects offered in the picker");
      choices->setProperty("currentIndex", 0);
      grab("effects");
      auto* delegate = choices->property("currentItem").value<QObject*>();
      const auto name = delegate ? delegate->property("name").toString() : QString{};
      check(delegate && !name.isEmpty() && QMetaObject::invokeMethod(delegate, "addFilter"),
            "Add a plugin using the visible effect picker");
      waitForEvents(250);
      check(DbStreamOutputs::plugins() == QStringList{name + "#0"} && output.get_plugins_map().contains(name + "#0"),
            "Picker selection creates the matching output processor");
      QMetaObject::invokeMethod(effects, "close");
      waitForEvents(250);
      DbStreamOutputs::setPlugins({});
    } else {
      check(false, "Effect picker rendered");
    }
    DbStreamOutputs::setVisiblePage(0);
    waitForEvents(300);
    DbMain::setVisiblePage(1);
    DbStreamInputs::setVisiblePage(0);
    waitForEvents(300);
    DbStreamInputs::setVisiblePage(1);
    waitForEvents(200);
    auto* routing = visibleItem("routingButton");
    check(routing && QMetaObject::invokeMethod(routing, "click"), "Open routing from the microphone effect page");
    for (int i = 0; i < 80 && !visibleItem("routingTabs"); ++i) waitForEvents(25);
    auto* micTabs = visibleItem("routingTabs");
    check(micTabs && micTabs->property("currentIndex").toInt() == 1, "Routing opens the microphone tab");
    window->setProperty("routingTab", 0);
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    waitForEvents(300);
    DbMain::setVisiblePage(2);
    grab("routing");
    check(visibleItem("audioRouting"), "Windows audio routing page");
    if (auto* help = window->findChild<QObject*>("cableHelp")) {
      QMetaObject::invokeMethod(help, "open");
      grab("cable");
      check(help->property("visible").toBool(), "Optional cable setup instructions");
      QMetaObject::invokeMethod(help, "close");
      waitForEvents(250);
    } else {
      check(false, "Optional cable help");
    }
    if (auto* dialog = window->findChild<QObject*>("defaultDialog")) {
      dialog->setProperty("deviceLabel", QStringLiteral("CABLE Input (VB-Audio Virtual Cable)"));
      QMetaObject::invokeMethod(dialog, "open");
      grab("confirm");
      check(dialog->property("visible").toBool() && visibleItem("confirmDefault"),
            "Temporary Windows device requires confirmation");
      QMetaObject::invokeMethod(dialog, "reject");
      waitForEvents(250);
      check(!manager.temporaryPlayback() && !manager.temporaryRecording(), "Cancel leaves both defaults alone");
    } else {
      check(false, "Temporary Windows default confirmation dialog");
    }
    const auto* picker = visibleItem("captureDevice");
    check(picker && picker->property("count").toInt() == 1 + manager.sources().size(),
          "Every Windows audio source is available in the picker");
    if (auto* tabs = visibleItem("routingTabs")) {
      const auto select = [&](const char* button, int index, const char* panel, const char* name) {
        auto* item = visibleItem(button);
        check(item && QMetaObject::invokeMethod(item, "click"), QStringLiteral("Click ") + button);
        grab(name);
        check(tabs->property("currentIndex").toInt() == index && visibleItem(panel) && !visibleItem("captureDevice"),
              QStringLiteral("Displayed panel ") + name);
      };
      select("microphoneTab", 1, "microphoneSwitch", "microphone");
      select("signalTab", 2, "testSignalSwitch", "signal");
    } else {
      check(false, "Routing tabs");
    }
    DbMain::setVisiblePage(1);
    DbStreamInputs::setVisiblePage(1);
    grab("input");
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setPlugins({"equalizer#0", "compressor#0", "limiter#0"});
    DbStreamOutputs::setVisiblePlugin("equalizer#0");
    grab("equalizer");
    DbStreamOutputs::setPlugins({});
    if (!DbStreamOutputs::outputDevice().isEmpty()) {
      manager.setFeed(DbStreamOutputs::outputDevice());
      manager.setPlayback(true);
      manager.rebuild();
      check(!manager.running() && !manager.error().isEmpty(), "Loopback feedback protection");
      manager.stopAll();
      manager.setFeed({});
    }
  } else if (mode == "editors") {
    check(QGuiApplication::platformName() == "windows", "Native Windows window system");
    if (QGuiApplication::platformName() == "windows") {
      DbMain::setVisiblePage(0);
      DbStreamOutputs::setVisiblePage(1);
      const auto names = tags::plugin_name::Model::self().getBaseNames();
      QStringList expected{"compressor", "delay", "equalizer", "expander", "filter", "gate", "limiter",
                           "loudness", "maximizer", "midside_equalizer", "multiband_compressor", "multiband_gate"};
      for (const auto& name : names) {
        const auto key = name + "#0";
        DbStreamOutputs::setPlugins({key});
        DbStreamOutputs::setVisiblePlugin(key);
        waitForEvents(60);
        auto& plugin = *output.get_plugins_map().at(key);
        if (!plugin.nativeEditorAvailable()) continue;
        expected.removeAll(name);
        qInfo().noquote() << "TEST EDITOR" << name;
        plugin.showNativeUi();
        for (int i = 0; i < 100 && !plugin.hasNativeUi(); ++i) waitForEvents(25);
        check(plugin.hasNativeUi(), name + " native Windows editor child");
        waitForEvents(150);
        if (name == "equalizer" && plugin.hasNativeUi()) {
          auto* settings = db::Manager::self().get_plugin_db<DbEqualizer>(PipelineType::output, key);
          settings->setBalance(0);
          WindowsPluginTest::writeBalance(plugin, 25);
          for (auto* editor : QApplication::topLevelWidgets()) {
            if (editor->objectName() == "windowsPluginEditor") editor->close();
          }
          for (int i = 0; i < 80 && plugin.hasNativeUi(); ++i) waitForEvents(25);
          check(!plugin.hasNativeUi(), "Close native editor through its window");
          check(settings->balance() == 25, "Synchronize editor controls back to Easy Effects");
          settings->setBalance(0);
          plugin.showNativeUi();
          for (int i = 0; i < 100 && !plugin.hasNativeUi(); ++i) waitForEvents(25);
          check(plugin.hasNativeUi(), "Reopen editor after window close");
        }
        plugin.closeNativeUi();
        waitForEvents(50);
        check(!plugin.hasNativeUi(), name + " close editor");
      }
      check(expected.isEmpty(), "Windows editor inventory" + (expected.isEmpty() ? QString{} : " missing " + expected.join(", ")));
      DbStreamOutputs::setPlugins({});
    }
  } else if (mode == "dsp" || mode.startsWith("plugin-")) {
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    QStringList names = tags::plugin_name::Model::self().getBaseNames();
    if (mode.startsWith("plugin-")) {
      names = {mode.mid(7)};
    }
    for (const auto& name : names) {
      const auto key = name + "#0";
      qInfo().noquote() << "TEST EFFECT" << key;
      DbStreamOutputs::setPlugins({key});
      DbStreamOutputs::setVisiblePlugin(key);
      waitForEvents(60);
      auto& map = output.get_plugins_map();
      if (!map.contains(key) || !map.at(key) || !map.at(key)->packageInstalled) {
        check(false, name + " plugin discovery");
        continue;
      }
      auto& plugin = *map.at(key);
      auto* stack = visibleItem("pluginsStack");
      auto* page = stack ? stack->property("currentItem").value<QObject*>() : nullptr;
      check(page && page->property("name").toString() == key && page->property("pluginBackend").value<QObject*>() == &plugin,
            name + " effect controls bound to the processing instance");
      QTemporaryDir temporary;
      QString ir;
      if (name == "convolver") {
        const auto stem = QString("ee-ir-") + QUuid::createUuid().toString(QUuid::Id128);
        const auto path = temporary.filePath(stem + ".wav");
        check(writeWave(path, true), "Generate half-gain impulse");
        check(presets::Manager::self().importImpulses({QUrl::fromLocalFile(path).toString()}) == 0,
              "Import WAV impulse");
        ir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/irs/" + stem + ".irs";
        auto* settings = db::Manager::self().get_plugin_db<DbConvolver>(PipelineType::output, key);
        settings->setAutogain(false);
        settings->setKernelName(stem);
      }
      if (name == "deepfilternet") {
        check(plugin.property("deepFilterNetInstalled").toBool(), "DeepFilterNet LADSPA discovery");
        check(plugin.property("dpdfnetInstalled").toBool(), "DPDFNet LADSPA discovery");
        auto* settings = db::Manager::self().get_plugin_db<DbDeepFilterNet>(PipelineType::output, key);
        settings->setModel(0);
        settings->setAttenuationLimit(10.0);
      }
      if (!WindowsPluginTest::prepare(plugin)) {
        check(false, name + " plugin instantiation");
        continue;
      }
      waitForEvents(name == "convolver" ? 350 : 30);
      plugin.bypass = false;
      Graph graph;
      graph.outputs.push_back({&plugin});
      double result = 0, reference = 0;
      for (size_t i = 0; i < 80; ++i) {
        auto wave = sine(i * frames);
        reference += energy(wave);
        Block speakers, send;
        graph.process({}, wave, speakers, send);
        result += energy(speakers);
        if (name == "deepfilternet") waitForEvents(5);
      }
      check(std::isfinite(result) && result > 0.000001, name + " finite stereo output, energy " + QString::number(result, 'f', 3));
      if (name == "convolver") {
        check(plugin.property("kernelIsInitialized").toBool(), "Convolver loaded an impulse");
        check(std::abs(result / reference - 0.25) < 0.005, "Zita half-gain convolution");
        auto* settings = db::Manager::self().get_plugin_db<DbConvolver>(PipelineType::output, key);
        settings->setKernelName({});
        settings->setDefaults();
        QFile::remove(ir);
      }
      if (name == "deepfilternet") {
        auto* settings = db::Manager::self().get_plugin_db<DbDeepFilterNet>(PipelineType::output, key);
        check(result > 0.000001 && result < reference * 0.95, "DeepFilterNet processes audio");
        for (const bool mono : {false, true}) {
          settings->setMonoProcessing(mono);
          settings->setAttenuationLimit(0);
          settings->setModel(1);
          check(WindowsPluginTest::prepare(plugin), "Switch to DPDFNet");
          double processed = 0;
          bool aligned = true;
          for (size_t i = 0; i < 80; ++i) {
            auto block = sine(i * frames);
            Block out, send;
            graph.process({}, block, out, send);
            processed += energy(out);
            if (mono) aligned = aligned && out.left == out.right;
            waitForEvents(5);
          }
          check(std::isfinite(processed) && processed > 1 && processed < reference * 0.96 && aligned,
                QString("DPDFNet %1, energy %2").arg(mono ? "mono" : "stereo").arg(processed));
        }
        settings->setDefaults();
      }
      plugin.bypass = true;
      auto wave = sine(0);
      Block speakers, send;
      graph.process({}, wave, speakers, send);
      check(speakers.left == wave.left && speakers.right == wave.right, name + " bypass");
      if (mode.startsWith("plugin-")) grab(name);
    }
    DbStreamOutputs::setPlugins({});
    waitForEvents(50);
    DbStreamInputs::setPlugins({"speex#0", "gate#0"});
    check(input.get_plugins_map().size() == 2, "Independent microphone chain");
    DbStreamInputs::setPlugins({});
    check(input.get_plugins_map().empty(), "Retire microphone effects");
    DbStreamInputs::setPlugins({"equalizer#0"});
    auto& eq = *input.get_plugins_map().at("equalizer#0");
    check(WindowsPluginTest::prepare(eq), "Independent input equalizer");
    auto* micDb = db::Manager::self().get_plugin_db<DbEqualizer>(PipelineType::input, "equalizer#0");
    micDb->setBypass(false);
    micDb->setInputGain(0);
    micDb->setOutputGain(-6);
    std::array<Block, 2> sources{sine(0), sine(frames)};
    Graph duet;
    duet.microphone = 0;
    duet.feed = 1;
    duet.inputs.push_back({&eq});
    duet.listenGain = 0.25F;
    duet.sendMicrophone = true;
    Block player, monitor, transmit;
    duet.process(sources, player, monitor, transmit);
    const auto gain = 10 * std::log10(energy(transmit) / energy(sources[0]));
    check(std::abs(gain + 6) < 0.1, QString("Microphone EQ gain %1 dB").arg(gain));
    auto expected = sources[1];
    expected.mix(transmit, duet.listenGain);
    check(monitor.left == expected.left && monitor.right == expected.right, "Independent microphone monitor gain");
    duet.sendPlayback = true;
    duet.process(sources, player, monitor, transmit);
    // Compare the same block on both buses. The upstream EQ has state, so
    // two consecutive calls with the same input are not sample-identical.
    auto difference = monitor;
    difference.mix(sources[1], duet.listenGain - 1.F);
    difference.mix(transmit, -duet.listenGain);
    check(energy(difference) < 1e-10 && energy(transmit) > 0.1, "Share desktop without recirculating monitor");
    duet.sendMicrophone = false;
    duet.process(sources, player, monitor, transmit);
    check(transmit.left == sources[1].left && transmit.right == sources[1].right, "Sharing alone excludes the microphone");
    micDb->setOutputGain(0);
    DbStreamInputs::setPlugins({});
  } else if (mode == "wasapi" || mode == "preset") {
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    const QString key = "equalizer#0";
    DbStreamOutputs::setPlugins({key});
    waitForEvents(80);
    auto& plugin = *output.get_plugins_map().at(key);
    check(WindowsPluginTest::prepare(plugin), "Equalizer instance");
    auto* settings = db::Manager::self().get_plugin_db<DbEqualizer>(PipelineType::output, key);
    settings->setBypass(false);
    settings->setInputGain(0);
    settings->setOutputGain(-6);
    auto& presets = presets::Manager::self();
    if (mode == "preset") {
      const auto name = QStringLiteral("ee-test-") + QUuid::createUuid().toString(QUuid::Id128);
      DbStreamOutputs::setPlugins({key, "limiter#0", "stereo_tools#0"});
      const auto original = DbStreamOutputs::plugins();
      check(!presets.add(PipelineType::output, "LPT1") && !presets.add(PipelineType::output, "A:UX"),
            "Reject reserved Windows preset names");
      check(presets.add(PipelineType::output, name), "Save JSON preset");
      check(!presets.renameLocalPresetFile(PipelineType::output, name, "CON.invalid"),
            "Reject a reserved device basename on rename");
      settings->setOutputGain(3);
      DbStreamOutputs::setPlugins({"stereo_tools#0", key});
      check(presets.loadLocalPresetFile(PipelineType::output, name), "Load JSON preset");
      waitForEvents(100);
      check(DbStreamOutputs::plugins() == original, "Restore plugin order");
      check(settings->outputGain() == -6, "Restore output gain");
      presets.addAutoload(PipelineType::output, name, name, "Test audio device", "WASAPI");
      settings->setOutputGain(-12);
      presets.autoload(PipelineType::output, name, "WASAPI");
      waitForEvents(100);
      check(settings->outputGain() == -6, "Per-device preset autoload");
      presets.removeAutoload(PipelineType::output, name, name, "WASAPI");
      settings->setOutputGain(-5);
      presets.autoload(PipelineType::output, name, "WASAPI");
      waitForEvents(100);
      check(settings->outputGain() == -5, "Remove per-device autoload rule");
      const auto unicodeName = QStringLiteral("Kopfhörer 日本語 ") + name;
      check(presets.renameLocalPresetFile(PipelineType::output, name, unicodeName), "Rename preset with Unicode");
      QTemporaryDir exported;
      check(exported.isValid() && presets.exportPresets(PipelineType::output,
             QUrl::fromLocalFile(exported.path()).toString()), "Export presets to a Windows folder");
      const auto jsonFile = exported.filePath(unicodeName + ".json");
      check(QFileInfo::exists(jsonFile), "Preserve the Unicode filename on disk");
      check(presets.remove(PipelineType::output, unicodeName), "Remove exported test preset");
      check(presets.importPresets(PipelineType::output, {QUrl::fromLocalFile(jsonFile).toString()}),
            "Import JSON preset");
      check(presets.loadLocalPresetFile(PipelineType::output, unicodeName), "Load imported preset");
      check(settings->outputGain() == -6, "Preserve imported parameters");
      check(presets.remove(PipelineType::output, unicodeName), "Remove test preset");
    } else {
      QTemporaryDir temporary;
      Route route;
      route.file = temporary.filePath(QStringLiteral("source-ä.wav"));
      route.speakers = manager.defaultOutputDeviceName;
      check(writeWave(route.file), "Write 44.1 kHz mono WAV");
      Graph graph;
      graph.outputs.push_back({&plugin});
      Engine engine;
      double before = 0, after = 0;
      const auto error = engine.start(route, [&](std::span<Block> src, Block& player, Block& out, Block& send) {
        before += energy(player);
        graph.process(src, player, out, send);
        after += energy(out);
        out = {};  // Validate real WASAPI callbacks without playing a tone into the room.
      });
      check(error.isEmpty(), "WASAPI render and decode " + error);
      if (error.isEmpty()) {
        for (int i = 0; i < 300 && !engine.ended() && !engine.failed(); ++i) waitForEvents(10);
        check(engine.ended() && !engine.failed() && engine.processed() >= sampleRate, "48 kHz WASAPI callbacks");
        engine.stop();
        const auto gain = 10 * std::log10(after / before);
        check(before > 10 && std::abs(gain + 6) < 0.1, QString("Measured EQ gain %1 dB").arg(gain));

        for (const auto& [extension, format] : {
                 std::pair{"flac", int(SF_FORMAT_FLAC) | int(SF_FORMAT_PCM_16)},
                 std::pair{"mp3", int(SF_FORMAT_MPEG) | int(SF_FORMAT_MPEG_LAYER_III)}}) {
          route.file = temporary.filePath(QStringLiteral("Audio 日本語.") + extension);
          check(writeCompressed(route.file, format), QString("Encode a stereo %1 test file").arg(extension));
          before = after = 0;
          const auto result = engine.start(route, [&](std::span<Block> src, Block& player, Block& out, Block& send) {
            before += energy(player);
            graph.process(src, player, out, send);
            after += energy(out);
            out = {};
          });
          for (int i = 0; result.isEmpty() && i < 300 && !engine.ended() && !engine.failed(); ++i) waitForEvents(10);
          const bool finished = result.isEmpty() && engine.ended() && !engine.failed();
          engine.stop();
          check(finished && before > 10 && std::abs(10 * std::log10(after / before) + 6) < 0.1,
                QString("Decode %1 and measure the processed gain %2").arg(extension, result));
        }
        const auto longFile = temporary.filePath("live-edit.wav");
        check(writeWave(longFile, false, 12), "Generate live-edit audio");
        manager.playFile(QUrl::fromLocalFile(longFile));
        waitForEvents(350);
        check(manager.running() && manager.outputActive() && !manager.inputActive() &&
                  manager.processedFrames() >= frames && manager.fileName() == "live-edit.wav",
              "Start output only through the application manager");
        DbStreamOutputs::setVisiblePlugin(key);
        check(output.property("filtersLinked").toBool(), "WASAPI connected to the output meters");
        waitForEvents(450);
        grab("processing");
        auto* rateLabel = window->findChild<QObject*>("actionRateValue");
        auto* levelLabel = window->findChild<QObject*>("actionLevelValue");
        check(rateLabel && rateLabel->property("text").toString().contains("48"), "Live sample-rate display");
        check(levelLabel && !levelLabel->property("text").toString().isEmpty(), "Live stereo level display");
        const auto started = manager.processedFrames();
        manager.playFile(QUrl::fromLocalFile(temporary.filePath("missing.wav")));
        check(manager.running() && manager.fileName() == "live-edit.wav", "Reject missing file without disturbing playback");
        manager.playFile(QUrl::fromLocalFile(longFile));
        waitForEvents(120);
        check(manager.processedFrames() > started, "Replace preview without restarting WASAPI");
        if (QGuiApplication::platformName() == "windows") {
          plugin.showNativeUi();
          for (int i = 0; i < 100 && !plugin.hasNativeUi(); ++i) waitForEvents(25);
          const auto beforeEditing = manager.processedFrames();
          for (int value = -32; value <= 32; ++value) {
            settings->setBalance(value);
            waitForEvents(4);
          }
          check(plugin.hasNativeUi() && manager.processedFrames() > beforeEditing, "Edit live LV2 controls");
          WindowsPluginTest::writeBalance(plugin, -25);
          plugin.closeNativeUi();
          check(!plugin.hasNativeUi() && settings->balance() == -25, "Keep live editor changes on close");
          settings->setBalance(0);
        }
        DbStreamOutputs::setPlugins({key, "compressor#0", "gate#0", "limiter#0"});
        waitForEvents(300);
        DbStreamOutputs::setPlugins({"gate#0", key, "limiter#0"});
        waitForEvents(250);
        DbMain::setBypass(true);
        waitForEvents(100);
        DbMain::setBypass(false);
        waitForEvents(150);
        check(manager.running() && manager.processedFrames() > started && manager.error().isEmpty(),
              "Add, remove, reorder and bypass without interrupting the audio clock");
        const auto edited = manager.processedFrames();
        DbStreamOutputs::setPlugins({key});
        waitForEvents(200);
        check(manager.processedFrames() > edited && output.get_plugins_map().size() == 1,
              "Safely retire active effect instances");
        manager.stopAll();
        check(!manager.running() && manager.fileName().isEmpty() && manager.processedFrames() == 0,
              "Stop the audio callback and file worker");
      }
    }
    settings->setOutputGain(0);
    DbStreamOutputs::setPlugins({});
  } else {
    check(false, "Unknown test mode");
  }
  waitForEvents(300);
  window->hide();
  waitForEvents(250);
  render.stop();
  qInfo() << "END TEST" << failures << "failures";
  return failures ? 1 : 0;
}
}  // namespace win_audio
