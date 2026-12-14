#!/usr/bin/env python3
"""Audits the import tables of Zap's executables.

Usage: audit_imports.py PATH...    (an executable, or a directory: its *.exe and *.dll, and its ELF files)

Zap's Windows images import only ntdll.dll, kernel32.dll and kernelbase.dll, the three DLLs Windows maps into every
process: no other DLL in the import directory, none in the delay-load directory (ZAP.md, Phase 2 rule 1). Its Linux
images need only libc.so.6, at symbol versions no newer than GLIBC_2.34, so that they run on every distribution the reference app
supports (glibc 2.34 of Red Hat 9 and its rebuilds, as the reference app's client), and search no RPATH or RUNPATH. Prints
one line per image with its imports; exits 1 naming every image that imports anything else.
"""

import os
import struct
import sys

ALLOWED = {"ntdll.dll", "kernel32.dll", "kernelbase.dll"}
DIRECTORY_IMPORT, DIRECTORY_DELAY_IMPORT = 1, 13
ALLOWED_ELF = {"libc.so.6"}
NEWEST_GLIBC = (2, 34)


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


class Elf:
    """The needed libraries and symbol versions of a 64-bit little-endian ELF image."""

    def __init__(self, data):
        section_offset, = struct.unpack_from("<Q", data, 0x28)
        entry_size, count = struct.unpack_from("<HH", data, 0x3A)
        sections = [struct.unpack_from("<IIQQQQIIQQ", data, section_offset + i * entry_size) for i in range(count)]
        self.needed, self.versions, self.paths = [], [], []

        def string(table, offset):
            start = sections[table][4] + offset
            return data[start:data.index(b"\0", start)].decode("ascii")

        for _, kind, _, _, offset, size, link, _, _, _ in sections:
            if kind == 6:  # SHT_DYNAMIC: DT_NEEDED entries
                for position in range(offset, offset + size, 16):
                    tag, value = struct.unpack_from("<qQ", data, position)
                    if tag == 1:
                        self.needed.append(string(link, value))
                    elif tag in (15, 29):  # DT_RPATH, DT_RUNPATH
                        self.paths.append(string(link, value))
            elif kind == 0x6FFFFFFE:  # SHT_GNU_verneed: the versions needed of each library
                position = offset
                while True:
                    _, auxiliary_count, file, auxiliary, following = struct.unpack_from("<HHIII", data, position)
                    entry = position + auxiliary
                    for _ in range(auxiliary_count):
                        _, _, _, name, after = struct.unpack_from("<IHHII", data, entry)
                        self.versions.append((string(link, file), string(link, name)))
                        entry += after
                    if not following:
                        break
                    position += following


def glibc_version(name):
    """(2, 34) of GLIBC_2.34; None for other version names (GLIBC_PRIVATE, GLIBC_ABI_DT_RELR)."""
    parts = name[len("GLIBC_"):].split(".") if name.startswith("GLIBC_") else []
    return tuple(int(part) for part in parts) if parts and all(part.isdigit() for part in parts) else None


def audit_elf(path, data):
    image = Elf(data)
    extra = [name for name in image.needed if name not in ALLOWED_ELF]
    numbered = [(glibc_version(name), name) for _, name in image.versions if glibc_version(name)]
    newest = max(numbered)[1] if numbered else None
    late = sorted({name for version, name in numbered if version > NEWEST_GLIBC})
    print("%s: %s%s%s%s%s" % (os.path.basename(path), ", ".join(image.needed) or "no libraries",
                              ", newest %s" % newest if newest else "",
                              "  <- not allowed: " + ", ".join(extra) if extra else "",
                              "  <- newer than GLIBC_%d.%d: %s" % (NEWEST_GLIBC + (", ".join(late),)) if late else "",
                              "  <- search path: " + ", ".join(image.paths) if image.paths else ""))
    return not extra and not late and not image.paths


def images(paths):
    for path in paths:
        if os.path.isdir(path):
            for name in sorted(os.listdir(path)):
                full = os.path.join(path, name)
                if name.lower().endswith((".exe", ".dll")):
                    yield full
                elif os.path.isfile(full):
                    with open(full, "rb") as f:
                        if f.read(4) == b"\x7fELF":
                            yield full
        else:
            yield path


def main(argv=None):
    paths = sys.argv[1:] if argv is None else argv
    if not paths:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    failed, windows, linux = [], 0, 0
    for path in images(paths):
        with open(path, "rb") as f:
            data = f.read()
        if data[:4] == b"\x7fELF":
            linux += 1
            if not audit_elf(path, data):
                failed.append(os.path.basename(path))
            continue
        image = Pe(data)
        static = image.names(DIRECTORY_IMPORT, 20, 12)
        delayed = image.names(DIRECTORY_DELAY_IMPORT, 32, 4)
        extra = [name for name in static + delayed if name.lower() not in ALLOWED]
        windows += 1
        print("%s: %s%s%s" % (os.path.basename(path), ", ".join(static) or "no imports",
                              "; delay-load: " + ", ".join(delayed) if delayed else "",
                              "  <- not allowed: " + ", ".join(extra) if extra else ""))
        if extra:
            failed.append(os.path.basename(path))
    if not windows + linux:
        print("audit_imports: no images in %s" % ", ".join(paths), file=sys.stderr)
        return 1
    rules = []
    if windows:
        rules.append("%d Windows images %%s only %s" % (windows, ", ".join(sorted(ALLOWED))))
    if linux:
        rules.append("%d Linux images %%s only libc.so.6, at most GLIBC_%d.%d, without a search path"
                     % ((linux,) + NEWEST_GLIBC))
    if failed:
        print("audit_imports: FAILED: %s (the rule: %s)"
              % (", ".join(failed), "; ".join(rule % "may import" for rule in rules)))
        return 1
    print("audit_imports: %s" % "; ".join(rule % "import" for rule in rules))
    return 0


if __name__ == "__main__":
    sys.exit(main())
