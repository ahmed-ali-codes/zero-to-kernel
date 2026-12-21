#!/usr/bin/env bash
# Print the QEMU sound driver that works on this computer, or "none".
# QEMU does not start at all if it is told to use one that does not work.
#
# Usage: tools/sound_driver.sh <qemu>
drivers=" $("$1" -audiodev help 2>/dev/null | tr '\n' ' ') "

if [[ "$drivers" == *" coreaudio "* ]]; then
    echo coreaudio
elif [[ "$drivers" == *" pa "* ]] &&
     { [ -n "$PULSE_SERVER" ] || [ -S "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/pulse/native" ]; }; then
    echo pa
else
    echo none
fi
