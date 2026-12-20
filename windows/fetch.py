# SPDX-License-Identifier: GPL-3.0-or-later
"""Fetch and verify pinned sources for the Windows audio dependencies."""
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ROOT / "build/vendor"
REPOS = {
    "calf": ("calf-studio-gear/calf", "a1b72e10ddf15c905bc10d7deb82d889f575475c"),
    "fat1.lv2": ("x42/fat1.lv2", "96b3da42673b8bb270e49acc6727ee7f9d53a20d"),
    "zam-plugins": ("zamaudio/zam-plugins", "f1df4d76c2154dbea6946245e2d43f2f1157a4a0"),
    "rakarrack-plus": ("Stazed/rakarrack-plus", "283a038ce4f01a317429201141504ea5189bb4c7"),
    "DeepFilterNet": ("Rikorose/DeepFilterNet", "7b14b895fe7fc42cab72b4a4c1e49c982bd6404b"),
    "HushMic": ("Fovty/HushMic", "11dd486d49c9377060b752497b6e0d462d1f8de0"),
}
# Separate, unmodified optional package. Never run the driver installer
# from the build, packaging or Easy Effects setup programs.
CABLE = ("VBCABLE_Driver_Pack46.zip",
         "https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip",
         "bc44e8974191a5a2427d6c979e2dab08dbb09925f3f435dfa2f0ba3e45b6eb90")
DOWNLOADS = {
    "lsp.tar.gz": (
        "https://github.com/lsp-plugins/lsp-plugins/releases/download/1.2.37/lsp-plugins-src-1.2.37.tar.gz",
        "ae7f22b249b41a37db965229ae2ab7237330f83279369f9961277d8bf10d2df4"),
    "mda.tar.xz": (
        "https://download.drobilla.net/mda-lv2-1.2.10.tar.xz",
        "aeea5986a596dd953e2997421a25e45923928c6286c4c8c36e5ef63ca1c2a75a"),
    "zita.tar.bz2": (
        "https://kokkinizita.linuxaudio.org/linuxaudio/downloads/zita-convolver-4.0.3.tar.bz2",
        "9aa11484fb30b4e6ef00c8a3281eebcfad9221e3937b1beb5fe21b748d89325f"),
    "dpdfnet8_48khz_hr.onnx": (
        "https://github.com/Fovty/HushMic/releases/download/v1.0.0/dpdfnet8_48khz_hr.onnx",
        "7b3afbb260a08fe9af3d16e3bda992971be1e7e951d1dee7c2d235f5c43f5631"),
    "onnx.zip": (
        "https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-win-x64-1.32.0.zip",
        "aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127"),
}


def checkout(name, upstream, revision):
    path = VENDOR / name
    git = ["git", "-c", "core.autocrlf=false", "-c", "core.longpaths=true", "-C", str(path)]
    if not (path / ".git").exists():
        path.mkdir(exist_ok=True)
        if any(path.iterdir()):
            raise RuntimeError(f"Unexpected files in {path}")
        subprocess.run([*git, "init", "--quiet"], check=True)
        subprocess.run([*git, "remote", "add", "origin", f"https://github.com/{upstream}.git"], check=True)
    head = subprocess.run([*git, "rev-parse", "--verify", "HEAD"], capture_output=True, text=True)
    if head.returncode:
        subprocess.run([*git, "fetch", "--depth=1", "origin", revision], check=True)
        # One upstream help image has the reserved Windows name con.jpg.
        paths = ["src", "LV2_Effects", "cmake", "COPYING"] if name == "rakarrack-plus" else ["."]
        subprocess.run([*git, "restore", "--source=" + revision, "--worktree", "--staged", "--", *paths], check=True)
        subprocess.run([*git, "update-ref", "HEAD", revision], check=True)
    elif head.stdout.strip() != revision:
        raise RuntimeError(f"{path} is at a different revision. Use a fresh build directory.")
    patch = ROOT / "windows/patches" / (name + ".diff")
    if patch.is_file():
        reverse = subprocess.run([*git, "apply", "--check", "-R", patch], capture_output=True)
        if reverse.returncode:
            subprocess.run([*git, "apply", patch], check=True)
    if name == "zam-plugins":
        subprocess.run([*git, "submodule", "update", "--init", "--recursive", "--depth=1", "dpf"], check=True)


def download_files(files):
    VENDOR.mkdir(parents=True, exist_ok=True)
    for name, (url, digest) in files.items():
        dest = VENDOR / name
        if not dest.is_file():
            part = dest.with_suffix(dest.suffix + ".part")
            subprocess.run(["curl.exe", "--fail", "--location", "--retry", "3", url, "--output", part], check=True)
            if hashlib.sha256(part.read_bytes()).hexdigest() != digest:
                raise RuntimeError(f"Checksum mismatch for {part}")
            part.replace(dest)
        if hashlib.sha256(dest.read_bytes()).hexdigest() != digest:
            raise RuntimeError(f"Checksum mismatch for {dest}")


def main():
    download_files(DOWNLOADS)
    for directory, archive in [("lsp", "lsp.tar.gz"), ("mda-lv2-1.2.10", "mda.tar.xz"),
                               ("zita-convolver-4.0.3", "zita.tar.bz2")]:
        dest = VENDOR / directory
        if not dest.exists():
            dest.mkdir()
            subprocess.run(["tar.exe", "-xf", VENDOR / archive, "--strip-components=1", "-C", dest], check=True)
    if not (VENDOR / "onnxruntime-win-x64-1.32.0/lib/onnxruntime.dll").exists():
        with zipfile.ZipFile(VENDOR / "onnx.zip") as archive:
            archive.extractall(VENDOR)

    for name, (upstream, revision) in REPOS.items():
        checkout(name, upstream, revision)
    shutil.copyfile(ROOT / "windows/DeepFilterNet.lock", VENDOR / "DeepFilterNet/Cargo.lock")
    shutil.copyfile(ROOT / "windows/rakarrack/CMakeLists.txt", VENDOR / "rakarrack-plus/CMakeLists.txt")

    # The source release contains the whole LSP suite. Build all families
    # referenced by Easy Effects and leave unrelated studio plugins out.
    modules = {"SHARED", "COMP_DELAY", "COMPRESSOR", "EXPANDER", "FILTER", "GATE", "LIMITER",
               "LOUD_COMP", "MB_COMPRESSOR", "MB_GATE", "PARA_EQUALIZER"}
    recipe = VENDOR / "lsp/plugins.mk"
    lines = []
    for line in recipe.read_text(encoding="utf-8").splitlines():
        match = re.match(r"^  LSP_PLUGINS_(\w+)", line)
        if not match or match[1] in modules:
            lines.append(line)
    updated = "\n".join(lines).rstrip() + "\n\n"
    if updated != recipe.read_text(encoding="utf-8"):
        recipe.write_bytes(updated.encode("utf-8"))


if __name__ == "__main__":
    main()
