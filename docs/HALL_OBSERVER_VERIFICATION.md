## Powered tuning workflow correction, 2026-11-12

User explicitly confirms EVM remains ON and wants it left ON for routine
serial/MCUViewer tuning. No OFF confirmation is pending. Drive last verified
disarmed/ENABLE+INLs+PWM LOW after runtime60-12-001; user reports normal motion.
Do NOT ask for routine power-off between bounded runs or target/gain edits.
AGENTS.md requires fresh physical OFF only before flashing/resetting the MCU.
No further flash/reset is needed for the implemented runtime profile settings.

At fixed24V/3A, keep supply ON: while disarmed enter `DTEST rpm turns ramp_s
 dwell_s`, physically press/release USER to arm at zero drive, then `START`.
After automatic bounded stop, repeat without power cycling or reflashing.
`STOP`/USER disarms before changing profile. Existing direct MCUViewer velocity
gain edits retain their behavior; profile motion remains open-loop D-axis.
The USB cycle earlier was recovery for a failed ST-LINK core-ID connection,
not a routine requirement. Serial921600 HELP/STATUS and runtime31s12turn profile
are bench verified. Future estimator firmware code changes still require flash
and fresh OFF confirmation; ordinary supported parameter changes do not.

## Runtime serial profile bench PASS, 2026-11-12

User entered `DTEST 60 12 2 0.5` at921600 after24V/3A power settled, then
physically USER-armed. Armed snapshot verified all four motion fields,
mode8/axis0/2.5A/duration31/1.9V, result0, saved PI1/2500, bus23.790V and
SPI/R5/preflight. Host issued one START after checking this; no APPLY or flash
changed the profile. Full31s/two legs completed reason9,576 qualified Hall
and576 observer events, zero source/invalid/multibit errors. Outputs LOW
post-snapshot PASS. User says motion normal; physical EVM OFF NOT YET confirmed
(the first completion reply said only "normal"); explicit OFF question pending.

Current mean2.500024A, MAE0.02202A, peak2.61871A;20 saturated samples (vector
ceiling1.9V), no active nFAULT stop.55 already-HIGH IRQs rejected (56seen
including boot). Max current IRQ39.51us, qualifier2.84us, foreground192.07us.
Observer steady means+60.089/-60.155RPM, SD0.454/0.607 versus legacy3.399/4.235;
ratios7.49x/6.97x. RMS disagreement above15RPM raw13.46/filter4.38/observer2.48;
apparent field-command lags90/120/140ms. These compare to commanded field
motion assuming unloaded following, not independent velocity accuracy or BW.
Observer remains shadow, Hall geometry nominal. Serial error/drop counters0.
Plot/stats/raw ZIP: `bench/current-tuning/hall-observer-runtime60-12-20261112-001.*`
plus `...-steady.png`; full run saved as runtime60-12-001 in v3-serial archive.
MCUViewer STOP after saved capture; matching project remains loaded. COM3 user-owned.
Next estimator work: calibrate direction-specific Hall boundary maps and verify
transient behavior before selecting observer as velocity PI feedback. Known-
truth/small-signal identification still required for real bandwidth claims.

## Serial verified and probe recovered, 2026-11-12

User reports HELP/STATUS working at921600 while EVM OFF. After flash/safe boot,
SWD dropped: native viewer/CubeProgrammer both failed core-ID reads, even UR.
User reconnected Nucleo USB with EVM kept OFF. Post-cycle snapshot PASS:
interface0x10018,selftest1,NV1/2500,outputs LOW,reason/state0,UART BRR54/CR1x202c.
MCUViewer native ST-LINK restored at1MHz, acquisition RUN/nonempty curve and
all20 subscriptions verified. No reflash was needed. COM3 remains user-owned.
Now asked user24V/3A ON, settle, serial `DTEST 60 12 2 0.5`, check OK then
physical USER arm at zero drive and reply. DO NOT START until reply and powered
preflight/profile check. This31second/12turns each way test changes targets
without reflashing, retaining60RPM/2.5A/1.9V. Use runtime60-12-001 label, verify
motion globals60/12/2/.5 andduration31 then hostCONFIG mode8,duration31.
User has not yet confirmed this setup/arming. Last confirmed EVM OFF at USB
recovery; ON was requested, so do not assume OFF for any new reset/flash.

## Installed serial runtime image, 2026-11-12

Fresh user EVM-OFF confirmation received; flashed interface0x10018/v3-serial.
Exact BIN readback PASS, gain sector7 unchanged, only image sectors0/1/2 used.
Boot snapshot PASS: selftest1, NV1, current PI1/2500, state0/reason0, outputs LOW,
CPU faults0. USART2 BRR54 (0x36), CR1=0x202c confirms921600 setting and RX IRQ.
BIN SHA256 `31941ed29af8dd90353ec2c4474833d1db19e393c559d95a5a1e2c44dba3e7ef`.
Matching20-slot viewer loaded, hidden plots corrected to visible; all20 actual
subscriptions verified. Acquisition started. COM3 remains with user's console.
EVM last confirmed OFF; no USER arm, motion START or motor-power ON requested.
User asked to set terminal9216008N1/no flow and send HELP then STATUS while OFF.
Await response to validate physical serial round trip before powered motion.
Next: disarmed DTEST60 10 2 .5, confirm response/profile,24V/3A ON unarmed,
reapply after power settles if reset, physical USER/preflight then bounded START.
Runtime profile hardware motion is still unverified; observer remains shadow.

## Serial candidate ready, not flashed (2026-11-12)

Interface0x10018 adds921600-baud ASCII console and runtime open-loop profiles;
see [command reference](BENCH_SERIAL_COMMANDS.md). `DTEST 60 10 2 0.5` reproduces
our completed27-second test; speed/turns/ramp/dwell can change while disarmed,
then physical USER and `START` use the existing arming and preflight gates.
STOP/Ctrl-C and all existing guards remain. Current PI1/2500,2.5 A/1.9 V and
shadow-only observer retained. UART error/overflow recovery, bounded parser,
real adapter gates, runtime triangular/trapezoidal completion, ASan/UBSan,
upstream23tests/42checks, affected ARM builds and compiled Hall/nFAULT/SPI/UART
checks PASS. BIN44820bytes remains below sector3; gain sector7 untouched by image.
Candidate archive: `outputs/checkpoints/hall-observer-shadow-24v-2026-11-12/v3-serial`.
Matching20-slot viewer prepared offline,60second window; not loaded against old image.
Installed firmware remains0x10017. Fresh physical EVM-OFF confirmation is needed
before flashing/resetting; user has NOT confirmed OFF after latest completed run.
COM3 remains with user. Serial hardware and runtime target bench tests pending.

The completed +/-60RPM run was normal (user confirmed),480 clean Hall/observer
events, no capture/source errors. Observer steady means60.095/-60.166RPM,
std0.458/0.591 versus legacy3.375/4.239RPM (~7x less variation).11 sampled
vector-voltage saturations; no active nFAULT stop. This is field-command
comparison, not independent shaft accuracy or measured bandwidth. Results:
`bench/current-tuning/hall-observer-steady60-20261112-001.{json,png,zip}` and
`...-steady.png`. Last supply state ON24V/3A, drive disarmed/outputs LOW.

# Hall tracking observer: implementation and verification

The first powered0x10016 comparison completed normally with49 clean events;
see `bench/current-tuning/hall-observer-openloop-2p5a-20261112-001.json`.
Observer peak excursions decreased, but apparent lag170 ms and command-RMS
6.42 RPM exceeded the legacy filter's160 ms/5.75 RPM. These are field-command
comparisons, not independent shaft accuracy. The user confirmed EVM OFF and
requested a faster, longer test. Installed0x10017 adds mode8 using shared
`trap_gen.c`:27 s, +/-60 RPM, ten turns each way with smooth ramps and about
8 s steady plateaus per direction. Add `--steady` to both host apply/run
commands for this profile; the six-second mode4 check remains available.
Exact flash readback, unchanged NV gain sector and safe boot passed after the
user's OFF confirmation. The27-second powered comparison is pending.

Interface `0x10016` is the first observer candidate on
`scott/feature/hall-velocity-estimator`. It is **shadow-only**: it logs a new
estimate alongside the existing raw/filtered speed, without selecting it for
the velocity PI or replacing the fast commutation-angle estimate. The installed
first bench image was `0x10016`, flashed after fresh EVM-OFF confirmation. Exact
readback, unchanged NV gain sector, disabled-output boot and all20 live viewer
subscriptions passed. Manual and powered observer verification are pending.

## Implementation

- `tracking_observer.c` is a sensor-independent two-state mechanical position /
  velocity predictor. Corrections use timestamped position boundaries; an
  unchanged sensor state supplies an allowed position interval. No repeated
  sector-center point measurement is injected. Variable-event-interval
  alpha-beta corrections, bounded velocity slew and aging operate outside the
  current interrupt. The bandwidth parameter is4 Hz, not measured motor bandwidth.
- `hall_tracking.c` converts signed, unwrapped Hall events into boundary and
  sector bounds. Nominal geometry uses24 transitions/mechanical revolution.
  Calibrated forward/reverse maps are supported and validated; the actual GEMS
  maps remain nominal, explicitly flagged uncalibrated. Immediate reversal
  across the same boundary does not imply15 degrees of rotor travel.
- `PositionEventQueue` preserves up to16 events for the foreground consumer;
  ISR publication is integer-only, single-producer/single-consumer with
  acquire/release atomics. Full queues do not overwrite unread events and latch
  the existing Hall-source fault. Polling the latest-value mailbox remains
  available for the legacy estimator and future encoder sources.
- The legacy estimator now consumes a cached REPRIME once. Both measurement
  and velocity profiles drain their event queues. A source fault invalidates
  the shadow estimate as well as retaining its existing motor-stop path.

The source qualifier, count-window implementation, current and velocity PI,
PWM/ADC, NV gain store, Recorder and D-axis trajectory remain the existing
modules. No AKM torque/inertia or800 Hz observer constants were imported.
Measured-Iq torque prediction is a later step after GEMS identification.

Current observer configuration:1 kHz foreground prediction,4 Hz tracking
parameter,1000 RPM range,150 rad/s^2 software velocity-slew bound,150 ms coast
time and500 ms velocity-valid age horizon. These are experimental estimator
settings, not identified physical limits. Confidence is a heuristic0..1 quality
indicator, not a calibrated probability. Small sub-sector oscillation may be
unresolved, and must not be reported as measured standstill.

## Software evidence

[Machine-readable results](bench/2026-11-12-hall-observer-host.json) and
[synthetic-motion plot](bench/current-tuning/hall-observer-host-20261112.png)
record six deterministic known-truth scenarios. Steady RMS excludes the initial
1.5 s; the reversal case excludes the transient for its steady metric and reports
the2.5..4 s transient separately.

- Ideal30 RPM: steady RMS0.0036 RPM; initial90% response308 ms.
- +/-100 us timestamp jitter at30 RPM: steady RMS0.0086 RPM.
- +30 to-30 RPM over500 ms: zero-crossing delay50 ms; transient RMS9.13 RPM.
- Synthetic unequal sector widths0.6..1.4 nominal: nominal-map RMS5.08 RPM,
  correctly calibrated-map RMS0.0034 RPM. These are not measured GEMS angles.
- Boundary dither with a true6 RPM peak remains unresolved with velocity-valid
  false, instead of manufacturing a complete-sector speed from recrossings.
- Normal1 ms published velocity increments are bounded; no-edge aging,
  duplicate events, timer/count/sequence wrap, ordered late events, missed-event
  faults, queue overflow and concurrent ordering are exercised.

Upstream23 tests/42 checks, current-tuning ASan/UBSan, affected ARM builds and
compiled capture/nFAULT/stale-control/SPI guard cases pass. Real MCU timing,
electrical current transients, actual Hall calibration and closed-loop bandwidth
remain bench work. No claim that1 kHz prediction is1 kHz measured bandwidth.

## Bench procedure

1. Confirm EVM motor power physically OFF before flashing or resetting. Flash
   the archived candidate, verify exact flash readback and unchanged NV sector7,
   then check boot/selftest/current gains1.0/2500 and disabled outputs.
2. Load the exact matching20-slot comparison view:

   ```powershell
   python tools/tuning/mcuviewer_project.py --observer24 --elf <archive>/repo-velocity-24v.elf
   ```

3. With motor power OFF and USER unarmed, record a slow hand turn forward and
   back. Compare raw, legacy filtered and observer speeds; inspect confidence,
   event counts, source errors and direction. Save with:

   ```powershell
   python tools/tuning/run_observer_verification.py capture <archive> manual-001
   ```

4. Reassemble/secure the unloaded motor. At fixed24 V/3 A supply input, leave
   USER unarmed after power settles. Apply the proven bounded6 s D-axis test:

   ```powershell
   python tools/tuning/run_observer_verification.py apply <archive> d-axis-001
   ```

5. Physically USER-arm at zero drive, verify preflight, then run:

   ```powershell
   python tools/tuning/run_observer_verification.py run <archive> d-axis-001
   ```

   This uses2.5 A,1.9 V, the saved1.0/2500 current PI and existing guards.
   Observer estimates do not steer this trajectory. USER hold stops early.
   The host verifies that all20 comparison/control/current variables are actually
   sampled; table-only cached data are not accepted.
6. Save the capture and disabled-output diagnostics. Commanded D-axis motion is
   a comparison reference, not independently measured shaft motion. Before
   enabling observer feedback, calibrate geometry and compare against an
   independent encoder where actual error/bandwidth is required. Preserve the
  1000 RPM range and current/fault/ADC/USER/stale/timing protections.
