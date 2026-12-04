;; r_missing_export.wat – R5: drv_poll is required.
(module
  (memory 2 2)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
)
