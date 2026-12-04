;; r_mem_growable.wat – R3: the memory needs a maximum equal to its minimum.
(module
  (memory 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
