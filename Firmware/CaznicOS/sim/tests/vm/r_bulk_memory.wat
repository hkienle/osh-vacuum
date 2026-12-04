;; r_bulk_memory.wat – R6: memory.fill is one instruction of unbounded work.
(module
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32)
    (memory.fill (i32.const 0) (i32.const 0) (i32.const 65536))
    (i32.const 0))
)
