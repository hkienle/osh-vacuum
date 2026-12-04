# musl float math (vendored)

The float math of code blocks, copied unchanged from musl:

- Repository: https://git.musl-libc.org/git/musl
- Tag `v1.2.6`, commit `9fa28ece75d8a2191de7c5bb53bed224c5947417`
- Licence: MIT, see `COPYRIGHT` (kept as it is).

## Files

From `src/math/`, unchanged:

- Public: `sinf cosf tanf asinf acosf atanf atan2f sqrtf expf exp2f logf log10f powf fabsf floorf ceilf roundf
  truncf fmodf hypotf fminf fmaxf copysignf`.
- What they need: `__sindf __cosdf __tandf __rem_pio2f __rem_pio2_large sqrt floor scalbn`, the tables
  `sqrt_data exp2f_data logf_data powf_data` (`.c` and `.h`) and the error helpers `__math_invalid __math_invalidf
  __math_xflowf __math_uflowf __math_oflowf __math_divzerof`.

From `src/internal/`, unchanged: `libm.h`.

## Not from musl

`compat/` holds three small headers written for the SDK. They stand in for what musl's own build provides:

- `features.h`: the `hidden`, `weak` and `weak_alias` macros of musl's `src/include/features.h`.
- `endian.h`: the byte order macros, from the compiler's predefined ones.
- `fp_arch.h`: empty, as musl's `arch/generic/fp_arch.h`.

The SDK compiles these sources with the module flags plus `-I sdk/runtime/musl/compat` (`sdk/src/build.mjs`).
The public header is `sdk/include/libc/math.h`.

## Updating

Copy the same files from a newer tag, update the tag and commit above, then run `npm run gen -w @caznic/sdk` and
rebuild every code package: the examples and the bundled packages (`node sdk/bin/caznic-driver.mjs build <dir>` for
each `sdk/examples/<id>` and `drivers/<id>/`; `bno085` and `icm20948_fusion` use `<math.h>` too).
`node tools/check-drivers.mjs` builds them all and fails on any whose checked-in module is out of date.
