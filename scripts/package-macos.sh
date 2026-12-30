#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VER= OUT=
while [ "$#" -gt 0 ]; do case $1 in --version) VER=$2;; --out) OUT=$2;; *) echo "Unknown option: $1" >&2; exit 1;; esac; shift 2; done
[ -n "$VER" ] && [ -n "$OUT" ] || { echo 'Usage: package-macos.sh --version VER --out DIR' >&2; exit 1; }
PATH="$HOME/tools/gnat-arm64/gnat/bin:$HOME/tools/gnat-arm64/gprbuild/bin:$PATH"; export PATH
mkdir -p "$OUT"; OUT=$(CDPATH= cd -- "$OUT" && pwd)
WORK=$(mktemp -d "${TMPDIR:-/srv/storage/tmp}/divinity-macos.XXXXXXXX"); trap 'rm -rf "$WORK"' EXIT HUP INT TERM
BASE=divinity-port-$VER-macos-arm64
APP="$WORK/Divinity Setup.app"; RES="$APP/Contents/Resources"; LIB="$APP/Contents/lib"
mkdir -p "$RES/bin" "$RES/manifests" "$LIB" "$APP/Contents/MacOS"
cmake -S "$ROOT" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release -DDIV_ARCH=macos_arm64 -DDIV_BUILD_MODE=Release -DDIV_ENABLE_SDL=ON -DDIV_SDL_MAJOR=2 -DBUILD_TESTING=OFF -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/sdl2
cmake --build "$WORK/build" --target divinity-port -j
cp "$WORK/build/divinity-port" "$RES/bin/"
if pkg-config --exists sdl2; then
  SDL_FLAGS=$(pkg-config --cflags --libs sdl2)
else
  SDL_FLAGS='-I/opt/homebrew/opt/sdl2/include/SDL2 -L/opt/homebrew/opt/sdl2/lib -lSDL2'
fi
# SDL_FLAGS is intentionally split into compiler arguments.
# shellcheck disable=SC2086
cc -std=c11 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -I"$ROOT/installer/gogsetup" "$ROOT/installer/divinity_setup_spec.c" "$ROOT/installer/gogsetup/gogsetup_core.c" "$ROOT/installer/gogsetup/gogsetup_ui.c" "$ROOT/installer/gogsetup/gogsetup_wizard.c" $SDL_FLAGS -lm -o "$RES/bin/divinity-setup-gui"
cp "$ROOT"/manifests/* "$RES/manifests/"
cat > "$APP/Contents/MacOS/Divinity Setup" <<'LAUNCHER'
#!/bin/sh
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "$HERE/../Resources/bin/divinity-setup-gui" "$@"
LAUNCHER
chmod +x "$APP/Contents/MacOS/Divinity Setup"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>Divinity Setup</string>
<key>CFBundleIdentifier</key><string>dev.goodoldgames.divinityport</string>
<key>CFBundleName</key><string>Divinity Setup</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>$VER</string>
<key>CFBundleVersion</key><string>$VER</string>
</dict></plist>
PLIST
[ -f /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib ] || { echo 'SDL3 dylib missing' >&2; exit 1; }
cp -L /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib "$LIB/libSDL3.0.dylib"
ln -s libSDL3.0.dylib "$LIB/libSDL3.dylib"
printf '%s\n' "$RES/bin/divinity-port" "$RES/bin/divinity-setup-gui" "$LIB/libSDL3.0.dylib" > "$WORK/queue"
: > "$WORK/seen"
while IFS= read -r file; do
  [ -n "$file" ] || continue
  if grep -F -x "$file" "$WORK/seen" >/dev/null; then continue; fi
  printf '%s\n' "$file" >> "$WORK/seen"
  case $file in "$LIB"/*) prefix='@loader_path'; install_name_tool -id "@loader_path/$(basename "$file")" "$file";; *) prefix='@executable_path/../../lib';; esac
  otool -L "$file" | sed '1d; s/^[[:space:]]*//; s/ (compatibility version.*//' > "$WORK/deps"
  while IFS= read -r dep; do
    case $dep in /System/*|/usr/lib/*|'') continue;; esac
    name=${dep##*/}
    case $dep in
      /opt/homebrew/*|/Users/*) source=$dep;;
      @rpath/*|@loader_path/*|@executable_path/*)
        if [ -f "$LIB/$name" ]; then source=$LIB/$name
        elif [ -f "/opt/homebrew/lib/$name" ]; then source=/opt/homebrew/lib/$name
        elif [ -f "/opt/homebrew/opt/sdl2/lib/$name" ]; then source=/opt/homebrew/opt/sdl2/lib/$name
        elif [ -f "/opt/homebrew/opt/sdl3/lib/$name" ]; then source=/opt/homebrew/opt/sdl3/lib/$name
        else echo "Cannot resolve $dep in $file" >&2; exit 1; fi;;
      *) echo "Unexpected dependency $dep in $file" >&2; exit 1;;
    esac
    if [ ! -e "$LIB/$name" ]; then cp -L "$source" "$LIB/$name"; fi
    install_name_tool -change "$dep" "$prefix/$name" "$file"
    if [ ! -L "$LIB/$name" ]; then printf '%s\n' "$LIB/$name" >> "$WORK/queue"; fi
  done < "$WORK/deps"
  otool -l "$file" | awk '$1 == "cmd" && $2 == "LC_RPATH" { found=1; next } found && $1 == "path" { print $2; found=0 }' > "$WORK/rpaths"
  while IFS= read -r rpath; do install_name_tool -delete_rpath "$rpath" "$file"; done < "$WORK/rpaths"
done < "$WORK/queue"
while IFS= read -r file; do
  if otool -L "$file" | sed 1d | grep -E '/opt/homebrew/|/Users/' >/dev/null; then echo "Unbundled dependency: $file" >&2; exit 1; fi
  codesign --force --sign - "$file"
done < "$WORK/seen"
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
hdiutil create -format UDZO -srcfolder "$APP" "$OUT/$BASE.dmg"
PORT=$WORK/$BASE; mkdir -p "$PORT/bin" "$PORT/lib" "$PORT/manifests"
cp -R "$RES/bin/." "$PORT/bin/"; cp -R "$LIB/." "$PORT/lib/"; cp "$RES"/manifests/* "$PORT/manifests/"
cp "$ROOT/LICENSE" "$ROOT/README.md" "$ROOT/LEGAL.md" "$ROOT/CLEAN_ROOM.md" "$PORT/"
cat > "$PORT/launch.sh" <<'LAUNCHER'
#!/bin/sh
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "$HERE/bin/divinity-setup-gui" "$@"
LAUNCHER
chmod +x "$PORT/launch.sh"
for file in "$PORT"/bin/*; do
  otool -L "$file" | sed '1d; s/^[[:space:]]*//; s/ (compatibility version.*//' > "$WORK/deps"
  while IFS= read -r dep; do case $dep in @executable_path/../../lib/*) install_name_tool -change "$dep" "@executable_path/../lib/${dep##*/}" "$file";; esac; done < "$WORK/deps"
  codesign --force --sign - "$file"
done
for file in "$PORT"/lib/*.dylib; do [ -L "$file" ] || codesign --force --sign - "$file"; done
tar -C "$WORK" -czf "$OUT/$BASE.tar.gz" "$BASE"
(cd "$OUT" && shasum -a 256 "$BASE.dmg" "$BASE.tar.gz" > "$BASE.sha256")
