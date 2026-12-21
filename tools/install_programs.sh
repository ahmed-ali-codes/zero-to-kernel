#!/usr/bin/env bash
# Copy programs into /bin on a MiniOS disk image.
#
# Usage: tools/install_programs.sh <image> <program>...
set -e

image=$1
shift
if ! command -v mcopy >/dev/null; then
    echo "mcopy not found. Run ./bootstrap.sh to install it." >&2
    exit 1
fi
# Writing to a disk that a running virtual machine uses would corrupt it.
# QEMU locks its disks (on Linux), so see whether we could lock it too.
if ! python3 - "$image" <<'EOF'
import fcntl, sys
with open(sys.argv[1], "r+b") as image:
    try:
        fcntl.lockf(image, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        sys.exit(1)
EOF
then
    echo "$image is in use. Close the running MiniOS first." >&2
    exit 1
fi

mdir -i "$image" ::/bin >/dev/null 2>&1 || mmd -i "$image" ::/bin
mcopy -o -i "$image" "$@" ::/bin/
