#!/bin/bash

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "${script_dir}/../.." && pwd)"

# The versions and patches of aeron's dependencies; the variables build
# another version.
dependency_dir="${repo_root}/aeron/packaging/dependencies"
sdl_version="${SDL_VERSION:-$(cat "${dependency_dir}/sdl/version")}"
zstd_version="${ZSTD_VERSION:-$(cat "${dependency_dir}/zstd/version")}"
ffmpeg_version="${FFMPEG_VERSION:-$(cat "${dependency_dir}/ffmpeg/version")}"
shadercross_commit="${SHADERCROSS_COMMIT:-$(cat "${dependency_dir}/shadercross/version")}"
deployment_target="${XWA_MACOS_DEPLOYMENT_TARGET:-13.0}"
architecture="${XWA_MACOS_ARCHITECTURE:-$(uname -m)}"
application_version="${XWA_VERSION:-0.0.0-dev}"
# What the updater needs to know about the build (CMakeLists.txt). A build
# without a channel doesn't update itself.
update_channel="${XWA_UPDATE_CHANNEL:-}"
build_number="${XWA_BUILD_NUMBER:-0}"
update_test_key="${XWA_UPDATE_TEST_KEY:-}"
# The bundle's CFBundleVersion is the build number when there is one.
if [[ "${build_number}" != 0 ]]; then
    build_version="${XWA_MACOS_BUILD_VERSION:-${build_number}}"
else
    build_version="${XWA_MACOS_BUILD_VERSION:-1}"
fi
build_type="${XWA_BUILD_TYPE:-Release}"
tools_enabled="${XWA_MACOS_BUILD_TOOLS:-0}"
bundle_identifier="${XWA_MACOS_BUNDLE_IDENTIFIER:-org.openxwa.openxwa}"
sign_identity="${XWA_MACOS_SIGN_IDENTITY:--}"
notary_profile="${XWA_MACOS_NOTARY_PROFILE:-}"
notary_apple_id="${XWA_MACOS_NOTARY_APPLE_ID:-}"
notary_team_id="${XWA_MACOS_NOTARY_TEAM_ID:-}"
notary_password="${XWA_MACOS_NOTARY_PASSWORD:-}"
notary_key="${XWA_MACOS_NOTARY_KEY:-}"
notary_key_id="${XWA_MACOS_NOTARY_KEY_ID:-}"
notary_issuer="${XWA_MACOS_NOTARY_ISSUER:-}"

# The Debug variant packages an OpenXWA.dSYM debug-symbol bundle beside the
# application. Dependencies are always built in Release mode; only OpenXWA
# changes configuration, so both variants share the dependency and shader-tool
# build trees.
case "${build_type}" in
    Release) build_variant=release ;;
    Debug) build_variant=debug ;;
    *) echo "XWA_BUILD_TYPE must be Release or Debug" >&2; exit 2 ;;
esac
if [[ -n "${update_channel}" && "${build_type}" != Release ]]; then
    echo "A Debug package doesn't update itself: leave XWA_UPDATE_CHANNEL empty" >&2
    exit 2
fi

work_root="${XWA_MACOS_BUILD_ROOT:-${repo_root}/build/cache/macos-${architecture}}"
artifact_dir="${XWA_MACOS_ARTIFACT_DIR:-${repo_root}/build/artifacts}"
source_root="${work_root}/sources"
dependency_prefix="${work_root}/dependencies"
tool_prefix="${work_root}/tools"
build_root="${work_root}/build"
stage_root="${work_root}/stage-${build_variant}"
application="${stage_root}/OpenXWA.app"
dmg="${artifact_dir}/openxwa-${application_version}-macos-${architecture}-${build_variant}.dmg"
update_tar="${artifact_dir}/openxwa-${application_version}-macos-${architecture}-update.tar"
dmg_volume_name="OpenXWA"
dmg_extras="${script_dir}/dmg"
dsym_bundle=""
ispc_kernel_dir=""
tools_name="openxwa-${application_version}-tools-macos-${architecture}"
tools_stage="${work_root}/tools-stage"
tools_zip="${artifact_dir}/${tools_name}.zip"

jobs=""
# Set in main: the SDK that xcrun reports. Its path is the MacOSX.sdk link,
# which stays the same when Xcode updates, so the cached build trees don't
# keep a versioned SDK path that the update removed.
sdk_path=""

# Shared signing, notarization, and DMG helpers.
source "${script_dir}/common.sh"

clone_tag() {
    local repository="$1"
    local tag="$2"
    local destination="$3"

    if [[ ! -d "${destination}/.git" ]]; then
        if [[ -e "${destination}" ]]; then
            echo "Source path exists but is not a Git checkout: ${destination}" >&2
            exit 1
        fi
        git clone --branch "${tag}" --depth 1 "${repository}" "${destination}"
    fi
}

# Applies aeron's patches for a dependency to its cached checkout. The
# checkout is reset first, so that the patches always apply to the pristine
# source; a stamp beside it records the patches, to skip this when they
# haven't changed.
apply_dependency_patches() {
    local dependency="$1"
    local destination="$2"
    local stamp="${destination}.aeron-patches"
    local key

    key="$(cat "${dependency_dir}/${dependency}"/*.patch 2>/dev/null | shasum -a 256 | cut -d ' ' -f 1)"
    if [[ -f "${stamp}" && "$(cat "${stamp}")" == "${key}" ]]; then
        return
    fi
    git -C "${destination}" reset --hard --quiet
    git -C "${destination}" clean -fd --quiet
    "${dependency_dir}/apply-patches.sh" "${dependency_dir}/${dependency}" "${destination}"
    echo "${key}" > "${stamp}"
}

prepare_shadercross() {
    local destination="${source_root}/SDL_shadercross"
    local checkout

    if [[ ! -d "${destination}/.git" ]]; then
        if [[ -e "${destination}" ]]; then
            echo "Source path exists but is not a Git checkout: ${destination}" >&2
            exit 1
        fi
        git clone https://github.com/libsdl-org/SDL_shadercross.git "${destination}"
        git -C "${destination}" checkout "${shadercross_commit}"
    fi

    checkout="$(git -C "${destination}" rev-parse HEAD)"
    if [[ "${checkout}" != "${shadercross_commit}" ]]; then
        echo "SDL_shadercross checkout is ${checkout}, expected ${shadercross_commit}" >&2
        exit 1
    fi

    apply_dependency_patches shadercross "${destination}"

    git -C "${destination}" submodule update --init --recursive
}

build_dependencies() {
    local common_cmake=(
        -G Ninja
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_OSX_ARCHITECTURES=${architecture}"
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${deployment_target}"
        "-DCMAKE_OSX_SYSROOT=${sdk_path}"
    )

    clone_tag https://github.com/facebook/zstd.git \
        "v${zstd_version}" "${source_root}/zstd-${zstd_version}"
    clone_tag https://github.com/FFmpeg/FFmpeg.git \
        "n${ffmpeg_version}" "${source_root}/FFmpeg-${ffmpeg_version}"

    # build-sdl.sh clones SDL at aeron's pinned version, applies aeron's
    # patches, and builds and installs it.
    SDL_VERSION="${sdl_version}" CMAKE_BUILD_PARALLEL_LEVEL="${jobs}" \
        "${dependency_dir}/build-sdl.sh" \
        --source "${source_root}/SDL-${sdl_version}" \
        --build "${build_root}/sdl" \
        "${dependency_prefix}" \
        "${common_cmake[@]}" \
        -DSDL_HIDAPI_LIBUSB=OFF

    cmake -S "${source_root}/zstd-${zstd_version}/build/cmake" \
        -B "${build_root}/zstd" \
        "${common_cmake[@]}" \
        "-DCMAKE_INSTALL_PREFIX=${dependency_prefix}" \
        -DZSTD_BUILD_PROGRAMS=OFF \
        -DZSTD_BUILD_SHARED=ON \
        -DZSTD_BUILD_STATIC=ON \
        -DZSTD_BUILD_TESTS=OFF
    cmake --build "${build_root}/zstd" --parallel "${jobs}"
    cmake --install "${build_root}/zstd"

    mkdir -p "${build_root}/ffmpeg"
    (
        cd "${build_root}/ffmpeg"
        "${source_root}/FFmpeg-${ffmpeg_version}/configure" \
            "--prefix=${dependency_prefix}" \
            --target-os=darwin \
            "--arch=${architecture}" \
            --cc=clang \
            --cxx=clang++ \
            --disable-autodetect \
            --disable-avdevice \
            --disable-avfilter \
            --disable-debug \
            --disable-doc \
            --disable-everything \
            --disable-network \
            --disable-programs \
            --disable-static \
            --enable-bsf=vp9_superframe_split \
            --enable-decoder=aac \
            --enable-decoder=adpcm_vima \
            --enable-decoder=h264 \
            --enable-decoder=mp3float \
            --enable-decoder=sanm \
            --enable-decoder=vp9 \
            --enable-demuxer=matroska \
            --enable-demuxer=mov \
            --enable-demuxer=smush \
            --enable-parser=aac \
            --enable-parser=h264 \
            --enable-parser=mpegaudio \
            --enable-parser=vp9 \
            --enable-pic \
            --enable-pthreads \
            --enable-shared \
            "--extra-cflags=-arch ${architecture} -mmacosx-version-min=${deployment_target}" \
            "--extra-ldflags=-arch ${architecture} -mmacosx-version-min=${deployment_target}"
        make -j"${jobs}"
        make install
    )
}

build_shadercross() {
    prepare_shadercross

    # LLVM_APPEND_VC_REV makes the vendored DXC configure run git describe,
    # which can fail transiently (5-second timeout) and change the generated
    # version headers, forcing a full DXC rebuild despite warm build trees.
    cmake -S "${source_root}/SDL_shadercross" \
        -B "${build_root}/shadercross" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_INSTALL_PREFIX=${tool_prefix}" \
        "-DCMAKE_PREFIX_PATH=${dependency_prefix}" \
        "-DCMAKE_OSX_ARCHITECTURES=${architecture}" \
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${deployment_target}" \
        "-DCMAKE_OSX_SYSROOT=${sdk_path}" \
        -DLLVM_APPEND_VC_REV=OFF \
        -DSDLSHADERCROSS_CLI=ON \
        -DSDLSHADERCROSS_DXC=ON \
        -DSDLSHADERCROSS_INSTALL=ON \
        -DSDLSHADERCROSS_INSTALL_RUNTIME=OFF \
        -DSDLSHADERCROSS_SHARED=ON \
        -DSDLSHADERCROSS_SPIRVCROSS_SHARED=ON \
        -DSDLSHADERCROSS_STATIC=OFF \
        -DSDLSHADERCROSS_VENDORED=ON
    cmake --build "${build_root}/shadercross" --parallel "${jobs}"
    cmake --install "${build_root}/shadercross"
}

# The ISPC texture compressor kernel takes minutes to compile, and it only
# changes with kernel.ispc, ispc_kernel.cmake and the ISPC version. It is
# compiled into a folder named after them, which CI keeps between runs, and
# the folders of other versions are deleted.
build_ispc_kernel() {
    local key
    key="$({ cat "${repo_root}/aeron/third_party/ispc_texcomp/kernel.ispc" \
        "${repo_root}/aeron/tools/imgbake/ispc_kernel.cmake"; ispc --version; } |
        shasum -a 256 | cut -c1-16)"
    ispc_kernel_dir="${work_root}/ispc-kernel/${key}"
    if [[ ! -d "${ispc_kernel_dir}" ]]; then
        cmake -E remove_directory "${ispc_kernel_dir}.partial"
        cmake "-DISPC=$(command -v ispc)" -DSYSTEM=Darwin "-DPROCESSOR=${architecture}" \
            -DEXTENSION=.o "-DOUT=${ispc_kernel_dir}.partial" \
            -P "${repo_root}/aeron/tools/imgbake/ispc_kernel.cmake"
        mv "${ispc_kernel_dir}.partial" "${ispc_kernel_dir}"
    fi
    find "${work_root}/ispc-kernel" -mindepth 1 -maxdepth 1 ! -name "${key}" -exec rm -rf {} +
}

# OpenXWA, with the mod importer. The importer is built from the tool
# libraries, so the tools are on, and their BC6H encoder needs the ISPC
# kernel.
build_application() {
    export PKG_CONFIG_PATH="${dependency_prefix}/lib/pkgconfig"

    cmake -S "${repo_root}" \
        -B "${build_root}/xwa-${build_variant}" \
        -G Ninja \
        "-DAERON_ALLOW_OTHER_SDL=${SDL_VERSION:+ON}" \
        "-DCMAKE_BUILD_TYPE=${build_type}" \
        "-DCMAKE_INSTALL_PREFIX=${stage_root}" \
        "-DCMAKE_PREFIX_PATH=${dependency_prefix}" \
        "-DCMAKE_OSX_ARCHITECTURES=${architecture}" \
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${deployment_target}" \
        "-DCMAKE_OSX_SYSROOT=${sdk_path}" \
        "-DAERON_SHADERCROSS_EXECUTABLE=${build_root}/shadercross/shadercross" \
        "-DAERON_ISPC_KERNEL_DIR=${ispc_kernel_dir}" \
        -DXWA_BUILD_TOOLS=ON \
        "-DXWA_MACOS_BUILD_VERSION=${build_version}" \
        "-DXWA_MACOS_BUNDLE_IDENTIFIER=${bundle_identifier}" \
        "-DXWA_VERSION=${application_version}" \
        "-DXWA_UPDATE_CHANNEL=${update_channel}" \
        "-DXWA_BUILD_NUMBER=${build_number}" \
        "-DXWA_UPDATE_TEST_KEY=${update_test_key}"
    cmake --build "${build_root}/xwa-${build_variant}" --target xwa --parallel "${jobs}"

    cmake -E remove_directory "${stage_root}"
    cmake --install "${build_root}/xwa-${build_variant}"

    # On Apple platforms DWARF stays in the object files; a distributable
    # debug package needs the linked debug info extracted into a dSYM bundle.
    if [[ "${build_type}" == Debug ]]; then
        dsym_bundle="${stage_root}/OpenXWA.dSYM"
        dsymutil "${application}/Contents/MacOS/OpenXWA" -o "${dsym_bundle}"
    fi
}

# Builds aeron_gltf_cook and opt2gltf for the tools package and its Blender
# add-on, with the game's dependencies. They link zstd's static library
# (aeron/tools/gltf_cook/CMakeLists.txt). They still load SDL, which aeron's
# libraries call, so the package puts SDL next to them.
build_cooker() {
    local cooker="${build_root}/cooker-${architecture}"
    local tool

    cmake -S "${repo_root}/aeron" \
        -B "${cooker}" \
        -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_OSX_ARCHITECTURES=${architecture}" \
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${deployment_target}" \
        "-DCMAKE_OSX_SYSROOT=${sdk_path}" \
        "-DAERON_ALLOW_OTHER_SDL=${SDL_VERSION:+ON}" \
        "-DCMAKE_PREFIX_PATH=${dependency_prefix}" \
        "-DAERON_SHADERCROSS_EXECUTABLE=${build_root}/shadercross/shadercross" \
        "-DAERON_ISPC_KERNEL_DIR=${ispc_kernel_dir}" \
        -DAERON_BUILD_TOOLS=ON \
        -DAERON_ENABLE_VIDEO=OFF \
        -DAERON_GLTF_COOK_STANDALONE=ON
    cmake --build "${cooker}" --target aeron_gltf_cook opt2gltf --parallel "${jobs}"

    for tool in aeron_gltf_cook opt2gltf; do
        if otool -L "${cooker}/${tool}" | tail -n +2 |
                grep -v -E '^[[:space:]]+(/usr/lib/|@rpath/libSDL3\.0\.dylib)'; then
            echo "${tool} links libraries other than the system's and SDL" >&2
            exit 1
        fi
    done
}

# Makes the tools package (with XWA_MACOS_BUILD_TOOLS=1, in Release builds):
# the tools from the game build and the cooker, with SDL and zstd in lib/,
# the shaders and the Blender add-on (packaging/tools/stage_tools.py).
build_tools() {
    local build="${build_root}/xwa-${build_variant}"
    local cooker="${build_root}/cooker-${architecture}"
    local folder="${tools_stage}/${tools_name}"
    local program
    local rpath
    local rpaths
    local item
    local invalid=0

    cmake --build "${build}" --target effect_bake environment_bake xwa_image_cook xwa_mod_import \
        --parallel "${jobs}"
    build_cooker

    rm -rf "${tools_stage}"
    mkdir -p "${tools_stage}"
    python3 "${tools_script}" stage --platform "macos-${architecture}" --out "${folder}" \
        --program "${build}/effect_bake" \
        --program "${build}/environment_bake" \
        --program "${build}/xwa_image_cook" \
        --program "${build}/xwa_mod_import" \
        --program "${cooker}/aeron_gltf_cook" \
        --program "${cooker}/opt2gltf" \
        --library "${dependency_prefix}/lib/libSDL3.0.dylib" \
        --library "${dependency_prefix}/lib/libzstd.1.dylib" \
        --shaders "${build}/shaders" --shader-suffix .msl \
        --license "SDL3=${source_root}/SDL-${sdl_version}/LICENSE.txt" \
        --license "zstd=${source_root}/zstd-${zstd_version}/LICENSE"

    # The build's rpaths point into the dependency prefix. Replaces them, so
    # that the programs look for their libraries in lib/. The cooker and
    # opt2gltf also look in their own folder, where the add-on puts SDL.
    for program in effect_bake environment_bake xwa_image_cook xwa_mod_import aeron_gltf_cook opt2gltf; do
        rpaths=()
        while IFS= read -r rpath; do
            rpaths+=("${rpath}")
        done < <(otool -l "${folder}/${program}" |
            awk '/cmd LC_RPATH/ {
                getline; getline; sub(/^ *path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print
            }')
        for rpath in "${rpaths[@]+"${rpaths[@]}"}"; do
            install_name_tool -delete_rpath "${rpath}" "${folder}/${program}"
        done
        install_name_tool -add_rpath @executable_path/lib "${folder}/${program}"
    done
    for program in aeron_gltf_cook opt2gltf; do
        install_name_tool -add_rpath @executable_path "${folder}/${program}"
    done

    while IFS= read -r item; do
        if file "${item}" | grep -q "Mach-O"; then
            # Skips otool's first line, which is the file's own path.
            if otool -L "${item}" | tail -n +2 |
                    grep -E -q "${dependency_prefix}|${tool_prefix}|${build_root}|/opt/homebrew|/usr/local" ||
                    otool -l "${item}" | grep -A2 "cmd LC_RPATH" | grep " path " |
                    grep -v -q "@executable_path"; then
                echo "Non-relocatable library reference in ${item}:" >&2
                otool -L "${item}" >&2
                invalid=1
            fi
        fi
    done < <(find "${folder}" -type f -print)
    if [[ "${invalid}" -ne 0 ]]; then
        exit 1
    fi

    python3 "${tools_script}" addon --platform "macos-${architecture}" --package "${folder}" \
        --library libSDL3.0.dylib
    sign_tools "${folder}"

    # Checks that each program starts: it finds its libraries, and its
    # signature is valid.
    for program in effect_bake environment_bake xwa_image_cook xwa_mod_import aeron_gltf_cook opt2gltf; do
        if "${folder}/${program}" >/dev/null 2>"${work_root}/tool-start.log"; then
            :
        elif [[ $? -gt 128 ]] || grep -q "Library not loaded" "${work_root}/tool-start.log"; then
            echo "${program} doesn't start:" >&2
            cat "${work_root}/tool-start.log" >&2
            exit 1
        fi
    done

    rm -f "${tools_zip}"
    ditto -c -k --keepParent "${folder}" "${tools_zip}"
    if [[ "${notarize_enabled}" -eq 1 ]]; then
        notarize_tools "${tools_zip}"
    fi
}

stage_licenses() {
    local license_dir="${application}/Contents/Resources/licenses"

    mkdir -p "${license_dir}"
    cp "${source_root}/SDL-${sdl_version}/LICENSE.txt" "${license_dir}/SDL3.txt"
    cp "${source_root}/zstd-${zstd_version}/LICENSE" "${license_dir}/zstd.txt"
    cp "${source_root}/FFmpeg-${ffmpeg_version}/COPYING.LGPLv2.1" \
        "${license_dir}/FFmpeg-LGPL-2.1.txt"
    cp "${repo_root}/aeron/third_party/bc7enc/LICENSE" "${license_dir}/bc7enc.txt"
    cp "${repo_root}/aeron/third_party/fidelityfx-fsr3/LICENSE.txt" \
        "${license_dir}/FidelityFX-FSR3.txt"
    cp "${repo_root}/aeron/third_party/libyaml/License" "${license_dir}/libyaml.txt"
    cp "${repo_root}/aeron/third_party/libjuice/LICENSE" "${license_dir}/libjuice.txt"
    cp "${repo_root}/aeron/third_party/imgui/LICENSE.txt" "${license_dir}/Dear-ImGui.txt"
    cp "${repo_root}/aeron/third_party/slhdsa-c/LICENSE" "${license_dir}/slhdsa-c.txt"
    # Code that the mod importer uses.
    cp "${repo_root}/aeron/third_party/ispc_texcomp/LICENSE" \
        "${license_dir}/ISPC-Texture-Compressor.txt"
    cp "${repo_root}/aeron/third_party/bcdec/LICENSE" "${license_dir}/bcdec.txt"
    cp "${repo_root}/aeron/third_party/oidn-weights/LICENSE.Apache-2.0.txt" \
        "${license_dir}/Open-Image-Denoise.txt"
    cp "${repo_root}/packaging/macos/PACKAGE-README.md" \
        "${application}/Contents/Resources/README.md"
}

validate_bundle_paths() {
    local item
    local invalid=0

    while IFS= read -r item; do
        if file "${item}" | grep -q "Mach-O"; then
            if otool -L "${item}" |
                    grep -E -q "${dependency_prefix}|${tool_prefix}|/opt/homebrew|/usr/local"; then
                echo "Non-relocatable library reference in ${item}:" >&2
                otool -L "${item}" >&2
                invalid=1
            fi
        fi
    done < <(find "${application}" -type f -print)

    if [[ "${invalid}" -ne 0 ]]; then
        exit 1
    fi
}

main() {
    local host_architecture
    local application_uuid
    local dsym_uuid

    for command in clang cmake codesign ditto file git hdiutil ispc make \
            ninja otool pkg-config plutil sysctl xcrun; do
        require_command "${command}"
    done
    if [[ -n "${update_channel}" ]]; then
        require_command python3
    fi
    if [[ "${tools_enabled}" == 1 ]]; then
        require_command install_name_tool
        require_command python3
        if [[ "${architecture}" != arm64 ]]; then
            echo "The tools package is for Apple silicon only." >&2
            exit 1
        fi
    fi
    if [[ "${build_type}" == Debug ]]; then
        require_command dsymutil
        require_command dwarfdump
    fi

    resolve_notary_arguments

    host_architecture="$(uname -m)"
    if [[ "${architecture}" != "${host_architecture}" ]]; then
        echo "This package script builds native host tools and target binaries together." >&2
        echo "Run it on a ${architecture} Mac instead of ${host_architecture}." >&2
        exit 1
    fi
    jobs="$(sysctl -n hw.logicalcpu)"
    sdk_path="$(xcrun --show-sdk-path)"

    mkdir -p "${source_root}" "${dependency_prefix}" "${tool_prefix}" \
        "${build_root}" "${artifact_dir}"

    build_dependencies
    build_shadercross
    build_ispc_kernel
    build_application
    stage_licenses

    test -x "${application}/Contents/MacOS/OpenXWA"
    test -f "${application}/Contents/Resources/resources/remaster/config.yaml"
    test -f "${application}/Contents/Resources/resources/aeron/networks/rtlightmap_hdr.tza"
    test -f "${application}/Contents/Resources/resources/aeron/networks/texture_restore.tza"
    test -f "${application}/Contents/Resources/resources/assets/fonts/menu.fnt"
    test -f "${application}/Contents/Resources/resources/assets/fonts/menu.ktx2"
    test -f "${application}/Contents/Resources/resources/assets/fonts/DejaVuSans.ttf"
    test -f "${application}/Contents/Resources/resources/assets/fonts/Inconsolata-Bold.ttf"
    test -f "${application}/Contents/Resources/shaders/hyperspace_streak.vert.msl"
    test -f "${application}/Contents/Resources/shaders/hyperspace_tunnel.vert.msl"
    test -f "${application}/Contents/Resources/shaders/hyperspace_tunnel.frag.msl"
    plutil -lint "${application}/Contents/Info.plist"
    if [[ "${build_type}" == Debug ]]; then
        application_uuid="$(dwarfdump --uuid \
            "${application}/Contents/MacOS/OpenXWA" | awk 'NR == 1 {print $2}')"
        dsym_uuid="$(dwarfdump --uuid "${dsym_bundle}" \
            | awk 'NR == 1 {print $2}')"
        if [[ -z "${application_uuid}" ||
                "${application_uuid}" != "${dsym_uuid}" ]]; then
            echo "OpenXWA.dSYM does not match the built executable" >&2
            exit 1
        fi
    fi
    validate_bundle_paths
    sign_bundle "${application}"

    if [[ "${notarize_enabled}" -eq 1 ]]; then
        notarize_application "${application}"
    fi

    # The update package is made from the bundle as the player gets it. A
    # stable build that sign-package.sh signs later gets its package there.
    if [[ "${update_channel}" == development ||
            ( -n "${update_channel}" && "${notarize_enabled}" -eq 1 ) ]]; then
        write_update_tar "${application}" "${update_tar}" "${notarize_enabled}"
    fi

    create_dmg

    if [[ "${notarize_enabled}" -eq 1 ]]; then
        notarize_dmg
    fi

    if [[ "${tools_enabled}" == 1 && "${build_type}" == Debug ]]; then
        echo "Debug builds make no tools package."
    elif [[ "${tools_enabled}" == 1 ]]; then
        build_tools
    fi

    echo "Created ${dmg}"
    echo "Application bundle: ${application}"
    if [[ "${tools_enabled}" == 1 && "${build_type}" == Release ]]; then
        echo "Created ${tools_zip}"
    fi
}

main "$@"
