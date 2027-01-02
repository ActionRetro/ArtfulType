#!/usr/bin/env python3
"""Puts a Macintosh volume image into a BlueSCSI device image.

A device image is what a SCSI disk holds: a driver descriptor block, a
partition map, the SCSI driver, and then the volume. build-bluescsi-image.sh
makes one from nothing with djjr. This does it without djjr, for machines
that do not have it (the release workflow): it takes everything but the
volume from a device image that already exists and puts the new volume in
the volume's place. That only works if the new volume is exactly as large
as the old one, which is checked.

    make_device_image.py BASE.hda VOLUME.dsk OUT.hda
"""
import struct
import sys

BLOCK = 512


def find_hfs_partition(device):
    """Returns (offset, length) in bytes of the Apple_HFS partition."""
    if device[0:2] != b"ER":
        raise ValueError("not a device image: no driver descriptor block")
    index = 1
    count = 1
    while index <= count:
        entry = device[index * BLOCK:(index + 1) * BLOCK]
        if entry[0:2] != b"PM":
            raise ValueError(f"partition map entry {index} is missing")
        count, start, size = struct.unpack(">III", entry[4:16])
        kind = entry[48:80].split(b"\0")[0]
        if kind == b"Apple_HFS":
            return start * BLOCK, size * BLOCK
        index += 1
    raise ValueError("no Apple_HFS partition in the device image")


def make_device_image(base_path, volume_path, out_path):
    with open(base_path, "rb") as f:
        device = f.read()
    with open(volume_path, "rb") as f:
        volume = f.read()

    offset, length = find_hfs_partition(device)
    if len(volume) != length:
        raise ValueError(
            f"the volume is {len(volume)} bytes, but the partition holds {length}")
    if volume[1024:1026] != b"BD":
        raise ValueError("the volume image is not an HFS volume")

    with open(out_path, "wb") as f:
        f.write(device[:offset])
        f.write(volume)
        f.write(device[offset + length:])


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    try:
        make_device_image(sys.argv[1], sys.argv[2], sys.argv[3])
    except ValueError as error:
        sys.exit(f"make_device_image.py: {error}")
