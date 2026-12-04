;; r_mem_one_page.wat – R3: the memory must be exactly 2 pages.
(module
  (memory 1 1)
  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_init") (result i32) (i32.const 0))
  (func (export "drv_poll") (result i32) (i32.const 0))
)
