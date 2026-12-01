#!/usr/bin/env bash
set -euo pipefail

# Snapshot the committed sources so makepkg and clean chroots use the same tree.
root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
commit=$(git -C "$root" rev-parse HEAD)
version=$(git -C "$root" show "$commit:CMakeLists.txt" |
  sed -nE 's/^set\(TESTO_VERSION "([0-9]+(\.[0-9]+)*)"\)$/\1/p')
[[ -n $version ]] || { echo 'Cannot read TESTO_VERSION' >&2; exit 1; }
out=$(mktemp -d "${1:?Usage: prepare.sh OUTPUT_PARENT}/testo-arch.XXXXXXXX")
archive="$out/testo-$version.tar.gz"
git -C "$root" archive --prefix="testo-$version/" "$commit" | gzip -n > "$archive"
digest=$(sha256sum < "$archive")
sed -e "s/@VERSION@/$version/g" -e "s/@SHA256@/${digest%% *}/g" \
  "$root/ci/arch/PKGBUILD.in" > "$out/PKGBUILD"
echo "$out"
