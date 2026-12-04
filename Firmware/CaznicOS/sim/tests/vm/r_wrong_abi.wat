;; r_wrong_abi.wat – R7: cz_abi() must return 1.
(module
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 2))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
