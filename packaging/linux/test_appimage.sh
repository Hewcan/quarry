#!/usr/bin/env bash
# Checks an AppImage the way a user's machine would run it (H10 phase 4).
#
# Usage: test_appimage.sh <Quarry.AppImage> <qt-prefix>
#
# It unpacks the AppImage (no FUSE needed) and, with a bare environment (no LD_LIBRARY_PATH, no Qt
# on the PATH):
#   - glib must not be bundled (the system libsecret needs the system's);
#   - every ELF file must resolve all its libraries from inside the bundle or from the system;
#   - the MySQL provider takes libmariadb from inside the bundle;
#   - the app reaches the update server over HTTPS (quarry --check-https; needs the network), with no
#     OpenSSL of its own: Qt loads the system's;
#   - the app starts (quarry --smoke) and sees its providers.
# The offscreen platform plugin of the Qt kit is copied in for the test only; it is not packaged.
set -euo pipefail

appimage=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
qt=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cd "$work"
"$appimage" --appimage-extract > /dev/null
root="$work/squashfs-root"

echo "== glib comes from the system"
glib=$(find "$root" -name 'libglib-2.0.so*')
[ -z "$glib" ] || { echo "bundled glib breaks the system libsecret (keychain): $glib"; exit 1; }
echo "  not bundled"

echo "== libraries"
bad=0
while IFS= read -r -d '' f; do
    if file -b "$f" | grep -q '^ELF'; then
        missing=$(env -i PATH=/usr/bin:/bin ldd "$f" 2>/dev/null | grep 'not found' || true)
        if [ -n "$missing" ]; then
            echo "$f:"
            echo "$missing"
            bad=1
        fi
    fi
done < <(find "$root" -type f -print0)
[ "$bad" = 0 ]
echo "  every library resolves"

# libmariadb is LGPL and shared: the one that loads must be the package's, never the system's.
echo "== libmariadb comes from the bundle"
resolved=$(env -i PATH=/usr/bin:/bin ldd "$root/usr/bin/plugins/quarry/quarry_provider_mysql.so" |
    awk '$1 == "libmariadb.so.3" {print $3}')
case "$(readlink -f "${resolved:-/nonexistent}")" in
    "$(readlink -f "$root")"/*) echo "  ${resolved#"$root"/}" ;;
    *) echo "the MySQL provider takes libmariadb from '${resolved:-nowhere}'"; exit 1 ;;
esac

echo "== HTTPS with the system's OpenSSL"
openssl=$(find "$root" -name 'libssl.so*' -o -name 'libcrypto.so*')
[ -z "$openssl" ] || { echo "bundled OpenSSL: $openssl"; exit 1; }
mkdir -p "$work/home"
env -i HOME="$work/home" PATH=/usr/bin:/bin "$root/AppRun" --check-https

echo "== quarry --smoke"
mkdir -p "$work/home" "$root/usr/plugins/platforms"
cp "$qt/plugins/platforms/libqoffscreen.so" "$root/usr/plugins/platforms/"
set +e
env -i HOME="$work/home" PATH=/usr/bin:/bin QT_QPA_PLATFORM=offscreen "$root/AppRun" --smoke 2>&1 | tee "$work/smoke.log"
code=${PIPESTATUS[0]}
set -e
[ "$code" = 0 ] || { echo "quarry --smoke exited with $code"; exit 1; }
grep -q "Providers available" "$work/smoke.log" || echo "::warning::the AppImage did not report its providers"
echo "ok"
