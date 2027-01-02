#!/usr/bin/env python3
"""Unpacks a MacBinary file into the two files a Macintosh file is kept
as on a system without resource forks: NAME with the data fork, and
._NAME (AppleDouble) with the resource fork and the Finder's type and
creator. That is the form `sit` reads on Linux to make a StuffIt archive
(see build-release-artifacts.sh).

    make_appledouble.py FILE.bin OUT_DIR [NAME]

NAME is the file's name on the Macintosh; the one in the MacBinary
header if it is left out.
"""
import os
import struct
import sys

APPLEDOUBLE_MAGIC = 0x00051607
APPLEDOUBLE_VERSION = 0x00020000
ENTRY_RESOURCE_FORK = 2
ENTRY_FINDER_INFO = 9


def padded(length):
    """MacBinary pads each fork to a multiple of 128 bytes."""
    return (length + 127) // 128 * 128


def make_appledouble(bin_path, out_dir, name=None):
    with open(bin_path, "rb") as f:
        data = f.read()

    header = data[:128]
    if len(header) < 128 or header[0] != 0 or not 1 <= header[1] <= 63:
        raise ValueError(f"{bin_path} is not a MacBinary file")
    if name is None:
        name = header[2:2 + header[1]].decode("mac_roman")
    file_type = header[65:69]
    creator = header[69:73]
    flags = bytes([header[73], header[101]])
    data_length, resource_length = struct.unpack(">II", header[83:91])

    data_fork = data[128:128 + data_length]
    start = 128 + padded(data_length)
    resource_fork = data[start:start + resource_length]
    if len(data_fork) != data_length or len(resource_fork) != resource_length:
        raise ValueError(f"{bin_path} is shorter than its header says")

    # FInfo (type, creator, flags, location, folder) and FXInfo, 16 bytes each
    finder_info = file_type + creator + flags + bytes(6) + bytes(16)

    entries = [(ENTRY_FINDER_INFO, finder_info), (ENTRY_RESOURCE_FORK, resource_fork)]
    offset = 26 + 12 * len(entries)
    out = struct.pack(">II16sH", APPLEDOUBLE_MAGIC, APPLEDOUBLE_VERSION, bytes(16), len(entries))
    for entry_id, body in entries:
        out += struct.pack(">III", entry_id, offset, len(body))
        offset += len(body)
    for _, body in entries:
        out += body

    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, name), "wb") as f:
        f.write(data_fork)
    with open(os.path.join(out_dir, "._" + name), "wb") as f:
        f.write(out)


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    try:
        make_appledouble(*sys.argv[1:])
    except ValueError as error:
        sys.exit(f"make_appledouble.py: {error}")
