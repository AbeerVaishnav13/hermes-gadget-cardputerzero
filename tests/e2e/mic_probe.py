"""Microphone level probe on a CardputerZero: a spoken sentence (a WAV) is played
through the device's own speaker while the app records it (SPACE held, keys on the
device's keyboard node); the recording the app uploads to the hub is measured
(speech RMS, peak, clipped samples) and, with --asr, transcribed by a local
speech recogniser.

    python tests/e2e/mic_probe.py --target ssh:USER@DEVICE --listen ADDR --port 18765 \\
        --remote-sock /home/USER/.local/state/hermes-gadget/control.sock \\
        --remote-dir /home/USER/hgcz-test --speech build/tts/question.wav --label before
"""

from __future__ import annotations

import argparse
import asyncio
import io
import json
import math
import struct
import subprocess
import sys
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import e2e  # noqa: E402
from hermes_gadget_plugin.hub import DeviceHub  # noqa: E402
from hermes_gadget_plugin.store import DeviceStore  # noqa: E402


def measure(wav_bytes: bytes) -> dict:
    with wave.open(io.BytesIO(wav_bytes)) as w:
        rate, n = w.getframerate(), w.getnframes()
        x = struct.unpack(f"<{n}h", w.readframes(n))
    block = rate // 50  # 20 ms
    levels = []
    for i in range(0, len(x) - block, block):
        seg = x[i:i + block]
        levels.append(math.sqrt(sum(v * v for v in seg) / block))
    floor = sorted(levels)[len(levels) // 10] if levels else 1
    speech = [v for v in levels if v > floor * 3.16]  # 10 dB over the quietest tenth
    def dbfs(v):
        return 20 * math.log10(max(v, 1e-9) / 32768)
    rms_speech = math.sqrt(sum(v * v for v in speech) / len(speech)) if speech else 0
    peak = max((abs(v) for v in x), default=0)
    clipped = sum(1 for v in x if abs(v) >= 32700)
    return {"seconds": round(n / rate, 2), "speech_rms_dbfs": round(dbfs(rms_speech), 1),
            "noise_floor_dbfs": round(dbfs(floor), 1), "peak_dbfs": round(dbfs(peak), 1),
            "clipped_samples": clipped, "clipped_pct": round(100 * clipped / max(1, len(x)), 3),
            "speech_blocks": len(speech)}


async def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--target", required=True)
    ap.add_argument("--listen", required=True)
    ap.add_argument("--port", type=int, default=18765)
    ap.add_argument("--remote-sock", required=True)
    ap.add_argument("--remote-dir", required=True)
    ap.add_argument("--speech", required=True)
    ap.add_argument("--label", required=True)
    ap.add_argument("--work", default="build/mic-probe")
    ap.add_argument("--asr", default="", help="python of a venv with faster-whisper, to transcribe")
    ap.add_argument("--direct", default="", help="start this binary over SSH with its own --config and "
                    "--state-dir under --remote-dir (not through the launcher); SPACE through the control socket")
    a = ap.parse_args()
    work = Path(a.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    brain = e2e.Recorder()
    hub = DeviceHub(DeviceStore(work / f"hub-{a.label}"), brain, host=a.listen, port=a.port, path="/gadget")
    brain.hub = hub
    await hub.start()
    dest = a.target.split(":", 1)[1]
    if a.direct:
        cfg = f"{a.remote_dir}/probe-config.json"
        state = f"{a.remote_dir}/probe-state"
        url = f"ws://{a.listen}:{a.port}/gadget"
        start = (f"mkdir -p {state} && printf '%s' '{{\"server\": \"{url}\", \"name\": \"Mic probe\", "
                 f"\"keyboard\": \"none\"}}' > {cfg} && (setsid {a.direct} --config {cfg} --state-dir {state} "
                 f"> {a.remote_dir}/probe-{a.label}.log 2>&1 < /dev/null &)")
        t = e2e.SshTarget(dest, f"{state}/control.sock", a.remote_dir + "/shots", start_cmd=start, stop_cmd="",
                          binary=a.direct)
    else:
        t = e2e.SshTarget(dest, a.remote_sock, a.remote_dir + "/shots", start_cmd="launcher",
                          stop_cmd=f"python3 {a.remote_dir}/inject-keys.py ESC:3600")
    run = e2e.Run(t, hub, brain, work)
    try:
        subprocess.run(["scp", "-q", "-o", "BatchMode=yes", a.speech, f"{dest}:{a.remote_dir}/speech.wav"], check=True)
        await asyncio.to_thread(t.start)
        await run.wait_screen("pairing", "ready", timeout=30)
        if run.screen() == "pairing":
            await b_approve(brain, run)
        await run.wait_screen("ready", timeout=15)
        await asyncio.sleep(1)
        with wave.open(a.speech) as w:
            seconds = w.getnframes() / w.getframerate()
        hold_ms = int((seconds + 1.6) * 1000)
        if a.direct:  # SPACE through the control socket: nothing reaches the launcher
            await asyncio.to_thread(t.ctl, "key SPACE press")
            await asyncio.to_thread(t.ssh, f"sleep 0.8; paplay {a.remote_dir}/speech.wav; sleep 1.0", 60)
            await asyncio.to_thread(t.ctl, "key SPACE release")
        else:
            await asyncio.to_thread(t.ssh, f"(python3 {a.remote_dir}/inject-keys.py SPACE:{hold_ms} &) ; sleep 0.8; "
                                           f"paplay {a.remote_dir}/speech.wav; sleep 1.2", 60)
        await run.until(lambda: brain.utterance_wavs, timeout=20, what="the upload")
        wav = brain.utterance_wavs[-1]
        out = work / f"upload-{a.label}.wav"
        out.write_bytes(wav)
        result = {"label": a.label, **measure(wav)}
        if a.asr:
            r = subprocess.run([a.asr, "-I", str(Path(__file__).resolve().parents[2] / "build/asr.py"), str(out)],
                               capture_output=True, text=True, timeout=600)
            result["transcript"] = r.stdout.strip().split("-> ", 1)[-1]
        print(json.dumps(result))
        (work / f"result-{a.label}.json").write_text(json.dumps(result, indent=2))
    finally:
        await asyncio.to_thread(t.stop)
        await hub.stop()
    return 0


async def b_approve(brain, run):
    code = run.status().get("pairing_code", "")
    await brain.approve(code)


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
