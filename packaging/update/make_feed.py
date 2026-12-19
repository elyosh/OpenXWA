#!/usr/bin/env python3
"""Writes the JSON text of an update feed.

The feed describes one build and its update packages. The game reads it
with aeron/src/update/feed.c, which is where its keys are checked. The text that this
script writes is what gets signed: the published feed is the signature in
base64 on the first line, followed by this text, byte for byte.

The version, the build number and the channel must be the values that the
packages were built with (XWA_VERSION, XWA_BUILD_NUMBER and
XWA_UPDATE_CHANNEL). The game refuses to finish an install when the build
that starts isn't the one that the feed described.

It needs the zstd program, to measure the unpacked packages.

usage: make_feed.py --channel development --version 70a22b3 --build 1532
           --download-url https://example.org/download/
           --package windows-x86_64 a.tar.zst --package linux-x86_64 b.tar.zst
           [--commit HASH] [--date TIME] [--notes FILE] [--notes-url URL]
           [--config-version N] --output feed.json
"""

import argparse
import hashlib
import json
import os
import re
import subprocess
import unicodedata

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# The oldest system that each package runs on: the Windows version, the glibc
# version on Linux (the host baseline of packaging/linux/Dockerfile) and the
# deployment target of packaging/macos/build-package.sh.
MIN_OS = {"windows-x86_64": "10.0", "linux-x86_64": "2.35", "macos-arm64": "13.0"}
# The version of the install steps that the packages need
# (AERON_UPDATE_UPDATER_VERSION in aeron/include/aeron/update.h).
UPDATER = 1
# The game shows up to 20 lines of notes, of up to 120 characters.
MAX_NOTES = 20
MAX_NOTE_LENGTH = 120


def git(*arguments):
    # The time zone is for the date, which the feed gives in UTC.
    return subprocess.run(["git", "-C", REPO, *arguments], check=True, stdout=subprocess.PIPE,
                          text=True, env=dict(os.environ, TZ="UTC")).stdout.strip()


def config_version():
    with open(os.path.join(REPO, "src", "xwa_app", "install_paths.h"), encoding="utf-8") as f:
        return int(re.search(r"#define XWA_CONFIG_VERSION (\d+)", f.read()).group(1))


def ascii_notes(path):
    """Reads the notes and makes them plain ASCII, which is all the game shows."""
    notes = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            # Splits an accented letter into the letter and its accent, and drops the accent.
            line = unicodedata.normalize("NFKD", line.strip())
            line = "".join(c if " " <= c <= "~" else "?" for c in line if not unicodedata.combining(c))
            if line:
                notes.append(line[:MAX_NOTE_LENGTH])
    return notes[:MAX_NOTES]


def describe_package(platform, path, url, version):
    digest = hashlib.sha512()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    unpacked = 0
    with subprocess.Popen(["zstd", "-d", "-c", path], stdout=subprocess.PIPE) as zstd:
        for block in iter(lambda: zstd.stdout.read(1 << 20), b""):
            unpacked += len(block)
    if zstd.returncode != 0:
        raise SystemExit("zstd can't read {}".format(path))
    return {
        "url": url + os.path.basename(path),
        "size": os.path.getsize(path),
        "unpacked_size": unpacked,
        "sha512": digest.hexdigest(),
        "min_os": MIN_OS[platform],
        "updater": UPDATER,
        "config_version": version,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--channel", required=True, choices=["stable", "development"])
    parser.add_argument("--version", required=True)
    parser.add_argument("--build", required=True, type=int)
    parser.add_argument("--commit", help="default: the commit that is checked out")
    parser.add_argument("--date", help="default: the date of --commit")
    parser.add_argument("--notes", metavar="FILE", help="a text file with one note on each line")
    parser.add_argument("--notes-url", default="")
    parser.add_argument("--download-url", required=True, help="where the packages are published; ends with /")
    parser.add_argument("--package", nargs=2, action="append", required=True, metavar=("PLATFORM", "FILE"))
    parser.add_argument("--config-version", type=int, help="default: XWA_CONFIG_VERSION of this checkout")
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    if args.build < 1:
        parser.error("--build must be 1 or more")
    if not args.download_url.startswith("https://") or not args.download_url.endswith("/"):
        parser.error("--download-url must start with https:// and end with /")
    if args.notes_url and not args.notes_url.startswith("https://"):
        parser.error("--notes-url must start with https://")
    commit = args.commit or git("rev-parse", "HEAD")
    date = args.date or git("show", "-s", "--format=%cd", "--date=format-local:%Y-%m-%dT%H:%M:%SZ", commit)
    version = args.config_version or config_version()
    packages = {}
    for platform, path in args.package:
        if platform not in MIN_OS or platform in packages:
            parser.error("--package {}: the platforms are {}, once each".format(platform, ", ".join(MIN_OS)))
        packages[platform] = describe_package(platform, path, args.download_url, version)

    feed = {"format": 1, "channel": args.channel, "build": args.build, "version": args.version,
            "commit": commit, "date": date}
    if args.notes:
        feed["notes"] = ascii_notes(args.notes)
    if args.notes_url:
        feed["notes_url"] = args.notes_url
    feed["packages"] = packages
    with open(args.output, "w", encoding="ascii", newline="\n") as f:
        f.write(json.dumps(feed, indent=2) + "\n")


if __name__ == "__main__":
    main()
