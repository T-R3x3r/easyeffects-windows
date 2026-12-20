// SPDX-License-Identifier: GPL-3.0-or-later
// No Windows COM calls. Simulate independent, coupled and failing device
// roles, including changes made by the user while the app is running.
#include <cstdio>
#include "windows/cable.hpp"
#include "windows/default_device.hpp"

namespace {
using namespace win_audio;
struct FakePolicy {
  std::array<QString, 3> roles{"speaker", "music", "headset"};
  QString missing;
  int failure = -1;
  int writes = 0;
  bool coupled = false;
  bool communicationFollows = false;
  bool lie = false;

  bool available(const QString& name) const { return name != missing; }
  QString current(unsigned role) const { return roles.at(role); }
  bool change(unsigned role, const QString& id) {
    ++writes;
    if (failure == int(role) && id == "cable") return false;
    if (lie) return true;
    roles.at(role) = id;
    if (role < 2 && coupled) roles[1 - role] = id;
    if (role < 2 && communicationFollows) roles[2] = id;
    return true;
  }
};
}  // namespace

int main() {
  int failed = 0;
  auto check = [&](bool good, const char* text) {
    std::printf("%s %s\n", good ? "PASS" : "FAIL", text);
    if (!good) ++failed;
  };
  using enum SwitchResult;
  FakePolicy api;
  const auto original = api.roles;
  DefaultSelection route(api);
  check(route.apply("", true) == unavailable && api.writes == 0, "No target");
  api.missing = "cable";
  check(route.apply("cable", false) == unavailable && api.writes == 0, "Device unavailable");
  api.missing.clear();
  api.roles[1].clear();
  check(route.apply("cable", true) == unavailable && api.writes == 0, "No complete snapshot");
  api.roles = original;
  check(route.apply("cable", false) == active && api.roles[0] == "cable" && api.roles[1] == "cable" &&
            api.roles[2] == "headset", "Preserve calls by default");
  check(route.restore() && api.roles == original, "Restore different original selections");
  check(route.restore() && api.roles == original, "Repeat stop safely");
  check(route.apply("cable", true) == active && api.roles[2] == "cable", "Explicitly include calls");
  api.roles[0] = "user-chosen";
  check(route.restore() && api.roles[0] == "user-chosen" && api.roles[1] == "music" &&
            api.roles[2] == "headset", "Preserve an intervening manual change");
  api.roles = original;
  api.failure = 1;
  check(route.apply("cable", false) == unavailable && api.roles == original, "Rollback a partial switch");
  api.failure = 2;
  check(route.apply("cable", true) == unavailable && api.roles == original, "Rollback failed call routing");
  api.failure = -1;
  api.lie = true;
  check(route.apply("cable", true) == unavailable && api.roles == original, "Require a successful readback");
  api.lie = false;
  api.roles.fill("cable");
  check(route.apply("cable", true) == alreadySelected, "Already the Windows default");
  api.roles.fill("speaker");
  api.roles[2] = "calls";
  api.coupled = api.communicationFollows = true;
  check(route.apply("cable", false) == active && api.roles[2] == "calls", "Unlink automatic call changes");
  check(route.restore() && api.roles[0] == "speaker" && api.roles[1] == "speaker" && api.roles[2] == "calls",
        "Restore linked media roles");
  check(route.apply("cable", false) == active, "Begin before changing the call device");
  api.roles[2] = "new-headset";
  check(route.restore() && api.roles[2] == "new-headset", "Preserve a new call device across a linked restore");
  api.coupled = api.communicationFollows = false;
  api.roles = original;
  check(route.apply("cable", false) == active, "Begin before device loss");
  api.missing = "speaker";
  check(!route.restore() && api.roles[1] == "music", "Report missing previous device and restore the other roles");
  api.missing.clear();
  api.roles = original;
  {
    DefaultSelection owned(api);
    check(owned.apply("cable", true) == active, "Start a scoped switch");
  }
  check(api.roles == original, "Restore on scope exit");

  Endpoint feed{"play-cable", "CABLE Input (VB-Audio Virtual Cable)", false};
  Endpoint capture{"mic-cable", "CABLE Output (VB-Audio Virtual Cable)", true};
  Endpoint other{"another", "CABLE-A Input (VB-Audio Cable A)", false};
  Endpoint speakers{"headphones", "Headphones (USB Audio)", false};
  check(feedback(&capture, &feed), "Detect a loop through both ends of a cable");
  check(feedback(&feed, &feed), "Detect direct loopback");
  check(!feedback(&capture, &other) && !feedback(&capture, &speakers), "Allow independent cable and headphone");
  check(cableName(speakers.label).isEmpty(), "Never offer a physical speaker as a virtual cable");
  return failed ? 1 : 0;
}
