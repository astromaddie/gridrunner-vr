#!/usr/bin/env python3
"""Makes the release install ZIP and SHA256SUMS from a finished Frame build.

  python3 tools/steam_frame/package_release.py VERSION WORK_DIR OUT_DIR

WORK_DIR is build.sh's work dir (it holds package/GridrunnerVR). OUT_DIR gets
GridrunnerVR-vVERSION-SteamFrame-install.zip and SHA256SUMS. The ZIP keeps the
executable bits, so it can be unzipped and run on the Frame as it is.
"""
import hashlib
import json
import os
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(os.path.dirname(HERE))

README = """Gridrunner VR {version} for Steam Frame
=========================================

A VR port of Gridrunner++ Enhanced Edition, Llamasoft's 2002 shooter, for the
Steam Frame. The game's assets are included, so there's nothing else you need.

Install on the Frame from a terminal or over SSH:

    ./install-gridrunner-vr.sh

or from a computer that can SSH to the headset:

    ./install-gridrunner-vr.sh --frame steamos@frame.local

Steam restarts once while it adds Gridrunner VR to the library. Then start it
from the library. Running the installer again upgrades it and keeps your saves
and settings, which live in ~/.local/share/Llamasoft on the headset.

./install-gridrunner-vr.sh --uninstall takes it back out (saves stay).

Source: https://github.com/astromaddie/gridrunner-vr (built from {revision})
The code is 0BSD. The game's artwork, audio and data stay Llamasoft's, see
GridrunnerVR/LICENSE.txt, GridrunnerVR/THIRD-PARTY-NOTICES.txt and
GridrunnerVR/LICENSES.
"""


def main() -> int:
    version, work, out = sys.argv[1], sys.argv[2], sys.argv[3]
    package = os.path.join(work, "package", "GridrunnerVR")
    meta = json.load(open(os.path.join(package, "BUILD-METADATA.json")))
    for needed in ("LICENSE.txt", "THIRD-PARTY-NOTICES.txt", "LICENSES", "assets", "grpp_enhanced_vr"):
        if not os.path.exists(os.path.join(package, needed)):
            raise SystemExit("package is missing " + needed)
    top = "GridrunnerVR-v%s-SteamFrame" % version
    name = top + "-install.zip"
    os.makedirs(out, exist_ok=True)
    path = os.path.join(out, name)

    def add(z, source, arc, executable=False):
        info = zipfile.ZipInfo.from_file(source, arc)
        info.external_attr = ((0o755 if executable else 0o644) | 0o100000) << 16
        info.compress_type = zipfile.ZIP_DEFLATED
        with open(source, "rb") as f:
            z.writestr(info, f.read())

    with zipfile.ZipFile(path, "w") as z:
        add(z, os.path.join(HERE, "install-gridrunner-vr.sh"), top + "/install-gridrunner-vr.sh", True)
        add(z, os.path.join(HERE, "steam_shortcut.py"), top + "/steam/steam_shortcut.py")
        for art in sorted(os.listdir(os.path.join(HERE, "art"))):
            add(z, os.path.join(HERE, "art", art), top + "/steam/art/" + art)
        for directory, _, names in sorted(os.walk(package)):
            for n in sorted(names):
                full = os.path.join(directory, n)
                rel = os.path.relpath(full, package).replace(os.sep, "/")
                add(z, full, top + "/GridrunnerVR/" + rel, os.access(full, os.X_OK) and not rel.startswith("assets/"))
        readme = zipfile.ZipInfo(top + "/README.txt", (2026, 1, 1, 0, 0, 0))
        readme.external_attr = (0o644 | 0o100000) << 16
        z.writestr(readme, README.format(version=version, revision=meta["source_revision"]))
    digest = hashlib.sha256(open(path, "rb").read()).hexdigest()
    with open(os.path.join(out, "SHA256SUMS"), "w") as f:
        f.write("%s  %s\n" % (digest, name))
    print("%s  %d bytes  %s" % (name, os.path.getsize(path), digest))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
