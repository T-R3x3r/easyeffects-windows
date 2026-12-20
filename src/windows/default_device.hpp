// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QProcess>
#include <QString>
#include <array>
#include <memory>

namespace win_audio {

enum class SwitchResult { active, alreadySelected, unavailable, restoreFailed };

// One transaction covers either playback or recording. The role order is
// Windows eConsole, eMultimedia, eCommunications. Some Windows versions
// change multiple roles together, so always read the actual selections.
template <typename Policy>
class DefaultSelection {
 public:
  explicit DefaultSelection(Policy& provider) : policy(provider) {}
  DefaultSelection(const DefaultSelection&) = delete;
  DefaultSelection& operator=(const DefaultSelection&) = delete;
  ~DefaultSelection() { restore(); }

  SwitchResult apply(const QString& target, bool calls) {
    if (!selected.isEmpty() || target.isEmpty() || !policy.available(target)) return SwitchResult::unavailable;
    Roles wanted;
    for (unsigned role = 0; role < initial.size(); ++role) {
      initial[role] = policy.current(role);
      if (initial[role].isEmpty()) return SwitchResult::unavailable;
      wanted[role] = role == 2 && !calls ? initial[role] : target;
    }
    if (initial == wanted) return SwitchResult::alreadySelected;

    selected = target;
    manageCalls = true;  // Also cover any secondary changes during rollback.
    for (unsigned role = 0; role < initial.size(); ++role) {
      const auto now = policy.current(role);
      if (now == wanted[role]) continue;
      if ((now != initial[role] && now != selected) || !policy.change(role, wanted[role])) return rollback();
    }
    for (unsigned role = 0; role < initial.size(); ++role) {
      if (policy.current(role) != wanted[role]) return rollback();
    }
    manageCalls = calls;
    return SwitchResult::active;
  }

  bool restore() {
    if (selected.isEmpty()) return true;
    bool ok = true;
    const unsigned count = manageCalls ? 3 : 2;
    // Snapshot the desired state before the first write. When Windows links
    // roles, changing one can itself move the default for calls.
    Roles wanted;
    for (unsigned role = 0; role < initial.size(); ++role) {
      auto current = policy.current(role);
      if (current.isEmpty()) ok = false;
      wanted[role] = role < count && current == selected ? initial[role] : current;
    }
    for (unsigned role = 0; role < initial.size(); ++role) {
      if (wanted[role].isEmpty() || policy.current(role) == wanted[role]) continue;
      if (!policy.available(wanted[role]) || !policy.change(role, wanted[role])) ok = false;
    }
    for (unsigned role = 0; role < initial.size(); ++role) {
      if (policy.current(role) != wanted[role]) ok = false;
    }
    selected.clear();
    return ok;
  }

 private:
  using Roles = std::array<QString, 3>;
  Policy& policy;
  Roles initial;
  QString selected;
  bool manageCalls = false;
  SwitchResult rollback() {
    return restore() ? SwitchResult::unavailable : SwitchResult::restoreFailed;
  }
};

// Only created by an explicit confirmation in Routing. The child process
// holds the snapshot while the audio route is active. Its stdin closes on
// normal shutdown and also if the GUI exits abnormally.
class DefaultDevice {
 public:
  ~DefaultDevice() { stop(); }
  SwitchResult start(const QString& target, bool recording, bool calls);
  bool stop();
  [[nodiscard]] bool exited() const;
  [[nodiscard]] const QString& target() const { return endpoint; }

 private:
  std::unique_ptr<QProcess> worker;
  QString endpoint;
};

int runDefaultDeviceHelper();
bool defaultDeviceInterfaceAvailable(bool recording);

}  // namespace win_audio
