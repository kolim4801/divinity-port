#!/bin/sh
set -eu
umask 022

usage() {
    printf 'Usage: %s --platform PLATFORM --build-dir DIR [--out DIR]\n' "$0"
    printf 'Platforms: linux-x86_64, linux-aarch64, win64, macos-arm64\n'
}
die() { printf 'make-release: %s\n' "$*" >&2; exit 1; }

platform= build_dir= out=dist
while [ "$#" -gt 0 ]; do
    case $1 in
        -h|--help) usage; exit 0 ;;
        --platform|--build-dir|--out)
            opt=$1
            [ "$#" -ge 2 ] && [ -n "$2" ] || die "missing value for $opt"
            case $2 in -*) die "missing value for $opt" ;; esac
            value=$2; shift 2 ;;
        --platform=*|--build-dir=*|--out=*)
            opt=${1%%=*}; value=${1#*=}; shift
            [ -n "$value" ] || die "missing value for $opt" ;;
        *) die "unknown option: $1" ;;
    esac
    case $opt in
        --platform) platform=$value ;;
        --build-dir) build_dir=$value ;;
        --out) out=$value ;;
    esac
done
case $platform in linux-x86_64|linux-aarch64|win64|macos-arm64) ;; *) die 'missing or invalid platform' ;; esac
[ -n "$build_dir" ] || die 'missing --build-dir'
root=$(CDPATH= cd -P "$(dirname "$0")/.." && pwd -P) || die 'cannot find project root'
[ -f "$root/VERSION" ] || die 'VERSION is missing'
ver=$(LC_ALL=C sed 's/^[[:space:]]*//; s/[[:space:]]*$//' "$root/VERSION")
printf '%s\n' "$ver" | LC_ALL=C grep -Eq '^[0-9]([A-Za-z0-9._+-]*[A-Za-z0-9._+])?$' || die 'invalid version'
case $ver in *'
'*) die 'invalid version' ;; esac
grep -Fq 'DIVINITY_PORT_CLEAN_ROOM_SOURCE' "$root/CLEAN_ROOM.md" || die 'clean-room marker missing'
[ -d "$build_dir" ] || die 'build directory does not exist'
build_dir=$(CDPATH= cd -P "$build_dir" && pwd -P) || die 'cannot resolve build directory'
mkdir -p "$out"
out=$(CDPATH= cd -P "$out" && pwd -P) || die 'cannot resolve output directory'
epoch=${SOURCE_DATE_EPOCH:-}
if [ -z "$epoch" ]; then
    epoch=$(git -C "$root" log -1 --format=%ct 2>/dev/null) || epoch=0
    [ -n "$epoch" ] || epoch=0
fi
case $epoch in *[!0-9]*|'') die 'invalid SOURCE_DATE_EPOCH' ;; esac
export SOURCE_DATE_EPOCH="$epoch"
work=$(mktemp -d "${TMPDIR:-/var/tmp}/divinity-release.XXXXXXXX") || die 'cannot create staging directory'
work=$(CDPATH= cd -P "$work" && pwd -P) || die 'cannot resolve staging directory'
attempted=
lock_dir="$out/.make-release.lock"
lock_acquired=0
cleanup() {
    rollback_failed=0
    for name in $attempted; do
        if [ -f "$work/backup/$name" ]; then
            mv -f "$work/backup/$name" "$out/$name" ||
                cp -fp "$work/backup/$name" "$out/$name" || rollback_failed=1
        else
            rm -f "$out/$name" || rollback_failed=1
        fi
    done
    if [ "$lock_acquired" -eq 1 ]; then
        rmdir "$lock_dir"
    fi
    [ "$rollback_failed" -eq 0 ] || die "rollback incomplete, staging files retained in $work"
    rm -rf "$work"
}
trap cleanup 0
trap 'exit 1' HUP INT TERM
pkg=divinity-port-$ver-$platform
stage=$work/$pkg
mkdir "$stage"
media_re='(lib|[^[:alnum:]_])?(av[c]odec|av[f]ormat|av[u]til|av[d]evice|av[f]ilter|sw[s]cale|sw[r]esample|post[p]roc|ff[m]peg)'
inspect() {
    inspected=0
    header=$(od -An -v -tx1 -N 20 < "$1" | tr -d ' \n') || die "cannot read binary header: $1"
    case $platform in
        linux-x86_64) case $header in 7f454c46020101??????????????????????3e00) ;; *) die "binary format or architecture does not match $platform: $1" ;; esac ;;
        linux-aarch64) case $header in 7f454c46020101??????????????????????b700) ;; *) die "binary format or architecture does not match $platform: $1" ;; esac ;;
        macos-arm64) case $header in cffaedfe0c000001????????02000000????????) ;; *) die "binary format or architecture does not match $platform: $1" ;; esac ;;
        win64)
            inspect_file=$1
            case $header in 4d5a*) ;; *) die "binary format or architecture does not match $platform: $1" ;; esac
            offset_bytes=$(od -An -v -tu1 -j 60 -N 4 < "$1") || die "cannot read PE header: $1"
            set -- $offset_bytes
            [ "$#" -eq 4 ] || die 'incomplete PE header'
            pe_offset=$(($1 + $2 * 256 + $3 * 65536 + $4 * 16777216))
            pe_header=$(od -An -v -tx1 -j "$pe_offset" -N 6 < "$inspect_file" | tr -d ' \n') || die 'cannot read PE header'
            [ "$pe_header" = 504500006486 ] || die "binary format or architecture does not match $platform: $inspect_file"
            characteristics=$(od -An -v -tu1 -j "$((pe_offset + 22))" -N 2 < "$inspect_file") || die 'cannot read PE characteristics'
            set -- $characteristics
            [ "$#" -eq 2 ] && [ "$(($1 & 2))" -ne 0 ] && [ "$(($2 & 32))" -eq 0 ] || die "binary is not an executable image: $inspect_file"
            set -- "$inspect_file" ;;
    esac
    case $platform in
        linux-*)
            case $header in
                ????????????????????????????????0200????) dynamic=0 ;;
                ????????????????????????????????0300????) dynamic=1 ;;
                *) die "binary is not an executable image: $1" ;;
            esac
            for tool in readelf aarch64-linux-gnu-readelf objdump aarch64-linux-gnu-objdump; do
                command -v "$tool" >/dev/null 2>&1 || continue
                case $tool in
                    *readelf) dep_flag=-d; ph_flag=-l; eh_flag=-h ;;
                    *) dep_flag=-p; ph_flag=-p; eh_flag=-f ;;
                esac
                LC_ALL=C "$tool" "$dep_flag" "$1" > "$work/dependencies" 2>/dev/null || continue
                if [ "$dynamic" -eq 1 ]; then
                    if [ "$ph_flag" = "$dep_flag" ]; then
                        program_headers=$work/dependencies
                    else
                        program_headers=$work/program-headers
                        LC_ALL=C "$tool" "$ph_flag" "$1" > "$program_headers" 2>/dev/null || continue
                    fi
                fi
                inspected=1
                break
            done
            if [ "$inspected" -eq 1 ] && [ "$dynamic" -eq 1 ]; then
                if LC_ALL=C grep -Eq '\(SONAME\)|^[[:space:]]*SONAME([[:space:]]|$)' "$work/dependencies"; then
                    die "binary is a shared library: $1"
                fi
                if ! LC_ALL=C grep -Eq '^[[:space:]]*(INTERP|PT_INTERP)([[:space:]]|$)' "$program_headers"; then
                    entry_prefix='^[[:space:]]*(Entry point address:|start address)[[:space:]]+'
                    if ! LC_ALL=C "$tool" "$eh_flag" "$1" > "$work/elf-header" 2>/dev/null; then
                        : > "$work/elf-header"
                    fi
                    if LC_ALL=C grep -Eq "${entry_prefix}(0[xX])?0+[[:space:]]*$" "$work/elf-header"; then
                        die "binary has a zero entry point and no interpreter: $1"
                    fi
                    if ! LC_ALL=C grep -Eq "${entry_prefix}(0[xX])?[[:xdigit:]]*[1-9a-fA-F][[:xdigit:]]*[[:space:]]*$" "$work/elf-header" &&
                       ! LC_ALL=C grep -Eq '(^|[[:space:]])DF_1_PIE([[:space:]]|$)|Flags:[[:space:]]*([^[:space:]]+[[:space:]]+)*PIE([[:space:]]|$)' "$work/dependencies"; then
                        die "binary is not an executable image: $1"
                    fi
                fi
            fi
            [ "$inspected" -eq 0 ] || sed -n '/^[[:space:]]*0x[[:xdigit:]]*[[:space:]]*(NEEDED)/p; /^[[:space:]]*NEEDED[[:space:]]/p' "$work/dependencies" > "$work/dependency-lines" ;;
        win64)
            for tool in x86_64-w64-mingw32-objdump objdump llvm-objdump; do
                command -v "$tool" >/dev/null 2>&1 || continue
                "$tool" -p "$1" > "$work/dependencies" 2>/dev/null && inspected=1
                [ "$inspected" -eq 0 ] || break
            done
            [ "$inspected" -eq 0 ] || sed -n '/^[[:space:]]*DLL Name:/p' "$work/dependencies" > "$work/dependency-lines" ;;
        macos-arm64)
            for tool in otool llvm-objdump objdump; do
                command -v "$tool" >/dev/null 2>&1 || continue
                case $tool in otool) flag=-L ;; *) flag=-p ;; esac
                "$tool" "$flag" "$1" > "$work/dependencies" 2>/dev/null && inspected=1
                [ "$inspected" -eq 0 ] || break
            done
            if [ "$inspected" -eq 1 ]; then
                case $tool in
                    otool) tail -n +2 "$work/dependencies" > "$work/dependency-lines" ;;
                    *) sed -n '/^[[:space:]]*name /p' "$work/dependencies" > "$work/dependency-lines" ;;
                esac
            fi ;;
    esac
    [ "$inspected" -eq 1 ] || die "cannot inspect binary: $1"
    if grep -Eiq "$media_re" "$work/dependency-lines"; then
        die "prohibited video/media library in $1"
    else
        result=$?; [ "$result" -eq 1 ] || die 'dependency inspection failed'
    fi
}
case $platform in win64) suffix=.exe ;; *) suffix= ;; esac
binary_stage=$stage
case $platform in linux-*) binary_stage=$stage/bin; mkdir -p "$binary_stage" ;; esac
binary=$build_dir/divinity-port$suffix
[ -f "$binary" ] || die "required binary missing: $binary"
if [ "$platform" != win64 ]; then [ -x "$binary" ] || die "binary is not executable: $binary"; fi
cp "$binary" "$binary_stage/divinity-port$suffix"
inspect "$binary_stage/divinity-port$suffix"
case $platform in win64) chmod 644 "$binary_stage/divinity-port$suffix" ;; *) chmod 755 "$binary_stage/divinity-port$suffix" ;; esac
binary=$build_dir/divinity-setup$suffix
if [ -f "$binary" ] && { [ "$platform" = win64 ] || [ -x "$binary" ]; }; then
    cp "$binary" "$binary_stage/divinity-setup$suffix"
    inspect "$binary_stage/divinity-setup$suffix"
    case $platform in win64) chmod 644 "$binary_stage/divinity-setup$suffix" ;; *) chmod 755 "$binary_stage/divinity-setup$suffix" ;; esac
fi
for doc in LICENSE LICENSE-docs README.md LEGAL.md VERSION; do
    [ -f "$root/$doc" ] || die "required document missing: $doc"
    cp "$root/$doc" "$stage/$doc"
    chmod 644 "$stage/$doc"
done
if [ -d "$root/manifests" ]; then
    for file in "$root"/manifests/*.sha256.txt; do
        [ -f "$file" ] && [ ! -L "$file" ] || continue
        mkdir -p "$stage/manifests"
        cp "$file" "$stage/manifests/${file##*/}"
        chmod 644 "$stage/manifests/${file##*/}"
    done
fi
case $platform in
    linux-*) file=$root/packaging/linux/install; name=install; mode=755 ;;
    win64) file=$root/packaging/windows/README_WINDOWS.txt; name=README_WINDOWS.txt; mode=644 ;;
    macos-arm64) file=$root/packaging/macos/README_MACOS.txt; name=README_MACOS.txt; mode=644 ;;
esac
[ -f "$file" ] || die "platform file missing: $file"
cp "$file" "$stage/$name"
chmod "$mode" "$stage/$name"
find "$stage" -exec sh -c '
    platform=$1; shift
    for path do
        [ ! -L "$path" ] || exit 1
        name=${path##*/}
        name=$(printf "%s" "$name" | LC_ALL=C tr "[:upper:]" "[:lower:]")
        case $name in
            *.bik|*.mpg|*.cmp|*.gr2|*.000|*.dv|*.div|*.img|*.gsm|*.ogg|*.wav|*.mp3|*.sav|*.zip|*.rar|*.7z|*.tar|*.gz) exit 1 ;;
            *.exe|*.dll) [ "$platform" = win64 ] || exit 1 ;;
        esac
    done
' sh "$platform" {} + || die 'package audit failed'
if command -v sha256sum >/dev/null 2>&1; then hash_tool=sha256sum
elif command -v shasum >/dev/null 2>&1; then hash_tool=shasum
else die 'sha256sum or shasum is required'; fi
checksum() {
    if [ "$hash_tool" = sha256sum ]; then hash=$(sha256sum < "$1")
    else hash=$(shasum -a 256 < "$1"); fi
    hash=${hash%% *}
    printf '%s  %s\n' "$hash" "${1##*/}" > "$1.sha256"
    chmod 644 "$1.sha256"
}
case $platform in
    win64)
        command -v zip >/dev/null 2>&1 || die 'zip is required'
        archive=$pkg.zip
        find "$stage" -exec env TZ=UTC touch -d "@$SOURCE_DATE_EPOCH" {} + || die 'cannot normalize ZIP timestamps'
        (cd "$work" && TZ=UTC zip -Xrq "$archive" "$pkg") ;;
    *)
        archive=$pkg.tar.gz
        if tar --version 2>/dev/null | grep -q 'GNU tar'; then
            (cd "$work" && tar --sort=name --format=gnu --owner=0 --group=0 --numeric-owner --mtime="@$epoch" -cf "$work/archive.tar" "$pkg")
        else
            stamp=$(date -u -r "$epoch" '+%Y%m%d%H%M.%S' 2>/dev/null) || stamp=$(date -u -d "@$epoch" '+%Y%m%d%H%M.%S' 2>/dev/null) || die 'cannot convert SOURCE_DATE_EPOCH'
            find "$stage" -exec env TZ=UTC touch -t "$stamp" {} +
            (cd "$work" && tar --uid 0 --gid 0 --uname "" --gname "" -cf "$work/archive.tar" "$pkg")
        fi
        gzip -9n < "$work/archive.tar" > "$work/$archive" ;;
esac
chmod 644 "$work/$archive"
checksum "$work/$archive"
set -- "$archive" "$archive.sha256"
case $platform in
    linux-*)
        sh "$root/tools/make-run.sh" "$work/$pkg.tar.gz" --out "$work/$pkg.run" >/dev/null
        chmod 755 "$work/$pkg.run"
        checksum "$work/$pkg.run"
        set -- "$@" "$pkg.run" "$pkg.run.sha256" ;;
esac

if ! mkdir "$lock_dir" 2>/dev/null; then
    [ ! -d "$lock_dir" ] || die "output directory is locked: $lock_dir"
    die "cannot create output lock: $lock_dir"
fi
lock_acquired=1
for name do
    [ ! -L "$out/$name" ] || die "refusing symlink output: $out/$name"
    [ ! -d "$out/$name" ] || die "output path is a directory: $out/$name"
    if [ -e "$out/$name" ]; then
        [ -f "$out/$name" ] || die "output path is not a regular file: $out/$name"
    fi
done
mkdir "$work/backup"
for name do
    if [ -f "$out/$name" ]; then
        cp -p "$out/$name" "$work/backup/$name" || die "cannot back up $out/$name"
    fi
done
for name do
    # Track this destination before mv in case the move leaves a partial file.
    attempted="$attempted $name"
    mv -f "$work/$name" "$out/$name" || die "cannot install $out/$name"
done
attempted=
for name do
    case $name in
        *.sha256)
            IFS=' ' read -r hash filename < "$out/$name"
            printf '%s  %s\n' "$hash" "$out/$filename" ;;
    esac
done
