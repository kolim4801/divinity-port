#!/bin/sh
set -eu

usage() {
    printf 'Usage: %s TARBALL OUT.run\n       %s [--out PATH|--out=PATH] TARBALL\n' "$0" "$0"
}
die() { printf 'make-run: %s\n' "$*" >&2; exit 1; }
abs_path() {
    abs_dir=$(dirname -- "$1")
    abs_base=$(basename -- "$1")
    abs_dir=$(CDPATH= cd -- "$abs_dir" && pwd -P) || return 1
    printf '%s/%s\n' "$abs_dir" "$abs_base"
}
sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        hash=$(sha256sum < "$1") || die 'SHA-256 command failed'
    elif command -v shasum >/dev/null 2>&1; then
        hash=$(shasum -a 256 < "$1") || die 'SHA-256 command failed'
    else
        die 'sha256sum or shasum is required'
    fi
    hash=${hash%% *}
    [ "${#hash}" -eq 64 ] || die 'invalid SHA-256 digest'
    case $hash in *[!0123456789abcdefABCDEF]*) die 'invalid SHA-256 digest' ;; esac
    printf '%s\n' "$hash"
}
quote() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }

tb_arg= out= out_set=0
while [ "$#" -gt 0 ]; do
    case $1 in
        -h|--help) usage; exit 0 ;;
        --out)
            [ "$out_set" -eq 0 ] || die 'output specified more than once'
            [ "$#" -ge 2 ] && [ -n "$2" ] || die 'missing --out value'
            case $2 in --*) die 'missing --out value' ;; esac
            out=$2; out_set=1; shift 2 ;;
        --out=*)
            [ "$out_set" -eq 0 ] || die 'output specified more than once'
            out=${1#--out=}; [ -n "$out" ] || die 'missing --out value'
            out_set=1; shift ;;
        --*) die "unknown option: $1" ;;
        *)
            [ -n "$1" ] || die "empty positional argument"
            if [ -z "$tb_arg" ]; then tb_arg=$1
            elif [ "$out_set" -eq 0 ]; then out=$1; out_set=1
            else die 'extra positional argument'; fi
            shift ;;
    esac
done
[ -n "$tb_arg" ] || die 'missing tarball'
[ "$out_set" -eq 1 ] && [ -n "$out" ] || die 'missing output path'
[ -f "$tb_arg" ] || die "tarball not found: $tb_arg"
case $tb_arg in *.tar.gz) ;; *) die 'input must end in .tar.gz' ;; esac
tb=$(abs_path "$tb_arg") || die 'cannot resolve tarball path'
base=${tb##*/}
base=${base%.tar.gz}
case $base in
    *-linux-x86_64) arch=x86_64; stem=${base%-linux-x86_64} ;;
    *-linux-aarch64) arch=aarch64; stem=${base%-linux-aarch64} ;;
    *) die 'unsupported tarball name or architecture' ;;
esac
case $stem in
    divinity-port-*) ver=${stem#divinity-port-} ;;
    *-[0-9]*) package=${stem%%-[0-9]*}; ver=${stem#"$package"-} ;;
    *) die 'unsupported tarball name' ;;
esac
[ -n "$ver" ] || die 'tarball version must be nonempty'
printf '%s\n' "$ver" | LC_ALL=C grep -Eq '^[0-9]([A-Za-z0-9._+-]*[A-Za-z0-9._+])?$' || die 'invalid version'
case $base in *"'"*) die 'invalid tarball base name' ;; esac
[ "$(printf '%s' "$base" | LC_ALL=C tr -d '[:print:]' | wc -c)" -eq 0 ] || die 'invalid tarball base name'
if [ -d "$out" ]; then
    out=$out/$base.run
else
    case $out in */) die 'output directory does not exist' ;; esac
fi
mkdir -p -- "$(dirname -- "$out")"
run=$(abs_path "$out") || die 'cannot resolve output path'
[ ! -d "$run" ] || die "output path is a directory: $run"
[ "$tb" != "$run" ] || die 'input and output are the same file'
if [ -e "$run" ] && [ "$run" -ef "$tb" ]; then die 'input and output are the same file'; fi
sha=$(sha256 "$tb")
work_dir=$(mktemp -d "${TMPDIR:-/var/tmp}/make-run.XXXXXXXX") || die 'cannot create staging directory'
pending=
cleanup() { [ -z "$pending" ] || rm -f -- "$pending"; rm -rf -- "$work_dir"; }
trap cleanup 0
trap 'exit 1' HUP INT TERM
tar -tzf "$tb" > "$work_dir/members" 2>/dev/null || die "invalid tarball: $tb"
LC_ALL=C grep -Fxq \
    -e "$base/install" -e "$base/./install" \
    -e "$base/install.sh" -e "$base/./install.sh" \
    -e "$base/tools/install.sh" -e "$base/./tools/install.sh" \
    "$work_dir/members" ||
    die "tarball is missing installer ($base/install, install.sh, or tools/install.sh)"
header=$work_dir/header
{
    printf '#!/bin/sh\nset -eu\n'
    printf 'BASE='; quote "$base"; printf '\n'
    printf 'ARCH='; quote "$arch"; printf '\n'
    printf 'EXPECTED_SHA256='; quote "$sha"; printf '\n'
    printf 'PAYLOAD_LINE=__PAYLOAD_LINE__\n'
    cat <<'HEADER'
host_arch=$(uname -m)
case $host_arch in amd64) host_arch=x86_64 ;; arm64) host_arch=aarch64 ;; esac
if [ "${DIVINITY_IGNORE_ARCH:-0}" != 1 ] && [ "$host_arch" != "$ARCH" ]; then
    printf 'installer: architecture mismatch (need %s, have %s)\n' "$ARCH" "$host_arch" >&2
    exit 1
fi
WORK_DIR=$(mktemp -d "${TMPDIR:-/var/tmp}/divinity-install.XXXXXXXX") || exit 1
cleanup() { rm -rf -- "$WORK_DIR"; }
trap cleanup 0
trap 'exit 1' HUP INT TERM
LC_ALL=C tail -n +"$PAYLOAD_LINE" -- "$0" > "$WORK_DIR/payload.tar.gz"
if command -v sha256sum >/dev/null 2>&1; then
    actual=$(sha256sum < "$WORK_DIR/payload.tar.gz") || { printf 'installer: SHA-256 command failed\n' >&2; exit 1; }
elif command -v shasum >/dev/null 2>&1; then
    actual=$(shasum -a 256 < "$WORK_DIR/payload.tar.gz") || { printf 'installer: SHA-256 command failed\n' >&2; exit 1; }
else
    printf 'installer: sha256sum or shasum is required\n' >&2; exit 1
fi
actual=${actual%% *}
[ "${#actual}" -eq 64 ] || { printf 'installer: invalid SHA-256 digest\n' >&2; exit 1; }
case $actual in *[!0123456789abcdefABCDEF]*) printf 'installer: invalid SHA-256 digest\n' >&2; exit 1 ;; esac
if [ "$actual" != "$EXPECTED_SHA256" ]; then
    printf 'installer: payload SHA-256 mismatch\n' >&2; exit 1
fi
if command -v gzip >/dev/null 2>&1; then
    { gzip -dc "$WORK_DIR/payload.tar.gz" && rc=0 || rc=$?; printf '%s\n' "$rc" > "$WORK_DIR/gzip.status"; } |
        { tar xf - -C "$WORK_DIR" && tar_rc=0 || tar_rc=$?; cat >/dev/null || :; exit "$tar_rc"; }
    gzip_rc=$(cat "$WORK_DIR/gzip.status" 2>/dev/null || printf '1')
    rm -f -- "$WORK_DIR/gzip.status"
    [ "$gzip_rc" -eq 0 ] || { printf 'installer: payload decompression failed\n' >&2; exit 1; }
else
    tar xzf "$WORK_DIR/payload.tar.gz" -C "$WORK_DIR"
fi
PKG_DIR=$WORK_DIR/$BASE
if [ -f "$PKG_DIR/install" ]; then INSTALLER=$PKG_DIR/install
elif [ -f "$PKG_DIR/install.sh" ]; then INSTALLER=$PKG_DIR/install.sh
elif [ -f "$PKG_DIR/tools/install.sh" ]; then INSTALLER=$PKG_DIR/tools/install.sh
else printf 'installer: no installer found in %s\n' "$PKG_DIR" >&2; exit 1
fi
if [ "$#" -eq 0 ]; then
    sh "$INSTALLER" --help
elif [ "$1" = --cli ]; then
    shift
    if [ "$#" -eq 0 ]; then sh "$INSTALLER" --help
    else sh "$INSTALLER" "$@"; fi
else
    sh "$INSTALLER" "$@"
fi
exit 0
HEADER
} > "$header"
payload_line=$(( $(wc -l < "$header") + 1 ))
pending=$(mktemp "${run}.tmp.XXXXXXXX") || die 'cannot create output file'
awk -v payload_line="$payload_line" '
    $0 == "PAYLOAD_LINE=__PAYLOAD_LINE__" {
        print "PAYLOAD_LINE=" payload_line
        next
    }
    { print }
' "$header" > "$pending"
cat -- "$tb" >> "$pending"
LC_ALL=C tail -n +"$payload_line" -- "$pending" > "$work_dir/check.tar.gz"
check_sha=$(sha256 "$work_dir/check.tar.gz") || exit 1
[ "$check_sha" = "$sha" ] || die 'output payload SHA-256 mismatch'
chmod 755 "$pending"
mv -f -- "$pending" "$run"
pending=
printf 'make-run: %s (sha256 %s)\n' "$run" "$sha"
