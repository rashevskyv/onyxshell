"""Publish a GitHub release of the current build, so onyxshell on consoles sees the update.

Usage: python tools/release.py [--dry-run]

Builds every part, then creates the release v<version> on rashevskyv/onyxshell with the
ZIP for people and the separate files that consoles download to update themselves. The tag must not exist yet. Needs the GitHub CLI (gh), signed in.
"""
import os
import re
import zipfile
from pathlib import Path
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
REPO = "rashevskyv/onyxshell"

# file on disk -> name in the release, and where it goes on the SD card
ASSETS = [
    ("onyxshell.nro", "onyxshell.nro", "config/onyxshell/onyxshell.nro"),
    ("core/onyxcore.nsp", "onyxcore.nsp", "atmosphere/contents/0100000000001000/exefs.nsp"),
    ("overlay/onyxoverlay.nsp", "onyxoverlay.nsp", "atmosphere/contents/010000000000100C/exefs.nsp"),
    ("loader/onyxloader.nsp", "onyxloader.nsp", "atmosphere/contents/0100000000001009/exefs.nsp` and `sd:/config/onyxshell/onyxloader.nsp"),
    ("switcher/onyxshell.nro", "onyxshell-switcher.nro", "switch/onyxshell/onyxshell.nro"),
]


def version():
    with open(os.path.join(ROOT, "source", "version.hpp"), encoding="utf-8") as f:
        return re.search(r'NXS_VERSION "([^"]+)"', f.read()).group(1)


def main():
    dry = "--dry-run" in sys.argv
    import home
    home.build()                                  # every part from the current sources (no version bump)
    v = version()
    tag = "v" + v
    if subprocess.run(["gh", "release", "view", tag, "--repo", REPO], capture_output=True).returncode == 0:
        sys.exit(f"{tag} already exists. Build a new version first (tools/deploy.py).")
    notes = Path(ROOT, "docs", f"{tag}.md")
    if notes.exists() and "<!-- uk\n" not in notes.read_text("utf-8"):   # the update window shows this list in Ukrainian (source/notes.hpp)
        sys.exit(f"docs/{tag}.md has no Ukrainian list:\n<!-- uk\n- Новинка\n-->")
    stage = os.path.join(ROOT, "build", "release")   # asset names come from file names: copy under the release names
    os.makedirs(stage, exist_ok=True)
    archive = Path(stage, f"onyxshell-{v}.zip")
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, name, _ in ASSETS:
            z.write(Path(ROOT, src), name)
        for name in ("install.bat", "install.ps1"):
            z.write(Path(ROOT, "install", name), name)
        for name in ("README.md", "README.uk.md", "LICENSE", "docs/home.png", "docs/library.png", "third_party/hbl32/LICENSE.md"):
            z.write(Path(ROOT, name), name)
    with zipfile.ZipFile(archive) as z:
        if z.testzip():
            sys.exit("Archive verification failed")
    # Окремі файли — для оновлення з самої консолі (source/update.cpp): воно завантажує їх і звіряє з SHA-256 від GitHub
    raw = []
    for src, name, _ in ASSETS:
        dst = Path(stage, name)
        dst.write_bytes(Path(ROOT, src).read_bytes())
        raw.append(str(dst))
    cmd = ["gh", "release", "create", tag, "--repo", REPO, "--title", f"Onyx Shell {v}",
           "--target", subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
           str(archive), *raw]
    cmd += ["--notes-file", str(notes)] if notes.exists() else ["--generate-notes"]
    if dry:
        print(archive)
        return
    subprocess.run(cmd, check=True)
    print(f"published {tag}")


if __name__ == "__main__":
    main()
