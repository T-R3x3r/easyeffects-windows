# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a component and source inventory for a Windows Easy Effects package."""
import argparse
from pathlib import Path
import subprocess
import sys
import tomllib

from fetch import CABLE, REPOS, DOWNLOADS


def cargo_dependencies(vendor):
    for manifest, package in [(vendor / "DeepFilterNet/Cargo.toml", "deep-filter-ladspa"),
                              (Path("windows/dpdfnet/Cargo.toml"), "ee-dpdfnet")]:
        result = subprocess.run(
            ["cargo", "tree", "--manifest-path", str(manifest), "--package", package, "--locked",
             "--offline", "--prefix", "none", "--edges", "normal", "--format", "{p}|{l}|{r}"],
            check=True, stdout=subprocess.PIPE, encoding="utf-8")
        lock = tomllib.loads(manifest.with_name("Cargo.lock").read_text(encoding="utf-8"))
        hashes = {(row["name"], row["version"]): row.get("checksum", "") for row in lock["package"]}
        for line in result.stdout.splitlines():
            item, separator, metadata = line.removesuffix(" (*)").partition("|")
            if not separator or " (" in item or " v" not in item:
                continue  # Local projects have their own notice directories.
            name, version = item.split(" v", 1)
            yield name, version, hashes[(name, version)], metadata


def packages(prefix, directory):
    database = prefix.parent / "var/lib/pacman/local"
    if not database.is_dir():
        raise FileNotFoundError(f"MSYS2 package database missing at {database}")
    dlls = set()
    resources = set()
    # Mirror the paths in package.copy_runtime. Some KDE packages supply only
    # translations or data to the app, even when their libraries aren't loaded.
    for file in directory.rglob("*"):
        if not file.is_file():
            continue
        path = file.relative_to(directory).as_posix()
        if file.suffix.lower() == ".dll":
            dlls.add(file.name.lower())
        elif path.startswith("data/"):
            resources.add("ucrt64/bin/" + path)
        elif path.startswith(("qml/", "plugins/")):
            resources.add("ucrt64/share/qt6/" + path)
    # Include build inputs without a unique runtime DLL.
    extra = {"miniaudio", "nlohmann-json", "ladspa-sdk", "lv2", "dlfcn", "breeze-icons",
             "breeze", "kirigami", "kirigami-addons", "qqc2-desktop-style", "gcc", "headers",
             "crt", "gcc-libs", "libwinpthread", "webrtc-audio-processing-1"}
    for package in sorted(database.glob("mingw-w64-ucrt-x86_64-*")):
        fields = {}
        for record in (package / "desc").read_text(encoding="utf-8").split("\n\n"):
            key, _, value = record.partition("\n")
            fields[key.strip("%")] = value.strip()
        name = fields["NAME"].removeprefix("mingw-w64-ucrt-x86_64-")
        files = (package / "files").read_text(encoding="utf-8").splitlines()
        matches = sorted({entry.rsplit("/", 1)[-1] for entry in files
                          if entry.lower().endswith(".dll") and entry.rsplit("/", 1)[-1].lower() in dlls})
        resource_count = len(resources.intersection(files))
        if resource_count:
            matches.append(f"{resource_count} resource files")
        if name not in extra and not matches:
            continue
        base = fields.get("BASE", "mingw-w64-" + name)
        version = fields["VERSION"].split(":")[-1]
        url = f"https://repo.msys2.org/mingw/sources/{base}-{version}.src.tar.zst"
        yield name, fields["VERSION"], url, matches


def inventory(prefix, directory, vendor):
    lines = ["Windows build source inventory", ""]
    revision = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True)
    if revision.returncode == 0:
        digest = revision.stdout.strip()
        dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"],
                               capture_output=True, text=True, check=True).stdout
        lines.append("https://github.com/T-R3x3r/easyeffects-windows/tree/" + digest)
        if dirty.strip():
            lines.append("Local development build with additional source changes")
    lines += ["", "Pinned source trees and archives", ""]
    for key, (repo, commit) in sorted(REPOS.items()):
        lines.append(f"{key}  https://github.com/{repo}/tree/{commit}")
    for name, path in [("DPF", "dpf"), ("pugl", "dpf/dgl/src/pugl-upstream")]:
        revision = subprocess.check_output(["git", "-C", str(vendor / "zam-plugins" / path),
                                            "rev-parse", "HEAD"], text=True).strip()
        lines.append(f"{name}  https://github.com/DISTRHO/{name}/tree/{revision}")
    for name, (url, sha) in sorted(DOWNLOADS.items()):
        lines.append(f"{name}  {url}  SHA256 {sha}")
    lines.append("ONNX Runtime sources  https://github.com/microsoft/onnxruntime/tree/v1.32.0")
    if (directory / "Optional" / CABLE[0]).is_file():
        lines += ["", "Separate optional donationware package from www.vb-cable.com by VB-Audio",
                  f"{CABLE[0]}  {CABLE[1]}  SHA256 {CABLE[2]}"]
    lines += ["", "MSYS2 source packages", ""]
    for name, version, url, files in packages(prefix, directory):
        lines.extend([f"{name}  {version}  {url}", "    " + ", ".join(files)])
    lines += ["", "Rust dependency archives", ""]
    for name, version, sha, _ in sorted(set(cargo_dependencies(vendor))):
        url = f"https://static.crates.io/crates/{name}/{name}-{version}.crate"
        lines.append(f"{name}  {url}  SHA256 {sha}")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--prefix", type=Path, default=Path("build/msys64/ucrt64"))
    parser.add_argument("--vendor", type=Path, default=Path("build/vendor"))
    args = parser.parse_args()
    sys.stdout.write(inventory(args.prefix, args.directory, args.vendor))
