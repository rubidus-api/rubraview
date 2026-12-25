#!/bin/sh
# Builds dist/rubraview-v<version>-store.msix, the package uploaded to the
# Microsoft Store (D-122), with rubrapack from dist/rubraview-v<version>.zip
# (run `make package` first).
#
# The package's identity is Partner Center's (Product identity), read from
# the file RUBRAVIEW_STORE_IDENTITY names: three lines, a name, a tab, the
# value -
#   Package/Identity/Name
#   Package/Identity/Publisher
#   Package/Properties/PublisherDisplayName
# The values are not kept in the repository and are not printed here.
#
# The Store refuses a version whose first part is 0, and keeps the fourth
# for itself: from 1.0 the package's version is the program's (1.0.0 is
# 1.0.0.0 in the Store, D-147); a 0.x one has its first part one higher
# (0.0.70 was 1.0.70.0).
set -eu

version=${1:-$(sed -n 's/^#define RUBRAVIEW_VERSION_STRING "\(.*\)".*/\1/p' include/rubraview/version.h)}
zip_in="dist/rubraview-v$version.zip"
out="dist/rubraview-v$version-store.msix"
# R314: without RUBRAPACK, the newest release beside this checkout (scripts/rubrapack-latest.sh), else the PATH's.
rubrapack=${RUBRAPACK:-$(sh scripts/rubrapack-latest.sh bin 2>/dev/null || echo rubrapack)}

fail() { printf '%s\n' "package-store: $1" >&2; exit 1; }

[ -f "$zip_in" ] || fail "$zip_in is missing - run 'make package' first"
command -v "$rubrapack" >/dev/null 2>&1 || fail "no rubrapack (set RUBRAPACK)"
[ -n "${RUBRAVIEW_STORE_IDENTITY:-}" ] || fail "RUBRAVIEW_STORE_IDENTITY names no file"
[ -r "$RUBRAVIEW_STORE_IDENTITY" ] || fail "the file RUBRAVIEW_STORE_IDENTITY names cannot be read"

mkdir -p build
stage_root=$(mktemp -d build/store-stage-XXXXXX)
trap 'rm -rf "$stage_root"' EXIT
python3 -c "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$zip_in" "$stage_root"
stage="$stage_root/rubraview-v$version"
[ -f "$stage/rubraview.exe" ] || fail "$zip_in does not hold rubraview-v$version/rubraview.exe"

field() {
  tr -d '\r' < "$RUBRAVIEW_STORE_IDENTITY" | awk -F '\t' -v key="$1" '$1 == key { print $2; exit }'
}
name=$(field Package/Identity/Name)
publisher=$(field Package/Identity/Publisher)
publisher_name=$(field Package/Properties/PublisherDisplayName)
[ -n "$name" ] && [ -n "$publisher" ] && [ -n "$publisher_name" ] \
  || fail "the identity file lacks one of the three values"

major=${version%%.*}
if [ "$major" -ge 1 ]; then
  store_version=$version
else
  store_version="$((major + 1)).${version#*.}"
fi

python3 scripts/check-store.py
rm -f "$out"
"$rubrapack" build resources/distribution/rubraview-store.toml -o "$out" \
    -D "VERSION=$store_version" -D "STAGE=../../$stage" \
    -D "STORE_NAME=$name" -D "STORE_PUBLISHER=$publisher" -D "STORE_PUBLISHER_NAME=$publisher_name"
"$rubrapack" lint "$out"
printf '%s\n' "package-store: $out (version $store_version.0 in the Store; not signed - the Store signs it)"
# The Store listing's words (Partner Center's fields) beside the package.
if [ -f ops/store/listing.en.md ]; then
  cat ops/store/listing.en.md ops/store/listing.ko.md > "dist/rubraview-v$version-store.txt"
  printf '%s\n' "package-store: dist/rubraview-v$version-store.txt (the listing's words for Partner Center)"
fi
