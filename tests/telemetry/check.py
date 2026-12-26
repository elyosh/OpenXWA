"""Run with python3 tests/telemetry/check.py on macOS or Linux."""
import json
import os
from pathlib import Path
import shlex
import socket
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def check_render_calls():
    source = (ROOT / "src/xwa_runtime/runtime/flight_task.c").read_text()
    render = source.split("static void XwaFlightTask_RenderFrameAndAudio(", 1)[1].split(
        "static void XwaFlightTask_EnterHangarReady(", 1
    )[0]
    assert render.count("XwaTelemetry_Tick();") == 1
    assert render.index("FlightSync_ApplyRemotePlayerRenderSmoothing();") < render.index("XwaTelemetry_Tick();")
    hangar = source.split("static void XwaFlightTask_RunHangarReadyFrame(", 1)[1].split(
        "static void XwaFlightTask_RequestInstanceCleanup(", 1
    )[0]
    assert hangar.count("XwaTelemetry_TickHangar();") == 1
    assert hangar.index("Hangar_RenderReadyScreen();") < hangar.index("XwaTelemetry_TickHangar();")
    assert source.count("XwaTelemetry_Tick();") == 1
    assert source.count("XwaTelemetry_TickHangar();") == 2


def run(executable, args):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
        receiver.bind(("127.0.0.1", 20777))
        receiver.settimeout(0.1)
        process = subprocess.run([executable, *args], check=True, capture_output=True, text=True)
        assert process.stderr.count("Telemetry warning: UDP send failed") == 3, process.stderr
        packets = []
        while True:
            try:
                packets.append(receiver.recv(65535).decode())
            except TimeoutError:
                return packets


def check_json(packets, continuous):
    data = [json.loads(packet) for packet in packets]
    assert data[0]["XWA.player.shipname"] == 'Rogue "One"'
    assert data[0]["XWA.target.name"] == "Target"
    assert data[0]["XWA.player.laserfired"] == "0"
    assert data[0]["XWA.player.warheadfired"] == "0"
    assert data[1 if not continuous else 2]["XWA.player.laserfired"] == "1"
    assert any(p.get("XWA.target.hull") == "70" for p in data)
    cleared = [p for p in data if p.get("XWA.target.IFF") == "-1"]
    assert len(cleared) == 1
    for key in ("name", "cargo"):
        assert cleared[0]["XWA.target." + key] == ""
    for key in ("shields", "hull", "sys", "dist"):
        assert cleared[0]["XWA.target." + key] == "-1"
    assert any(p.get("XWA.target.name") == "Target" for p in data[data.index(cleared[0]) + 1:])
    hangar = [p for p in data if p == {"XWA.status.hangar": "1"}]
    assert len(hangar) == (2 if continuous else 1)
    assert data[-1]["XWA.player.laserfired"] == "0"
    assert data[-1]["XWA.player.warheadfired"] == "0"
    if not continuous:
        assert sum(p.get("XWA.target.name") == "" for p in data) == 1


def main():
    check_render_calls()
    with tempfile.TemporaryDirectory() as temporary:
        executable = str(Path(temporary) / "telemetry-harness")
        command = shlex.split(os.environ.get("CC", "cc")) + [
            "-std=c11", "-DXWA_MODERN", "-Wall", "-Wextra", "-Werror",
            "-I", str(ROOT / "src"), "-I", str(ROOT / "aeron/include"),
            "-I", str(ROOT / "aeron/third_party/cjson"),
            str(ROOT / "tests/telemetry/harness.c"),
            str(ROOT / "aeron/third_party/cjson/cJSON.c"), "-o", executable,
        ]
        subprocess.run(command, check=True)
        check_json(run(executable, []), False)
        check_json(run(executable, ["continuous"]), True)
        simple = run(executable, ["continuous", "simple"])
        assert any("target|IFF:-1" in p for p in simple)
        assert any(p.strip() == "status|hangar:1" for p in simple)
    print("Telemetry checks passed")


if __name__ == "__main__":
    main()
