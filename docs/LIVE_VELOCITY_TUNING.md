# Continuous velocity waveform tuning

The installed0x10016 image adds a shadow tracking observer and a separate
bounded D-axis comparison viewer; see `HALL_OBSERVER_VERIFICATION.md`.
It does not select the observer for torque feedback. Flash/readback/NV/boot
checks passed with EVM OFF; observer bench verification is pending.

Interface`0x10015` implements the requested manual tuning workflow. The
1000 RPM-limit update is flashed after fresh EVM-OFF confirmation. Exact flash
readback, unchanged NV gain sector and disabled-output boot checks passed.
The first reported powered trial at Kp0.2/Ki0 stopped on raw phase ADC current,
not the speed guard; the velocity tune remains unvalidated. See the handoff.

- Command repeats **−30 → 0 → +30 RPM**,3 seconds per level, continuously.
- Initial velocity **Kp=0, Ki=0**, with no D-axis startup or integrator preload.
- Edit`g_velocity_kp`/`g_velocity_ki` directly while watching commanded and
  measured RPM. No APPLY, stop or re-arm is needed for gain changes.
- USER hold or incrementing`g_tune_stop_seq` stops. There is no timed stop;
  closing/disconnecting MCUViewer alone does not stop the firmware.

The current PI remains the persisted1.0/2500 pair. Current-vector command is
limited to2.5 A, voltage1.9 V. Hardware current/ADC/nFAULT, raw1000 RPM,
invalid Hall, stale-control/IRQ guards remain. A prolonged high-effort stall
also stops. Protection stops still require a new physical USER arm.

The1000 RPM limit is a measured-speed/protection range; commanded steps remain
within +/-30 RPM. Both the Hall estimator and velocity stop use the same limit
from `repo_velocity_limits.h`. Moving-angle extrapolation supports this range;
the no-speed sector-hold slew remains bounded as before. Previous images used
a60 RPM velocity stop and a separate20 rad/s (~191 RPM) estimator range.

## Controls

`g_velocity_kp`:0..1 A/(rad/s). `g_velocity_ki`:0..5 A/rad. In this direct
tuning mode, P edits take effect immediately; Ki0 clears the integrator.
Returning both gains to0 therefore commands zero D/Q current even if prior
integral effort existed. No AKM friction feedforward is applied.

`g_velocity_target_rpm` is waveform amplitude (default30). With
`g_velocity_step_enable=1`, the command cycles−A,0,+A.
`g_velocity_step_seconds` adjusts each level's duration (.25..10 s; default3).
With step enable0, target becomes a direct signed command within±30 RPM.
Reversals and zero commands are supported in this profile.

The same plot overlays`g_feedback_command_rpm` and`g_feedback_rpm`.
Raw Hall speed and Q reference/measured current are also available. The
10-second scrolling view samples at100 Hz; Halls provide only12 transitions/s
at30 RPM, so measured speed is a staircase and is inferred as0 when no fresh
period is available. This is not encoder-quality standstill measurement.

The controls bar subscribes table variables for sampling: MCUViewer does not
sample table-only series. The host checks actual subscriptions before START
so cached state cannot be mistaken for a live armed state.

## Starting and recording

After matching-image flash and disabled-output checks:

```powershell
python tools/tuning/mcuviewer_project.py --velocity24 --elf <archived matching ELF>
python tools/tuning/live_velocity_session.py prepare <archive> <label> --kp 0 --ki 0
# After physical USER arming at zero drive:
python tools/tuning/live_velocity_session.py run <archive> <label>
```

The monitor runs until USER/STOP/protection ends the session, recording gain
requests and input/output. Expired MCP sessions reconnect without restarting
acquisition. It never flashes/resets/arms. Fresh EVM-OFF confirmation remains
required before any later flash/reset.

## Corrections included in this image

Fresh START resets only measurement history at verified zero drive; it does
not reset the MCU or clear a latched Hall fault. This prevents a long idle
timestamp from stopping a new session before motion. The overnight failure
is covered by the actual adapter host test.

Hall commutation angle uses the fast period signal independently of the
velocity filter. Phase error is corrected through angular rate, avoiding the
reproduced20-degree sector-boundary angle jump. This approach follows the
Hall extrapolation principle described in
[ST UM1052, section8.3.2](https://www.st.com/resource/en/user_manual/cd00298474-stm32f-pmsm-singledual-foc-sdk-v43-stmicroelectronics.pdf).
Reversal's first partial-sector interval re-primes velocity rather than being
treated as a complete15-degree mechanical period.

The live command/gain workflow and zero-effort initial waveform are tested.
Nonzero velocity gains are not yet a validated tune; earlier automatic
D-to-Q trials had Hall-derived speed spikes and protection stops. See the
handoff and archived captures for bench evidence and current live state.
