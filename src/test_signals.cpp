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

#include "test_signals.hpp"
#ifndef _WIN32
#include <pipewire/filter.h>
#include <pipewire/keys.h>
#include <pipewire/port.h>
#include <pipewire/properties.h>
#include <spa/node/io.h>
#include <spa/utils/hook.h>
#endif
#include <sys/types.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <span>
#include <thread>
#include "db_manager.hpp"
#include "pw_manager.hpp"
#include "tags_app.hpp"
#include "util.hpp"

namespace {

constexpr auto pi_x_2 = 2.0F * std::numbers::pi_v<float>;

#ifndef _WIN32
void on_process(void* userdata, spa_io_position* position) {
  auto* d = static_cast<TestSignals::data*>(userdata);

  const auto n_samples = position->clock.duration;
  const auto rate = position->clock.rate.denom;

  if (n_samples == 0 || rate == 0) {
    return;
  }

  if (rate != d->ts->rate || n_samples != d->ts->n_samples) {
    d->ts->rate = rate;
    d->ts->n_samples = n_samples;

    d->ts->sine_phase = 0.0F;
  }

  // util::warning("Processing: " + util::to_string(n_samples));

  auto* out_left = static_cast<float*>(pw_filter_get_dsp_buffer(d->out_left, n_samples));
  auto* out_right = static_cast<float*>(pw_filter_get_dsp_buffer(d->out_right, n_samples));

  if (out_left == nullptr || out_right == nullptr) {
    return;
  }

  std::span left_out(out_left, n_samples);
  std::span right_out(out_right, n_samples);

  d->ts->generate(left_out, right_out, rate);
}

void on_filter_state_changed(void* userdata,
                             [[maybe_unused]] pw_filter_state old,
                             pw_filter_state state,
                             [[maybe_unused]] const char* error) {
  auto* d = static_cast<TestSignals::data*>(userdata);

  d->ts->state = state;

  switch (state) {
    case PW_FILTER_STATE_ERROR:
      d->ts->can_get_node_id = false;
      break;
    case PW_FILTER_STATE_UNCONNECTED:
      d->ts->can_get_node_id = false;
      break;
    case PW_FILTER_STATE_CONNECTING:
      d->ts->can_get_node_id = false;
      break;
    case PW_FILTER_STATE_STREAMING:
      d->ts->can_get_node_id = true;
      break;
    case PW_FILTER_STATE_PAUSED:
      d->ts->can_get_node_id = true;
      break;
    default:
      break;
  }
}

const struct pw_filter_events filter_events = {
    .version = 0,
    .destroy = nullptr,
    .state_changed = on_filter_state_changed,
    .io_changed = nullptr,
    .param_changed = nullptr,
    .add_buffer = nullptr,
    .remove_buffer = nullptr,
    .process = on_process,
    .drained = nullptr,
    .command = nullptr,
};
#endif

}  // namespace

void TestSignals::generate(std::span<float> left_out, std::span<float> right_out, uint rate) {
  if (this->reset_phase.exchange(false)) {
    this->current_amplitude = 0.0F;
    this->sine_phase = 0.0F;
    this->pink_b0 = this->pink_b1 = this->pink_b2 = 0.0F;
  }

  const auto testing = this->hearing_test.load();
  const auto amplitude = this->hearing_amplitude.load();
  const auto left_enabled = this->create_left_channel.load();
  const auto right_enabled = this->create_right_channel.load();
  const auto signal_type = this->signal_type.load();
  if (!testing) {
    this->current_amplitude = 0.0F;
  }

  const auto phase_delta = pi_x_2 * this->sine_frequency.load() / static_cast<float>(rate);
  const auto smoothing = 1.0F - std::exp(-1.0F / (0.01F * static_cast<float>(rate)));

  for (uint n = 0U; n < left_out.size(); n++) {
    float signal = 0.0F;
    left_out[n] = 0.0F;
    right_out[n] = 0.0F;

    switch (signal_type) {
      case TestSignalType::sine_wave: {
        this->sine_phase += phase_delta;

        if (this->sine_phase >= pi_x_2) {
          this->sine_phase -= pi_x_2;
        }

        signal = 0.5F * std::sin(this->sine_phase);

        break;
      }
      case TestSignalType::gaussian: {
        signal = this->white_noise();

        break;
      }
      case TestSignalType::pink: {
        signal = this->pink_noise();

        break;
      }
      case TestSignalType::silence: {
        break;
      }
    }

    if (testing) {
      this->current_amplitude += smoothing * (amplitude - this->current_amplitude);
      signal *= this->current_amplitude;
    }

    if (left_enabled) {
      left_out[n] = signal;
    }

    if (right_enabled) {
      right_out[n] = signal;
    }
  }
}

TestSignals::TestSignals(pw::Manager* pipe_manager) : pm(pipe_manager), random_generator(rd()) {

  tone_timer.setSingleShot(true);
  tone_timer.setInterval(1500);
  connect(&tone_timer, &QTimer::timeout, this, &TestSignals::stopTone);
  connect(DbStreamOutputs::self(), &DbStreamOutputs::outputDeviceChanged, this, &TestSignals::endTest);
#ifndef _WIN32
  connect(pm, &pw::Manager::sinkRouteChanged, this, [this](const auto& node) {
    if (node.name == DbStreamOutputs::outputDevice()) {
      endTest();
    }
  });
  connect(&pm->model_nodes, &QAbstractItemModel::rowsRemoved, this, [this] {
    if (pm->model_nodes.get_node_by_name(DbStreamOutputs::outputDevice()).serial == SPA_ID_INVALID) {
      endTest();
    }
  });

  pf_data.ts = this;
  const auto* filter_name = "ee_test_signals";

  pm->lock();

  auto* props_filter = pw_properties_new(nullptr, nullptr);

  pw_properties_set(props_filter, PW_KEY_APP_ID, tags::app::id);
  pw_properties_set(props_filter, PW_KEY_NODE_NAME, filter_name);
  pw_properties_set(props_filter, PW_KEY_NODE_DESCRIPTION, "Easy Effects Filter");
  pw_properties_set(props_filter, PW_KEY_MEDIA_TYPE, "Audio");
  pw_properties_set(props_filter, PW_KEY_MEDIA_CATEGORY, "Source");
  pw_properties_set(props_filter, PW_KEY_MEDIA_ROLE, "DSP");

  filter = pw_filter_new(pm->core, filter_name, props_filter);

  // left channel output

  auto* props_out_left = pw_properties_new(nullptr, nullptr);

  pw_properties_set(props_out_left, PW_KEY_FORMAT_DSP, "32 bit float mono audio");
  pw_properties_set(props_out_left, PW_KEY_PORT_NAME, "output_FL");
  pw_properties_set(props_out_left, "audio.channel", "FL");

  pf_data.out_left = static_cast<port*>(pw_filter_add_port(filter, PW_DIRECTION_OUTPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS,
                                                           sizeof(port), props_out_left, nullptr, 0));

  // right channel output

  auto* props_out_right = pw_properties_new(nullptr, nullptr);

  pw_properties_set(props_out_right, PW_KEY_FORMAT_DSP, "32 bit float mono audio");
  pw_properties_set(props_out_right, PW_KEY_PORT_NAME, "output_FR");
  pw_properties_set(props_out_right, "audio.channel", "FR");

  pf_data.out_right = static_cast<port*>(pw_filter_add_port(
      filter, PW_DIRECTION_OUTPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, sizeof(port), props_out_right, nullptr, 0));

  if (pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) != 0) {
    pm->unlock();

    util::warning(std::format("{} cannot connect the filter to PipeWire!", filter_name));

    return;
  }

  pw_filter_add_listener(filter, &listener, &filter_events, &pf_data);

  pm->sync_wait_unlock();

  while (!can_get_node_id) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));

    if (pm->connection_lost || state == PW_FILTER_STATE_ERROR) {
      util::warning(std::format("{} is in an error", filter_name));

      return;
    }
  }

  pm->lock();

  node_id = pw_filter_get_node_id(filter);

  pm->sync_wait_unlock();
#else
  // Do not play any test signal during launch.
  DbTestSignals::setEnable(false);
#endif

  signal_type = static_cast<TestSignalType>(DbTestSignals::signalType());

  set_frequency(DbTestSignals::frequency());

  set_state(DbTestSignals::enable());

  set_channel(DbTestSignals::channels());

  connect(DbTestSignals::self(), &DbTestSignals::enableChanged, [this] { set_state(DbTestSignals::enable()); });

  connect(DbTestSignals::self(), &DbTestSignals::frequencyChanged,
          [this] { set_frequency(DbTestSignals::frequency()); });

  connect(DbTestSignals::self(), &DbTestSignals::channelsChanged, [this] { set_channel(DbTestSignals::channels()); });

  connect(DbTestSignals::self(), &DbTestSignals::signalTypeChanged, [this] {
    if (!hearing_test) {
      pm->lock();
      signal_type = static_cast<TestSignalType>(DbTestSignals::signalType());
      pm->unlock();
    }
  });
}

TestSignals::~TestSignals() {
  endTest();

  util::debug("TestSignals destroyed");

#ifndef _WIN32
  pm->lock();

  spa_hook_remove(&listener);

  pw_filter_set_active(filter, false);

  pw_filter_disconnect(filter);

  pw_filter_destroy(filter);

  pm->sync_wait_unlock();
#endif

}

void TestSignals::set_state(const bool& state) {
  if (hearing_test) {
    return;
  }

  reset_phase = true;

#ifndef _WIN32
  if (state) {
    for (const auto& link : pm->link_nodes(node_id, pm->ee_sink_node.id, false)) {
      list_proxies.push_back(link);
    }
  } else {
    pm->destroy_links(list_proxies);

    list_proxies.clear();
  }
#else
  enabled = state;
#endif

}

void TestSignals::set_frequency(const float& value) {
  if (hearing_test) {
    return;
  }

  sine_frequency = value;
  reset_phase = true;
}

auto TestSignals::white_noise() -> float {
  const auto v = normal_distribution(random_generator);

  return std::clamp(v, -1.0F, 1.0F);
}

void TestSignals::set_channel(const int& value) {
  if (hearing_test) {
    return;
  }

  pm->lock();
  switch (value) {
    case 0: {
      create_left_channel = true;
      create_right_channel = false;
      break;
    }
    case 1: {
      create_left_channel = false;
      create_right_channel = true;
      break;
    }
    case 2: {
      create_left_channel = true;
      create_right_channel = true;
      break;
    }
    default:
      break;
  }
  pm->unlock();
}

auto TestSignals::pink_noise() -> float {
  // reference: https://www.firstpr.com.au/dsp/pink-noise/

  const float white = white_noise();

  pink_b0 = (0.99765F * pink_b0) + (white * 0.0990460F);
  pink_b1 = (0.96300F * pink_b1) + (white * 0.2965164F);
  pink_b2 = (0.57000F * pink_b2) + (white * 1.0526913F);

  const float pink = pink_b0 + pink_b1 + pink_b2 + (white * 0.1848F);

  return std::clamp(pink * 0.05F, -1.0F, 1.0F);
}

bool TestSignals::beginTest() {
#ifndef _WIN32
  if (hearing_test || DbTestSignals::enable() || !can_get_node_id) {
    return false;
  }

  const auto output = pm->model_nodes.get_node_by_name(DbStreamOutputs::outputDevice());
  if (output.serial == SPA_ID_INVALID || output.id == pm->ee_sink_node.id || output.n_input_ports != 2) {
    return false;
  }
#else
  if (hearing_test || DbTestSignals::enable() || !pm->canPlayTest()) {
    return false;
  }
#endif

  pm->lock();
  hearing_test = true;
  hearing_amplitude = 0.0F;
  reset_phase = true;
  signal_type = TestSignalType::sine_wave;
  pm->unlock();

#ifndef _WIN32
  hearing_links = pm->link_nodes(node_id, output.id);
  if (hearing_links.size() != 2) {
    endTest();
    return false;
  }
#endif

  Q_EMIT testingChanged();
  return true;
}

bool TestSignals::playTone(int frequency, int channel, double level) {
  if (!hearing_test || frequency < 250 || frequency > 8000 || channel < 0 || channel > 1 || !std::isfinite(level) ||
      level < -80.0 || level > -20.0) {
    return false;
  }

  pm->lock();
  sine_frequency = static_cast<float>(frequency);
  create_left_channel = channel == 0;
  create_right_channel = channel == 1;
  hearing_amplitude = static_cast<float>(std::pow(10.0, level / 20.0));
  pm->unlock();
  tone_timer.start();
  return true;
}

void TestSignals::stopTone() {
  tone_timer.stop();
  pm->lock();
  hearing_amplitude = 0.0F;
  pm->unlock();
}

void TestSignals::endTest() {
  if (!hearing_test) {
    return;
  }

  stopTone();
#ifndef _WIN32
  pm->destroy_links(hearing_links);
  hearing_links.clear();
#endif

  pm->lock();
  hearing_test = false;
  signal_type = static_cast<TestSignalType>(DbTestSignals::signalType());
  pm->unlock();
  set_frequency(DbTestSignals::frequency());
  set_channel(DbTestSignals::channels());
  set_state(DbTestSignals::enable());
  Q_EMIT testingChanged();
}
