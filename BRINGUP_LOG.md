# Pedal_FW bring-up log

Running record of firmware changes, hardware issues, and debugging for the
STM32H743 + WM8904 guitar pedal. Newest state is summarised first; the history
below is in date order.

---

## Current state (2026-10-23)

**Status:** codec I2C link drops out partway through `codec_init`. Audio path
(SAI/DMA) runs. No analog output yet.

### Debug switches currently set

| Switch | File | Value | Meaning |
|---|---|---|---|
| `DSP_TEST_TONE` | `Core/Inc/effects.h` | 1 | Output a 1 kHz, -12 dBFS sine on both channels, ignore input |
| `DSP_PASSTHROUGH` | `Core/Inc/effects.h` | 1 | Raw input words copied to both outputs (only used when the tone is off) |
| `CODEC_ID_ONLY` | `Core/Src/main.c` | 0 | 1 = `codec_init` stops after reset + ID check |
| `CODEC_REG_DUMP` | `Core/Src/main.c` | 0 | 1 = read codec registers into `codecDump[]` after init and every second |
| `I2C_DIGITAL_FILTER` | `Core/Src/main.c` | 15 | I2C digital noise filter, 15 x 250 ns = 3.75 us at the 4 MHz CSI clock |
| `I2C_STRESS_TEST` | `Core/Src/main.c` | 1 | 200 codec ID reads with SAI off, then 200 with SAI on, before `codec_init` |

To return to normal operation: `DSP_TEST_TONE 0`, `DSP_PASSTHROUGH 0`,
`CODEC_ID_ONLY 0`, and remove the `DEBUG` blocks in `main.c` when done.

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
| PE11 / PE12 / PE13 | LEDs | stereo / effect / pedal status (show `startupStage` in binary) |
| PE15 / PB11 / PB10 | LEDs | batt green / red (Error_Handler blink) / yellow (HardFault blink) |

### Debug watch variables

| Variable | Meaning |
|---|---|
| `startupStage` | 1 Init_State, 2 Init_Effects, 3 effects done, 4 starting SAI, 5 SAI started / codec_init retrying, 6 codec ready, 7 main loop |
| `codecReady`, `codecInitAttempts`, `codecInitLast` | codec_init progress; negative codes listed in `codec_init` |
| `codecInitHistory[8]` | Results of the first 8 codec_init attempts |
| `i2cRecoveries`, `i2cSdaStuckCount` | I2C bus recoveries run, and how many found SDA held low |
| `audioBlocks` | DSP blocks processed, ~1500/s |
| `inPeakLeft`, `inPeakRight`, `outPeakLeft`, `inRawWord` | Audio level meters (raw 24-bit, full scale 8388607) |
| `saiRxStartStatus`, `saiTxStartStatus`, `saiErrorCount`, `saiErrorCodeA/B` | SAI start results and HAL_SAI_ERROR_* bits |
| `rxDmaRemaining`, `txDmaRemaining` | DMA NDTR; changing = DMA moving |
| `audioRestarts` | Times the SAI watchdog restarted audio |
| `errorHandlerCaller` | Nonzero = Error_Handler ran; return address of the caller |
| `codecDump[]`, `codecDumpFirst*`, `lineOutLeftFaults` | Codec register snapshot and left-output check (only with `CODEC_REG_DUMP 1`) |
| `pedal_cycles_last`, `pedal_cycles_max` | DSP cycle counts per block |

### Open issues

1. **`codec_init` needs a few attempts** (first 4 fail at `-15`, then
   succeeds) after the charge pump caps were replaced with 2.2 uF
   electrolytics. Ceramic X5R/X7R still recommended.
2. **VMID not coming up** (VMIDC -0.2 V), line outputs silent. Charge pump
   is fine. Explicit bias/VMID enable added; result pending.
2. **Codec may be damaged** from running with DBVDD at 1.8 V while 3.3 V
   signals drove its pins (see 2026-10-23).
3. **Analog section never confirmed running.** VMIDC, CPVOUTP/N, CPCA/B all
   measured ~0 V. Line output registers (R15, R94) read 0, R22 read 0.
4. **Cold boot vs reflash difference** on audio start: fixed in firmware by
   disabling the SAI RX frame-sync error interrupts and adding a watchdog;
   not explicitly re-confirmed on a cold boot.

### Things still marked VERIFY

- `s24_to_f`: 24-bit samples assumed in the low bits of each 32-bit word. Confirm with a loopback.
- `codec_init` `LIN_VOL = 00101` assumed 0 dB input gain.
- WM8904 register bit positions used by `line_outputs_enable()` and `check_left_output()` (R4, R5, R15, R18, R22, R94, R98) were written from memory.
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
