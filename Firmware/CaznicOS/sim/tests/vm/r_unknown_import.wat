;; r_unknown_import.wat – R4: imports come from the table of contract §2.4 only.
(module
  (import "cz" "foo" (func $foo))
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
