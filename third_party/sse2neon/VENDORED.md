# sse2neon

The Intel SSE instructions written with ARM NEON, for the ARM64 (Android) build only.

- Source: https://github.com/DLTcollab/sse2neon, release v1.9.1, `sse2neon.h`
  (as downloaded: SHA-256 78632498a57bf7e080e84cb8d74c47ce93b204cece77eab79de2908eb8bc92ed). MIT, see `LICENSE`.
- One local change, marked `RC:`: `_sse2neon_set_fpcr` is a call instead of an inline `asm` statement. Clang moved
  additions across the `asm`, so they ran in the wrong rounding mode (found by `rc_vu1_test`: 1.8 % of ADDs a last
  bit off). `-frounding-math` is the other half of the fix (`CMakeLists.txt`).
- `include/*mmintrin.h`, `immintrin.h`, `x86intrin.h` are ours: they stand in for Intel's headers, so the sources keep
  their includes. Only ARM builds have this folder on their include path.
- Build with `SSE2NEON_PRECISE_MINMAX=1`: min and max then treat NaN as Intel does.
