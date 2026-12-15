#!/usr/bin/env bash
# Assemble a portable Windows package from an already-configured build.
#
# Run from an MSYS2 UCRT64 shell:
#     cmake --preset windows-msys2
#     cmake --build --preset windows-msys2
#     ./scripts/package-windows.sh
#
# Result: build/dist/  (self-contained; just zip it)
#
# Unlike the old build-qimgv.sh this does NOT download a custom Qt, a custom
# OpenCV, or build five image plugins from source -- every dependency is an
# MSYS2 package. See docs/BUILDING.md.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="${BUILD_DIR:-$SRC_DIR/build/windows-msys2}"
DIST_DIR="${DIST_DIR:-$SRC_DIR/build/dist}"
MSYS_BIN="${MSYS_BIN:-/ucrt64/bin}"

if [[ ! -x "$BUILD_DIR/bin/qimgv.exe" ]]; then
    echo "error: $BUILD_DIR/bin/qimgv.exe not found." >&2
    echo "       Build first:  cmake --build --preset windows-msys2" >&2
    exit 1
fi

echo "==> Preparing $DIST_DIR"
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"

echo "==> Copying qimgv"
cp "$BUILD_DIR/bin/qimgv.exe" "$DIST_DIR/"
# The exe only loads the application, which is in qimgv.dll, unless the build has
# QIMGV_LAUNCHER=OFF. Then it needs Qt itself, and a qimgv.dll is a leftover.
# Either way APP is the file that needs Qt and the rest.
APP="$DIST_DIR/qimgv.exe"
if [[ "$(ldd "$APP")" != *Qt6Core* ]]; then
    cp "$BUILD_DIR/bin/qimgv.dll" "$DIST_DIR/"
    APP="$DIST_DIR/qimgv.dll"
fi
HAVE_VIDEO=0
if [[ -f "$BUILD_DIR/bin/plugins/player_mpv.dll" ]]; then
    mkdir -p "$DIST_DIR/plugins"
    cp "$BUILD_DIR/bin/plugins/player_mpv.dll" "$DIST_DIR/plugins/"
    HAVE_VIDEO=1
fi
if [[ -d "$BUILD_DIR/bin/translations" ]]; then
    cp -r "$BUILD_DIR/bin/translations" "$DIST_DIR/"
fi

echo "==> Running windeployqt (Qt libs, platform + imageformat plugins)"
windeployqt6 --release --no-compiler-runtime --no-translations \
             --no-system-d3d-compiler --no-opengl-sw \
             "$APP" 2>&1 | sed 's/^/    /'

echo "==> Adding kimageformats plugins (AVIF / JPEG XL / HEIF / ...)"
KIF_DIR="/ucrt64/share/qt6/plugins/imageformats"
mkdir -p "$DIST_DIR/imageformats"
shopt -s nullglob
for p in "$KIF_DIR"/kimg_*.dll "$KIF_DIR"/qavif*.dll "$KIF_DIR"/qjpegxl*.dll "$KIF_DIR"/qheif*.dll; do
    cp -v "$p" "$DIST_DIR/imageformats/" | sed 's/^/    /'
done
shopt -u nullglob

# --------------------------------------------------------------------------
# Resolve every MSYS2-provided DLL the binaries need, transitively. ldd
# understands MinGW PE binaries inside MSYS2, so we do not need a hardcoded
# DLL list the way the old script did (that list went stale constantly).
# --------------------------------------------------------------------------
echo "==> Resolving runtime DLLs"
collect_deps() {
    local target="$1"
    ldd "$target" 2>/dev/null \
        | awk '{print $3}' \
        | grep -iE "^(/ucrt64|$MSYS_BIN)" || true
}

declare -A SEEN=()
QUEUE=("$APP")
[[ -f "$DIST_DIR/plugins/player_mpv.dll" ]] && QUEUE+=("$DIST_DIR/plugins/player_mpv.dll")
while IFS= read -r -d '' f; do QUEUE+=("$f"); done \
    < <(find "$DIST_DIR" -name '*.dll' -print0)

while [[ ${#QUEUE[@]} -gt 0 ]]; do
    current="${QUEUE[0]}"; QUEUE=("${QUEUE[@]:1}")
    while read -r dep; do
        [[ -z "$dep" ]] && continue
        base="$(basename "$dep")"
        [[ -n "${SEEN[$base]:-}" ]] && continue
        SEEN[$base]=1
        if [[ ! -f "$DIST_DIR/$base" ]]; then
            cp "$dep" "$DIST_DIR/"
            QUEUE+=("$DIST_DIR/$base")
        fi
    done < <(collect_deps "$current")
done
echo "    ${#SEEN[@]} DLLs copied"

# mpv.exe is what qimgv shells out to for video thumbnails, so it only belongs
# in a build that has the player plugin. It used to be copied unconditionally,
# which put a 2.9 MB video player into the minimal package that cannot use it.
if [[ $HAVE_VIDEO -eq 1 && -f "$MSYS_BIN/mpv.exe" ]]; then
    echo "==> Adding mpv.exe (used for video thumbnailing)"
    cp "$MSYS_BIN/mpv.exe" "$DIST_DIR/"
else
    echo "==> No video support in this build; skipping mpv.exe"
fi

# --------------------------------------------------------------------------
# preload.txt: what qimgv.exe has the virus scanner check in parallel while it
# starts. qimgv/launcher.cpp explains what for.
#
# The window has to wait for the first list, so that is only what loads before
# it: the application, the platform and style plugins, all they need, and the
# image plugins themselves, which Qt opens to see what formats they are for. A
# file given on the command line loads before it too, hence what JPEG and WebP
# need; PNG and GIF need nothing. The second list is for the first folder and
# the first video or audio file: what the other image plugins need, and then
# the player. A start with a folder has to wait for all of the former, and one
# with a HEIC or AVIF file, for example, for what its plugin needs.
# --------------------------------------------------------------------------
if [[ "$APP" == *.dll ]]; then
    echo "==> Writing preload.txt"
    cd "$DIST_DIR"
    # These files, as far as there are any, and every DLL in the package they
    # need. The largest first, or the last one could be a large one that a
    # single thread is busy with.
    with_deps() {
        { printf '%s\n' "$@"; { ldd "$@" 2>/dev/null || true; } | awk '/=>/ {print $1}'; } \
            | sort -u \
            | while read -r f; do if [[ -f "$f" ]]; then stat -c '%s %n' "$f"; fi; done \
            | sort -rn | cut -d' ' -f2-
    }
    {
        echo "# DLLs that qimgv.exe opens in parallel while it starts, for the virus"
        echo "# scanner to check them all at once. Without this file qimgv works just as"
        echo "# well, but takes longer to start after a reboot."
        with_deps qimgv.dll platforms/*.dll styles/*.dll imageformats/q{jpeg,webp}.dll
        ls -S imageformats/*.dll
        echo
        with_deps imageformats/*.dll
        if [[ $HAVE_VIDEO -eq 1 ]]; then with_deps plugins/*.dll; fi
    } | awk '/^$/ || !seen[$0]++' > preload.txt
    # A build that forgot half of it would only be slower, which nobody notices.
    FIRST="$(sed '/^$/q' preload.txt)"
    for f in qimgv.dll Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll platforms/qwindows.dll; do
        if ! grep -qxF "$f" <<< "$FIRST"; then
            echo "error: $f is missing from the first list in preload.txt" >&2
            exit 1
        fi
    done
    echo "    $(grep -c '\.dll$' <<< "$FIRST") DLLs before the window, $(sed '1,/^$/d' preload.txt | wc -l) after"
    cd - >/dev/null
fi

echo "==> Portable-mode directories"
mkdir -p "$DIST_DIR/conf" "$DIST_DIR/cache" "$DIST_DIR/thumbnails"
if [[ -d "$SRC_DIR/qimgv/distrib/mimedata/data" ]]; then
    cp -r "$SRC_DIR/qimgv/distrib/mimedata/data" "$DIST_DIR/"
fi

echo
echo "==> Done: $DIST_DIR ($(du -sh "$DIST_DIR" | cut -f1))"
