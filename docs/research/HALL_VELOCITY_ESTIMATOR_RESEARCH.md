# Hall velocity estimation for the GEMS servo bench

Research date: 2026-11-12. Scope: digital switching Halls, four pole pairs,
24 transitions/mechanical turn, initially +/-30 RPM, STM32F411/100 MHz,
20 kHz current loop and 1 kHz foreground estimator. This is a research and
implementation recommendation, not a validated motor tune or measured bandwidth.
Feature branch: `scott/feature/hall-velocity-estimator`, created from1df0c0a
with the checkpointed working changes retained. No firmware was changed or
flashed during this research.

Subsequent implementation: the0x10016 shadow candidate and synthetic verification
are documented in [HALL_OBSERVER_VERIFICATION.md](../HALL_OBSERVER_VERIFICATION.md).
That candidate remains separate from this literature review; no motor accuracy
or bandwidth has been established by its host tests.

## Recommendation

Use a **calibrated, event-corrected tracking observer**, with continuous prediction
and explicit treatment of Hall-sector uncertainty. Start with a small kinematic
observer and an independent signed-count/time-window reference. Add measured-Iq
mechanical prediction after identifying GEMS torque/inertia/friction parameters.
Retain the existing modular sensor mailbox, PI/PWM/ADC, raw diagnostics and
separate fast commutation-angle path. This recommendation is an engineering
synthesis of the sources below, not a claim that one paper is universally best.

The strongest relevant research direction is prediction at each controller tick
with correction on actual sensor events, rather than repeatedly differentiating
a coarse position or aggressively filtering a reciprocal interval. The original
dual-rate work explicitly handles control updates faster than measurement
corrections; Ni et al. apply that structure to binary-Hall PMSM control.
([Dual-rate observer, 2006](https://doi.org/10.1109/TMECH.2006.886194),
[Ni et al., 2019](https://eprints.ncl.ac.uk/265566))

## What resolution and bandwidth mean here

These numbers are calculations from this bench geometry, not literature claims:

| Mechanical speed | Qualified edge rate | Nominal inter-edge time |
|---|---:|---:|
| 3 RPM | 1.2 Hz | 833 ms |
| 30 RPM | 12 Hz | 83.3 ms |
| 300 RPM | 120 Hz | 8.33 ms |
| 1,000 RPM | 400 Hz | 2.50 ms |

Each edge spans 15 mechanical degrees at constant direction. A 1 kHz estimator
can output 1,000 predictions/s; at 30 RPM it still gets only approximately 12
boundary observations/s. Between edges, an unmodelled disturbance and unchanged
motion can produce the same Hall state. Thus a high observer update rate or pole
frequency is not proof of high independently measured disturbance bandwidth.

A single complete-sector period measures an average over its preceding 83.3 ms
at 30 RPM, corresponding to approximately 41.7 ms of averaging delay under
constant acceleration; holding that answer introduces further age. A six-sector
electrical-cycle average spans 0.5 s. Applying a 50 ms first-order low-pass at
regular time steps adds a nominal 3.18 Hz corner. These are delay/accuracy
tradeoffs, not a universal Nyquist limit for event-based, model-assisted control.
Do not promise a numerical achievable closed-loop bandwidth without an
independent encoder and a measured frequency response. Model-assisted observers
can respond faster between edges, but that response is contingent on the model.

## Approaches compared

| Approach | Useful property | Limitation for this bench | Implementation assessment |
|---|---|---|---|
| Reciprocal period (T) | Good steady low-speed timing resolution; few operations/event | Unequal sectors bias each sample; acceleration averages over the last sector; reversal recrossings are not a complete sector | Keep as a diagnostic/baseline, not the sole control estimate. [Period/MT analysis](https://sucra.repo.nii.ac.jp/record/9312/files/A1002433.pdf) |
| Fixed-window count (M), hybrid M/T, adaptive window | Signed net displacement can cancel forward/backward dither; combines count and precise elapsed time | Short windows contain 0 or 1 edge at 30 RPM; long windows suppress noise by adding delay | Reuse `count_window`; provide a reference estimate and speed-dependent corroboration. [Period/MT analysis](https://sucra.repo.nii.ac.jp/record/9312/files/A1002433.pdf) |
| Calibrated event extrapolation | Correct sector widths before dividing by time; smooth angle correction avoids discontinuities | Needs commissioning and explicit reversal/hysteresis geometry; remains event-rate limited | High-value prerequisite. TI uses separate forward/reverse tables. [TI guide](https://www.ti.com/lit/ug/slau948b/slau948b.pdf?ts=1794246229799) |
| PLL / alpha-beta(-gamma) kinematic tracking | Smooth fixed-rate theta/omega prediction, event innovations instead of raw period steps; small state | High gain follows quantization/bounce; low gain lags. A naive PLL treats a sector center as an exact continuous measurement | Best initial observer candidate; schedule event corrections using actual event interval and quantization-aware innovations. [Ni 2019](https://eprints.ncl.ac.uk/265566), [dual-rate 2006](https://doi.org/10.1109/TMECH.2006.886194) |
| Mechanical Luenberger / Kalman / disturbance observer | Uses measured torque current to predict acceleration before the next edge | Requires identified inertia, torque constant, friction and uncertainty; angle error contaminates measured Iq | Reuse the structure of existing `observer.c`, with GEMS parameters and event/interval corrections. Existing AKM gains are unsuitable. [Dual-rate 2006](https://doi.org/10.1109/TMECH.2006.886194) |
| Harmonic-decoupled / cascaded observers | Explicitly suppress Hall placement-induced harmonics | More tuning, states and model sensitivity; does not create new standstill observations | Consider if calibrated event tracking leaves repeatable sector-frequency ripple. [Zhao 2022](https://www.mdpi.com/1996-1073/15/16/5985) |
| Kalman-filtered speed plus adaptive PLL | Demonstrated noise/current-harmonic improvement in a specific PMSM experiment | Filtering a bad interval does not itself validate the interval; published experiments are far above our +/-30 RPM | Useful comparator, not evidence of solved zero-speed operation. [Li 2024](https://www.mdpi.com/2227-9717/12/10/2267) |
| Hall + back-EMF / sliding-mode observer | Adds independent electrical information at sufficient speed | Back-EMF vanishes toward zero; inverter voltage error and current noise become dominant | Later hybrid path after current/voltage characterization, not the first near-zero fix. [Microchip example](https://onlinedocs.microchip.com/oxy/GUID-3DD240F8-2288-4D4E-8E90-E85E08AF9890-en-US-2/GUID-4BC96244-89CA-4052-84E6-6AC71E919B76.html), [Brescia 2026](https://doi.org/10.1109/TTE.2026.3690987) |
| Hall + high-frequency injection (HFI) | Supplies additional rotor information near zero when detectable saliency exists | Requires detectable saliency, current-sensing quality, injection and extra tuning; adds electrical excitation | Research-grade route if high near-zero bandwidth is essential and the motor supports it. [De Donato 2016](https://www.iris.unict.it/handle/20.500.11769/74582), [2019](https://iris.uniroma1.it/handle/11573/1113792) |
| Higher-resolution encoder | Supplies additional position observations instead of relying on predictions | Requires hardware/interface integration | Reference sensor for truth and the most direct path if required low-speed bandwidth exceeds Hall/model robustness. Preserve source modularity. |

## Recent primary research, including 2026

Brescia et al., DOI10.1109/TTE.2026.3690987, was first published 6 May 2026,
with final version dated 23 September and print issue October 2026. The
author-uploaded final IEEE paper is available
[here](https://www.researchgate.net/publication/404581452_A_Self-Calibration_Procedure_and_Smooth_PositionSpeed_Extrapolation_for_PMSMs_Equipped_with_Misaligned_Hall-Effect_Switch_Sensors).
It combines bidirectional I-F calibration with smooth model-free extrapolation.
Its appendix derives speed-dependent delay. Comparisons include startup to500 RPM
and steady250/500/750 RPM, while calibration uses30/5/1 RPM stages. This does
**not** validate high-bandwidth +/-30 RPM reversal control on our motor.

Dang et al., *An SOGI-Based Cross-Coupled Filtering Method...*,
[DOI10.1109/TPEL.2025.3610135](https://doi.org/10.1109/TPEL.2025.3610135),
is a March 2026 publication. Publisher-deposited Crossref metadata verified the
title/date and IEEE article11164657; primary full text was blocked by IEEE's
browser verification. Treat it as an **unreviewed follow-up lead**. No performance
or standstill claims from aggregator summaries are used in this recommendation.

## Existing-code findings that matter more than choosing a fashionable filter

The current velocity profile uses a one-interval count/time window and a 50 ms
low-pass. The filter steps only when a new valid interval arrives; it is not a
continuously updated 1 kHz filter. Reversal/re-prime clears velocity/filter history,
and the next first sample directly primes the filter. Last velocity is held until
the 250 ms age limit, after which the manual controller substitutes zero. These
are source-code observations in `position_feedback.c`, `hall_feedback.c` and
`velocity_bench.c`; inspect them before attributing spikes solely to sensor
resolution.

`src/observer.c` already contains theta/omega/disturbance state prediction using
measured Iq and elapsed time. It currently assumes encoder scaling and AKM
mechanical parameters. Reuse its mathematical structure and time handling, not
its correction law unchanged against a repeated Hall-sector center, and not its
configured gains or torque/inertia constants. Its pole frequency is a design
parameter, not demonstrated Hall velocity bandwidth.

## Reproduced behavior of the existing estimator

The host probe compiled the actual `src/count_window.c` and
`src/position_feedback.c`, with the installed profile's24 counts/revolution,
one-interval window,50 ms low-pass and250 ms age limit. Known synthetic motion
is the reference here; this is not a motor test or a benchmark of the proposed
observer. Source/results are `outputs/research/hall-estimator-20261112/probe.c`
and `probe.json` (local ignored artifacts).

| Constant true30 RPM scenario | Raw estimate range, RPM | Filtered estimate range, RPM |
|---|---:|---:|
| Equal sectors, ideal timing | 30.0001 | 30.0001 |
| Equal sectors, alternating +/-100 us period error | 29.9642..30.0362 | 29.9838..30.0165 |
| Synthetic sector widths0.6..1.4 times nominal, average correct over a cycle | 21.4287..50.0010 | 25.2994..40.3159 |

Ranges omit the first12 intervals of120. Uneven widths are an intentionally
synthetic stress case, not measured GEMS geometry. Small timestamp error and
ideal coarse quantization alone do not explain the observed +/-600 RPM trends;
valid-state chatter, reversal geometry, actual motion and commutation accuracy
still require synchronized evidence.

Additional actual-code observations:

- 100 one-millisecond polls without a new edge execute zero additional low-pass
  steps. The last30 RPM answer remains at249 ms age and becomes zero/invalid
  at251 ms.
- One cached reversal/re-prime event polled50 times resets the filter50 times.
  The first subsequent full reverse interval becomes -30 RPM in both raw and
  filtered outputs immediately. Corrections and resets need fresh-event identity.
- The source mailbox exposes only the latest sample. Multiple qualified edges
  before a foreground poll can lose individual timing/direction information;
  that matters to an observer even when the net count is retained. This is a
  design limitation, not a proven explanation of the bench fault.

Reproduce from the repository root under Linux/WSL:

```sh
gcc -std=c11 -O2 -IInclude src/count_window.c src/position_feedback.c \
  outputs/research/hall-estimator-20261112/probe.c -lm -o /tmp/hall-estimator-probe
/tmp/hall-estimator-probe
```

The newer [TI AM13E230X SDK26.01 Hall calibration guide](https://software-dl.ti.com/mcu-sdk/esd/AM13E2X-SDK/26_01_00_03/exports/docs/docs/am13e230x/user_guide/chapters/solutions/am13e230x/motor_control/hall_sensor_calibration.html)
also explicitly calibrates direction-specific state-entry boundaries and checks
adjacent angle spacing. A state is an interval, while its entry boundary depends
on direction; a shared geometry map can represent both if the observation logic
handles the correct boundaries. Do not infer that every single-table design
necessarily has a60-degree error. Our provisional center/offset convention and
its absolute relation to phase wiring still need calibration and verification.

## Proposed incremental architecture

This is an engineering design proposal to benchmark, not a direct reproduction
of one source algorithm:

1. **Preserve acquisition:** retain qualified event timestamps, signed direction,
   boundary identity, validity and overrun information. Avoid silently compressing
   multiple events into an indistinguishable latest-count sample if observer
   corrections require the individual boundaries. Fast interrupts publish bounded
   integer data; estimation stays outside the current IRQ.
2. **Calibrate geometry:** store monotonic six-boundary electrical maps, direction
   and hysteresis uncertainty. Convert only completed same-direction traversals
   into calibrated angular distance. On an immediate reversal, recrossing the
   same physical boundary does not justify assigning an entire 15-degree travel.
3. **Predict continuously:** advance theta/omega at 1 kHz using real dt. Initially
   use bounded constant-velocity/acceleration prediction. Later use measured
   current with `omega_dot=(Kt*Iq-B*omega-Tload)/J`, with model uncertainty.
4. **Correct on information:** at an edge, correct toward its calibrated boundary
   and timestamp. Between edges, use the current Hall sector as an interval
   constraint: no innovation merely because predicted angle differs from the
   sector center while it remains inside the allowed sector. Handle hysteresis
   and direction changes explicitly; do not repeatedly inject stale samples as
   independent new measurements.
5. **Age gracefully:** no edge is information that the rotor has not crossed a
   boundary, not an exact zero-speed measurement. Reduce confidence or constrain
   prediction as time passes. Distinguish stationary, direction-uncertain,
   coasting/stopping and invalid source states; retain separate protection age.
6. **Expose three outputs:** raw event speed for diagnosis, observer velocity for
   speed PI, and smooth fast electrical angle for dq transforms. Their timestamps,
   age, innovation, confidence and limiting flags must be visible together.

Avoid using the commanded speed as the observer's measurement. It can be a known
reference for test scheduling; a zero tracking error constructed from the command
would conceal poor sensing. Likewise, a current command is not measured torque
when the current loop saturates or angle is wrong.

## Validation and selection gates

Compare baseline reciprocal period, signed-window reference, kinematic tracker
and torque-assisted tracker on the **same** data. Generate exact position/velocity
truth, convert it to nonuniform/hysteretic Hall boundaries, then add timestamp
jitter, adjacent-boundary dither and missed events. Test both signs, ramps,
load-like acceleration steps, stop/reverse within a sector, prolonged no-edge
periods and timer wrap. Report bias/RMS/peak error, sign errors, settling, delay,
innovation bursts and false-protection events, not just a smooth-looking plot.

Replay existing captures for consistency and known failure patterns. Their
100 Hz Hall-derived speed curves cannot establish the true speed error. For
bench bandwidth measurement, temporarily attach an independent encoder or
tachometer with sufficient resolution and synchronized timestamps. Identify a
small-signal transfer around each operating speed, with current saturation and
speed reversals treated separately. Measure CPU worst-case time on F411 before
assigning work to the 20 kHz IRQ. Keep the 1000 RPM range and existing current,
ADC, fault, USER and timing guards during this research.

## Primary-source register

All sources accessed 2026-11-12. Abstract-only evidence is explicitly marked;
paper results are specific to their experimental motors and operating points.

| Source / publication date | What was verified and why it matters |
|---|---|
| [*Precise Speed Estimation From a Low-Resolution Encoder by Dual-Sampling-Rate Observer*, IEEE/ASME TMECH, Dec 2006](https://doi.org/10.1109/TMECH.2006.886194) | Publisher abstract: predict every DSP control period, correct when a measurement arrives; design for long error-correction intervals. Full text not reviewed. |
| [*Technical Issues on Velocity Measurement*, EPE-PEMC 2006, institutional paper](https://sucra.repo.nii.ac.jp/record/9312/files/A1002433.pdf) | Original paper's indexed text defines M/T/MT tradeoffs. Direct PDF later rate-limited; no numeric performance results relied upon. |
| [Ni et al., *A New Position and Speed Estimation Scheme...*, IEEE TIA55(4), 3747-3758, July 2019](https://eprints.ncl.ac.uk/265566) | Author institutional abstract: polynomial/least-squares position reconstruction plus dual-rate speed observer using binary Halls. DOI10.1109/TIA.2019.2904934. [Institutional manuscript](https://nottingham-repository.worktribe.com/file/2286148/1/A%20New%20Position%20And%20Speed%20Estimation%20Scheme%20For%20Position%20Control%20Of%20PMSM%20Drives%20Using%20Low-Resolution%20Position%20Sensors) identified; this note's claims use the author abstract. |
| [Zhao et al., *Observer Based Improved Position Estimation...*, Energies15(16), 5985, 18 Aug 2022](https://www.mdpi.com/1996-1073/15/16/5985) | Original full paper: dual Luenberger structure suppresses placement-related low-order harmonics. This is a harmonic-compensation option, not proof of our near-zero performance. |
| [Li et al., *An Improved Rotor Position and Speed Estimation Method...*, Processes12(10), 2267, 17 Oct 2024](https://www.mdpi.com/2227-9717/12/10/2267) | Original full paper: Kalman speed processing plus speed-adaptive PLL, demonstrated at hundreds/thousands of RPM. Published improvement percentages cannot be transferred to our bench. |
| [TI, MSPM0 Sensored FOC SLAU948B, revised March2025, sections6.2.1-6.2.2](https://www.ti.com/lit/ug/slau948b/slau948b.pdf?ts=1794246229799) | Manufacturer guide: Hall transition calibration, separate forward/reverse angle tables and deliberate initial-cycle startup handling. |
| [Microchip AN4064, *Sensored Hall Effect Sensor-Based FOC...*, 2021](https://www.microchip.com/content/dam/mchp/documents/MCU16/ApplicationNotes/ApplicationNotes/Sensored-Hall-Effect-Sensor-Based-Field-Oriented-Control-of-Three-Phase-BLDC-Motor-Using-dsPIC33CK-DS00004064.pdf) | Manufacturer note: timer-period speed and high-resolution angle interpolation from discrete sector positions. Useful baseline implementation. |
| [Microchip Harmony3 SAME54 Hall FOC example, undated live documentation](https://onlinedocs.microchip.com/oxy/GUID-3DD240F8-2288-4D4E-8E90-E85E08AF9890-en-US-2/GUID-4BC96244-89CA-4052-84E6-6AC71E919B76.html) | Manufacturer implementation: event-triggered Hall timestamp capture with ADC-IRQ FOC and separate current protection. Despite the page title, this page alone does not establish a sensorless hybrid handoff's low-speed performance. |
| [De Donato et al., *Low-cost, high-resolution, fault-robust position and speed estimation...*, IEEE TPEL34(1), 550-564, Jan2019](https://iris.uniroma1.it/handle/11573/1113792) | Author institutional abstract: merges HFI position error with quantization-harmonic-decoupling Hall vector tracking; experiments on a3.7kW drive. Independent saliency information addresses low-speed limitations. |
| [Brescia et al., *A Self-Calibration Procedure and Smooth Position/Speed Extrapolation...*, IEEE TTE12(5), 7492-7505, Oct2026](https://doi.org/10.1109/TTE.2026.3690987) | Original final paper read through author-uploaded full text linked above. Publisher date verified against deposited metadata; useful calibration/smoothing and explicit event-delay analysis. |
