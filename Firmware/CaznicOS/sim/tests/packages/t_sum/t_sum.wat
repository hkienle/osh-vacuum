;; t_sum.wat – the test fixture t_sum as hand-written wasm (the same logic as src/t_sum.c): sum = a + b every poll,
;; polls counts the polls since drv_init. Rebuild t_sum.wasm with:
;;   npx --yes -p wabt@1.0.39 wat2wasm t_sum.wat -o t_sum.wasm
;; and put its SHA-256 into driver.json (code.wasm_sha256).
(module
  (import "cz" "in" (func $in (param i32) (result f32)))
  (import "cz" "out" (func $out (param i32 f32)))
  (memory 2 2)
  (global $polls (mut f32) (f32.const 0))
  (func (export "cz_abi") (result i32)
    (i32.const 1))
  (func (export "drv_init") (result i32)
    (global.set $polls (f32.const 0))
    (i32.const 0))
  (func (export "drv_poll") (result i32)
    (call $out (i32.const 0) (f32.add (call $in (i32.const 0)) (call $in (i32.const 1))))
    (global.set $polls (f32.add (global.get $polls) (f32.const 1)))
    (call $out (i32.const 1) (global.get $polls))
    (i32.const 0)))
