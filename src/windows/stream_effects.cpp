// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream_input_effects.hpp"
#include "stream_output_effects.hpp"
#include "db_manager.hpp"

// EffectsBase creates new plugin instances synchronously. Replace the callback's
// ordered list before retiring old instances so they cannot be freed mid-block.
StreamInputEffects::StreamInputEffects(pw::Manager* manager) : EffectsBase(manager, PipelineType::input) {
  singletonInstance = this;
  connect(DbStreamInputs::self(), &DbStreamInputs::pluginsChanged, this, [this] {
    pm->rebuild();
    remove_unused_filters();
    Q_EMIT pipelineChanged();
  });
  connect(pm, &pw::Manager::statusChanged, this, [this] {
    const bool active = pm->inputActive();
    if (filtersLinked != active) {
      filtersLinked = active;
      Q_EMIT filtersLinkedChanged();
    }
  });
}

StreamInputEffects::~StreamInputEffects() {
  singletonInstance = nullptr;
}

void StreamInputEffects::set_bypass() {
  pm->rebuild();
}

StreamOutputEffects::StreamOutputEffects(pw::Manager* manager) : EffectsBase(manager, PipelineType::output) {
  singletonInstance = this;
  connect(DbStreamOutputs::self(), &DbStreamOutputs::pluginsChanged, this, [this] {
    pm->rebuild();
    remove_unused_filters();
    Q_EMIT pipelineChanged();
  });
  connect(pm, &pw::Manager::statusChanged, this, [this] {
    if (filtersLinked != pm->outputActive()) {
      filtersLinked = pm->outputActive();
      Q_EMIT filtersLinkedChanged();
    }
  });
}

StreamOutputEffects::~StreamOutputEffects() {
  singletonInstance = nullptr;
}

void StreamOutputEffects::set_bypass() {
  pm->rebuild();
}
