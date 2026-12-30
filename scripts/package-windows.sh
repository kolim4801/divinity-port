#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VER= OUT=
while [ "$#" -gt 0 ]; do case $1 in --version) VER=$2;; --out) OUT=$2;; *) echo "Unknown option: $1" >&2; exit 1;; esac; shift 2; done
[ -n "$VER" ] && [ -n "$OUT" ] || { echo 'Usage: package-windows.sh --version VER --out DIR' >&2; exit 1; }
SDL3_ROOT=/srv/storage/tools/mingw64-deps/SDL3-3.4.22/x86_64-w64-mingw32
INNOEXTRACT=/srv/storage/projects/realmrun/stage/innoextract/win64/innoextract.exe
mkdir -p "$OUT"; OUT=$(CDPATH= cd -- "$OUT" && pwd)
WORK=$(mktemp -d "${TMPDIR:-/srv/storage/tmp}/divinity-win.XXXXXXXX"); trap 'rm -rf "$WORK"' EXIT HUP INT TERM
BASE=divinity-port-$VER-win64; STAGE=$WORK/$BASE
mkdir -p "$STAGE/bin" "$STAGE/manifests"
cmake -S "$ROOT" -B "$WORK/build" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/toolchains/toolchain-win64.cmake" -DCMAKE_BUILD_TYPE=Release -DDIV_ARCH=win64 -DDIV_BUILD_MODE=Release -DDIV_ENABLE_SDL=ON -DDIV_SDL_MAJOR=3 -DDIV_WIN64_SDL3_ROOT="$SDL3_ROOT" -DSDL3_DIR="$SDL3_ROOT/lib/cmake/SDL3" -DCMAKE_FIND_ROOT_PATH="/usr/x86_64-w64-mingw32;$SDL3_ROOT" -DBUILD_TESTING=OFF
cmake --build "$WORK/build" --target divinity-port -j
cp "$WORK/build/divinity-port.exe" "$STAGE/bin/"
x86_64-w64-mingw32-gcc-posix -std=c11 -O2 -Wall -Wextra -Werror -DGOGSETUP_SDL3 -mwindows -I"$ROOT/installer/gogsetup" -I"$SDL3_ROOT/include" "$ROOT/installer/divinity_setup_spec.c" "$ROOT/installer/gogsetup/gogsetup_core.c" "$ROOT/installer/gogsetup/gogsetup_ui.c" "$ROOT/installer/gogsetup/gogsetup_wizard.c" -L"$SDL3_ROOT/lib" -lSDL3 -lole32 -luuid -lshell32 -lcomdlg32 -lshlwapi -ladvapi32 -static-libgcc -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic -o "$STAGE/bin/divinity-setup-gui.exe"
x86_64-w64-mingw32-strip --strip-unneeded "$STAGE/bin/divinity-port.exe" "$STAGE/bin/divinity-setup-gui.exe"
cp "$SDL3_ROOT/bin/SDL3.dll" "$INNOEXTRACT" "$STAGE/bin/"
for exe in "$STAGE"/bin/*.exe; do
  x86_64-w64-mingw32-objdump -p "$exe" > "$WORK/imports"
  awk '/DLL Name:/ {print $3}' "$WORK/imports" > "$WORK/dlls"
  while IFS= read -r dll; do
    case $(printf '%s' "$dll" | tr '[:upper:]' '[:lower:]') in
      libwinpthread-1.dll) cp /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll "$STAGE/bin/";;
      libgcc_s_seh-1.dll) cp /usr/lib/gcc/x86_64-w64-mingw32/14-posix/libgcc_s_seh-1.dll "$STAGE/bin/";;
      zlib1.dll) cp /usr/x86_64-w64-mingw32/lib/zlib1.dll "$STAGE/bin/";;
      sdl3.dll|kernel32.dll|user32.dll|gdi32.dll|advapi32.dll|shell32.dll|ole32.dll|oleaut32.dll|comdlg32.dll|comctl32.dll|shlwapi.dll|ws2_32.dll|winmm.dll|version.dll|msvcrt.dll|ucrtbase.dll|ntdll.dll|bcrypt.dll|crypt32.dll|secur32.dll|setupapi.dll|imm32.dll|iphlpapi.dll|dwmapi.dll|rpcrt4.dll|winspool.drv|api-ms-win-*.dll) ;;
      *) echo "Unexpected DLL import in $exe: $dll" >&2; exit 1;;
    esac
  done < "$WORK/dlls"
done
cp "$ROOT"/manifests/* "$STAGE/manifests/"
cp "$ROOT/LICENSE" "$ROOT/README.md" "$ROOT/LEGAL.md" "$ROOT/CLEAN_ROOM.md" "$ROOT/packaging/windows/Play.bat" "$ROOT/packaging/windows/Setup.bat" "$ROOT/packaging/windows/SETUP-WINDOWS.txt" "$STAGE/"
makensis -WX -DVERSION="$VER" -DSTAGE="$STAGE" -DOUTPUT="$OUT/$BASE-setup.exe" "$ROOT/packaging/windows/divinity-installer.nsi"
(cd "$WORK" && zip -qr "$OUT/$BASE.zip" "$BASE")
(cd "$OUT" && sha256sum "$BASE-setup.exe" "$BASE.zip" > "$BASE.sha256")
