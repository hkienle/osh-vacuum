# Hardware smoke test

The first run of CaznicOS on a real Main PCB V2, step by step (PLAN §10.5). Everything here was built and tested
without hardware, against the simulator, so this is where the parts the simulator cannot prove get checked: the ESP32
port, real buses, real breakouts. Work top to bottom; each step only needs what the steps before it proved.

Write down what you see in each step (ok / what happened instead). When something fails, copy the log first: switch
to *Expert* (bottom bar), Device panel → *Log* → *Copy*; it holds driver errors, safety events and the boot messages.

## 0. Before power

- Bench supply 12–24 V with a **200 mA limit**; raise it only for steps 9–11.
- Jumper **JP60 on 1–2** (3.3 V motor signal logic).
- Nothing on the Qwiic ports yet, no ESC, no brush.

## 1. Flash

Build and flash over USB (the ESP32-S3's own USB port, J1):

```bash
cd Firmware/CaznicOS
npm run firmware:build
firmware/build.sh flash          # first /dev/cu.usbmodem*; or: firmware/build.sh flash /dev/cu.usbmodemXXXX
```

If the port does not appear or flashing does not start: hold **BOOT**, press **RESET**, release **BOOT**, run the
command again. To flash from the apps instead: `npm run firmware:copy`, then *Flash* on the connect screen (browser:
Chrome or Edge; desktop app: `npm run dev:desktop`).

`firmware/build.sh monitor` shows the serial console of the USB port; the full log console is UART0 on J40
(unless a configuration runs a module on the J40 UART: then the log is only in the app, Device → Log).

## 2. Connect

`npm run dev` and open http://localhost:5180 in Chrome (or `npm run dev:desktop`).

- USB: *Connect* → pick `Caznic-XXXX`. The header shows the device, battery and the link chip.
- Bluetooth: disconnect USB in the app, *Bluetooth* → `Caznic-XXXX`. Same screens, values update.
- Leave it connected for five minutes: the link chip stays green, no reconnects in the log.
- Bluetooth modes (Settings → Device, over USB): rename the device → a phone's Bluetooth scan shows the new name.
  *Button*: the device disappears from the scan; with no display in the configuration, hold PLUS and MINUS together
  for 2 s → it appears for 2 minutes. With an OLED (§6) in the configuration the same chord opens the device menu
  instead and the device stays hidden; its row *Bluetooth visible* (TRIG) makes it appear for 2 minutes.
  *Off*: an open Bluetooth connection ends and the device is not found. Set *Always* again afterwards.

## 3. On-board sensors (Dashboard)

- Battery voltage within 1 % of the supply; percentage plausible for the cell count (Settings → Protection).
- NTC temperature plausible (room temperature, rises when warmed with a finger).
- STAT LED on.

## 4. Buttons

- TRIG, PLUS, MINUS light up in *Controls* on the Dashboard when pressed on the HMI.
- A click on a virtual button in the app acts like the real one (tagged *virtual*).

## 5. LED strip (10 pixels)

Default configuration: PLUS / MINUS step the speed, the strip shows it as a bar. The brightness limit (30 %) holds.
The strip mirror in the app matches the real strip.

## 6. Qwiic modules

Plug them in **one at a time**, with the board powered. For each module:

1. *Configuration* tab → palette → **On the bus** → scan (↻). The module appears with its address.
2. Click it (or drag it onto the canvas). It shows live values on its ports within a second or two.
3. **Unplug** it: the module turns *missing* (no values, red state), nothing else stops.
4. **Plug it back in**: it recovers on its own (init runs again), values return.
5. *Apply* stores the configuration; after a power cycle the module runs again without the app.

| Module | Address | What to check |
|---|---|---|
| SHT40 | 0x44 | Temperature and humidity plausible; breathe on it → humidity rises |
| VEML7700 | 0x10 | Lux; cover it → value falls. Two boards share 0x10: only both together behind the PCA9546 |
| VL6180X | 0x29 | Distance; move a hand closer → value falls |
| LPS33HW | 0x5D | Pressure (hPa) and temperature plausible |
| ICM-20948 | 0x69 | Pitch and roll follow the board; lying flat ≈ 0° |
| MPR121 | 0x5A | Touch each of the 12 pads → its output turns on |
| Rotary encoder (seesaw) | 0x36 | Turn → position changes; press → button output; its NeoPixel follows the colour input |
| NeoSlider (seesaw) | 0x30 | Slide end to end → 0…100 %; its 4 NeoPixels follow the colour input |
| PCF8574 | 0x20 | `pin0…7` show the level on each pin; `low0…7` = on pulls that pin low |
| ST25DV16K | 0x53 (+0x57) | *Phone near* turns on while a phone with NFC is held against the tag |
| OLED 128×64 SSD1306 | 0x3D (0x3C by jumper) | Lines 1–4 and the bar show what the graph sends |
| OLED 128×32 SSD1306 | 0x3C | as above |
| OLED 128×128 SH1107 | 0x3D | as above (conflicts with the 128×64 OLED at 0x3D) |
| RGB matrix 13×9 IS31FL3741 | 0x30 (0x31–0x33 by jumper) | *Show* Level as bar: level 0…100 % fills the columns from the left; *Color*: the whole matrix in that colour (try pure red, green, blue: no channel mixed up); *Text*: "23.5" stands still, "HELLO" scrolls; full white is dimmed automatically; *Upside down* turns the picture |
| PCA9546 multiplexer | 0x70 | Found by the scan even when the configuration declares none; devices behind it show *ch 0…3* in On the bus, and adding one declares the multiplexer in the configuration. Two VEML7700 on two channels appear as two entries |

Fixed address conflicts: NeoSlider and the IS31FL3741 matrix (0x30; the scan tells them apart by their chips and
offers only the one that is plugged in), the two VEML7700 (0x10), the 1.3" and 1.12" OLED (0x3D; their controllers
cannot be told apart, so On the bus offers both there: pick the one on the desk). 0x45 is the on-board INA237. All Qwiic devices together share **3V3_EXT, limited to about 0.3 A**:
several displays plus NeoPixels can trip it; the app names the rail fault.

Known limits, so they are not mistaken for faults:

- NeoPixels at full white draw a lot (the NeoSlider alone roughly 150–240 mA): keep colours dim while testing.
- A PCF8574 is a 100 kHz part, and the whole bus runs at 100 kHz while one is in the graph: displays then refresh
  more slowly (128×128 about 5 frames per second).
- The ST25DV does not answer on I2C while a phone talks to it over NFC; single missed polls are normal then.
- VEML7700 picks its gain automatically (Vishay's procedure); after a big jump in light the first value can take a few
  hundred milliseconds.

## 7. Motor signal without load (USB power only)

J61 pin 2 shows a 1 kHz PWM whose duty follows the level while TRIG is held (scope).

## 8. MOT_EN

D23 lights while the motor runs; after TRIG is released MOT_EN drops only after the coast-down timeout (without a
tacho signal: 3 s).

## 9. ESC and turbine (battery, raise the current limit)

Start, step through the three speeds, stop. rpm is shown when the tacho is connected; MOT_EN drops when the tacho
reaches zero.

## 10. Over-current

Settings → Protection → current limit 2 A, run → cut within the INA237 alert, the fault is shown, *Reset* clears it.

## 11. Brush

On / off with load; D28 follows.

## 12. Configurations

Apply a changed configuration, unplug USB, power-cycle: the behaviour persists. Switch between the three example
configurations with one click in the header.

## 13. Safe mode

Hold PLUS + MINUS while powering up: the app shows *Safe mode*; outputs stay off until a configuration is applied.

## 14. Sleep

Leave the board idle for the sleep time (Settings → Power): it sleeps; a button wakes it and the press counts.

## 15. Xiaomi UART (experimental)

Only once the PWM path is confirmed and a Xiaomi ESC is at hand. Frames and timing follow the V1 firmware, which ran
the ESC; the V2 test firmware sent the same running frames and did not. The board is the first suspect: R606
(10 kΩ in series with TX after the level shifter U63, with a 100 kΩ pull-down) may leave too little of a low level at
the ESC's input.

1. **Signal level first, without frames.** Footer → **Expert**. *Configuration* tab → Motor → *Signal* **PWM**,
   JP60 at **3.3 V** (as on V1), ESC connected to J61 and powered. Set *Duty at lowest speed* and *Duty at full
   speed* to 100 %, Apply, hold the trigger: pin 2 is driven high and should read close to the logic level. Both at
   0 %: pin 2 is driven low and should read close to 0 V. A low between about 0.8 V and 2.5 V confirms the R606
   problem: bridge R606 or replace it with about 220 Ω before going on. Set both duties back.
2. *Signal* **Xiaomi UART (experimental)**. Apply.
3. If you have a logic analyser, put it on IO17 and on J61 pin 2 (9600 baud, 8E1). Hold the trigger. Expected, about
   0.3 s after V_MOT comes up (the soft start, no extra wait): one wake byte `FE`; 30 ms later
   `AC 03 07 02 55 02 00 02 00 00 00 65` (CTRL, mode 2 = mid); 40 ms after the start of the CTRL
   `AC 01 03 02 01 2C 00 33` (SETP, 300); 60 ms after the start of the SETP the next CTRL: a 100 ms cycle, about 25 ms
   of idle line before each SETP and 50 ms before each CTRL, as V1 had. *PLUS* / *MINUS* change the mode at once (no
   ramp): eco below 34 %, boost above 67 %.
4. Release the trigger: at once `AC 03 07 02 55 00 00 02 00 00 00 63` (CTRL, run bit off, the last mode repeated),
   30 ms later `AC 01 03 00 00 00 00 04` (SETP stop), and that pair twice more with 75 ms from each SETP to the next
   CTRL; done 250 ms after the release, then nothing while the motor coasts down. V1 cut the ESC's power at this
   point, so whether the stop frames alone stop it is new: note how long it spins on.
5. Look at the device log (the device chip in the header → *Log*, Expert mode). *Xiaomi ESC first reply: AC …*
   shows the first frame the ESC sent back; *Xiaomi ESC replied: … bytes, … frames; own frames echoed: …* follows
   every 5 s at most while replies come in, and at the switch-off. Frames mean the ESC understands us, even if the
   motor does not turn; own frames echoed mean TX reaches RX (wiring); no bytes at all point at wiring, power or the
   signal level. If the levels are right and the ESC stays silent, a build without the wake byte is the next thing to
   try (V1's probably never reached a running ESC).
6. Note whether the ESC reacts (beeps, spins, stops on release). If it does not, the captures above and one of an
   original Xiaomi controller are what risk R3 in the plan needs; switch back to PWM afterwards.

## 16. Actuators (servos, relays)

Only with a PCA9685 servo board (Qwiic, 0x40) and one servo on channel 1, with its own 5 V supply; a Modbus relay
board on J40 is optional. Nothing here may move unexpectedly: if it does, press STOP and note what happened.

1. *Configuration* tab → On the bus → scan: the PCA9685 appears at 0x40 as *PCA9685 servos*. Add it and connect a
   constant (90) to *Servo 1*. Do not arm.
2. The node shows *held*; the servo is limp (safe bytes: every channel off). Changing the constant moves nothing.
3. Arm (Dashboard): the dialog says "Arming lets … the servos move." Confirm: the servo goes to 90°, then follows the
   constant (0 and 180 are the ends; the pulse range is the expert parameters *Pulse at 0°* / *at 180°*).
4. STOP: within a tick the servo goes limp and the node shows *held*. Reset STOP and arm again: it returns to the
   constant's angle without a jump through 0.
5. Plug in an OLED (§6, e.g. the SSD1306 at 0x3D), add it from On the bus, and wait until it shows its screen: the
   device menu opens only on a display that works. Hold PLUS + MINUS 2 s (device menu): limp while the menu is open,
   back after leaving it (if still armed). Unplug the OLED while the menu is open: the menu closes.
6. Close the app during an armed preview: limp at once; the preview reverts after 10 s, and then the stored
   configuration decides (one with the servo board moves it, as it runs without the app).
7. Relay board (optional): an RS-485 adapter on the J40 UART with DE on IO2 (pull-down), board address 1. Add
   *Modbus relay board*: the app asks before using the J40 UART and warns about the boot text. Relays follow
   *Relay 1…4* only while armed; STOP switches them all off; *Relay 1 on…4 on* go invalid while held (reading the
   coils is a request, so it would send).
8. Sleep (Settings → Power) and reset: the servo is limp and the relays are off before the board goes down.

## 17. Code blocks

Custom blocks in C (DRIVERS.md "Code") with the two SDK examples. Needs the servo board and servo of §16; delete the
*PCA9685 servos* node first (both blocks claim 0x40). Make the two bundles in the repository:

```bash
cd Firmware/CaznicOS
node sdk/bin/caznic-driver.mjs bundle sdk/examples/demo_servo -o demo_servo.czpkg
node sdk/bin/caznic-driver.mjs bundle sdk/examples/demo_counter -o demo_counter.czpkg
```

1. Device panel → *Drivers* → *Load driver or package* → `demo_servo.czpkg` → *Install*. The dialog says what it
   moves and how the device holds it, then "Demo servo runs its own code and can command the module at I2C address
   0x40, 0x41, 0x42, 0x43, 0x44, 0x46 or 0x47 on Qwiic: it decides itself what it sends there." and "If its code
   fails or runs too long, the device stops its traffic and sends the safe bytes." Confirm.
2. Add *Demo servo* at 0x40 and connect a constant (90) to *Angle*. Do not arm: the node shows *held* and the servo
   is limp.
3. Arm: the servo goes to 90° and follows the constant. *Expert*: *MODE1 register* shows the chip awake (32 after
   power-up; 160 when the chip also flags a restart) and stays live.
4. STOP: within a tick the servo goes limp and the node shows *held*. The device sent the safe bytes `FD 10`, then
   the block's `drv_safe` put the chip to sleep: *MODE1 register* stays live (the poll only reads) and now has the
   sleep bit set (16, or 144 with the restart flag). Reset STOP and arm again: the servo returns to the constant's
   angle.
5. Armed, *Expert*: connect a constant 1 to the *Fault* input (an endless loop in `drv_write`). At once the node
   shows *too slow* (code `budget`, `drv_write: 2000000 instructions`) and the servo goes limp. The device starts the
   block again after 5 s; it fails the same way, and the third time the node shows *stopped*
   ("drv_write: 2000000 instructions, 3 times in a row") and stays off, the servo limp. Delete that wire: the new
   graph clears the stop, *Fault* is 0 again and the servo follows the angle. A constant 2 (a read outside memory)
   does the same with *crashed* (code `trap`).
6. Delete the node while armed: the servo goes limp (`drv_stop`, then the safe bytes).
7. Install `demo_counter.czpkg`: the dialog says "Demo counter runs its own code. It only reads its inputs and sets
   its outputs, within a fixed memory and time limit per step." Add *Demo counter* from *Custom blocks*: the
   inspector says "updates every 20 ms, one step behind", *Count* rises by 50 per second, *Label* shows `n=…`, and
   *Last count* has no value. Apply.
8. Delete the block (its `drv_stop` stores the count), then Undo: *Last count* shows the count it had, *Count* starts
   from 0 again. Apply, wait 10 s, then switch the power off and on: after the boot *Last count* shows the same value.
9. A board with 4 MB of flash: an ESP32-S3 with 4 MB flash and 8 MB octal PSRAM (an N4R8 module). Flash it from the
   app (*Flash* on the connect screen picks the 4 MB layout): the image with the VM (about 1.06 MB) fits the 1.5 MB app
   slot. It boots without errors in the log, connects, and steps 7 and 8 work on it (the packages go into its 896 kB
   of storage).

## 18. Bundled code drivers

The code drivers compiled into the firmware (DRIVERS.md "Examples"). Their test vectors are synthetic; these steps are
the first check on real parts, and a good run is worth keeping as a test vector (`drivers_test` with
`as_test_vector`).

**ICM-20948** (Adafruit 4554 or SparkFun, 0x69; 0x68 by jumper) on Qwiic, lying flat with the X arrow forward, away
from motors and steel; no *ICM-20948* node in the graph:

1. *Drivers* lists *ICM-20948 fusion* as bundled, native. Add it at 0x69: the node is *ok*, the inspector shows
   10 ms, back end native and about 1 ms of import time; a scan now shows 0x0C too (the compass through bypass).
2. Flat and still: *Roll* and *Pitch* 0 ± 2°, *az* about +1.00 g, *gx*–*gz* within ±2 °/s, *Compass* on, the field
   25–65 µT in total (central Europe: *mz* about −44 µT, the horizontal part about 20 µT).
3. Lift the Y side: *Roll* goes positive (about 90 at 90°). Dip the X side: *Pitch* goes positive.
4. X arrow to magnetic north (a phone compass): *Heading* about 0/360; 90° clockwise reads about 90. To calibrate,
   set the offsets to 0, turn the board through every direction, and set each offset to the middle of its axis's
   minimum and maximum: the error drops to a few degrees.
5. A fast 180° turn: the heading follows without overshoot. Shaking: roll and pitch stay within 1–2°. 60 s still:
   the heading stays within about 1°.
6. A magnet next to the board: *Compass* goes off, *mx*–*mz* have no value, the heading holds on the gyroscope. Take
   it away: the heading eases back.
7. Unplug and replug: the node goes *missing* and starts again cleanly.

**BNO085** (Adafruit 4754 at 0x4A, or SparkFun BNO080 at 0x4B; check the address jumper) on Qwiic:

1. *Scan*: 0x4A or 0x4B shows up. `i2c_transfer` reading 4 bytes gives `00 00 00 00` or a plausible SHTP header
   (length below 0x400, channel 0–5).
2. `drivers_test {id: "bno085", addr, polls: 20, trace: true}`: detect is ok and the log says
   "SH-2 part …, version …"; init is ok within about 0.3–1 s (the advertisement read as 256 bytes plus a continuation,
   then `01` on channel 1); the polls have values and the log has no "bad SHTP header".
3. Add the *BNO085* node. Flat with the X arrow to north (a phone compass): *Heading* ≈ 0, X arrow east ≈ 90. Tip
   the X arrow down: *Pitch* rises. Lift the Y side: *Roll* rises. If the heading is 90° off, the world frame
   assumption (east-north-up) is wrong. *Heading from* = *Gyro only*: 0 at the start, turning right increases it.
4. Turn the board slowly in a figure eight: *Calibration* (Expert) reaches 2–3 and *Heading accuracy* shrinks.
5. Short the board's RST pin to GND for a moment: the log says "the hub restarted: report enabled again" and the
   values come back within a poll or two.
6. Clock stretching: run the graph for 10 minutes; the node shows no `timeout` or `bus` errors. With a logic analyser
   on SCL/SDA (IO8/IO9), measure the longest time the BNO085 holds SCL low, above all during the advertisement read
   right after a reset. If it comes near the ESP32-S3's SCL timeout, or `timeout` errors appear, the I2C port needs a
   longer `scl_wait_us` (`hal_i2c.c`); try 100 kHz meanwhile.

