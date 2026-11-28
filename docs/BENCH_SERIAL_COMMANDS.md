# Runtime open-loop profiles

Installed interface `0x10018`, `repo-velocity-24v.elf`, adds a text console on
USART2 PA2/PA3 / ST-LINK VCP. Set your existing COM3 terminal to **921600 baud,
8 data bits, no parity, 1 stop bit, no flow control**. Other bench images retain
their previous baud settings. BRR54 at50 MHz produces925926 baud (+0.47%).
COM3 remains with your terminal; no host script opens it.

With the drive **disarmed**, enter:

```text
DTEST 60 10 2 0.5
STATUS
```

Arguments are positive speed magnitude in mechanical RPM, turns **each way**,
time to ramp from zero to that speed in seconds, and reversal dwell in seconds.
The example reproduces the completed27-second +/-60 RPM test. `DTEST 90 4 1 0.2`
selects a shorter, faster comparison. Short travel uses the existing generator's
triangular profile and may never reach the requested speed ceiling.

After `OK result=0`, physically press/release USER to arm at zero drive, check
the normal preflight, then enter `START`. No serial command arms the driver.
Each profile runs once out and back and stops automatically. `STOP` or Ctrl-C
stops an armed session; USER hold-to-stop remains available. After Ctrl-C, press
Enter before the next command. A disconnected terminal does not stop motion;
the validated profile duration and existing firmware guards remain in force.

`HELP` lists commands. Commands are case insensitive and require Enter. Decimal
numbers are accepted; signs, exponents, NaN, extra arguments and overlong lines
are rejected. Profile changes are accepted only while disarmed and inactive.
After a UART error/overflow, send a newline then resend the whole command.

`STATUS` reports state (0disarmed,1armed idle,3running), stop reason, last result,
mode, duration and the **applied** profile. RPM/turns fields use milli-units;
ramp/dwell/duration use milliseconds. `OK` acknowledges the adapter request;
check state/reason or the terminal's ARMED/STOP report for actual drive state.
Result1 means invalid configuration,2 means busy/armed edit,3 means start gate
rejected (physical arming, configuration, saved gains or another guard).

Bounds are1..120 RPM,0.25..20 turns,0.5..10 seconds ramp,0..5 seconds dwell,
with total duration <=60 seconds. Total includes1second alignment, both legs,
reversal dwell and1.5seconds final margin. Targets are RAM-only and reset to
defaults at reboot. The existing current PI1.0/2500,2.5 A D-current command,
1.9 V vector ceiling, USER arming, current/ADC/nFAULT/timing protection remain.
Saved current gains are required; this interface does not write their journal.
The shadow observer remains observation-only. Current and velocity gain editing
in MCUViewer retains its existing behavior.

RX uses the existing binary frontend's interrupt/ring approach. The ISR only
copies bytes; foreground parsing is limited to32bytes/one command per poll,
and reply transmission is nonblocking. Ctrl-C bypasses the ordinary queue and
reply backlog. UART errors/overflows discard partial commands, rather than
executing suffixes. This is a manual bench console, without CRC/retransmission.

Software verification covers parser/framing/overflow, ARM ISR isolation, runtime
trapezoidal and triangular profiles, physical-arm/NV/stop gates and all existing
regressions. **Serial hardware and new runtime profiles require bench verification
after flashing**; the previously installed0x10017 has no text-command RX path.


Bench verification on2026-11-12: user confirmed HELP/STATUS at921600, then
`DTEST 60 12 2 0.5` selected a31second profile without reflashing. Armed
preflight verified those RAM fields; the host started it through the shared
START gate. Two legs/576 Hall events completed normally, zero capture errors,
outputs confirmed LOW, and user reported normal motion. Current mean2.500A,
peak2.619A. New speed/ramp settings beyond this measured profile remain
software validated only. User can issue START from the terminal through the
same tested adapter; this run used the viewer START to coordinate recording.


Routine tuning may keep the24V supply ON. Power-off is required before MCU
flashing/resetting, not between these runtime parameter changes. With the drive
disarmed, issue DTEST, physically USER-arm and START; after bounded completion,
repeat. No power cycle or flash is needed. The earlier USB reconnection was a
one-time ST-LINK recovery, not part of this tuning sequence.
