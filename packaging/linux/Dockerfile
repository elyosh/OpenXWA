# Microsoft's Linux DXC release binaries are available for x86-64 only.
ARG XWA_BUILD_PLATFORM=linux/amd64

FROM --platform=${XWA_BUILD_PLATFORM} debian:bookworm-slim AS build-base

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential \
        ca-certificates \
        cmake \
        file \
        git \
        libasound2-dev \
        libdbus-1-dev \
        libdecor-0-dev \
        libdrm-dev \
        libegl1-mesa-dev \
        libgbm-dev \
        libgl-dev \
        libibus-1.0-dev \
        libncurses-dev \
        libpipewire-0.3-dev \
        libpulse-dev \
        libudev-dev \
        liburing-dev \
        libvulkan-dev \
        libwayland-dev \
        libx11-dev \
        libxcursor-dev \
        libxext-dev \
        libxfixes-dev \
        libxi-dev \
        libxkbcommon-dev \
        libxml2-dev \
        libxrandr-dev \
        libxss-dev \
        libxtst-dev \
        nasm \
        ninja-build \
        patchelf \
        pkg-config \
        python3 \
        wayland-protocols \
        xz-utils \
        zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# The versions and patches of aeron's dependencies come from
# aeron/packaging/dependencies; set these to build another version. With
# another SDL_VERSION, aeron's CMake only warns that SDL is not the pinned one.
ARG SDL_VERSION=
ARG ZSTD_VERSION=
ARG FFMPEG_VERSION=
ARG SHADERCROSS_COMMIT=

# The dependencies build as independent stages so that a version bump only
# rebuilds the affected dependency and so that cold builds run concurrently.

FROM build-base AS sdl-build

# build-sdl.sh clones SDL at aeron's pinned version, applies aeron's patches,
# and builds and installs it. Every build of OpenXWA uses this script.
COPY aeron/packaging/dependencies/apply-patches.sh /tmp/aeron/apply-patches.sh
COPY aeron/packaging/dependencies/build-sdl.sh /tmp/aeron/build-sdl.sh
COPY aeron/packaging/dependencies/sdl /tmp/aeron/sdl

RUN SDL_VERSION="${SDL_VERSION}" /tmp/aeron/build-sdl.sh \
        --source /deps/SDL --build /build/sdl /opt/xwa-linux

FROM build-base AS zstd-build

COPY aeron/packaging/dependencies/zstd /tmp/aeron/zstd

RUN git clone --branch "v${ZSTD_VERSION:-$(cat /tmp/aeron/zstd/version)}" --depth 1 \
        https://github.com/facebook/zstd.git /deps/zstd \
    && cmake -S /deps/zstd/build/cmake -B /build/zstd -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/xwa-linux \
        -DZSTD_BUILD_PROGRAMS=OFF \
        -DZSTD_BUILD_SHARED=ON \
        -DZSTD_BUILD_STATIC=ON \
        -DZSTD_BUILD_TESTS=OFF \
    && cmake --build /build/zstd --parallel \
    && cmake --install /build/zstd

FROM build-base AS ffmpeg-build

COPY aeron/packaging/dependencies/ffmpeg /tmp/aeron/ffmpeg

RUN git clone --branch "n${FFMPEG_VERSION:-$(cat /tmp/aeron/ffmpeg/version)}" --depth 1 \
        https://github.com/FFmpeg/FFmpeg.git /deps/FFmpeg \
    && cd /deps/FFmpeg \
    && ./configure \
        --prefix=/opt/xwa-linux \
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
    && make -j"$(nproc)" \
    && make install

FROM build-base AS shader-tools

COPY aeron/packaging/dependencies/apply-patches.sh /tmp/aeron/apply-patches.sh
COPY aeron/packaging/dependencies/shadercross /tmp/aeron/shadercross

# DXC 1.9 requires glibc 2.38; keep the Debian 12-compatible 1.8 release.
ARG DXC_VERSION=1.8.2502
ARG DXC_LINUX_X64_ARCHIVE=linux_dxc_2025_02_20.x86_64.tar.gz
ARG DXC_LINUX_X64_SHA256=e0580d90dbf6053a783ddd8d5153285f0606e5deaad17a7a6452f03acdf88c71

ADD --checksum=sha256:${DXC_LINUX_X64_SHA256} \
    https://github.com/microsoft/DirectXShaderCompiler/releases/download/v${DXC_VERSION}/${DXC_LINUX_X64_ARCHIVE} \
    /tmp/dxc.tar.gz

# shadercross links SDL but needs neither zstd nor FFmpeg.
COPY --from=sdl-build /opt/xwa-linux /opt/xwa-linux

RUN git clone https://github.com/libsdl-org/SDL_shadercross.git /deps/SDL_shadercross \
    && git -C /deps/SDL_shadercross checkout "${SHADERCROSS_COMMIT:-$(cat /tmp/aeron/shadercross/version)}" \
    && /tmp/aeron/apply-patches.sh /tmp/aeron/shadercross /deps/SDL_shadercross \
    && git -C /deps/SDL_shadercross submodule update --init --depth 1 \
        external/SPIRV-Cross \
    && mkdir -p \
        /deps/SDL_shadercross/external/DirectXShaderCompiler-binaries/linux \
    && tar -xzf /tmp/dxc.tar.gz \
        -C /deps/SDL_shadercross/external/DirectXShaderCompiler-binaries/linux \
    && cmake -S /deps/SDL_shadercross/external/SPIRV-Cross \
        -B /build/spirv-cross -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/xwa-tools \
        -DSPIRV_CROSS_CLI=OFF \
        -DSPIRV_CROSS_ENABLE_TESTS=OFF \
        -DSPIRV_CROSS_SHARED=ON \
        -DSPIRV_CROSS_STATIC=OFF \
    && cmake --build /build/spirv-cross --parallel \
    && cmake --install /build/spirv-cross \
    && cmake -S /deps/SDL_shadercross -B /build/shadercross -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/xwa-tools \
        -DCMAKE_PREFIX_PATH="/opt/xwa-linux;/opt/xwa-tools" \
        -DDirectXShaderCompiler_ROOT=/deps/SDL_shadercross/external/DirectXShaderCompiler-binaries \
        -DSDLSHADERCROSS_CLI=ON \
        -DSDLSHADERCROSS_DXC=ON \
        -DSDLSHADERCROSS_INSTALL=ON \
        -DSDLSHADERCROSS_INSTALL_RUNTIME=OFF \
        -DSDLSHADERCROSS_SHARED=ON \
        -DSDLSHADERCROSS_STATIC=OFF \
        -DSDLSHADERCROSS_SPIRVCROSS_SHARED=ON \
        -DSDLSHADERCROSS_VENDORED=OFF \
    && cmake --build /build/shadercross --parallel \
    && cmake --install /build/shadercross \
    && cp /deps/SDL_shadercross/external/DirectXShaderCompiler-binaries/linux/lib/libdxcompiler.so \
        /deps/SDL_shadercross/external/DirectXShaderCompiler-binaries/linux/lib/libdxil.so \
        /opt/xwa-tools/lib/

# The mod importer's BC6H encoder is compiled by ISPC.
FROM build-base AS ispc

ARG ISPC_VERSION=1.30.0
ARG ISPC_LINUX_X64_SHA256=63e7d61037849fa1ed644f0398d21740ee9f880b9bf81f017c65eebe1d42c02b

ADD --checksum=sha256:${ISPC_LINUX_X64_SHA256} \
    https://github.com/ispc/ispc/releases/download/v${ISPC_VERSION}/ispc-v${ISPC_VERSION}-linux.tar.gz \
    /tmp/ispc.tar.gz

RUN mkdir -p /opt/ispc \
    && tar -xzf /tmp/ispc.tar.gz -C /opt/ispc --strip-components=1 \
    && /opt/ispc/bin/ispc --version

# The ISPC texture compressor kernel takes minutes to compile, and it only
# changes with the two files copied here and the ISPC version. It has a stage
# of its own, so the build cache keeps it while the rest of the source
# changes.
FROM ispc AS ispc-kernel

COPY aeron/tools/imgbake/ispc_kernel.cmake /src/aeron/tools/imgbake/ispc_kernel.cmake
COPY aeron/third_party/ispc_texcomp/kernel.ispc /src/aeron/third_party/ispc_texcomp/kernel.ispc

RUN cmake -DISPC=/opt/ispc/bin/ispc -DSYSTEM=Linux -DPROCESSOR=x86_64 -DEXTENSION=.o \
        -DOUT=/opt/ispc-kernel -P /src/aeron/tools/imgbake/ispc_kernel.cmake

# The game build's dependencies. This stage is separate from xwa-build so
# that the dependencies stage below can include it.
FROM build-base AS xwa-deps

# The mod importer downloads baked light with libcurl (aeron_http). The
# package doesn't carry libcurl: the game uses the computer's libcurl.so.4.
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*

COPY --from=sdl-build /opt/xwa-linux /opt/xwa-linux
COPY --from=zstd-build /opt/xwa-linux /opt/xwa-linux
COPY --from=ffmpeg-build /opt/xwa-linux /opt/xwa-linux
COPY --from=sdl-build /deps/SDL/LICENSE.txt /opt/xwa-licenses/SDL3.txt
COPY --from=zstd-build /deps/zstd/LICENSE /opt/xwa-licenses/zstd.txt
COPY --from=ffmpeg-build /deps/FFmpeg/COPYING.LGPLv2.1 /opt/xwa-licenses/FFmpeg-LGPL-2.1.txt
COPY --from=shader-tools /opt/xwa-tools /opt/xwa-tools
COPY --from=ispc-kernel /opt/ispc-kernel /opt/ispc-kernel

FROM xwa-deps AS xwa-build

# These arguments come after the dependencies. BuildKit puts the arguments in
# the cache key of every later RUN, and the version and build number change
# with every commit.
ARG XWA_BUILD_TYPE=Release
ARG XWA_VERSION=0.0.0-dev
# What the updater needs to know about the build (CMakeLists.txt). A build
# without a channel doesn't update itself.
ARG XWA_UPDATE_CHANNEL=
ARG XWA_BUILD_NUMBER=0
ARG XWA_UPDATE_TEST_KEY=

COPY CMakeLists.txt /src/CMakeLists.txt
COPY README.md /src/README.md
COPY aeron /src/aeron
COPY cmake /src/cmake
COPY packaging/update /src/packaging/update
COPY resources /src/resources
COPY shaders /src/shaders
COPY src /src/src
COPY tools /src/tools

ENV LD_LIBRARY_PATH=/opt/xwa-tools/lib:/opt/xwa-linux/lib
ENV PKG_CONFIG_PATH=/opt/xwa-linux/lib/pkgconfig

RUN case "${XWA_BUILD_TYPE}" in \
        Release) xwa_release_flags="-O3 -DNDEBUG -g" ;; \
        Debug) xwa_release_flags="-O3 -DNDEBUG" ;; \
        *) echo "XWA_BUILD_TYPE must be Release or Debug" >&2; exit 2 ;; \
    esac \
    && if [ -n "${XWA_UPDATE_CHANNEL}" ] && [ "${XWA_BUILD_TYPE}" != Release ]; then \
        echo "A Debug package doesn't update itself: leave XWA_UPDATE_CHANNEL empty" >&2; exit 2; \
    fi \
    && cmake -S /src -B /build/xwa -G Ninja \
        -DAERON_ALLOW_OTHER_SDL="${SDL_VERSION:+ON}" \
        -DCMAKE_BUILD_TYPE="${XWA_BUILD_TYPE}" \
        -DCMAKE_PREFIX_PATH=/opt/xwa-linux \
        -DCMAKE_C_FLAGS_RELEASE="${xwa_release_flags}" \
        -DCMAKE_CXX_FLAGS_RELEASE="${xwa_release_flags}" \
        -DCMAKE_EXE_LINKER_FLAGS="-Wl,--build-id" \
        -DAERON_SHADERCROSS_EXECUTABLE=/opt/xwa-tools/bin/shadercross \
        -DAERON_ISPC_KERNEL_DIR=/opt/ispc-kernel \
        -DXWA_BUILD_TOOLS=ON \
        -DXWA_VERSION="${XWA_VERSION}" \
        -DXWA_UPDATE_CHANNEL="${XWA_UPDATE_CHANNEL}" \
        -DXWA_BUILD_NUMBER="${XWA_BUILD_NUMBER}" \
        -DXWA_UPDATE_TEST_KEY="${XWA_UPDATE_TEST_KEY}" \
    && targets=xwa \
    # Release builds also build the four tools for the tools-package stage.
    && if [ "${XWA_BUILD_TYPE}" = Release ]; then \
        targets="xwa effect_bake environment_bake xwa_image_cook xwa_mod_import"; \
    fi \
    && cmake --build /build/xwa --target ${targets} --parallel

RUN mkdir -p /build/package/openxwa-linux-x86_64/licenses \
        /build/package/openxwa-linux-x86_64/lib \
        /build/package/openxwa-linux-x86_64/shaders \
    && cp /build/xwa/OpenXWA /build/package/openxwa-linux-x86_64/ \
    && cp /build/xwa/shaders/*.spv \
        /build/package/openxwa-linux-x86_64/shaders/ \
    && cp -a /build/xwa/resources /build/package/openxwa-linux-x86_64/ \
    && cp /src/README.md \
        /build/package/openxwa-linux-x86_64/README.md \
    && cp /opt/xwa-licenses/SDL3.txt \
        /build/package/openxwa-linux-x86_64/licenses/SDL3.txt \
    && cp /opt/xwa-licenses/zstd.txt \
        /build/package/openxwa-linux-x86_64/licenses/zstd.txt \
    && cp /opt/xwa-licenses/FFmpeg-LGPL-2.1.txt \
        /build/package/openxwa-linux-x86_64/licenses/FFmpeg-LGPL-2.1.txt \
    && cp /src/aeron/third_party/ispc_texcomp/LICENSE \
        /build/package/openxwa-linux-x86_64/licenses/ISPC-Texture-Compressor.txt \
    && cp /src/aeron/third_party/bcdec/LICENSE \
        /build/package/openxwa-linux-x86_64/licenses/bcdec.txt \
    && cp /src/aeron/third_party/oidn-weights/LICENSE.Apache-2.0.txt \
        /build/package/openxwa-linux-x86_64/licenses/Open-Image-Denoise.txt \
    && cp /src/aeron/third_party/imgui/LICENSE.txt \
        /build/package/openxwa-linux-x86_64/licenses/Dear-ImGui.txt \
    && cp /src/aeron/third_party/slhdsa-c/LICENSE \
        /build/package/openxwa-linux-x86_64/licenses/slhdsa-c.txt \
    && cp /src/aeron/third_party/libjuice/LICENSE \
        /build/package/openxwa-linux-x86_64/licenses/libjuice.txt \
    && cp -L /opt/xwa-linux/lib/libSDL3.so.0 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libavcodec.so.62 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libavformat.so.62 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libavutil.so.60 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libswresample.so.6 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libswscale.so.9 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && cp -L /opt/xwa-linux/lib/libzstd.so.1 \
        /build/package/openxwa-linux-x86_64/lib/ \
    && patchelf --set-rpath '$ORIGIN/lib' \
        /build/package/openxwa-linux-x86_64/OpenXWA \
    && for library in /build/package/openxwa-linux-x86_64/lib/*.so*; do \
        patchelf --set-rpath '$ORIGIN' "$library"; \
    done \
    # Release symbols ship separately. The build ID matches them to the
    # programs.
    && if [ "${XWA_BUILD_TYPE}" = Release ]; then \
        mkdir -p /build/symbols \
        && cd /build/package/openxwa-linux-x86_64 \
        && for program in OpenXWA; do \
            objcopy --only-keep-debug "$program" "/build/symbols/${program}.debug" \
            && cp "/build/symbols/${program}.debug" . \
            && objcopy --strip-debug --add-gnu-debuglink="${program}.debug" "$program" \
            && rm "${program}.debug" \
            && cp "$program" /build/symbols/ \
            || exit 1; \
        done; \
    fi

RUN test -f /build/package/openxwa-linux-x86_64/shaders/hyperspace_streak.vert.spv \
    && test -f /build/package/openxwa-linux-x86_64/shaders/hyperspace_streak.frag.spv \
    && test -f /build/package/openxwa-linux-x86_64/shaders/hyperspace_tunnel.vert.spv \
    && test -f /build/package/openxwa-linux-x86_64/shaders/hyperspace_tunnel.frag.spv \
    && test -f /build/package/openxwa-linux-x86_64/resources/aeron/scene3d_defaults.yaml \
    && test -f /build/package/openxwa-linux-x86_64/resources/aeron/networks/rtlightmap_hdr.tza \
    && test -f /build/package/openxwa-linux-x86_64/resources/aeron/networks/texture_restore.tza \
    && test -f /build/package/openxwa-linux-x86_64/resources/remaster/config.yaml \
    && test -f /build/package/openxwa-linux-x86_64/resources/assets/fonts/menu.fnt \
    && test -f /build/package/openxwa-linux-x86_64/resources/assets/fonts/menu.ktx2 \
    && for program in OpenXWA; do \
        file "/build/package/openxwa-linux-x86_64/${program}" \
        && env -u LD_LIBRARY_PATH ldd "/build/package/openxwa-linux-x86_64/${program}" \
        && ! env -u LD_LIBRARY_PATH \
            ldd "/build/package/openxwa-linux-x86_64/${program}" | grep -q "not found" \
        && env -u LD_LIBRARY_PATH \
            ldd "/build/package/openxwa-linux-x86_64/${program}" | grep -q 'libcurl\.so\.4' \
        # The GCC runtime must resolve from the host, never from the package:
        # the host's Mesa Vulkan ICDs dlopen into the process and bind
        # whichever libstdc++ is already loaded, so a bundled (older) copy
        # breaks Vulkan device enumeration on newer distros.
        && ! env -u LD_LIBRARY_PATH \
            ldd "/build/package/openxwa-linux-x86_64/${program}" \
            | grep -E 'libstdc[+][+]|libgcc_s' | grep -q '/build/package' \
        || exit 1; \
    done \
    # Host baseline contract: glibc 2.35 and the GCC 12 runtime (Ubuntu 22.04
    # era). Fail packaging if any shipped object requires newer symbol
    # versions, or the glibc-2.36-only DT_RELR ABI, so a toolchain or
    # dependency bump cannot silently raise the floor.
    && for object in /build/package/openxwa-linux-x86_64/OpenXWA \
        /build/package/openxwa-linux-x86_64/lib/*.so*; do \
        if readelf -V "$object" | grep -q 'GLIBC_ABI_'; then \
            echo "$object requires a GLIBC_ABI_* version (DT_RELR needs glibc 2.36+)" >&2; \
            exit 1; \
        fi; \
        for bound in GLIBC_2.35 GLIBCXX_3.4.30 CXXABI_1.3.13; do \
            required=$(readelf -V "$object" \
                | grep -oE "${bound%_*}_[0-9][0-9.]*" | sort -uV | tail -n 1); \
            if [ -n "$required" ] && \
                [ "$(printf '%s\n%s\n' "$required" "$bound" | sort -V | tail -n 1)" != "$bound" ]; then \
                echo "$object requires $required, above the $bound host baseline" >&2; \
                exit 1; \
            fi; \
        done; \
    done \
    && for program in OpenXWA; do \
        readelf -n "/build/package/openxwa-linux-x86_64/${program}" | grep -q 'Build ID' || exit 1; \
    done \
    && if [ "${XWA_BUILD_TYPE}" = Debug ]; then \
        readelf --sections /build/package/openxwa-linux-x86_64/OpenXWA \
            | grep -q '\.debug_info'; \
    else \
        for program in OpenXWA; do \
            ! readelf --sections "/build/package/openxwa-linux-x86_64/${program}" \
                | grep -q '\.debug_info' \
            && readelf --sections "/build/symbols/${program}.debug" | grep -q '\.debug_info' \
            || exit 1; \
        done; \
    fi \
    && if [ "${XWA_BUILD_TYPE}" = Debug ]; then \
        artifact_variant=debug; \
    else \
        artifact_variant=release; \
    fi \
    # The updater installs the entries that this file lists.
    && python3 /src/packaging/update/write_package_files.py \
        /build/package/openxwa-linux-x86_64 OpenXWA \
    && package_name="openxwa-${XWA_VERSION}-linux-x86_64-${artifact_variant}" \
    && mv /build/package/openxwa-linux-x86_64 "/build/package/${package_name}" \
    && mkdir -p /build/artifacts \
    && tar \
        --sort=name \
        --mtime="@0" \
        --owner=0 \
        --group=0 \
        --numeric-owner \
        -C /build/package \
        -cJf "/build/artifacts/${package_name}.tar.xz" \
        "${package_name}" \
    && tar -tJf "/build/artifacts/${package_name}.tar.xz" \
    && if [ "${XWA_BUILD_TYPE}" = Release ]; then \
        mv /build/symbols "/build/${package_name}-symbols" \
        && tar \
            --sort=name \
            --mtime="@0" \
            --owner=0 \
            --group=0 \
            --numeric-owner \
            -C /build \
            -cJf "/build/artifacts/${package_name}-symbols.tar.xz" \
            "${package_name}-symbols" \
        && tar -tJf "/build/artifacts/${package_name}-symbols.tar.xz"; \
    fi

# The files that the tools-package stage takes from this build: the tools,
# their libraries, the shaders and the libraries' licences. In Debug builds
# the folder stays empty.
RUN mkdir -p /build/tools-input \
    && if [ "${XWA_BUILD_TYPE}" = Release ]; then \
        cp /build/xwa/effect_bake /build/xwa/environment_bake /build/xwa/xwa_image_cook \
            /build/xwa/xwa_mod_import \
            /opt/xwa-licenses/SDL3.txt /opt/xwa-licenses/zstd.txt /build/tools-input/ \
        && cp -L /opt/xwa-linux/lib/libSDL3.so.0 /opt/xwa-linux/lib/libzstd.so.1 /build/tools-input/ \
        && cp -a /build/xwa/shaders /build/tools-input/shaders; \
    fi

# The updater's two test programs, for the update-tests stage. The package
# doesn't hold them. In Debug builds the folder stays empty.
RUN mkdir -p /build/update-tests \
    && if [ "${XWA_BUILD_TYPE}" = Release ]; then \
        cmake --build /build/xwa --target aeron_update_test aeron_update_selftest --parallel \
        && cp /build/xwa/aeron_update_test /build/xwa/aeron_update_selftest \
            /build/xwa/update_selftest_lib.so /build/update-tests/; \
    fi

# Builds aeron_gltf_cook and opt2gltf for the tools package and its Blender
# add-on. They link zstd's static library (aeron/tools/gltf_cook/
# CMakeLists.txt), while the game links the shared one. They still load SDL,
# which aeron's libraries call, so the package puts SDL next to them. The
# cooker's BC6H encoder uses the ISPC kernel. Debug builds make no tools
# package, so they build nothing here.
FROM build-base AS cooker-build

ARG XWA_BUILD_TYPE=Release

COPY --from=sdl-build /opt/xwa-linux /opt/xwa-linux
COPY --from=zstd-build /opt/xwa-linux /opt/xwa-linux
COPY --from=zstd-build /deps/zstd/LICENSE /build/artifacts/zstd.txt
COPY --from=shader-tools /opt/xwa-tools /opt/xwa-tools
COPY --from=ispc-kernel /opt/ispc-kernel /opt/ispc-kernel
COPY aeron /src/aeron

ENV LD_LIBRARY_PATH=/opt/xwa-tools/lib:/opt/xwa-linux/lib

RUN if [ "${XWA_BUILD_TYPE}" != Release ]; then exit 0; fi \
    && cmake -S /src/aeron -B /build/cooker -G Ninja \
        -DAERON_ALLOW_OTHER_SDL="${SDL_VERSION:+ON}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH=/opt/xwa-linux \
        -DAERON_SHADERCROSS_EXECUTABLE=/opt/xwa-tools/bin/shadercross \
        -DAERON_ISPC_KERNEL_DIR=/opt/ispc-kernel \
        -DAERON_BUILD_TOOLS=ON \
        -DAERON_ENABLE_VIDEO=OFF \
        -DAERON_GLTF_COOK_STANDALONE=ON \
    && cmake --build /build/cooker --target aeron_gltf_cook opt2gltf --parallel \
    && cp /build/cooker/aeron_gltf_cook /build/cooker/opt2gltf /build/artifacts/

# Checks that the programs load only SDL and system libraries, not zstd, and
# need nothing newer than the game's host baseline (glibc 2.35 without
# DT_RELR, the GCC 12 runtime).
RUN if [ "${XWA_BUILD_TYPE}" != Release ]; then exit 0; fi \
    && for tool in aeron_gltf_cook opt2gltf; do \
        env -u LD_LIBRARY_PATH ldd /build/artifacts/$tool \
        && ! env -u LD_LIBRARY_PATH ldd /build/artifacts/$tool \
            | grep -E 'not found|zstd' \
        && ! readelf -V /build/artifacts/$tool | grep -q 'GLIBC_ABI_' \
        || exit 1; \
        for bound in GLIBC_2.35 GLIBCXX_3.4.30 CXXABI_1.3.13; do \
            required=$(readelf -V /build/artifacts/$tool \
                | grep -oE "${bound%_*}_[0-9][0-9.]*" | sort -uV | tail -n 1); \
            if [ -n "$required" ] && \
                [ "$(printf '%s\n%s\n' "$required" "$bound" | sort -V | tail -n 1)" != "$bound" ]; then \
                echo "$tool requires $required, above the $bound host baseline" >&2; \
                exit 1; \
            fi; \
        done; \
    done

# Makes the tools package in Release builds: the tools from the game build
# and the cooker stage, with their libraries, the shaders and the Blender
# add-on (packaging/tools/stage_tools.py).
FROM build-base AS tools-package-base

# xwa_mod_import uses the computer's libcurl.so.4, as the game does. The
# stage needs it for the check that every library is found.
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 \
    && rm -rf /var/lib/apt/lists/*

FROM tools-package-base AS tools-package

ARG XWA_BUILD_TYPE=Release
ARG XWA_VERSION=0.0.0-dev

COPY --from=xwa-build /build/tools-input /build/tools-input
COPY --from=cooker-build /build/artifacts /build/cooker
COPY aeron/third_party /src/aeron/third_party
COPY aeron/tools/gltf_cook /src/aeron/tools/gltf_cook
COPY aeron/tools/texture_restore/texture_restore.tza /src/aeron/tools/texture_restore/texture_restore.tza
COPY packaging/tools /src/packaging/tools
COPY resources/assets/fonts /src/resources/assets/fonts
COPY resources/remaster /src/resources/remaster

RUN mkdir -p /build/artifacts \
    && if [ "${XWA_BUILD_TYPE}" != Release ]; then exit 0; fi \
    && package_name="openxwa-${XWA_VERSION}-tools-linux-x86_64" \
    && input=/build/tools-input \
    && python3 /src/packaging/tools/stage_tools.py stage --platform linux-x64 \
        --out "/build/package/${package_name}" \
        --program "${input}/effect_bake" \
        --program "${input}/environment_bake" \
        --program "${input}/xwa_image_cook" \
        --program "${input}/xwa_mod_import" \
        --program /build/cooker/aeron_gltf_cook \
        --program /build/cooker/opt2gltf \
        --library "${input}/libSDL3.so.0" \
        --library "${input}/libzstd.so.1" \
        --shaders "${input}/shaders" --shader-suffix .spv \
        --license "SDL3=${input}/SDL3.txt" \
        --license "zstd=${input}/zstd.txt" \
    && cd "/build/package/${package_name}" \
    # The game build compiles with -g, but the tools ship without debug
    # information. The programs look for their libraries in lib/, as the game
    # does. The cooker and opt2gltf also look in their own folder, where the
    # add-on puts SDL.
    && for program in effect_bake environment_bake xwa_image_cook xwa_mod_import; do \
        objcopy --strip-debug "$program" \
        && patchelf --set-rpath '$ORIGIN/lib' "$program" \
        || exit 1; \
    done \
    && for program in aeron_gltf_cook opt2gltf; do \
        patchelf --set-rpath '$ORIGIN/lib:$ORIGIN' "$program" || exit 1; \
    done \
    && for library in lib/*.so*; do \
        objcopy --strip-debug "$library" \
        && patchelf --set-rpath '$ORIGIN' "$library" \
        || exit 1; \
    done \
    # The same checks as for the game: every library is found, the GCC
    # runtime comes from the host, and nothing needs more than the host
    # baseline (glibc 2.35 without DT_RELR, the GCC 12 runtime).
    && for object in effect_bake environment_bake xwa_image_cook xwa_mod_import aeron_gltf_cook opt2gltf \
            lib/*.so*; do \
        file "$object" \
        && env -u LD_LIBRARY_PATH ldd "$object" \
        && ! env -u LD_LIBRARY_PATH ldd "$object" | grep -q "not found" \
        && ! env -u LD_LIBRARY_PATH ldd "$object" \
            | grep -E 'libstdc[+][+]|libgcc_s' | grep -q '/build/package' \
        && ! readelf -V "$object" | grep -q 'GLIBC_ABI_' \
        && ! readelf --sections "$object" | grep -q '\.debug_info' \
        || exit 1; \
        for bound in GLIBC_2.35 GLIBCXX_3.4.30 CXXABI_1.3.13; do \
            required=$(readelf -V "$object" \
                | grep -oE "${bound%_*}_[0-9][0-9.]*" | sort -uV | tail -n 1); \
            if [ -n "$required" ] && \
                [ "$(printf '%s\n%s\n' "$required" "$bound" | sort -V | tail -n 1)" != "$bound" ]; then \
                echo "$object requires $required, above the $bound host baseline" >&2; \
                exit 1; \
            fi; \
        done; \
    done \
    && python3 /src/packaging/tools/stage_tools.py addon --platform linux-x64 \
        --package . --library libSDL3.so.0 \
    # Checks that the add-on's programs find SDL in their folder.
    && mkdir /tmp/addon \
    && cd /tmp/addon \
    && python3 -m zipfile -e "/build/package/${package_name}"/blender/aeron_flight_model-*-linux-x64.zip . \
    && chmod +x bin/aeron_gltf_cook bin/opt2gltf \
    && for program in bin/aeron_gltf_cook bin/opt2gltf; do \
        env -u LD_LIBRARY_PATH ldd "$program" \
        && ! env -u LD_LIBRARY_PATH ldd "$program" | grep -q "not found" \
        || exit 1; \
    done \
    && cd "/build/package/${package_name}" \
    && test -f shaders/scene_volume_march.frag.spv \
    # The files that xwa_mod_import reads beside it.
    && test -f networks/rtlightmap_hdr.tza \
    && test -f networks/texture_restore.tza \
    && test -f resources/assets/fonts/menu.ktx2 \
    && test -f resources/remaster/config.yaml \
    && test -f resources/remaster/interior_light.yaml \
    && test -f resources/remaster/effects/effects.yaml \
    # xz -9 compresses with a 64 MB dictionary, which spans the whole folder,
    # so the code that the programs share is stored once.
    && XZ_OPT=-9 tar \
        --sort=name \
        --mtime="@0" \
        --owner=0 \
        --group=0 \
        --numeric-owner \
        -C /build/package \
        -cJf "/build/artifacts/${package_name}.tar.xz" \
        "${package_name}" \
    && tar -tJf "/build/artifacts/${package_name}.tar.xz"

# Everything that changes only with the dependencies or aeron. CI builds
# this stage first and saves its build cache. It then builds the packages
# without saving the cache: their layers change with every commit, so later
# builds can't use them, and uploading them took minutes. The files copied
# here are small. They only make the build include the stages they come from.
FROM tools-package-base AS dependencies
COPY --from=xwa-deps /opt/xwa-licenses /dependencies/xwa-deps
COPY --from=cooker-build /build/artifacts /dependencies/cooker-build

FROM scratch AS artifact
COPY --from=xwa-build /build/artifacts/ /
COPY --from=tools-package /build/artifacts/ /

# CI builds this stage to run the updater's tests on a real system:
#   ./aeron_update_test && ./aeron_update_selftest
# from the folder that holds the files.
FROM scratch AS update-tests
COPY --from=xwa-build /build/update-tests/ /
