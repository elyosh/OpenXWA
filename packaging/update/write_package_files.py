#!/usr/bin/env python3
"""Writes package-files.txt in a Windows or Linux package folder.

The file lists the files and folders at the top of the package, one on each
line. The updater moves exactly these when it installs a build, in this
order, and leaves every other file of the install folder alone. The program
is on the last line: once it is in place, the rest of the build is too. The
libraries come just before it, so the time during which the program and its
libraries could be of different builds is short.

usage: write_package_files.py <package folder> <program>
"""

import os
import sys

NAME = "package-files.txt"
# The updater reads up to 64 names, and package-files.txt itself is one.
MAX_NAMES = 63
MAX_LENGTH = 99


def is_library(name):
    return name.lower().endswith(".dll") or name == "lib"


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__.strip().splitlines()[-1])
    folder, program = sys.argv[1], sys.argv[2]
    names = sorted(name for name in os.listdir(folder) if name not in (NAME, program))
    if not os.path.isfile(os.path.join(folder, program)):
        raise SystemExit("{} has no {}".format(folder, program))
    for name in names + [program]:
        if name.startswith(".") or len(name) > MAX_LENGTH or not all(" " <= c <= "~" for c in name) \
                or any(c in name for c in "\\:"):
            raise SystemExit("the updater can't install an entry named {!r}".format(name))
    if len(names) + 1 > MAX_NAMES:
        raise SystemExit("the package has more than {} entries at its top".format(MAX_NAMES))
    ordered = [n for n in names if not is_library(n)] + [n for n in names if is_library(n)] + [program]
    with open(os.path.join(folder, NAME), "w", encoding="ascii", newline="\n") as f:
        f.write("".join(name + "\n" for name in ordered))


if __name__ == "__main__":
    main()
