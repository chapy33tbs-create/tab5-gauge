#!/usr/bin/env bash
# Flash a Tab5 sketch over USB.
#
# Usage:  ./flash_tab5.sh [sketch] [port]
#     sketch  tab5_gauge_img (default) | tab5_gauge_demo | tab5_gauge_demo_v3
#     port    serial port, default: first present /dev/ttyACM*
#             (Tab5 normally enumerates as /dev/ttyACM1 on strata)
#
# Environment overrides:
#     SKETCH=...            same as the sketch argument
#     PORT=...              same as the port argument
#     MON=<seconds>         tail the boot log for N s instead of until Ctrl-C
#
# Put the Tab5 into download mode first: hold Reset ~2 s until the internal
# green LED rapid-blinks, then run this script. It preflights the chip with
# esptool, uploads the already-compiled image from the sketch's build dir, and
# tails the boot log so e.g. the "[tab5] fps=..." lines can be confirmed.
set -u

FQBN="m5stack:esp32:m5stack_tab5:FlashSize=16M,PSRAM=enabled,CPUFreq=360,PartitionScheme=app3M_fat9M_16MB"
ROOT="$HOME/tab5_dev"

SKETCH="${SKETCH:-tab5_gauge_img}"
PORT="${PORT:-}"

# Accept the args in either order: anything starting with /dev/ is the port.
for arg in "$@"; do
    case "$arg" in
        /dev/*) PORT="$arg" ;;
        *)      SKETCH="$arg" ;;
    esac
done

if [ -z "$PORT" ]; then
    PORT="$(ls /dev/ttyACM* 2>/dev/null | head -1)"
    PORT="${PORT:-/dev/ttyACM0}"
fi

# build output dir per sketch (kept separate so the images do not overwrite)
case "$SKETCH" in
    tab5_gauge_img)      BUILD="$ROOT/build_tab5" ;;
    tab5_gauge_demo)     BUILD="$ROOT/build_tab5_demo" ;;
    tab5_gauge_demo_v3)  BUILD="$ROOT/build_tab5_demo_v3" ;;
    *)                   BUILD="$ROOT/build_$SKETCH" ;;
esac

SKETCH_DIR="$ROOT/$SKETCH"
BIN="$BUILD/$SKETCH.ino.bin"

ESPTOOL="$(ls -d "$HOME"/.arduino15/packages/*/tools/esptool_py/*/esptool 2>/dev/null | sort -V | tail -1)"

if [ ! -d "$SKETCH_DIR" ]; then
    echo "sketch dir $SKETCH_DIR not found."
    ls -d "$ROOT"/tab5_gauge_* 2>/dev/null
    exit 1
fi

if [ ! -e "$PORT" ]; then
    echo "port $PORT is not present."
    echo "attached serial devices:"
    ls /dev/ttyACM* /dev/ttyUSB* 2>/dev/null || echo "   (none)"
    exit 1
fi

if [ ! -f "$BIN" ]; then
    echo "== no build for $SKETCH in $BUILD - compiling first =="
    arduino-cli compile -b "$FQBN" --output-dir "$BUILD" "$SKETCH_DIR" || exit 1
fi

if [ -n "$ESPTOOL" ] && [ -x "$ESPTOOL" ]; then
    echo "== preflight: $PORT (esp32p4) =="
    if "$ESPTOOL" --chip esp32p4 -p "$PORT" -b 115200 --before default-reset --after hard-reset flash-id >/dev/null 2>&1; then
        echo "   chip responds."
    else
        echo "   chip NOT responding on $PORT."
        echo
        echo "   Do this at the device:"
        echo "     1. hold Reset ~2 s until the internal green LED rapid-blinks"
        echo "        (that is download mode)"
        echo "     2. re-run:  $0 $SKETCH $PORT"
        echo "   If it still fails, unplug USB-C, wait ~3 s, plug it back in,"
        echo "   then hold Reset again for ~2 s."
        exit 1
    fi
else
    echo "== esptool not found - skipping preflight, trying upload anyway =="
fi

echo "== uploading $SKETCH (arduino-cli, $FQBN) =="
arduino-cli upload -b "$FQBN" -p "$PORT" --input-dir "$BUILD" "$SKETCH_DIR"
rc=$?
[ $rc -ne 0 ] && { echo "flash failed (rc=$rc)"; exit $rc; }

echo
echo "== boot log on $PORT (bounded; MON=${MON:-15} s) =="
# Always bounded: an open-ended monitor is what hung the previous job, and
# `arduino-cli monitor` returns no bytes on this host/port (checked), so read
# the tty directly.
stty -F "$PORT" 115200 raw -echo 2>/dev/null
timeout "${MON:-15}" cat "$PORT"
exit 0
