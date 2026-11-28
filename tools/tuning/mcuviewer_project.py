"""Prepare MCUViewer FREE through its documented localhost MCP server.

Only creates/configures the GUI project. Never flashes, starts acquisition,
writes target RAM, or energizes the motor. Run with MCUViewer already open.
"""
import json
import argparse
from pathlib import Path
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
URL = "http://localhost:8765/mcp"
HEADERS = {"Accept": "application/json, text/event-stream", "Content-Type": "application/json"}
SERIAL = "066DFF514988525067173049"
SIGNALS = ["g_tune_reference", "g_tune_measured", "g_tune_cross_current",
           "g_tune_voltage", "g_tune_saturated"]
PARAMETERS = {
    "mode": (0, 3), "axis": (0, 1), "amplitude": (0, 6.25),
    "kp": (0, 10), "ki": (0, 10000), "f_start": (1, 800),
    "f_end": (1, 800), "duration": (0.1, 10), "voltage_limit": (0.001, 4),
}


def rpc(method, params=None):
    payload = {"jsonrpc": "2.0", "id": 1, "method": method, "params": params or {}}
    with urllib.request.urlopen(urllib.request.Request(
            URL, data=json.dumps(payload).encode(), headers=HEADERS), timeout=20) as response:
        if "Mcp-Session-Id" in response.headers:
            HEADERS["Mcp-Session-Id"] = response.headers["Mcp-Session-Id"]
        result = json.load(response)
    if "error" in result:
        raise RuntimeError(result["error"])
    return result.get("result", {})


def tool(tool_name, **arguments):
    result = rpc("tools/call", {"name": tool_name, "arguments": arguments})
    if result.get("isError"):
        raise RuntimeError(result)
    print(tool_name, json.dumps(result, ensure_ascii=True)[:1200])
    return result


def connect():
    HEADERS.pop("Mcp-Session-Id", None)
    rpc("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                       "clientInfo": {"name": "servo-tuning-setup", "version": "1"}})
    notification = {"jsonrpc": "2.0", "method": "notifications/initialized"}
    with urllib.request.urlopen(urllib.request.Request(
            URL, data=json.dumps(notification).encode(), headers=HEADERS), timeout=10):
        pass


def configure_hall_xy(path):
    # MCP can create XY plots but cannot assign their X variable. Use the
    # schema3 field written by MCUViewer's Plot Edit dialog, then reopen it.
    project = json.loads(path.read_text(encoding="utf-8"))
    plot = next(p for g in project["groups"] for p in g["plots"]
                if p["name"] == "Hall state vs commanded rotation")
    plot["x_axis"] = {"variable": "g_tune_command_mech_rev"}
    plot["series"] = [{"variable": "g_tune_hall_state"}]
    path.write_text(json.dumps(project, indent=2) + "\n", encoding="utf-8")


def main(nv=False, elf=None, motion=False, bench24=False, motion24=False, hall24=False, feedback24=False, velocity24=False, observer24=False):
    if observer24:
        velocity24=True
    if velocity24:
        feedback24 = True
    if feedback24:
        motion24 = True
    if hall24:
        motion24 = True
    if motion24:
        motion = bench24 = True
    if nv and motion:
        raise ValueError("select either --nv or --motion")
    if bench24 and (nv or motion) and not motion24:
        raise ValueError("the 24V bandwidth view uses all 20 slots for tone controls")
    connect()
    # This script intentionally starts from an empty project. Save other work first.
    tool("new_project")
    default_elf = ROOT / ("build-bringup-arm/repo-velocity-24v.elf" if velocity24 else
                          "build-bringup-arm/repo-hall-feedback-24v.elf" if feedback24 else
                          "build-bringup-arm/repo-current-motion-24v.elf" if motion24 else
                          "build-bringup-arm/repo-current-tuning-24v.elf" if bench24
                          else "build-bringup/repo-current-tuning.elf")
    tool("set_elf_path", path=str(elf or default_elf), relative=1)
    tool("set_elf_parser", parser="gdb")
    tool("set_debug_probe", type="stlink", serial_number=SERIAL,
         speed_khz=1000, mode="normal", keep_connection=0)
    tool("set_sampling", sample_frequency_hz=100,
         viewport_width_ms=43000 if motion else 2000)
    tool("set_recorder_enabled", enabled=1)
    # FREE has 20 live slots. The save view swaps the two chirp-frequency
    # requests for a save command and its read-only status.
    parameters = {name: limits for name, limits in PARAMETERS.items()
                  if not (nv or motion) or name not in ("f_start", "f_end")}
    if bench24:
        parameters.update(mode=(0, 3), amplitude=(0, 0.5), voltage_limit=(0.001, 2))
        if not motion:
            parameters.update(f_start=(1, 2000), f_end=(1, 2000))
    if motion:
        parameters.update(mode=(0, 4), amplitude=(0, 6), duration=(0, 41),
                          voltage_limit=(0.001, 4))
    if feedback24:
        # Saved current gains are fixed for commissioning, verified by the
        # host preflight and firmware NV gate. Free four slots for feedback.
        parameters.pop("kp");parameters.pop("ki")
        parameters.update(mode=(4, 4), axis=(0, 0), amplitude=(1, 2.5),
                          duration=(6, 6), voltage_limit=(0.001, 1.9))
    if velocity24:
        parameters = {} # Fixed mode/current/duration/voltage stay out of the live tuning controls.
    variables = [{"name": "g_tune_" + name, "type": "f32"} for name in parameters]
    if velocity24:
        variables += [{"name": "g_velocity_"+name,"type":"f32"} for name in ["target_rpm","kp","ki"]]
    variables += [{"name": "g_tune_" + name + "_seq", "type": "u32"}
                  for name in ["apply", "start", "stop"]]
    variables += [{"name": name, "type": "u32" if name.endswith("saturated") else "f32"}
                  for name in SIGNALS]
    variables += [{"name": "g_tune_" + name, "type": "u32"} for name in ["state", "reason", "result"]]
    if nv:
        variables += [{"name": "g_tune_nv_" + name, "type": "u32"}
                      for name in ["save_seq", "status"]]
    if velocity24:
        variables += [{"name": name,"type":"f32"} for name in ["g_feedback_command_rpm","g_feedback_rpm"]]
    elif feedback24:
        variables += [{"name": name, "type": "f32"} for name in
                      ["g_feedback_command_rpm", "g_feedback_raw_rpm", "g_feedback_rpm"]]
        variables += [{"name": "g_feedback_flags", "type": "u32"}]
    elif hall24:
        variables += [{"name": "g_tune_hall_state", "type": "u32"},
                      {"name": "g_tune_command_mech_rev", "type": "f32"}]
    elif motion:
        variables += [{"name": "g_tune_command_mech_rev", "type": "f32"},
                      {"name": "g_tune_half_moves", "type": "u32"}]
    if velocity24:
        variables=[{"name":"g_velocity_"+n,"type":"f32"} for n in ["target_rpm","kp","ki","step_seconds"]]
        variables += [{"name":"g_velocity_"+n,"type":"u32"} for n in ["step_enable","live_status","closed"]]
        variables += [{"name":"g_tune_"+n+"_seq","type":"u32"} for n in ["start","stop"]]
        variables += [{"name":n,"type":"u32" if n.endswith("saturated") else "f32"} for n in SIGNALS]
        variables += [{"name":"g_tune_"+n,"type":"u32"} for n in ["state","reason","result"]]
        variables += [{"name":"g_feedback_"+n,"type":"f32"} for n in ["command_rpm","rpm","raw_rpm"]]
        tool("set_sampling",sample_frequency_hz=100,viewport_width_ms=10000)
    if observer24:
        tool("set_sampling",sample_frequency_hz=100,viewport_width_ms=60000)
        parameters={"mode":(4,8),"axis":(0,0),"amplitude":(2.5,2.5),"duration":(3,60),"voltage_limit":(.001,1.9)}
        variables=[{"name":"g_tune_"+n,"type":"f32"} for n in parameters]
        variables += [{"name":"g_tune_"+n+"_seq","type":"u32"} for n in ["apply","start","stop"]]
        variables += [{"name":n,"type":"u32" if n.endswith("saturated") else "f32"} for n in SIGNALS]
        variables += [{"name":"g_tune_"+n,"type":"u32"} for n in ["state","reason"]]
        variables += [{"name":"g_feedback_"+n,"type":"f32"} for n in ["command_rpm","raw_rpm","rpm","observer_rpm","observer_confidence"]]
    assert len(variables) == 20 and len(SIGNALS) == 5
    tool("add_variable", variables=json.dumps(variables))
    for name, limits in parameters.items():
        tool("configure_variable", name="g_tune_" + name,
             write_limits_enabled=1, write_min=limits[0], write_max=limits[1])
    if velocity24 and not observer24:
        for name,limits in {"target_rpm":(-30,30),"kp":(0,1),"ki":(0,5),"step_seconds":(.25,10),"step_enable":(0,1)}.items():
            tool("configure_variable",name="g_velocity_"+name,write_limits_enabled=1,write_min=limits[0],write_max=limits[1])
        for name,labels in {
            "g_velocity_closed":[("Stopped",0),("Velocity PI",1)],
            "g_velocity_step_enable":[("Manual target",0),("Repeat -A / 0 / +A",1)],
            "g_velocity_live_status":[("Applied",0),("Invalid request: unchanged",1),("Reverse rejected",2),("Waiting for feedback",3),("Stopped",4)]}.items():
            tool("configure_variable",name=name,interpretation="custom_enum",enum_labels=json.dumps([{"label":label,"value":value} for label,value in labels]))
    tool("add_group", name="Live current and controls", type="sampling")
    tool("add_plot", group="Live current and controls", name="Current (A)")
    tool("add_variable_to_plot", group="Live current and controls", plot="Current (A)",
         variables=json.dumps(SIGNALS[:3]))
    if not hall24:
        tool("add_plot", group="Live current and controls", name="Voltage (V) and saturation")
        tool("add_variable_to_plot", group="Live current and controls", plot="Voltage (V) and saturation",
             variables=json.dumps(SIGNALS[3:]))
    if feedback24:
        tool("add_plot", group="Live current and controls", name="Commanded and Hall speed (RPM)")
        tool("add_variable_to_plot", group="Live current and controls",
             plot="Commanded and Hall speed (RPM)",
             variables=json.dumps(["g_feedback_command_rpm", "g_feedback_rpm", "g_feedback_observer_rpm"] if observer24 else
                                  ["g_feedback_command_rpm", "g_feedback_rpm"] if velocity24 else
                                  ["g_feedback_command_rpm", "g_feedback_raw_rpm", "g_feedback_rpm"]))
        if not velocity24:
            tool("add_plot", group="Live current and controls", name="Feedback validity flags")
            tool("add_variable_to_plot", group="Live current and controls",
                 plot="Feedback validity flags", variables=json.dumps(["g_feedback_flags"]))
        else:
            tool("add_plot",group="Live current and controls",name="Raw Hall speed (RPM)")
            tool("add_variable_to_plot",group="Live current and controls",plot="Raw Hall speed (RPM)",variables=json.dumps(["g_feedback_raw_rpm"]))
        if observer24:
            tool("add_plot",group="Live current and controls",name="Observer confidence (heuristic)")
            tool("add_variable_to_plot",group="Live current and controls",plot="Observer confidence (heuristic)",variables=json.dumps(["g_feedback_observer_confidence"]))
    elif hall24:
        tool("add_plot", group="Live current and controls", name="Hall state (U=4 V=2 W=1)")
        tool("add_variable_to_plot", group="Live current and controls",
             plot="Hall state (U=4 V=2 W=1)", variables=json.dumps(["g_tune_hall_state"]))
        tool("add_plot", group="Live current and controls", name="Commanded rotation (rev)")
        tool("add_variable_to_plot", group="Live current and controls",
             plot="Commanded rotation (rev)", variables=json.dumps(["g_tune_command_mech_rev"]))
        tool("add_plot", group="Live current and controls", name="Hall state vs commanded rotation", type="xy")
        tool("add_variable_to_plot", group="Live current and controls",
             plot="Hall state vs commanded rotation",
             variables=json.dumps(["g_tune_command_mech_rev", "g_tune_hall_state"]))
    elif motion:
        tool("add_plot", group="Live current and controls", name="Commanded motion (revolutions)")
        tool("add_variable_to_plot", group="Live current and controls",
             plot="Commanded motion (revolutions)",
             variables=json.dumps(["g_tune_command_mech_rev"]))
    tool("add_plot", group="Live current and controls", name="Parameters and commands", type="table")
    tool("add_variable_to_plot", group="Live current and controls", plot="Parameters and commands",
         variables=json.dumps([v["name"] for v in variables if v["name"] not in SIGNALS
                               or (hall24 and v["name"] in SIGNALS[3:])]))
    if velocity24:
        # MCUViewer does not sample table-only variables. Keep these subscribed
        # through a bar plot so displayed requests/status and host checks are LIVE.
        tool("add_plot",group="Live current and controls",name="Live controls and session state",type="bar")
        tool("add_variable_to_plot",group="Live current and controls",plot="Live controls and session state",
             variables=json.dumps([v["name"] for v in variables if (observer24 and v["name"].startswith("g_tune_") and v["name"] not in SIGNALS) or v["name"].startswith("g_velocity_") or
                 v["name"] in ["g_tune_start_seq","g_tune_stop_seq","g_tune_state","g_tune_reason","g_tune_result"]]))
    tool("add_group", name="20 kHz current step - five signals", type="recorder")
    tool("add_plot", group="20 kHz current step - five signals", name="Step response (A)")
    tool("add_variable_to_plot", group="20 kHz current step - five signals", plot="Step response (A)",
         variables=json.dumps(SIGNALS[:3]))
    tool("add_plot", group="20 kHz current step - five signals", name="Control voltage (V) and saturation")
    tool("add_variable_to_plot", group="20 kHz current step - five signals", plot="Control voltage (V) and saturation",
         variables=json.dumps(SIGNALS[3:]))
    tool("set_active_group", name="20 kHz current step - five signals")
    tool("set_recorder_downsampling", skipped_samples=0)
    tool("set_recorder_trigger", source_variable=SIGNALS[0], edge="rising", value=0.25,
         pre_trigger_samples=200, enabled=1)
    tool("set_recorder_mode", mode="normal")
    tool("refresh_variable_addresses")
    name = ("hall-observer-24v.mcuv" if observer24 else
            "velocity-loop-24v.mcuv" if velocity24 else
            "hall-feedback-24v.mcuv" if feedback24 else
            "current-loop-free-hall-24v.mcuv" if hall24 else
            "current-loop-free-motion-24v.mcuv" if motion24 else
            "current-loop-free-24v.mcuv" if bench24 else
            "current-loop-free-motion.mcuv" if motion else
            "current-loop-free-nv.mcuv" if nv else "current-loop-free.mcuv")
    tool("save_project_as", path=str(ROOT / "tools/tuning" / name))
    tool("list_groups")
    tool("get_recorder_settings")
    if motion:
        tool("set_active_group", name="Live current and controls")
        tool("save_project")
    if hall24:
        path = ROOT / "tools/tuning" / name
        configure_hall_xy(path)
        tool("open_project", path=str(path))
        tool("set_active_group", name="Live current and controls")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nv",action="store_true",
                        help="20-slot gain-save view; use only with the matching new image")
    parser.add_argument("--motion",action="store_true",
                        help="20-slot D-axis reciprocal view; use only with the matching motion image")
    parser.add_argument("--bench24",action="store_true",
                        help="20-slot 24V GEMS bandwidth view, fixed tones through 2kHz")
    parser.add_argument("--motion24",action="store_true",
                        help="24V D-axis motion with persisted1.0/2500 gains")
    parser.add_argument("--hall24",action="store_true",
                        help="24V motion: bounded1..5A, continuous5/6A, Hall vs commanded rotation (interface0x1000E, 8us OCP deglitch)")
    parser.add_argument("--feedback24",action="store_true",
                        help="Interface0x10010: bounded D-axis motion through2.5A, qualified Hall acquisition and modular measured-speed comparison")
    parser.add_argument("--velocity24",action="store_true",
                        help="Interface0x10018: continuous -30/0/+30 velocity waveform, zero initial gains,2.5A cap,1000RPM guard")
    parser.add_argument("--observer24",action="store_true",
                        help="Interface0x10018: shadow observer, bounded2.5A D-axis6s or27s +/-60RPM comparison,20 sampled variables")
    parser.add_argument("--elf",type=Path,
                        help="ELF matching the flashed image (default: build-bringup/repo-current-tuning.elf)")
    args=parser.parse_args()
    main(args.nv,args.elf.resolve() if args.elf else None,args.motion,args.bench24,args.motion24,args.hall24,args.feedback24,args.velocity24,args.observer24)
