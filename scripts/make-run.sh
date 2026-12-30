#!/bin/sh
set -eu
case $# in
  4) STAGE=$1 BASE=$2 ARCH=$3 OUT=$4 ;;
  2)
    case $1 in *.tar.gz) ;; *) echo 'Expected a .tar.gz payload.' >&2; exit 1;; esac
    BASE=$(basename "$1" .tar.gz) OUT=$2
    case $BASE in
      *-linux-x86_64*) ARCH=x86_64 ;;
      *-linux-aarch64*) ARCH=aarch64 ;;
      *) echo "Unsupported payload name: $BASE" >&2; exit 1 ;;
    esac
    ;;
  *) echo "Usage: $0 stage_dir base_name arch out_run | tarball.tar.gz out_run" >&2; exit 1 ;;
esac
case $BASE in ''|.|..|*[!A-Za-z0-9._+-]*) echo "Invalid base name: $BASE" >&2; exit 1;; esac
case $ARCH in x86_64|aarch64) ;; *) echo "Unsupported architecture: $ARCH" >&2; exit 1;; esac
WORK=$(mktemp -d "${TMPDIR:-/srv/storage/tmp}/divinity-make-run.XXXXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM
if [ "$#" -eq 4 ]; then
  tar -C "$STAGE" -czf "$WORK/payload.tar.gz" "$BASE"
else
  cp -- "$1" "$WORK/payload.tar.gz"
fi
if command -v sha256sum >/dev/null 2>&1; then HASH=$(sha256sum < "$WORK/payload.tar.gz" | awk '{print $1}'); else HASH=$(shasum -a 256 < "$WORK/payload.tar.gz" | awk '{print $1}'); fi
cat > "$OUT" <<EOF_HEADER
#!/bin/sh
BASE='$BASE'
ARCH='$ARCH'
HASH='$HASH'
EOF_HEADER
cat >> "$OUT" <<'EOF_RUN'
set -eu
[ "$(uname -m)" = "$ARCH" ] || { echo "This package requires $ARCH" >&2; exit 1; }
TMPD=$(mktemp -d "${TMPDIR:-/tmp}/divinity-run.XXXXXXXX")
trap 'rm -rf "$TMPD"' EXIT HUP INT TERM
LINE=$(awk '/^__ARCHIVE_BELOW__$/ {print NR + 1; exit}' "$0")
tail -n +"$LINE" "$0" > "$TMPD/payload.tar.gz"
if command -v sha256sum >/dev/null 2>&1; then ACTUAL=$(sha256sum < "$TMPD/payload.tar.gz" | awk '{print $1}'); elif command -v shasum >/dev/null 2>&1; then ACTUAL=$(shasum -a 256 < "$TMPD/payload.tar.gz" | awk '{print $1}'); else echo 'SHA-256 tool not found' >&2; exit 1; fi
[ "$ACTUAL" = "$HASH" ] || { echo 'Payload checksum mismatch' >&2; exit 1; }
tar -xzf "$TMPD/payload.tar.gz" -C "$TMPD"
export GOGSETUP_PKG_DIR="$TMPD/$BASE"
if [ -x "$TMPD/$BASE/bin/divinity-setup-gui" ]; then
  if [ "$#" -gt 0 ] || [ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; then
    "$TMPD/$BASE/bin/divinity-setup-gui" "$@"
  else
    echo 'A graphical session or command-line arguments are required.' >&2
    exit 1
  fi
elif [ -x "$TMPD/$BASE/install" ]; then
  [ "${1:-}" = --cli ] && shift
  "$TMPD/$BASE/install" "$@"
else
  echo 'No executable installer found.' >&2
  exit 1
fi
exit 0
__ARCHIVE_BELOW__
EOF_RUN
cat "$WORK/payload.tar.gz" >> "$OUT"
chmod +x "$OUT"
