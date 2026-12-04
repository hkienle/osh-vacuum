;; r_wrong_import_type.wat – R4: cz.in is (i32) -> f32.
(module
  (import "cz" "in" (func $in (param i32) (result i32)))
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
