# Pedal_FW bring-up log

Running record of firmware changes, hardware issues, and debugging for the
STM32H743 + WM8904 guitar pedal. the history below is in date order.

---

### What the firmware does at start-up

1. CubeMX init, then `Init_State()` (ADC + pots) and `Init_Effects()`.
2. Makes the DMA buffer non-cacheable (MPU region 7), sets flush-to-zero.
3. `audio_start()`: SAI RX then TX with circular DMA; RX early/late frame-sync
   interrupts disabled so HAL cannot abort the DMA on a start-up glitch.
4. Retries `codec_init()` every 500 ms (with an I2C bus recovery between
   attempts) until it succeeds. `codec_init`: reset + ID check, clocks,
   start-up sequence (+100 ms settle), unmute DAC, headphones off, bias +
   VMID, charge pump + DACs + line outputs, IN1L input, line-out 0 dB.
5. Starts TIM7 (20 ms `Tick()`); the main loop runs `audio_watchdog()`,
   which restarts both SAI blocks if either stops.

Debug switch (effects.h): `DSP_PASSTHROUGH` skips the effects and copies the left input to both outputs.
Status variables in main.c for Live Watch: codecReady, codecError, codecAttempts,
i2cError, audioBlocks, saiRestarts, saiErrorA/B, inPeak, outPeak, outputActive.

Robustness kept from bring-up: I2C digital noise filter
(`I2C_DIGITAL_FILTER`), 3 tries per codec write (`CODEC_WRITE_TRIES`),
`WSEQ_SETTLE_MS`, bus recovery, SAI watchdog.

Effect configs in `effects.c` each point at a pot or a `FIXED(x)` constant.
All pots pass through `POT_HYSTERESIS` in `ioState.c`.

### Clock and peripheral configuration

| Item | Setting |
|---|---|
| HSE | 8 MHz, **bypass** clock source |
| SYSCLK | 299.3 MHz (VOS2), HCLK 149.66 MHz, timer clocks 149.66 MHz |
| SAI1 clock | PLL3P = 24.576 MHz (8 MHz / 5 x 122.88 / 8) |
| SAI1 block A | Master TX, 48 kHz, 24-bit I2S, MCLK out on PE2 (12.288 MHz), circular DMA1 Stream 1 |
| SAI1 block B | Synchronous slave RX, 24-bit, circular DMA1 Stream 2 |
| I2C1 | CSI 4 MHz kernel clock, 10 kHz (timing `0x00008BFF`), PB6 SCL / PB7 SDA |
| ADC1 | PLL2 32 MHz, 7-channel scan, TIM6 trigger 100 Hz, circular DMA1 Stream 0, 64.5-cycle sampling |
| TIM6 | Prescaler 299, period 4999: 100 Hz ADC trigger |
| TIM7 | Prescaler 299, period 9999: 20 ms `Tick()` |

### Pin map

| STM32 | Function | Codec pin / use |
|---|---|---|
| PE2 | SAI1_MCLK_A | MCLK, 12.288 MHz |
| PE5 | SAI1_SCK_A | BCLK, 3.072 MHz |
| PE4 | SAI1_FS_A | LRCLK, 48 kHz (low = left) |
| PC1 | SAI1_SD_A | DACDAT |
| PE3 | SAI1_SD_B | ADCDAT |
| PB6 / PB7 | I2C1 SCL / SDA | SCLK / SDIN, address 0x1A |
| PA6, PA7, PC4, PC5, PB0, PB1 | ADC | linpot_1, 2, 3, 4, 5, 6 |
| PC0 | ADC | batt_status_adc |
| PE11 / PE12 / PE13 | LEDs | stereo / effect / pedal status (unused) |
| PE14 / PE15 / PB10 / PB11 | LEDs | battery LEDs (unused) |

### Hardware state

- I2C lines twisted with ground, 100 ohm series resistors (fixed SAI clock
  interference on I2C).
- Charge pump caps: 2.2 uF electrolytics (CPVOUTN with + to ground).
  Ceramic X5R/X7R still recommended.
- LDO output: several 0.1 uF ceramics in parallel + 10 uF electrolytic.
- Codec may have been stressed by DBVDD running at 1.8 V earlier.

### Open issues

1. **`codec_init` needs several attempts** to succeed (failures seen at the
   start-up sequence and line-out steps). Likely still supply/noise related.
2. **No analog output confirmed yet** on LINEOUTL/R.
3. **Cold boot audio start** fix (frame-sync interrupts off + watchdog) not
   explicitly re-confirmed.

### Things still marked VERIFY

- `s24_to_f`: 24-bit samples assumed in the low bits of each 32-bit word. Confirm with a loopback.
- `codec_init` `LIN_VOL = 00101` assumed 0 dB input gain.
- WM8904 register bit positions in `analog_bias_enable()` / `line_outputs_enable()` (R4, R5, R15, R18, R22, R94, R98) were written from memory.
- MPU region 7 used for the DMA buffer must not clash with a CubeMX region.
- Charge pump flying capacitor (CPCA-CPCB) value against the datasheet.
- Interrupt priorities: everything is at 0; audio DMA should be highest.

---

## History

### 2026-10-15: effects refactor and project setup

**Effects module**
- Took the DSP from the earlier `pedal_audio.c` reference and refactored
  `effects.c` around config pointers (`const volatile float*`, each pointing
  at a pot or a `FLOAT_x` constant, all 0..1). Configs are read once per
  block, smoothed, and ramped per sample.
- Config mapping: delay length (20 ms to 1.67 s, exponential), sustain
  (0 to 0.9 feedback), delay strength (send), delay tone (800 Hz to 8 kHz
  repeat low-pass), chorus depth, speed (0.1 to 8 Hz), feedback strength
  (crossfeed 0 to 0.5), feedback length (5 to 40 ms centre delay), pan speed.
- Split the single mix into `configChorusMix` and `configDelayMix`.
- Implemented `stereo_state_t`, moved to `ioState.h` as `stereoState`:
  disabled (mono), ping-pong (repeats L, R, L... using taps at d and 2d,
  max delay halved), pan left / pan right (each repeat steps further to one
  side, step = pan speed). A mono output connection forces mono.
- Exposed `Init_Effects()` and `dsp_block()`; moved profiler macros to the header.

**Build and header fixes**
- `FLOAT_x` constants were defined in the header (multiple definition); moved to `effects.c`.
- `DE_MAX_SAMPLES` referenced an undefined `DE_LINE_COUNT`.
- `RECENCY_DARKEN` was undefined, so darkening was silently off; now defaults to 1.
- `ioState.h`: `Init_State` was `static`; enums declared stray variables;
  `globalTick` was never defined.
- `effects.c` and `ioState.c` were missing from the Makefile; added in a
  separate `C_SOURCES +=` block (re-check after each CubeMX regeneration).
- Linker script had no `.delay_ram` / `.dma_buffer` sections, so 400 KB of
  delay memory went into the 128 KB DTCM; added both as NOLOAD in AXI SRAM.
- `main.c`: `dma` and prototypes declared before use, `string.h` added,
  `Tick()` hooked to TIM7 via `HAL_TIM_PeriodElapsedCallback`.
- Added `.vscode/c_cpp_properties.json` so IntelliSense uses the ARM
  toolchain (the `uint32_t` errors were editor-only). Folder later removed.

**CubeMX**
- SAI1 block B added as synchronous RX, both blocks 48 kHz 24-bit with
  circular DMA. TIM7 interrupt re-enabled after a regeneration dropped it.
- ADC: circular conversion and circular DMA, 64.5-cycle sampling,
  LowPowerAutoWait off. TIM6 TRGO set to Update. Timer prescalers set to 299.
- Snapshot saved to `../Pedal_FW_snapshot_2026-10-15/`.

**Pots and ADC** (`ioState.c`)
- `Init_State()` calibrates the ADC, starts TIM6-triggered DMA scans, and
  waits up to 50 ms for the first result.
- `HAL_ADC_ConvCpltCallback` maps scan rank to pot (`ADC_RANK_TO_POT`,
  because CubeMX channel order is not pot order), scales with end dead zones,
  and smooths. Rank 7 goes to `battLevel`.
- ADC buffer placed in `.dma_buffer` (DMA1 cannot reach DTCM), with cache
  invalidation if the D-cache is ever enabled.

### 2026-10-18: first hardware test, passthrough

- Set chorus mix, delay mix, and delay send to 0 for signal in = signal out.
- Reported odd output; added `DSP_PASSTHROUGH` (raw SAI words straight
  through, no conversion or filtering).
- Passthrough also did not work: pointed at hardware.

### 2026-10-20 to 10-21: codec I2C link

- Added a 3-second poll of codec register 0 (expects 0x8904) with status
  variables and LED, and stopped `main()` returning when `codec_init` fails.
- Result: `HAL_ERROR`, `codecInitState = -1`; I2C error `0x04` (NACK).
  Scope at first showed no SCL activity; NACK means the address was clocked
  out, so the burst was being missed.
- Pin test (PB6/PB7 toggled as GPIO, codec disconnected): pins behave correctly.
- Scope trace `0011010 0 1 0`: correct address 0x1A, write, **no ACK**.
- Found DBVDD unpowered; powered it. Still NACK.
- Reviewed codec wiring: AVDD and the charge pump / VMIDC capacitors were
  confirmed present (initially listed as tied to ground).
- Added an I2C bus scan: no device answered at any address.

### 2026-10-22: link working, snapshot, I2C speed, SAI fix

- **Fixed: electrical connection issue.** Codec answered after 10 to 20 s
  from power-up, then consistently.
- Rolled back test code. `codec_init` now retries every 500 ms instead of
  `main()` returning. Added `codecReady`, `codecInitAttempts`, `codecInitLast`.
- Snapshot saved to `../Pedal_FW_snapshot_2026-10-22_working/`.
- Link lost again with no firmware change; restored the debug version; link
  came back; restored the snapshot.
- **I2C speed:** an attempt at 5 kHz appeared to make it faster (~500 ns
  pulses); 5 kHz is below the HSI 64 MHz minimum (~7.8 kHz), so CubeMX likely
  produced a wrapped timing value. Reverting did not change what was seen.
  Read back `I2C1->TIMINGR` and the clock select: both correct for 100 kHz,
  so the 500 ns activity was not the I2C clock (suspected SAI clock coupling
  or ringing). Moved I2C to the CSI 4 MHz clock; ran at 1 kHz, then 10 kHz.
- **SAI block A was 192 kHz requested, 96 kHz actual (-50% error), 16-bit**,
  while block B was 24-bit. Fixed in CubeMX to 48 kHz 24-bit with MCLK
  output on PE2. HSE changed to 8 MHz in the same session.

### 2026-10-22 to 10-23: audio path and codec analog

- Added debug tools: test tone (`DSP_TEST_TONE`), level meters, codec
  register dump. Moved the effects chain into `dsp_effects()`; `dsp_block()`
  now selects tone / passthrough / effects and updates the meters.
- `audioBlocks` stayed 0. Added `startupStage`, SAI start status, SAI error
  callback, DMA counters, and `errorHandlerCaller`. Result: working after
  reflash, but **not after a cold power cycle**.
- Set HSE to bypass in CubeMX: no change. Added LED stage display and
  Error_Handler / HardFault LED blinks.
- Cold boot reached stage 7, but `saiErrorCodeB = 0x84` (early frame sync
  + DMA) and `hdma_sai1_b.ErrorCode = 0x80`: HAL aborts the DMA on the RX
  block's early-frame-sync error, which depends on start-up timing.
  **Fix:** `audio_start()` disables AFSDET/LFSDET on block B after starting
  it; `audio_watchdog()` restarts both blocks if either stops (`audioRestarts`).
- Tone generated (`outPeakLeft` nonzero) but no analog output. Register dump
  showed R94 = 0, R22 = 0, R15 = 0. Made the dump repeat every second with
  "first after init" copies to detect a codec reset.
- Added `line_outputs_enable()` to `codec_init` (clocks, charge pump, DACs,
  line-out PGAs, then output stage in four steps) and `lineOutLeftFaults`.
- Probing: VMIDC -0.2 V, CPVOUTP/N 0 V. Charge pump flying capacitor
  (CPCA-CPCB) raised as a requirement.
- **Found wiring mistake: DBVDD was on 1.8 V** while 3.3 V I2C pull-ups and
  SAI signals drove the codec. Exceeds absolute maximum ratings; may have
  damaged the codec. Corrected to 3.3 V. CPCA/B, CPVOUTP/N, VMIDC still ~0 V.
- `codec_init` then returned `-1`. Made register reads switchable
  (`CODEC_REG_DUMP`) and init switchable (`CODEC_ID_ONLY`). ID-only connected
  on the first try.
- Re-enabled full init with `codecInitHistory`: `[0] = -3`, `[1] = -5`, then
  `-1`. The codec stops answering after a few transactions, before anything
  analog is enabled, so it is not a charge pump brownout.
- Added an I2C digital noise filter (3.75 us) and `i2c_bus_recover()`
  (clocks SCL to release a stuck SDA, sends STOP, re-initialises I2C1)
  before every retry.
- Result: failures now land on random steps (`-2, -1, -1, -5, -2...`), so
  recovery works but individual transfers fail at random. Added
  `I2C_STRESS_TEST`: 200 ID reads with SAI clocks off (`i2cStressNoSai`),
  then 200 with them running (`i2cStressWithSai`), counting OK / NACK /
  other error / wrong ID (with the last wrong value).
- **Stress test result: clean with SAI off, about 1/3 failures with SAI on.**
  Confirmed interference from the SAI clocks onto I2C.
- **Fixed in hardware: 100 ohm series resistors and I2C lines twisted with
  ground. 100% success rate with SAI running.**
- `codec_init` now gets through the start-up sequence and fails at `-15`
  (`line_outputs_enable()`). Added `lineOutEnableResult` (which sub-step)
  and `lineOutI2cError`.
- After the `-15`, later attempts fail at `-1`: the codec drops off the bus
  when the charge pump is enabled.
- **Found: CPVOUTN capacitor reverse-biased.** All three charge pump caps are
  10 uF electrolytic; CPVOUTN had - to ground, but CPVOUTN is the negative
  rail, so the cap was reverse-biased (near short) when the pump started,
  collapsing the supply and resetting the codec. Fix: + to ground, - to
  CPVOUTN, and replace it. Recommended: ceramic X5R/X7R for flying cap and
  both outputs at the datasheet values (roughly 1 uF flying, 2.2 uF outputs,
  to be checked against the datasheet).
- Replaced all three charge pump caps with 2.2 uF electrolytics (no ceramics
  on hand). **`codec_init` now succeeds:** first 4 attempts `-15`, then `0`.
  Codec stays on the bus through the failures. Cause of the early `-15`s not
  yet known (possibly charge pump start-up with the new caps). Next: check
  test tone on LINEOUTL/R, VMIDC, CPVOUTP/N.
- **Charge pump confirmed working:** CPCA/CPCB switching, CPVOUTP/N about
  +/-1.2 V. Line outputs still silent, VMIDC still -0.2 V, so VMID is off
  even though the start-up sequence completed.
- Added `analog_bias_enable()` before `line_outputs_enable()`: BIAS_ENA (R4),
  then VMID_ENA + VMID_BUF_ENA with the fast-start divider (R5), 50 ms, then
  the normal divider. Fails as `codec_init` `-16`. Bit positions from memory,
  marked VERIFY. Turned `CODEC_REG_DUMP` back on.
- With `analog_bias_enable()` in, every attempt fails at `-15`:
  `lineOutEnableResult = -2` (charge pump write), I2C error `0x04`. The
  bias/VMID writes and the R22 write succeed, then the codec stops
  answering. So enabling VMID knocks the codec off the bus.
- Suspect VMIDC is tied or leaking to CPVOUTN (VMIDC read -0.2 V with VMID
  off, and CPVOUTN is the only negative node), so the VMID buffer fights the
  charge pump. Checks requested: resistance VMIDC to CPVOUTN and neighbours,
  VMIDC cap polarity, VMIDC voltage with VMID off once the pump runs.
- Added `CODEC_VMID_ENABLE` switch (1 = run `analog_bias_enable()`).
- Different boots now fail at `-15` or succeed, with VMID working on the
  successful ones. Line outputs still silent; a thin ~12 kHz blip on them is
  noise. `lineOutLeftFaults = 0x380` steady, which is what the check reports
  when every register read fails, so the codec probably stops answering
  after `codec_init` succeeds. Fixed the check to report only `0x200` on
  failed reads. Dump now counts failed reads (`codecDumpLastFails`,
  `codecDumpBadRuns`) and runs a bus recovery when any fail.
- Pattern so far: the codec drops off the bus around whichever step powers
  up its analog section. Leading suspect: supply (current limit, regulator,
  or local decoupling) sagging under charge pump / output stage load.
- **`lineOutLeftFaults = 0x17F` with reads succeeding:** clocks, VMID, bias,
  charge pump, DAC, line-out PGA and output stage all off, DAC muted. That
  is the codec's power-on reset state: **the codec resets itself after
  `codec_init` powers up its analog section.** Supply dipping below the POR
  threshold is the leading cause. Checks: supply current limit / regulator
  rating, scope DCVDD and AVDD at the codec on a falling trigger, bulk
  capacitance (10-47 uF) at the codec, short heavy supply and ground wiring.
- **Supply dips found:** DBVDD (3.3 V) dips below 3.0 V and CPVDD (1.8 V)
  dips to ~1.3 V, both at ~12 kHz (12.288 MHz / 1024: charge pump switching).
  CPVDD dips are far below the 1.71 V minimum; if CPVDD shares the feed with
  DCVDD/AVDD the core resets. DBVDD dipping suggests ground bounce.
  Fixes: decoupling right at CPVDD/CPGND (ceramic ideal, large electrolytic
  for now), separate CPVDD feed, short heavy grounds, check supply limit,
  check the line-out load. Confirm test: `CODEC_ID_ONLY 1` (pump off).
- Found some codec supply decoupling caps were not connected to ground;
  fixed. Rails still dip, little change.
- Next: check the 1.8 V LDO's input/output caps against its datasheet (some
  LDOs oscillate without the right output cap), and compare dips at the LDO
  output vs the codec pin, and with the charge pump off (`CODEC_ID_ONLY 1`).
- Fixed LDO output caps (several 0.1 uF ceramics in parallel + 10 uF
  electrolytic, datasheet calls for >= 1 uF ceramic). Noise much better.
  Rails now mostly above 1.7 V, occasional 1-10 us dips to ~1.6 V.
- Repeated boots still land randomly on: success, `0x200` (reads failing
  after init), or `0x17F` (codec back at reset state).
- New theory: post-init I2C traffic (the 1 s register dump) is corrupted by
  noise now the charge pump runs; any write to R0 is a software reset, so a
  corrupted transfer can reset the codec. Test: `CODEC_REG_DUMP 0` so there
  is no I2C after `codec_init`, then check the tone on LINEOUTL/R and VMIDC.
- With no post-init I2C: never a tone; ~10-pulse 10 kHz bursts every <1 s
  were the codec_init retries (address byte + NACK). Later boots: `-9`
  (R90 write right after the start-up sequence) ~15 times, then success.
- Theory: `wseq_wait_idle()` returns before the sequencer is really done, so
  the R90 write lands while the codec ignores normal writes. Added
  `wseqWaitMs` and `wseqFirstRead` (R112 bit 0 should read 1 at first), a
  100 ms settle after idle (`WSEQ_SETTLE_MS`), and up to 3 tries per codec
  write (`CODEC_WRITE_TRIES`, count in `codecWriteRetries`).

### 2026-10-25: fresh start

- Saved the full debug version to `../Pedal_FW_snapshot_2026-10-25_debug/`.
- Removed all debug features: test tone, passthrough, level meters, DSP
  profiler, codec register dump and left-output check, I2C stress test,
  init history and status variables, start-up stage LEDs, Error_Handler /
  HardFault LED blinks, SAI error callback, DMA counters, and the
  `CODEC_ID_ONLY` / `CODEC_REG_DUMP` / `CODEC_VMID_ENABLE` switches.
- Kept the functional fixes: SAI frame-sync interrupt disable + watchdog,
  codec retry loop with I2C bus recovery, I2C digital filter, codec write
  retries, sequencer settle delay, explicit bias/VMID and line-out enable.
- `codec_init` error codes renumbered: -9 headphone disable, -10 bias/VMID,
  -11 line outputs, -12 to -15 input path, -16 line-out volume.
- Re-added one debug switch: `DSP_TEST_TONE` in `effects.h` (default 1).
  When 1, `dsp_block` ignores the input and plays a 1 kHz, -12 dBFS sine on
  both outputs. Set to 0 for the effects chain.
- Added live status variables in `main.c` (Live Watch): `codecReady`,
  `codecError` (last `codec_init` code), `codecAttempts`, `i2cError`,
  `audioBlocks` (+1500/s), `saiRestarts`, `saiErrorA/B`, `inPeak`, `outPeak`
  (1 s peak, 8388607 = full scale) and `outputActive` (out > -60 dBFS).
- Probing: MCLK at the codec has decent swing but a rounded, clock-like
  shape (judged acceptable). All other probe points as expected except the
  line-out pins, which show no tone.
- Added a codec register dump: `codecRegs[256]` (index = register number,
  0xDEAD = read failed), `codecRegsFailed`, `codecDumps`. Filled once after
  `codec_init`; set `codecDumpRequest = 1` in the debugger to refresh.
- First register dump (2026-10-25): output path configured as intended.
  R5 = 0x43 (VMID on, normal), R15 = 3, R18 = 0x0E (DACs on), R21 = 0x0C05
  (256 fs, 48 kHz), R22 = 6, R25 = 0x0A (I2S 24-bit), R30/31 = 0xC0 (0 dB),
  R33 = 0 (unmuted), R59/60 = 57 (0 dB, unmuted), R94 = 0xFF, R98 = 1,
  DC servo finished (R77 = 0x3F1F). Unreadable (0xDEAD): R7, R24, R48, R58,
  R61, R65, R92, R108. R24 (DAC data source) and R61 (line-out bypass
  select) are the two that still matter. Some of those are real registers,
  so I2C reads still fail now and then.
- Dump reads now retry 3 times. Added a debugger register write:
  `codecWriteReg`, `codecWriteVal`, `codecWriteRequest`, `codecWriteResult`
  (a fresh dump follows each write).
- Re-dump: R24 = 80 (0x50, default, DACs take the normal audio-interface
  channels), R61 = 0 (line outs fed from the DACs, bypass off). The whole
  DAC-to-line-out path is configured correctly. Remaining I2C read failures
  are put down to breadboard wiring noise.
- Next: bypass test (R61 = 3 with a signal on IN1L) to split the analog
  output stage from the DAC/digital side.
- Issue: after the first dump, every later dump (and the debugger write)
  failed on all reads. Likely cause: a failed read left the I2C bus or the
  peripheral stuck busy, and nothing recovered it outside the init loop.
  Fix: `i2c_bus_recover()` before servicing any debugger request and after
  each failed dump read. Added `i2cLastStatus` (1 error, 2 busy, 3 timeout);
  `i2cError` now also updates on dump failures.
- Dump after a debugger write works (recovery fix confirmed). Bypass test
  (R61 = 3): nothing obvious; with ~2 Vpp on IN1L only a very small signal
  on the line out. 2 Vpp is above the input full scale, so a healthy
  path should give a large output: points at the line-out stage, its load
  or the pins. Next: max input/output gain via debugger writes (R44 = 31,
  R59/R60 = 191), check inPeak, and try the headphone outputs (R90) as a
  second output stage.
- Unpowered resistance LINEOUT to GND: ~70 ohm (expected several kohm).
  A load or short on the line out would explain the tiny bypass output.
  Next: find what it is (compare other output pins, disconnect downstream,
  look for bridges to the grounded LINEOUTFB pin).
- Powered, LINEOUTL/R read ~20 kohm to GND, so the 70 ohm unpowered
  reading was the chip's unpowered structure, not a real short. In bypass
  the small line-out signal follows the input frequency, but changing R44
  / R59 / R60 gain does nothing. A real bypass signal would scale with
  those gains, so this is probably the input coupling across the wiring
  and the output stage is not actually driving. Next: mute/disable test to
  confirm coupling, then the headphone outputs (R90).
- Mute test: the small "bypass" wave stays with input muted and line
  outputs off, so it is coupling from the wiring, not the codec.
- Headphone outputs (R90 = 17, 51, 119, 255; R57/R58 = 185, read back 57
  because the VU bit is write-only): same result as the line outs, no output.
- Conclusion so far: both output stages are configured on (registers read
  back correct) but neither drives its pins, from the DAC or the bypass.
  The parts they share: charge pump rails (CPVOUTP/N, the only supply for
  the output amps), VMID/bias, the HPOUTFB/LINEOUTFB ground references, and
  the chip itself. Given the earlier reversed CPVOUTN capacitor and DBVDD
  mistake, a damaged codec is now the leading suspect.
- Remeasured: everything checks out except VMIDC = -0.2 V (should be about
  AVDD/2 = 0.9 V) while R5 = 0x43 says VMID is on. The output amps are
  referenced to VMID, so this alone explains both output stages being dead.
  A negative VMIDC can only come from the negative charge-pump rail
  (CPVOUTN) or a ground offset, so suspect a leak/short or miswire between
  VMIDC (or its capacitor's ground side) and CPVOUTN. Next: R98 = 0 and
  R5 = 71 tests, unpowered resistance VMIDC to CPVOUTN / GND.
- VMID tests: R98 = 0 (charge pump off) made no difference, so CPVOUTN is
  not the cause. R5 = 71 (VMID_RES = 11, 2 x 5k fast-start divider) pulled
  VMIDC up to ~0.8 V. So the VMID circuit works but something loads VMIDC
  hard: the normal 2 x 50k divider cannot hold it up, the 2 x 5k one
  nearly can (works out to roughly a 20 kohm load). VMIDC cap is a 10 uF
  electrolytic, correct polarity. Suspects: leakage in that electrolytic,
  or another path on the breadboard row. Next: check output with R5 = 71,
  then remove/replace the cap (4.7 uF X5R/X7R ceramic preferred).
- VMIDC with the cap removed and nothing else attached: 0.45-0.5 V in
  normal mode (expected ~0.9 V). So the load is at the chip/breakout pin,
  not the cap. Fast-start mode (VMIDC ~0.8 V) still gives no line output.
- Conclusion: VMID node loaded by ~20-25 kohm from inside the chip or its
  pad/breakout, and the output stages do not drive even with VMID mostly
  restored. Most likely a damaged codec (history: DBVDD miswire, reversed
  CPVOUTN cap, supply dips). Last check before replacing: unpowered
  VMIDC-to-GND resistance and solder bridges at the pin/exposed pad.
- Unpowered, nothing attached: VMIDC to GND = 1.7 kohm; VMIDC to
  CPVOUTP/N drifts 20 kohm to 2 Mohm (meter charging the charge-pump caps,
  not meaningful). 1.7 kohm to ground is a real low-resistance path at the
  pin: a solder bridge / pad short or internal damage. Next: reverse-lead
  check, inspect/reflow the codec, else replace it.
- Reverse-lead check, VMIDC to GND: 1.7 kohm one way, ~14 kohm the other.
  Asymmetric, so it is a diode-like path (internal protection structure),
  not a solder bridge (which would read the same both ways). A healthy one
  would be very high in the reverse direction; 14 kohm means it leaks.
  Verdict: codec damaged internally at the VMID node (and output stages do
  not drive). Replace the codec.

### 2026-11-01: replacement codec

- New WM8904 installed. No firmware change: `DSP_TEST_TONE` = 1, build up to
  date. Not yet tested on the new chip. First checks: VMIDC to GND high in
  both directions unpowered; VMIDC about 0.9 V powered; 1 kHz tone at about
  0.7 Vpp on LINEOUTL/R.
- First power-up: `codecError` = -1 (first I2C write, the reset, fails).
  VMIDC and the charge-pump rails at 0 V, which is expected because the
  codec was never configured. Points at I2C, power or soldering on the new
  chip, not the analog side. Checking `i2cError`, chip supplies, orientation
  and the SCL/SDA joints.
- **Milestone: first real analog output.** The replacement codec comes up
  and LINEOUT shows a real sine. The new chip needed some solder joints redone
  first. The old chip's leaky VMIDC reading still points to damage.
- Test tone changed from sine to triangle (same 1 kHz, -12 dBFS) to confirm
  the scope is showing the firmware's signal.
- Triangle test tone confirmed on the scope after redoing solder joints.
- Added `DSP_PASSTHROUGH` (default 1), `DSP_TEST_TONE` now default 0, effects
  still off. Raw left input words go to both outputs. Not yet tested.
- Input-to-output passthrough works. The audio path is confirmed end to end.
- Input stage issue: a function generator driven directly into the op-amp
  input overrides the 1 Mohm bias to 1.85 V, so the input swings negative.
  Moving the generator's ground to 1.85 V did not help. Likely fix: series
  input capacitor between the source and the bias node (a guitar pickup
  would pull the bias down the same way without one).
- Input bias fixed with a series capacitor at the op-amp input.
- Simple delay config for a guitar and amp test: `DSP_PASSTHROUGH` = 0,
  DelayLength 0.75 (about 550 ms), Sustain 0.5 (feedback 0.45), Mix 0.5,
  Strength 1, ChorusMix 0, `stereoState` = STEREO_DISABLED (same signal on
  both outputs). Configs are still fixed constants, not pots. First run of
  the effects chain on real audio; not yet tested.
- First guitar and amp test: nothing heard when playing; connectors checked
  by the user. Cause not found yet. Reading through the effects code showed
  no obvious fault, but it has not run on real audio here. Next: `inPeak` /
  `outPeak` while strumming to split input, firmware and output.
- Guitar test meters: `inPeak` 6166549 (about 0.52 V peak at IN1L by the code's
  full-scale figure), `outPeak` about 5146342, so signal passes through the
  firmware. A very hard strum started a 1-2 kHz tone that lasted until power
  off. Cause not known. Leading concern: op-amp output overdriving IN1L past
  the codec's supply rails and latching it up. Other candidates: output-to-input
  coupling, amp/pickup feedback. The delay's feedback (0.45) should not be able
  to sustain a tone by itself. Next: limit the level at IN1L, check new chip
  (VMIDC), scope LINEOUTL, take meter readings if the tone returns.
- Guitar and amp now working, cause was unintentionally grounding output line.

### 2026-11-03: first pot

- 10 kohm pot wired to pot 1 (PA6, linpot_1) between 3V3 and GND.
  `configDelayLength` now points at `pots[0]`: 20 ms to 1.67 s, exponential,
  about 180 ms at mid travel. First use of the pot ADC path. Builds; not yet
  tested on hardware. Config in the code at this point: delay Strength,
  Sustain and Mix 0.5, ChorusMix 0. To check: `pots[0]` sweeps 0 to 1 in Live
  Watch, and no pitch wobble on the repeats with the knob still (ADC noise
  moves the delay time, most at long settings).
- Warble heard on the repeats with the pot in control. Assumed cause: ADC noise
  moving the delay time, which bends the pitch (not yet confirmed). Added
  `POT_HYSTERESIS` (0.004, about 16 ADC counts) on all pots in `ioState.c`.
- Delay length mapping changed from exponential to linear. Builds; neither
  change tested on hardware yet. To check: `pots[0]` holds still in Live Watch
  with the knob untouched. If it holds and the warble remains, the pot is not
  the cause.

### 2026-11-05: code cleanup

- Snapshot before the cleanup: `../Pedal_FW_snapshot_2026-11-05_pre_cleanup/`.
- `effects.c` cut from 388 to 279 lines, `effects.h` from 84 to 49. Removed
  `ctrl_t` and `read_configs` (smoothing now lives in `ramp_to`), the `FLOAT_x`
  constants (replaced by `FIXED(x)`, any value works), the config clamp, the
  `INPUT_INVERT` and `RECENCY_DARKEN` switches (both were always on), and
  `CH_MASK`. `ch_read` and `dl_read` merged into `line_read`.
- `DSP_TEST_TONE` and `DSP_PASSTHROUGH` kept, but now set only in `effects.h`,
  no longer from the compiler command line.
- `Init_Effects` now only clears the delay line. The DSP state loads in the
  first audio block, which glides up from 0 over that block (0.67 ms). This
  runs before the codec is configured, so it should not be heard.
- `ramp_t` must keep its smoothed value `s` apart from `v`. A first version
  merged them, and tiny steps rounded away at long delays, leaving the delay a
  few samples short of its target.
- Checked on the PC against the old code, patched to the same start-up: 20 s of
  test signal with moving pots, all stereo modes, output bit-identical. Against
  the unpatched old code, the start-up change alone gives rounding-level
  differences (about -65 dBFS, up to -27 dBFS in pan modes). Not yet tested on
  hardware.
- Removed the codec register dump and debugger register write (`codecRegs`,
  `codecDumpRequest`, `codecWriteRequest`, `i2cLastStatus` and related) and
  `DSP_TEST_TONE`. No I2C traffic after `codec_init` now. All are still in the
  pre-cleanup snapshot.
- Comments changed to short `/// @brief` (`///<` for struct fields and tables).
  Short names replaced in `effects.c`, `ioState.c` and our code in `main.c`:
  `st` is now `dsp`, `dma` is `audioBuffers`, `HALF` is `HALF_WORDS`, `DE_*` is
  `DELAY_*`, `CH_*` is `CHORUS_*`. DSP output still bit-identical on the PC.
  Not yet tested on hardware.

### 2026-11-05: overdrive and reverb

- Added both to `effects.c`. Chain is now overdrive, chorus, delay, reverb. Each
  is off at mix 0, and both still use CPU when off.
- Overdrive: high pass, mid boost, `soft_clip` (rational approximation of tanh,
  chosen over `tanhf` for per-sample cost), then 2-pole tone low-pass and a low
  shelf. Mono, no oversampling.
- Reverb: 2 allpass diffusers into a 4-line feedback delay network with a
  Hadamard mix and damping. Its 47 KB of buffers are in DTCM.
- Checked on the PC only: existing chain bit-identical at mix 0, overdrive EQ and
  distortion as designed, reverb stable with everything at maximum. CPU load not
  measured and not yet tested on hardware. If audio glitches or `saiRestarts`
  climbs, suspect load first.
- Issue reported: chorus sounds like aliasing at certain settings (which settings
  not yet known). No code changed. PC measurements with test tones: hard clipping
  at the output when crossfeed resonance overloads a hot input (0% of samples at
  strength 0.2, 7% at 0.6, 39% at 1.0, 0.7 amplitude 1 kHz); linear interpolation
  artefacts (a cubic read improved them about 16 dB at low crossfeed, but raised
  resonance at high crossfeed). The per-block LFO made no measurable difference.
  Clipper aliasing at gain 30 with ideal filters: -19 dB at 1x, -34 dB at 2x,
  -63 dB at 4x. Next: check `outPeak` for 8388607 at the bad settings.

### 2026-11-05: compressor and cubic chorus read

- Chorus lines now use a 4-point cubic read (`chorus_read`). The delay keeps its
  linear read (`delay_read`). `line_read` removed.
- Added a feed-forward compressor at the front of the chain, after the DC blocker
  and before the overdrive. Peak envelope per sample, gain recalculated per block.
  Off at mix 0, and still uses CPU when off.
- Checked on the PC only; not yet tested on hardware. CPU load still not measured.

### 2026-11-05: muddy chords with overdrive and reverb

- Issue reported: with overdrive and reverb on, some chords sound good and others
  muddy, Em worst. Cause not found. PC test with synthesised chords did not single
  out Em: its added clipper tones and low-end share match the other full chords,
  and Em against E major showed the minor third is not the cause. Power chords gave
  about 8 dB fewer added tones. Next: `inPeak` and `outPeak` on Em against a chord
  that sounds good, to look for level overload in the real signal path.

### 2026-11-05: input lost after rewiring the pots

- After the pots were wired in again, `inPeak` and `outPeak` read only a few
  thousand (about -66 dBFS) after a hard strum. `inPeak` is measured on the raw
  input before any DSP, so the effects and pot configs cannot cause this.
  Suspects: a wire bumped in the analog input path (op-amp, series cap, IN1L),
  the op-amp supply, or the codec resetting after init. Not yet checked.
- Pots removed again: still no input. Firmware ruled out: `main.c` and
  `ioState.c` have not changed since chords were last played through the pedal,
  and the build on the chip has `DSP_PASSTHROUGH` = 1, so no effects run. The
  only other changes are effect constants. Fault is in the analog input path or
  the codec.
- **Fixed: op-amp not making contact.** Its pins are very short and looked
  seated in the breadboard but were not connected. Hardware only, no firmware
  change. When the input goes quiet, check the op-amp is fully seated first.

### 2026-11-06: pots 2 and 3 on Nucleo Ethernet pins

- Pot 2 (PA7) only moved at the very end of its travel, pot 3 (PC4) not at all.
  Firmware checked: both pins analog, scan mapping correct. Measured: the STM32
  side pulls PA7 down. Likely cause: on the Nucleo-144 board PA7, PC4 and PC5 go
  to the Ethernet PHY (RMII) and PB0 to LED LD1, so pots 2 to 5 are all on taken
  pins. PB13 (`is_charging`) is probably also an RMII pin. To be checked against
  the board manual (UM2407).
- Candidate replacements on ADC1: PA3 (A0), PA4, PA5, PF11, PF12. Not yet moved.
- CubeMX regenerated with 4 pots: `pot_1` PA3, `pot_2` PA4, `pot_3` PA5,
  `pot_4` PA7, plus the battery on PC0. Scan order is PA7, PA4, PA3, PA5, PC0.
  `ioState.c` updated to match (5 conversions, battery at rank 4, new rank table)
  and `LINPOT_COUNT` set to 4. User code, clocks, SAI, I2C, timers, linker
  sections and Makefile entries survived the regeneration. Builds, not yet tested
  on hardware. `pot_4` is still on PA7, the pin pulled down by the Nucleo Ethernet
  PHY, so expect it to misbehave.

### 2026-11-07: configs as inline functions

- Every effect config is now a `static inline float configX(void)` in
  `effects.c` returning a constant or `pots[n]`, used as `configX()`. The `F()`
  macro is gone from `effects.h`. Values unchanged: DSP output bit-identical on
  the PC in all stereo modes. On the target all 24 are inlined, and powf/expf
  calls on constant configs are now worked out at compile time. Builds, not yet
  tested on hardware.

### 2026-11-07: 5-pot control plan

- Configs now driven by five named pots in `effects.c`: `potDrive` (pots[0]),
  `potReverbChorus` (pots[1]), `potDelay` (pots[2]), `potMix` (pots[3], on PA7),
  `potTone` (fixed 0.5 until pot 5 is wired). Shapes come from `rise()` and
  `hump()`. Added a master dry/processed mix and an output tilt EQ (+/-6 dB about
  800 Hz) at the end of the chain. Config helpers marked `ALWAYS_INLINE`, since
  -Og left the multi-line ones as calls.
- PC check: mappings follow the plan, output does not clip except at the most
  extreme settings with noise input (0.01% of samples), tails die away, and mix 0
  gives the dry input back. Not yet tested on hardware. `potMix` reads near 0
  while pot 4 is on PA7, which makes the output almost dry.

### 2026-11-07: distortion, linear delay knob, earlier chorus

- Added a high-gain distortion (`distortion_process`): two 150 Hz high passes,
  soft clip at 20x to 200x gain, 6 kHz smoothing, hard clip, mid scoop between
  250 Hz and 1 kHz, then a 2-pole cabinet low-pass set by tone. Fed from the
  compressor output, in parallel with the overdrive, and crossfaded in over drive
  0.9 to 1.0. Level matched to the overdrive on the PC, so the hand-over has no
  jump. Aliasing measured at -25 dB at full gain on a 1.66 kHz tone (no
  oversampling).
- Delay knob now sets the delay time linearly. Chorus depth now peaks at
  reverb/chorus 0.65 instead of 0.75.
- Builds, not yet tested on hardware.

### 2026-11-08: 2x oversampling and ADAA on both clippers

- Overdrive clip, and both distortion clip stages with the filter between them,
  now run at 2x through a 31-tap half-band filter (flat to 18 kHz, -0.27 dB at
  20 kHz, 58 dB rejection above 30 kHz), with first-order antiderivative
  anti-aliasing (`soft_clip_adaa`, `hard_clip_adaa`).
- Adds about 15 samples (0.3 ms) of latency on the clipper paths; measured 14.79.
  The dry and compressed paths crossfaded against them are delayed by
  `OVERSAMPLE_LATENCY` (15) so the blend does not comb filter.
- PC results against the previous build: aliasing on a 1.66 kHz tone from -29 to
  -49 dB (overdrive, 30x) and -24 to -48 dB (distortion, 200x). Below 8 kHz it
  dropped to -60 to -89 dB. Drive-0 chain identical to the old one delayed by 15
  samples, apart from echoes of the first block's start-up ramp.
- Reverb tone now follows the tone pot over 0.5 to 1 (0.75 at the placeholder).
- PC run time up about 1.8x over the previous build. CPU load on the STM32 still
  not measured. Builds, not yet tested on hardware.

### 2026-11-08: codec_init hangs on the first attempt

- After 2x oversampling + ADAA, the STM32 hung in the first `codec_init` attempt
  and never retried. Likely cause: CPU overload. Audio starts before
  `codec_init`, the audio interrupts are at priority 0 and SysTick at 15, so a
  `dsp_block` longer than one block (0.67 ms) stops HAL_GetTick, and the first
  I2C timeout or HAL_Delay never returns. Not yet confirmed on hardware.
- Changes: `audio_block` outputs silence and skips the DSP until `codecReady`;
  new `dspLoad` (worst `dsp_block` time per second, % of a block, from the DWT
  cycle counter); instruction cache on; `effects.c` built with `-O2` (Makefile
  target-specific `OPT`, re-check after each CubeMX regeneration; the rest stays
  -Og). Builds, not yet tested on hardware.
- Confirmed by the user: with DSP skipped until `codecReady`, I-cache on and
  `effects.c` at -O2, the codec connects and audio works.

### 2026-11-08: chorus reshaped, less gain high on the drive knob

- Guitar fed back from drive 0.8. PC measurement of small-signal gain (quiet
  input, which is what feedback sees): +18.8 dB at 800 Hz at drive 0.8, +49 to
  +52 dB at 1.0. The rise from 0.65 to 0.8 was the compressor's makeup gain.
  Changes: compressor makeup 0.3 to 0.1, overdrive drive top 1.0 to 0.7, distortion
  gain config top 1.0 to 0.3 (20x to 40x instead of 20x to 200x). Now +16.0 dB at
  0.8 and +31 to +35 dB at 1.0. The distortion still gives about +27 dB at its
  lowest gain, so the top of the knob stays the most feedback-prone.
- Chorus side of pot 2: subtle at about 1.2 Hz from 0.5, then from 0.7 the mix,
  depth, crossfeed and centre delay all rise and the rate slows to 0.5 Hz (mix
  0.95, crossfeed 0.9, 60 ms at 1). Chorus line input now scaled by
  sqrt(1 - crossfeed^2) so heavy crossfeed keeps its level without overloading.
  PC: pick contrast (level just after a pick against just before the next) 20 dB
  dry, 0.2 dB at 1; no clipping even with hot picking; the tail is at -43 dBFS 2 s
  after the last note and still dying away. Builds, not yet tested on hardware.
- User wants no feedback anywhere on the drive knob. Gain trimming alone could not
  do it without losing the distortion (the safest gain setting still reached
  +15 dB and was 6 dB quieter than clean at drive 1), so the user chose a noise
  gate. Added a downward expander on the overdrive and distortion inputs only
  (clean path never gated): peak envelope, 0.5 ms attack, 100 ms release, 2 dB cut
  per dB below threshold, -60 dB floor, per sample. Threshold -50 dBFS up to drive
  0.6, rising to -36 dBFS at drive 1 (`configGateThreshold`).
- PC: worst gain over 200 Hz - 2.4 kHz for inputs at -50 dBFS and below is now at
  most +10.7 dB at any drive (fed back at +18.8 dB), and -8 dB at -60 dBFS at
  drive 1 (was +35 dB). Loud playing unchanged: strum levels identical, no
  chatter (largest 5 ms step 0.3 dB). Quiet tails at high drive now fade faster.
  A loud note held into the amp can still feed back. Builds, not yet tested on
  hardware.
- Distortion too loud: the user had to turn everything down. Measured (PC, plucked
  notes with a pick click): not a pick spike (at drive 1 the pick peak is level with
  the note body, clean is 6.6 dB above it), but overall level: drive 1 put hard and
  soft picks alike at about -3 dBFS, against -7 (hard) and -17 dBFS (soft) clean.
  Faster compressor attack or more gain made no difference. Distortion level
  0.75 to 0.40: hard picks now -8.1 dBFS at drive 1 (clean -7.4), easing down
  smoothly from drive 0.9. Soft picks stay about 8 dB above clean, as distortion
  evens out dynamics. Builds, not yet tested on hardware.

### 2026-11-08: lead drive, gate removed, chorus cleaned up

- Noise gate removed at the user's request. The top of the drive knob can feed
  back again: quiet-signal gain at drive 1 is now +52 dB (PC).
- Top of the drive knob (0.8 to 1): compressor threshold -26 to -34 dB, ratio
  about 2.7:1 to 9:1, makeup +2.4 to +9.6 dB; distortion gain range 20x to 126x.
  Mid scoop removed from the distortion (user choice from four filters); in its
  place a +6 dB mid push (500 Hz - 1.6 kHz) before the clipping, for a lead sound.
  PC: at drive 1 a note now takes 4.5 s to fall 20 dB (was 2.3 s), soft picks
  3.4 s (was 1.3 s), and hard and soft picks come out at the same -9 dBFS.
- Chorus: feedback now read from the unmodulated centre delay, so passes are not
  pitch shifted again; 5 kHz low-pass in the feedback and 8 kHz on the wet output;
  centre delay rate-capped (`CHORUS_CENTRE_GLIDE`, under 1 cent) instead of the
  65 ms glide that turned knob moves and pot noise into pitch bends; depth now
  smoothed slowly. PC, knob held: pitch wander at 0.8 / 0.9 / 0.98 is 20 / 24 /
  18 cents (was 42 / 42 / 41); top end above 8 kHz 1-7 dB lower. Picks still
  smeared at 1 (contrast 0.3 dB). Hot picking at 1 reaches full scale on 0.22% of
  samples (was 0). A knob-move pitch test was confounded by the mix change and is
  not conclusive. Builds, not yet tested on hardware.

### 2026-11-08: drive stripped back, pot 3 removed, delay on the chorus knob

- Drive knob is now overdrive then distortion only. Compressor off (mix 0, not on a
  pot). Overdrive fades in by drive 0.3, gain 1.4x to 7.6x up to 0.6, level 0.5.
  Distortion crossfades in over 0.6 to 0.7 and its gain scales 3x to 40x from 0.6
  to 1. Distortion level is raised while its gain is low, so the hand-over has no
  dip: drive 0.6 to 1 measures +6.3 to +7.9 dB on the PC.
- High strings were massively amplified. PC per-string test: at drive 0.8 the high
  E at the 12th fret came out 9 dB over clean against the low E 2 dB under. Causes:
  the distortion's fixed 3x gain into its hard clip flattened every note to full
  level (`DISTORTION_SECOND_GAIN` now 1), and the pre-clip EQ cut the low strings
  and boosted the high ones (overdrive high pass 200 to 60 Hz, mid boost +12 to
  +3 dB; distortion high pass 150 to 80 Hz; mid push removed). Now at drive 0.8:
  high E 12th +4.0 dB, low E -4.0 dB. At drive 1 all strings still saturate fully.
- Pot 3 removed (`potDelay`). The delay now sits on the top of the chorus side of
  pot 2: from 0.75 its mix rises to 0.5, feedback 0.27 to 0.58, time 382 to 514 ms,
  repeats darker (tone 0.3), with tape-style wow (+/-2 ms) from the chorus LFO.
- Chorus crossfeed capped at 0.72 (was 0.9): at full drive, sustained notes rang on
  the feedback resonances, up to +14 dB at drive 1 + chorus 1. Now +10 dB there, +2
  over no chorus. Clean picks at chorus 1 still smeared (pick contrast -2 dB).
- Added an output safety limiter (`output_limit`): untouched below 70% of full
  scale, then curves smoothly to full scale. No full-scale samples left in tests.
- Builds, not yet tested on hardware.

### 2026-11-08: drive knob level curve

- Overdrive and distortion levels are now measured curves over the knob (new
  `curve()` helper, points every 0.1), fitted on the PC so the output matches
  clean at a medium playing level. The distortion's first point is raised 4 dB to
  fill a dip mid crossfade.
- PC, medium playing: drive 0.1 to 1 within 0.7 dB of clean (was a 5.7 dB spread).
  Soft playing still gets louder with drive (+6.7 dB at drive 1), hard playing
  quieter (-5.6 dB): that is the clippers evening out dynamics, which needs
  dynamics restoration (on hold). Builds, not yet tested on hardware.

### 2026-11-08: distortion replaced by fuzz

- Top of the drive knob is now a fuzz (`fuzz_process`, all `distortion` names
  renamed to `fuzz`): one soft-clip stage at 2x with ADAA, biased by 0.4 so the two
  halves of the wave clip differently (even harmonics), a 40 Hz high pass in front
  (deep lows only), a 20 Hz high pass after to remove the offset the bias leaves,
  and a 2-pole tone low-pass from 3 to 9 kHz. Gain 4x to 60x over drive 0.6 to 1.
  The distortion's second hard-clip stage, hard clip ADAA and `ONEPOLE_COEFF_2X`
  are gone.
- PC: 2nd harmonic -19 dB at low gain and -30 dB at full (the distortion had none),
  no offset, level curve refitted (fuzz points 0.676 .. 0.294) so drive 0 to 1 is
  within 0.3 dB of clean at medium playing. High E at the 12th fret at drive 1 is
  +6.1 dB over clean (distortion +8.3), low E -3.4. Aliasing at full gain is higher
  than the distortion's: -54 dB on a 1.66 kHz tone, -36 dB at 5 kHz (was -76 and
  -51). Builds, not yet tested on hardware.
- Drive knob moved earlier: overdrive fully in by 0.15 (was 0.3) and at full gain by
  0.45 (was 0.6); fuzz crossfades in over 0.45 to 0.55 (was 0.6 to 0.7) and its top
  gain is 120x (was 60x). Both level curves refitted on a 0.05 grid (PC, medium
  playing: drive 0.1 to 1 within 0.1 dB of clean). Builds, not yet tested on
  hardware.

### 2026-11-08: fuzz low pass, compressor on the fuzz

- Fuzz has a fixed 2-pole low pass at 4.5 kHz (`FUZZ_LOWPASS_HZ`) after its tone
  filter.
- The front compressor is now on the drive knob: it fades in over drive 0.45 to
  0.8, with ratio, release and makeup rising up to drive 1, for sustain into the
  fuzz. Fading it in with the fuzz crossfade (0.45 to 0.55) made pick attacks
  peak near full scale at drive 0.6, because the body of the note was squashed
  while attacks got through before the compressor reacted. Fuzz level curve
  refitted.
- PC, one decaying note at drive 1: 0.6 s after the pick it is -0.7 dB from its
  peak (was -5.9), and the tail is about 9 dB louder at any time, roughly 0.7 s
  more sustain. Builds, not yet tested on hardware.

### 2026-11-08: mid/high boost and compressor on the tone knob

- New output stage before the tilt: the signal is split at 600 Hz, and the band
  above it is boosted up to 4 dB and compressed (4:1 from -26 dB, 10 ms attack,
  150 ms release, envelope linked across both channels). Fades in over tone 0.25
  to 0.35, full to 0.45, out by 0.55 (`configHighCompressorAmount`).
- PC, tone 0.4 against the stage off: sustained level within about 1 dB on every
  string, pick peaks 1 to 3 dB higher (the attack lets the boosted transient
  through before compression). Builds, not yet tested on hardware.
- Renamed: the front compressor is now the drive compressor (`driveCompressor*`,
  `configDriveCompressor*`, `DRIVE_COMPRESSOR_*`), and the mid/high stage is the
  high compressor (`highCompressor*`, `configHighCompressorAmount`,
  `HIGH_COMPRESSOR_*`). Machine code unchanged.

### 2026-11-08: reverb size

- The reverb lines can now stretch up to 2x (`REVERB_SIZE_MAX`), growing over
  reverb/chorus 0.15 to 0 (`configReverbSize`). Each line has room for its longest
  length and is read with linear interpolation at length x size; the size glides
  at a capped rate (1 to 2 in about 2 s) since a changing length bends the pitch
  of the tail. Lines moved into one buffer, 66 KB of DTCM (was 42 KB); bss now
  ends at 104 KB of 128 KB.
- PC: output bit-identical to before at reverb/chorus 0.15 and above. At 0 the tail
  decays about 2 dB/s instead of 4.2 (roughly 28 s to -60 dB instead of 14 s).
  Builds, not yet tested on hardware.
- Reverb pitch wobble on long tails: pot jitter moved the size target, and each
  glide bent the tail (up to about 45 cents at 2x), again on every pass. The size
  now ignores changes under 0.1 of its range (`REVERB_SIZE_DEADBAND`, snaps at the
  ends) and glides at 1.5e-6 per sample (under 7 cents). PC: +/-0.004 pot jitter
  no longer moves the size at all (was a 3.5% swing).
- Reverb lines are read with first-order allpass interpolation instead of linear:
  at 1.2x the fractional read dulled the tail on every pass and shortened it. At
  size 1 the output is bit-identical to the original fixed lines.
- Largest size is now 1.2x (`REVERB_SIZE_MAX_PERCENT`), line memory 40 KB.

### 2026-11-10: soft reset, compressors removed

- Soft reset: the drive compressor and the high compressor are gone, with their
  configs, constants, state, `ENVELOPE_COEFF` and the second aligned dry buffer
  (the clippers now take the DC-blocked input directly).
- PC, medium playing: level unchanged up to drive 0.5, then up to +3.7 dB louder
  around drive 0.8 (the fuzz level curve was fitted with the compressor in), back
  to +0.2 dB at 1. Builds, not yet tested on hardware.

### 2026-11-10: chorus less electronic

- Chorus wet path is now a 2-pole low-pass (`CHORUS_WET_HZ`) plus a gentle
  one-pole high-pass (`CHORUS_WET_HIGHPASS_HZ`), like an analog chorus: the wet
  copy sits behind the dry and chords stay tight as the pitch moves.
- Pitch swing held near 9 cents across the chorus side (was up to 29, then 14).
  Builds, not yet tested on hardware.

### 2026-11-10: two-stage fuzz

- High fuzz sounded digital. Measured: not aliasing (-60 dB at worst, hard high
  notes), but the single clipper at 240x turned every note into a near-square
  wave. The fuzz is now two clipping stages inside the 2x section (`fuzz_stages`):
  the biased clip, a coupling high pass (`FUZZ_COUPLING_HZ`) and low pass
  (`FUZZ_INTERSTAGE_HZ` 2.5 kHz) between, then a symmetric clip. The gain is split
  per block (`FUZZ_SECOND_SHARE`, even in dB). `ONEPOLE_COEFF_2X` is back.
- `FUZZ_GAIN_MAX` 240 to 120, level function refitted with output gain at unity.
- PC, full gain, against the old 240x single stage: flat-top time 29% to 18%,
  aliasing on a hard 2.6 kHz note -60 to -84 dB, sustain lower (soft note 32 dB
  down comes out 9.9 dB down, was 4.3). Builds, not yet tested on hardware; check
  `dspLoad`, the second stage adds an ADAA clip per oversampled sample.

### 2026-11-10: fuzz low end and pick thump

- High fuzz had too much low end and popped on hard picks. Cause of the pop: the
  pick's push (a slow one-sided bump before the string is released) was amplified
  through both stages into a sub-60 Hz thump. Pre-clip filtering alone barely
  thins the lows, since heavy clipping rebuilds them.
- The pre-fuzz high pass (`FUZZ_HIGHPASS_MIN_HZ`/`MAX_HZ`, 50 to 160 Hz) and the
  coupling high pass (`FUZZ_COUPLING_MIN_HZ`/`MAX_HZ`, 100 to 250 Hz) now rise
  with the fuzz gain, and a post-clip low shelf (`FUZZ_SHELF_HZ` 200 Hz, cut up to
  `FUZZ_SHELF_CUT_MAX`) follows it. Coefficients are set per block from a smoothed
  `fuzzAmount`. Level function refitted with output gain at unity.
- PC, full gain, hard pick: thump -21.5 to -34.8 dB re rms, attack spike +1.3 to
  +0.5 dB; power chord below 200 Hz -6.8 to -9.3 dB of total. Builds, not yet
  tested on hardware.

### 2026-11-10: level-dependent DSP load (fuzz glitching at medium input)

- Popping/glitching at full fuzz only at medium input level, gone louder or
  quieter. Cause: `soft_clip_adaa` called `log1pf` whenever both samples were in
  the curved region; quiet input took the small-step shortcut and loud input the
  pinned ±1 return, so the cost peaked at medium levels (PC: 5.7 us silent to
  11.5 us at medium per block, full drive). The two-stage fuzz doubled the clips,
  likely pushing medium-level blocks past the deadline.
- `log1pf(r)/r` replaced with 2 atanh(s)/r, s = r/(2+r), as a 12-term series
  (|s| <= 0.6 over the whole branch, error 3.4e-7 vs 2.6e-7 before).
- The overdrive is skipped while the fuzz mix is above 0.999 for the block, the
  fuzz while it is below 0.001.
- PC: cost now flat with level; worst block 7.5 us (drive 0.55, both clippers),
  full fuzz 5.4 us. Builds, not yet tested on hardware; read `dspLoad` at full
  fuzz with medium playing to confirm it was overload.

### 2026-11-10: fuzz sustainer

- Sustain for high fuzz without a compressor's fixed output level: `fuzz_sustain`
  gains the fuzz input by (held pick level / current level). The held level is
  each pick's own peak, falling at `FUZZ_SUSTAIN_DECAY_DB` per second, restarted
  on a new pick (fast detector jumps `FUZZ_SUSTAIN_ONSET_RATIO` over the slow
  one). So soft picks and a turned-down guitar stay proportionally quieter.
- Gain caps at `FUZZ_SUSTAIN_GAIN_MAX`, holds for `FUZZ_SUSTAIN_HOLD_RATIO` more
  decay, then falls back to 1, so string noise and silence aren't lifted.
  Config `configFuzzSustain` (drive 0.7 to 1). New `TIME_COEFF(ms)` macro.
- PC, full drive, test string (about 19 dB/s natural decay): within 1.1 dB of the
  attack for 1.5 s (was -14.6 dB at 1.5 s); attacks of picks 12/24 dB softer still
  come out 2.7/7.1 dB softer (unchanged); noise floor unchanged; level sweep up at
  most 1.0 dB. A soft pick on a still-ringing loud note comes out about 2 dB
  louder than alone. Builds, not yet tested on hardware.

### 2026-11-10: sustainer whistle after notes

- A high whistle followed every note and held for seconds. Cause: after a note
  died, the held pick level kept decaying at 3 dB/s down towards whatever was
  left on the input, so the gain ratio fell back into the hold range and the
  sustainer pushed up to 20 dB into the 120x fuzz on that residue (PC: a -75 dBFS
  8 kHz tone came out +14 dB louder at 9.5 s after a pick, growing).
- Now latched: once the note decays past the hold (`FUZZ_SUSTAIN_HOLD_RATIO`) or
  under `FUZZ_SUSTAIN_FLOOR` (-70 dBFS), the gain fades to 1 over
  `FUZZ_SUSTAIN_FADE_MS` and stays there until a new pick; picks under the floor
  don't count. After a note the tone matches no sustainer within 0.3 dB; sustain
  unchanged to 1.5 s. Builds, not yet tested on hardware.

### 2026-11-10: sustainer follows the noise floor

- On the dev rig the input noise is well above the fixed -70 dBFS floor, so the
  sustainer kept gaining noise once the note had gone (PC, -50 dBFS noise: output
  stayed +16 dB over the noise-only level for 6 s+ after a pick).
- `fuzz_sustain` now tracks the input noise floor (`sustainNoise`: falls over
  `FUZZ_SUSTAIN_NOISE_FALL_MS` in gaps, creeps up `FUZZ_SUSTAIN_NOISE_RISE_DB`/s,
  clamped `FUZZ_SUSTAIN_FLOOR` to `FUZZ_SUSTAIN_NOISE_MAX`, starts at the max).
  A note is held only while `FUZZ_SUSTAIN_MARGIN` (12 dB) over it; picks must be
  too.
- PC, hard pick: at -50/-60/-70 dBFS noise, held near the attack to about 1/1.5/1.5 s,
  then back to the no-sustainer noise level by 2.5/3/4 s. Builds, not yet tested
  on hardware.

### 2026-11-10: fuzz character back, sustainer band-limited

- Fuzz had lost its fuzz sound. Measured at full gain (196 Hz note): 2-6 kHz buzz
  -35.8 dB (old single-stage 240x: -20.3), flat-top 4% (17%). Mostly the 250 Hz
  coupling high pass from the pick-thump fix: it cut the note's fundamental into
  the second stage, so it barely clipped. `FUZZ_COUPLING_MAX_HZ` back to 100,
  `FUZZ_SECOND_SHARE` 0.35 (more gain on the biased first stage: even harmonics
  -7.7 to -2.6 dB), `FUZZ_GAIN_MAX` 120 to 160. Buzz now -26.3 dB, aliasing
  -84.5 dB, pick thump -33.5 dB (was -34.8; -21.5 before the low-cut fix).
  Interstage low pass 2.5 to 5.5 kHz changed buzz by under 0.1 dB, only aliasing.
  Trade-off: picks 12 dB softer now come out 0.9 dB softer (was 2.7). Level
  function refitted with output gain at unity.
- Sustainer lifted noise as each note faded, then dropped it on release (PC,
  -60 dBFS noise, gain trajectory replayed: noise riding on the note up to +14.6 dB
  at 1.5 s). Now the sustain gain only applies to, and the detector only listens
  to, a 2-pole low-passed band under `FUZZ_SUSTAIN_BAND_HZ` (1.5 kHz), and the
  gain is capped by the note's height over the noise floor (eases off instead of
  hold then drop). Noise riding now at most +1.8 dB, below the noise-only level
  for the first second. Builds, not yet tested on hardware.

### 2026-11-10: sustainer noise taper steeper

- More sustain was asked for. Measured: max gain, hold decay and hold ratio had
  no effect; the sustain was ended by the noise cap (gain <= note height over the
  noise floor), which, being linear, started easing off with the note still about
  25 dB over the noise. The cap is now the cube of that height: full sustain
  until the note is close to the noise, then a quick smooth ease off.
- PC, hard pick, ringing string (7 dB/s), held within 3 dB of the attack: quiet
  5.5 to 6.9 s, -70 dBFS noise 4.9 to 6.0 s, -60 dBFS 4.3 to 5.2 s; worst noise
  lift near the end +10 dB at -60 dBFS noise. Sustain is now bounded by the input
  noise itself. Builds, not yet tested on hardware.

### 2026-11-10: sustainer trails off

- Notes cut off suddenly at the end of the sustain. The cube noise cap and the
  release fade are replaced by a trail: once the note is decaying (attack over)
  and either comes within `FUZZ_SUSTAIN_TRAIL_START` of the note floor or decays
  past the hold, the gain falls at `FUZZ_SUSTAIN_TRAIL_DB` per second from where
  it was, until the next pick. `sustainReleased` removed; `sustainTrailing` and
  `sustainTrail` added. The trail can't start until the attack is over, or
  silence before a pick would start it.
- Tried first: fading the level into the fuzz at a fixed rate. It held the gain
  at max while a fast-dying note sank into the noise (noise held up for 2 s).
- PC, -60 dBFS noise: ringing note (7 dB/s) full to 5.7 s then trails over about
  2.5 s; dead-spot note (370 Hz, 30 dB/s) full to 1.6 s then trails over about
  3.5 s (was a 25 dB drop in 0.6 s). The leftover noise fades out with the tail.
  Builds, not yet tested on hardware.
- Uneven sustain by note (G string 11th fret worst) is most likely the guitar's
  dead spot: that note loses energy to the neck and reaches the noise first.

### 2026-11-11: tracking compressor on the drive/fuzz, sustainer compiled out

- `FUZZ_SUSTAIN_ENABLE` (0) compiles the fuzz sustainer out of the fuzz input; the
  code is kept. `TRACKING_COMPRESSOR_ENABLE` (1) switches the new stage.
- `tracking_compressor`, after the clippers: the threshold is
  `TRACKING_COMPRESSOR_THRESHOLD` under the dry playing level (slow, fast attack,
  reset on each new pick), so soft and hard playing get the same dB of compression
  (`TRACKING_COMPRESSOR_RATIO`), with makeup bringing a note at its playing level
  back to unity, so the decay is lifted. The drive/fuzz is then scaled so its level
  follows `TRACKING_COMPRESSOR_LEVEL` x compressed dry level: the clippers give the
  tone, the dry signal gives the loudness. Under the threshold the gain trails back
  at `TRACKING_COMPRESSOR_TRAIL_DB`/s, then the playing level snaps to the current
  level (otherwise noise got lifted again seconds later as the playing level fell
  past it). Compression gain set per block (powf), ramped. Blend
  `configTrackingCompressor` (drive 0.05 to 0.3).
- PC, full drive: picks 12/24 dB softer come out 12.3/26.0 dB softer (fuzz alone:
  0.9/4.8); hard pick within 6 dB of the attack for 1 s (test string -19 dB), then
  trails over about 1 s; soft pick after a loud one +3.9 dB; -60 dBFS input noise
  comes out at -72 dBFS (fuzz alone -55); level sweep 1 to 3.4 dB louder over the
  drive range; worst block 8.7 us (was 7.5). Builds, not yet tested on hardware.

### 2026-11-11: BIG REWORK: pot layout, tap tempo delay, flanger, chain order

- Pots: 1 Drive (unchanged, with the tracking compressor); 2 Reverb (`potReverb`,
  pots[1]): dry at 0, reverb fully in by 0.85, then a bigger, less diffuse room to
  1 (echoey, new `configReverbDiffusion`, reverb_process takes the diffuser gain);
  also brings in the tap delay repeats; 3 Modulation (`potModulation`, pots[2]):
  dry at 0, chorus to 0.6, flanger takes over 0.6 to 0.75 (like fuzz on the drive),
  flanger deepens to 1; 4 Tone (pots[3], PA7, was pots[2]). The old reverb/chorus
  pot and its chorus-side reverb are gone; `potMix` stays fixed at 1. The chorus
  configs are unchanged but read `chorusPosition()`, which maps pot 3's 0 to 0.6
  onto the old chorus range 0.5 to 1.
- Tap tempo delay: Nucleo B1 (PC13, active high) set up in `Init_State`, polled by
  `Tap_Poll` in the main loop against the 1 ms HAL tick, 20 ms debounce. The delay
  time is the average of the last 4 tap intervals (`tapDelayMs`); a gap over 2 s
  starts a new tempo; holding 1 s clears it (that press doesn't count as a tap).
  With no tempo set the delay send and mix fade to 0 and the time holds. Wow off.
- New flanger (`flanger_process`): stereo 1024-sample lines, cubic read, sweep
  0.5 to 6 ms (`FLANGER_*`), raised-cosine LFO, right side a quarter cycle behind
  (in step in mono), low-passed feedback, skipped when its mix is ~0.
- Chain is now drive -> fuzz -> tracking compressor -> delay -> chorus -> flanger
  -> reverb -> output, and effects.c (configs, stages, block setup and the sample
  loop) is laid out in that order. The delay now takes the mono drive output and
  is the point the chain goes stereo; the chorus lines take their own side.
- PC: all pots at 0 passes the input (only the input DC blocker's phase, -26 dB);
  400 ms tap gives repeats at 400 ms steps; flanger notches 12 to 21 dB; pot sweeps
  clean (no NaN, peaks under full scale); worst block 8.8 us; tap logic checked
  with a simulated bouncing button. DTCM bss 98 KB of 128 KB. Builds, not yet
  tested on hardware.

### 2026-11-11: pot 4 moved off PA7

- PA7 is the Nucleo Ethernet PHY's CRS_DV, which pulled the pot down. Pot 4
  (Tone) is now on PB1 (Arduino A3, ADC1_INP5), same scan rank 1, so `pots[3]` is
  unchanged. Rewire the pot wiper from PA7 to PB1.

### 2026-11-11: tracking compressor simplified

- Pick detection removed (onset detector, slow playing level, trail-off and
  end-of-note snap): it only suited picking and strumming. The compressor is now
  a plain compressor on the dry level (`TRACKING_COMPRESSOR_ATTACK_MS`/`RELEASE_MS`
  detector, fixed `TRACKING_COMPRESSOR_RATIO` and makeup) whose only moving part is
  the threshold: `TRACKING_COMPRESSOR_THRESHOLD` times the loudest dry level in the
  last `TRACKING_COMPRESSOR_WINDOW_MS` (5 s), kept as the loudest in each of
  `TRACKING_COMPRESSOR_SLICES` 100 ms slices. Makeup puts the loudest input at
  unity, so everything quieter is lifted. Set strong for now: 20 dB under the
  loudest, 8:1.
- The drive/fuzz is still rescaled to follow the compressed dry level
  (`TRACKING_COMPRESSOR_FOLLOW_DRY` 1) so harder playing comes out louder through
  the fuzz; 0 puts the compressor gain straight on the drive/fuzz.
- PC, full drive: hard pick within 4 dB of the attack for 1 s (test string -19
  dB); picks 12/24 dB softer come out 12.3/26.1 dB softer; a volume swell comes
  out dB for dB (the threshold rises with it). Within 5 s of a loud note quieter
  playing and the noise between notes are lifted up to 17 dB, then drop back when
  the loud note leaves the window. Builds, not yet tested on hardware.

### 2026-11-11: tracking compressor reference drops off steadily

- The threshold reference (`trackingReference`) is now the loudest dry input in
  the window, but once that leaves the window it falls at
  `TRACKING_COMPRESSOR_DROPOFF_DB` per second until it meets the loudest still in
  it, instead of jumping down. Removes the step in the lift (and in the lifted
  noise) when a loud note left the window.

### 2026-11-11: drive output gain, mid-fuzz popping (load), idle stages skipped

- `configOutputGain` (applied at the very end) is now `configDriveOutputGain`,
  applied right after the drive stage (after the tracking compressor), with
  `DRIVE_OUTPUT_GAIN_MAX` (was `OUTPUT_GAIN_MAX`). Recalibrated with the gain at
  unity: the drive added 6.9 dB by drive 0.2 and dipped 1 dB around the fuzz
  takeover; the old curve (made for the old, louder fuzz) dropped the fuzz half to
  -8 dB. Now a smooth function holding the pot at the clean level: within about
  1.3 dB at soft and medium playing, hard playing up to 2 dB over from 0.3 up
  (harder playing comes out louder, by design).
- Popping at mid-level fuzz again. PC sim of hard picks through the chain at drive
  0.3 to 1 showed no gain spike or click (tracking gain at most 4.5 dB over the
  body in the first 20 ms, attack peaks under 6 dB over the body), so most likely
  load again: the 0.45 to 0.65 crossfade runs both oversampled clippers, and the
  rework added stages that ran even at zero mix. Changes: delay, chorus and reverb
  are skipped while they add nothing (like the flanger), and the reverb, chorus and
  flanger lines are cleared once as each goes off so nothing frozen replays when it
  comes back; the half-band filters use doubled ring buffers instead of a memmove
  per sample (identical output, checked). PC block time drive 0.55 with the other
  effects off: 7.5 us. Not yet tested on hardware: read `dspLoad` at mid fuzz.

### 2026-11-11: tracking compressor moved before the fuzz

- The compressor now feeds the fuzz input (compressor into fuzz) instead of
  following both clippers; the overdrive gets the uncompressed input. It detects on
  the input itself and runs even while the fuzz is skipped, so its threshold stays
  current. The follow-dry rescaling of the clipper output is gone (it only made
  sense after the clippers), with `TRACKING_COMPRESSOR_LEVEL`, `_FOLLOW_DRY` and the
  wet detector.
- `configDriveOutputGain` recalibrated for medium playing (now within 0.5 dB of
  clean across the pot); `DRIVE_OUTPUT_GAIN_MAX` 4 to 8 (+-18 dB), as the fuzz end
  needs 14 dB off.
- PC, full drive: hard pick held within 1 dB of the attack for 2 s (was -18.6 dB at
  2 s); picks 12/24 dB softer come out 0.9/5.0 dB softer (was 12.3/26.1), so soft
  playing is about 7 dB over clean at full fuzz and hard about 10 dB under; with
  -60 dBFS input noise the noise out at full fuzz is -54 dBFS (was -72.6 with the
  rescaling). Builds, not yet tested on hardware.

### 2026-11-11: drive follower after the clippers, compressor attack, no pick attack at high fuzz

- New `drive_follow` stage after the clippers (`DRIVE_FOLLOW_ENABLE`, `DRIVE_FOLLOW_*`,
  `configDriveFollow`): rescales the drive/fuzz so its level follows the tracking
  compressor's output (the compressed fuzz input, delayed by `OVERSAMPLE_LATENCY` in
  `alignedCompressed` so a pick doesn't reach the reference before the clipped
  signal). The compressor stays in front of the fuzz; harder playing comes out
  louder again, with the compressor's sustain.
- Tracking compressor gain is now worked out every sample against the per-block
  threshold (was per block and ramped), drops at once and only rises smoothly, so a
  pick after something quiet isn't let through at the full makeup. `powf` per
  sample replaced by `fast_log2` / `fast_exp2` (within 0.003 dB; a first version
  was ln-based and off by 1.2 dB).
- The follower's reference attack slows with the fuzz (`configDriveFollowAttack`,
  `DRIVE_FOLLOW_ATTACK_MS` 1 to `DRIVE_FOLLOW_ATTACK_FUZZ_MS` 25 over drive 0.45 to
  1) while its drive/fuzz detector stays fast, so the fuzz's pick burst is divided
  back down: attack peak vs body +5 dB at drive 0.3, +3.4 at 0.55, -0.1 at 0.8,
  -0.7 at 1.
- `configDriveOutputGain` refitted: medium playing within 0.2 dB of clean across
  the pot, soft and hard within about 2 dB. PC, full drive: picks 12/24 dB softer
  come out 12.3/26.0 dB softer; hard pick -3.3 dB at 1 s (dry test string -19).
  Block time drive 0.55, rest off 7.6 us. Builds, not yet tested on hardware.

### 2026-11-12: fuzz input normalized, compressor reference without a window

- Guitar volume changed how hard the fuzz clipped. The tracking compressor's
  output into the fuzz is now scaled (`fuzzInputGain`, per block, ramped) so its
  recent peak sits at `FUZZ_INPUT_LEVEL`, within `FUZZ_INPUT_GAIN_MIN`/`MAX`. The
  drive follower still follows the level before this gain, so the output still
  tracks the guitar volume. PC, drive 1, steady note at -30/-20/-10 dBFS: 2-6 kHz
  share -20.2 dB at all three (was -52.9/-26.1/-19.4), output still 10 dB per 10 dB.
- Sustain dropped away when the loudest input left the 1.25 s window (decay went
  from about 3 to about 7 dB/s). The window, slices and dropoff are replaced by a
  reference that follows each peak and falls at a steady
  `TRACKING_COMPRESSOR_REFERENCE_FALL_DB` (3 dB/s): a ringing note (7 dB/s) now
  decays at a constant 4 dB/s.
- Cost: after a long silence the reference falls to the noise and the input gain
  lifts it into the fuzz. `FUZZ_INPUT_GAIN_MAX` 10 (+20 dB) as the trade: clipping
  the same down to -30 dBFS peaks, -60 dBFS noise comes out at -55 dBFS at full
  fuzz (-63 before the normalization, -50 uncapped). Builds, not yet tested on
  hardware.

### 2026-11-12: follower attack also slows as the follower comes in

- With the compressor/follower part-way in (drive 0.1 to 0.3) the attack got short
  and poppy: the clipping squashes the pick transient, but the follower's
  reference (the compressed input) still has it, so the follower put the spike
  back (attack peak vs body +1.5 dB at drive 0.05 rising to +4.4 at 0.3). The
  follower's reference attack now also slows from `DRIVE_FOLLOW_ATTACK_MS` to
  `DRIVE_FOLLOW_ATTACK_DRIVE_MS` (6 ms) as `configDriveFollow` comes in, then on to
  `DRIVE_FOLLOW_ATTACK_FUZZ_MS` with the fuzz. Attack peak now +1.4 to +1.8 dB over
  drive 0.1 to 0.3 (clean is +3.4). `configDriveOutputGain` refitted. Builds, not
  yet tested on hardware.

### 2026-11-12: overdrive thump, heavier compression at the top of the fuzz

- Low drive attack was thumpy. Measured (hard picks with the pick's push, < 60 Hz
  against the note rms): -14 dB over drive 0.1 to 0.45, against -26 to -32 dB for
  the fuzz; the follower added only 1 to 2.5 dB. Raising the pre-clip high pass
  alone barely helped: the push offsets the note into the clipping so it clips
  unevenly and the output's average shifts. Added a post-clip high pass
  (`OVERDRIVE_THUMP_HZ` 100, before the bass shelf) and `OVERDRIVE_HIGHPASS_HZ` 60
  to 120: thump now -24 to -29 dB over drive 0.1 to 0.45 (-16 at 0.05, half dry).
- More sustain at the top of the fuzz: the tracking compressor's ratio, threshold
  depth and reference fall now move to `TRACKING_COMPRESSOR_RATIO_TOP` (6),
  `_THRESHOLD_TOP` (0.006, 44 dB) and `_REFERENCE_FALL_TOP_DB` (1 dB/s) over drive
  0.75 to 1 (`configTrackingCompressorTop`, slope now per block in
  `trackingSlope`). Ringing note (7 dB/s) at full drive: about 2 dB/s, within 2 dB
  for 2 s (was 4 dB/s, -7 dB at 2 s). `configDriveOutputGain` refitted. Builds, not
  yet tested on hardware.

### 2026-11-12: tap tempo LED; hard-after-soft thump not reproduced

- Tempo LED on Nucleo LD1 (green, PB0), set up in `Init_State`, driven from
  `Tap_Poll` (`tap_led`). Lit while the button is held until the hold clears the
  delay; with a tempo set it flashes `TAP_LED_ON_MS` (60) once per repeat, phased
  to the last tap, at the delay time the DSP actually uses (clamped to
  `DELAY_MIN/MAX_SAMPLES`, halved cap in ping-pong). Off with no tempo. Builds, not
  yet tested on hardware.
- Report: big thump when a pick is hard relative to what came before. Not
  reproduced in the PC sim (soft picks then one 23 dB harder, 82/110/660 Hz,
  push up to 3x and 25 ms): no more thump than after equally hard playing. Tried
  a rise time on the tracking compressor's reference (15 to 120 ms): only about
  6 dB off the start, and the note swells in, so not kept. Next: A/B on hardware
  with `DRIVE_FOLLOW_ENABLE` / `TRACKING_COMPRESSOR_ENABLE`.

### 2026-11-12: fuzz fizz, fuzz character setting, the pop after silence

- High fuzz sounded "fizzy, buzzy, like a bitcrusher". Not aliasing (full chain at full drive,
  rich notes and a chord: 70 to 110 dB down) or noise; it was the fuzz's top end: 12 dB more
  3-6 kHz and 20 dB more 6-12 kHz than the overdrive. The drive pot no longer opens the fuzz
  tone at the top (`configFuzzTone` is the tone pot only), the fixed low pass after the tone is
  now 4-pole, and a new low pass before the clipping keeps pick scrape and string noise from
  being squared. At full drive: 3-6 kHz -23 to -30 dB, 6-12 kHz -36 to -52 dB of the output.
- New `configFuzzCharacter` (0 warm to 1 harsh, 0.5 now, a constant). Moves together: first
  stage bias (`FUZZ_BIAS_WARM/HARSH`, more = more even harmonics), second stage share of the
  gain (`FUZZ_SECOND_SHARE_WARM/HARSH`), the pre-clip low pass, the interstage low pass and the
  4-pole low pass (`FUZZ_PRE_LOWPASS_*`, `FUZZ_INTERSTAGE_*`, `FUZZ_LOWPASS_*`, in octaves).
  Coefficients now per block. 0.5 = the old bias/share/interstage with the new filters.
- Pop reproduced (drive 0.5, reverb 0.3, mod 0.2, tone 0.6, silence then a hard pluck on the
  low E 12th): in sim, after an earlier note and silence, the first ~10 ms came out +11 to
  +12 dB over the note's body (4x). Also the "hard pick after soft playing" thump. Causes:
  - the drive follower gain drifted on the noise between notes (the clippers are linear there,
    and the compressor lifts the noise), so the pluck went through at that gain. Now holds
    while the dry input is under `DRIVE_FOLLOW_HOLD_RATIO` (-40 dB) of the recent peak or
    `DRIVE_FOLLOW_HOLD_LEVEL` (-60 dBFS; raise it if the noise floor is above that).
  - the follower reference carried the pick's push (the clippers' filters take it out of the
    wet), holding the gain up: reference now high passed (`DRIVE_FOLLOW_REFERENCE_HIGHPASS_HZ`
    250). Both detectors now share one attack; the slow attack moved to the gain's rise
    (`followAttackCoeff`), the gain falls in `DRIVE_FOLLOW_SMOOTH_MS` (now 1 ms).
  - the tracking compressor's reference only rose per block: out of silence the first block's
    gain collapsed. Peaks now raise the reference and threshold on the sample
    (`trackingDepth`; `trackingBlockPeak` removed).
  Result: +0.1 dB (was +11.4) after a note and silence at drive 0.5, +1.2 (was +12.2) at
  drive 0.2, +5.2 for about 3 ms (was +11.7 for 10+) right after a loud note.
  `DRIVE_FOLLOW_LEVEL` 1.74 to 1.41 and a fuzz term in `configDriveOutputGain` keep the
  levels within 0.2 dB of before. Builds, not yet tested on hardware.

### 2026-11-13: WFI between blocks, start-up pop

- Main loop sleeps in `__WFI()` (after `__DSB()`) once `audio_watchdog` and `Tap_Poll` have run.
  The DSP runs in the SAI DMA interrupt, so nothing waits on the loop; SysTick (1 ms) still
  wakes it for the tap timing. `DEBUG_IN_SLEEP` (main.c, 0) keeps the core clocks on in sleep
  (`HAL_DBGMCU_EnableDBGSleepMode`) if the debugger or Live Watch drops out; it costs most of
  the saving. Not yet tested on hardware.
- Start-up pop, from the WM8904 datasheet rev 4.1 (table 88): the default start-up sequence
  already powers everything in pop-free order (bias, VMID, PGAs, DACs, charge pump, line outputs
  with the 256 ms DC servo correction, short removed last). `analog_bias_enable` then rewrote R5
  to fast VMID for 50 ms and back with the line outputs live: a pop at the jack. Now it reads R4
  and R5 first and only acts if bias/VMID are off, shorting and disabling the line outputs first
  (table 42). `line_outputs_enable` skips if R94 is already 0xFF; otherwise it follows table 41
  with the DC servo start-up correction (R67 bits 3:2, R68 bits 7:6, polling R77 bits 3:2, up
  to `DCS_TIMEOUT_MS`). The bit defines are now checked against the datasheet.
- The input PGA and ADC were switched on last, and the DSP started on their settling step
  straight away. `codec_init` now waits `INPUT_SETTLE_MS` (200) after enabling the input. The
  DSP primes its input DC blocker on the first sample, holds the output silent for
  `DSP_START_MUTE_MS` (100) and fades in over `DSP_START_FADE_MS` (200). `Effects_Fade_In()`
  restarts the fade; `audio_watchdog` calls it after an SAI restart.
- Fix to the 11-12 drive follower change: the 250 Hz reference high pass also cut low notes'
  fundamentals (110 Hz note 9 dB quiet at drive 0.3). Now `DRIVE_FOLLOW_REFERENCE_HIGHPASS_HZ` =
  `OVERDRIVE_HIGHPASS_HZ` (120), so the reference and the overdrive lose the same lows.
  `DRIVE_FOLLOW_LEVEL` 1.33. Notes 82 to 660 Hz within about 1 dB of before, level sweep within
  0.2 dB. The pop fix holds: +0.2 dB (was +11.4) after a note and silence, +5.7 dB for about
  3 ms right after a loud note.

### 2026-11-13: tracking compressor gain cap moves with the top of the fuzz

- The compressor's most gain was a fixed `TRACKING_COMPRESSOR_GAIN_MAX` (16x, 24 dB); at the top
  of the fuzz the threshold and ratio already asked for more, so the cap set the sustain. New
  `TRACKING_COMPRESSOR_GAIN_MAX_TOP`, moved to (in dB) over drive 0.75 to 1 with the other _TOP
  values (`trackingGainMax`, per block). With the stronger top settings, a ringing note
  (7 dB/s in) at full drive is down 6 dB at 6.6 s (was 2.8) and 12 dB at 10.6 s (was 5.1).
  Cost: with nothing played, -80 dBFS input noise comes out at -28 dBFS (was -47), 11 dB under
  the note. `configDriveOutputGain` gains a term for it. Builds, not yet tested on hardware.

### 2026-11-14: chorus before delay, industrial space loops, smooth chorus, chorus wash

- Chain is now drive -> fuzz -> chorus -> delay -> flanger -> reverb (code arranged to match).
  `delay_process` takes the stereo pair: the line gets the middle, (L + R) / 2, and the repeats are
  added to each side. Identical to before in mono or with the chorus off.
- Industrial / shoegaze from the drive pot: `configSpaceFeedbackDrive` (top of the drive pot, 0.65
  to 1, times the reverb pot over 0.15 to 0.6) pushes the delay feedback to `DELAY_FEEDBACK_DRIVEN`
  (1.25) and the reverb's to `REVERB_FEEDBACK_DRIVEN` (1.06), past unity, with `loop_saturate` in
  both loops holding them (level `SPACE_CLIP_LEVEL_LIGHT` to `_DRIVEN`, 0.08), and cuts the reverb
  diffusion so the wall rings metallic. The saturation is skipped while not driven. In sim at
  drive 1, reverb 0.6+: a sustained wall about 12 dB over the old tail (-30 dBFS), bounded, no NaN.
  It drones on the noise between notes; clearing the tap tempo stops the delay part.
- Otherwise near neutral: a slight tape wow on the repeats (own LFO, `DELAY_WOW_RATE_HZ`, up to about
  4 cents over the top of the reverb pot) and a slow drift of each reverb line's length
  (`REVERB_MODULATION_*`, up to +/-8 samples, extra line memory for it). Below drive 0.65 the delay
  and reverb measure the same as before, the full reverb tail about 2 dB longer.
- Chorus, smooth: centre delay 7 to 12 ms (was up to 49), the sweep slowing to 0.5 Hz at the top,
  crossfeed light and fading out (was up to 0.72, which rang), mix up to an even blend (was 0.9),
  wet low pass warming to `CHORUS_WET_WARM_HZ` (2.8 kHz) at the top. Top of the chorus range: level
  near the dry (was 5 to 7 dB under) and no ringing after the note.
- Chorus wash from the reverb pot (`chorusWash`, over 0.5 to 1): the chorus LFO slows to about a third
  (0.5 to 0.17 Hz) and sweeps up to 1.8x deeper (1.5 to 2.8 ms).
- Note: the working copy has `potReverb()` fixed at 0.90 and `potModulation()` on pots[1] (pot 3
  wiring); the sim tests above used the original mapping. Builds, not yet tested on hardware.

### 2026-11-14: fuzz sustainer removed

- The old fuzz sustainer (`fuzz_sustain`, compiled out since the tracking compressor replaced it)
  is gone: the `FUZZ_SUSTAIN_ENABLE` switch, the function, its state, `configFuzzSustain` and the
  `FUZZ_SUSTAIN_*` constants. The tracking compressor is the only sustain. Sim output is identical
  to before (level sweep and space tests). Builds.

### 2026-11-14: compressor lift fades out at the noise floor

- Noise was building into feedback at high drive. Sim of the working copy (one pluck, then -70 dBFS
  noise, drive 1): the noise settled at -34 dBFS, 11 dB under the note, the same with the space
  loops undriven or the follower hold off; -46 with the top lift capped at 16x, -61 with no
  compressor. The cause was the compressor's 40 dB top lift raising everything quiet, noise
  included; through an amp that can run into acoustic feedback.
- The lift now fades out as the dry input sinks under `TRACKING_COMPRESSOR_LIFT_FLOOR` (-48 dBFS),
  `TRACKING_COMPRESSOR_LIFT_FADE` (2) dB less lift per dB under it: a downward expander on the
  lift, on the input level only. Noise after a note: -70 dBFS in now falls to about -62 out, -60 in
  to -42 out (was -25). Sustain at full drive: a hard note -6 dB at 5.6 s (was 6.1 with the full
  lift, 2.8 before it), a soft note (-30 dBFS) at 3.9 s (was 9.5). Levels across the drive pot
  unchanged. Builds, not yet tested on hardware.

### 2026-11-14: fuzz grit at the top of the drive pot

- New `configFuzzGrit` (drive 0.75 to 0.9). At the second fuzz stage: a dead zone at its input
  (`FUZZ_GRIT_GATE` 0.4 of the interstage swing, a starved transistor cutting off near zero), an
  offset so its halves clip unevenly (`FUZZ_GRIT_SECOND_BIAS` 0.2), more of the gain to it
  (`FUZZ_GRIT_SECOND_SHARE` +0.15); +8 dB fuzz gain (`FUZZ_GRIT_GAIN` 2.5); and an upper-mid lift
  after the clipping (`FUZZ_GRIT_PRESENCE` 2 = 6 dB over 1.2 to 3.5 kHz), under the fizz the low
  pass takes off. The fizz bands (3-6 and 6-12 kHz) are no higher.
- Sim at drive 1: 2nd harmonic -22 to -5 dB, less flat clipping, 1.2-3.5 kHz up 2 to 3 dB,
  aliasing on a rich note -74 dB (was -82). The gate also works as a noise gate: noise after a note
  (-70 dBFS in) falls under -110 dBFS (was -68), and decaying notes break up and cut off.
  `configDriveOutputGain` gains a grit term: levels within 0.7 dB of before. About 0.5 us more per
  block. Builds, not yet tested on hardware.

### 2026-11-14: grit on the delay and reverb, fuzz grit halved

- New `configSpaceGrit` (drive 0.65 to 0.95 times the reverb pot over 0.35 to 0.75):
  - the sends into the delay and reverb go through `space_dirt`: low passed (3 kHz), overdriven
    unevenly into `SPACE_GRIT_SEND_LEVEL` (8x gain, offset 0.6) with the ADAA soft clip, 4-pole low
    passed (4 kHz) and high passed (40 Hz) so the offset doesn't build up in the 0.99 loops;
    crossfaded in with the grit.
  - the delay loop's saturation gets a dead zone (`SPACE_GRIT_GATE` 0.04 of the clip level), so
    the repeats sputter as they fade. Not on the reverb loops: their ~50 ms lines go round so
    often that any gate cut the wall off within a second.
  - `space_rasp`: 6 dB lift over 1.2 to 3.5 kHz on the repeats heard and the reverb output.
- Sim (original pot mapping), drive 1: reverb 0.8 rasp band up 1 to 3 dB, 6-12 kHz up 4 to 7 dB;
  the wall comes in about 5 dB stronger and breaks up over about 9 s; reverb 0.5 repeats sputter
  out over about 5 s. A first version without the band limiting put 6-12 kHz up 21 dB (fizz).
- Fuzz grit halved: gate 0.2, offset 0.1, gain 1.6 (4 dB), second share +0.08, presence 1.4.
  `configDriveOutputGain` grit term re-trimmed: levels within 0.6 dB of before.
- PC sim block time at those settings about 10 us (was about 8). The PC sim needs flush-to-zero
  to match the pedal: without it the decaying tails go denormal and run twice as slow.
  Builds, not yet tested on hardware; check `dspLoad`.

### 2026-11-14: DSP code in ITCM, per-sample tables in DTCM

- `dspLoad` about 82% (worst block per second) at high drive with the space grit on. `dsp_block` was
  16 KB, the whole 16 KB I-cache by itself, shared with the ISRs and HAL, so the sample loop kept
  refilling from flash (wait states at 299 MHz); `soft_clip_adaa` (about 8 calls per sample) wasn't
  inlined and also ran from flash; the half-band and reverb tables were read from flash every
  sample, with no D-cache.
- New linker section `.itcm_text` (ITCMRAM, loaded from flash; `_sitcm_text`, `_eitcm_text`,
  `_siitcm_text`), copied by `main()` in USER CODE 1 before anything runs from it. `DSP_FAST_CODE`
  (effects.h) puts `dsp_block` and `soft_clip_adaa` there (16.7 KB of the 64 KB); the linker adds
  long-call veneers for the libm calls. `DSP_FAST_DATA` puts `HALFBAND` and the reverb tables in
  .data (DTCM): plain non-const was not enough, GCC moved the unwritten tables back to .rodata.
- The loop saturation multiplies by a per-block reciprocal (`spaceClipInverse`) instead of dividing.
- PC sim output identical. If CubeMX regenerates the linker script, check `.itcm_text` survives
  (as `.dma_buffer` and `.delay_ram` have). Builds; `dspLoad` not yet re-measured.

### 2026-11-14: data cache on

- `SCB_EnableDCache()` in main, after `mpu_dma_noncacheable()` and before `audio_start()`. DMA users
  checked: the SAI buffers are in MPU region 7 (non-cacheable); `adcRaw` is cacheable, one aligned
  32-byte line, never written by the CPU, and `HAL_ADC_ConvCpltCallback` already invalidates it
  before reading when the cache is on. I2C is blocking. The cache now covers the delay line and
  ages (AXI SRAM) and constants in flash; DTCM and ITCM are never cached. Builds; `dspLoad` not
  yet re-measured. If anything reads stale or the pots stop responding, this is the first suspect.

### 2026-11-14: more idle stages skipped

- `dspLoad` after ITCM/DTCM and the D-cache: 59% idle, 58% playing (was 82% at the same settings).
- Now also skipped per block while their output isn't used, like the clippers and space effects:
  the overdrive at mix 0 (`overdriveSilent`, drive 0), the drive follower at amount 0
  (`followIdle`), and the tracking compressor at amount 0 with the fuzz and follower off
  (`compressorIdle`, drive under 0.05). Output bit-identical in the PC sim (level sweep, space and
  pop tests); block time at drive 0 about half (5.3 to 2.5 us, PC), at 0.03 5.6 to 4.7 us.
- Not covered: the per-block config maths (small), and a bypass: `effectEnabled` (footswitch) and
  `ioState` (jack detect) aren't set anywhere yet. Builds, not yet tested on hardware.

### 2026-11-15: feedback guard around 2 kHz

- New output stage before the tilt, both channels, only while `configFeedbackGuard` is in (the
  higher of drive over 0.6 to 1 and reverb over 0.5 to 1):
  - a peaking cut at `FEEDBACK_CUT_HZ` (2 kHz, Q 1.4): `FEEDBACK_CUT_STATIC_DB` (2) with the guard
    fully in;
  - plus a dynamic cut, up to `FEEDBACK_CUT_MAX_DB` (12) in all, following the share of the output
    power in a narrow 2 kHz band (Q 3), measured before the cut and averaged over 150 ms: none
    under -22 dB share, full at -8 dB. Normal playing sits around -15 to -29 dB, so it already cuts
    1 to 6 dB extra at times. 20 dB/s in, 3 dB/s out;
  - when the band clearly takes over (-12 to -4 dB share: a feedback tone, not playing) the
    compressor's lift is pulled down too, by up to `FEEDBACK_LIFT_CUT_DB` (30): at high drive the
    lift is most of the loop gain keeping a howl going, and the EQ cut alone only lowered the
    howl's level (the fuzz and compressor made it back up). Normal playing never reaches it:
    sustain unchanged in the sim.
- Sim closed acoustic loop (output -> 5 ms -> 2 kHz resonance Q 4 -> gain -> input), drive 1,
  reverb 0.8: loop gain 0.1 and 0.3 howled steadily at -15 dBFS without the guard; with it the
  howl starts, then dies away to the noise (-46 dBFS). At 1.0 (very strong coupling) it still howls,
  at -25 dBFS instead of -9. Builds, not yet tested on hardware.

### 2026-11-15: low reverb pot leans to the delay when a tempo is set

- New `spaceDelayFocus` (1 under reverb pot 0.4, 0 by 0.7, and only with a tap tempo set): the delay
  repeats come up to 1.3x (`configDelayMix`), the reverb level down to 0.65x (`configReverbMix`)
  and its decay shortened by 30% (`configReverbDecay`). Sim at reverb 0.3 with a 400 ms tap: repeats
  2 to 3 dB stronger; unchanged with no tap set and at reverb 0.9. Builds, not yet tested on hardware.

### 2026-11-15: delay sounded bitcrushed: loop gate removed

- Measured the repeats for energy off the note's harmonics (sine burst, reverb muted). Clean at drive
  0 (only the tape wow's close sidebands, -99 dB above 2 kHz; the age-based darkening made no
  difference). At drive 1 the 12th repeat was at -31 dB with `SPACE_GRIT_GATE`, -47 without it,
  the same as with all the space grit off. The dead zone trimmed a little off around zero every
  pass, and at 0.99 feedback that piled up into a stair-step on the low-level detail: a bitcrusher.
  At drive 0.85 it also killed the repeats outright by the 12th.
- Removed: `SPACE_GRIT_GATE`, `spaceGritGate`, the dead zone in `loop_saturate`. The dirty send,
  rasp and loop saturation stay. Without the gate the driven repeats sustain longer (drive 1 tail
  holds near -42 dBFS rather than fading to -57 by 9 s); `DELAY_FEEDBACK_DRIVEN` (0.99) sets that.
  Builds, not yet tested on hardware.

### 2026-11-15: stereo output

- The right channel was already live (SAI sends both slots; both DACs, line PGAs and line outputs
  enabled; WM8904 defaults route the right slot to the right DAC, 0 dB, DAC_MONO off) but carried a
  copy of the left: `stereoState` defaulted to `STEREO_DISABLED`, where the chorus, flanger and
  reverb are summed to mono. The other modes were all delay placements (ping-pong, pan).
- New `STEREO_ENABLED` (ioState.h), now the default: the chorus lines take their own side, the
  flanger's right sweep runs a quarter cycle behind, the reverb's two taps go to their own sides;
  the delay repeats stay centred. Ping-pong and pan modes unchanged. `ioState ==
  IO_STATE_ENABLED_MONO` still collapses it to mono once jack detection sets it.
- `codec_init` now writes both DAC digital volumes (R30/R31) to 0 dB, VU on the right write,
  rather than relying on the reset value.
- Sim, left vs right correlation: dry and delay 1.00, chorus 0.85, reverb 0.81, flanger 0.41, full
  high-drive chain 0.48; side levels within about 1 dB except the flanger, whose sides differ with
  where its slow sweep is. Builds, not yet tested on hardware.

### 2026-11-15: fuzz grit, space grit and feedback guard switched off

- The distortion sounded filtered and bitcrushed. Compile switches added (effects.h), all 0:
  `FUZZ_GRIT_ENABLE` (`configFuzzGrit`: the second stage dead zone, offset, extra gain and rasp; the
  dead zone is the same mechanism that bitcrushed the delay), `SPACE_GRIT_ENABLE` (`configSpaceGrit`:
  overdriven sends, wet rasp), `FEEDBACK_GUARD_ENABLE` (`configFeedbackGuard`: the 2 kHz cut, dynamic
  cut and lift pull-down). Each config returns 0 when off, so the code stays and costs nothing.
- Sim with the reverb pot at 0: the level sweep and the fuzz harmonics and band balance at drive
  0.85 and 1 are bit-identical to the build before the grit work. The driven space loops
  (`configSpaceFeedbackDrive`, `SPACE_CLIP_LEVEL_DRIVEN` 0.03) are older and still on. Builds.

### 2026-11-15: wider stereo chorus and flanger

- Stereo modes only (mono unchanged): the chorus LFO's right side now runs `CHORUS_STEREO_PHASE`
  (0.5, opposite) of a cycle from the left, was a quarter; the flanger's right sweep
  `FLANGER_STEREO_PHASE` (0.5), was a quarter. In mono the chorus keeps a quarter (its sides are
  averaged; opposite sweeps averaged would comb) and the flanger stays in step.
- The chorus wet's left-right difference is widened by `CHORUS_STEREO_WIDTH` (2, +6 dB) before it is
  mixed in; the sum is untouched, so mono hears the same. The phase change alone barely moved it:
  the even dry blend, the same in both speakers, dominated.
- Flanger bigger: `FLANGER_DELAY_MAX` 6 to 8 ms, `FLANGER_FEEDBACK_MAX` 0.75 to 0.85.
- Sim, steady note, reverb 0, left vs right correlation: chorus top of range 0.70 to 0.09, chorus mid
  0.86 to 0.43, flanger 0.23 to 0.37 (already wide); each side about 1.8 dB louder with the chorus,
  the flanger up to 2.4 dB louder and peaking 0.38. Builds, not yet tested on hardware.

### 2026-11-15: repeat darkening off

- `RECENCY_MAXDARK` 0.6 to 0: the delay's feedback low pass no longer closes as repeats age, so every
  repeat keeps the tone set by `configDelayTone`. The per-sample repeat age is still kept: the pan
  modes use it to step each repeat across. Builds.

### 2026-11-15: stereo reverb: stereo input, wider tail, ping-pong bounce

- Stereo modes only. `reverb_process` takes the input's left-right difference as well
  (`REVERB_STEREO_INPUT` 1): straight into the lines, added on those the left output reads, taken off
  the right's. The tail's difference is widened by `REVERB_STEREO_WIDTH` (2). Reverb 0.8 alone on a
  steady note: correlation 0.83 to 0.45. Neither of these made the reverb ping-pong: the stereo input
  is swamped by its own diffused middle and feedback, and the widening put the reverb in both
  speakers, so ping-pong repeats at high reverb were a little less separated than before.
- Ping-pong bounce: the reverb return pans side to side (`configReverbBounce`, reverb pot 0.3 to 0.8,
  to `REVERB_BOUNCE_DEPTH` 0.8: +5 / -14 dB), a full cycle every two tap repeats so it swings with
  the ping-pong delay, `REVERB_BOUNCE_FREE_HZ` (1.2) with no tempo, a clipped sine
  (`REVERB_BOUNCE_SQUARENESS` 1.8) so it dwells on each side. Panning only the tail's middle (mono
  exactly unchanged) did nothing audible: on a held note the two sides are largely opposite in phase,
  the middle small. The whole return is panned instead; the mono sum moves by the pan times the
  left-right difference (about +1 dB on average in the sim).
- Sim at reverb 0.9, 400 ms tap: the left/right balance swings 8 to 10 dB every 0.8 s (was steady).
  A held steady tone sits 5 dB to the left through the reverb (the lines ring differently for one
  pitch); plucked notes are balanced within 1 dB. Builds, not yet tested on hardware.

### 2026-11-15: space grit back on

- `SPACE_GRIT_ENABLE` 1 (overdriven sends into the delay and reverb, wet rasp), first of the three
  switched off, as it doesn't touch the dry distortion. `FEEDBACK_GUARD_ENABLE` and
  `FUZZ_GRIT_ENABLE` still 0, to come back one at a time. Builds.
- Space grit by ear: "a bit crushy, but nothing like before". `FEEDBACK_GUARD_ENABLE` 1 next;
  `FUZZ_GRIT_ENABLE` still 0. Builds.

### 2026-11-16: space grit on the reverb only

- New `SPACE_GRIT_ON_DELAY` (0): the overdriven send and wet rasp now act on the reverb only; the delay
  send and repeats are clean of them. The delay loop's own saturation, part of the driven space
  loops (`configSpaceFeedbackDrive`), is unchanged. Sim, drive 1, reverb pot 0.8, reverb muted: 2nd
  repeat off-harmonic -49 to -54 dB; by the 12th the loop saturation dominates either way (-49).
  Now on: space grit (reverb only), feedback guard. Off: fuzz grit. Builds.

### 2026-11-16: chorus mostly wet near the top of its range

- `configChorusMix`: +0.35 over modulation 0.4 to 0.55, so the mix is 0.82 at 0.55 and 0.85 at the
  0.6 handover (was 0.47 and 0.5), still fading out as the flanger takes over. Builds.

### 2026-11-16: warm attack (compressor-driven low pass)

- New `configWarmAttack` (tone full to 0.4, gone by 0.6; drive in over 0.15 to 0.25, out over 0.75 to
  0.85): a 2-pole low pass on the drive/fuzz, before the follower (which holds the level). Its cutoff
  follows the tracking compressor's lift: closed (`WARM_ATTACK_CLOSED_HZ` 1 kHz) at 0 dB, the note's
  peak where the compressor holds it down; open (`WARM_ATTACK_OPEN_HZ` 10 kHz) by
  `WARM_ATTACK_OPEN_LIFT_DB` (9 dB) of lift as the note decays. Closes in `WARM_ATTACK_CLOSE_MS` (2) on
  a pick, opens over `WARM_ATTACK_OPEN_MS` (120). Crossfaded in by the amount, so no step at the edges;
  skipped outside its range or with the compressor idle.
- First version scaled the opening to the compressor's full lift (about 23 dB): it only opened
  partway within a note.
- Sim, pluck at drive 0.5 tone 0.3: energy above 1.5 kHz 12 dB down on the pick, within 1 dB of the
  plain sound by 1 s, the same by 1.6 s; its brightness holds through the decay where the plain note
  dulls. Level unchanged; drive 0.95 or tone 0.8 unchanged. Builds, not yet tested on hardware.
- Warm attack opens half as quick: `WARM_ATTACK_OPEN_LIFT_DB` 9 to 18, `WARM_ATTACK_OPEN_MS` 120 to 240.
  Sim, drive 0.5 tone 0.3, above 1.5 kHz against the plain sound: -8 dB at 0.6 s (was -4), -5 at
  1 s (was -1), -3 at 1.6 s, within 1 dB at 2.2 s. Builds.

### 2026-11-16: envelope filter: drive or chorus, high pass at a brighter tone

- `envelopeFilterAmount`: from the drive (in over 0.15 to 0.25, out over 0.75 to 0.85) or the chorus
  (modulation in over 0.1 to 0.25, out as the flanger takes over); either alone gives
  `ENVELOPE_FILTER_SINGLE` (0.65), both the full amount. The compressor now keeps running while it's
  on (`compressorIdle`), as the filter follows its gain.
- Split by the tone: `configWarmAttack` (the low pass) fades out over tone 0.55 to 0.75 (was 0.4 to
  0.6); `configThinAttack`, new, takes over there: a 2-pole high pass, closed at
  `THIN_ATTACK_CLOSED_HZ` (600) on the pick, open at `THIN_ATTACK_OPEN_HZ` (30, transparent) on the
  same envelope.
- Sim, pluck, energy above 1.5 kHz / below 300 Hz against the unfiltered sound: tone 0.3, drive 0.5
  alone -9 dB highs on the pick (was -12), chorus 0.4 alone -9 (was off), both -12; tone 0.85, drive
  alone lows -2 dB on the pick, drive and chorus -10, filled back in by 1.6 to 2.2 s. Builds, not
  yet tested on hardware.
- Reworked: one envelope over the note instead of a tone split. `configEnvelopeFilter` = the
  drive/chorus amount times the tone window (in over 0.15 to 0.35, full to 0.55, out by 0.75). The low
  pass closes on the pick and opens as the compressor lifts the decay; as it opens, a 2-pole high pass
  (`ENVELOPE_HIGHPASS_HZ` 250) fades in by the same openness, replacing it. `configWarmAttack`,
  `configThinAttack` and `THIN_ATTACK_*` removed. Sim, drive 0.5 + chorus 0.4, tone 0.45: highs
  -13 dB on the pick, level with the plain sound by 1 s, then +4 dB at 1.6 s and +7 at 2.2 s as the
  high pass thins the ring; tone 0.1 and 0.85 unchanged. Builds.

### 2026-11-16: envelope tone window wider, chorus fully wet with it, chorus depth trimmed

- `envelopeToneWindow`: in over 0.15 to 0.35, full to 0.6, out by 0.85 (was full to 0.55, out by 0.75).
- `configChorusMix` heads to fully wet by the tone window times `chorusEngaged` (modulation in over 0.1
  to 0.25, out with the flanger takeover), so with the envelope going the chorus is all wet; with the
  chorus off nothing changes. First version scaled it by the envelope's strength: only 0.92 wet with
  the chorus alone as a trigger.
- `CHORUS_DEPTH_TRIM` (0.85) on `configChorusModulationScale`: 15% less swing everywhere (0.84 to
  0.71 ms at modulation 0.3).
- Sim: chorus all wet is about 4 to 5 dB louder per side than the 0.43 mix it replaces, and very wide
  (correlation -0.45 to -0.67), with no dry signal to anchor the centre. Builds.
- Envelope sweeps from warm to thin twice as fast: `WARM_ATTACK_OPEN_LIFT_DB` 14 to 7,
  `WARM_ATTACK_OPEN_MS` 240 to 120. Builds.

### 2026-11-16: flanger pushed back, swell on the chorus envelope. **Dates stopped being tracked past this point**

- Flanger later on the modulation pot: `configFlangerTakeover` 0.75 to 0.9 (was 0.6 to 0.75), its depth,
  speed and feedback deepen over 0.9 to 1 (was 0.75 to 1); `configChorusPosition` spread over 0 to 0.75
  (was 0.6) to match.
- New `configSwell` (envelope tone window times modulation in over 0.5 to 0.55, out with the flanger
  takeover, so full over about 0.55 to 0.75, with the envelope filter on): picks fade in. Gain =
  slow follower / fast follower of the input level (the fast one is the compressor's `trackingDryFast`;
  the slow one rises with `SWELL_OPEN_MS` 150, falls at once), floored at `SWELL_FLOOR` (0.1, -20 dB).
  Applied after the drive output gain, before the chorus, delay and reverb.
- First version opened on the compressor's lift (2.5 dB): plucks came back too slowly, and a held note
  kept resetting the compressor's reference to itself, so it stayed 19 dB down. The follower ratio
  leaves held and decaying notes untouched.
- Sim, chorus 0.65 tone 0.45: a pluck starts about 20 dB down, back to its normal level in about
  175 ms; a held note swells in and then sits at its normal level. Builds, not yet tested on hardware.
- Swell reworked ("still a very clear instant attack"): its own fast follower (`swellFast`, instant
  rise, `SWELL_RELEASE_MS` 300 release) on the input before the clippers, which runs
  `OVERSAMPLE_LATENCY` samples ahead of where the gain is applied, so it has a little lookahead (the
  compressor's follower rises over its 15 ms attack, after a real pick's transient). Slower and
  deeper: `SWELL_OPEN_MS` 150 to 400, `SWELL_FLOOR` 0.1 to 0.03 (-30 dB). Sim, sharp pick (instant
  note plus a 3 ms click), peak against 600-800 ms in: 10-25 ms -23 dB (was -12), 50-100 ms -7 (was
  +1), full by about 300-400 ms; drive 0.8 -27 dB rising to full by about 400 ms. Held notes settle at
  their normal level. With the swell at 150 ms the fade was over in about 100 ms, too short to hear
  as a fade. Builds.
- Envelope low pass less restrictive: its closed point follows the tone pot, `WARM_ATTACK_CLOSED_HZ`
  1.4 kHz (was 1 kHz) at tone 0.2 and under rising to `WARM_ATTACK_CLOSED_BRIGHT_HZ` 3.5 kHz at 0.8.
  Sim, drive 0.5, highs above 1.5 kHz on the pick against no filter: tone 0.3 -5 dB (was -6), 0.5 -4
  (was -9), 0.7 -2 (was -4); the ringing part unchanged. Builds.
- Envelope tone window full to 0.7, out by 0.9 (was 0.6, 0.85). New high shelf in the envelope filter,
  brought up with the high pass as the note opens: `ENVELOPE_SHELF_GAIN` 1.4 (+3 dB) above
  `ENVELOPE_SHELF_HZ` 2.5 kHz. Sim, drive 0.5, highs above 1.5 kHz once ringing (1.6 to 2.2 s) against
  no filter: tone 0.7 +9 to +10 dB (was +4), tone 0.8 +3 to +4 (was outside the window). Builds.
- Fixed: the envelope filter gated the sustain soon after its high pass came in. The 600 Hz 2-pole
  high pass took away the fundamental, most of a ringing note's level, leaving harmonics that die
  fast. The drive follower made that up at drive 0.5 with the chorus off, but with the chorus on or
  the drive low nothing did: sim, low E, chorus 0.3, drive 0, the note fell 10-11 dB under the
  unfiltered one by about 2.5 s. Now the high pass replaces the low pass only `ENVELOPE_HIGHPASS_DEPTH`
  0.8 of the way (lows 14 dB down, not gone), and a makeup gain matches the filtered level back to the
  unfiltered one (followers at `ENVELOPE_MAKEUP_MS` 40 ms, lifting up to `ENVELOPE_MAKEUP_MAX` 5,
  +14 dB, never cutting). Same case now within 1-2 dB through the whole decay; the ringing highs at
  drive 0.5 are still +11 to +12 dB over no filter at tone 0.5-0.7. Also a low boost on the pick:
  `ENVELOPE_PICK_LOW_GAIN` 1.6 (+4 dB) below `ENVELOPE_PICK_LOW_HZ` 250 Hz while the filter is closed,
  gone as it opens. Builds.
- Fixed: the envelope filter snapped shut on a note's tail. Its openness follows the compressor's
  lift, and once the dry input sinks under `TRACKING_COMPRESSOR_LIFT_FLOOR` that lift fades out, which
  the filter took for a new pick and closed on in 2 ms: the tail went dark just as it got quiet. Under
  the floor it now closes over `WARM_ATTACK_TAIL_CLOSE_MS` (800 ms), so the next pick out of silence
  still starts warm. Sim, G string 10th fret (349 Hz) at guitar levels: the envelope-on tail is now
  within 1 dB of envelope-off. The remaining fast fall at the end of quiet, high notes is the
  compressor's lift fading under the floor (about 3 dB out per dB in), envelope or not. Builds.
- Reverb drift in the pan modes (`STEREO_PANLEFT` / `STEREO_PANRIGHT`), in place of the bounce: like
  the repeats, the tail stays centred while it's fed and drifts to the near side as it ages, the far
  side fading out. Its age is how far the reverb's input has fallen under its recent peak
  (`REVERB_DRIFT_DB` 12 dB for the full drift); it drifts with a time constant of
  `REVERB_DRIFT_REPEATS` 1.5 tap repeats (600 ms with no tempo) and comes back over 150 ms when
  playing starts. Ping-pong and stereo on keep the bounce. Sim, pan right, reverb 0.7, no tap, after
  the playing stops: far side -8 dB under the near at 250 ms, -13 at 500 ms, -17 at 750 ms. Builds.
- Pan modes made much stronger: the repeats were hard to place (first repeat, the loudest, dead
  centre; far side only -4 dB on the 2nd). The far side now fades from the first repeat on, twice as
  fast (`configPanSpeed` 1.0, was 0.5). Sim, drive 0.5, reverb 0.7, 400 ms tap, near/far side: repeat
  1 -26/-31 dB, repeat 2 -34/-52, repeat 3 -41/-70. Builds.
- Swell given its own tone window (in over 0.15 to 0.4, out from 0.8 on a ramp ending at 1.2, so
  half is left at the top) and no longer needs the envelope filter on (that stops at tone 0.9). Part
  amounts now scale the dip in dB (gain^amount): blended linearly, 75% of it left the pick only
  -3 dB down. Sim, drive 0.5, modulation 0.65, pick 10-25 ms in against the body: tone 0.3 -11 dB,
  0.6 -23, 0.9 -15, 1.0 -7 (was -3 at 0.9, +2 at 1.0). Builds.
- Reverb drift in the pan modes made harder and earlier: it now leans half way (`REVERB_DRIFT_BASE`
  0.5, far side -6 dB) even while playing, goes fully over once the input has fallen 6 dB (was 12),
  with a 0.5-repeat time constant (was 1.5; 200 ms without a tempo, was 600). Sim, pan right, reverb
  0.7, no tap, far/near: while playing -10 dB (was -3), 250 ms after stopping -34 dB (was -8).
- Reverb in the pan modes reworked from the drift to a jump: each pick puts the tail on the origin
  side (away from the pan direction), it holds there one tap repeat (`REVERB_JUMP_HOLD_REPEATS`; 300 ms
  without a tempo), then jumps to the near side with a 25 ms time constant (`REVERB_JUMP_MS`). Picks
  are judged on the dry guitar (the swell's instant follower: over `REVERB_JUMP_PICK_LEVEL`, 1.5x the
  level a block before, 80 ms lockout), so the delay repeats feeding the reverb don't set it off.
  Sim, pan right, reverb 0.7, no tap, one pick: the tail on the left for 300 ms, then within 100 ms
  the left falls from -41 to -71 dB while the right holds at -45 to -50. Builds.
- Reverb jump in the pan modes made a slow, staged move: after the hold the near side fades in
  (`REVERB_JUMP_MS` 250 ms time constant, was 25 then 85), the origin side staying up
  `REVERB_JUMP_LINGER_MS` 250 ms longer before fading the same way; a pick brings it back over
  `REVERB_JUMP_RETURN_MS` 85 ms. Two gains (near, origin) in place of the one pan. Sim, pan right,
  reverb 0.9, no tap, one pick: left only to 300 ms, both sides 350 to 650 ms, then the left falls
  from -46 to -63 dB by 950 ms while the right holds at -45 to -50. Builds.
- Two reverb tanks in the pan modes, so an old tail doesn't hop back to the origin side on a new pick:
  the diffusers are shared, and each pick switches the input to the other tank, which starts its own
  hold-and-move from the origin; the tank it left keeps ringing where it is. Only the tail two picks
  old, in the tank being reused, goes back. The second tank's lines (`reverbLinesSecond`, 50 KB) are
  in AXI SRAM (`.delay_ram`, cleared in `Init_Effects`): DTCM has no room. A tank not being fed is
  skipped once its output is under `REVERB_TANK_SILENT`, and the second one runs only in the pan
  modes, so the extra time (about 10% of the DSP work in the PC sim) is only spent while two tails
  overlap. `reverb_process` split into `reverb_diffuse` and `reverb_tank`; the presence boost now runs
  on the summed return (linear, so the same). Other modes unchanged in the sim (repeat levels
  identical). Origin hold also longer: `REVERB_JUMP_HOLD_REPEATS` 1.5 (was 1), 450 ms without a tempo
  (was 300). Sim, pan right, reverb 0.9, picks at 1.0 and 1.8 s: after the second pick the first
  tail holds on the right at -46 to -54 dB (one tank: fell to -75). Builds; dspLoad not yet measured.
- Drive rework: the fuzz now takes over over drive 0.65 to 0.85 (was 0.55 to 0.75; the output-gain
  curve's fuzz term moved with it). The overdrive is fed half by the tracking compressor
  (`OVERDRIVE_COMPRESSED_SHARE` 0.5) for more sustain and an even clip, has an offset into its clipping
  (`OVERDRIVE_BIAS` 0.3: even harmonics, the post-clip high pass takes the offset out), and its gain
  keeps rising past drive 0.4, to 50x by 0.85 (was flat at 19x). Sim, 196 Hz sine: 2nd harmonic -21 to
  -24 dB at drive 0.2 to 0.6 (was none); the pick's peak over the body unchanged within 1 dB; output
  level across the drive pot within about 1 dB of before (drive 0.05 to 0.15 about 0.7 dB quieter).
- Fuzz grit back on (`FUZZ_GRIT_ENABLE` 1), now a small share of the reverb's grit
  (`FUZZ_GRIT_SHARE` 0.35 of configSpaceGrit), with no dead zone (`FUZZ_GRIT_GATE` 0, the bitcrush
  source). Reverb grit harder: `SPACE_GRIT_SEND_DRIVE` 14 (was 8), `SPACE_GRIT_SEND_BIAS` 0.75 (was
  0.6), `SPACE_GRIT_PRESENCE` 2.5 (+8 dB, was +6). Feedback guard eased: `FEEDBACK_CUT_STATIC_DB` 1.5
  (was 2), dynamic cut from `FEEDBACK_SHARE_START_DB` -20 (was -22), release 4 dB/s (was 3). Builds.
- Redesign: all pot bindings removed. Every effect reads its own fields of `effectSettings`
  (`effect_settings_t` in effects.h, volatile, so fields can be set live in the debugger), and every
  effect defaults to off (amount/mix 0, output tone flat, master mix 1): the pedal passes clean
  guitar. No effect is switched by another any more (envelope filter from drive/chorus, swell from
  the chorus, fuzz grit from the reverb grit, space drive and grit from drive x reverb, chorus wash
  from the reverb, delay focus, chorus/flanger handover, feedback guard from drive/reverb, the drive
  output-level curve): each has its own setting. Kept inside effects: overdrive and fuzz output
  levels follow their own gain; the reverb diffusion thins with its size and the space drive; the
  space drive pushes the delay feedback. The clean path through the drive stage now takes the
  compressed signal (the compressor blends itself in by its amount), so the compressor works alone;
  the master mix keeps the plain dry. To bind a pot: assign it to a field, e.g.
  `effectSettings.reverbMix = pots[1];`. Sim: defaults against the input -27 dB (the input DC
  blocker's phase), each effect alone changes the output, the pots have no effect. The PC sim
  harnesses in the scratch dir that set `pots[]` no longer drive anything. Builds.
- All grit removed: the fuzz grit (second-stage dead zone, offset, extra gain, rasp) and the space grit
  (overdriven reverb/delay send, wet rasp), with their settings fields (`fuzzGrit`, `spaceGrit`),
  switches (`FUZZ_GRIT_ENABLE`, `SPACE_GRIT_ENABLE`, `SPACE_GRIT_ON_DELAY`), defines and state. The
  space drive (loop saturation) and the overdrive offset stay. Builds.
- Pots 5 and 6 added to the ADC scan: pot 5 on PC3 (Nucleo A2, ADC1_INP13), pot 6 on PC2 (Nucleo A4,
  ADC1_INP12), as ranks 6 and 7 after the battery. Done in `MX_ADC1_Init`'s USER CODE 2 section, not
  in CubeMX, so a regenerate keeps it: on the H743 they're the PC3_C / PC2_C analog pads, reaching
  ADC1 through the SYSCFG analog switches (closed there). `ADC_CHANNEL_COUNT` 7, `LINPOT_COUNT` 6,
  `pots[4]` and `pots[5]`. Not bound to anything yet. Builds; not yet checked on hardware.
- Settings struct (`effectSettings`) dropped again: back to the plain config functions, each now
  returning a constant 0 (bottom of its range), except where 0 would itself change the clean sound:
  `configMasterMix` 1, `configOutputTone` 0.5 (flat), `configDriveOutputGain` 0.5 (unity). Configs
  derived inside an effect keep their formulas (overdrive/fuzz level from their gain, the chorus
  settings from `configChorusPosition`, delay sustain, reverb diffusion). Sim: still passes clean
  guitar (-27 dB against the input, the DC blocker). Builds.
- Pots 5 to 7 added to the ADC scan: pot 5 PA0 (ADC1_INP16), pot 6 PA6 (INP3), pot 7 PB0 (INP9), as
  ranks 6 to 8 after the battery, in `MX_ADC1_Init`'s USER CODE 2 section (delete it if they're
  added in CubeMX later). `ADC_CHANNEL_COUNT` 8, `LINPOT_COUNT` 7, `pots[4]` to `pots[6]`. The tap
  LED moved from LD1 (PB0, now pot 7) to LD2 (yellow, PE1). On the Nucleo, LD1 and its resistor are
  still on PB0: open its solder bridge, or the LED clamps pot 7 above about 2 V. (The PC2/PC3 pots
  5 and 6 from before were removed.) Builds; not yet checked on hardware.
- Pots 5 to 7 now set up in CubeMX (regenerated): scan ranks 1-8 are PB1 pot 4, PA4 pot 2, PA3 pot 1,
  PA5 pot 3, PA0 pot 5, PA6 pot 6, PB0 pot 7, PC0 battery. The USER CODE block that added them is
  removed; `ADC_BATT_RANK` 7 and `ADC_RANK_TO_POT` match the new order. Tap LED stays on PE1 (LD2).
  Builds; not yet checked on hardware.
- New pot layout. Drive fixed, always on, at what the old drive pot gave at 0.4: overdrive fully in at
  gain config 0.75 (about 19x), drive follower in, drive volume -3.2 dB; fuzz, envelope filter, swell
  and space drive off. Pots:
  1 (PA3) Comp: compressor amount over 0 to 0.3, then the heavy (`_TOP`) compression over 0.3 to 1.
  2 (PA4) Tone: the overdrive's tone, 0.5 = its neutral voicing; output tilt flat, reverb tone fixed.
  3 (PA5) Mod: chorus deepening over 0 to 0.75, flanger taking over 0.75 to 0.9, deepening to 1 (as
  the old chorus pot; no wash).
  4 (PB1) Rate: chorus about 0.35 to 3.8 Hz (1.2 Hz in the middle), flanger FLANGER_RATE_MIN to _MAX.
  5 (PA0) Space: the old reverb pot, with no delay interaction (no delay focus, sustain or wow).
  6 (PA6) Delay: repeat level up over 0 to 0.5 and a bit more to 1, feedback about one repeat low and
  more over 0.4 to 1, wow over 0.7 to 1. Always available now: the tap tempo, or a 120 ms slapback
  (`DELAY_DEFAULT_MS`) with no tap; skipped with the pot at 0. The reverb bounce and pan jump still
  follow only a real tap.
  Feedback guard from Space 0.5 or Comp 0.5 up, whichever is higher. Pot 7 (PB0) free.
  Sim: Comp 0 at the clean level and decay; Comp 1 holds a pluck within 4 dB for 2.5 s; Delay 0.2 a
  slapback 21 dB down, 0.5 13 dB down, 1 about 5 dB per repeat. Builds; not yet tried on hardware.
- Envelope filter on the Comp pot (in over 0.1 to 0.4; its pick brightness follows Tone), and the
  swell (pick fade-in) on the Space pot (in over 0.2 to 0.6). Sim: Comp 0.5, highs above 1.5 kHz on
  the pick -29 dB (Comp 0: -22), ringing -23 at 1 s (Comp 0: -41); Space 0.7, the pick 10-25 ms in
  18 dB under the body (Space 0: 9 dB over it), full by about 200 ms; Space 0.4 half of that. Builds.
- Small pops with delay and chorus, two click sources fixed: (1) the feedback guard's cut filter
  restarted with stale state whenever it switched back on (pot jitter at the Space/Comp threshold
  could toggle it): its state is now cleared as it comes in (`feedbackCutWasOn`). (2) the delay,
  skipped with the Delay pot at 0, read out the audio frozen in its line when it came back: the line
  is now wiped as it goes while skipped (one store per sample). Guard eased: from Space or Comp 0.6
  (was 0.5), `FEEDBACK_CUT_STATIC_DB` 1.0 (was 1.5), `FEEDBACK_CUT_MAX_DB` 9 (was 12), dynamic cut
  from `FEEDBACK_SHARE_START_DB` -17 (was -20), `FEEDBACK_LIFT_CUT_DB` 20 (was 30). Swell now in
  over Space 0.5 to 0.9 (was 0.2 to 0.6). If pops remain, check `dspLoad`: 100+ means overrun. Builds.
- Pick attack less noticeable as Comp rises. A pick into a ringing note burst through: the
  compressor was still lifting the tail, and its 15 ms detector let that lift through until it
  caught up (sim, 3 to 40 ms after the pick: +10 to +12 dB over the body at Comp 1, +1 to +5 at
  Comp 0). Now the detector attack goes from 15 ms to `TRACKING_COMPRESSOR_ATTACK_TOP_MS` 1 ms over
  the Comp pot (`configTrackingCompressorAttack`), and the drive follower's attack slows with it
  (`configDriveFollowAttack` = Comp). Sim, same case: Comp 0 +5, 0.3 +4, 0.6 +4, 1 +3; from silence
  at Comp 1 the pick is level with the body. Builds.
- Chain order: the delay moved after the flanger, in parallel with the reverb. Both are fed the
  chorused, flanged signal; the reverb takes it before the repeats are added, so the repeats don't
  run into the reverb (and the delay was already not fed by it). Order now: compressor, overdrive,
  envelope (off), follower, drive volume, swell, chorus, flanger, then delay and reverb side by side,
  output mix, guard, tilt, limiter. Sim: repeats unchanged (delay 0.5: -25, -39, -53 dB ...), the
  reverb tail with the delay on the same as without it. Builds.
- Chorus much deeper before the flanger: the deep part of its LFO depth 0.35 (was 0.12), so the sweep
  reaches about +/-2.7 ms (was 1.3) by Mod 0.75. Top modulation speed doubled: the Rate pot's upper
  half rises faster, chorus to about 7.6 Hz at Rate 1 (was 3.8; 3.2 Hz at the deepest chorus, was
  1.6), the bottom half unchanged; `FLANGER_RATE_MAX` 1.2 Hz (was 0.6). Pitch swing at the deepest
  chorus: about 14 cents at Rate 0.5, 90 at Rate 1. Builds.
- Issue: no audio at all through the amp, not even noise; `inPeak` and `outPeak` very low, while codec
  I2C still seemed to work. Fixed by pressing the breadboard components back down; the exact cause
  wasn't found, possibly a loose I2C pull-up. If it comes back, check in Live Watch: `codecReady` /
  `codecError` (an init that fails part way can leave the analog side off with I2C still answering),
  `audioBlocks` rising about 1500/s, and the exact `inPeak` (0 = no audio data: MCLK on PE2 or ADC
  data on PE3; a few counts = ADC running, analog side dead: AVDD, input, or analog ground).
- Chorus reverted from the much deeper / 2x faster version (it sounded wrong), then: depth at the top
  15% over the original (deep part 0.153, was 0.12: about +/-1.5 ms of sweep), and the Rate pot's
  speed range 15% wider around the same 1.2 Hz middle (about 0.31 to 4.5 Hz, was 0.38 to 3.8). The
  flanger keeps `FLANGER_RATE_MAX` 1.2 Hz from the faster version. Builds.
- Flanger top speed back to the original: `FLANGER_RATE_MAX` 0.6 Hz (was 1.2). Builds.
- Delay louder: send unity (`configDelayStrength` 1, was 0.5), repeat mix 0.6 by Delay 0.5 and 1 at the
  top (was 0.45 and 0.6). The first repeat against the dry: Delay 0.25 -11 dB, 0.5 -5, 0.75 -2, 1 level
  with it (was -11 at the top). Builds.
- Delay repeats blending and burying the dry: delay wow off (`configDelayWow` 0, it detuned each
  repeat), and delay ducking added. The repeats' mix is pushed down by up to `DELAY_DUCK_DB` 9 dB
  (amount `configDelayDuck`, over Delay 0.3 to 1) while the dry guitar is near its recent peak (the
  swell's instant follower against the compressor's reference), coming back as it falls
  `DELAY_DUCK_RANGE_DB` 18 dB under it; nothing under `DELAY_DUCK_FLOOR` (noise). Only the mix is
  ducked, so the repeats written meanwhile come back full. Sim, Comp 0.5, Delay 1, one 2 s note:
  repeats 7 to 9 dB under the dry while it plays (were level with it), easing back as it fades,
  full after it stops. Builds.
- Fuzz removed entirely: its configs, `fuzz_process` / `fuzz_stages`, state, ramps, the per-block
  setup, the fuzz input gain from the compressor, the overdrive/fuzz skip flags, and every `FUZZ_*`
  define. The compressor's output is now `compressorOut`. `DRIVE_FOLLOW_ATTACK_FUZZ_MS` renamed
  `DRIVE_FOLLOW_ATTACK_SLOW_MS` (the follower's slow attack, now on the Comp pot). It was already at
  mix 0, so the sound is unchanged. Builds (about 800 bytes smaller).
- Pot 3 split into Delay / Mod: neutral in the middle (nothing over 0.48 to 0.52, `POT_SPLIT_DEADBAND`),
  0.52 to 1 = the old Mod pot's 0 to 1 (chorus into flanger), 0.48 down to 0 = the old Delay pot's 0 to
  1. So it's modulation or delay, not both. The separate Delay pot (pot 6, PA6) is removed; pots 6 and
  7 are free. Builds.
- TEMPORARY pre-drive on pot 6 (PA6): a simulated drive pedal in front of the whole chain (right
  after the input DC blocker, so the dry path and every follower see it too), for testing the pedal
  after other pedals. High pass 120 Hz, offset clip at 2x with ADAA, DC removal, 2-pole low pass at
  5 kHz; gain 3x to 300x over the pot (mix fades in over its first 5%), output level set so a 0.2 peak
  comes back at 0.2 (`PRE_DRIVE_*`). Off (skipped) at 0. Sim: at full, a pluck starts about 6 dB
  louder and holds level far longer (a drive compresses); block time up about 2.5 us in the PC sim
  (check `dspLoad`). Builds.
- TEMPORARY pre-drive moved to after the compressor: the clean path and the overdrive both take the
  pre-driven compressed signal; the compressor's detector, the swell and the delay ducking still
  follow the plain guitar. Sim, Comp 0.6 with the pre-drive full: the note holds within 1 dB for 2.5 s,
  no pick spike. Chorus mix lighter at the bottom of its half: eases up (power 1.5) to 0.4 by Mod 0.4
  (was 0.4 by about 0.2): Mod 0.1 0.05 (was 0.27), 0.2 0.14 (was 0.40), 0.3 0.26; unchanged from 0.4.
  Builds.
- Internal feedback with the TEMPORARY pre-drive. The DSP chain itself is stable (sim, every pot at
  its worst: a click dies away, faint input noise settles flat), so it's an analog loop, output
  leaking back to the input (breadboard wiring and ground, or guitar and amp). The pre-drive added
  about 26 dB of small-signal gain (faint noise: -70 dBFS out with it, -96 without), enough to close
  the loop. Fixed with a gate on the pre-drive: under `PRE_DRIVE_GATE_LEVEL` (-50 dBFS on the plain
  guitar, the compressor's detector) its gain falls with the level. Sim: noise between notes -120
  dBFS (was -70); a note at Comp 0.6 still holds for about 3 s. Builds.
- Feedback with the compressor engaged: reproduced in the sim with the output leaking back to the
  input (3 ms, -30 to -15 dB, as through breadboard wiring or an amp): at Comp 1 a -30 dB leak held a
  howl at -24 dBFS forever. The compressor's lift (24 to 40 dB on quiet signals) closes the loop; the
  old guard only covers the 2 kHz region and from Comp 0.6. New howl guard, any frequency: a note
  starts with a pick and decays, a howl has no pick and holds. With no pick for `HOWL_NO_PICK_MS`
  400 ms, then the plain guitar's level holding (at least `HOWL_DECAY_RATIO` 0.98 of its 300 ms
  follower) for `HOWL_HOLD_MS` 300 ms without a break, the compressor's lift and the pre-drive's gain
  come down at 20 dB/s, up to 40 dB, and keep going until the next pick (which resets it) or the
  input reaching the noise (`HOWL_FLOOR` -70 dBFS, easing back 6 dB/s). Sim: every leak case dies
  within about 1 to 3 s of the howl taking over (with the pre-drive too); normal notes, including a
  quiet G 10th fret at Comp 1, identical to no guard. Builds.
- Volume jumps with the compressor and the TEMPORARY pre-drive both on: since the pre-drive moved
  after the compressor, the drive follower's reference was the pre-driven signal, so the output
  loudness followed the pre-drive (sim, steady plucking: -25 dBFS at pre-drive 0, -15 at full). The
  follower's reference is the plain compressed signal again (`compressorPlain`); the pre-drive only
  changes the tone. Now within 1.5 dB across the pre-drive at every Comp setting; a note's sustain set
  by Comp alone (the pre-drive no longer adds its own); the howl guard still catches a -20 dB leak.
  Builds.
- Tone pot now also sets the chorus brightness: the chorus wet low pass from `CHORUS_WET_DARK_HZ` 1.5 kHz
  at Tone 0 to `CHORUS_WET_BRIGHT_HZ` 12 kHz at 1 (about 4.2 kHz in the middle, as before), in place
  of the darkening with chorus depth. And a treble shelf on the output over Tone 0.85 to 1, up to
  `OUTPUT_TREBLE_MAX` +6 dB over `OUTPUT_TREBLE_HZ` 4 kHz. Sim, share above 4 kHz on a pluck: chorus
  off, Tone 0.2/0.5/0.85/1: -46/-38/-30/-24 dB; deep chorus: -58/-43/-31/-25. Builds.
- 80s plate at low-ish Space (`configReverbPlate`: in over 0.08 to 0.18, full to 0.45, back to the hall
  by 0.6): decay at least `REVERB_PLATE_DECAY` 0.88 (about 2 s), lines at 75% (`REVERB_PLATE_SIZE`
  -0.5, denser), input diffusion 20% stronger, the tail at full brightness, and the reverb input
  high-passed (2-pole, `REVERB_PLATE_LOWCUT_HZ` 300 Hz). Sim, Space 0.3, a short pluck's tail: about
  30 dB/s decay (hall 55), share above 4 kHz -36 dB (hall -47), the lows thinner; Space 0.7 unchanged.
  Builds.
- Micro pitch shifter added, not bound to a pot (`configPitchMix` 0, skipped; `configPitchCents` 12):
  a stereo doubler after the flanger (so the delay and reverb take it), the left side shifted up and the
  right down, each blended half and half with the dry at mix 1. A delay line (`pitchLine`, 4096 samples
  in AXI SRAM, cleared in `Init_Effects` and when it switches off) read by two taps half a 40 ms window
  apart (`PITCH_WINDOW`), sliding at the shift rate with triangular crossfades. Sim, fully wet, 440 Hz:
  +12.3 / -12.4 cents, level within 1.8 dB through the crossfades; off, output unchanged. Builds.
- `pitchLine` (micro pitch shifter, 16 KB) moved from AXI SRAM to DTCM (.bss): zero-wait, and out of the 16 KB D-cache the delay and second reverb share. DTCM now about 13 KB free (stack headroom). Builds.
- Stack reservation raised to 4 KB (`_Min_Stack_Size` 0x1000 in STM32H743xx_FLASH.ld, was 1 KB), so the link fails if DTCM data would grow into the stack. DTCM about 10 KB unreserved after it. Builds.
- TEMPORARY pre-drive removed (pot 6 free again): `pre_drive`, its configs, state, gate and `PRE_DRIVE_*` defines; the follower reference and the overdrive input are back to the plain compressed signal and guitar. The howl guard stays (it covers the compressor alone). Sim: Comp sustain as before, a -30 dB leak at Comp 1 still caught. Builds.
