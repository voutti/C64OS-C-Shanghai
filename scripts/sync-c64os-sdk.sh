#!/bin/sh
# Fetch the official SDK, then regenerate the C definitions.
set -eu
cd "$(dirname "$0")/.."

VERSION="${1:-1.09}"
SDK=sdk/c64os-dev
URL=https://github.com/OpCoders-Inc/c64os-dev.git

if [ "$#" -gt 1 ]; then
    printf 'Usage: %s [OS-version]\n' "$0" >&2
    exit 1
fi
case "$VERSION" in
    ''|*[!0-9.]*|.*|*.*.*|*.)
        printf 'Invalid OS version: %s\n' "$VERSION" >&2
        exit 1 ;;
    *.*) ;;
    *)
        printf 'Invalid OS version: %s\n' "$VERSION" >&2
        exit 1 ;;
esac
for tool in git python3; do
    command -v "$tool" >/dev/null 2>&1 || { printf 'Missing tool: %s\n' "$tool" >&2; exit 1; }
done

if [ -e "$SDK" ]; then
    if [ ! -d "$SDK/.git" ] || [ "$(git -C "$SDK" remote get-url origin)" != "$URL" ]; then
        printf 'Refusing to update %s: not the expected SDK clone.\n' "$SDK" >&2
        exit 1
    fi
    if [ -n "$(git -C "$SDK" status --porcelain)" ]; then
        printf 'Refusing to update %s: local changes are present.\n' "$SDK" >&2
        exit 1
    fi
    git -C "$SDK" fetch --depth 1 origin main
    git -C "$SDK" checkout --detach FETCH_HEAD
else
    mkdir -p sdk
    git clone --depth 1 --branch main --single-branch "$URL" "$SDK"
fi

python3 scripts/generate_c64os_sdk.py --version "$VERSION"
