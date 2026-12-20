#!/bin/sh
# Build the Oscar64-compiled C64 OS application bundle "Shanghai".
#   ./build.sh                 build build/Shanghai/ (main.o, menu.m, about.t)
#                              and the installable build/shanghai.car
#   ./build.sh --deploy        also copy the bundle into the IDE64 image copy
#   ./build.sh --deploy --run  deploy, then boot C64 OS in VICE
# Deploy uses cfs011mount (Linux, FUSE) when available, otherwise
# scripts/deploy_cfs.py, which rewrites the existing bundle files in the image
# in place (Windows; the app must have been deployed once with cfs011mount).
# Set X64SC to VICE's x64sc if it is not on PATH.
set -eu
cd "$(dirname "$0")"

OSCAR64="${OSCAR64:-oscar64}"
X64SC="${X64SC:-x64sc}"
APP_NAME="Shanghai"
HDD_IMAGE="${HDD_IMAGE:-vice/c64os_ide64_c64os_1_09.hdd}"
IDE64_CRT="${IDE64_CRT:-vice/idedos20190819-c64.crt}"
WORK_IMAGE="${WORK_IMAGE:-build/c64os_work.hdd}"
MOUNT_DIR=build/mnt
# Shared C64 OS runtime (c64os.c, c64os.h, generated SDK header, SDK scripts).
RUNTIME=ccommon/c64os/oscar64
# Shared C64 OS build tools (ascii2petscii.py for menu.m and about.t).
TOOLS=ccommon/c64os/tools
# Last byte of main.o: keep $51-$74 free for Utilities and quit (see below).
APP_END=0x4fff
# c64os-util checkout providing scripts/car.py (CAR archive CLI).
C64OS_UTIL_DIR="${C64OS_UTIL_DIR:-../../c64os-util}"

DEPLOY=0
RUN=0
while [ "$#" -gt 0 ]; do
    case "$1" in
        --deploy) DEPLOY=1 ;;
        --run) RUN=1 ;;
        *) printf 'Usage: %s [--deploy] [--run]\n' "$0" >&2; exit 1 ;;
    esac
    shift
done

for tool in "$OSCAR64" python3; do
    command -v "$tool" >/dev/null 2>&1 || { printf 'Missing tool: %s\n' "$tool" >&2; exit 1; }
done

mkdir -p build
BUNDLE="build/$APP_NAME"
mkdir -p "$BUNDLE"

if [ ! -f "$RUNTIME/c64os.c" ]; then
    printf 'Missing runtime %s: run git submodule update --init\n' "$RUNTIME" >&2
    exit 1
fi
if [ ! -d "$RUNTIME/sdk/c64os-dev/.git" ]; then
    "$RUNTIME/scripts/sync-c64os-sdk.sh"
else
    python3 "$RUNTIME/scripts/generate_c64os_sdk.py"
fi

# The installed compiler crashes in its size optimizer on the graphics wrappers.
"$OSCAR64" -g -n -O1 -tm=c64 -tf=bin -i="$RUNTIME" -rt="$RUNTIME/c64os.c" \
    -dC64OS_APP_END="$APP_END" -o=build/main.bin main.c game.c

python3 - "$BUNDLE" "$APP_END" "$TOOLS" <<'PY'
import sys
from pathlib import Path

bundle = Path(sys.argv[1])
payload = Path('build/main.bin').read_bytes()

APPBASE = 0x0900
# C64 OS 1.09 on this setup: the page pool is $09-$7F (mappgfst = $7F) and
# the system plus gfx.lib hold $75-$7F while Shanghai runs. Utilities (About
# This App) and quit-to-File-Manager need free pages from the same pool; with
# too few left they fail and the machine jams. About This App holds 7 pages
# and briefly takes 3 more while loading; the Utilities window also lists
# every installed Utility, and jammed (at $270E) with only 13 pages free.
# The board is drawn straight into $E000 (no 8000-byte copy; a 1280-byte
# strip composes pair removals), so the image ends at $4FFF and keeps
# $51-$74 (36 pages) free.
LIMIT = int(sys.argv[2], 0) + 1   # APP_END in build.sh
end = APPBASE + len(payload)
if end > LIMIT:
    raise SystemExit(f'main.o too large: ends at ${end:04x}, limit ${LIMIT:04x} '
                     '(leave free pages for Utilities and quit)')
vectors = [payload[i] | (payload[i + 1] << 8) for i in range(0, 10, 2)]
for i, v in enumerate(vectors[:3]):
    if not APPBASE <= v < end:
        raise SystemExit(f'vector {i} points outside the binary: ${v:04x}')
if vectors[3] != 0x02B2 or vectors[4] != 0x02B2:
    raise SystemExit('freeze/thaw vectors must be raw_rts ($02B2)')
(bundle / 'main.o').write_bytes(bytes((APPBASE & 0xFF, APPBASE >> 8)) + payload)

sys.path.insert(0, sys.argv[3])
sys.dont_write_bytecode = True
from ascii2petscii import ascii_to_petscii as petscii

menu = Path('menu.ascii').read_text()
if not menu.endswith('\n'):
    menu += '\n'
(bundle / 'menu.m').write_bytes(petscii(menu) + b'\x0d')  # file ends with two CRs
about = Path('about.ascii').read_text()
lines = about.strip('\n').split('\n')
if len(lines) != 4:
    raise SystemExit('about.ascii must have exactly 4 lines')
(bundle / 'about.t').write_bytes(petscii('\n'.join(lines) + '\n'))

print(f'main.o: ${APPBASE:04x}-${end - 1:04x} ({len(payload)} bytes + 2 header)')
print(f'vectors: init=${vectors[0]:04x} msgcmd=${vectors[1]:04x} quit=${vectors[2]:04x}')
PY

printf 'Bundle ready: %s\n' "$BUNDLE"

# Installable CAR archive: a GENERAL archive holding a "Shanghai" directory
# with main.o (PRG), menu.m and about.t (SEQ), as in C64OS-FMRadio. The CLI
# takes the C64 file type from a ,prg/,seq suffix, so stage suffixed copies.
CAR_STAGE="build/car/$APP_NAME"
CAR_FILE="build/shanghai.car"
if [ -f "$C64OS_UTIL_DIR/scripts/car.py" ]; then
    # Overwrite in place, never delete and re-create: on the network share a
    # just-deleted file or directory lingers briefly, so re-creating it fails
    # ("File exists") or car.py does not see the new directory.
    mkdir -p "$CAR_STAGE"
    cp "$BUNDLE/main.o" "$CAR_STAGE/main.o,prg"
    cp "$BUNDLE/menu.m" "$CAR_STAGE/menu.m,seq"
    cp "$BUNDLE/about.t" "$CAR_STAGE/about.t,seq"
    PYTHONPATH="$C64OS_UTIL_DIR" python3 -B "$C64OS_UTIL_DIR/scripts/car.py" create \
        "$CAR_STAGE" --type general --root-name "$APP_NAME" --sort --no-recursive \
        --output "$CAR_FILE"
    chmod 755 "$CAR_FILE"
    printf 'CAR created: %s\n' "$CAR_FILE"
else
    printf 'Skipping CAR: no car.py in %s (set C64OS_UTIL_DIR to a c64os-util checkout)\n' \
        "$C64OS_UTIL_DIR" >&2
fi

vice_running() {
    if command -v pgrep >/dev/null 2>&1; then
        pgrep -x x64sc >/dev/null 2>&1
    elif command -v tasklist >/dev/null 2>&1; then
        tasklist 2>/dev/null | grep -qi '^x64sc'
    else
        return 1
    fi
}

if [ "$DEPLOY" -eq 1 ]; then
    if vice_running; then
        printf 'Close VICE before deploying (the image may be in use).\n' >&2
        exit 1
    fi
    [ -f "$WORK_IMAGE" ] || cp "$HDD_IMAGE" "$WORK_IMAGE"
fi

if [ "$DEPLOY" -eq 1 ] && ! command -v cfs011mount >/dev/null 2>&1; then
    python3 scripts/deploy_cfs.py "$WORK_IMAGE" "$APP_NAME" "$BUNDLE"
elif [ "$DEPLOY" -eq 1 ]; then
    mkdir -p "$MOUNT_DIR"
    cfs011mount "$WORK_IMAGE" "$MOUNT_DIR"
    trap 'fusermount -u "$MOUNT_DIR"' EXIT
    APP_DIR="$MOUNT_DIR/01 c64 os/os/applications/$APP_NAME"
    mkdir -p "$APP_DIR"
    cp "$BUNDLE/main.o" "$APP_DIR/main.o,prg"
    cp "$BUNDLE/menu.m" "$APP_DIR/menu.m,seq"
    cp "$BUNDLE/about.t" "$APP_DIR/about.t,seq"
    # VICE/C64 OS need these permissions mapped into CFS attributes.
    chmod 755 "$APP_DIR/main.o,prg" "$APP_DIR/menu.m,seq" "$APP_DIR/about.t,seq"
    for f in main.o,prg menu.m,seq about.t,seq; do
        cmp -s "$BUNDLE/$(printf %s "$f" | cut -d, -f1)" "$APP_DIR/$f" ||
            { printf 'Verify failed: %s\n' "$f" >&2; exit 1; }
    done
    fusermount -u "$MOUNT_DIR"
    trap - EXIT
    printf 'Deployed and verified in %s\n' "$WORK_IMAGE"
fi

if [ "$RUN" -eq 1 ]; then
    command -v "$X64SC" >/dev/null 2>&1 ||
        { printf 'Missing tool: x64sc (put it on PATH or set X64SC)\n' >&2; exit 1; }
    printf 'Booting C64 OS; at the READY prompt C64 OS loads automatically.\n'
    "$X64SC" +saveres -cartcrt "$IDE64_CRT" -IDE64image1 "$WORK_IMAGE" \
        -keybuf 'load"c64os",12\nrun\n'
fi
