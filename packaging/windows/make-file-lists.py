#!/usr/bin/env python3
"""Writes the file lists that spool.nsi includes.

Usage: make-file-lists.py STAGE_DIR OUTPUT_DIR

Reads every file under STAGE_DIR and writes two NSIS include files to OUTPUT_DIR:

  install-files.nsh    SetOutPath and File lines that put each file in place
  uninstall-files.nsh  Delete and RMDir lines that take exactly those files out

The uninstaller removes the files that the installer put there and nothing else,
so a folder that someone chose for the installation, and files that the person
added to it, are safe.
"""

import os
import sys


def escape(text):
    # In an NSIS string $ starts a variable and " ends the string.
    return text.replace("$", "$$").replace('"', "$\\\"")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    stage = os.path.abspath(sys.argv[1])
    output = os.path.abspath(sys.argv[2])
    if not os.path.isdir(stage):
        sys.exit("make-file-lists.py: no such folder: " + stage)
    os.makedirs(output, exist_ok=True)

    folders = {"": []}
    for directory, subdirectories, files in os.walk(stage):
        subdirectories.sort()
        relative = os.path.relpath(directory, stage)
        relative = "" if relative == "." else relative.replace(os.sep, "\\")
        folders[relative] = sorted(files)

    def ordered(reverse_depth=False):
        sign = -1 if reverse_depth else 1
        return sorted(folders, key=lambda name: (sign * name.count("\\"), name.lower()))

    def joined(relative, name=""):
        """A path below the program folder, with only the parts escaped."""
        parts = [escape(part) for part in (relative, name) if part]
        return "\\".join(parts)

    with open(os.path.join(output, "install-files.nsh"), "w", encoding="utf-8") as handle:
        for relative in ordered():
            if not folders[relative]:
                continue
            destination = "$INSTDIR" + ("\\" + joined(relative) if relative else "")
            handle.write('SetOutPath "%s"\n' % destination)
            for name in folders[relative]:
                handle.write('File "${STAGE}\\%s"\n' % joined(relative, name))

    with open(os.path.join(output, "uninstall-files.nsh"), "w", encoding="utf-8") as handle:
        for relative in ordered():
            for name in folders[relative]:
                handle.write('Delete "$INSTDIR\\%s"\n' % joined(relative, name))
        # Deepest folders first, so that a folder empties before it is tried.
        for relative in ordered(reverse_depth=True):
            if relative:
                handle.write('RMDir "$INSTDIR\\%s"\n' % joined(relative))

    count = sum(len(files) for files in folders.values())
    print("%d files in %d folders" % (count, len([f for f in folders if folders[f]])))


if __name__ == "__main__":
    main()
