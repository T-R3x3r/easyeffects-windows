// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "wasapi.hpp"

namespace win_audio {

inline QString cableName(const QString& name) {
  const auto tag = name.section('(', 1).trimmed().toLower();
  if (tag.contains("virtual cable") || tag.contains("virtual audio cable") || tag.contains("vb-audio cable") ||
      tag.contains("vb-audio point") || tag.contains("vb-audio hi-fi")) {
    return tag;
  }
  return {};
}

// A virtual cable has different endpoint IDs on the two ends of the same
// wire. Reject the common paired devices as well as direct loopback cycles.
inline bool feedback(const Endpoint* source, const Endpoint* destination) {
  if (!source || !destination) {
    return false;
  }
  if (source->id == destination->id) {
    return true;
  }
  const auto tag = cableName(source->label);
  return source->capture && !tag.isEmpty() && tag == cableName(destination->label);
}

}  // namespace win_audio
