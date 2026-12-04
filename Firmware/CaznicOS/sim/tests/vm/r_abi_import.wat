;; r_abi_import.wat – R7 runs cz_abi without a host: an import called there traps.
(module
  (import "cz" "param" (func $param (param i32) (result f32)))
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.trunc_f32_s (call $param (i32.const 0))))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
