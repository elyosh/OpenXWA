#!/bin/bash

# Makes the update packages of one build and its signed feed, ready to
# publish. The workflows run it with the key of a channel, and
# make_test_feed.sh runs it with a test key.
#
# Usage:
#   make_signed_feed.sh <feed file> <private key file> <package>...
#
# A package is one of:
#   - a Windows .zip or a Linux .tar.xz, as the package builds make them;
#   - a macOS OpenXWA.app;
#   - the macOS -update.tar that the macOS packaging scripts write.
# For each package, the script writes
# openxwa-<version>-<platform>-update.tar.zst in the feed file's folder. A
# platform without a package gets no update.
#
# The script refuses a key that the builds of this checkout don't expect for
# the channel (src/xwa_app/update_keys.h): the stable or the backup key for
# the stable feed, and the development key for the development feed. Builds
# also accept the other two keys for the development feed, but nothing should
# sign it with them.
#
# Environment:
#   XWA_VERSION              the packages' version (required)
#   XWA_BUILD_NUMBER         the packages' build number (required)
#   XWA_UPDATE_CHANNEL       the packages' channel: stable or development (required)
#   XWA_UPDATE_DOWNLOAD_URL  the address of the folder where the update
#                            packages will be published, ending with / (required)
#   XWA_UPDATE_NOTES         a text file with one note on each line
#   XWA_UPDATE_NOTES_URL     the address of the page with the full notes
#   XWA_UPDATE_TEST_KEY      a public key that is also accepted for the channel,
#                            as with the build option of the same name
#   OPENSSL                  the OpenSSL program, version 3.5 or later (default: openssl)

set -euo pipefail

if [[ $# -lt 3 ]]; then
    echo "Usage: make_signed_feed.sh <feed file> <private key file> <package>..." >&2
    exit 2
fi

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "${script_dir}/../.." && pwd)"
feed_file="$1"
key="$2"
shift 2

openssl="${OPENSSL:-openssl}"
version="${XWA_VERSION:?}"
build_number="${XWA_BUILD_NUMBER:?}"
channel="${XWA_UPDATE_CHANNEL:?}"
download_url="${XWA_UPDATE_DOWNLOAD_URL:?}"

# A signature is 16,224 bytes, and the game reads a feed of up to 64 KiB.
signature_size=16224
max_feed_size=65536

work="$(mktemp -d "${TMPDIR:-/tmp}/openxwa-feed.XXXXXX")"
trap 'rm -rf "${work}"' EXIT
feed_dir="$(dirname "${feed_file}")"
mkdir -p "${feed_dir}"

# Prints a key of update_keys.h. A definition can continue on the next line.
header_key() {
    tr -d '\\\n' < "${repo_root}/src/xwa_app/update_keys.h" |
        sed -n "s/.*#define XWA_UPDATE_KEY_$1[[:space:]]*\"\([0-9a-fA-F]*\)\".*/\1/p"
}

"${openssl}" pkey -in "${key}" -pubout -out "${work}/public.pem"
algorithm="$("${openssl}" pkey -pubin -in "${work}/public.pem" -noout -text)"
if [[ "${algorithm}" != *SLH-DSA-SHA2-192s* ]]; then
    echo "${key} isn't an SLH-DSA-SHA2-192s key" >&2
    exit 2
fi
# The last 48 bytes of the DER form are the key itself.
public_key="$("${openssl}" pkey -pubin -in "${work}/public.pem" -outform DER |
    tail -c 48 | od -An -v -tx1 | tr -d ' \n')"

case "${channel}" in
    stable) expected="$(header_key STABLE) $(header_key BACKUP)" ;;
    development) expected="$(header_key DEVELOPMENT)" ;;
    *) echo "XWA_UPDATE_CHANNEL must be stable or development" >&2; exit 2 ;;
esac
expected="$(tr 'A-F' 'a-f' <<<"${expected} ${XWA_UPDATE_TEST_KEY:-}")"
case " ${expected} " in
    *" ${public_key} "*) ;;
    *)
        echo "The builds don't expect this key for the ${channel} feed." >&2
        echo "Its public key is ${public_key}" >&2
        exit 1
        ;;
esac

package_arguments=()
for package in "$@"; do
    if [[ ! -e "${package}" ]]; then
        echo "Package not found: ${package}" >&2
        exit 1
    fi
    case "$(basename "${package}")" in
        *.app|*macos-arm64-update.tar) platform=macos-arm64 ;;
        *windows-x86_64*.zip) platform=windows-x86_64 ;;
        *linux-x86_64*.tar.xz) platform=linux-x86_64 ;;
        *) echo "Can't tell the platform of ${package} from its name" >&2; exit 2 ;;
    esac
    name="openxwa-${version}-${platform}-update.tar"
    if [[ "${package}" == *.tar ]]; then
        cp "${package}" "${work}/${name}"
    else
        python3 "${script_dir}/make_update_tar.py" "${package}" "${work}/${name}"
    fi
    zstd -19 -T0 -q -f "${work}/${name}" -o "${feed_dir}/${name}.zst"
    package_arguments+=(--package "${platform}" "${feed_dir}/${name}.zst")
done

feed_arguments=()
if [[ -n "${XWA_UPDATE_NOTES:-}" ]]; then
    feed_arguments+=(--notes "${XWA_UPDATE_NOTES}")
fi
python3 "${script_dir}/make_feed.py" --channel "${channel}" --version "${version}" \
    --build "${build_number}" --download-url "${download_url}" \
    --notes-url "${XWA_UPDATE_NOTES_URL:-}" ${feed_arguments[@]+"${feed_arguments[@]}"} \
    "${package_arguments[@]}" --output "${work}/feed.json"

# The feed is the signature in base64 on the first line, then the signed text.
"${openssl}" pkeyutl -sign -inkey "${key}" -in "${work}/feed.json" -out "${work}/feed.sig"
"${openssl}" pkeyutl -verify -pubin -inkey "${work}/public.pem" -in "${work}/feed.json" \
    -sigfile "${work}/feed.sig" >/dev/null
if [[ "$(wc -c < "${work}/feed.sig")" -ne "${signature_size}" ]]; then
    echo "The signature doesn't have ${signature_size} bytes" >&2
    exit 1
fi
{
    "${openssl}" base64 -A -in "${work}/feed.sig"
    echo
    cat "${work}/feed.json"
} > "${work}/feed"
if [[ "$(wc -c < "${work}/feed")" -gt "${max_feed_size}" ]]; then
    echo "The feed is larger than ${max_feed_size} bytes, which is the most that the game reads" >&2
    exit 1
fi
mv "${work}/feed" "${feed_file}"

echo "Wrote the ${channel} feed for ${version} (build ${build_number}) to ${feed_file}"
