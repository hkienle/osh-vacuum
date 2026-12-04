;; r_mem_imported.wat – R3/R4: the memory is defined by the module, never imported.
(module
  (import "cz" "memory" (memory 2 2))
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
