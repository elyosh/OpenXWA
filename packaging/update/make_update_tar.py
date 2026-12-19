#!/usr/bin/env python3
"""Makes the tar archive of an update package.

The updater in the game reads this archive (aeron/src/update/tar.c). It is
in the ustar format and holds only files, folders and symbolic links. Times
and owners are 0, so the same files always give the same archive. The
caller compresses it with `zstd -19`.

The input is one of:
- a Windows or Linux package folder, or the .zip or .tar.xz made from it.
  The archive holds the folder's content, without the folder itself. The
  folder must have a package-files.txt that names every entry at its top
  (write_package_files.py).
- a macOS OpenXWA.app. The archive holds the bundle under its own name.

usage: make_update_tar.py <package folder, archive or .app> <output .tar>
"""

import os
import shutil
import stat
import sys
import tarfile
import tempfile
import zipfile

NAMES_FILE = "package-files.txt"


def fail(message):
    raise SystemExit("make_update_tar.py: " + message)


def unpack(archive, folder):
    """Extracts a package archive and returns the one folder that it holds."""
    if archive.endswith(".zip"):
        with zipfile.ZipFile(archive) as z:
            z.extractall(folder)
    else:
        with tarfile.open(archive) as t:
            # Older Pythons don't have the filter, and already keep the modes.
            if hasattr(tarfile, "tar_filter"):
                t.extractall(folder, filter="tar")
            else:
                t.extractall(folder)
    entries = os.listdir(folder)
    if len(entries) != 1 or not os.path.isdir(os.path.join(folder, entries[0])):
        fail("{} must hold one folder".format(archive))
    return os.path.join(folder, entries[0])


def check_names_file(folder):
    path = os.path.join(folder, NAMES_FILE)
    if not os.path.isfile(path):
        fail("{} has no {}".format(folder, NAMES_FILE))
    with open(path, encoding="ascii") as f:
        listed = set(line.strip() for line in f if line.strip())
    present = set(os.listdir(folder)) - {NAMES_FILE}
    if listed - {NAMES_FILE} != present:
        fail("{} doesn't match the folder: {}".format(
            NAMES_FILE, ", ".join(sorted((listed - {NAMES_FILE}) ^ present))))


def add(archive, path, name):
    """Adds `path` to the archive as `name`, and what it holds if it is a folder."""
    if any(c < " " or c in "\\:\x7f" for c in name):
        fail("the updater refuses the name {!r}".format(name))
    info = tarfile.TarInfo(name)
    status = os.lstat(path)
    try:
        if stat.S_ISLNK(status.st_mode):
            info.type = tarfile.SYMTYPE
            info.linkname = os.readlink(path)
            info.mode = 0o777
            if info.linkname.startswith("/") or ".." in info.linkname.split("/"):
                fail("the link {} points outside the package: {}".format(name, info.linkname))
            archive.addfile(info)
        elif stat.S_ISDIR(status.st_mode):
            info.type = tarfile.DIRTYPE
            info.mode = 0o755
            archive.addfile(info)
            for child in sorted(os.listdir(path)):
                add(archive, os.path.join(path, child), name + "/" + child)
        elif stat.S_ISREG(status.st_mode):
            info.size = status.st_size
            # A zip doesn't keep the mode of Windows programs, so the name
            # decides for them. The archive is then the same whether it is
            # made from the package folder or from its zip.
            program = status.st_mode & 0o111 or name.lower().endswith((".exe", ".dll"))
            info.mode = 0o755 if program else 0o644
            with open(path, "rb") as f:
                archive.addfile(info, f)
        else:
            fail("{} is not a file, a folder or a link".format(name))
    except ValueError as error:
        # tarfile refuses what the ustar format can't hold, such as a long path.
        fail("{}: {}".format(name, error))


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__.strip().splitlines()[-1])
    source, output = sys.argv[1].rstrip("/"), sys.argv[2]
    work = tempfile.mkdtemp(prefix="openxwa-update-tar.")
    try:
        if os.path.isfile(source):
            source = unpack(source, work)
        with tarfile.open(output, "w", format=tarfile.USTAR_FORMAT) as archive:
            if source.endswith(".app"):
                add(archive, source, os.path.basename(source))
            else:
                check_names_file(source)
                for child in sorted(os.listdir(source)):
                    add(archive, os.path.join(source, child), child)
    except BaseException:
        # A refused package must not leave half an archive behind.
        if os.path.exists(output):
            os.remove(output)
        raise
    finally:
        shutil.rmtree(work)


if __name__ == "__main__":
    main()
