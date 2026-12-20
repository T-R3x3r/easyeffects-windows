# SPDX-License-Identifier: GPL-3.0-or-later
"""Collect the source tree, plugin sources, Rust crates and signed MSYS2 source packages."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import subprocess
import zipfile

from fetch import DOWNLOADS, REPOS
from inventory import cargo_dependencies, inventory, packages


def verify(file, expected):
    with file.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()
    if actual != expected:
        raise ValueError(f"Unexpected SHA-256 for {file}")


def msys_source(package, folder, prefix):
    filename = package.split("/")[-1]
    for suffix in ["", ".sig"]:
        path = folder / (filename + suffix)
        if not path.is_file():
            tmp = path.with_suffix(path.suffix + ".part")
            subprocess.run(["curl.exe", "--fail", "--silent", "--show-error", "--location",
                            "--retry", "4", package + suffix, "--output", str(tmp)], check=True)
            tmp.replace(path)
    # Verify against the keyring that the build's own package manager uses.
    gpg = prefix.resolve().parent / "usr/bin/gpg.exe"
    sig = subprocess.run([gpg, "--homedir", "/etc/pacman.d/gnupg", "--batch",
                          "--no-auto-key-retrieve", "--verify", filename + ".sig", filename],
                         cwd=folder, capture_output=True)
    if sig.returncode:
        raise RuntimeError(f"Signature verification failed for {filename}\n{sig.stderr.decode(errors='replace')}")
    return filename


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="The tested package directory")
    parser.add_argument("--prefix", type=Path, default=Path("build/msys64/ucrt64"))
    parser.add_argument("--vendor", type=Path, default=Path("build/vendor"))
    parser.add_argument("--cache", type=Path, default=Path("build/windows-sources"))
    parser.add_argument("--download-only", action="store_true", help="Preload signed dependency archives")
    args = parser.parse_args()
    if not (args.directory / "EasyEffects.exe").is_file():
        parser.error("Choose the folder containing EasyEffects.exe")
    folder = args.cache / "msys"
    folder.mkdir(parents=True, exist_ok=True)
    downloads = sorted({row[2] for row in packages(args.prefix, args.directory)})
    with ThreadPoolExecutor(max_workers=3) as pool:
        for i, name in enumerate(pool.map(lambda url: msys_source(url, folder, args.prefix), downloads), 1):
            print(f"{i}/{len(downloads)} verified {name}", flush=True)
    if args.download_only:
        return

    sources = (args.directory / "licenses/SOURCES.txt").read_text(encoding="utf-8")
    if inventory(args.prefix, args.directory, args.vendor) != sources or "Local development build" in sources:
        raise RuntimeError("The package inventory and clean source checkout must match. Rebuild before archiving.")
    output = args.directory.parent / "EasyEffects-Windows-Sources.zip"
    application = args.cache / "easy-effects.tar.gz"
    subprocess.run(["git", "archive", "--prefix=easy-effects/", "-o", str(application), "HEAD"], check=True)

    def archive(repo, revision, filename, paths=()):
        dest = (args.cache / (filename + ".tar.gz")).resolve()
        # For a partial Windows checkout, the Git default would unpack the
        # whole tree just to get its attributes, including the reserved name.
        attrs = ["--worktree-attributes"] if paths else []
        subprocess.run(["git", "-C", str(repo), "archive", *attrs, "--prefix=" + filename + "/",
                        "-o", str(dest), revision, "--", *paths], check=True)
        return dest

    temporary = output.with_suffix(".zip.part")
    with zipfile.ZipFile(temporary, "w", allowZip64=True) as z:
        z.write(application, "easy-effects.tar.gz")
        z.write(args.directory / "licenses/SOURCES.txt", "SOURCES.txt")
        z.write("windows/README.md", "README.md")
        z.write("windows/THIRD-PARTY.md", "THIRD-PARTY.md")
        z.write("LICENSE", "LICENSE.txt")
        for name, (_, revision) in sorted(REPOS.items()):
            # Omit unrelated Rakarrack documentation with reserved Windows filenames.
            paths = ["src", "LV2_Effects", "cmake", "COPYING"] if name == "rakarrack-plus" else []
            src = archive(args.vendor / name, revision, name, paths)
            z.write(src, "plugins/" + src.name)
        dpf = archive(args.vendor / "zam-plugins/dpf", "HEAD", "dpf")
        z.write(dpf, "plugins/dpf.tar.gz")
        pugl = archive(args.vendor / "zam-plugins/dpf/dgl/src/pugl-upstream", "HEAD", "pugl-upstream")
        z.write(pugl, "plugins/pugl-upstream.tar.gz")
        for name, (_, sha) in sorted(DOWNLOADS.items()):
            src = args.vendor / name
            verify(src, sha)
            z.write(src, "plugins/" + name)
        home = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo"))
        for name, version, digest, _ in sorted(set(cargo_dependencies(args.vendor))):
            src = next((home / "registry/cache").glob(f"*/{name}-{version}.crate"))
            verify(src, digest)
            z.write(src, "crates/" + src.name)
        for url in downloads:
            name = url.split("/")[-1]
            for suffix in ["", ".sig"]:
                z.write(folder / (name + suffix), "msys2/" + name + suffix)
    temporary.replace(output)
    print(f"Source bundle at {output}")


if __name__ == "__main__":
    main()
