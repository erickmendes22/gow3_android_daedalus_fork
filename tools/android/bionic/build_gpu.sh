#!/usr/bin/env bash
set -Eeuo pipefail
trap 'printf "Bionic GPU build failed at line %s: %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR
cd -- "$(dirname -- "$0")/../../.."
ndk=${GOW3_NDK:-${ANDROID_NDK_HOME:-}}
: "${ndk:?Set GOW3_NDK or ANDROID_NDK_HOME}"
api=${GOW3_BIONIC_API:-30}
root=$PWD
prefix=$root/.local-deps/android/bionic-prefix
headers=${GOW3_BIONIC_HEADERS:-$root/.local-deps/root/usr}
out=$root/out/bionic
build=${GOW3_BIONIC_GPU_BUILD:-$out/gpu}
atomic=$("$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android$api-clang" -print-file-name=libatomic.a)
[[ -f $atomic ]] || { echo 'NDK ARM64 libatomic.a is missing' >&2; exit 1; }
[[ -f $prefix/.done-ffmpeg ]] || { echo 'Run build_deps.sh first' >&2; exit 1; }
unset CFLAGS CXXFLAGS CPPFLAGS LDFLAGS CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH CMAKE_PREFIX_PATH
export PATH="$headers/bin:$PATH"
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig:$prefix/share/pkgconfig"
export PKG_CONFIG_PATH=$PKG_CONFIG_LIBDIR
unset PKG_CONFIG_SYSROOT_DIR
# Both configure and compile visit this tree. Remove our overlay before
# checking earlier patches whose context can overlap the diagnostics.
uma="$root/gpu/patches/fsr-vulkan/zz-gow2018-uma.patch"
if git -C gpu/third_party/fsr-vulkan apply --reverse --check "$uma" 2>/dev/null; then
    git -C gpu/third_party/fsr-vulkan apply --reverse "$uma"
fi
for patch in gpu/patches/fsr-vulkan/*.patch; do
    [[ "$root/$patch" == "$uma" ]] && continue
    if ! git -C gpu/third_party/fsr-vulkan apply --reverse --check "$root/$patch" 2>/dev/null; then
        git -C gpu/third_party/fsr-vulkan apply "$root/$patch"
    fi
done
git -C gpu/third_party/fsr-vulkan apply "$uma"
# Let CMake discover include/vma as well as include; discard the old forced cache path.
mkdir -p "$build/.cmake/api/v1/query"
touch "$build/.cmake/api/v1/query/codemodel-v2"
cmake -S gpu -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM="android-$api" -DANDROID_STL=c++_shared \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGOW3_PGO=off -DGOW3_LTO=OFF \
    -DCMAKE_FIND_ROOT_PATH="$prefix" -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -Dpkgcfg_lib_FFMPEG_atomic:FILEPATH="$atomic" \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH "-DCMAKE_PREFIX_PATH=$prefix;$headers" \
    -UVMA_INCLUDE_DIR
python3 tools/android/bionic/audit_link.py --build "$build" --prefix "$prefix" --ndk "$ndk"
if [[ ${1:-} == --configure-only ]]; then exit 0; fi
if [[ ${1:-} != --parallel-only ]]; then
cmake --build "$build" --target gow3gpu --parallel "${GOW3_JOBS:-2}" -- -k 0
mkdir -p "$out/lib"
cp "$build/libgow3gpu.so" "$out/lib/"

fi
# Keep the serial library intact. Recompile only affected objects for the
# optional parallel renderer and restore the checkout even on build failure.
(
    variant=tools/android/bionic/gow2018-parallel.patch
    git apply --recount --check "$variant"
    git apply --recount "$variant"
    trap 'git apply --recount -R "$variant"' EXIT
    extra=tools/android/bionic/gow2018-r54.patch
    git apply --check "$extra"
    git apply "$extra"
    trap 'git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    work=tools/android/bionic/gow2018-r55.patch
    git apply --check "$work"
    git apply "$work"
    trap 'git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    next=tools/android/bionic/gow2018-r56.patch
    git apply --check "$next"
    git apply "$next"
    trap 'git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    final57=tools/android/bionic/gow2018-r57.patch
    git apply --check "$final57"
    git apply "$final57"
    trap 'git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r59=tools/android/bionic/gow2018-r59.patch
    git apply --check "$r59"
    git apply "$r59"
    trap 'git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r60=tools/android/bionic/gow2018-r60.patch
    git apply --check "$r60"
    git apply "$r60"
    trap 'git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r61=tools/android/bionic/gow2018-r61.patch
    git apply --check "$r61"
    git apply "$r61"
    trap 'git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r68=tools/android/bionic/gow2018-r68.patch
    git apply --check "$r68"
    git apply "$r68"
    trap 'git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r82=tools/android/bionic/gow2018-r82.patch
    git apply --check "$r82"
    git apply "$r82"
    trap 'git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r83=tools/android/bionic/gow2018-r83.patch
    git apply --check "$r83"
    git apply "$r83"
    trap 'git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r84=tools/android/bionic/gow2018-r84.patch
    git apply --check "$r84"
    git apply "$r84"
    trap 'git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r86=tools/android/bionic/gow2018-r86.patch
    git apply --check "$r86"
    git apply "$r86"
    trap 'git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r92=tools/android/bionic/gow2018-r92.patch
    git apply --check "$r92"
    git apply "$r92"
    trap 'git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r93=tools/android/bionic/gow2018-r93.patch
    git apply --check "$r93"
    git apply "$r93"
    trap 'git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r122=tools/android/bionic/gow2018-r122.patch
    git apply --check "$r122"
    git apply "$r122"
    trap 'git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r130=tools/android/bionic/gow2018-r130.patch
    git apply --check "$r130"
    git apply "$r130"
    trap 'git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r137=tools/android/bionic/gow2018-r137.patch
    git apply --check "$r137"
    git apply "$r137"
    trap 'git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r138=tools/android/bionic/gow2018-r138.patch
    git apply --check "$r138"
    git apply "$r138"
    trap 'git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r140=tools/android/bionic/gow2018-r140.patch
    git apply --check "$r140"
    git apply "$r140"
    trap 'git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r141=tools/android/bionic/gow2018-r141.patch
    git apply --check "$r141"
    git apply "$r141"
    trap 'git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r142=tools/android/bionic/gow2018-r142.patch
    git apply --check "$r142"
    git apply "$r142"
    trap 'git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r143=tools/android/bionic/gow2018-r143.patch
    git apply --check "$r143"
    git apply "$r143"
    trap 'git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r144=tools/android/bionic/gow2018-r144.patch
    git apply --check "$r144"
    git apply "$r144"
    trap 'git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r145=tools/android/bionic/gow2018-r145.patch
    git apply --check "$r145"
    git apply "$r145"
    trap 'git apply -R "$r145"; git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r146=tools/android/bionic/gow2018-r146.patch
    git apply --check "$r146"
    git apply "$r146"
    trap 'git apply -R "$r146"; git apply -R "$r145"; git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r147=tools/android/bionic/gow2018-r147.patch
    git apply --check "$r147"
    git apply "$r147"
    trap 'git apply -R "$r147"; git apply -R "$r146"; git apply -R "$r145"; git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r148=tools/android/bionic/gow2018-r148.patch
    git apply --check "$r148"
    git apply "$r148"
    trap 'git apply -R "$r148"; git apply -R "$r147"; git apply -R "$r146"; git apply -R "$r145"; git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    r149=tools/android/bionic/gow2018-r149.patch
    git apply --check "$r149"
    git apply "$r149"
    trap 'git apply -R "$r149"; git apply -R "$r148"; git apply -R "$r147"; git apply -R "$r146"; git apply -R "$r145"; git apply -R "$r144"; git apply -R "$r143"; git apply -R "$r142"; git apply -R "$r141"; git apply -R "$r140"; git apply -R "$r138"; git apply -R "$r137"; git apply -R "$r130"; git apply -R "$r122"; git apply -R "$r93"; git apply -R "$r92"; git apply -R "$r86"; git apply -R "$r84"; git apply -R "$r83"; git apply -R "$r82"; git apply -R "$r68"; git apply -R "$r61"; git apply -R "$r60"; git apply -R "$r59"; git apply -R "$final57"; git apply -R "$next"; git apply -R "$work"; git apply -R "$extra"; git apply --recount -R "$variant"' EXIT
    cmake --build "$build" --target gow3gpu --parallel "${GOW3_JOBS:-2}" -- -k 0
    (
        shader_dir=gpu/shadps4/video_core/renderer_vulkan
        gen="$shader_dir/gow113_data.inc"
        backup=$(mktemp)
        cp "$gen" "$backup"
        trap 'cp "$backup" "$gen"; rm -f "$backup"' EXIT
        validator=$(find "$ndk" -type f -name spirv-val -print -quit)
        if [[ -z "$validator" ]]; then validator=$(command -v spirv-val); fi
        python3 "$shader_dir/gow113_fsr.py" "$build/libgow3gpu.so" "$gen" "$validator"
        cmake --build "$build" --target gow3gpu --parallel "${GOW3_JOBS:-2}" -- -k 0
    )
    mkdir -p "$out/parallel"
    cp "$build/libgow3gpu.so" "$out/parallel/"
    python3 tools/android/bionic/build_wad137.py \
        "$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android$api-clang++" \
        "$out/bin/gow-wad137" -static-libstdc++ -fPIE -pie
    if [[ ${1:-} != --parallel-only ]] && cmp -s "$out/lib/libgow3gpu.so" "$out/parallel/libgow3gpu.so"; then
        echo "Parallel GPU rebuild produced an identical binary" >&2
        exit 1
    fi
)
