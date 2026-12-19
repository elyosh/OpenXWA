#!/bin/bash

# Makes an update feed in a local folder, signed with a test key, to try the
# updater without publishing anything.
#
# Usage:
#   make_test_feed.sh <feed folder> [package...]
#
# A package is a Windows .zip or a Linux .tar.xz from build/artifacts, or a
# macOS OpenXWA.app. Without a package, the script only makes the test key
# and prints its public key.
#
# To try an update:
#   1. Run this script without a package to get the public key.
#   2. Build the package to start from with XWA_UPDATE_CHANNEL,
#      XWA_UPDATE_TEST_KEY and a low XWA_BUILD_NUMBER, and install it.
#   3. Build the package to update to with a higher XWA_BUILD_NUMBER.
#   4. Run this script on the second package, with the XWA_VERSION,
#      XWA_BUILD_NUMBER and XWA_UPDATE_CHANNEL that it was built with.
#   5. Start the installed game with the feed folder as its feed address.
#
# Environment:
#   XWA_VERSION          the packages' version (default: the short commit hash)
#   XWA_BUILD_NUMBER     the packages' build number (default: the commit count)
#   XWA_UPDATE_CHANNEL   the packages' channel (default: development)
#   XWA_UPDATE_TEST_KEY_FILE
#                        the private test key (default: build/update-test-key.pem).
#                        It is made when it doesn't exist.
#   OPENSSL              the OpenSSL program, version 3.5 or later (default: openssl)

set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: make_test_feed.sh <feed folder> [package...]" >&2
    exit 2
fi

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "${script_dir}/../.." && pwd)"
feed_dir="$1"
shift

openssl="${OPENSSL:-openssl}"
key="${XWA_UPDATE_TEST_KEY_FILE:-${repo_root}/build/update-test-key.pem}"
channel="${XWA_UPDATE_CHANNEL:-development}"
version="${XWA_VERSION:-$(git -C "${repo_root}" rev-parse --short HEAD)}"
build_number="${XWA_BUILD_NUMBER:-$(git -C "${repo_root}" rev-list --count HEAD)}"

if [[ ! -f "${key}" ]]; then
    mkdir -p "$(dirname "${key}")"
    "${openssl}" genpkey -algorithm SLH-DSA-SHA2-192s -out "${key}"
fi
if ! "${openssl}" pkey -in "${key}" -noout -text | grep -q "SLH-DSA-SHA2-192s"; then
    echo "${key} isn't an SLH-DSA-SHA2-192s key. Delete it, and this script makes a new one." >&2
    exit 2
fi
# The last 48 bytes of the DER form are the key itself.
public_key="$("${openssl}" pkey -in "${key}" -pubout -outform DER | tail -c 48 | od -An -v -tx1 | tr -d ' \n')"
echo "Test key: ${key}"
echo "Build the packages with XWA_UPDATE_TEST_KEY=${public_key}"
if [[ $# -eq 0 ]]; then
    exit 0
fi

work="$(mktemp -d "${TMPDIR:-/tmp}/openxwa-test-feed.XXXXXX")"
trap 'rm -rf "${work}"' EXIT
mkdir -p "${feed_dir}"

package_arguments=()
for package in "$@"; do
    case "$(basename "${package}")" in
        *.app) platform=macos-arm64 ;;
        *windows-x86_64*.zip) platform=windows-x86_64 ;;
        *linux-x86_64*.tar.xz) platform=linux-x86_64 ;;
        *) echo "Can't tell the platform of ${package} from its name" >&2; exit 2 ;;
    esac
    name="openxwa-${version}-${platform}-update.tar"
    python3 "${script_dir}/make_update_tar.py" "${package}" "${work}/${name}"
    zstd -19 -T0 -q -f "${work}/${name}" -o "${feed_dir}/${name}.zst"
    package_arguments+=(--package "${platform}" "${feed_dir}/${name}.zst")
done

# The game takes a package from the feed's folder by its file name, so the
# rest of this address is never used.
python3 "${script_dir}/make_feed.py" --channel "${channel}" --version "${version}" \
    --build "${build_number}" --download-url https://localhost/ \
    "${package_arguments[@]}" --output "${work}/feed.json"

# The feed is the signature in base64 on the first line, then the signed text.
"${openssl}" pkeyutl -sign -inkey "${key}" -in "${work}/feed.json" -out "${work}/feed.sig"
{
    "${openssl}" base64 -A -in "${work}/feed.sig"
    echo
    cat "${work}/feed.json"
} > "${feed_dir}/${channel}"

echo "Wrote the ${channel} feed for ${version} (build ${build_number}) to ${feed_dir}"
