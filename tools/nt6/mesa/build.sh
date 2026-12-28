#!/bin/bash
# Build the software Direct3D 11/12, OpenGL and Vulkan drivers (BasicRender)
# that NT6_BASICRENDER_DIR takes. They come from the Mesa fork of LiberNT, and
# are compiled here because the binaries of LiberNT only start on LiberNT.
#
#   build.sh <amd64|i386> [llvm|vkd3d|mesa|package]...    all of them by default
#
#   MESA_WORK   directory for the builds, about 12 GB          (required)
#   LIBERNT_SRC checkout of LiberNT with submodules/mesa      (required)
#   LLVM_SRC    llvm-project-22.1.8.src                        (required)
#   DXH_SRC     DirectX-Headers 1.619.1                        (required)
#   LLVM_MINGW  toolchain, by default ~/.local/opt/rosbe/llvm-mingw
#   JOBS        9 by default; some files of LLVM and Mesa need 1 GB each
#
# Then: cmake -DNT6_WDDM_LIBERNT=ON -DNT6_BASICRENDER_DIR=$MESA_WORK/pkg
# With WoW64 it needs both architectures.
set -e

arch=$1; shift || true
case $arch in
    amd64) triple=x86_64-w64-mingw32; llvm_arch=x86_64 ;;
    i386)  triple=i686-w64-mingw32;   llvm_arch=i386 ;;
    *) sed -n '2,18s/^# \{0,1\}//p' "$0"; exit 1 ;;
esac
steps=${*:-llvm vkd3d mesa package}

here=$(cd "$(dirname "$0")" && pwd)
source=$(cd "$here/../../.." && pwd)
work=${MESA_WORK:?}
tools=${LLVM_MINGW:-$HOME/.local/opt/rosbe/llvm-mingw}/bin
jobs=${JOBS:-9}
# The cmake and ninja of RosBE are too old for LLVM
cmake=${CMAKE:-/usr/bin/cmake}
ninja=${NINJA:-/usr/bin/ninja}
export PYTHONDONTWRITEBYTECODE=1

toolchain=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="$ninja"
    -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR="$arch"
    -DCMAKE_C_COMPILER="$tools/$triple-clang" -DCMAKE_CXX_COMPILER="$tools/$triple-clang++"
    -DCMAKE_ASM_COMPILER="$tools/$triple-clang" -DCMAKE_RC_COMPILER="$tools/$triple-windres"
    -DCMAKE_AR="$tools/llvm-ar" -DCMAKE_RANLIB="$tools/llvm-ranlib" -DCMAKE_STRIP="$tools/llvm-strip")

build_llvm()
{
    local native=()
    # The table generators run here: use again the ones of the other architecture
    for other in amd64 i386; do
        [ "$other" != "$arch" ] && [ -x "$work/llvm-$other/NATIVE/bin/llvm-min-tblgen" ] &&
            native=(-DLLVM_NATIVE_TOOL_DIR="$work/llvm-$other/NATIVE/bin")
    done
    "$cmake" -S "${LLVM_SRC:?}/llvm" -B "$work/llvm-$arch" "${toolchain[@]}" \
        -DCMAKE_INSTALL_PREFIX="$work/llvm-install-$arch" \
        -DLLVM_HOST_TRIPLE=$triple -DLLVM_DEFAULT_TARGET_TRIPLE=$triple \
        -DLLVM_TARGETS_TO_BUILD=X86 -DLLVM_TARGET_ARCH=$llvm_arch -DLLVM_ENABLE_RTTI=ON \
        -DLLVM_ENABLE_EH=OFF -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF \
        -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_FFI=OFF \
        -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
        -DLLVM_INCLUDE_DOCS=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_INCLUDE_TOOLS=OFF \
        -DBUILD_SHARED_LIBS=OFF -DLLVM_PARALLEL_LINK_JOBS=2 "${native[@]}"
    "$ninja" -C "$work/llvm-$arch" -j"$jobs"
    "$ninja" -C "$work/llvm-$arch" install
}

build_vkd3d()
{
    local build=$work/vkd3d-$arch
    mkdir -p "$build/inc/wine"
    cp "$source"/sdk/include/wine/{list,rbtree}.h "$source/dll/directx/libernt/include/wine/vulkan.h" "$build/inc/wine/"
    "$cmake" -S "$here/vkd3d" -B "$build" "${toolchain[@]}" -DREACTOS_SOURCE="$source"
    "$ninja" -C "$build" -j"$jobs"
}

build_mesa()
{
    # Mesa looks for some headers and for vkd3d where the tree of LiberNT has them
    local sdk=$work/shim/$arch/source/sdk lib=$work/shim/$arch/build/sdk/lib/3rdparty/vkd3d
    local mesa=$work/mesa
    mkdir -p "$sdk/include" "$sdk/lib/3rdparty/vkd3d" "$lib"
    ln -sfn "${LIBERNT_SRC:?}/sdk/include/libernt" "$sdk/include/reactos"
    ln -sfn "$source/sdk/include/wddm" "$sdk/include/ddk"
    ln -sfn "$source/sdk/include/psdk" "$sdk/include/psdk"
    ln -sfn "$source/dll/directx/libernt/vkd3d/include" "$sdk/lib/3rdparty/vkd3d/include"
    ln -sfn "$work/vkd3d-$arch/libvkd3d_shader_core.a" "$lib/libvkd3d_shader_core.a"

    if [ ! -d "$mesa" ]; then
        git -C "${LIBERNT_SRC:?}/submodules/mesa" archive --prefix=mesa/ HEAD | tar -x -C "$work"
        patch -d "$mesa" -p1 < "$here/mesa.patch"
    fi

    "$cmake" -S "$mesa" -B "$work/mesa-$arch" "${toolchain[@]}" -DMESA_ARCH="$arch" \
        -DMESA_LLVMPIPE=ON -DMESA_LLVM_ROOT="$work/llvm-install-$arch" -DMESA_LAVAPIPE=ON -DMESA_SWCORE=ON \
        -DMESA_DIRECTX_HEADERS_ROOT="${DXH_SRC:?}" -DMESA_WGL_DLL_NAME=mesa_llvmpipe \
        -DMESA_ASSERTIONS=OFF -DMESA_CROCUS=OFF -DMESA_V3D=OFF -DMESA_DRIVER_MAPS=OFF \
        -DMESA_LIBERNT_SOURCE_DIR="$work/shim/$arch/source" -DMESA_LIBERNT_BUILD_DIR="$work/shim/$arch/build"
    "$ninja" -C "$work/mesa-$arch" -j"$jobs"
}

build_package()
{
    local to=$work/pkg/$arch
    mkdir -p "$to"
    for name in mesa_llvmpipe mesa_swcore softgpud3d softgpud3d12 vulkan_lvp; do
        "$tools/llvm-strip" -o "$to/$name.dll" "$(find "$work/mesa-$arch" -name "$name.dll" | head -1)"
    done
    cp "$(find "$work/mesa-$arch" -name lvp_icd.json | head -1)" "$to/"
    ls -l "$to"
}

for step in $steps; do "build_$step"; done
