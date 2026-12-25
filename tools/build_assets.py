#!/usr/bin/env python3
"""
build_assets.py - stage the extracted PSP game tree for the Android APK.

The game data cannot live in the repository: the ISO, the bigfile and the
sound packages are Ubisoft's copyrighted property. This tool copies the
extracted UMD tree into the module's assets folder, where the Android build
picks it up and packages it into the APK.

The layout the loader expects is one directory per PSP device:

    app/src/main/assets/game/
      eboot.bin              the decrypted main module
      disc0/
        PSP_GAME/
          SYSDIR/...
          USRDIR/...
            IFRIT_BIN_PSP.BF
            JADE_PSP.INI
            images/...
            sound/bin/...
            video/...

so the PSP path "disc0:/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF" becomes the asset
"game/disc0/PSP_GAME/USRDIR/IFRIT_BIN_PSP.BF". The memory stick ("ms0:")
and the UMD ("umd:", "umd1:") show the same files, so they resolve to the
same subtree.

`eboot.bin` sits outside the disc tree on purpose: the app cannot decrypt the
EBOOT, so the module that tools/decrypt_eboot.sh produced is staged here and
read straight out of the APK before the guest starts. The guest never sees it
as a file.

The videos (USRDIR/video, 21 MPEG-4 PMF files) are skipped by default: they
are the bulk of the disc and the movie player is not part of the port yet.
The sound packages (USRDIR/sound/bin) are copied by default, because the
game reads them from the disc while it runs.

The destination is removed before the copy, so a re-run can never leave a
stale file behind, and it is checked against .gitignore: the game data must
never end up in a tracked file.

Only the subtree this tool writes ("<out>/disc0") is removed. Files that
other steps stage in the same directory are left alone.

Usage:
    python3 tools/build_assets.py
    python3 tools/build_assets.py --iso work/iso --out app/src/main/assets/game
    python3 tools/build_assets.py --no-skip-videos
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys

# The repository root, so the default paths do not depend on the working
# directory the tool is called from.
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

DEFAULT_ISO = "/root/gameport/work/iso"
DEFAULT_OUT = os.path.join(REPO_ROOT, "app", "src", "main", "assets", "game")

# The decrypted main module. The app cannot decrypt the EBOOT on its own, so
# the module that tools/decrypt_eboot.sh produced is staged next to the disc
# tree and read straight out of the APK at start-up.
DEFAULT_MODULE = os.path.join(REPO_ROOT, "work", "derived", "ifrit.dec.elf")
MODULE_ASSET = "eboot.bin"

# The tree that is copied, relative to the extracted ISO, and the device
# directory it lands in inside the assets folder.
GAME_DIR = "PSP_GAME"
DEVICE_DIR = "disc0"

# Directories below PSP_GAME that the two skip switches control.
VIDEO_DIR = "USRDIR/video"
SOUND_DIR = "USRDIR/sound/bin"


class BuildError(Exception):
    """Raised when the assets cannot be staged."""


def human_bytes(count: int) -> str:
    """Formats a byte count the way "du -h" does."""
    value = float(count)
    for unit in ("B", "K", "M", "G", "T"):
        if value < 1024.0 or unit == "T":
            if unit == "B":
                return "%d%s" % (int(value), unit)
            return "%.1f%s" % (value, unit)
        value /= 1024.0
    return "%.1fT" % value


def find_repository(path: str) -> str | None:
    """Returns the repository root above `path`, or None when there is none."""
    current = os.path.abspath(path)
    while True:
        if os.path.exists(os.path.join(current, ".git")):
            return current
        parent = os.path.dirname(current)
        if parent == current:
            return None
        current = parent


def is_git_ignored(path: str, repository: str) -> bool:
    """True when git would keep `path` out of the index."""
    relative = os.path.relpath(os.path.abspath(path), repository)
    # The .gitignore rules for a directory carry a trailing slash, so they
    # only match a path that is known to be a directory. Probe both forms.
    probes = [relative, relative + "/", os.path.join(relative, ".probe")]
    for probe in probes:
        result = subprocess.run(
            ["git", "-C", repository, "check-ignore", "-q", "--", probe],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if result.returncode == 0:
            return True
    return False


def check_destination(out_dir: str) -> None:
    """Refuses to stage the game data where git would track it."""
    repository = find_repository(out_dir)
    if repository is None:
        return
    if is_git_ignored(out_dir, repository):
        return
    raise BuildError(
        "%s is inside the repository at %s but is not covered by .gitignore.\n"
        "The game data is copyrighted and must never be committed; add the\n"
        "directory to a .gitignore file first."
        % (out_dir, repository)
    )


def copy_tree(source: str, destination: str, skipped: list[str]) -> tuple[int, int]:
    """Copies `source` into `destination`, skipping the listed subdirectories.

    Returns the number of files copied and their total size in bytes. The
    skipped paths are relative to `source` and are pruned as whole
    directories, so nothing below them is copied either.
    """
    skip_exact = {s.rstrip("/") for s in skipped}

    files = 0
    total = 0
    os.makedirs(destination, exist_ok=True)

    for root, dirnames, filenames in os.walk(source):
        relative_root = os.path.relpath(root, source)
        relative_root = "" if relative_root == "." else relative_root.replace(os.sep, "/")

        kept = []
        for name in sorted(dirnames):
            relative = name if not relative_root else relative_root + "/" + name
            if relative in skip_exact:
                continue
            kept.append(name)
        dirnames[:] = kept

        target_root = os.path.join(destination, relative_root) if relative_root else destination
        os.makedirs(target_root, exist_ok=True)

        for name in sorted(filenames):
            source_file = os.path.join(root, name)
            target_file = os.path.join(target_root, name)
            # copy2 keeps the timestamps, which makes two runs comparable.
            shutil.copy2(source_file, target_file)
            files += 1
            total += os.path.getsize(target_file)

    return files, total


def disk_usage(path: str) -> int:
    """The space the tree occupies on disk, in bytes."""
    total = 0
    for root, _dirnames, filenames in os.walk(path):
        for name in filenames:
            try:
                info = os.lstat(os.path.join(root, name))
            except OSError:
                continue
            # st_blocks counts the 512 byte units the file actually occupies.
            total += getattr(info, "st_blocks", 0) * 512
    return total


def describe_layout(path: str, prefix: str = "") -> list[str]:
    """Lists the directories of the staged tree, one per line."""
    lines = []
    try:
        names = sorted(os.listdir(path))
    except OSError:
        return lines
    for name in names:
        full = os.path.join(path, name)
        if not os.path.isdir(full):
            continue
        lines.append(prefix + name)
        lines.extend(describe_layout(full, prefix + name + "/"))
    return lines


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="Stage the extracted PSP game tree for the Android APK.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__)
    parser.add_argument("--iso", default=DEFAULT_ISO,
                        help="extracted PSP ISO tree (default: %s)" % DEFAULT_ISO)
    parser.add_argument("--out", default=DEFAULT_OUT,
                        help="destination directory (default: %s)" % DEFAULT_OUT)
    parser.add_argument("--skip-videos", dest="skip_videos", action="store_true",
                        help="skip USRDIR/video (the default)")
    parser.add_argument("--no-skip-videos", dest="skip_videos", action="store_false",
                        help="copy USRDIR/video as well")
    parser.add_argument("--skip-sound", dest="skip_sound", action="store_true",
                        help="skip USRDIR/sound/bin")
    parser.add_argument("--no-skip-sound", dest="skip_sound", action="store_false",
                        help="copy USRDIR/sound/bin as well (the default)")
    parser.add_argument("--module", default=DEFAULT_MODULE,
                        help="decrypted main module to stage as game/eboot.bin "
                             "(default: %s)" % DEFAULT_MODULE)
    parser.add_argument("--no-module", dest="stage_module", action="store_false",
                        help="do not stage the decrypted main module")
    parser.add_argument("--patch-world-start", dest="patch_world_start",
                        action="store_true",
                        help="apply the experimental 0x347600 world-start patch "
                             "to the staged eboot.bin (disabled by default)")
    parser.set_defaults(skip_videos=True, skip_sound=False, stage_module=True,
                        patch_world_start=False)
    args = parser.parse_args(argv)

    iso_dir = os.path.abspath(args.iso)
    out_dir = os.path.abspath(args.out)

    source = os.path.join(iso_dir, GAME_DIR)
    if not os.path.isdir(source):
        raise BuildError(
            "%s does not contain %s; run tools/extract_iso.sh first"
            % (iso_dir, GAME_DIR))

    check_destination(out_dir)

    skipped = []
    if args.skip_videos:
        skipped.append(VIDEO_DIR)
    if args.skip_sound:
        skipped.append(SOUND_DIR)

    # The staged subtree is rebuilt from scratch, so a file that is gone from
    # the ISO cannot survive in the assets. The rest of the destination is
    # left alone: other steps may have staged files there.
    destination = os.path.join(out_dir, DEVICE_DIR, GAME_DIR)
    device_root = os.path.join(out_dir, DEVICE_DIR)
    if os.path.isdir(device_root):
        shutil.rmtree(device_root)

    files, total = copy_tree(source, destination, skipped)

    # The decrypted module goes next to the disc tree: the app reads it
    # before the guest starts, and the guest never sees it as a file.
    module_bytes = 0
    if args.stage_module:
        module_source = os.path.abspath(args.module)
        if not os.path.isfile(module_source):
            raise BuildError(
                "%s is missing; run tools/decrypt_eboot.sh first, or pass\n"
                "--no-module to stage the disc tree without the executable"
                % module_source)
        module_target = os.path.join(out_dir, MODULE_ASSET)
        shutil.copy2(module_source, module_target)
        module_bytes = os.path.getsize(module_target)

        if args.patch_world_start:
            # Opt-in legacy workaround: patch the load-state byte initialiser
            # at file offset 0x347600 (virtual address 0x08B4B500).
            # Left disabled by default so unmodified decrypted EBOOTs are used.
            kWorldStartPatchOffset = 0x347600
            kWorldStartPatchBytes = bytes([0x34, 0x04, 0x00, 0x00])
            with open(module_target, "r+b") as module_file:
                module_file.seek(kWorldStartPatchOffset)
                current = module_file.read(4)
                if current != bytes([0x34, 0x04, 0x00, 0xFE]):
                    raise BuildError(
                        "world-start patch target mismatch at 0x%06X: "
                        "expected 34 04 00 FE, got %s"
                        % (kWorldStartPatchOffset, current.hex()))
                module_file.seek(kWorldStartPatchOffset)
                module_file.write(kWorldStartPatchBytes)

    usage = disk_usage(out_dir)

    print("source       : %s" % source)
    print("destination  : %s" % out_dir)
    print("skipped      : %s" % (", ".join(skipped) if skipped else "nothing"))
    print("files copied : %d" % files)
    print("bytes copied : %d (%s)" % (total, human_bytes(total)))
    if args.stage_module:
        print("module       : %s -> %s (%s)"
              % (module_source, MODULE_ASSET, human_bytes(module_bytes)))
    print("disk usage   : %s (%d bytes)" % (human_bytes(usage), usage))
    print()
    print("staged layout:")
    for line in describe_layout(out_dir):
        print("  %s/" % line)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except BuildError as error:
        print("build_assets.py: %s" % error, file=sys.stderr)
        sys.exit(1)
