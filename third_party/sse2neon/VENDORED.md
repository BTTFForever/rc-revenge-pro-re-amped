# sse2neon

The Intel SSE instructions written with ARM NEON, for the ARM64 (Android) build only.

- Source: https://github.com/DLTcollab/sse2neon, release v1.9.1, `sse2neon.h` unchanged
  (SHA-256 78632498a57bf7e080e84cb8d74c47ce93b204cece77eab79de2908eb8bc92ed). MIT, see `LICENSE`.
- `include/*mmintrin.h`, `immintrin.h`, `x86intrin.h` are ours: they stand in for Intel's headers, so the sources keep
  their includes. Only ARM builds have this folder on their include path.
- Build with `SSE2NEON_PRECISE_MINMAX=1`: min and max then treat NaN as Intel does.
