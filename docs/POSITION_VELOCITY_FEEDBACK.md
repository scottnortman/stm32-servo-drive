# Modular position / velocity feedback and Hall commissioning

The current target is±30 mechanical RPM at24 V, with a**2.5 A current-vector
command cap**. Current PI remains the saved1.0/2500 pair. Velocity gains and
bench status are recorded separately in the handoff; do not confuse candidate
software with a validated tune.

The installed interface0x10015 supports continuous -30/0/+30 RPM steps and
direct live gains, initially zero, without D-axis startup. It raises both
measured-speed range and protection stop to1000 RPM and updates moving-angle
extrapolation to match. Software checks, exact flash readback, unchanged NV
gain sector and disabled-output boot passed; powered validation is pending.
Command amplitude remains30 RPM. See
`LIVE_VELOCITY_TUNING.md`. The six-second0x10012 workflow described below is
historical commissioning context.

## Acquisition, estimation and filtering

`position_feedback` separates a sensor source from estimation, filtering and
controllers. `PositionSource` supplies counts, microsecond acquisition time
and validity flags. Results use mechanical radians and radians/second; RPM is
only a display conversion. Direction, counts/revolution, counter modulus,
maximum speed, age limit and count/time window are configurable. Modulus0
means a full wrapping32-bit counter; a nonzero modulus supports absolute encoders.

`PositionMailbox` publishes atomic integer payloads from a single producer,
with bounded read retries. Bit31 of source flags is reserved internally.
Reset only with the producer disabled. Capture publication performs no
floating-point computation, allocation, filtering or waits. A source reader
only reads RAM/MMIO. An I2C/SSI/SPI adapter must schedule transactions elsewhere
and publish their acquisition time, rather than substituting completion time.
Encoder interrupts or DMA completion can use the same boundary.

The estimator handles wrap, missing/invalid data, nonmonotonic timestamps,
implausible movement, reversal and stale samples. Velocity is invalid until
two actual Hall edges arrive, and after a long gap it must be acquired again.
`observed_velocity_rad_s` is a diagnostic interval result that may be rejected;
it must not drive control. Only validated speed/age/flags are control inputs.

`VelocityFilter` supplies reset/step callbacks receiving raw position, velocity
and elapsed acquisition time. It can host a low-pass or a future observer
adapter without modifying the source or capture ISR. The initial Hall filter
is first order with50 ms time constant, over one edge interval. Reversals reset
its history. Missing/stale speed becomes zero with invalid flags; that value
does not constitute a measured standstill.

## Reused repository code

- The O(1) count window was extracted from`encoder.c`; TIM2 quadrature hardware
  and its20-sample integer averaging/startup padding remain. Counter subtraction
  is unsigned across rollover.
- The existing`observer.c` is retained. Its AKM mechanics and800 Hz bandwidth
  are not applied to the GEMS motor. The filter interface allows an appropriate
  observer later, after identifying the mechanics.
- Existing`control.c`, `loops.c` velocity PI entry point, PWM, ADC, board entry,
  current PI and trajectory are reused. AKM friction feedforward is excluded
  only from the separate GEMS velocity profile.
- The existing three-sample20 kHz Hall qualifier is extracted into
  `hall_qualifier.h` and reused for both observation and feedback publication.

## GEMS optical encoder reference

The EM1-1-1250-I provides 1,250 A/B cycles per mechanical revolution and 5,000
counts with x4 quadrature decoding. Bring it up as an independent position and
speed reference for Hall calibration. Reuse TIM2 encoder mode on PA0/PA1 and
capture the index rising edge on PB10/TIM2_CH3 to latch the count in CCR3.
GEMS image `0x10019` samples TIM2 in the foreground at 1 kHz and exposes raw
count, index position/spacing, overcapture, maximum acquisition cycles and
maximum sample gap. The AKM application's 8,192-count scale is specific to
its encoder.
[Encoder wiring and voltage limits](STM32F411_DRV8353RS_INTEGRATION.md#gems-bench-em1-encoder-wiring)
[TIM2 input capture, RM0383 §13.3.5](https://www.st.com/resource/en/reference_manual/rm0383-stm32f411xce-advanced-armbased-32bit-mcus-stmicroelectronics.pdf)

With the drive disarmed, hand-turn the motor in both directions. Verify the
count direction reverses, one mechanical turn gives a 5,000-count change in
magnitude, and consecutive index events in the same direction differ by 5,000
counts. Then use encoder counts at each Hall transition to measure the forward
and reverse sector boundaries. [Bench status](DEVELOPMENT_HANDOFF.md#em1-optical-encoder-bring-up-2026-11-28)

Pass pre-turn, post-clockwise and post-counterclockwise snapshot paths in
order to `tools/tuning/verify_encoder_capture.py`. It checks signed direction,
same-direction index spacing and overcapture, and reports acquisition timing.
For the current discrepancy, `--scope-csv` accepts `Time,A,B,I` or
`Time,CH1,CH2,CH3` in seconds and volts. It counts A rising edges, decodes A/B
and reports ambiguous transitions between each pair of rising index edges.

## Hall source and limitations

The recorded forward sequence is`6,4,5,1,3,2` with UVW weights4/2/1 on PB6/7/8.
Four pole pairs imply24 transitions/mechanical turn:12 edges/s at30 RPM.
Sector centers are nominally0,60,120,180,240,300 electrical degrees. Prior
D-axis captures support this mapping; it is not an independent shaft encoder
or precise angle calibration. Hall-sector quantization is±30 electrical degrees.
Interpolation helps while moving, with extra uncertainty at acceleration,
standstill and reversals. An encoder would improve precise low-speed control.

An initial TIM4 AF2 XOR hardware-capture experiment with about2.56 us input
qualification admitted many events that the existing100–150 us qualifier
rejected. Its5 A run stopped after about1.28 s on raw-current reason3, with2019
capture errors. This does not prove the raw-current cause. The failed image,
captures and compiled late-GPIO/pending-capture regression remain archived.

The current implementation keeps PB6/7/8 as GPIO inputs with their existing
3.3 V internal pulls. **TIM4 is a1 MHz clock only**, with16-bit overflow
extension and no capture interrupts. Qualified Hall changes publish integer
counts/timestamps from the existing control interrupt; estimation/filtering
runs in foreground once per millisecond. PB1/nFAULT, EXTI1 and TIM2 are untouched.
Invalid states/transitions latch source errors until disarmed apply resets it.
Overflow must be serviced within65.536 ms; NV saves are rejected in these
profiles so flash programming cannot stall the clock. ST timer details:
[RM0383](https://www.st.com/resource/en/reference_manual/rm0383-stm32f411xce-advanced-armbased-32bit-mcus-stmicroelectronics.pdf).

The qualified2.5 A/1.9 V six-second D-axis check completed49 transitions with
zero capture/invalid/multibit errors. Maximum current IRQ34.42 us; event
publication2.17 us. User observed normal motion. Three already-HIGH nFAULT
interrupts were rejected; no active fault, raw-current or timing stop occurred.
Plot/stats/raw ZIP:`bench/current-tuning/hall-feedback-qualified-2p5a-20261111.*`.
Filtered-vs-command mean absolute difference was3.76 RPM above15 RPM during
the accelerating trajectory; the command is not an independent speed reference.

## Bounded velocity profile

`repo-velocity-24v.elf` is isolated from the AKM application,12 V standalone,
stationary24 V and original motion24 V profiles. Interface`0x10012`:

- Mode5: Q-current direction probe, at most0.5 A/0.5 s, also limited to8 Hall
  changes. A0.25 A probe produced no Hall crossing;0.5 A advanced forward and
  stopped on the speed/range guard. Positive torque direction was verified.
- Mode6: six-second velocity test, target±15..30 RPM, current command norm
  bounded to the requested limit<=2.5 A, voltage ceiling1.9 V.
- A Q-only startup failed to acquire edges before its finite timeout. The
  revised startup reuses the verified D-axis alignment/trajectory, offset to
  the initial Hall-sector center. It holds the target speed until a valid
  period estimate is acquired, with a3 s handoff deadline.
- At handoff, the same current vector and current-PI voltage integrators are
  rotated into the Hall frame. D-current reference ramps to zero over1 s;
  the existing velocity PI supplies Q-current. Available Q-current is limited
  by the remaining D-current so total command stays within2.5 A.
- Moving angle extrapolates from the sector entry boundary, bounded inside
  that sector. It uses count and timestamp from the same coherent sample.
- Guards include60 RPM raw measured speed, invalid/missing feedback,3 ms
  stale foreground command and the existing USER/current/ADC/nFAULT/45 us
  current-IRQ protections. Stop11 means feedback/control-update guard;
  `g_velocity_fault`, `g_velocity_fault_flags` and`g_velocity_fault_rpm`
  distinguish its cause. No automatic restart or continuous mode is enabled.

The first D-startup transfer entered the PI successfully but candidate gains
Kp0.025/Ki0.05 overshot, stopping at60.63 RPM. Tuning is ongoing; do not report
those gains as validated. The source diagnostic and protections behaved as
intended. No Hall errors occurred in that attempt.

## Viewer, tools and tests

After exact-image flash and disabled-output checks:

```powershell
python tools/tuning/mcuviewer_project.py --velocity24 --elf <matching archived ELF>
```

The20 slots include velocity target/Kp/Ki, Q-current reference/measurement,
cross-axis D-current, voltage/saturation, commanded/measured RPM and command
state. Current Kp/Ki and Q-axis selection are fixed in this view and verified
through the host preflight/NV gate. Five-signal Recorder restrictions remain.
`run_velocity_experiment.py` applies/runs bounded experiments using the existing
MCUViewer transport and SWD snapshot checks. It never flashes/resets/arms.

Estimate flags are: position valid1, velocity valid2,
stale4, source error8, timing error16, range error32, filter error64, reversing128.
Normal moving estimate validity is3. Stale feedback after stopping is expected.
Source-sample flags have their own validity/discontinuity/overrun definitions.
Current hard trips are3.375 A filtered/3.875 A raw for the2.5 A-capable profile;
the2.5 A command cap is not a claim that all physical transients stay below it.

Software validation covers coherent publication, wrap/age/filter failures,
source qualification, real command/NV/USER gates, both-sign current-vector
handoff, D removal and command/current/speed/time guards. Compiled Thumb
emulation verifies GPIO isolation, timer wrap and established shutdown calls.
Upstream23 tests/42 checks, tuning ASan/UBSan and all affected firmware builds
pass. Bench validation is recorded separately in the handoff and captures.
