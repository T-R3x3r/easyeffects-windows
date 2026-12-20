// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <span>
#include <vector>
#include "plugin_base.hpp"
#include "test_signals.hpp"
#include "wasapi.hpp"

namespace win_audio {

// This snapshot is built on the Qt thread. Only the audio thread uses the
// sample buffers. Indices point into Route::sources in capture order.
struct Graph {
  struct Stage {
    PluginBase* plugin;
    int sidechain = -1;
  };

  using Chain = std::vector<Stage>;
  Chain inputs;
  Chain outputs;
  TestSignals* generator = nullptr;
  int microphone = -1;
  int feed = -1;
  float listenGain = 0;
  bool monitorBeforeEffects = false;
  bool sendPlayback = false;

  static void run(const Chain& chain, Block& signal, std::span<Block> sources) {
    Block next, silence;
    for (const auto& stage : chain) {
      auto* plugin = stage.plugin;
      std::span<float> left{signal.left}, right{signal.right};
      std::span<float> outLeft{next.left}, outRight{next.right};
      if (plugin->enable_probe) {
        auto& probe = stage.sidechain < 0 ? silence : sources[stage.sidechain];
        std::span<float> probeLeft{probe.left}, probeRight{probe.right};
        plugin->process(left, right, outLeft, outRight, probeLeft, probeRight);
      } else {
        plugin->process(left, right, outLeft, outRight);
      }
      signal = next;
    }
  }

  void process(std::span<Block> sources, Block& player, Block& speakers, Block& send) const {
    // The hearing assistant plays directly to the target, independent of
    // gain settings, user plugins, test signals and microphone monitoring.
    if (generator && generator->testing()) {
      generator->generate(speakers.left, speakers.right, sampleRate);
      return;
    }
    if (microphone >= 0) {
      send = sources[microphone];
      run(inputs, send, sources);
    }
    speakers = player;
    if (feed >= 0) {
      speakers.mix(sources[feed], 1.F);
    }
    if (generator && generator->enabled) {
      Block tone;
      generator->generate(tone.left, tone.right, sampleRate);
      speakers.mix(tone, .08F);
    }
    if (monitorBeforeEffects && listenGain > 0) {
      speakers.mix(send, listenGain);
    }
    run(outputs, speakers, sources);
    // Monitoring and sharing must not feed back into one another.
    if (!monitorBeforeEffects && listenGain > 0) {
      const auto microphoneOnly = send;
      if (sendPlayback) {
        send.mix(speakers, 1.F);
      }
      speakers.mix(microphoneOnly, listenGain);
    } else if (sendPlayback) {
      send.mix(speakers, 1.F);
    }
  }
};
}  // namespace win_audio
