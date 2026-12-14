#!/usr/bin/env python3
"""Copies the DLLs that a Windows program folder needs but does not have yet.

Usage: collect-dlls.py STAGE_DIR SEARCH_DIR [--scan-strings] [--list FILE]

STAGE_DIR is the folder that will be packed: it holds spool.exe, the Qt DLLs and
plugins that windeployqt put there, and whatever else was copied in. SEARCH_DIR is
the folder of the toolchain's DLLs (for MSYS2 UCRT64, /ucrt64/bin).

Every .exe and .dll under STAGE_DIR is read for the DLLs it imports. A name that is
not in STAGE_DIR but is in SEARCH_DIR is copied into the top of STAGE_DIR and read
in turn, until nothing new turns up. A name found in neither is a Windows system
DLL (kernel32.dll, d3d11.dll, nvcuda.dll, and so on) and is left to Windows.

--scan-strings also treats a DLL name that appears as plain text in a file as an
import, which covers libraries that a program loads by name while it runs.
--list FILE writes the names of the DLLs that were copied, one per line.

The import tables are read here and not with ldd, so the script needs only Python.
"""

import argparse
import os
import re
import shutil
import struct
import sys


def rva_to_offset(rva, sections):
    for virtual_address, virtual_size, raw_pointer, raw_size in sections:
        if virtual_address <= rva < virtual_address + max(virtual_size, raw_size):
            return raw_pointer + (rva - virtual_address)
    return None


def read_cstring(data, offset):
    end = data.find(b"\0", offset)
    if end < 0:
        end = len(data)
    return data[offset:end].decode("ascii", "replace")


def imported_names(path):
    """The names of the DLLs a PE file imports, normally and delay-loaded."""
    with open(path, "rb") as handle:
        data = handle.read()
    if len(data) < 0x40 or data[:2] != b"MZ":
        return set()
    (pe_offset,) = struct.unpack_from("<I", data, 0x3C)
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        return set()
    (section_count,) = struct.unpack_from("<H", data, pe_offset + 6)
    (optional_size,) = struct.unpack_from("<H", data, pe_offset + 20)
    optional = pe_offset + 24
    (magic,) = struct.unpack_from("<H", data, optional)
    if magic == 0x20B:      # PE32+
        directories = optional + 112
    elif magic == 0x10B:    # PE32
        directories = optional + 96
    else:
        return set()

    sections = []
    table = optional + optional_size
    for index in range(section_count):
        entry = table + 40 * index
        virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from("<IIII", data, entry + 8)
        sections.append((virtual_address, virtual_size, raw_pointer, raw_size))

    names = set()

    def directory(index):
        return struct.unpack_from("<II", data, directories + 8 * index)

    import_rva, _ = directory(1)
    if import_rva:
        offset = rva_to_offset(import_rva, sections)
        while offset is not None and offset + 20 <= len(data):
            fields = struct.unpack_from("<IIIII", data, offset)
            if fields == (0, 0, 0, 0, 0):
                break
            name_offset = rva_to_offset(fields[3], sections)
            if name_offset is not None:
                names.add(read_cstring(data, name_offset))
            offset += 20

    delay_rva, _ = directory(13)
    if delay_rva:
        offset = rva_to_offset(delay_rva, sections)
        while offset is not None and offset + 32 <= len(data):
            fields = struct.unpack_from("<8I", data, offset)
            if fields[1] == 0:
                break
            name_offset = rva_to_offset(fields[1], sections)
            if name_offset is not None:
                names.add(read_cstring(data, name_offset))
            offset += 32

    return names


DLL_TEXT = re.compile(rb"[A-Za-z0-9_+.\-]{3,80}\.dll", re.IGNORECASE)


def mentioned_names(path):
    with open(path, "rb") as handle:
        data = handle.read()
    return {match.decode("ascii") for match in DLL_TEXT.findall(data)}


def find_files(root):
    for directory, _, files in os.walk(root):
        for name in files:
            if name.lower().endswith((".dll", ".exe", ".com")):
                yield os.path.join(directory, name)


def main():
    parser = argparse.ArgumentParser(description="Copy the DLLs a program folder still needs.")
    parser.add_argument("stage")
    parser.add_argument("search")
    parser.add_argument("--scan-strings", action="store_true")
    parser.add_argument("--list")
    args = parser.parse_args()

    stage = os.path.abspath(args.stage)
    search = os.path.abspath(args.search)
    if not os.path.isdir(stage) or not os.path.isdir(search):
        sys.exit("collect-dlls.py: both folders must exist")

    # Windows compares DLL names without regard to case.
    available = {name.lower(): name for name in os.listdir(search) if name.lower().endswith(".dll")}
    present = {name.lower() for _, _, files in os.walk(stage) for name in files if name.lower().endswith(".dll")}

    copied = []
    scanned = set()
    queue = list(find_files(stage))
    while queue:
        path = queue.pop()
        if path in scanned:
            continue
        scanned.add(path)
        try:
            wanted = imported_names(path)
            if args.scan_strings:
                wanted |= mentioned_names(path)
        except (OSError, struct.error):
            continue
        for name in sorted(wanted):
            key = name.lower()
            if key in present or key not in available:
                continue
            target = os.path.join(stage, available[key])
            shutil.copy2(os.path.join(search, available[key]), target)
            present.add(key)
            copied.append(available[key])
            queue.append(target)

    for name in sorted(copied, key=str.lower):
        print("copied", name)
    print("%d DLLs copied, %d files read" % (len(copied), len(scanned)))

    if args.list:
        with open(args.list, "w", encoding="utf-8") as handle:
            for name in sorted(copied, key=str.lower):
                handle.write(name + "\n")


if __name__ == "__main__":
    main()
