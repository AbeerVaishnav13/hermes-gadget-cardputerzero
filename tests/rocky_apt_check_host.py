"""Stdlib regression tests for packaging/rocky-apt-check-host.

Runs a disposable copy of packaging/rocky-apt-check-host with its unique fixed
absolute helper path (/usr/lib/hermes-gadget/rocky-apt) substituted to a temp
test stub, and verifies the wrapper's wire protocol and security invariants:

    CURRENT
    AVAILABLE <x.y.z+rockyN>
    NOT_ENROLLED
    CHECK_FAILED

Usage:
    python3 -I tests/rocky_apt_check_host.py
"""

from __future__ import annotations

import base64
import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WRAPPER_SRC = ROOT / "packaging" / "rocky-apt-check-host"
HELPER_ABS_PATH = "/usr/lib/hermes-gadget/rocky-apt"
HELPER_PATH_RE = re.compile(r"/usr/lib/hermes-gadget/rocky-apt(?![A-Za-z0-9._/-])")
TIMEOUT_SECONDS = 5.0


def substitute_unique_helper_path(wrapper_text: str, replacement: str) -> str:
    """Replace the single executable occurrence of HELPER_ABS_PATH.

    Fails with AssertionError if the fixed absolute helper path does not appear
    uniquely (0 or >1 times) in non-comment lines.
    """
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


def _write_stub(tmp_dir: Path, stdout: bytes, stderr: bytes, exit_code: int) -> tuple[Path, Path]:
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


class TestSubstitutionGuard(unittest.TestCase):
    def test_requires_unique_helper_path(self) -> None:
        with self.assertRaises(AssertionError):
            substitute_unique_helper_path("#!/bin/sh\necho CURRENT\n", "/tmp/stub")

        dup = (
            "#!/bin/sh\n"
            f'A="{HELPER_ABS_PATH}"\n'
            f'B="{HELPER_ABS_PATH}"\n'
        )
        with self.assertRaises(AssertionError):
            substitute_unique_helper_path(dup, "/tmp/stub")

        single = (
            "#!/bin/sh\n"
            f"# comment mentioning {HELPER_ABS_PATH}\n"
            f'readonly HELPER="{HELPER_ABS_PATH}"\n'
        )
        replaced = substitute_unique_helper_path(single, "/tmp/stub")
        self.assertIn('readonly HELPER="/tmp/stub"', replaced)
        self.assertIn(f"# comment mentioning {HELPER_ABS_PATH}", replaced)


class TestRockyAptCheckHost(unittest.TestCase):
    def _run_wrapper(
        self,
        *,
        stdout: bytes = b"",
        stderr: bytes = b"",
        exit_code: int = 0,
        args: tuple[str, ...] = (),
        extra_env: dict[str, str] | None = None,
    ) -> tuple[subprocess.CompletedProcess[bytes], list[list[str]]]:
        self.assertTrue(
            WRAPPER_SRC.is_file(),
            f"missing prerequisite wrapper: {WRAPPER_SRC}",
        )
        wrapper_text = WRAPPER_SRC.read_text(encoding="utf-8")

        with tempfile.TemporaryDirectory(prefix="rocky-apt-check-host-") as tmp:
            tmp_dir = Path(tmp)
            stub_path, log_path = _write_stub(tmp_dir, stdout, stderr, exit_code)
            disposable_wrapper = tmp_dir / "rocky-apt-check-host"
            disposable_wrapper.write_text(
                substitute_unique_helper_path(wrapper_text, str(stub_path)),
                encoding="utf-8",
            )
            os.chmod(disposable_wrapper, 0o755)

            env = os.environ.copy()
            env.pop("SSH_ORIGINAL_COMMAND", None)
            if extra_env:
                env.update(extra_env)

            proc = subprocess.run(
                [str(disposable_wrapper), *args],
                stdin=subprocess.DEVNULL,
                capture_output=True,
                timeout=TIMEOUT_SECONDS,
                env=env,
                check=False,
            )
            invocations = _read_invocations(log_path)
            return proc, invocations

    def test_fixed_check_verb_and_current(self) -> None:
        proc, invocations = self._run_wrapper(stdout=b"CURRENT\n", exit_code=0)
        self.assertEqual(proc.returncode, 0)
        self.assertEqual(proc.stdout, b"CURRENT\n")
        self.assertEqual(proc.stderr, b"")
        self.assertEqual(invocations, [["check"]])

    def test_valid_available_versions(self) -> None:
        for version in ("0.1.6+rocky1", "1.2.3+rocky42", "10.20.30+rocky100"):
            with self.subTest(version=version):
                expected = f"AVAILABLE {version}\n".encode("ascii")
                proc, invocations = self._run_wrapper(stdout=expected, exit_code=0)
                self.assertEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, expected)
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_not_enrolled(self) -> None:
        proc, invocations = self._run_wrapper(
            stdout=b"",
            stderr=b"rocky-apt: not enrolled: missing /etc/apt/sources.list.d/rocky-cpz-staging.list\n",
            exit_code=3,
        )
        self.assertIn(proc.returncode, (0, 3))
        self.assertEqual(proc.stdout, b"NOT_ENROLLED\n")
        self.assertEqual(proc.stderr, b"")
        self.assertEqual(invocations, [["check"]])

    def test_no_argument_forwarding_and_no_install(self) -> None:
        arg_cases = (
            ("install", "0.1.6+rocky1"),
            ("check", "extra"),
            ("--help",),
            ("-c", "install 0.1.6+rocky1"),
        )
        for args in arg_cases:
            with self.subTest(args=args):
                proc, invocations = self._run_wrapper(
                    stdout=b"CURRENT\n",
                    exit_code=0,
                    args=args,
                )
                self.assertEqual(proc.stderr, b"")
                for argv in invocations:
                    self.assertEqual(argv, ["check"])
                    self.assertNotIn("install", argv)
                if invocations:
                    self.assertEqual(invocations, [["check"]])
                    self.assertEqual(proc.stdout, b"CURRENT\n")
                else:
                    self.assertEqual(proc.stdout, b"CHECK_FAILED\n")

        with self.subTest(env="SSH_ORIGINAL_COMMAND"):
            proc, invocations = self._run_wrapper(
                stdout=b"CURRENT\n",
                exit_code=0,
                extra_env={"SSH_ORIGINAL_COMMAND": "install 0.1.6+rocky1"},
            )
            self.assertEqual(proc.stderr, b"")
            for argv in invocations:
                self.assertEqual(argv, ["check"])
                self.assertNotIn("install", argv)
            if invocations:
                self.assertEqual(invocations, [["check"]])
                self.assertEqual(proc.stdout, b"CURRENT\n")
            else:
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")

    def test_failure_with_valid_stdout_rejected(self) -> None:
        cases = (
            (1, b"CURRENT\n"),
            (1, b"AVAILABLE 0.1.6+rocky1\n"),
            (2, b"CURRENT\n"),
            (127, b"AVAILABLE 0.1.6+rocky1\n"),
        )
        for exit_code, stdout in cases:
            with self.subTest(exit_code=exit_code, stdout=stdout):
                proc, invocations = self._run_wrapper(
                    stdout=stdout,
                    stderr=b"rocky-apt: simulated failure\n",
                    exit_code=exit_code,
                )
                self.assertGreaterEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_malformed_stdout_rejected(self) -> None:
        malformed_cases = (
            b"",
            b"\n",
            b"   \n",
            b"OK\n",
            b"NOT_ENROLLED\n",
            b"AVAILABLE\n",
            b"AVAILABLE \n",
            b"CURRENT extra\n",
            b" CURRENT\n",
            b"CURRENT \n",
            b"AVAILABLE  0.1.6+rocky1\n",
            b"AVAILABLE 0.1.6+rocky1 extra\n",
            b"AVAILABLE 0.1.6\n",
            b"AVAILABLE 0.1.6+rocky0\n",
            b"AVAILABLE 0.1.6+rocky01\n",
            b"AVAILABLE 0.1.6+rocky1;id\n",
            b"AVAILABLE ../0.1.6+rocky1\n",
            b"AVAILABLE 0.1.6+rocky1\r\n",
        )
        for stdout in malformed_cases:
            with self.subTest(stdout=stdout):
                proc, invocations = self._run_wrapper(stdout=stdout, exit_code=0)
                self.assertGreaterEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_multiline_stdout_rejected(self) -> None:
        multiline_cases = (
            b"CURRENT\nCURRENT\n",
            b"CURRENT\nextra\n",
            b"AVAILABLE 0.1.6+rocky1\nEXTRA\n",
            b"banner\nCURRENT\n",
        )
        for stdout in multiline_cases:
            with self.subTest(stdout=stdout):
                proc, invocations = self._run_wrapper(stdout=stdout, exit_code=0)
                self.assertGreaterEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_nul_and_double_trailing_lf_rejected(self) -> None:
        cases = (
            b"CURRENT\x00\n",
            b"CURRENT\n\x00",
            b"\x00CURRENT\n",
            b"AVAILABLE 0.1.6+rocky1\x00\n",
            b"CURRENT\n\n",
            b"AVAILABLE 0.1.6+rocky1\n\n",
        )
        for stdout in cases:
            with self.subTest(stdout=stdout):
                proc, invocations = self._run_wrapper(stdout=stdout, exit_code=0)
                self.assertGreaterEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_oversize_stdout_rejected(self) -> None:
        oversize_cases = (
            b"AVAILABLE 0.1.6+rocky" + (b"1" * 4096) + b"\n",
            (b"A" * 65536) + b"\n",
            b"CURRENT\n" + (b"X" * 65536),
        )
        for idx, stdout in enumerate(oversize_cases):
            with self.subTest(case=idx, size=len(stdout)):
                proc, invocations = self._run_wrapper(stdout=stdout, exit_code=0)
                self.assertGreaterEqual(proc.returncode, 0)
                self.assertEqual(proc.stdout, b"CHECK_FAILED\n")
                self.assertEqual(proc.stderr, b"")
                self.assertEqual(invocations, [["check"]])

    def test_stderr_secrecy(self) -> None:
        secret = b"SECRET_DIAG_9f8e7d6c5b4a https://staging.example.invalid/token"
        stderr_payload = b"rocky-apt: " + secret + b"\n"
        cases = (
            ("current", 0, b"CURRENT\n", b"CURRENT\n"),
            ("available", 0, b"AVAILABLE 0.1.6+rocky1\n", b"AVAILABLE 0.1.6+rocky1\n"),
            ("not_enrolled", 3, b"", b"NOT_ENROLLED\n"),
            ("helper_failed", 1, b"", b"CHECK_FAILED\n"),
            ("malformed", 0, b"GARBAGE\n", b"CHECK_FAILED\n"),
        )
        for label, exit_code, stdout, expected in cases:
            with self.subTest(case=label):
                proc, invocations = self._run_wrapper(
                    stdout=stdout,
                    stderr=stderr_payload,
                    exit_code=exit_code,
                )
                self.assertEqual(proc.stdout, expected)
                self.assertEqual(proc.stderr, b"")
                self.assertNotIn(secret, proc.stdout)
                self.assertNotIn(secret, proc.stderr)
                self.assertEqual(invocations, [["check"]])


if __name__ == "__main__":
    unittest.main()
