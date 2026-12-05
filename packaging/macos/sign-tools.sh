#!/bin/bash

# Signs and notarizes a tools package zip that build-package.sh made with
# XWA_MACOS_BUILD_TOOLS=1 and ad-hoc signatures. The release workflow runs it
# in its signing job, and a maintainer can run it on a Mac. It signs the
# programs and libraries with a Developer ID identity, puts the signed files
# in the Blender add-on, zips the folder again and sends it to the notary
# service. A zip can't hold the notarization ticket, so macOS checks each
# program online the first time it runs.
#
# Usage:
#   sign-tools.sh <input-zip> [output-zip]
#
# output-zip defaults to rewriting the input in place.
#
# Required environment: the same as sign-package.sh's.
#   XWA_MACOS_SIGN_IDENTITY   Developer ID Application identity
#   XWA_MACOS_NOTARY_PROFILE  notarytool keychain profile, or an App Store
#                             Connect API key in XWA_MACOS_NOTARY_KEY (path
#                             to the .p8 file), _KEY_ID and _ISSUER, or an
#                             Apple ID in XWA_MACOS_NOTARY_APPLE_ID, _TEAM_ID
#                             and _PASSWORD

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "Usage: sign-tools.sh <input-zip> [output-zip]" >&2
    exit 2
fi

input_zip="$1"
output_zip="${2:-${input_zip}}"

sign_identity="${XWA_MACOS_SIGN_IDENTITY:--}"
notary_profile="${XWA_MACOS_NOTARY_PROFILE:-}"
notary_apple_id="${XWA_MACOS_NOTARY_APPLE_ID:-}"
notary_team_id="${XWA_MACOS_NOTARY_TEAM_ID:-}"
notary_password="${XWA_MACOS_NOTARY_PASSWORD:-}"
notary_key="${XWA_MACOS_NOTARY_KEY:-}"
notary_key_id="${XWA_MACOS_NOTARY_KEY_ID:-}"
notary_issuer="${XWA_MACOS_NOTARY_ISSUER:-}"

work_root="$(mktemp -d "${TMPDIR:-/tmp}/openxwa-sign-tools.XXXXXX")"

source "${script_dir}/common.sh"

trap 'rm -rf "${work_root}"' EXIT

main() {
    local folders=()
    local folder
    local signed_zip="${work_root}/signed.zip"

    for command in codesign ditto file python3 xcrun; do
        require_command "${command}"
    done

    resolve_notary_arguments

    if [[ "${sign_identity}" == "-" ]]; then
        echo "XWA_MACOS_SIGN_IDENTITY must name a Developer ID identity" >&2
        exit 1
    fi
    if [[ "${notarize_enabled}" -ne 1 ]]; then
        echo "Notarization credentials are required: set" >&2
        echo "XWA_MACOS_NOTARY_PROFILE, the XWA_MACOS_NOTARY_KEY variables," >&2
        echo "or the XWA_MACOS_NOTARY_APPLE_ID variables" >&2
        exit 1
    fi
    if [[ ! -f "${input_zip}" ]]; then
        echo "Input zip not found: ${input_zip}" >&2
        exit 1
    fi

    mkdir -p "${work_root}/unpacked"
    ditto -x -k "${input_zip}" "${work_root}/unpacked"
    for folder in "${work_root}/unpacked"/*; do
        if [[ -d "${folder}" ]]; then
            folders+=("${folder}")
        fi
    done
    if [[ "${#folders[@]}" -ne 1 ]]; then
        echo "${input_zip} must hold one folder, the tools package" >&2
        exit 1
    fi
    folder="${folders[0]}"

    sign_tools "${folder}"
    ditto -c -k --keepParent "${folder}" "${signed_zip}"
    notarize_tools "${signed_zip}"
    mv "${signed_zip}" "${output_zip}"

    echo "Created ${output_zip}"
}

main "$@"
