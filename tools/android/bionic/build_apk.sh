#!/usr/bin/env bash
# Separate experimental app; never replaces the stable glibc APK/runtime.
set -Eeuo pipefail
cd -- "$(dirname -- "$0")/../../.."
root=$PWD
ndk=${GOW3_NDK:-${ANDROID_NDK_HOME:-}}
: "${ndk:?Set GOW3_NDK or ANDROID_NDK_HOME}"
if [[ ${1:-} != --package-only ]]; then
    bash tools/android/bionic/build_runtime.sh
    bash tools/android/bionic/build_python.sh
    bash tools/android/bionic/build_pkg.sh
fi
python3 tools/android/bionic/verify_bionic.py --ndk "$ndk" --api "${GOW3_BIONIC_API:-30}" --root out/bionic --complete
package_args=()
if [[ ${GOW3_MALI_ONLY_BUILD:-0} == 1 ]]; then package_args+=(--mali-only); fi
if [[ ${GOW3_MALI_BLOODFRAME_BUILD:-0} == 1 ]]; then package_args+=(--mali-bloodframe); fi
gradle_args=()
if [[ ${GOW3_MALI_TEST_APK:-0} == 1 ]]; then
    package_args+=(--mali-test)
    gradle_args+=(-Pgow3MaliTest=true)
fi
python3 tools/android/bionic/package_runtime.py --ndk "$ndk" "${package_args[@]}"
if [[ ${GOW3_MALI_TEST_APK:-0} == 1 ]]; then
    mkdir -p out/baseline
    curl -fLsS --retry 4 --retry-all-errors --max-time 180 https://github.com/erickmendes22/tlou-remastered-android/releases/download/0.2.1-android-bionic/TheLastOfUsRemastered-Android-v0.2.1-AOTNative.apk -o out/baseline/tlou.apk
    curl -fLsS --retry 4 --retry-all-errors --max-time 180 https://github.com/erickmendes22/gow3_android_daedalus_fork/releases/download/v2.1.8-daedalus-bionic/God-of-War-III-Daedalus-Fork-v2.1.8-bionic-arm64.apk -o out/baseline/gow3.apk
    echo "bffc0edf6e70738423963ede8a76a2a0274320f6e18671302a0a589a6dcc879f  out/baseline/gow3.apk" | sha256sum -c -
    python3 tools/android/bionic/stage_ub2_aot.py out/baseline/tlou.apk out/bionic/bin/gow3-probe out/baseline/gow3.apk
fi
# Mali-only experimental option: include SHA-pinned PanVK, never auto-select on Adreno.
bash tools/android/bionic/fetch_panvk.sh
if [[ ${GOW3_MALI_TEST_APK:-0} == 1 && ${GOW3_MALI_ONLY_BUILD:-0} == 1 ]]; then
    python3 tools/android/bionic/stage_bachata_panvk_v4.py
    python3 tools/android/bionic/stage_mali_performance_drivers.py
fi
"$root/android-launcher/gradlew" -p "$root/android-launcher" :app:assembleRelease -Pgow3Bionic=true "${gradle_args[@]}" --no-daemon --max-workers=2
bash tools/android/bionic/sign_apk.sh
