"""End-to-end run of the CardputerZero app against the SDK's device hub.

The hub is the SDK's own (hermes_gadget_plugin.hub, the code the Hermes
gateway runs) with the development server's scripted brain, extended here to
record what the device sends and to offer two Hermes profiles and a face. The
app is driven through its control socket, the way the devserver console and
the simulator scripts drive a device; every visible state is saved as a PNG.

    python tests/e2e/e2e.py --binary build/lead/hermes-gadget --out docs/screenshots/host

`--target ssh:<user@host>` runs the app on a CardputerZero instead (see
tests/e2e/README.md); the hub then listens on --listen.
"""

from __future__ import annotations

import argparse
import asyncio
import io
import json
import math
import os
import shlex
import shutil
import socket
import struct
import subprocess
import sys
import time
import wave
from pathlib import Path

from hermes_gadget.devserver import EchoBrain, tone
from hermes_gadget_plugin import dashboard as dashboard_mod
from hermes_gadget_plugin import face as face_mod
from hermes_gadget_plugin.hub import DeviceHub
from hermes_gadget_plugin.store import DeviceStore

HERE = Path(__file__).resolve().parent
WORK = Path(".")  # set from --work in main()
ROOT = HERE.parent.parent

# Symbols on the CardputerZero: the Sym layer reports these key codes
# (cardputerzero-v5 overlay, linux,keymap1); src/port/keys.cpp maps them back.
KEY_OF = {"!": "26", "@": "27", "#": "39", "$": "40", "%": "41", "^": "43", "&": "51", "*": "52", "(": "53",
          ")": "94", "~": "55", "`": "69", "_": "70", "-": "71", "+": "72", "=": "73", "[": "74", "]": "75",
          "{": "76", "}": "77", ";": "79", ":": "80", "'": "81", '"': "82", "<": "83", ">": "85", "\\": "86",
          "|": "89", ",": "90", ".": "91", "/": "92", "?": "93"}


def best_window(wav_bytes: bytes, freq: float, window_s: float = 0.4) -> tuple[float, float]:
    """tone_level over 0.4 s windows: the window where the tone stands out most
    (a recording also holds silence and the click of a stream opening)."""
    with wave.open(io.BytesIO(wav_bytes)) as w:
        rate, ch, sw = w.getframerate(), w.getnchannels(), w.getsampwidth()
        raw = w.readframes(w.getnframes())
    step = int(rate * window_s) * ch * sw
    best = (-120.0, -120.0)
    for off in range(0, max(1, len(raw) - step), step):
        buf = io.BytesIO()
        with wave.open(buf, "wb") as o:
            o.setnchannels(ch)
            o.setsampwidth(sw)
            o.setframerate(rate)
            o.writeframes(raw[off:off + step])
        best = max(best, tone_level(buf.getvalue(), freq))
    return best


def tone_level(wav_bytes: bytes, freq: float) -> tuple[float, float]:
    """Goertzel power at `freq` against the mean power of four neighbouring
    off-frequencies, in dB, and the RMS level in dBFS, for a mono PCM16 WAV."""
    with wave.open(io.BytesIO(wav_bytes)) as w:
        rate, ch = w.getframerate(), w.getnchannels()
        raw = w.readframes(w.getnframes())
    n = len(raw) // 2
    x = struct.unpack(f"<{n}h", raw[:n * 2])[::ch]
    if not x:
        return 0.0, -120.0

    def power(f):
        k = 2 * math.cos(2 * math.pi * f / rate)
        s1 = s2 = 0.0
        for v in x:
            s0 = v + k * s1 - s2
            s2, s1 = s1, s0
        return s1 * s1 + s2 * s2 - k * s1 * s2

    p = power(freq)
    noise = sum(power(freq * r) for r in (0.71, 0.83, 1.21, 1.37)) / 4
    rms = math.sqrt(sum(v * v for v in x) / len(x)) or 1e-9
    return 10 * math.log10((p + 1e-9) / (noise + 1e-9)), 20 * math.log10(rms / 32768)


class Recorder(EchoBrain):
    """The devserver's brain, plus a record of what reached the host."""

    def __init__(self, face_home: Path | None = None, **kw):
        super().__init__(require_pairing=True, **kw)
        self.prompt_replies: list[tuple[str, bool]] = []
        self.events: list[tuple[str, object, bool]] = []
        self.states: list[dict] = []
        self.texts: list[str] = []
        self.utterances: list[float] = []
        self.utterance_wavs: list[bytes] = []
        self.cancels = 0
        self.new_sessions = 0
        self.face_home = face_home
        self.profile_ids = ["default", "ops"]
        self.current_profile: dict[str, str] = {}

    async def on_text(self, session, msg_id, text):
        self.texts.append(text)
        await super().on_text(session, msg_id, text)

    async def on_utterance(self, session, msg_id, wav, seconds):
        self.utterances.append(seconds)
        self.utterance_wavs.append(wav)
        await super().on_utterance(session, msg_id, wav, seconds)

    async def on_prompt_reply(self, session, prompt_id, yes):
        self.prompt_replies.append((prompt_id, yes))

    async def on_event(self, session, name, data, notify):
        self.events.append((name, data, notify))

    async def on_state(self, session, sensors):
        self.states.append(dict(sensors))

    async def on_cancel(self, session):
        self.cancels += 1
        await super().on_cancel(session)

    async def on_new_session(self, session):
        self.new_sessions += 1
        await super().on_new_session(session)

    def profiles(self, session=None):
        return [{"id": "default", "name": "Hermes"}, {"id": "ops", "name": "Ops"}]

    async def select_profile(self, session, profile):
        if profile not in self.profile_ids:
            return "unknown"
        session.profile = profile  # the hub's contract: bind the session, return None
        return None

    async def face(self, session):
        if self.face_home is None:
            return None
        if getattr(session, "profile", "default") != "ops":
            return None
        return face_mod.for_profile(self.face_home, colour_px=session.face_px, frames=session.face_frames)

    async def thumb(self, session, profile):
        # The profile grid's picture of "ops", from the same avatar (caps.faces.thumbs).
        if self.face_home is None or profile != "ops" or not getattr(session, "thumb_px", 0):
            return None
        return face_mod.thumb_for_profile(self.face_home, px=session.thumb_px)


# --- targets ---------------------------------------------------------------------


class LocalTarget:
    """The app as a process on this computer, headless, audio through files."""

    def __init__(self, binary: Path, work: Path, server: str, mic_wav: Path, language: str = ""):
        self.binary, self.work = binary, work
        self.mic_wav = mic_wav
        self.state = work / "state"
        if language:
            # The `language` setting as the core keeps it: the app comes up in it, in the
            # build whose font writes it (src/port/font_choice.hpp).
            self.state.mkdir(mode=0o700, parents=True, exist_ok=True)
            # "auto:zh": the setting on auto, and Chinese as the language the screen was last in.
            language, _, shown = language.partition(":")
            store = self.state / "device.json"
            store.write_text(json.dumps({"language": language}))
            store.chmod(0o600)
            if shown:
                (self.state / "shown-language").write_text(shown + "\n")
        self.speaker_dir = work / "speaker"
        self.speaker_dir.mkdir(parents=True, exist_ok=True)
        self.sock = self.state / "control.sock"
        self.config = work / "config.json"
        self.config.write_text(json.dumps({
            "server": server,
            "name": "E2E CardputerZero",
            "state_dir": str(self.state),
            "network": "always",
            "display": {"device": ""},
            "keyboard": "none",
            "audio": {"backend": "file", "mic_file": str(mic_wav), "speaker_file": str(self.speaker_dir / "reply.wav")},
            "camera": {"enabled": False},
            "updates": "hermes",
            "update_dir": str(work / "updates"),
        }, indent=2))
        self.proc: subprocess.Popen | None = None
        self.log = open(work / "app.log", "ab")

    def start(self):
        self.proc = subprocess.Popen([str(self.binary), "--config", str(self.config)], stdout=self.log,
                                     stderr=subprocess.STDOUT)
        for _ in range(600):  # 30 s: under qemu the start takes a few seconds
            if self.sock.exists():
                return
            time.sleep(0.05)
        raise RuntimeError("the app did not open its control socket")

    def ctl(self, line: str, timeout: float = 15.0) -> str:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(timeout)
        try:
            s.connect(str(self.sock))
            s.sendall(line.encode() + b"\n")
            data = b""
            while not data.endswith(b"\n"):
                chunk = s.recv(65536)
                if not chunk:
                    break
                data += chunk
            return data.decode().strip()
        finally:
            s.close()

    def fetch(self, remote: str, local: Path):
        shutil.copyfile(remote, local)

    def remote_path(self, name: str) -> str:
        return str(self.work / name)

    def rss_kb(self) -> int:
        for line in Path(f"/proc/{self.proc.pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
        return 0

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.log.close()


class SshTarget:
    """The app on a CardputerZero over SSH: started by the launcher there (the
    start command injects the keys a user would press), driven through
    `hermes-gadget ctl`, screenshots read from the panel and copied back."""

    panel = True

    def __init__(self, dest: str, sock: str, remote_dir: str, start_cmd: str = "", stop_cmd: str = "",
                 binary: str = "/usr/bin/hermes-gadget", real_keys: bool = True):
        self.dest, self.sock, self.remote_dir, self.binary = dest, sock, remote_dir, binary
        self.start_cmd, self.stop_cmd = start_cmd, stop_cmd
        # False: the app runs beside the launcher (started over SSH), so keys go through its
        # control socket; key events on the keyboard node would reach the launcher too.
        self.real_keys = real_keys

    def ssh(self, cmd: str, timeout: float = 30.0) -> str:
        r = subprocess.run(["ssh", "-o", "BatchMode=yes", self.dest, cmd], capture_output=True, text=True,
                           timeout=timeout)
        return r.stdout.strip()

    def panel_rgb(self) -> bytes:
        raw = subprocess.run(["ssh", "-o", "BatchMode=yes", self.dest, "head -c 108800 /dev/fb_lcd"],
                             capture_output=True, timeout=30).stdout
        out = bytearray()
        for i in range(0, len(raw), 2):
            c = raw[i] | raw[i + 1] << 8
            out += bytes(((c >> 8) & 0xF8, (c >> 3) & 0xFC, (c << 3) & 0xF8))
        return bytes(out)

    def launch_from_launcher(self):
        """Steps the launcher's carousel (LEFT) until the centre tile is this app's
        (tests/e2e/launcher-tile-ref.png) on two reads a second apart (the carousel
        animates), presses ENTER, and checks that this app, not another, started:
        started as a user starts it."""
        from PIL import Image
        ref = Image.open(HERE / "launcher-tile-ref.png").convert("RGB")

        def distance() -> float:
            img = Image.frombytes("RGB", (320, 170), self.panel_rgb()).crop((112, 30, 208, 126))
            return sum(abs(a - b) for a, b in zip(img.tobytes(), ref.tobytes())) / len(ref.tobytes())

        for attempt in range(2):
            for _ in range(45):
                if distance() < 8:
                    time.sleep(1.0)
                    if distance() < 8:
                        break
                self.inject("LEFT")
                time.sleep(0.8)
            else:
                raise RuntimeError("the app's tile never came up in the launcher")
            self.inject("ENTER")
            for _ in range(16):
                time.sleep(0.5)
                if self.ssh("pidof hermes-gadget >/dev/null && echo up") == "up":
                    return
            # Something else started: leave it the way a user would, and look again.
            self.inject("ESC:3600")
            time.sleep(2)
        raise RuntimeError("ENTER did not start this app")

    def start(self):
        self.ssh(f"mkdir -p {shlex.quote(self.remote_dir)}")
        if self.start_cmd == "launcher":
            self.launch_from_launcher()
        elif self.start_cmd:
            self.ssh(self.start_cmd)
        for _ in range(60):
            if self.ssh(f"test -S {shlex.quote(self.sock)} && echo yes") == "yes":
                return
            time.sleep(0.5)
        raise RuntimeError("the app on the device did not open its control socket")

    def ctl(self, line: str, timeout: float = 20.0) -> str:
        return self.ssh(f"{self.binary} ctl --socket {shlex.quote(self.sock)} {shlex.quote(line)}", timeout=timeout)

    def inject(self, *specs: str, gap: float = 0.15) -> None:
        """Presses keys on the device's own keyboard node (tools/inject-keys.py)."""
        self.ssh(f"python3 {self.remote_dir}/../inject-keys.py --gap {gap} " + " ".join(shlex.quote(x) for x in specs),
                 timeout=60)

    def remote_path(self, name: str) -> str:
        return f"{self.remote_dir}/{name}"

    def fetch(self, remote: str, local: Path):
        subprocess.run(["scp", "-q", "-o", "BatchMode=yes", f"{self.dest}:{remote}", str(local)], check=True,
                       timeout=60)

    def rss_kb(self) -> int:
        out = self.ssh("pid=$(pidof -s hermes-gadget); grep VmRSS /proc/$pid/status")
        return int(out.split()[1]) if out else 0

    def stop(self):
        if self.stop_cmd:
            self.ssh(self.stop_cmd, timeout=30)
        else:
            self.ctl("quit")


# --- the run ------------------------------------------------------------------------


class Run:
    def __init__(self, target, hub: DeviceHub, brain: Recorder, out: Path):
        self.t, self.hub, self.brain, self.out = target, hub, brain, out
        self.results: list[tuple[str, bool, str]] = []
        self.shot_no = 0

    # helpers
    def status(self) -> dict:
        r = self.t.ctl("status")
        return json.loads(r.split(" ", 1)[1]) if r.startswith("@status ") else {}

    def screen(self) -> str:
        return self.t.ctl("screen").replace("@screen ", "")

    async def wait_screen(self, *names: str, timeout: float = 10.0) -> str:
        end = time.monotonic() + timeout
        s = ""
        while time.monotonic() < end:
            s = await asyncio.to_thread(self.screen)
            if s in names:
                return s
            await asyncio.sleep(0.15)
        raise AssertionError(f"screen {s!r}, expected {names}")

    async def until(self, pred, timeout: float = 10.0, what: str = "condition"):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            v = pred()
            if v:
                return v
            await asyncio.sleep(0.1)
        raise AssertionError(f"timed out waiting for {what}")

    async def shot(self, name: str, panel: bool = False):
        self.shot_no += 1
        fname = f"{self.shot_no:02d}-{name}.png"
        remote = self.t.remote_path(fname)
        panel = panel or getattr(self.t, "panel", False)
        r = await asyncio.to_thread(self.t.ctl, f"{'panelshot' if panel else 'screenshot'} {remote}")
        if not r.startswith("@ok"):
            raise AssertionError(f"screenshot {name}: {r}")
        await asyncio.to_thread(self.t.fetch, remote, self.out / fname)
        return self.out / fname

    def session(self):
        assert self.hub.sessions, "no device connected"
        return next(iter(self.hub.sessions.values()))

    async def key(self, name: str, hold_ms: int = 40):
        if getattr(self.t, "real_keys", False):  # the device: through its real keyboard node
            await asyncio.to_thread(self.t.inject, f"{name}:{max(hold_ms, 60)}")
            await asyncio.sleep(0.2)
            return
        await asyncio.to_thread(self.t.ctl, f"key {name} tap {hold_ms}")
        await asyncio.sleep(hold_ms / 1000 + 0.15)

    async def type_text(self, text: str):
        if not getattr(self.t, "real_keys", False):
            await asyncio.to_thread(self.t.ctl, "type " + text)
            return
        specs = []
        for ch in text:
            if ch in KEY_OF:
                specs.append(KEY_OF[ch])
            elif ch.isalpha() and ch.isupper():
                specs.append("LEFTSHIFT+" + ch)
            elif ch.isalnum():
                specs.append(ch.upper())
            elif ch == " ":
                specs.append("SPACE")
            else:
                raise ValueError(f"cannot type {ch!r} on the device")
        await asyncio.to_thread(self.t.inject, *specs, gap=0.05)

    async def step(self, name: str, fn):
        try:
            detail = await fn() or ""
            self.results.append((name, True, str(detail)))
            print(f"[ ok ] {name} {detail}")
        except Exception as exc:  # report and go on: one broken step must not hide the rest
            self.results.append((name, False, f"{type(exc).__name__}: {exc}"))
            print(f"[FAIL] {name}: {type(exc).__name__}: {exc}")


async def scenario(run: Run, args) -> None:
    b = run.brain

    async def pairing():
        await run.wait_screen("pairing", timeout=20)
        code = run.status().get("pairing_code", "")
        await run.shot("pairing")  # with "Fn+H for hotkeys" at the right end of the hint bar: the app just started
        assert code, "no pairing code on screen"
        assert await b.approve(code), "the hub did not know the code"
        await run.wait_screen("ready", timeout=10)
        await asyncio.sleep(0.5)
        await run.shot("ready")
        s = run.session()
        return f"code {code}, caps {sorted(s.caps)}"

    async def hello_caps():
        s = run.session()
        caps = s.caps
        need = ["display", "mic", "speaker", "inputs", "card", "choice", "dashboard", "faces", "profiles", "interpret"]
        missing = [k for k in need if k not in caps]
        assert not missing, f"hello lacks {missing}"
        assert "opus" in caps["speaker"].get("formats", []), "no opus in speaker formats"
        assert caps["display"]["width"] == 320 and caps["display"]["height"] == 170
        # The profile grid on the keys brings its pictures (SDK #350): the device asks for them.
        assert isinstance(caps["faces"], dict) and caps["faces"].get("thumbs", 0) >= 32, caps["faces"]
        return f"inputs={caps['inputs']} speaker={caps['speaker']} faces={caps['faces']} actions={s.action_names()}"

    async def typed_message():
        # The first letter opens the composer; every character goes through the key router.
        await run.type_text("Hello gadget, what's up?")
        await asyncio.sleep(0.2)
        await run.shot("compose")
        await run.key("ENTER")
        await run.until(lambda: b.texts, what="the text at the hub")
        # Over SSH the streamed echo may be complete before the first look.
        seen = await run.wait_screen("thinking", "responding", "ready", timeout=5)
        await run.shot("responding" if seen != "ready" else "reply-early")
        await run.wait_screen("ready", "responding", timeout=15)
        await asyncio.sleep(1.5)
        await run.shot("reply")
        assert b.texts[-1] == "Hello gadget, what's up?", b.texts[-1]
        return repr(b.texts[-1])

    async def cards():
        s = run.session()
        await s.show_card("Shopping", "Milk, eggs, bread and a little cheese for later.", ttl_s=0)
        await run.wait_screen("card")
        await run.shot("card")
        await run.key("ESC")
        await s.show_card("Build", "Compiling the firmware", ttl_s=0, items=["core", "simulator", "linux"],
                          progress=40, card_id="build")
        await run.wait_screen("card")
        await run.shot("card-list")
        await s.show_card("Build", "Compiling the firmware", ttl_s=0, items=["core", "simulator", "linux"],
                          progress=90, card_id="build")
        await asyncio.sleep(0.4)
        await run.shot("card-progress-90")
        await run.key("ESC")
        await s.show_card("Join", "Scan to open", ttl_s=0, qr="https://example.org/gadget")
        await run.wait_screen("card")
        await run.shot("card-qr")
        await run.key("ESC")
        await run.wait_screen("ready")

    async def notice():
        await run.session().send_notice("Backup finished", ttl_s=5)
        await asyncio.sleep(0.3)
        await run.shot("notice")

    async def image():
        from PIL import Image, ImageDraw
        s = run.session()
        w, h = s.image_box
        img = Image.new("RGB", (w, h), (20, 40, 80))
        d = ImageDraw.Draw(img)
        for i in range(0, w, 16):
            d.line([(i, 0), (w - i, h)], fill=(240, 180, 60), width=2)
        d.ellipse([w // 2 - 30, h // 2 - 30, w // 2 + 30, h // 2 + 30], fill=(60, 200, 140))
        from hermes_gadget_plugin import imaging
        buf = io.BytesIO()
        img.save(buf, "PNG")
        path = WORK / "e2e-image.png"
        path.write_bytes(buf.getvalue())
        conv = imaging.to_rgb565(str(path), w, h)
        assert await s.show_image(conv.width, conv.height, conv.rgb565, ttl_s=0)
        await run.wait_screen("image")
        await run.shot("image")
        await run.key("ESC")
        return f"box {w}x{h}"

    async def prompt():
        s = run.session()
        await s.ask("q-e2e", "Allow this command?", "git push --force")
        await run.wait_screen("prompt")
        await asyncio.sleep(0.8)  # the 0.6 s press guard
        await run.shot("prompt")
        await run.key("Y")
        await run.until(lambda: b.prompt_replies, what="the prompt reply")
        assert b.prompt_replies[-1] == ("q-e2e", True), b.prompt_replies
        return str(b.prompt_replies[-1])

    async def choice():
        s = run.session()
        task = asyncio.create_task(s.ask_choice("Which list?", ["Groceries", "Hardware", "Pharmacy"]))
        await run.wait_screen("choice")
        await asyncio.sleep(0.8)
        await run.shot("choice")
        await run.key("2")
        idx = await asyncio.wait_for(task, 10)
        assert idx == 1, idx
        return f"picked {idx}"

    async def actions():
        s = run.session()
        out = {}
        out["face.set"] = await s.invoke_action("face.set", {"expression": "happy", "seconds": 30})
        await asyncio.sleep(0.5)
        await run.shot("face-happy")
        out["screen.brightness"] = await s.invoke_action("screen.brightness", {"percent": 60}) \
            if "screen.brightness" in s.action_names() else "absent"
        out["speaker.volume"] = await s.invoke_action("speaker.volume", {"percent": 40})
        out["timer.start"] = await s.invoke_action("timer.start", {"seconds": 3, "label": "Tea"})
        await asyncio.sleep(0.5)
        await run.shot("timer-running")
        await run.wait_screen("alarm", timeout=8)
        await run.shot("timer-alarm")
        await run.key("ESC")
        await run.until(lambda: any(e[0] == "timer.done" for e in b.events), what="timer.done event")
        out["face.set neutral"] = await s.invoke_action("face.set", {"expression": "neutral"})
        return json.dumps(out)[:400]

    async def sensors_events():
        await asyncio.to_thread(run.t.ctl, "sensor e2e_temperature_c 21.5")
        await asyncio.to_thread(run.t.ctl, 'event door.opened {"room":"kitchen"} notify')
        await run.until(lambda: any(e[0] == "door.opened" and e[2] for e in b.events), what="the event")
        await run.until(lambda: "e2e_temperature_c" in run.session().sensors, timeout=20, what="the sensor")
        return f"sensors={run.session().sensors}"

    async def voice():
        s = run.session()
        before = len(b.utterances)
        await asyncio.to_thread(run.t.ctl, "key TAB press")
        try:
            await asyncio.sleep(0.3)
            screen = await asyncio.to_thread(run.screen)
            assert screen == "ready", f"TAB should not start recording (screen {screen!r})"
        finally:
            await asyncio.to_thread(run.t.ctl, "key TAB release")
        await asyncio.to_thread(run.t.ctl, "key SPACE press")
        await run.wait_screen("listening")
        await asyncio.sleep(0.6)
        listening_shot = await run.shot("listening")
        await asyncio.sleep(0.55)
        listening_loud_shot = await run.shot("listening-loud")
        await asyncio.sleep(0.65)
        await asyncio.to_thread(run.t.ctl, "key SPACE release")
        await run.wait_screen("thinking", "responding", timeout=5)
        await run.shot("thinking")
        await run.until(lambda: len(b.utterances) > before, what="the utterance at the hub")
        await run.wait_screen("responding", timeout=10)
        await asyncio.sleep(0.6)
        await run.shot("speaking")
        await run.wait_screen("ready", timeout=20)
        voice_detail = ""
        if not is_device:
            from PIL import Image

            def pixels(im):
                return im.get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata()

            with Image.open(listening_shot) as img:
                rgb = img.convert("RGB")
                gray = sum(1 for p in pixels(rgb.crop((30, 30, 106, 111)))
                           if max(p) - min(p) <= 6 and 40 <= p[0] <= 200)
                quiet_green = sum(1 for p in pixels(rgb.crop((10, 18, 310, 116)))
                                  if p[1] > p[0] + 20 and p[1] > p[2] + 10)
            with Image.open(listening_loud_shot) as img:
                loud_green = sum(1 for p in pixels(img.convert("RGB").crop((10, 18, 310, 116)))
                                 if p[1] > p[0] + 20 and p[1] > p[2] + 10)
            assert gray > 20, (
                f"missing sine surface on listening screenshot "
                f"({gray} gray pixels; green quiet={quiet_green}, loud={loud_green})"
            )
            assert loud_green - quiet_green > 25, (
                f"listening waveform did not grow on loud input "
                f"(green quiet={quiet_green}, loud={loud_green})"
            )
            voice_detail = f", green quiet={quiet_green} loud={loud_green}"
        fmt = s.speaker_formats
        return f"utterance {b.utterances[-1]:.2f} s, speaker formats {fmt}{voice_detail}"

    async def voice_silence():
        if not isinstance(run.t, LocalTarget):
            return "skipped: requires local file audio backend"
        if not run.hub.sessions:
            await pairing()
        await run.wait_screen("ready", timeout=10)
        before_utterances = len(b.utterances)
        before_wavs = len(b.utterance_wavs)
        orig_mic = run.t.mic_wav.read_bytes()
        try:
            make_silence_wav(run.t.mic_wav)
            await asyncio.to_thread(run.t.ctl, "key SPACE press")
            try:
                await run.wait_screen("listening")
                await asyncio.sleep(0.6)
                await run.shot("listening-silence")
                await asyncio.sleep(0.9)
                held_screen = await asyncio.to_thread(run.screen)
                assert held_screen == "listening", (
                    f"expected listening while holding SPACE on silence (screen {held_screen!r})"
                )
            finally:
                await asyncio.to_thread(run.t.ctl, "key SPACE release")
            await run.wait_screen("ready", timeout=10)
            await asyncio.sleep(0.8)
            after_screen = await asyncio.to_thread(run.screen)
            assert after_screen == "ready", (
                f"expected ready after releasing SPACE on silence (screen {after_screen!r})"
            )
            assert len(b.utterances) == before_utterances and len(b.utterance_wavs) == before_wavs, (
                f"silence recording finalized {len(b.utterances) - before_utterances} voice submission(s)"
            )
        finally:
            run.t.mic_wav.write_bytes(orig_mic)
        return "recording observed, returned ready, 0 finalized voice submissions"

    async def dashboard():
        s = run.session()
        sample = {
            "sessions": [{"label": "telegram 3f2a", "state": "waiting"}, {"label": "gadget 91c0", "state": "busy"},
                         {"label": "cli 77de", "state": "idle"}],
            "tiles": [{"label": "NAS", "value": "up", "state": "ok"}, {"label": "Backups", "value": "2 days", "state": "warn"}],
            "widgets": [{"id": "office", "kind": "value", "label": "Office", "value": "21.5", "unit": "C", "state": "ok"},
                        {"id": "backup", "kind": "progress", "label": "Backup", "percent": 62},
                        {"id": "today", "kind": "list", "label": "Today", "items": ["09:00 Standup", "11:30 Dentist"]},
                        {"id": "playing", "kind": "headline", "label": "Now playing", "title": "Blue in Green", "text": "Miles Davis"}],
        }
        assert await s.send_dashboard(dashboard_mod.message(sample["sessions"], sample["tiles"], sample["widgets"],
                                                            charset=s.charset, cols=s.display.get("text_cols"),
                                                            version=s.dashboard_version))
        await asyncio.sleep(0.3)
        await run.key("F3")  # the sessions (ESC on the home screen opens them too, as its hint says)
        await run.wait_screen("dashboard")
        await run.shot("dashboard")
        await run.key("ESC")
        await run.wait_screen("ready")
        await run.key("F4")
        await run.wait_screen("widget")
        await run.shot("widget-value")
        for name in ("progress", "list", "headline"):
            await run.key("RIGHT")
            await run.shot(f"widget-{name}")
        await run.key("ESC")
        await run.wait_screen("ready")
        return f"dashboard v{s.dashboard_version}"

    async def rocky_updates_unconfigured():
        if not isinstance(run.t, LocalTarget) or Path("/usr/lib/hermes-gadget/rocky-apt").exists():
            return "skipped: requires a local host without the installed helper"
        await run.key("F2")
        await run.shot("rocky-update-menu")
        await run.key("5")
        for _ in range(40):
            log = (run.t.work / "app.log").read_text(errors="replace")
            if "apt not_enrolled" in log or "apt error" in log:
                break
            await asyncio.sleep(0.1)
        else:
            raise AssertionError("Check for updates did not report an unavailable helper or enrollment")
        await run.shot("rocky-update-unconfigured")
        assert "apt installed" not in log
        await run.key("ESC")
        await run.wait_screen("ready")
        return "F2 updater reports missing setup without installing"

    async def settings_help():
        await run.key("F2")  # the app's menu
        await asyncio.sleep(0.3)
        await run.shot("menu")
        await run.key("1")  # its "Hermes connection": the setup, with the address this run uses
        await asyncio.sleep(0.3)
        await run.shot("setup")
        await run.key("ESC")  # nothing was typed: back to the menu
        await asyncio.sleep(0.3)
        await run.key("3")  # "Forget pairing" asks first
        await asyncio.sleep(0.3)
        await run.shot("menu-confirm")
        await run.key("ESC")
        await asyncio.sleep(0.2)
        await run.key("2")  # its "Gadget settings": the core's settings
        await run.wait_screen("settings")
        await run.shot("settings")
        for _ in range(3):
            await run.key("X")
        await run.shot("settings-scrolled")
        await run.key("ESC")  # back to the menu, not down the list
        await run.wait_screen("ready")
        await run.key("ESC")  # the menu closes
        await asyncio.sleep(0.3)
        await run.key("F1")
        await asyncio.sleep(0.3)
        await run.shot("help")
        await run.key("ESC")

    def avatar_blue(shot: Path) -> int:
        from PIL import Image
        return sum(1 for p in Image.open(shot).convert("RGB").getdata()
                   if abs(p[0] - 70) < 24 and abs(p[1] - 120) < 24 and abs(p[2] - 210) < 24)

    async def profiles_and_face():
        s = run.session()
        # F12 opens the core's profile grid at the profile in use; "ops" has a picture (its thumbnail).
        await run.until(lambda: "ops" in run.session().thumb_hashes, timeout=15, what="the thumbnail of ops sent")
        await run.key("F12")
        await run.wait_screen("profiles")
        await run.key("ESC")  # closes it, nothing asked
        await run.wait_screen("ready")
        await run.key("F12")
        await run.wait_screen("profiles")
        await run.key("DOWN")  # the highlight to "ops"
        await asyncio.sleep(0.4)
        grid = await run.shot("profile-grid")
        thumb_blue = avatar_blue(grid)
        assert thumb_blue > 300, f"the thumbnail of ops is not in the grid ({thumb_blue} avatar-blue pixels)"
        await run.key("ENTER")  # asks the host for "ops"
        await run.until(lambda: run.status().get("profile") == "ops", what="the profile switch")
        await asyncio.sleep(21)  # the reply text lingers 20 s before the face comes back
        shot = await run.shot("profile-ops-face")
        blue = avatar_blue(shot)
        assert blue > 300, f"the profile's colour face is not on screen ({blue} avatar-blue pixels)"
        await run.key("F12")  # the grid again, at "ops"; UP to the default, SPACE picks
        await run.wait_screen("profiles")
        await run.key("UP")
        await run.key("SPACE")
        await run.until(lambda: run.status().get("profile") == "default", what="back to default")
        return (f"face px {s.face_px}, frames {s.face_frames}, thumbs {s.thumb_px} px; {thumb_blue} avatar-blue "
                f"pixels in the grid, {blue} on the face")

    async def interpreter():
        s = run.session()
        state = await b.interpret(s, "es", "en")
        await asyncio.sleep(0.5)
        await run.shot("interpret")
        await run.key("F3")  # the core's CANCEL on the idle screen: in the mode it flips the speaker
        await asyncio.sleep(0.5)
        await b.interpret_off(s)
        await asyncio.sleep(0.3)
        return state.label

    async def diag():
        r = await run.session().request_diag()
        rep = r.get("report", {})
        assert "port" in rep, sorted(rep)
        return json.dumps(rep.get("port"))[:300]

    async def camera():
        s = run.session()
        if "camera.capture" not in s.action_names():
            return "no camera on this target"
        r = await s.invoke_action("camera.capture", {}, timeout=20)
        assert r.get("format") == "rgb565le" and r.get("width") and r.get("image_b64"), list(r)
        return f"{r['width']}x{r['height']}"

    async def reconnect():
        hub = run.hub
        await hub.stop()
        await run.wait_screen("connecting", "offline", timeout=90)
        await run.shot("reconnecting")
        await hub.start()
        await run.wait_screen("ready", timeout=60)
        return "back online"

    async def update_over_hermes():
        if not args.update_image:
            return "no update image given"
        s = run.session()
        image = Path(args.update_image).read_bytes()
        shots = []
        version = await s.update_firmware(image, progress=lambda sent, total: shots.append(sent))
        assert version == args.update_version, version
        # The app restarts into the new version on probation, reconnects, and confirms it.
        await run.until(lambda: run.hub.sessions and next(iter(run.hub.sessions.values())).firmware == version,
                        timeout=90, what="the device back with the new version")
        await run.wait_screen("ready", timeout=30)
        await run.until(lambda: not run.status().get("update_pending"), timeout=30, what="the update confirmed")
        return f"installed {version} in {len(shots)} acks, back online and confirmed"

    async def resting_clock():
        """The resting clock face (System::wall_time): on after the `clock` rest on Ready."""
        await asyncio.to_thread(run.t.ctl, "console set clock 10")
        await run.wait_screen("clock", timeout=40)
        await run.shot("resting-clock")
        await asyncio.to_thread(run.t.ctl, "console set clock 0")
        await run.key("LEFTSHIFT")
        await run.wait_screen("ready", timeout=10)

    async def device_log():
        r = await run.session().request_diag()
        (WORK / "app-log.txt").write_text(r.get("log", ""))
        return f"{len(r.get('log', ''))} bytes of log saved"

    async def new_session():
        before = b.new_sessions
        if getattr(run.t, "real_keys", False):
            await asyncio.to_thread(run.t.inject, "LEFTCTRL+N")
        else:
            await asyncio.to_thread(run.t.ctl, "key LEFTCTRL press")
            await run.key("N")
            await asyncio.to_thread(run.t.ctl, "key LEFTCTRL release")
        await run.until(lambda: b.new_sessions > before, what="session.new")


    is_device = hasattr(run.t, "inject")
    dev = run.t

    def sysfs(path: str) -> str:
        return dev.ssh(f"cat {path}")

    async def acoustic_mic():
        """A 1 kHz tone from the speaker (paplay) reaches the app's microphone while SPACE is held."""
        if not is_device:
            return "host run: audio through files"
        before = len(b.utterances)
        d = shlex.quote(dev.remote_dir + "/..")
        # The tone the device's speaker plays (paplay, through the system's sink), made here.
        tone_wav = WORK / "tone-1000.wav"
        with wave.open(str(tone_wav), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(48000)
            w.writeframes(tone(48000, 1.5, freq=1000.0, volume=0.5))
        await asyncio.to_thread(subprocess.run, ["scp", "-q", "-o", "BatchMode=yes", str(tone_wav),
                                                 f"{dev.dest}:{dev.remote_dir}/../tone-1000.wav"],
                                check=True, timeout=30)
        if dev.real_keys:
            await asyncio.to_thread(dev.ssh, f"(python3 {d}/inject-keys.py SPACE:2800 &) ; sleep 0.6; "
                                             f"paplay {d}/tone-1000.wav; sleep 1.2", 40)
        else:
            await asyncio.to_thread(dev.ctl, "key SPACE press")
            await asyncio.to_thread(dev.ssh, f"sleep 0.6; paplay {d}/tone-1000.wav; sleep 0.8", 40)
            await asyncio.to_thread(dev.ctl, "key SPACE release")
        await run.until(lambda: len(b.utterances) > before, timeout=20, what="the utterance at the hub")
        wav = b.utterance_wavs[-1]
        (WORK / "device-utterance.wav").write_bytes(wav)
        snr, rms = best_window(wav, 1000)
        assert snr > 20, f"no 1 kHz tone in the upload (best window {snr:.1f} dB, level {rms:.1f} dBFS)"
        await run.wait_screen("ready", timeout=30)
        return f"upload {b.utterances[-1]:.2f} s, 1 kHz {snr:.1f} dB over neighbours, level {rms:.1f} dBFS"

    async def acoustic_speaker():
        """A 1.5 kHz tone the hub streams (Opus) is played by the app and heard by the microphone."""
        if not is_device:
            return "host run: audio through files"
        s = run.session()
        rate = 24000
        pcm = tone(rate, 2.0, freq=1500.0, volume=0.2)
        rec = dev.remote_dir + "/speaker-loop.wav"
        rec_task = asyncio.create_task(asyncio.to_thread(
            dev.ssh, f"timeout 4.5 parecord --channels=1 --rate=16000 --format=s16le --file-format=wav {rec}", 30))
        await asyncio.sleep(0.8)
        out = await s.play_pcm(pcm, rate)
        await rec_task
        local = WORK / "device-speaker-loop.wav"
        dev.fetch(rec, local)
        snr, rms = best_window(local.read_bytes(), 1500)
        assert snr > 20, f"no 1.5 kHz tone heard (best window {snr:.1f} dB, level {rms:.1f} dBFS)"
        return f"format {out.format}, 1.5 kHz {snr:.1f} dB over neighbours, level {rms:.1f} dBFS"

    async def device_hardware():
        if not is_device:
            return "host run"
        s = run.session()
        await asyncio.to_thread(run.t.ctl, "console set screen_timeout 0")  # no dimming during the readback
        out = {}
        sens = s.sensors
        for k in ("battery_pct", "battery_mv", "charging", "cpu_temp_c", "wifi_rssi_dbm", "heading_deg", "headphones"):
            out[k] = sens.get(k)
        out["sysfs_capacity"] = sysfs("/sys/class/power_supply/bq27220-0/capacity")
        # Backlight through the agent tool, read back from sysfs, then restored.
        if "screen.brightness" in s.action_names():
            await s.invoke_action("screen.brightness", {"percent": 40})
            await asyncio.sleep(0.4)
            out["brightness_40"] = sysfs("/sys/class/backlight/backlight/brightness")
            await s.invoke_action("screen.brightness", {"percent": 100})
            await asyncio.sleep(0.4)
            out["brightness_100"] = sysfs("/sys/class/backlight/backlight/brightness")
        st = run.status()
        out["face_down"] = st.get("face_down")
        out["power"] = st.get("power")
        missing = [k for k in ("battery_pct", "cpu_temp_c") if out.get(k) is None]
        assert not missing, f"sensors missing at the hub: {missing}; {sens}"
        return json.dumps(out)

    async def screen_sleep():
        if not is_device:
            return "host run"
        await asyncio.to_thread(run.t.ctl, "console set screen_timeout 10")
        await run.until(lambda: run.status().get("display_sleeping"), timeout=40, what="the screen going dark")
        dark = sysfs("/sys/class/backlight/backlight/brightness")
        await run.key("LEFTSHIFT")  # any key lights it
        await run.until(lambda: not run.status().get("display_sleeping"), timeout=5, what="the screen lit again")
        lit = sysfs("/sys/class/backlight/backlight/brightness")
        await asyncio.to_thread(run.t.ctl, "console set screen_timeout 0")
        assert dark == "0" and lit != "0", (dark, lit)
        return f"backlight dark {dark}, lit {lit}"

    async def ir_loop():
        s = run.session()
        if "ir.send" not in s.action_names():
            return "no IR on this target"
        before = len(b.events)
        learn = await s.invoke_action("ir.learn", {"seconds": 6}) if "ir.learn" in s.action_names() else {}
        await asyncio.sleep(0.5)
        sent = await s.invoke_action("ir.send", {"protocol": "nec", "address": 16, "command": 34, "repeats": 1})
        try:
            await run.until(lambda: any(e[0] == "ir.learned" for e in b.events[before:]), timeout=10,
                            what="ir.learned")
        except AssertionError:
            return f"sent {sent}; learn {learn}; nothing came back"
        ev = next(e for e in b.events[before:] if e[0] == "ir.learned")
        return f"sent {sent}; learned {json.dumps(ev[1])[:200]}"

    async def camera_preview():
        s = run.session()
        if "camera.capture" not in s.action_names():
            return "no camera on this target"
        await run.key("F5")
        await asyncio.sleep(8)  # rpicam-vid needs about 3.3 s to its first frames on the CM0
        rss = await asyncio.to_thread(run.t.rss_kb)
        cam_rss = dev.ssh("for p in $(pidof rpicam-vid); do grep VmRSS /proc/$p/status; done") if is_device else ""
        path = await run.shot("camera-preview-private")
        await run.key("ESC")
        return f"app RSS {rss} kB with the camera open; rpicam-vid {cam_rss.split()[1:2]} kB; {path.name}"

    async def sysrq_screenshot():
        if not is_device:
            return "host run"
        await asyncio.sleep(0.5)
        shots = dev.remote_dir + "/../screenshots"  # the app's screenshot_dir in the test configuration
        before = dev.ssh(f"ls {shots} 2>/dev/null | wc -l")
        await run.key("SYSRQ")
        await asyncio.sleep(1.0)
        after = dev.ssh(f"ls {shots} 2>/dev/null | wc -l")
        launcher = dev.ssh("ls -t ~/Pictures/Screenshots 2>/dev/null | head -1")
        assert int(after) > int(before or 0), (before, after)
        return f"app screenshots {before} -> {after}; launcher's newest {launcher!r}"

    async def language_switch():
        # Chinese and Japanese are drawn by the program's other build (src/launcher.cpp): choosing one
        # restarts the app in it, and the settings come back at their Language row. Local runs only:
        # the device run leaves the user's language alone.
        if is_device:
            return "host run only"
        start = run.status().get("language", "en")
        seen = []

        async def switch(code: str, name: str):
            end = time.monotonic() + 15
            await asyncio.to_thread(run.t.ctl, "console set language " + code)
            st = {}
            while time.monotonic() < end:
                await asyncio.sleep(0.2)
                try:  # the control socket is gone for a moment while the program starts again
                    st = await asyncio.to_thread(run.status)
                    if st.get("language") == code and st.get("screen") == "settings" and st.get("paired"):
                        break
                except OSError:
                    continue
            assert st.get("language") == code, st.get("language")
            assert st.get("screen") == "settings", st.get("screen")
            assert st.get("paired"), "not back at Hermes"
            await asyncio.sleep(0.6)
            await run.shot(name)
            seen.append(code)

        await run.key("F2")
        await asyncio.sleep(0.3)
        await run.key("2")
        await run.wait_screen("settings")
        order = [c for c in ("ja", "de", "zh", "en") if c != start] + [start]
        for code in order:
            await switch(code, f"language-{code}")
        await run.key("ESC")
        await asyncio.sleep(0.3)
        await run.key("ESC")
        await run.wait_screen("ready")
        return "settings came back in " + ", ".join(seen)

    steps = [
        ("pairing", pairing), ("hello capabilities", hello_caps), ("dashboard and widgets", dashboard),
        ("typed message and streamed reply", typed_message),
        ("cards: plain, list+progress in place, QR", cards), ("notice", notice), ("image", image),
        ("yes/no question", prompt), ("choice", choice), ("device actions as agent tools", actions),
        ("sensors and events", sensors_events), ("voice: hold SPACE, loopback reply", voice),
        ("voice: hold SPACE, silence dropped", voice_silence),
        ("settings and key help", settings_help), ("Rocky updater unconfigured", rocky_updates_unconfigured),
        ("Hermes profiles and a colour face", profiles_and_face), ("interpreter mode", interpreter),
        ("diagnostics", diag), ("camera.capture", camera), ("new session (Ctrl+N)", new_session),
        ("acoustic loop: speaker to app microphone to hub", acoustic_mic),
        ("acoustic loop: hub to app speaker to microphone", acoustic_speaker),
        ("device sensors, backlight", device_hardware), ("screen timeout and wake", screen_sleep),
        ("infrared send and learn", ir_loop), ("camera preview", camera_preview),
        ("Fn+J screenshot", sysrq_screenshot),
        ("resting clock", resting_clock),
        ("language: German, Chinese and Japanese, each in the build that writes it", language_switch),
        ("reconnect after the host goes away", reconnect),
        ("update over Hermes (probation, confirm)", update_over_hermes),
        ("the app's log (diag)", device_log),
    ]
    for name, fn in steps:
        if args.only and not any(o in name for o in args.only):
            continue
        await run.step(name, fn)


def make_mic_wav(path: Path, rate: int = 16000):
    """Two seconds of a voice-band chirp, loud enough for the VAD."""
    frames = bytearray()
    n = rate * 2
    for i in range(n):
        t = i / rate
        f = 300 + 400 * t
        frames += struct.pack("<h", int((500 if t < 0.9 else 24000) * math.sin(2 * math.pi * f * t)))
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(frames))


def make_silence_wav(path: Path, rate: int = 16000, seconds: float = 3.0):
    """Deterministic zeroed PCM16 mono silence for held-SPACE silence regression."""
    n = int(rate * seconds)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"\x00\x00" * n)


def make_face_home(path: Path):
    """A Hermes profile home with an avatar (our own picture, not the mascot)."""
    from PIL import Image, ImageDraw
    (path / "assets").mkdir(parents=True, exist_ok=True)  # where Hermes keeps a profile's avatar
    img = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([28, 28, 228, 228], fill=(70, 120, 210, 255))
    d.ellipse([80, 90, 110, 120], fill=(255, 255, 255, 255))
    d.ellipse([146, 90, 176, 120], fill=(255, 255, 255, 255))
    d.arc([78, 120, 178, 200], 20, 160, fill=(255, 255, 255, 255), width=8)
    img.save(path / "assets" / "avatar.png")


async def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default=str(ROOT / "build/lead/hermes-gadget"))
    ap.add_argument("--out", default=str(ROOT / "docs/screenshots/host"))
    ap.add_argument("--work", default=str(ROOT / "build/e2e"))
    ap.add_argument("--target", default="local")
    ap.add_argument("--listen", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--remote-dir", default="")
    ap.add_argument("--remote-sock", default="")
    ap.add_argument("--start-cmd", default="")
    ap.add_argument("--stop-cmd", default="")
    ap.add_argument("--direct", default="", help="start this binary on the device over SSH with its own "
                    "configuration and state under --remote-dir/.. (the user's stay untouched); keys through "
                    "the control socket")
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--report", default="")
    ap.add_argument("--update-image", default="")
    ap.add_argument("--update-version", default="0.1.1")
    ap.add_argument("--language", default="", help="run in this screen language (local target): en, es, de, zh, ja")
    args = ap.parse_args()

    out = Path(args.out)
    work = Path(args.work).resolve()
    global WORK
    WORK = work
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    out.mkdir(parents=True, exist_ok=True)
    mic = work / "mic.wav"
    make_mic_wav(mic)
    face_home = work / "profile-ops"
    make_face_home(face_home)

    brain = Recorder(face_home=face_home)
    hub = DeviceHub(DeviceStore(work / "hub-state"), brain, host=args.listen, port=args.port, path="/gadget")
    brain.hub = hub
    await hub.start()
    port = hub.bound_port
    hub.port = port  # a restart (the reconnect step) must come back on the same port
    url = f"ws://{args.listen}:{port}/gadget"
    print(f"hub on {url}")
    if args.target == "local":
        target = LocalTarget(Path(args.binary), work, url, mic, args.language)
    else:
        dest = args.target.split(":", 1)[1]
        if args.direct:
            base = args.remote_dir.rsplit("/", 1)[0]
            cfg, state = f"{base}/e2e-config.json", f"{base}/e2e-state"
            conf = json.dumps({"server": url, "name": "E2E CardputerZero", "keyboard": "none",
                               "screenshot_dir": f"{base}/screenshots", "updates": "hermes",
                               "update_dir": f"{state}/updates"})
            start = (f"rm -rf {state}; mkdir -p {state} {base}/screenshots && printf '%s' {shlex.quote(conf)} > {cfg} && "
                     f"(setsid {args.direct} --config {cfg} --state-dir {state} > {base}/e2e-app.log 2>&1 < /dev/null &)")
            target = SshTarget(dest, f"{state}/control.sock", args.remote_dir, start_cmd=start, stop_cmd="",
                               binary=args.direct, real_keys=False)
        else:
            target = SshTarget(dest, args.remote_sock, args.remote_dir,
                               start_cmd=args.start_cmd.replace("{url}", url), stop_cmd=args.stop_cmd)
    run = Run(target, hub, brain, out)
    rss = {}
    try:
        await asyncio.to_thread(target.start)
        rss["start"] = await asyncio.to_thread(target.rss_kb)
        await scenario(run, args)
        rss["end"] = await asyncio.to_thread(target.rss_kb)
    finally:
        await asyncio.to_thread(target.stop)
        await hub.stop()
    ok = sum(1 for r in run.results if r[1])
    print(f"\n{ok} of {len(run.results)} steps passed; RSS kB {rss}")
    for i, wav in enumerate(brain.utterance_wavs):
        (work / f"utterance-{i}.wav").write_bytes(wav)
    if args.report:
        Path(args.report).write_text(json.dumps({"results": run.results, "rss_kb": rss}, indent=2))
    return 0 if ok == len(run.results) else 1


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
