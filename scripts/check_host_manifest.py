# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
"""Check the PE process manifest as data before launching a host test."""

import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def process_manifest(image):
    def read(fmt, offset):
        return struct.unpack_from(fmt, image, offset)

    if image[:2] != b"MZ":
        raise ValueError("missing DOS header")
    pe, = read("<I", 0x3C)
    if image[pe:pe + 4] != b"PE\0\0":
        raise ValueError("missing PE signature")
    sections, = read("<H", pe + 6)
    opt_size, = read("<H", pe + 20)
    opt = pe + 24
    magic, = read("<H", opt)
    directory = {0x10B: 96, 0x20B: 112}.get(magic)
    if directory is None or opt_size < directory + 24:
        raise ValueError("missing PE resource directory")
    count, = read("<I", opt + directory - 4)
    rva, size = read("<II", opt + directory + 16)
    if count < 3 or not rva or not size:
        raise ValueError("missing PE resource directory")

    def file_offset(rva, size):
        for i in range(sections):
            virtual_size, address, raw_size, raw = read(
                "<IIII", opt + opt_size + i * 40 + 8)
            delta = rva - address
            if (0 <= delta < max(virtual_size, raw_size) and
                    size <= raw_size - delta and raw + delta + size <= len(image)):
                return raw + delta
        raise ValueError("resource outside the image")

    base = file_offset(rva, size)
    resource = image[base:base + size]
    subdir = 0x80000000

    def entries(offset):
        named, ids = struct.unpack_from("<HH", resource, offset + 12)
        return [struct.unpack_from("<II", resource, offset + 16 + i * 8)
                for i in range(named + ids)]

    offset = 0
    for resource_id in (24, 1):  # RT_MANIFEST, CREATEPROCESS_MANIFEST_RESOURCE_ID
        matches = [value for key, value in entries(offset) if key == resource_id]
        if len(matches) != 1 or not matches[0] & subdir:
            raise ValueError("expected one embedded process manifest (type 24, ID 1)")
        offset = matches[0] & ~subdir

    languages = entries(offset)
    if len(languages) != 1 or languages[0][0] > 0xFFFF or languages[0][1] & subdir:
        raise ValueError("expected one process manifest language")
    data_rva, length, _, _ = struct.unpack_from("<IIII", resource, languages[0][1])
    if not length:
        raise ValueError("empty process manifest")
    start = file_offset(data_rva, length)
    return image[start:start + length]


def check(path):
    root = ET.fromstring(process_manifest(Path(path).read_bytes()))
    if (root.tag != "{urn:schemas-microsoft-com:asm.v1}assembly" or
            root.get("manifestVersion") != "1.0"):
        raise ValueError("invalid assembly element")
    ns = {"v3": "urn:schemas-microsoft-com:asm.v3"}
    levels = root.findall(
        "v3:trustInfo/v3:security/v3:requestedPrivileges/v3:requestedExecutionLevel", ns)
    if len(levels) != 1 or levels[0].attrib != {"level": "asInvoker", "uiAccess": "false"}:
        raise ValueError("manifest must request asInvoker with uiAccess disabled")


if __name__ == "__main__":
    try:
        check(sys.argv[1])
    except (IndexError, OSError, ValueError, struct.error, ET.ParseError) as error:
        sys.exit(f"Refusing to run: {error}")
