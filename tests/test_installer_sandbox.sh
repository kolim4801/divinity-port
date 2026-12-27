#!/bin/sh
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd -P)
sandbox=$(mktemp -d "${TMPDIR:-/tmp}/divinity installer sandbox dir.XXXXXX")
cleanup() { rm -rf -- "$sandbox"; }
trap cleanup 0
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

HOME=$sandbox/home\ dir
XDG_DATA_HOME=$sandbox/data\ home
TMPDIR=$sandbox/temp\ dir
export HOME XDG_DATA_HOME TMPDIR
mkdir -p -- "$HOME" "$XDG_DATA_HOME" "$TMPDIR"
pass() { printf 'PASS: %s\n' "$*"; }
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }

if sh "$root/packaging/linux/install" --help > "$sandbox/help" 2>&1 && [ -s "$sandbox/help" ]; then
    pass 'installer help'
else
    fail 'installer help'
fi

arch=$(uname -m)
case $arch in
    amd64) arch=x86_64 ;;
    arm64) arch=aarch64 ;;
    x86_64|aarch64) ;;
    *) fail "unsupported architecture: $arch" ;;
esac
base=divinity-port-1.0.0-linux-$arch
pkg=$sandbox/$base
mkdir -p -- "$pkg/bin"
cat > "$pkg/bin/divinity-port" <<'STUB'
#!/bin/sh
printf '<%s>\n' "$@"
STUB
cat > "$pkg/bin/divinity-setup" <<'STUB'
#!/bin/sh
printf 'setup\n'
STUB
chmod 755 "$pkg/bin/divinity-port" "$pkg/bin/divinity-setup"
for doc in LICENSE LICENSE-docs README.md LEGAL.md VERSION; do
    printf '%s\n' "$doc" > "$pkg/$doc"
done
cp -- "$root/packaging/linux/install" "$pkg/install"

forbidden() {
    find "$1" -type f \( -iname '*.bik' -o -iname '*.mpg' -o -iname '*.cmp' -o -iname '*.gr2' -o -iname '*.000' -o -iname '*.exe' \) -print
}
[ -z "$(forbidden "$pkg")" ] || fail 'forbidden file in package'
pass 'package contains no forbidden extensions'
mkdir -p -- "$sandbox/negative check"
: > "$sandbox/negative check/forbidden.BIK"
[ -n "$(forbidden "$sandbox/negative check")" ] || fail 'forbidden extension negative check'
pass 'forbidden extension negative check'

sh "$pkg/install" --engine-only > "$sandbox/install log" 2>&1 || fail 'engine-only installation'
installed=$XDG_DATA_HOME/divinity-port
for file in bin/divinity-port bin/divinity-setup LICENSE LICENSE-docs README.md LEGAL.md VERSION; do
    [ -f "$installed/$file" ] || fail "missing installed $file"
done
for file in divinity-port divinity-setup; do
    [ -x "$HOME/.local/bin/$file" ] || fail "missing executable wrapper $file"
done
[ -f "$XDG_DATA_HOME/applications/divinity-port.desktop" ] || fail 'missing desktop entry'
[ "$("$HOME/.local/bin/divinity-port" 'argument with spaces')" = '<argument with spaces>' ] || fail 'engine-only wrapper execution'
[ "$("$HOME/.local/bin/divinity-setup")" = setup ] || fail 'setup wrapper execution'
pass 'engine-only files, launchers and wrapper execution'

data_dir=$sandbox/game\ data\ dir
mkdir -p -- "$data_dir"
printf 'old wrapper\n' > "$HOME/.local/bin/divinity-port"
printf 'old setup wrapper\n' > "$HOME/.local/bin/divinity-setup"
printf 'old desktop\n' > "$XDG_DATA_HOME/applications/divinity-port.desktop"
sh "$pkg/install" --data-dir "$data_dir" --force > "$sandbox/install log" 2>&1 || fail 'forced data-dir installation'
expected=$(printf '<%s>\n' --data-dir "$data_dir" 'extra arg')
[ "$("$HOME/.local/bin/divinity-port" 'extra arg')" = "$expected" ] || fail 'default data-dir arguments'
expected=$(printf '<%s>\n' --data-dir '/override dir')
[ "$("$HOME/.local/bin/divinity-port" --data-dir '/override dir')" = "$expected" ] || fail 'overridden data-dir arguments'
[ "$("$HOME/.local/bin/divinity-setup")" = setup ] || fail 'forced setup wrapper replacement'
[ "$(sed -n '1p' "$XDG_DATA_HOME/applications/divinity-port.desktop")" = '[Desktop Entry]' ] || fail 'forced desktop replacement'
pass 'force replaces launchers and data-dir default and override work'

if sh "$pkg/install" --engine-only > "$sandbox/install log" 2>&1; then
    fail 'existing wrapper accepted without force'
fi
pass 'existing wrapper rejected without force'

rm -- "$HOME/.local/bin/divinity-port"
ln -s -- "$sandbox/target" "$HOME/.local/bin/divinity-port"
if sh "$pkg/install" --engine-only --force > "$sandbox/install log" 2>&1; then
    fail 'symlink wrapper accepted with force'
fi
pass 'symlink wrapper rejected with force'
HOME=$sandbox/symlink\ home
XDG_DATA_HOME=$sandbox/symlink\ data\ home
export HOME XDG_DATA_HOME
mkdir -p -- "$HOME" "$XDG_DATA_HOME" "$sandbox/symlink target"
ln -s -- "$sandbox/symlink target" "$XDG_DATA_HOME/divinity-port"
if sh "$pkg/install" --engine-only --force > "$sandbox/install log" 2>&1; then
    fail 'symlink install directory accepted'
fi
pass 'symlink install directory rejected'

if sh "$root/tools/make-run.sh" --help > "$sandbox/help" 2>&1 && [ -s "$sandbox/help" ]; then
    pass 'make-run help'
else
    fail 'make-run help'
fi
tb=$sandbox/$base.tar.gz
tar czf "$tb" -C "$sandbox" "$base"
out_pos=$sandbox/positional.run
out_file_after=$sandbox/after.run
out_file_before=$sandbox/before.run
out_dir=$sandbox/output\ directory
mkdir -p -- "$out_dir"
sh "$root/tools/make-run.sh" "$tb" "$out_pos" > "$sandbox/build log" 2>&1 || fail 'make-run positional'
[ -x "$out_pos" ] || fail 'missing positional output'
pass 'make-run positional output'
sh "$root/tools/make-run.sh" "$tb" --out "$out_file_after" > "$sandbox/build log" 2>&1 || fail 'make-run --out after tarball'
[ -x "$out_file_after" ] || fail 'missing --out after output'
pass 'make-run --out after tarball'
sh "$root/tools/make-run.sh" --out "$out_file_before" "$tb" > "$sandbox/build log" 2>&1 || fail 'make-run --out before tarball'
[ -x "$out_file_before" ] || fail 'missing --out before output'
pass 'make-run --out before tarball'
sh "$root/tools/make-run.sh" "$tb" --out "$out_dir" > "$sandbox/build log" 2>&1 || fail 'make-run output directory'
[ -x "$out_dir/$base.run" ] || fail 'missing output directory installer'
pass 'make-run output directory'

other=testpkg-0.0.1-linux-$arch
mkdir -p -- "$sandbox/$other"
cat > "$sandbox/$other/install.sh" <<'STUB'
#!/bin/sh
case ${1-} in
    --help|--engine-only) exit 0 ;;
    *) exit 1 ;;
esac
STUB
tar czf "$sandbox/$other.tar.gz" -C "$sandbox" "$other"
sh "$root/tools/make-run.sh" "$sandbox/$other.tar.gz" "$sandbox/other.run" > "$sandbox/build log" 2>&1 || fail 'arbitrary package build'
"$sandbox/other.run" --cli --help > "$sandbox/run log" 2>&1 || fail 'arbitrary package help'
"$sandbox/other.run" --cli --engine-only > "$sandbox/run log" 2>&1 || fail 'arbitrary package engine-only'
pass 'arbitrary package install.sh CLI help and engine-only'

"$out_pos" > "$sandbox/run log" 2>&1 || fail 'run default help'
[ -s "$sandbox/run log" ] || fail 'empty default help'
pass 'run defaults to help'
"$out_pos" --help > "$sandbox/run log" 2>&1 || fail 'run help'
[ -s "$sandbox/run log" ] || fail 'empty run help'
pass 'run help'
HOME=$sandbox/run\ home
XDG_DATA_HOME=$sandbox/run\ data\ home
export HOME XDG_DATA_HOME
mkdir -p -- "$HOME" "$XDG_DATA_HOME"
"$out_pos" --cli --engine-only > "$sandbox/run log" 2>&1 || fail 'run CLI engine-only'
for file in bin/divinity-port bin/divinity-setup LICENSE LICENSE-docs README.md LEGAL.md VERSION; do
    [ -f "$XDG_DATA_HOME/divinity-port/$file" ] || fail "run missing $file"
done
[ -x "$HOME/.local/bin/divinity-port" ] && [ -x "$HOME/.local/bin/divinity-setup" ] || fail 'run missing wrappers'
[ -f "$XDG_DATA_HOME/applications/divinity-port.desktop" ] || fail 'run missing desktop entry'
pass 'run CLI engine-only installs files'
cp -- "$out_pos" "$sandbox/corrupt.run"
printf 'x' >> "$sandbox/corrupt.run"
if sh "$sandbox/corrupt.run" --help > "$sandbox/run log" 2>&1; then
    fail 'corrupt payload accepted'
fi
if ! LC_ALL=C grep -i 'SHA-256' "$sandbox/run log" > /dev/null; then
    fail 'corrupt payload did not report SHA-256 error'
fi
pass 'corrupt payload rejected with SHA-256 error'
printf '%s\n' 'test_installer_sandbox: ALL PASSED'
