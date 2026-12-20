// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class EffectsBase;
class QQuickWindow;

namespace win_audio {
int runTests(QQuickWindow* window, EffectsBase& input, EffectsBase& output);
}
