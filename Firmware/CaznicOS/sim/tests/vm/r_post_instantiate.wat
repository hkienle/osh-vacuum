;; r_post_instantiate.wat – WAMR would run an export of this name at instantiation, outside every budget.
(module
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
  (func (export "__post_instantiate"))
)
