"""Store screenshots from a real CardputerZero, taken with the device's own
screenshot key (Fn+J, PrintScreen), of a neutral demo conversation.

The hub is the SDK's (as in e2e.py) with a demo brain: a fixed example pairing
code, canned answers, silent reply audio (the speaking screen without noise in
the room). Each picture is the PNG the app writes on Fn+J; it is compared with
the panel's own memory read back right after, so it is what the panel showed.

    python tests/e2e/store_shots.py --target ssh:USER@DEVICE --listen ADDR --port 18765 \\
        --remote-sock /home/USER/.local/state/hermes-gadget/control.sock \\
        --shot-dir /home/USER/hgcz-test/screenshots --out store-submission/screenshots
"""

from __future__ import annotations

import argparse
import asyncio
import io
import shlex
import shutil
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import e2e  # noqa: E402
from hermes_gadget_plugin.hub import DeviceHub  # noqa: E402
from hermes_gadget_plugin.store import DeviceStore  # noqa: E402

DEMO_CODE = "ABCD2345"  # the example code of the SDK's protocol document
ANSWER = ("Tomorrow in Lisbon: sunny, 19 C, a light breeze from the west. "
          "A good day for the walk you planned.")


class DemoBrain(e2e.Recorder):
    async def on_ready(self, session):
        if session.paired:
            return
        self.codes[DEMO_CODE] = session.device_id
        await session.send_pairing(DEMO_CODE, f"hermes gadget pair {DEMO_CODE}")

    async def _answer(self, session, heard: str | None):
        turn = f"t{len(self.texts) + len(self.utterances)}"
        await session.turn_start(turn)
        if heard:
            await session.send_transcript(heard)
        await session.send_status("Checking the forecast")
        await asyncio.sleep(7.0)  # time for the thinking screenshot over SSH
        words = ANSWER.split(" ")
        for i in range(1, len(words) + 1):
            await session.send_delta(" ".join(words[:i]), turn=turn)
            await asyncio.sleep(0.05)
        out = await session.play_pcm(bytes(2 * 24000 * 6), 24000, turn=turn)  # 6 s of silence: speaking
        await session.send_reply(ANSWER, turn=turn)
        await out.wait_played()
        await session.turn_end(turn)

    async def on_text(self, session, msg_id, text):
        self.texts.append(text)
        session.spawn(self._answer(session, None))

    async def on_utterance(self, session, msg_id, wav, seconds):
        self.utterances.append(seconds)  # the recording itself is not kept
        session.spawn(self._answer(session, "What's the weather like tomorrow in Lisbon?"))


async def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--target", required=True)
    ap.add_argument("--listen", required=True)
    ap.add_argument("--port", type=int, default=18765)
    ap.add_argument("--remote-sock", required=True)
    ap.add_argument("--shot-dir", required=True, help="the app's screenshot_dir on the device")
    ap.add_argument("--out", required=True)
    ap.add_argument("--work", default="build/store-shots")
    a = ap.parse_args()
    work = Path(a.work).resolve()
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    brain = DemoBrain()
    hub = DeviceHub(DeviceStore(work / "hub-state"), brain, host=a.listen, port=a.port, path="/gadget")
    brain.hub = hub
    await hub.start()
    dest = a.target.split(":", 1)[1]
    t = e2e.SshTarget(dest, a.remote_sock, a.shot_dir, start_cmd="launcher",
                      stop_cmd=f"python3 {a.shot_dir}/../inject-keys.py ESC:3600")
    run = e2e.Run(t, hub, brain, out)
    results = []

    async def printscreen(name: str):
        """Fn+J on the device; the app writes the PNG; check it against the panel."""
        before = set(t.ssh(f"ls {shlex.quote(a.shot_dir)}").split())
        await asyncio.to_thread(t.inject, "SYSRQ:60")
        new = []
        for _ in range(20):
            new = sorted(set(t.ssh(f"ls {shlex.quote(a.shot_dir)}").split()) - before)
            if new:
                break
            await asyncio.sleep(0.25)
        assert new, f"{name}: no screenshot file appeared"
        local = out / f"{name}.png"
        t.fetch(f"{a.shot_dir}/{new[-1]}", local)
        t.ctl(f"panelshot {a.shot_dir}/../shots/panel-check.png")
        t.fetch(f"{a.shot_dir}/../shots/panel-check.png", work / "panel-check.png")
        shot = Image.open(local).convert("RGB")
        panel = Image.open(work / "panel-check.png").convert("RGB")
        differ = sum(1 for p, q in zip(shot.getdata(), panel.getdata()) if p != q)
        results.append((name, shot.size, differ))
        print(f"{name}: {shot.size[0]}x{shot.size[1]}, {differ} pixels differ from the panel read-back")

    try:
        await asyncio.to_thread(t.start)
        await run.wait_screen("pairing", timeout=30)
        await asyncio.sleep(0.8)
        await printscreen("screenshot-0")                       # pairing (example code)
        assert await brain.approve(DEMO_CODE)
        await run.wait_screen("ready", timeout=15)
        await asyncio.sleep(1.0)
        await printscreen("screenshot-1")                       # ready
        # Voice: hold Space, take the listening picture while it is held.
        hold = asyncio.create_task(asyncio.to_thread(t.inject, "SPACE:7000"))
        await run.wait_screen("listening", timeout=5)
        await asyncio.sleep(0.5)
        await printscreen("screenshot-2")                       # listening
        assert run.screen() == "listening", "the Space hold ended before the listening picture"
        await hold
        await run.wait_screen("thinking", timeout=10)
        await asyncio.sleep(0.3)
        await printscreen("screenshot-3")                       # thinking, with the transcript
        assert run.screen() == "thinking", "the answer came before the thinking picture"
        await run.wait_screen("responding", timeout=15)
        await asyncio.sleep(1.5)
        await printscreen("screenshot-4")                       # speaking
        await run.wait_screen("ready", timeout=20)
        await asyncio.sleep(0.5)
        await printscreen("reply")                              # the answer as text
        s = run.session()
        await s.show_card("Packing list", "For the trip on Saturday", ttl_s=0,
                          items=["Passport", "Charger", "Rain jacket", "Snacks"], progress=60, card_id="pack")
        await run.wait_screen("card", timeout=5)
        await asyncio.sleep(0.5)
        await printscreen("screenshot-5")                       # a structured card
        await run.key("ESC")
        await s.ask("q-demo", "Allow this command?", "git push origin main")
        await run.wait_screen("prompt", timeout=5)
        await asyncio.sleep(0.8)
        await printscreen("approval")                           # a confirmation question
        await run.key("N")
        await run.key("F2")  # the app's menu; 2 = its "Gadget settings", the core's settings
        await asyncio.sleep(0.3)
        await run.key("2")
        await run.wait_screen("settings", timeout=5)
        await asyncio.sleep(0.5)
        await printscreen("settings")
        await run.key("ESC")  # back to the menu
        await run.key("ESC")  # and home
        await asyncio.to_thread(t.inject, "LEFTSHIFT+H")
        await asyncio.to_thread(t.inject, *[e2e.KEY_OF.get(c) or ("SPACE" if c == " " else
                                           ("LEFTSHIFT+" + c if c.isupper() else c.upper()))
                                           for c in "ello! Remind me at 6 to call Ana."], gap=0.05)
        await asyncio.sleep(0.5)
        await printscreen("compose")
        await run.key("ESC")
    finally:
        t.ssh(f"rm -f {shlex.quote(a.shot_dir)}/*.png")
        await asyncio.to_thread(t.stop)
        await hub.stop()
    bad = [r for r in results if r[1] != (320, 170) or r[2] != 0]
    print(f"{len(results)} screenshots, {len(bad)} not 320x170 or not equal to the panel")
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
