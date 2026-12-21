#!/usr/bin/env bash
# Create an empty FAT16 disk image for MiniOS.
#
# Usage: tools/make_disk.sh <image> <size, e.g. 64M>
set -e
PATH="$PATH:/usr/sbin:/sbin"     # mkfs.fat is not in every user's PATH

image=$1
megabytes=${2%[Mm]}

if ! [[ "$megabytes" =~ ^[0-9]+$ ]] || (( 10#$megabytes < 16 || 10#$megabytes > 2047 )); then
    echo "Disk size must be between 16M and 2047M, got '$2'." >&2
    exit 1
fi
if ! command -v mkfs.fat >/dev/null; then
    echo "mkfs.fat not found. Run ./bootstrap.sh to install it." >&2
    exit 1
fi
if [ -e "$image" ]; then
    echo "$image already exists." >&2
    exit 1
fi

# Build it under another name, so a failure never leaves a broken disk behind
rm -f "$image.tmp"
mkfs.fat -C -F 16 -n MINIOS "$image.tmp" $(( 10#$megabytes * 1024 )) >/dev/null
mv "$image.tmp" "$image"
