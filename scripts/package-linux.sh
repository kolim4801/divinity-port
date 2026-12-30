#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VER= ARCH= OUT=
while [ "$#" -gt 0 ]; do case $1 in --version) VER=$2;; --arch) ARCH=$2;; --out) OUT=$2;; *) echo "Unknown option: $1" >&2; exit 1;; esac; shift 2; done
[ -n "$VER" ] && [ -n "$OUT" ] || { echo 'Usage: package-linux.sh --version VER --arch x86_64|aarch64 --out DIR' >&2; exit 1; }
case $ARCH in x86_64) CC=gcc STRIP=strip;; aarch64) CC=aarch64-linux-gnu-gcc STRIP=aarch64-linux-gnu-strip; export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig;; *) echo 'Unsupported architecture' >&2; exit 1;; esac
mkdir -p "$OUT"; OUT=$(CDPATH= cd -- "$OUT" && pwd)
WORK=$(mktemp -d "${TMPDIR:-/srv/storage/tmp}/divinity-linux.XXXXXXXX"); trap 'rm -rf "$WORK"' EXIT HUP INT TERM
BASE=divinity-port-$VER-linux-$ARCH
set -- -S "$ROOT" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release -DDIV_ARCH="$ARCH" -DDIV_BUILD_MODE=Release -DDIV_ENABLE_SDL=ON -DDIV_SDL_MAJOR=2 -DBUILD_TESTING=OFF
if [ "$ARCH" = aarch64 ]; then set -- "$@" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/toolchains/toolchain-aarch64.cmake"; fi
cmake "$@"
cmake --build "$WORK/build" --target divinity-port -j
STAGE=$WORK/$BASE; mkdir -p "$STAGE/bin" "$STAGE/manifests"
cp "$WORK/build/divinity-port" "$STAGE/bin/"
# pkg-config output is intentionally split into compiler arguments.
# shellcheck disable=SC2046
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -I"$ROOT/installer/gogsetup" "$ROOT/installer/divinity_setup_spec.c" "$ROOT/installer/gogsetup/gogsetup_core.c" "$ROOT/installer/gogsetup/gogsetup_ui.c" "$ROOT/installer/gogsetup/gogsetup_wizard.c" $(pkg-config --cflags --libs sdl2) -lm -o "$STAGE/bin/divinity-setup-gui"
"$STRIP" "$STAGE/bin/divinity-port" "$STAGE/bin/divinity-setup-gui"
cp "$ROOT"/manifests/* "$STAGE/manifests/"
cp "$ROOT/LICENSE" "$ROOT/README.md" "$ROOT/LEGAL.md" "$ROOT/CLEAN_ROOM.md" "$STAGE/"
cat > "$STAGE/setup-gui" <<'WRAPPER'
#!/bin/sh
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "$HERE/bin/divinity-setup-gui" "$@"
WRAPPER
chmod +x "$STAGE/setup-gui"
tar -C "$WORK" -czf "$OUT/$BASE.tar.gz" "$BASE"
"$ROOT/scripts/make-run.sh" "$WORK" "$BASE" "$ARCH" "$OUT/$BASE.run"
(cd "$OUT" && sha256sum "$BASE.tar.gz" "$BASE.run" > "$BASE.sha256")
