# Pedal_FW bring-up log

Running record of firmware changes, hardware issues, and debugging for the
STM32H743 + WM8904 guitar pedal. Newest state is summarised first; the history
below is in date order.

---

## Current state (2026-10-25)

**Status:** fresh start. All debug tooling removed (2026-10-25); the debug
version is saved in `../Pedal_FW_snapshot_2026-10-25_debug/`. The codec
initialises after a few attempts; analog line output not yet confirmed.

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

Debug switches (effects.h): `DSP_TEST_TONE` plays a 1 kHz -12 dBFS triangle; `DSP_PASSTHROUGH` copies the left input to both outputs. Both skip the effects.
Status variables in main.c for Live Watch: codecReady, codecError, codecAttempts,
i2cError, audioBlocks, saiRestarts, saiErrorA/B, inPeak, outPeak, outputActive.

Robustness kept from bring-up: I2C digital noise filter
(`I2C_DIGITAL_FILTER`), 3 tries per codec write (`CODEC_WRITE_TRIES`),
`WSEQ_SETTLE_MS`, bus recovery, SAI watchdog.

`configDelayLength` follows pot 1 (`pots[0]`, PA6). The other effect configs
in `effects.c` still point at fixed `FLOAT_x` constants, not at the pots.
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
