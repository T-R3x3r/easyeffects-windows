// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <windows.h>
#include <lv2/ui/ui.h>
#include <QApplication>
#include <QCloseEvent>
#include <QScreen>
#include <QScrollArea>
#include <QStandardPaths>
#include <QWidget>
#include <cmath>

namespace win_audio {

// LV2 WindowsUI plugins create a native child HWND. Keep it on the Qt GUI
// thread and provide an actual parent for the whole editor lifetime. The
// scroll area also accommodates plugins larger than the current screen.
class EditorHost final : public QScrollArea {
 public:
  explicit EditorHost(const QString& name) {
    setObjectName("windowsPluginEditor");
    setWindowTitle(name + QStringLiteral(" — Easy Effects"));
    setFrameShape(QFrame::NoFrame);
    setAlignment(Qt::AlignCenter);
    setWidgetResizable(false);
    setAttribute(Qt::WA_QuitOnClose, false);
    auto* surface = new QWidget;
    surface->setAttribute(Qt::WA_NativeWindow);
    surface->setAttribute(Qt::WA_NoSystemBackground);
    setWidget(surface);
    resizeFeature.handle = this;
    resizeFeature.ui_resize = [](LV2UI_Feature_Handle handle, int width, int height) -> int {
      return static_cast<EditorHost*>(handle)->setPixelSize(width, height) ? 0 : 1;
    };
  }

  [[nodiscard]] void* parentHandle() const {
    return reinterpret_cast<void*>(widget()->winId());
  }

  [[nodiscard]] bool wasClosed() const { return closed; }

  bool attach(LV2UI_Widget handle) {
    const auto child = static_cast<HWND>(handle);
    if (!child || !IsWindow(child) || !IsChild(static_cast<HWND>(parentHandle()), child)) return false;
    RECT rect{};
    if (!GetWindowRect(child, &rect) || !setPixelSize(rect.right - rect.left, rect.bottom - rect.top)) return false;
    if (!QStandardPaths::isTestModeEnabled()) {
      show();
      raise();
      activateWindow();
    }
    return true;
  }

  LV2UI_Resize resizeFeature{};

 protected:
  void closeEvent(QCloseEvent* event) override {
    // Defer plugin cleanup until its event loop has returned.
    closed = true;
    event->accept();
  }

 private:
  bool closed = false;
  bool setPixelSize(int width, int height) {
    if (width <= 0 || height <= 0 || width > 32768 || height > 32768) return false;
    const auto scale = widget()->devicePixelRatioF();
    const QSize size{int(std::ceil(width / scale)), int(std::ceil(height / scale))};
    const auto limit = screen()->availableGeometry().size() - QSize(48, 96);
    widget()->resize(size);
    resize(size.boundedTo(limit));
    return true;
  }
};

}  // namespace win_audio
