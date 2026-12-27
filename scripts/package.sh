#!/bin/sh
# Builds the release zip and installer under dist/ (RV-083, RFC-0001 §11.2 M9)
# using a temporary staging folder under build/ that is removed on exit.
#
# What ships is deliberately short: one executable, the manual, the
# licences of the vendored libraries, and the changelog. There is no
# runtime to place beside it — the program imports no DLL of ours — and
# the installer (D-90) is that same folder, put under Program Files. The one DLL in the folder, rubraview_menu.dll, is not loaded by
# the program: Explorer's Windows 11 menu loads it (D-86).
set -eu

# The version comes from the header, the same place the Makefile reads
# it, so the folder and the executable inside it cannot disagree.
version=${1:-$(sed -n 's/^#define RUBRAVIEW_VERSION_STRING "\(.*\)".*/\1/p' include/rubraview/version.h)}
exe="rubraview-v$version.exe"

# Everything a build produces lives under dist/ (owner, 2026-09-11).
# Assemble the bundle in a temporary staging directory under build/ so
# dist/ holds only final release files (no leftover versioned folders).
mkdir -p build
stage_root=$(mktemp -d build/stage-XXXXXX)
trap 'rm -rf "$stage_root"' EXIT
out="$stage_root/rubraview-v$version"

if [ ! -f "dist/$exe" ]; then
  printf '%s\n' "package: dist/$exe is missing — run 'make win64' first" >&2
  exit 1
fi

mkdir -p "$out" "$out/licences"

# Inside the bundle the program is plain `rubraview.exe`: the folder and
# the zip carry the version (owner, 2026-09-29), so a reader's shortcut
# and "open with" survive an update. Only what a reader needs goes in: the
# codec probe and gpu-check.cmd are developer tools, left in tools/.
cp "dist/$exe" "$out/rubraview.exe"
# The same executable on its own, for the release's direct download.
cp "dist/$exe" "dist/rubraview.exe"

# D-86: the Windows 11 menu's two files, beside the program. The DLL is
# built by `make win64`; the package is made here, for this version.
if [ ! -f dist/rubraview_menu.dll ]; then
  printf '%s\n' "package: dist/rubraview_menu.dll is missing — run 'make win64' first" >&2
  exit 1
fi
cp dist/rubraview_menu.dll "$out/rubraview_menu.dll"
# RV-339: Explorer's thumbnails.
[ -f dist/rubraview_thumbs.dll ] && [ -f dist/rubraview_thumbs.exe ] || { printf '%s\n' "package: dist/rubraview_thumbs.dll or .exe is missing — run 'make win64' first" >&2; exit 1; }
cp dist/rubraview_thumbs.dll dist/rubraview_thumbs.exe "$out/"
python3 scripts/make-menu-package.py "$version" "$out/rubraview_menu.msix"

cp docs/manual/rubraview-manual.md "$out/manual.md"
cp docs/manual/rubraview-manual.ko.md "$out/manual.ko.md"   # RV-419
# RV-114: the language packs, files beside the program (none is built in).
mkdir -p "$out/lang"
cp resources/distribution/lang/*.txt "$out/lang/"
cp THIRD_PARTY_NOTICES.md "$out/"
[ -f CHANGELOG.md ] && cp CHANGELOG.md "$out/" || true
[ -f LICENSE ] && cp LICENSE "$out/" || true

# The owner's address as the README writes it (2026-12-23); gen-notices.py does the same for the help window.
own_licence() { sed 's/rubidus@gmail\.com/rubidus [at] gmail.com/' "$1" > "$2"; }
own_licence vendor/proven/LICENSE "$out/licences/proven_c_lib-LICENSE.txt"
own_licence vendor/rubrapack/LICENSE "$out/licences/rubrapack-LICENSE.txt"
cp vendor/fultaarc/LICENSE "$out/licences/fultaarc-LICENSE.txt"
cp vendor/fultaarc/THIRD_PARTY_NOTICES.md "$out/licences/fultaarc-THIRD_PARTY_NOTICES.md"
cp vendor/fultaarc/vendor/lzma/LICENSE.txt "$out/licences/lzma-sdk-LICENSE.txt"
cp vendor/fultaarc/vendor/miniz/LICENSE "$out/licences/miniz-LICENSE.txt"
cp vendor/fultaarc/vendor/bzip2/LICENSE "$out/licences/bzip2-LICENSE.txt"
cp vendor/fultaarc/vendor/zstd/LICENSE "$out/licences/zstd-LICENSE.txt"
cp vendor/libjpeg-turbo/LICENSE.md "$out/licences/libjpeg-turbo-LICENSE.md"
cp vendor/libjpeg-turbo/README.ijg "$out/licences/libjpeg-turbo-README.ijg"


# The check the "no DLL beside it" criterion really needs: list what the
# executable imports, so a new dependency cannot slip in unnoticed.
objdump=${MINGW_PREFIX:-x86_64-w64-mingw32ucrt-}objdump
if command -v "$objdump" >/dev/null 2>&1; then
  "$objdump" -p "dist/$exe" \
    | sed -n 's/^\tDLL Name: //p' | sort > "dist/rubraview-v$version.imports.txt"
  printf '%s\n' "package: imports recorded in dist/rubraview-v$version.imports.txt (beside the bundle, not in it)"
fi

printf '%s\n' "package: staged $out (version $version)"
# The zip, made from the temporary stage so the archive still unpacks as rubraview-v$version/.
zip_out="$(pwd)/dist/rubraview-v$version.zip"
rm -f "$zip_out"
( cd "$stage_root" && \
  python3 -c "import os,sys,zipfile; d,out=sys.argv[1],sys.argv[2]; z=zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED); [z.write(os.path.join(r,f)) for r,_,fs in os.walk(d) for f in sorted(fs)]; z.close()" "rubraview-v$version" "$zip_out" )

# D-90: the installer, from the same folder, with rubrapack
# (https://github.com/rubidus-api/rubrapack/releases — one program, no
# install). RUBRAPACK names it when it is not on the PATH. Without it the
# zip and the executable are still made, and this says the .msi was not.
# R314: without RUBRAPACK, the newest release beside this checkout (scripts/rubrapack-latest.sh), else the PATH's.
rubrapack=${RUBRAPACK:-$(sh scripts/rubrapack-latest.sh bin 2>/dev/null || echo rubrapack)}
msi="dist/rubraview-v$version.msi"
rm -f "$msi"
if command -v "$rubrapack" >/dev/null 2>&1; then
  # RV-124 (owner, 2026-10-17): the installer looks for the Store's copy
  # before a first install ([other-copy.Store]). Its identity is not kept
  # in this repository: RUBRAVIEW_STORE_IDENTITY names the file it is in,
  # as for package-store.sh. Without it the table is left out, and said.
  toml=resources/distribution/rubraview.toml
  if [ -n "${RUBRAVIEW_STORE_IDENTITY:-}" ] && [ -r "$RUBRAVIEW_STORE_IDENTITY" ]; then
    store_name=$(tr -d '\r' < "$RUBRAVIEW_STORE_IDENTITY" | awk -F '\t' '$1 == "Package/Identity/Name" { print $2; exit }')
    store_publisher=$(tr -d '\r' < "$RUBRAVIEW_STORE_IDENTITY" | awk -F '\t' '$1 == "Package/Identity/Publisher" { print $2; exit }')
    [ -n "$store_name" ] && [ -n "$store_publisher" ] || { printf '%s\n' "package: the identity file lacks the name or the publisher" >&2; exit 1; }
    "$rubrapack" build "$toml" -o "$msi" \
        -D "VERSION=$version" -D "STAGE=../../$out" -D "STORE_NAME=$store_name" -D "STORE_PUBLISHER=$store_publisher"
  else
    printf '%s\n' "package: RUBRAVIEW_STORE_IDENTITY not set: this .msi does NOT look for the Store's copy" >&2
    plain=resources/distribution/.rubraview-no-store.toml
    awk '/^\[other-copy\./ { skip = 1; next } /^\[/ { skip = 0 } !skip' "$toml" > "$plain"
    "$rubrapack" build "$plain" -o "$msi" -D "VERSION=$version" -D "STAGE=../../$out"
    rm -f "$plain"
  fi
  "$rubrapack" lint "$msi"
  # An upgrade is checked against the newest installer already here.
  previous=$(ls -1 dist/rubraview-v*.msi 2>/dev/null | grep -v -F "$msi" | sort -V | tail -n 1 || true)
  if [ -n "$previous" ]; then
    "$rubrapack" lint "$msi" --previous "$previous"
    printf '%s\n' "package: $msi upgrades $previous"
  fi
  printf '%s\n' "package: dist/rubraview-v$version.zip, dist/rubraview.exe and $msi are the release"
else
  printf '%s\n' "package: no rubrapack (set RUBRAPACK): $msi was NOT made" >&2
  printf '%s\n' "package: dist/rubraview-v$version.zip and dist/rubraview.exe are the release"
fi
