# SPDX-License-Identifier: GPL-3.0-or-later
"""Place the external plugin bundles next to a Windows EasyEffects executable."""
from pathlib import Path
import argparse
import re
import shutil


def stage_plugins(vendor, destination):
    lv2 = destination / "lv2"
    ladspa = destination / "ladspa"
    ladspa.mkdir(parents=True, exist_ok=True)
    for path in ["lsp/INSTALL/lib/lv2/lsp-plugins.lv2", "zam-plugins/bin/ZaMaximX2.lv2"]:
        shutil.copytree(vendor / path, lv2 / Path(path).name, dirs_exist_ok=True)

    fat = lv2 / "fat1.lv2"
    fat.mkdir(parents=True, exist_ok=True)
    for f in ["fat1.dll", "fat1.ttl", "manifest.ttl", "presets.ttl"]:
        shutil.copy2(vendor / "fat1.lv2/build" / f, fat)

    calf = lv2 / "calf.lv2"
    shutil.copytree(vendor / "calf/out/calf.lv2", calf, dirs_exist_ok=True)
    shutil.copy2(vendor / "calf/out/src/libcalf.dll", calf)
    manifest = calf / "manifest.ttl"
    manifest.write_bytes(manifest.read_bytes().replace(b"<calf.so>", b"<libcalf.dll>"))

    # Only advertise plugins whose binaries and metadata are installed.
    mda = lv2 / "mda.lv2"
    source = vendor / "mda-lv2-1.2.10/out/mda.lv2"
    mda.mkdir(parents=True, exist_ok=True)
    for name in ["Loudness.ttl", "Loudness.dll"]:
        shutil.copy2(source / name, mda)
    text = (source / "manifest.ttl").read_text(encoding="utf-8")
    intro = text.split("\nmda:Ambience\n")[0]
    entry = re.search(r"\nmda:Loudness\n[^.]*?<Loudness\.ttl>.*?<Loudness\.dll> \.", text, re.S)
    (mda / "manifest.ttl").write_text(intro + entry[0] + "\n", encoding="utf-8")

    rkr = lv2 / "rkrlv2.lv2"
    source = vendor / "rakarrack-plus/LV2_Effects/ttl"
    rkr.mkdir(parents=True, exist_ok=True)
    shutil.copy2(vendor / "rakarrack-plus/out/rkrlv2.dll", rkr)
    for file in source.glob("stereoharm_no_midi*.ttl"):
        shutil.copy2(file, rkr)
    text = (source / "manifest.ttl").read_text(encoding="utf-8")
    intro = text.split("\n#####")[0]
    entries = [p for p in text.split("\n\n") if "StereoHarm_no_mid>" in p]
    assert entries and "lv2:binary" in entries[0]
    (rkr / "manifest.ttl").write_text(intro + "\n\n" + "\n\n".join(entries).replace(
        "rakarrack-plus-lv2.so", "rkrlv2.dll") + "\n", encoding="utf-8")

    shutil.copy2(vendor / "DeepFilterNet/target/release/deep_filter_ladspa.dll",
                 ladspa / "libdeep_filter_ladspa.dll")
    shutil.copy2(vendor / "dpdfnet/release/dpdfnet_ladspa.dll", ladspa / "libdpdfnet_ladspa.dll")
    for dll in ("onnxruntime.dll", "onnxruntime_providers_shared.dll"):
        shutil.copy2(vendor / "onnxruntime-win-x64-1.32.0/lib" / dll, destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--vendor", type=Path, default=Path("build/vendor"))
    args = parser.parse_args()
    stage_plugins(args.vendor, args.destination)
