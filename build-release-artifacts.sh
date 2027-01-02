#!/bin/bash
# Makes the files of a release from an application that is already
# built, without the local test setup that deploy.sh and
# package-release.sh work in (vmac/, djjr). The release workflow
# (.github/workflows/release.yml) runs this; it can be run by hand too.
#
#   build-release-artifacts.sh ArtfulType.bin BASE_DIR OUT_DIR
#
# ArtfulType.bin is the application as MacBinary, as the build leaves
# it. BASE_DIR holds the three disk images of an earlier release:
#
#   ArtfulType-800K.dsk   ArtfulType-20MB.dsk   HD1_ArtfulType.hda
#
# The disk images start up a Macintosh, so they have Apple's system
# software on them, which is not in this repository and cannot be made
# from it. An earlier release's images have it: this takes them, puts
# the new application and guide on them in place of the old ones, and
# leaves the rest as it is.
#
# Needs hfsutils (hmount, hcopy, ...) and python3. For the StuffIt
# archive it needs sit (https://github.com/thecloudexpanse/sit) as well:
# on the PATH, or named in the environment variable SIT. Without it the
# archive is left out.
#
# OUT_DIR gets:
#
#   ArtfulType.bin        the application alone, as MacBinary
#   ArtfulType.sit        the application and the guide, as a StuffIt archive
#   ArtfulType-800K.dsk   floppy that starts up a Macintosh, with the application
#   ArtfulType-20MB.dsk   hard disk volume with the application, Disk Copy
#                         4.2 and the floppy as a Disk Copy image
#   HD1_ArtfulType.hda    the same volume as a BlueSCSI device image
set -euo pipefail

if [ $# -ne 3 ]; then
    sed -n '2,31p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi

HERE="$(cd "$(dirname "$0")" && pwd)"
BIN="$1"
BASE="$2"
OUT="$3"

GUIDE="$HERE/doc/START_HERE.md"
GUIDE_NAME="START_HERE.md"
FLOPPY_IMAGE_NAME="ArtfulType 800K"
DISK_NAME="The Artful Type"

for f in "$BIN" "$GUIDE" "$BASE/ArtfulType-800K.dsk" "$BASE/ArtfulType-20MB.dsk" \
         "$BASE/HD1_ArtfulType.hda"; do
    if [ ! -s "$f" ]; then
        echo "build-release-artifacts.sh: $f is missing or empty" >&2
        exit 1
    fi
done

mkdir -p "$OUT"
FLOPPY="$OUT/ArtfulType-800K.dsk"
VOLUME="$OUT/ArtfulType-20MB.dsk"
DEVICE="$OUT/HD1_ArtfulType.hda"
WRAPPED="$OUT/.floppy-diskcopy.img"

# The size of the application's resource fork, from the MacBinary header:
# what the copy on a disk must come to.
APP_SIZE=$(python3 -c 'import struct, sys; print(struct.unpack(">I", open(sys.argv[1], "rb").read(128)[87:91])[0])' "$BIN")

# Puts the application and the guide on the volume that is mounted.
install_app() {
    hdel ArtfulType 2>/dev/null || true
    hcopy -m "$BIN" :ArtfulType
    hdel "$GUIDE_NAME" 2>/dev/null || true
    hcopy -t "$GUIDE" ":$GUIDE_NAME"
    hattrib -t TEXT -c ArtT ":$GUIDE_NAME"
}

# Fails unless the application on the volume that is mounted is whole.
check_app() {
    local size
    size=$(hls -l :ArtfulType | awk '$2 == "APPL/ArtT" { print $3 }')
    if [ "$size" != "$APP_SIZE" ]; then
        echo "build-release-artifacts.sh: the application on $1 is ${size:-missing}, not $APP_SIZE bytes" >&2
        humount
        exit 1
    fi
}

echo "The 800K floppy..."
cp "$BASE/ArtfulType-800K.dsk" "$FLOPPY"
hmount "$FLOPPY" > /dev/null
install_app
check_app "$FLOPPY"
humount

# After the floppy has the new application on it: this is the copy of
# the floppy that goes on the hard disk.
python3 "$HERE/make_diskcopy_image.py" "$FLOPPY" "$WRAPPED" "$DISK_NAME"

echo "The 20MB volume..."
cp "$BASE/ArtfulType-20MB.dsk" "$VOLUME"
hmount "$VOLUME" > /dev/null
install_app
hdel "$FLOPPY_IMAGE_NAME" 2>/dev/null || true
hcopy -r "$WRAPPED" ":$FLOPPY_IMAGE_NAME"
hattrib -t dImg -c dCpy ":$FLOPPY_IMAGE_NAME"
check_app "$VOLUME"
humount
rm -f "$WRAPPED"

echo "The BlueSCSI device image..."
python3 "$HERE/make_device_image.py" "$BASE/HD1_ArtfulType.hda" "$VOLUME" "$DEVICE"

cp "$BIN" "$OUT/ArtfulType.bin"

# The StuffIt archive: the application and the guide, side by side. sit
# reads the application's resource fork from the AppleDouble file next
# to it, and gives the guide, which has none, the type and creator named.
SIT_TOOL="${SIT:-$(command -v sit || true)}"
if [ -n "$SIT_TOOL" ]; then
    echo "The StuffIt archive..."
    STAGE="$OUT/.sit-stage"
    rm -rf "$STAGE" "$OUT/ArtfulType.sit"
    python3 "$HERE/make_appledouble.py" "$BIN" "$STAGE" ArtfulType
    cp "$GUIDE" "$STAGE/$GUIDE_NAME"
    (cd "$STAGE" && "$SIT_TOOL" -o ../ArtfulType.sit -T TEXT -C ArtT ArtfulType "$GUIDE_NAME")
    rm -rf "$STAGE"
    test -s "$OUT/ArtfulType.sit"
elif [ -n "${SIT:-}" ]; then
    echo "build-release-artifacts.sh: $SIT is not there" >&2
    exit 1
else
    echo "No sit on this machine: no StuffIt archive."
fi

echo "Done:"
ls -l "$OUT"
