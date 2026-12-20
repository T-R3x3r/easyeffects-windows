# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the Windows integration tests in a portable build with an isolated PATH."""
from pathlib import Path
import argparse
import os
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--results", type=Path, default=Path("build/windows-check"))
    parser.add_argument("--wasapi", action="store_true", help="Exercise a real playback device using silence")
    parser.add_argument("--native", action="store_true", help="Render on the native Qt Windows platform")
    parser.add_argument("--mode", help="Run one test mode instead of the full suite")
    args = parser.parse_args()
    exe = (args.directory / "EasyEffects.exe").resolve(strict=True)
    env = os.environ.copy()
    system = Path(env["WINDIR"])
    env["PATH"] = str(system / "System32") + ";" + str(system)
    for name in list(env):
        if name.startswith(("QT_", "QML", "QSG_", "LADSPA_", "LV2_", "KDE_", "XDG_")):
            env.pop(name)
    env.update(QT_LOGGING_TO_CONSOLE="1", QT_FORCE_STDERR_LOGGING="1", QML_DISABLE_DISK_CACHE="1",
               QT_QPA_PLATFORM="windows" if args.native else "offscreen")
    if args.native:
        # Keep animation ticks running on the intentionally hidden window.
        env["QSG_RENDER_LOOP"] = "basic"
    else:
        env["QT_QUICK_BACKEND"] = "software"
    modes = ["ui", "dsp", "preset", "ipc", "defaults"]
    if args.native:
        modes.append("editors")
    if args.wasapi:
        modes.append("wasapi")
    failures = []
    for mode in ([args.mode] if args.mode else modes):
        if not mode.replace("-", "").replace("_", "").isalnum():
            parser.error("Invalid test name")
        folder = (args.results / mode).resolve()
        folder.mkdir(parents=True, exist_ok=True)
        env.update(EE_WINDOWS_TEST=mode, EE_TEST_DIR=str(folder))
        log = folder / "run.log"
        with log.open("wb") as stream:
            try:
                process = subprocess.run([exe], cwd=folder, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                         timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)
                code = process.returncode
            except subprocess.TimeoutExpired:
                code = -1
        report = log.read_text(encoding="utf-8", errors="replace")
        errors = [line for line in report.splitlines() if any(token in line for token in (
            "FAIL ", "ReferenceError:", "TypeError:", "is not installed", "is not a type",
            "is unavailable", "Cannot assign", "Cannot read property", "Binding loop", "panicked at",
            "Cannot parse", "Could not initialize", "Unable to assign", "module could not be loaded",
            "failed to load component", "Property value set multiple times", "is not defined", "Cannot assign to"))]
        if mode == "dsp" and report.count("TEST EFFECT ") < 33:
            errors.append("Incomplete effect inventory")
        if code or "END TEST 0 failures" not in report or errors:
            failures.append(mode)
            print(f"{mode} failed with code {code}. See {log}")
            print("\n".join(errors[:12] or report.splitlines()[-10:]))
        else:
            print(f"{mode} passed {report.count('PASS ')} checks")
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
