// SPDX-License-Identifier: GPL-3.0-or-later
#include "self_test.hpp"
#include <QDir>
#include <QEventLoop>
#include <QImage>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QDataStream>
#include <QTemporaryDir>
#include <QUuid>
#include <atomic>
#include <cmath>
#include <numbers>
#include "easyeffects_db_equalizer.h"
#include "easyeffects_db_convolver.h"
#include "easyeffects_db_deepfilternet.h"
#include "audio_graph.hpp"
#include "db_manager.hpp"
#include "effects_base.hpp"
#include "presets_manager.hpp"
#include "tags_plugin_name.hpp"

// Block only the test thread, never the audio callback. Plugins create their
// external instances on a private worker, so wait behind the queued setup.
struct WindowsPluginTest {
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

bool writeWave(const QString& path, bool impulse = false) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return false;
  QDataStream out(&file);
  out.setByteOrder(QDataStream::LittleEndian);
  const quint32 rate = impulse ? sampleRate : 44100;
  const quint32 samples = impulse ? 4096 : rate;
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
    waitForEvents(450);
    const auto image = window->grabWindow();
    check(!image.isNull() && image.save(dir.filePath(name + ".png")), "Window " + name);
  };
  check(!manager.running(), "No auto-started audio");
  if (mode == "ui") {
    DbMain::setVisiblePage(0);
    DbStreamOutputs::setVisiblePage(1);
    grab("output");
    DbMain::setVisiblePage(2);
    grab("routing");
    check(window->findChild<QObject*>("audioRouting"), "Windows audio routing page");
    if (auto* tabs = window->findChild<QObject*>("routingTabs")) {
      tabs->setProperty("currentIndex", 1);
      grab("microphone");
      tabs->setProperty("currentIndex", 2);
      grab("signal");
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
      check(std::isfinite(result), name + " finite stereo output, energy " + QString::number(result, 'f', 3));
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
      check(presets.add(PipelineType::output, name), "Save JSON preset");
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
      check(presets.remove(PipelineType::output, name), "Remove test preset");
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
      }
    }
    settings->setOutputGain(0);
    DbStreamOutputs::setPlugins({});
  } else {
    check(false, "Unknown test mode");
  }
  waitForEvents(150);
  qInfo() << "END TEST" << failures << "failures";
  return failures ? 1 : 0;
}
}  // namespace win_audio
