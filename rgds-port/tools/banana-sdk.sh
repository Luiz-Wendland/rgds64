#!/usr/bin/env bash
# Assemble a narrow development environment from prebuilt, pinned components.
# No Buildroot or Mesa compilation. Requires curl, sha256sum, tar, xz,
# unsquashfs, readelf and sudo for rootfs extraction on an Ubuntu CI runner.
set -euo pipefail
if [[ $# != 2 && $# != 3 ]]; then echo "usage: $0 DOWNLOAD_DIR SDK_DIR [0.5.3.6|0.6.0]" >&2; exit 2; fi
version="${3:-0.5.3.6}"
case "$version" in
    0.5.3.6) release_hash=b5320bcc65b3fc2726d308db8a95e544cc705f074c4e593dc1b08d1c4e2d4689 ;;
    0.6.0) release_hash=fcbaaff771f76364ffe3042ffdaffca75da243eccb18a5051fe58330bc0e7569 ;;
    *) echo "Unsupported BananaOS RG DS Plus release: $version" >&2; exit 2 ;;
esac
mkdir -p "$1" "$2"
downloads="$(realpath "$1")"
sdk="$(realpath "$2")"
fetch() {
    local url="$1" hash="$2" file="$downloads/${1##*/}"
    if [[ ! -f "$file" ]] || ! printf '%s  %s\n' "$hash" "$file" | sha256sum -c --status; then
        rm -f -- "$file.part"
        # Bounded retries include connection resets, not only HTTP errors.
        # A partial or incorrect archive is never published as a cache input.
        curl --fail --location --retry 2 --retry-all-errors --retry-delay 2 \
            --connect-timeout 20 --max-time 600 --retry-max-time 180 \
            --output "$file.part" "$url"
        printf '%s  %s\n' "$hash" "$file.part" | sha256sum -c -
        mv "$file.part" "$file"
    fi
    printf '%s  %s\n' "$hash" "$file" | sha256sum -c - >&2
}
release="banana-rgds-plus-$version.update.tar"
bootlin="aarch64--glibc--stable-2025.08-1.tar.xz"
mesa="mesa-25.0.7.tar.xz"
sdl="SDL2-2.32.10.tar.gz"
fetch "https://github.com/JorreFog/BananaLinux/releases/download/v$version/$release" "$release_hash"
fetch "https://toolchains.bootlin.com/downloads/releases/toolchains/aarch64/tarballs/$bootlin" dfb47eee874eef9e8a7fc042eee4e0a183f444b6bcde6a82fef8f009918389c9
fetch "https://archive.mesa3d.org/$mesa" 592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6
# Same SDL2 version and archive hash as Buildroot 2026.02.3; headers only.
fetch "https://www.libsdl.org/release/$sdl" 5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
# Refuse to modify an existing extracted SDK; use a fresh directory.
for dir in rootfs toolchain headers; do
    if [[ -e "$sdk/$dir" ]]; then echo "SDK output already exists: $sdk/$dir" >&2; exit 1; fi
done
member="$(tar -tf "$downloads/$release" | grep -E '(^|/)rootfs\.squashfs$')"
[[ "$member" != *$'\n'* && -n "$member" ]]
tar -xOf "$downloads/$release" "$member" > "$sdk/rootfs.squashfs"
sudo unsquashfs -no-progress -no-xattrs -d "$sdk/rootfs" "$sdk/rootfs.squashfs"
[[ "$(cat "$sdk/rootfs/etc/banana/version")" == "$version" ]]
[[ "$(cat "$sdk/rootfs/etc/banana/board")" == rgds-plus ]]
mkdir "$sdk/toolchain" "$sdk/headers"
tar -xJf "$downloads/$bootlin" --strip-components=1 -C "$sdk/toolchain"
tar -xJf "$downloads/$mesa" --strip-components=2 -C "$sdk/headers" \
    mesa-25.0.7/include/EGL mesa-25.0.7/include/GLES2 mesa-25.0.7/include/GLES3 mesa-25.0.7/include/KHR
mkdir "$sdk/headers/SDL2"
tar -xzf "$downloads/$sdl" --strip-components=2 -C "$sdk/headers/SDL2" SDL2-2.32.10/include
test -f "$sdk/headers/SDL2/SDL.h"
compiler="$(find "$sdk/toolchain/bin" -maxdepth 1 -name 'aarch64*-gcc' -print | sort | sed -n '1p')"
[[ -x "$compiler" ]]
"$compiler" -dumpmachine | grep '^aarch64'
sysroot="$("$compiler" -print-sysroot)"
[[ -d "$sysroot" ]]
# Find the actual regular DSOs, not potentially absolute symlinks from the image.
find_dso() {
    local lib
    lib="$(find "$sdk/rootfs" -type f -name "$1" -print)"
    [[ -n "$lib" && "$lib" != *$'\n'* ]]
    readelf -h "$lib" | grep -q AArch64
    readelf -d "$lib" | grep -q "Library soname: \[$2\]"
    printf '%s\n' "$lib"
}
egl="$(find_dso 'libEGL.so.1*' libEGL.so.1)"
gles="$(find_dso 'libGLESv2.so.2*' libGLESv2.so.2)"
sdl2="$(find_dso 'libSDL2-2.0.so.0*' libSDL2-2.0.so.0)"
test -f "$sdk/headers/EGL/egl.h"
test -f "$sdk/headers/GLES3/gl3.h"
cat > "$sdk/toolchain.cmake" <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER "$compiler")
set(CMAKE_SYSROOT "$sysroot")
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-a55")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-Wl,-rpath-link,$sdk/rootfs/lib -Wl,-rpath-link,$sdk/rootfs/usr/lib -Wl,-rpath-link,$(dirname "$egl") -Wl,-rpath-link,$(dirname "$gles")")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-Wl,-rpath-link,$sdk/rootfs/lib -Wl,-rpath-link,$sdk/rootfs/usr/lib -Wl,-rpath-link,$(dirname "$egl") -Wl,-rpath-link,$(dirname "$gles") -Wl,-rpath-link,$(dirname "$sdl2")")
set(CMAKE_SKIP_RPATH TRUE)
set(CMAKE_FIND_ROOT_PATH "$sysroot")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(RG64_GRAPHICS_INCLUDE "$sdk/headers" CACHE PATH "" FORCE)
set(RG64_EGL_LIBRARY "$egl" CACHE FILEPATH "" FORCE)
set(RG64_GLES_LIBRARY "$gles" CACHE FILEPATH "" FORCE)
set(RG64_SDL_INCLUDE "$sdk/headers/SDL2" CACHE PATH "" FORCE)
set(RG64_SDL_LIBRARY "$sdl2" CACHE FILEPATH "" FORCE)
EOF
{
    echo "BananaOS RG DS Plus v$version; Buildroot 2026.02.3"
    echo "Release-derived environment, not an official full SDK"
    echo "Mesa source headers 25.0.7; SDL2 headers 2.32.10"
    if [[ "$version" == 0.6.0 ]]; then echo "Mesa runtime: 25.0.7 with Banana tiler backport (upstream 548f652d101f)"; fi
    sha256sum "$downloads/$release" "$downloads/$bootlin" "$downloads/$mesa" "$downloads/$sdl"
    "$compiler" --version
    sha256sum "$egl" "$gles" "$sdl2"
    readelf -d "$egl"
    readelf -d "$gles"
    readelf -d "$sdl2"
} > "$sdk/provenance.txt"
