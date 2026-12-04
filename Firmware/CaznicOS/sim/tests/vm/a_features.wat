;; a_features.wat – R6 allows sign extension, mutable globals and non-trapping float-to-int beyond the MVP.
;; drv_poll returns extend8_s(0x80) + trunc_sat_s(1e10) + trunc_sat_u(NaN) + extend32_s(0xFFFFFFFF) + the global
;; = -128 + 2147483647 + 0 - 1 + 5 = 2147483523.
(module
  (memory 2 2)
  (global $g (mut i32) (i32.const 4))
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32)
    (global.set $g (i32.add (global.get $g) (i32.const 1)))
    (i32.add
      (i32.add
        (i32.extend8_s (i32.const 0x80))
        (i32.trunc_sat_f32_s (f32.const 1e10)))
      (i32.add
        (i32.add
          (i32.trunc_sat_f64_u (f64.const nan))
          (i32.wrap_i64 (i64.extend32_s (i64.const 0xFFFFFFFF))))
        (global.get $g))))
)
