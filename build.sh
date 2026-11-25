#!/bin/sh
# Build the Oscar64-compiled C64 OS application bundle "Shanghai".
#   ./build.sh                 build build/Shanghai/ (main.o, menu.m, about.t)
#   ./build.sh --deploy        also copy the bundle into the IDE64 image copy
#   ./build.sh --deploy --run  deploy, then boot C64 OS in VICE
set -eu
cd "$(dirname "$0")"

OSCAR64="${OSCAR64:-oscar64}"
APP_NAME="Shanghai"
HDD_IMAGE="${HDD_IMAGE:-vice/c64os_ide64_c64os_1_09.hdd}"
IDE64_CRT="${IDE64_CRT:-vice/idedos20190819-c64.crt}"
WORK_IMAGE="${WORK_IMAGE:-build/c64os_work.hdd}"
MOUNT_DIR=build/mnt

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

if [ ! -d sdk/c64os-dev/.git ]; then
    ./scripts/sync-c64os-sdk.sh
else
    python3 scripts/generate_c64os_sdk.py
fi

# The installed compiler crashes in its size optimizer on the graphics wrappers.
"$OSCAR64" -g -n -O1 -tm=c64 -tf=bin -rt=c64os.c -o=build/main.bin main.c game.c

python3 - "$BUNDLE" <<'PY'
import sys
from pathlib import Path

bundle = Path(sys.argv[1])
payload = Path('build/main.bin').read_bytes()

APPBASE = 0x0900
LIMIT = 0xa100
end = APPBASE + len(payload)
if end > LIMIT:
    raise SystemExit(f'main.o too large: ends at ${end:04x}, limit ${LIMIT:04x}')
vectors = [payload[i] | (payload[i + 1] << 8) for i in range(0, 10, 2)]
for i, v in enumerate(vectors[:3]):
    if not APPBASE <= v < end:
        raise SystemExit(f'vector {i} points outside the binary: ${v:04x}')
if vectors[3] != 0x02B2 or vectors[4] != 0x02B2:
    raise SystemExit('freeze/thaw vectors must be raw_rts ($02B2)')
(bundle / 'main.o').write_bytes(bytes((APPBASE & 0xFF, APPBASE >> 8)) + payload)

def petscii(text):
    out = bytearray()
    for ch in text:
        if ch == '\n':
            out.append(0x0D)
        elif 'A' <= ch <= 'Z':
            out.append(ord(ch) + 0x80)
        elif 'a' <= ch <= 'z':
            out.append(ord(ch) - 0x20)
        elif ' ' <= ch <= '@' or ch in '[]':
            out.append(ord(ch))
        else:
            raise SystemExit(f'No PETSCII mapping for {ch!r}')
    return bytes(out)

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

if [ "$DEPLOY" -eq 1 ]; then
    command -v cfs011mount >/dev/null 2>&1 || { printf 'Missing tool: cfs011mount\n' >&2; exit 1; }
    if pgrep -x x64sc >/dev/null 2>&1; then
        printf 'Close VICE before deploying (the image may be in use).\n' >&2
        exit 1
    fi
    [ -f "$WORK_IMAGE" ] || cp "$HDD_IMAGE" "$WORK_IMAGE"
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
    command -v x64sc >/dev/null 2>&1 || { printf 'Missing tool: x64sc\n' >&2; exit 1; }
    printf 'Booting C64 OS; at the READY prompt C64 OS loads automatically.\n'
    x64sc +saveres -cartcrt "$IDE64_CRT" -IDE64image1 "$WORK_IMAGE" \
        -keybuf 'load"c64os",12\nrun\n'
fi
