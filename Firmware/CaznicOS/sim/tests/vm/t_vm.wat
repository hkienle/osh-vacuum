;; t_vm.wat – The workhorse of test_vm.c: drv_poll does what cz_param(0) selects (kMode* in test_vm.c), with
;; cz_param(1) as its argument. drv_write and drv_safe are left out on purpose (missing_optional_export).
(module
  (import "cz" "param" (func $param (param i32) (result f32)))
  (import "cz" "delay_us" (func $delay_us (param i32)))
  (import "cz" "i2c_write" (func $i2c_write (param i32 i32) (result i32)))
  (import "cz" "i2c_read" (func $i2c_read (param i32 i32) (result i32)))
  (import "cz" "i2c_write_read" (func $i2c_write_read (param i32 i32 i32 i32) (result i32)))
  (import "cz" "i2c_aux" (func $i2c_aux (param i32 i32 i32 i32 i32) (result i32)))
  (import "cz" "spi_transfer" (func $spi_transfer (param i32 i32 i32 i32) (result i32)))
  (import "cz" "uart_write" (func $uart_write (param i32 i32) (result i32)))
  (import "cz" "uart_read" (func $uart_read (param i32 i32 i32) (result i32)))
  (import "cz" "in" (func $in (param i32) (result f32)))
  (import "cz" "out_text" (func $out_text (param i32 i32)))
  (import "cz" "log" (func $log (param i32)))
  (import "cz" "store_get" (func $store_get (param i32 i32 i32) (result i32)))
  (memory 2 2)
  (data (i32.const 1024) "\01\02\03\04")

  (func (export "cz_abi") (result i32) (i32.const 1))
  (func (export "drv_detect") (result i32) (i32.const -6))
  (func (export "drv_init") (result i32) (i32.const 42))
  (func (export "drv_stop"))

  (func $arg (result i32) (i32.trunc_f32_s (call $param (i32.const 1))))

  ;; acc += i * 3 for i < n: 6 dispatches per iteration (ge_u, br_if, mul, add, add, br)
  (func $count (param $n i32) (result i32)
    (local $i i32) (local $acc i32)
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (local.set $acc (i32.add (local.get $acc) (i32.mul (local.get $i) (i32.const 3))))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next)))
    (local.get $acc))

  (func $recurse (param i32) (result i32)
    (call $recurse (i32.add (local.get 0) (i32.const 1))))

  ;; t_n bytes of 'A' from t_at on
  (func $fill (param $at i32) (param $n i32)
    (block $done
      (loop $next
        (br_if $done (i32.eqz (local.get $n)))
        (i32.store8 (local.get $at) (i32.const 65))
        (local.set $at (i32.add (local.get $at) (i32.const 1)))
        (local.set $n (i32.sub (local.get $n) (i32.const 1)))
        (br $next))))

  (func (export "drv_poll") (result i32)
    (local $m i32) (local $k i32) (local $sum i32)
    (local.set $m (i32.trunc_f32_s (call $param (i32.const 0))))
    ;; 0: a plain result
    (if (i32.eq (local.get $m) (i32.const 0)) (then (return (i32.const 7))))
    ;; 1: for (;;)
    (if (i32.eq (local.get $m) (i32.const 1)) (then (loop $forever (br $forever))))
    ;; 2: a counted loop of cz_param(1) iterations
    (if (i32.eq (local.get $m) (i32.const 2)) (then (return (call $count (call $arg)))))
    ;; 3: a load right past the 128 kB memory
    (if (i32.eq (local.get $m) (i32.const 3)) (then (return (i32.load (i32.const 131072)))))
    ;; 4: unreachable
    (if (i32.eq (local.get $m) (i32.const 4)) (then (unreachable)))
    ;; 5: endless recursion
    (if (i32.eq (local.get $m) (i32.const 5)) (then (return (call $recurse (i32.const 0)))))
    ;; 6: 8 x cz_delay_us(20000)
    (if (i32.eq (local.get $m) (i32.const 6))
      (then
        (loop $again
          (call $delay_us (i32.const 20000))
          (local.set $k (i32.add (local.get $k) (i32.const 1)))
          (br_if $again (i32.lt_u (local.get $k) (i32.const 8))))
        (return (i32.const 0))))
    ;; 7: 8 x cz_i2c_write of 4 bytes, the sum of the results
    (if (i32.eq (local.get $m) (i32.const 7))
      (then
        (loop $again
          (local.set $sum (i32.add (local.get $sum) (call $i2c_write (i32.const 1024) (i32.const 4))))
          (local.set $k (i32.add (local.get $k) (i32.const 1)))
          (br_if $again (i32.lt_u (local.get $k) (i32.const 8))))
        (return (local.get $sum))))
    ;; 8: a write buffer running past the memory
    (if (i32.eq (local.get $m) (i32.const 8)) (then (return (call $i2c_write (i32.const 131070) (i32.const 4)))))
    ;; 9: an input the host does not have
    (if (i32.eq (local.get $m) (i32.const 9)) (then (return (i32.trunc_f32_s (call $in (i32.const 99))))))
    ;; 10: cz_out_text of 300 bytes without terminator
    (if (i32.eq (local.get $m) (i32.const 10))
      (then
        (call $fill (i32.const 2048) (i32.const 300))
        (call $out_text (i32.const 0) (i32.const 2048))
        (return (i32.const 0))))
    ;; 11: every bus import with 257 bytes in one direction: the sum of the results
    (if (i32.eq (local.get $m) (i32.const 11))
      (then
        (return
          (i32.add
            (i32.add
              (i32.add (call $i2c_write (i32.const 1024) (i32.const 257))
                       (call $i2c_read (i32.const 1024) (i32.const 257)))
              (i32.add (call $i2c_write_read (i32.const 1024) (i32.const 1) (i32.const 2048) (i32.const 257))
                       (call $i2c_aux (i32.const 12) (i32.const 1024) (i32.const 257) (i32.const 0) (i32.const 0))))
            (i32.add
              (i32.add (call $spi_transfer (i32.const 1024) (i32.const 0) (i32.const 257) (i32.const 0))
                       (call $uart_write (i32.const 1024) (i32.const 257)))
              (call $uart_read (i32.const 2048) (i32.const 300) (i32.const 10)))))))
    ;; 12: 256 bytes, the most there is, reach the host
    (if (i32.eq (local.get $m) (i32.const 12)) (then (return (call $i2c_write (i32.const 1024) (i32.const 256)))))
    ;; 13: a counter in linear memory
    (if (i32.eq (local.get $m) (i32.const 13))
      (then
        (i32.store (i32.const 4096) (i32.add (i32.load (i32.const 4096)) (i32.const 1)))
        (return (i32.load (i32.const 4096)))))
    ;; 14: text running into the end of memory without terminator
    (if (i32.eq (local.get $m) (i32.const 14))
      (then
        (call $fill (i32.const 131062) (i32.const 10))
        (call $out_text (i32.const 0) (i32.const 131062))
        (return (i32.const 0))))
    ;; 15: cz_log of 300 bytes without terminator is cut, not refused
    (if (i32.eq (local.get $m) (i32.const 15))
      (then
        (call $fill (i32.const 2048) (i32.const 300))
        (call $log (i32.const 2048))
        (return (i32.const 0))))
    ;; 16: a store key without terminator
    (if (i32.eq (local.get $m) (i32.const 16))
      (then
        (call $fill (i32.const 2048) (i32.const 300))
        (return (call $store_get (i32.const 2048) (i32.const 4096) (i32.const 4)))))
    ;; 17: a string pointer outside the memory
    (if (i32.eq (local.get $m) (i32.const 17)) (then (call $log (i32.const 200000)) (return (i32.const 0))))
    (i32.const -1))
)
