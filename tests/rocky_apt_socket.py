"""Linux stdlib integration tests for the Rocky APT Unix socket broker path.

Compiles a minimal C++17 probe against the real
src/port/rocky_apt_process.hpp (cz::detail::rocky_apt_broker_check_path) and
exercises:
  1. End-to-end CURRENT and AVAILABLE replies over a disposable AF_UNIX socket
     hosted by `systemd-socket-activate --inetd --accept` running a disposable
     copy of packaging/rocky-apt-check-host with its unique fixed helper path
     substituted to a temporary mock helper.
  2. Fail-closed handling of invalid/malformed/oversize broker replies (both
     through the wrapper and directly via a disposable Python AF_UNIX listener).
  3. Idle peer timeout enforcement with short connect/total deadlines.
  4. Proof that the client sends zero bytes on the Unix socket.

No host services are enabled or modified and no sudo is used; all sockets,
binaries, and mock helpers live in temporary directories cleaned up on exit.

Usage:
    python3 -I tests/rocky_apt_socket.py
"""

from __future__ import annotations

import base64
import contextlib
import json
import os
import re
import shlex
import shutil
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from typing import Callable, Iterator

ROOT = Path(__file__).resolve().parents[1]
SRC_DIR = ROOT / "src"
HEADER_SRC = SRC_DIR / "port" / "rocky_apt_process.hpp"
WRAPPER_SRC = ROOT / "packaging" / "rocky-apt-check-host"
HELPER_ABS_PATH = "/usr/lib/hermes-gadget/rocky-apt"
HELPER_PATH_RE = re.compile(r"/usr/lib/hermes-gadget/rocky-apt(?![A-Za-z0-9._/-])")

PROBE_CPP = r"""
#include "port/rocky_apt_process.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

const char* state_name(cz::RockyAptResult::State s) {
    switch (s) {
        case cz::RockyAptResult::State::Current:
            return "Current";
        case cz::RockyAptResult::State::Available:
            return "Available";
        case cz::RockyAptResult::State::NotEnrolled:
            return "NotEnrolled";
        case cz::RockyAptResult::State::Error:
            return "Error";
        case cz::RockyAptResult::State::Installed:
            return "Installed";
    }
    return "Unknown";
}

void print_json_string(const std::string& s) {
    std::putchar('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':
                std::fputs("\\\"", stdout);
                break;
            case '\\':
                std::fputs("\\\\", stdout);
                break;
            case '\b':
                std::fputs("\\b", stdout);
                break;
            case '\f':
                std::fputs("\\f", stdout);
                break;
            case '\n':
                std::fputs("\\n", stdout);
                break;
            case '\r':
                std::fputs("\\r", stdout);
                break;
            case '\t':
                std::fputs("\\t", stdout);
                break;
            default:
                if (c < 0x20 || c >= 0x7f) {
                    std::printf("\\u%04x", static_cast<unsigned int>(c));
                } else {
                    std::putchar(static_cast<int>(c));
                }
                break;
        }
    }
    std::putchar('"');
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr,
                     "usage: %s <socket_path> <connect_timeout_ms> <total_timeout_ms>\n",
                     argc > 0 ? argv[0] : "rocky_apt_probe");
        return 2;
    }

    const char* socket_path = argv[1];
    const int connect_timeout_ms = std::atoi(argv[2]);
    const int total_timeout_ms = std::atoi(argv[3]);

    const cz::RockyAptResult res = cz::detail::rocky_apt_broker_check_path(
        socket_path, connect_timeout_ms, total_timeout_ms);

    std::fputs("{\"state\":", stdout);
    print_json_string(state_name(res.state));
    std::fputs(",\"version\":", stdout);
    print_json_string(res.version);
    std::fputs(",\"error_stage\":", stdout);
    print_json_string(res.error_stage);
    std::printf(",\"broker_check_only\":%s}\n", res.broker_check_only ? "true" : "false");
    return 0;
}
"""


def substitute_unique_helper_path(wrapper_text: str, replacement: str) -> str:
    """Replace the single executable occurrence of HELPER_ABS_PATH."""
    lines = wrapper_text.splitlines(keepends=True)
    match_count = 0
    out_lines: list[str] = []

    for line in lines:
        if line.lstrip().startswith("#"):
            out_lines.append(line)
            continue
        hits = len(HELPER_PATH_RE.findall(line))
        if hits:
            match_count += hits
            out_lines.append(HELPER_PATH_RE.sub(lambda _: replacement, line))
        else:
            out_lines.append(line)

    if match_count != 1:
        raise AssertionError(
            f"expected exactly 1 executable reference to {HELPER_ABS_PATH!r} "
            f"in {WRAPPER_SRC.name}, found {match_count}"
        )
    return "".join(out_lines)


def _write_stub(
    tmp_dir: Path, stdout: bytes, stderr: bytes, exit_code: int
) -> tuple[Path, Path]:
    scenario_path = tmp_dir / "scenario.json"
    log_path = tmp_dir / "invocations.jsonl"
    stub_py = tmp_dir / "stub_impl.py"
    stub_sh = tmp_dir / "rocky-apt-stub"

    scenario = {
        "stdout_b64": base64.b64encode(stdout).decode("ascii"),
        "stderr_b64": base64.b64encode(stderr).decode("ascii"),
        "exit_code": exit_code,
    }
    scenario_path.write_text(json.dumps(scenario), encoding="utf-8")

    stub_py.write_text(
        "\n".join(
            [
                "import base64",
                "import json",
                "import sys",
                "from pathlib import Path",
                f"SCENARIO = Path({str(scenario_path)!r})",
                f"LOG = Path({str(log_path)!r})",
                'with LOG.open("a", encoding="utf-8") as fh:',
                '    fh.write(json.dumps({"argv": sys.argv[1:]}) + "\\n")',
                'data = json.loads(SCENARIO.read_text(encoding="utf-8"))',
                'out = base64.b64decode(data["stdout_b64"])',
                'err = base64.b64decode(data["stderr_b64"])',
                "if out:",
                "    try:",
                "        sys.stdout.buffer.write(out)",
                "        sys.stdout.buffer.flush()",
                "    except BrokenPipeError:",
                "        pass",
                "if err:",
                "    try:",
                "        sys.stderr.buffer.write(err)",
                "        sys.stderr.buffer.flush()",
                "    except BrokenPipeError:",
                "        pass",
                'sys.exit(int(data["exit_code"]))',
            ]
        )
        + "\n",
        encoding="utf-8",
    )

    stub_sh.write_text(
        f"#!/bin/sh\nexec {shlex.quote(sys.executable)} -I {shlex.quote(str(stub_py))} \"$@\"\n",
        encoding="utf-8",
    )
    os.chmod(stub_sh, 0o755)
    return stub_sh, log_path


def _read_invocations(log_path: Path) -> list[list[str]]:
    if not log_path.exists():
        return []
    invocations: list[list[str]] = []
    for raw in log_path.read_text(encoding="utf-8").splitlines():
        if raw.strip():
            invocations.append(json.loads(raw)["argv"])
    return invocations


def _find_cxx_cmd() -> list[str]:
    env_cxx = os.environ.get("CXX", "").strip()
    if env_cxx:
        parts = shlex.split(env_cxx)
        if parts and shutil.which(parts[0]):
            return parts
    for cand in ("c++", "g++", "clang++"):
        found = shutil.which(cand)
        if found:
            return [found]
    raise RuntimeError("No C++ compiler found (checked $CXX, c++, g++, clang++)")


def _find_systemd_socket_activate() -> str:
    for cand in (
        "systemd-socket-activate",
        "/usr/bin/systemd-socket-activate",
        "/bin/systemd-socket-activate",
    ):
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError("systemd-socket-activate not found in PATH or /usr/bin")


@contextlib.contextmanager
def _short_tempdir(prefix: str = "ras-") -> Iterator[Path]:
    """Create a temp dir whose child socket path fits comfortably in sun_path."""
    base = tempfile.gettempdir()
    if len(base.encode("utf-8")) > 60 and Path("/tmp").is_dir():
        base = "/tmp"
    with tempfile.TemporaryDirectory(prefix=prefix, dir=base) as tmp:
        yield Path(tmp)


@contextlib.contextmanager
def _systemd_socket_activate(
    socket_path: Path,
    wrapper_path: Path,
    log_path: Path,
) -> Iterator[subprocess.Popen[bytes]]:
    activate_bin = _find_systemd_socket_activate()
    env = os.environ.copy()
    for var in ("SSH_ORIGINAL_COMMAND", "LISTEN_FDS", "LISTEN_PID", "LISTEN_FDNAMES"):
        env.pop(var, None)

    with log_path.open("wb") as log_fh:
        proc = subprocess.Popen(
            [
                activate_bin,
                f"--listen={socket_path}",
                "--inetd",
                "--accept",
                "--",
                str(wrapper_path),
            ],
            stdin=subprocess.DEVNULL,
            stdout=log_fh,
            stderr=subprocess.STDOUT,
            env=env,
            start_new_session=True,
        )

    try:
        deadline = time.monotonic() + 5.0
        ready = False
        sock_seen_at: float | None = None
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                log_text = log_path.read_text(encoding="utf-8", errors="replace")
                raise AssertionError(
                    f"systemd-socket-activate exited early (rc={proc.returncode}): {log_text}"
                )
            try:
                st = os.lstat(socket_path)
                is_sock = stat.S_ISSOCK(st.st_mode)
            except FileNotFoundError:
                is_sock = False

            if is_sock:
                if sock_seen_at is None:
                    sock_seen_at = time.monotonic()
                log_text = log_path.read_text(encoding="utf-8", errors="replace")
                if "Listening on" in log_text or (time.monotonic() - sock_seen_at) >= 0.05:
                    ready = True
                    break
            time.sleep(0.01)

        if not ready:
            log_text = log_path.read_text(encoding="utf-8", errors="replace")
            raise AssertionError(f"timed out waiting for socket {socket_path}: {log_text}")

        yield proc
    finally:
        if proc.poll() is None:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                proc.wait(timeout=3.0)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait(timeout=3.0)


class _UnixScriptedServer:
    """Disposable AF_UNIX SOCK_STREAM listener for invalid/idle/no-client-data cases."""

    def __init__(
        self,
        socket_path: Path,
        handler: Callable[[socket.socket, threading.Event], None],
    ) -> None:
        self._handler = handler
        self._stop = threading.Event()
        self._error: BaseException | None = None
        self._sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self._sock.bind(str(socket_path))
        self._sock.listen(4)
        self._sock.settimeout(0.05)
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def _serve(self) -> None:
        while not self._stop.is_set():
            try:
                conn, _ = self._sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            with conn:
                try:
                    self._handler(conn, self._stop)
                except BaseException as exc:  # pragma: no cover - surfaced on exit
                    self._error = exc
                    break

    def __enter__(self) -> _UnixScriptedServer:
        self._thread.start()
        return self

    def __exit__(self, exc_type: object, exc: object, tb: object) -> None:
        self._stop.set()
        try:
            self._sock.close()
        except OSError:
            pass
        self._thread.join(timeout=3.0)
        if exc_type is None and self._error is not None:
            raise self._error


@unittest.skipUnless(sys.platform == "linux", "Linux-only Unix socket integration test")
class TestRockyAptSocketIntegration(unittest.TestCase):
    _build_dir: tempfile.TemporaryDirectory[str]
    _probe_bin: Path

    @classmethod
    def setUpClass(cls) -> None:
        if not HEADER_SRC.is_file():
            raise AssertionError(f"missing header: {HEADER_SRC}")
        if not WRAPPER_SRC.is_file():
            raise AssertionError(f"missing wrapper: {WRAPPER_SRC}")

        cls._build_dir = tempfile.TemporaryDirectory(prefix="rocky-apt-probe-")
        build_path = Path(cls._build_dir.name)
        probe_src = build_path / "probe.cpp"
        probe_bin = build_path / "probe"
        probe_src.write_text(PROBE_CPP, encoding="utf-8")

        cxx_cmd = _find_cxx_cmd()
        compile_cmd = [
            *cxx_cmd,
            "-std=c++17",
            "-Wall",
            "-Wextra",
            f"-I{SRC_DIR}",
            str(probe_src),
            "-o",
            str(probe_bin),
        ]
        res = subprocess.run(
            compile_cmd,
            stdin=subprocess.DEVNULL,
            capture_output=True,
            text=True,
            timeout=30.0,
            check=False,
        )
        if res.returncode != 0:
            cls._build_dir.cleanup()
            raise AssertionError(
                f"failed to compile C++ probe ({compile_cmd}):\n"
                f"stdout:\n{res.stdout}\nstderr:\n{res.stderr}"
            )
        cls._probe_bin = probe_bin

    @classmethod
    def tearDownClass(cls) -> None:
        cls._build_dir.cleanup()

    def _run_probe(
        self,
        socket_path: Path,
        *,
        connect_timeout_ms: int = 1000,
        total_timeout_ms: int = 3000,
        subprocess_timeout: float = 5.0,
    ) -> dict[str, object]:
        proc = subprocess.run(
            [
                str(self._probe_bin),
                str(socket_path),
                str(connect_timeout_ms),
                str(total_timeout_ms),
            ],
            stdin=subprocess.DEVNULL,
            capture_output=True,
            text=True,
            timeout=subprocess_timeout,
            check=False,
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"probe exited with {proc.returncode}; stderr={proc.stderr!r}",
        )
        self.assertEqual(proc.stderr, "")
        return json.loads(proc.stdout)

    def _run_via_socket_activate(
        self,
        *,
        helper_stdout: bytes,
        helper_stderr: bytes = b"",
        helper_exit_code: int = 0,
        connect_timeout_ms: int = 1000,
        total_timeout_ms: int = 3000,
    ) -> tuple[dict[str, object], list[list[str]]]:
        wrapper_text = WRAPPER_SRC.read_text(encoding="utf-8")
        with _short_tempdir("ras-") as tmp_dir:
            stub_path, inv_log = _write_stub(
                tmp_dir, helper_stdout, helper_stderr, helper_exit_code
            )
            disposable_wrapper = tmp_dir / "rocky-apt-check-host"
            disposable_wrapper.write_text(
                substitute_unique_helper_path(wrapper_text, str(stub_path)),
                encoding="utf-8",
            )
            os.chmod(disposable_wrapper, 0o755)

            sock_path = tmp_dir / "check.sock"
            activate_log = tmp_dir / "activate.log"
            with _systemd_socket_activate(sock_path, disposable_wrapper, activate_log):
                result = self._run_probe(
                    sock_path,
                    connect_timeout_ms=connect_timeout_ms,
                    total_timeout_ms=total_timeout_ms,
                )
            return result, _read_invocations(inv_log)

    def test_socket_activate_current(self) -> None:
        result, invocations = self._run_via_socket_activate(
            helper_stdout=b"CURRENT\n",
            helper_stderr=b"rocky-apt: private diagnostic\n",
            helper_exit_code=0,
        )
        self.assertEqual(result["state"], "Current")
        self.assertEqual(result["version"], "")
        self.assertEqual(result["error_stage"], "")
        self.assertIs(result["broker_check_only"], True)
        self.assertEqual(invocations, [["check"]])

    def test_socket_activate_available(self) -> None:
        result, invocations = self._run_via_socket_activate(
            helper_stdout=b"AVAILABLE 0.1.6+rocky1\n",
            helper_stderr=b"rocky-apt: private diagnostic\n",
            helper_exit_code=0,
        )
        self.assertEqual(result["state"], "Available")
        self.assertEqual(result["version"], "0.1.6+rocky1")
        self.assertEqual(result["error_stage"], "")
        self.assertIs(result["broker_check_only"], True)
        self.assertEqual(invocations, [["check"]])

    def test_socket_activate_invalid_helper_output_fails_closed(self) -> None:
        result, invocations = self._run_via_socket_activate(
            helper_stdout=b"AVAILABLE 0.1.6+rocky0\n",
            helper_exit_code=0,
        )
        self.assertEqual(result["state"], "Error")
        self.assertEqual(result["version"], "")
        self.assertEqual(result["error_stage"], "host check failed (use CPZ terminal)")
        self.assertIs(result["broker_check_only"], True)
        self.assertEqual(invocations, [["check"]])

    def test_invalid_broker_responses_fail_closed(self) -> None:
        invalid_payloads = (
            ("empty_eof", b""),
            ("garbage", b"GARBAGE\n"),
            ("check_failed", b"CHECK_FAILED\n"),
            ("non_canonical_version", b"AVAILABLE 0.1.6\n"),
            ("trailing_junk", b"AVAILABLE 0.1.6+rocky1 extra\n"),
            ("multiline", b"CURRENT\nCURRENT\n"),
            ("crlf", b"CURRENT\r\n"),
            ("oversize", b"A" * 200 + b"\n"),
        )
        for label, payload in invalid_payloads:
            with self.subTest(case=label):
                with _short_tempdir("ras-") as tmp_dir:
                    sock_path = tmp_dir / "invalid.sock"

                    def send_invalid(
                        conn: socket.socket, _stop: threading.Event, data: bytes = payload
                    ) -> None:
                        if data:
                            try:
                                conn.sendall(data)
                            except (BrokenPipeError, ConnectionResetError):
                                pass

                    with _UnixScriptedServer(sock_path, send_invalid):
                        result = self._run_probe(
                            sock_path,
                            connect_timeout_ms=500,
                            total_timeout_ms=1000,
                        )

                    self.assertEqual(result["state"], "Error")
                    self.assertEqual(result["version"], "")
                    self.assertEqual(
                        result["error_stage"], "host check failed (use CPZ terminal)"
                    )
                    self.assertIs(result["broker_check_only"], True)

    def test_idle_peer_timeout_and_no_client_data(self) -> None:
        peer_info: dict[str, object] = {
            "accepted": False,
            "client_bytes": bytearray(),
            "saw_eof": False,
        }

        def idle_peer(conn: socket.socket, _stop: threading.Event) -> None:
            peer_info["accepted"] = True
            conn.settimeout(0.05)
            deadline = time.monotonic() + 3.0
            while time.monotonic() < deadline:
                try:
                    chunk = conn.recv(4096)
                except socket.timeout:
                    continue
                except ConnectionResetError:
                    peer_info["saw_eof"] = True
                    break
                if chunk == b"":
                    peer_info["saw_eof"] = True
                    break
                assert isinstance(peer_info["client_bytes"], bytearray)
                peer_info["client_bytes"].extend(chunk)

        with _short_tempdir("ras-") as tmp_dir:
            sock_path = tmp_dir / "idle.sock"
            with _UnixScriptedServer(sock_path, idle_peer):
                t0 = time.monotonic()
                result = self._run_probe(
                    sock_path,
                    connect_timeout_ms=300,
                    total_timeout_ms=300,
                    subprocess_timeout=4.0,
                )
                elapsed = time.monotonic() - t0

        self.assertEqual(result["state"], "Error")
        self.assertEqual(result["version"], "")
        self.assertEqual(
            result["error_stage"], "host check timed out (use CPZ terminal)"
        )
        self.assertIs(result["broker_check_only"], True)
        self.assertGreaterEqual(elapsed, 0.20)
        self.assertLess(elapsed, 2.5)
        self.assertIs(peer_info["accepted"], True)
        self.assertIs(peer_info["saw_eof"], True)
        self.assertEqual(bytes(peer_info["client_bytes"]), b"")

    def test_no_client_data_on_valid_reply(self) -> None:
        peer_info: dict[str, object] = {
            "accepted": False,
            "pre_reply_bytes": bytearray(),
            "post_reply_bytes": bytearray(),
            "saw_eof": False,
        }

        def reply_and_verify_silence(conn: socket.socket, _stop: threading.Event) -> None:
            peer_info["accepted"] = True
            conn.settimeout(0.15)
            try:
                early = conn.recv(4096)
                if early:
                    assert isinstance(peer_info["pre_reply_bytes"], bytearray)
                    peer_info["pre_reply_bytes"].extend(early)
            except socket.timeout:
                pass

            conn.sendall(b"CURRENT\n")
            conn.shutdown(socket.SHUT_WR)

            conn.settimeout(0.05)
            deadline = time.monotonic() + 2.0
            while time.monotonic() < deadline:
                try:
                    chunk = conn.recv(4096)
                except socket.timeout:
                    continue
                except ConnectionResetError:
                    peer_info["saw_eof"] = True
                    break
                if chunk == b"":
                    peer_info["saw_eof"] = True
                    break
                assert isinstance(peer_info["post_reply_bytes"], bytearray)
                peer_info["post_reply_bytes"].extend(chunk)

        with _short_tempdir("ras-") as tmp_dir:
            sock_path = tmp_dir / "silence.sock"
            with _UnixScriptedServer(sock_path, reply_and_verify_silence):
                result = self._run_probe(
                    sock_path,
                    connect_timeout_ms=500,
                    total_timeout_ms=2000,
                )

        self.assertEqual(result["state"], "Current")
        self.assertEqual(result["version"], "")
        self.assertEqual(result["error_stage"], "")
        self.assertIs(result["broker_check_only"], True)
        self.assertIs(peer_info["accepted"], True)
        self.assertIs(peer_info["saw_eof"], True)
        self.assertEqual(bytes(peer_info["pre_reply_bytes"]), b"")
        self.assertEqual(bytes(peer_info["post_reply_bytes"]), b"")


if __name__ == "__main__":
    unittest.main()
