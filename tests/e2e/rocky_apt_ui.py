"""Exercise the installed ARM64 updater UI in an enrolled, disposable PRoot tree."""
import argparse
import asyncio
import json
import os
from pathlib import Path
import re
import socketserver
import subprocess
import threading
import time

from e2e import LocalTarget, Recorder, Run, make_mic_wav
from hermes_gadget_plugin.hub import DeviceHub
from hermes_gadget_plugin.store import DeviceStore


class SandboxTarget(LocalTarget):
    def __init__(self, root, proot, work, server, mic):
        super().__init__(Path('/usr/bin/hermes-gadget'), work, server, mic)
        self.native = [str(proot), '-0', '-r', str(root), '-w', '/', '-b', '/dev/null', '-b', '/dev/urandom']
        self.base = self.native + ['-q', str(root / 'usr/bin/qemu-aarch64'), '-b', f'{work}:{work}']
        self.env = dict(os.environ, TMPDIR='/tmp', HOME='/root', LC_ALL='C')

    def version(self):
        return subprocess.check_output(
            self.native + ['/usr/bin/dpkg-query', '-W', '-f=${Version}', 'hermes-gadget:arm64'],
            text=True, timeout=15, env=self.env).strip()

    def start(self):
        self.proc = subprocess.Popen(self.base + [str(self.binary), '--config', str(self.config)],
                                     stdout=self.log, stderr=subprocess.STDOUT, env=self.env)
        for _ in range(400):
            if self.sock.exists():
                return
            if self.proc.poll() is not None:
                break
            time.sleep(0.05)
        raise RuntimeError(f'control socket did not start; see {self.work / "app.log"}')

    def start_apt_bridge(self):
        """Run real APT in the same root without PRoot's mixed-arch HTTPS crash."""
        path = self.work / 'apt.sock'
        helper = '/usr/lib/hermes-gadget/rocky-apt'
        target = self

        class Handler(socketserver.StreamRequestHandler):
            def handle(self):
                args = json.loads(self.rfile.readline(256))
                if args != ['check'] and not (isinstance(args, list) and len(args) == 2 and
                        args[0] == 'install' and isinstance(args[1], str) and
                        re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+\+rocky[1-9][0-9]*', args[1])):
                    raise ValueError('unauthorized test command')
                res = subprocess.run(target.native + [helper, *args], env=target.env, timeout=100,
                                     text=True, capture_output=True, check=False)
                with (target.work / 'apt.log').open('a') as trace:
                    trace.write(f'{args!r} -> {res.returncode}\n{res.stderr}')
                self.wfile.write(json.dumps([res.returncode, res.stdout, res.stderr]).encode() + b'\n')

        shim = self.work / 'apt-ui-relay'
        shim.write_text('#!/usr/bin/python3\nimport json, socket, sys\n'
                        'with socket.socket(socket.AF_UNIX) as s:\n'
                        f'    s.connect({str(path)!r})\n'
                        '    s.sendall(json.dumps(sys.argv[1:]).encode()+b"\\n")\n'
                        '    rc, out, err = json.load(s.makefile())\n'
                        '    print(out,end=""); print(err,end="",file=sys.stderr)\n'
                        'sys.exit(rc)\n')
        shim.chmod(0o755)
        self.base += ['-b', f'{shim}:{helper}']
        bridge = socketserver.UnixStreamServer(str(path), Handler)
        threading.Thread(target=bridge.serve_forever, daemon=True).start()
        return bridge


async def trial(args):
    args.work.mkdir(mode=0o700, exist_ok=False)
    if len(os.fsencode(str(args.work / 'state/control.sock'))) >= 100:
        raise ValueError('choose a shorter absolute --work path for the Unix socket')
    shots = args.work / 'shots'
    shots.mkdir()
    mic = args.work / 'mic.wav'
    make_mic_wav(mic)
    brain = Recorder()
    hub = DeviceHub(DeviceStore(args.work / 'hub-state'), brain, host='127.0.0.1', port=0, path='/gadget')
    brain.hub = hub
    await hub.start()
    target = SandboxTarget(args.root, args.proot, args.work, f'ws://127.0.0.1:{hub.bound_port}/gadget', mic)
    run = Run(target, hub, brain, shots)
    bridge = target.start_apt_bridge() if args.native_apt_bridge else None
    log = lambda: (args.work / 'app.log').read_text(errors='replace')
    try:
        assert target.version() == args.base_version
        await asyncio.to_thread(target.start)
        await run.wait_screen('pairing', timeout=30)
        code = run.status().get('pairing_code')
        assert code and await brain.approve(code), 'initial pairing failed'
        await run.wait_screen('ready', timeout=30)
        config_before = target.config.read_bytes()
        state = target.state / 'device.json'
        state_before = state.read_bytes()
        await run.key('F2')
        await run.shot('menu')
        await run.key('5')
        await run.until(lambda: 'apt available ' + args.target_version in log(), timeout=80, what='signed update candidate')
        await run.shot('available')
        await run.key('2')
        await run.shot('confirm')
        assert target.version() == args.base_version, 'updated before confirmation'
        await run.key('ESC')
        assert target.version() == args.base_version and 'apt installed' not in log(), 'cancel installed update'
        await run.key('2')
        await run.key('ENTER')
        await run.until(lambda: 'apt installed ' + args.target_version in log(), timeout=120, what='signed upgrade')
        assert target.version() == args.target_version
        await run.shot('installed')
        assert target.config.read_bytes() == config_before and state.read_bytes() == state_before
        await run.key('2')
        await run.until(lambda: 'starting again' in log(), timeout=15, what='restart request')
        end = time.monotonic() + 35
        while time.monotonic() < end:
            try:
                st = run.status()
                if st.get('paired') and st.get('screen') == 'ready':
                    break
            except OSError:
                pass
            await asyncio.sleep(0.2)
        else:
            raise AssertionError('relaunch did not return to paired Ready')
        assert target.config.read_bytes() == config_before and state.read_bytes() == state_before
        await run.key('F2')
        await run.key('5')
        await run.until(lambda: 'apt current' in log(), timeout=80, what='post-relaunch APT check')
        await run.shot('up-to-date')
        print(f'PASS: {args.base_version} -> {args.target_version}; cancel preserved package, explicit install and restart worked, pairing/settings unchanged, current after restart. Screenshots: {shots}')
    finally:
        await asyncio.to_thread(target.stop)
        if bridge:
            await asyncio.to_thread(bridge.shutdown)
            bridge.server_close()
        await hub.stop()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('root', 'proot', 'work'):
        p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--base-version', required=True)
    p.add_argument('--target-version', required=True)
    p.add_argument('--native-apt-bridge', action='store_true')
    args = p.parse_args()
    args.root = args.root.resolve(strict=True)
    args.proot = args.proot.resolve(strict=True)
    if not args.work.is_absolute() or args.root == Path('/') or not (args.root / 'usr/bin/qemu-aarch64').is_file():
        p.error('requires disposable Debian/PRoot root and a fresh absolute --work path')
    asyncio.run(trial(args))


if __name__ == '__main__':
    main()
