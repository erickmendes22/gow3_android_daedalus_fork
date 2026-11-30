# Unified 3.0.0 Bionic / 2010840

Mali source: [30d831828b8aa6278a2407a2e3f900288343ddfd](https://github.com/erickmendes22/gow3_android_daedalus_fork/commit/30d831828b8aa6278a2407a2e3f900288343ddfd).
The original 2010839 APK is SHA-pinned and used to preserve every Snapdragon component and all UI, native ARM64 compiler/CPU, drivers, notices and JNI assets. The separate Mali source is a second parent of the unified release commit; the release tree keeps the Snapdragon source untouched. Only the Mali renderer and matching probe are rebuilt. The probe-only build links the original native CPU and no FEX backend.

The seven targeted changes are documented in the Mali source tree. Main focus: remove false waits caused by a 4-byte exposure readback sharing a protected page with unrelated CPU writes; move safe CPU-authoritative buffer uploads to backing aliases; reduce duplicate per-draw pipeline and resident-range work; reduce presentation-thread waits from Bloodframe. Every actual dependency remains enforced. Test device performance and visual equivalence are required before claiming measured gains.
