# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble the x64 Windows app from a UCRT64 build without relying on PATH."""
import argparse
import os
import re
from pathlib import Path
import shutil
import struct
import sys
import zipfile

from fetch import CABLE, download_files
from inventory import cargo_dependencies, inventory
from stage_plugins import stage_plugins


def check_build_paths(root, prefix):
    """Reject stale binaries and resources containing the builder's local paths."""
    paths = {Path.home(), Path(__file__).resolve().parents[1], prefix.resolve()}
    if os.environ.get("CARGO_HOME"):
        paths.add(Path(os.environ["CARGO_HOME"]).resolve())
    markers = set()
    for path in paths:
        if path == path.parent:
            continue
        variants = {str(path), path.as_posix()}
        if path.drive.endswith(":"):
            variants.add("/" + path.drive[0] + path.as_posix()[2:])
        for variant in variants:
            for encoding in ("utf-8", "utf-16le"):
                markers.add(variant.encode(encoding).lower())
    leaks = []
    for path in root.rglob("*"):
        if path.is_file():
            contents = path.read_bytes().lower()
            if any(marker in contents for marker in markers):
                leaks.append(path.relative_to(root).as_posix())
    if leaks:
        raise RuntimeError("Local paths found in the package. Rebuild the affected files: " + ", ".join(sorted(leaks)))


def imports(path):
    """Read the normal import table of one PE32+ image, without loading it."""
    data = path.read_bytes()

    def u32(offset):
        return struct.unpack_from("<I", data, offset)[0]

    pe = u32(60)
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError(f"{path} is not a PE file")
    machine, count, size, magic = struct.unpack_from("<HH12xH2xH", data, pe + 4)
    if machine != 0x8664 or magic != 0x20B:
        raise ValueError(f"Expected a 64-bit x86 binary in {path}")
    sections = [struct.unpack_from("<IIII", data, pe + 24 + size + 40 * i + 8)
                for i in range(count)]

    def offset(rva):
        for length, start, raw_size, file_offset in sections:
            if start <= rva < start + max(length, raw_size):
                return rva - start + file_offset
        raise ValueError(f"Invalid PE section in {path}")

    directory = u32(pe + 24 + 112 + 8)
    if directory:
        item = offset(directory)
        while name := u32(item + 12):
            start = offset(name)
            yield data[start:data.index(0, start)].decode("ascii").lower()
            item += 20


def copy_runtime(root, prefix):
    qt = prefix / "share/qt6"
    for folder in ["QtCore", "QtQml", "QtQuick", "QtGraphs", "QtGraphs2D", "QtQuick3D",
                   "Qt/labs/platform", "Qt/labs/folderlistmodel", "Qt/labs/qmlmodels", "Qt/labs/settings",
                   "QtNetwork", "QML", "org/kde"]:
        shutil.copytree(qt / "qml" / folder, root / "qml" / folder, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns(
                            "*.qmltypes", "designer", "DesignSupport", "tooling", "LocalStorage",
                            "lightmapviewer", "MaterialEditor", "ParticleEffects", "Particles3D", "Xr",
                            "AssetUtils", "Imagine", "FluentWinUI3", "Universal", "Material", "labs"))

    for name in [
        "platforms/qwindows.dll", "platforms/qoffscreen.dll", "styles/breeze6.dll",
        "styles/qmodernwindowsstyle.dll", "iconengines/qsvgicon.dll",
        "kiconthemes6/iconengines/KIconEnginePlugin.dll", "imageformats/qsvg.dll",
        "imageformats/qico.dll", "imageformats/qjpeg.dll", "imageformats/qgif.dll",
        "kf6/kirigami/platform/org.kde.desktop.dll", "kf6/ktranscript.dll",
        "tls/qschannelbackend.dll", "tls/qcertonlybackend.dll",
    ]:
        dest = root / "plugins" / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(qt / "plugins" / name, dest)
    (root / "qt.conf").write_text(
        "[Paths]\nPrefix=.\nPlugins=plugins\nQmlImports=qml\nTranslations=translations\n",
        encoding="utf-8")
    kde = prefix / "bin/data"
    shutil.copytree(kde / "color-schemes", root / "data/color-schemes", dirs_exist_ok=True)
    shutil.copy2(kde / "icontheme.rcc", root / "data")
    shutil.copytree(kde / "locale", root / "data/locale", dirs_exist_ok=True)

    binaries = {f.name.lower(): f for f in (prefix / "bin").glob("*.dll")}
    # ONNX Runtime uses Microsoft's redistributable runtime. Use the x64
    # redistributable directory supplied with Visual Studio, never System32.
    if os.getenv("VCToolsRedistDir"):
        base = Path(os.environ["VCToolsRedistDir"])
        redist = sorted(base.glob("x64/Microsoft.VC*.CRT"))
    else:
        vs = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Microsoft Visual Studio"
        redist = sorted(vs.glob("*/*/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT"))
    if redist:
        binaries.update({f.name.lower(): f for f in redist[-1].glob("*.dll")})
    system = Path(os.environ["WINDIR"]) / "System32"
    pending = list(root.rglob("*.dll")) + [root / "EasyEffects.exe"]
    processed = {f.name.lower() for f in root.glob("*.dll")}
    while pending:
        parent = pending.pop()
        for name in imports(parent):
            if name in processed or name.startswith(("api-ms-", "ext-ms-")):
                continue
            processed.add(name)
            if name in binaries:
                dll = binaries[name]
                shutil.copy2(dll, root)
                pending.append(root / dll.name)
            elif name.startswith(("msvcp14", "vcruntime14")):
                raise RuntimeError(f"Supply VCToolsRedistDir to include {name} for {parent.name}")
            elif not (system / name).is_file():
                raise RuntimeError(f"Missing dependency {name} for {parent.name}")


def rust_notices(notices, vendor):
    """Include license files for the exact crates used by the two DSP DLLs."""
    home = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo"))
    crates = {f"{name}-{version}": metadata for name, version, _, metadata in cargo_dependencies(vendor)}
    if not crates:
        raise RuntimeError("Cargo produced no dependency inventory.")
    parts = []
    for key, metadata in sorted(crates.items()):
        folders = list((home / "registry/src").glob("*/" + key))
        if not folders:
            raise RuntimeError(f"Missing crate sources for {key}")
        source = folders[0]
        parts.append(f"{key}\n{metadata.replace('|', ' ')}\n")
        for file in sorted(source.iterdir()):
            if file.is_file() and re.match(r"^(LICEN[CS]E|COPYING|NOTICE|COPYRIGHT|UNLICENSE)", file.name, re.I):
                parts.append(file.name + "\n" + file.read_text(encoding="utf-8", errors="replace") + "\n")
    (notices / "Rust-crates.txt").write_text("\n".join(parts), encoding="utf-8")


def licenses(root, prefix, vendor):
    shutil.copy2("LICENSE", root / "LICENSE.txt")
    notices = root / "licenses"
    shutil.copytree(prefix / "share/licenses", notices / "MSYS2", dirs_exist_ok=True)
    for project in ("lsp", "calf", "fat1.lv2", "rakarrack-plus", "zam-plugins", "zam-plugins/dpf",
                    "zam-plugins/dpf/dgl/src/pugl-upstream", "mda-lv2-1.2.10",
                    "DeepFilterNet", "HushMic", "zita-convolver-4.0.3", "onnxruntime-win-x64-1.32.0"):
        source = vendor / project
        target = notices / project
        target.mkdir(parents=True, exist_ok=True)
        for file in source.iterdir():
            if file.name.startswith(("LICENSE", "NOTICE", "COPYING", "ThirdPartyNotices")):
                if file.is_dir():
                    shutil.copytree(file, target / file.name, dirs_exist_ok=True)
                else:
                    shutil.copy2(file, target)
    (notices / "SOURCES.txt").write_text(inventory(prefix, root, vendor), encoding="utf-8")
    rust_notices(notices, vendor)
    shutil.copy2("build/msys-packages.txt", notices)
    for name in ["README.md", "THIRD-PARTY.md"]:
        shutil.copy2(Path("windows") / name, root)


def uninstall_list(root):
    # Include individual files and only attempt nonrecursive directory removal.
    paths = sorted(root.rglob("*"), reverse=True)
    lines = []
    for path in paths:
        name = str(path.relative_to(root)).replace("$", "$$")
        operation = "RMDir" if path.is_dir() else "Delete"
        lines.append(f'{operation} "$INSTDIR\\{name}"')
    Path("build/uninstall-files.nsh").write_text("\n".join(lines) + "\n", encoding="utf-8-sig")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=Path("build/w"))
    parser.add_argument("--vendor", type=Path, default=Path("build/vendor"))
    parser.add_argument("--prefix", type=Path, required=True, help="Absolute UCRT64 toolchain path")
    parser.add_argument("--output", type=Path, default=Path("dist/EasyEffects"))
    parser.add_argument("--zip", action="store_true")
    parser.add_argument("--with-cable", action="store_true", help="Include the unmodified VB-Audio ZIP alongside the app")
    args = parser.parse_args()
    root = args.output.resolve()
    root.mkdir(exist_ok=True, parents=True)
    if any(root.iterdir()):
        parser.error(f"Choose an empty directory for the portable build. {root} already contains files.")
    shutil.copy2(args.build / "bin/EasyEffects.exe", root)
    stage_plugins(args.vendor, root)
    copy_runtime(root, args.prefix)
    shutil.copytree(args.build / "locale", root / "data/locale", dirs_exist_ok=True)
    if args.with_cable:
        name, url, digest = CABLE
        download_files({name: (url, digest)})
        (root / "Optional").mkdir()
        shutil.copy2(Path("build/vendor") / name, root / "Optional")
    licenses(root, args.prefix, args.vendor)
    check_build_paths(root, args.prefix)
    uninstall_list(root)
    files = sorted(p for p in root.rglob("*") if p.is_file())
    print(f"Packaged {len(files)} files ({sum(p.stat().st_size for p in files) / 2**20:.1f} MiB)")
    if args.zip:
        archive = root.parent / "EasyEffects-Windows-x64.zip"
        with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=7) as z:
            for file in files:
                z.write(file, file.relative_to(root.parent))
        print(f"Portable archive at {archive}")


if __name__ == "__main__":
    sys.exit(main())
