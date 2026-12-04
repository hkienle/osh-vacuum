;; r_start.wat – R2: a start section would run unmetered at instantiation.
(module
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
  (func $boot)
  (start $boot)
)
