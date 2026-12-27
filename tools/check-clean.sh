#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Adapted from aow-port/tools/check-clean.sh.
set -euo pipefail
unset CDPATH
export LC_ALL=C TMPDIR="${TMPDIR:-/tmp}"
export GIT_NO_REPLACE_OBJECTS=1
if [ $# -ge 1 ]; then
  cd -- "$1"
else
  case "$0" in
    */*) script_dir=${0%/*} ;;
    *) script_dir=. ;;
  esac
  cd -- "$script_dir/.."
fi
git rev-parse --is-inside-work-tree >/dev/null
repo_root="$(git rev-parse --show-toplevel; printf x)"
repo_root="${repo_root%x}"
repo_root="${repo_root%$'\n'}"
cd -- "$repo_root"
files=$(mktemp "$TMPDIR/div-clean.XXXXXX")
blob=$(mktemp "$TMPDIR/div-clean-blob.XXXXXX")
trap 'rm -f "$files" "$blob"' EXIT
status=0
count=0
fail() { printf 'check-clean: %s: %q\n' "$1" "$file" >&2; status=1; }
has_symlink_component() {
    local p=$1
    while :; do
        [[ -L $p ]] && return 0
        [[ $p == */* ]] || break
        p=${p%/*}
        [[ -n $p ]] || break
    done
    return 1
}
dd_iflag=
if dd if=/dev/null of=/dev/null iflag=nofollow,nonblock status=none 2>/dev/null; then
    dd_iflag=nofollow,nonblock
elif dd if=/dev/null of=/dev/null iflag=nofollow status=none 2>/dev/null; then
    dd_iflag=nofollow
fi
read_regular_file() {
    local src=$1 parent physical_parent
    [[ -f $src && ! -L $src && ! -p $src ]] || return 1
    if [[ -n $dd_iflag ]]; then
        [[ $src == /* ]] || src="./$src"
        timeout 2 dd if="$src" of="$blob" iflag="$dd_iflag" status=none 2>/dev/null || return 1
    else
        timeout 2 cat -- "$src" >"$blob" || return 1
    fi
    has_symlink_component "$file" && return 1
    case "$file" in
        */*) parent=${file%/*}; [[ -n $parent ]] || parent=/ ;;
        *) parent=. ;;
    esac
    physical_parent=$(cd -P -- "$parent" && pwd -P && printf x) || return 1
    physical_parent=${physical_parent%x}
    physical_parent=${physical_parent%$'\n'}
    [[ $physical_parent == "$repo_root" || $physical_parent == "$repo_root"/* ]]
}
dec='\b(FUN_[[:xdigit:]]{6,}|DAT_00[[:xdigit:]]+|undefined[1248]|__this[c]all|(sub|byte|word|dword|qword|unk|loc|off)_[[:xdigit:]]{4,})\b'
media='(^|[^[:alnum:]_])(-l|lib)?(avcodec|avformat|avutil|avdevice|avfilter|swscale|swresample|postproc|ffmpeg)([^[:alnum:]_]|$)'
scan() {
    local source=$1 first_line
    [[ $source == /* ]] || source="./$source"
    ((count+=1))
    case "$file" in
        *.c|*.h|*.ads|*.adb|*.adc|*.gpr|*.vert|*.frag|*.cmake|*.json|*.md|*.txt|*.sh|.gitignore|LICENSE|LICENSE-docs|VERSION|packaging/linux/install) ;;
        *) fail 'disallowed file type' ;;
    esac
    if ! cmp -s -- "$source" <(tr -d '\000' <"$source"); then
        fail 'binary content'
    elif LC_ALL=C grep -q '[[:cntrl:]]' <(tr -d '\011\012\015' <"$source"); then
        fail 'binary content'
    elif command -v iconv >/dev/null 2>&1 && ! iconv -f UTF-8 -t UTF-8 "$source" >/dev/null 2>&1; then
        fail 'invalid UTF-8'
    else
        first_line=""
        IFS= read -r first_line <"$source" || :
        if [[ $first_line == '#!'* ]]; then
            case "$first_line" in
                '#!/bin/sh'|'#!/usr/bin/env sh'|'#!/bin/bash'|'#!/usr/bin/env bash') ;;
                *) fail 'disallowed script interpreter' ;;
            esac
        fi
    fi
    if grep -Eq -e "$dec" "$source"; then fail 'decompiler identifier'; elif (( $? > 1 )); then exit 1; fi
    case "$file" in
        *.md|tools/check-clean.sh) return ;;
    esac
    if grep -Eiq -e "$media" "$source"; then fail 'prohibited media dependency'; elif (( $? > 1 )); then exit 1; fi
}
git ls-files -z --stage >"$files"
while IFS= read -r -d '' entry; do
    meta=${entry%%$'\t'*}
    file=${entry#*$'\t'}
    read -r mode oid _ <<<"$meta"
    if [[ $mode == 160000 ]]; then fail 'gitlink/submodule not permitted'; continue; fi
    if { [ "$mode" = 100644 ] || [ "$mode" = 100755 ]; } &&
       { [ -e "$file" ] || [ -L "$file" ]; } &&
       { [ ! -f "$file" ] || [ -L "$file" ]; }; then
        fail 'tracked file replaced by non-regular file'; continue
    fi
    if has_symlink_component "$file"; then fail 'symlink not allowed'; continue; fi
    if [[ $mode == 120000 ]]; then fail 'symlink not allowed'; continue; fi
    size=$(git cat-file -s "$oid")
    git cat-file -p "$oid" >"$blob"
    [[ $(wc -c <"$blob") -eq $size ]] || { echo "check-clean: staged blob size mismatch: $file" >&2; exit 1; }
    scan "$blob"
    probe_path="$file"
    case "$probe_path" in -*) probe_path="./$probe_path" ;; esac
    rc=0
    timeout 2 test -e "$probe_path" || rc=$?
    if (( rc != 0 && rc != 1 )); then
        fail 'working-tree path existence check failed or timed out'
    fi
    if (( rc == 0 )) || [[ -L "$file" ]]; then
        if [[ -f "$file" && ! -L "$file" && ! -p "$file" ]]; then
            if read_regular_file "$file"; then scan "$blob"; else fail 'working-tree file read failed or timed out'; fi
        else
            fail 'working-tree path is inaccessible or not a regular file'
        fi
    else
        if (( rc == 1 )); then
            parent=$file
            while :; do
                case "$parent" in
                    */*) parent=${parent%/*}; [[ -n $parent ]] || parent=/ ;;
                    *) parent=. ;;
                esac
                if [ -e "$parent" ] && { [ ! -d "$parent" ] || [ ! -x "$parent" ] || [ ! -r "$parent" ]; }; then
                    fail 'working-tree parent directory is inaccessible'
                    break
                fi
                [[ $parent == / || $parent == . ]] && break
            done
        fi
    fi
done <"$files"
git ls-files -z --others --exclude-standard >"$files"
while IFS= read -r -d '' file; do
    entry_path="$PWD/$file"
    [[ $entry_path == "$files" || $entry_path == "$blob" ]] && continue
    case "$file" in
        build/*|build-*/*|dist/*|Testing/*|notes-private/*) continue ;;
    esac
    if has_symlink_component "$file"; then fail 'symlink not allowed'; continue; fi
    if [[ -d "$file" ]]; then fail 'embedded repository not allowed'; continue; fi
    [[ -f "$file" && ! -L "$file" && ! -p "$file" ]] || continue
    if read_regular_file "$file"; then scan "$blob"; else fail 'working-tree file read failed or timed out'; fi
done <"$files"
(( count > 0 )) || { echo 'check-clean: empty file list' >&2; exit 1; }
(( status == 0 )) || exit 1
echo 'check-clean: clean'
