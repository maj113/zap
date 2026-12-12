#!/usr/bin/env python3
"""Audits the import tables of Zap's Windows executables.

Usage: audit_imports.py PATH...    (an executable, or a directory: its *.exe and *.dll)

Zap's Windows images import only ntdll.dll, kernel32.dll and kernelbase.dll, the three DLLs Windows maps into every
process: no other DLL in the import directory, none in the delay-load directory (ZAP.md, Phase 2 rule 1). Prints one
line per image with its imports; exits 1 naming every image that imports anything else.
"""

import os
import struct
import sys

ALLOWED = {"ntdll.dll", "kernel32.dll", "kernelbase.dll"}
DIRECTORY_IMPORT, DIRECTORY_DELAY_IMPORT = 1, 13


class Pe:
    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise ValueError("not a PE image")
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE image")
        section_count, _, _, _, optional_size, _ = struct.unpack_from("<HIIIHH", data, pe + 6)
        optional = pe + 24
        magic = struct.unpack_from("<H", data, optional)[0]
        directories = optional + (112 if magic == 0x20B else 96)
        count = struct.unpack_from("<I", data, directories - 4)[0]
        self.directories = [struct.unpack_from("<II", data, directories + 8 * i) if i < count else (0, 0)
                            for i in range(16)]
        self.sections = []
        for i in range(section_count):
            entry = optional + optional_size + 40 * i
            virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from("<IIII", data, entry + 8)
            self.sections.append((virtual_address, max(virtual_size, raw_size), raw_pointer))

    def offset(self, rva):
        for virtual_address, size, raw_pointer in self.sections:
            if virtual_address <= rva < virtual_address + size:
                return raw_pointer + rva - virtual_address
        raise ValueError("RVA 0x%x lies outside every section" % rva)

    def string(self, rva):
        start = self.offset(rva)
        return self.data[start:self.data.index(b"\0", start)].decode("ascii")

    def names(self, directory, entry_size, name_offset):
        """The DLL names of an import (20-byte entries) or delay-load (32-byte entries) directory."""
        found = []
        rva, _ = self.directories[directory]
        position = self.offset(rva) if rva else None
        while position is not None:
            name = struct.unpack_from("<I", self.data, position + name_offset)[0]
            if not name:
                break
            found.append(self.string(name))
            position += entry_size
        return found


def images(paths):
    for path in paths:
        if os.path.isdir(path):
            for name in sorted(os.listdir(path)):
                if name.lower().endswith((".exe", ".dll")):
                    yield os.path.join(path, name)
        else:
            yield path


def main(argv=None):
    paths = sys.argv[1:] if argv is None else argv
    if not paths:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    failed, audited = [], 0
    for path in images(paths):
        with open(path, "rb") as f:
            image = Pe(f.read())
        static = image.names(DIRECTORY_IMPORT, 20, 12)
        delayed = image.names(DIRECTORY_DELAY_IMPORT, 32, 4)
        extra = [name for name in static + delayed if name.lower() not in ALLOWED]
        audited += 1
        print("%s: %s%s%s" % (os.path.basename(path), ", ".join(static) or "no imports",
                              "; delay-load: " + ", ".join(delayed) if delayed else "",
                              "  <- not allowed: " + ", ".join(extra) if extra else ""))
        if extra:
            failed.append(os.path.basename(path))
    if not audited:
        print("audit_imports: no images in %s" % ", ".join(paths), file=sys.stderr)
        return 1
    if failed:
        print("audit_imports: FAILED: %s import DLLs other than %s" % (", ".join(failed), ", ".join(sorted(ALLOWED))))
        return 1
    print("audit_imports: %d images import only %s" % (audited, ", ".join(sorted(ALLOWED))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
