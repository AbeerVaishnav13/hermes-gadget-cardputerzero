#!/usr/bin/env python3
"""Self-contained end-to-end sandbox tester for packaging/rocky-apt.

Invoked from the repository root (whose parent is the workspace directory).
Never modifies host /etc, host /usr, or the original sandbox fixture root.
"""

from __future__ import annotations

import argparse
import functools
import hashlib
import http.server
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


PKG_NAME = "hermes-gadget:arm64"
V1_VERSION = "0.1.5+rocky1"
V2_VERSION = "0.1.5+rocky2"
WRONG_VERSION = "0.1.5+rocky99"

HELPER_REL = Path("usr/lib/hermes-gadget/rocky-apt")
SOURCE_LIST_REL = Path("etc/apt/sources.list.d/rocky-cpz-staging.list")
KEYRING_REL = Path("etc/apt/keyrings/rocky-cpz-staging.gpg")

TIMEOUT_COPY = 120
TIMEOUT_GPG = 60
TIMEOUT_FEED = 60
TIMEOUT_DPKG = 60
TIMEOUT_QUERY = 30
TIMEOUT_HELPER = 60
TIMEOUT_QEMU = 30


class E2EError(RuntimeError):
    """Raised when an end-to-end assertion or command fails."""


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    """SimpleHTTPRequestHandler that records requests without noisy stderr logs."""

    request_log: list[str] = []

    def log_message(self, format: str, *args: Any) -> None:
        self.request_log.append(format % args)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def snapshot_fixture(root: Path) -> dict[str, dict[str, Any]]:
    """Capture read-only integrity fingerprints of key fixture paths."""
    watched = [
        Path("var/lib/dpkg/status"),
        Path("usr/bin/hermes-gadget"),
        HELPER_REL,
        SOURCE_LIST_REL,
        KEYRING_REL,
    ]
    snap: dict[str, dict[str, Any]] = {}
    for rel in watched:
        p = root / rel
        if p.is_symlink():
            snap[str(rel)] = {"kind": "symlink", "target": os.readlink(p)}
        elif p.is_file():
            st = p.stat()
            snap[str(rel)] = {
                "kind": "file",
                "size": st.st_size,
                "sha256": sha256_file(p),
            }
        elif p.exists():
            snap[str(rel)] = {"kind": "other"}
        else:
            snap[str(rel)] = {"kind": "absent"}
    return snap


def run_cmd(
    cmd: list[str],
    *,
    timeout: int,
    env: dict[str, str] | None = None,
    input_bytes: bytes | None = None,
    cwd: Path | None = None,
) -> subprocess.CompletedProcess[bytes]:
    try:
        return subprocess.run(
            cmd,
            cwd=str(cwd) if cwd is not None else None,
            env=env,
            input=input_bytes,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
            check=False,
        )
    except subprocess.TimeoutExpired as exc:
        raise E2EError(
            f"command timed out after {timeout}s: {' '.join(cmd)}"
        ) from exc


def format_proc_failure(desc: str, proc: subprocess.CompletedProcess[bytes]) -> str:
    stdout = proc.stdout.decode("utf-8", errors="replace").strip()
    stderr = proc.stderr.decode("utf-8", errors="replace").strip()
    return (
        f"{desc} (exit={proc.returncode})\n"
        f"--- stdout ---\n{stdout}\n"
        f"--- stderr ---\n{stderr}"
    )


def proot_cmd(proot_bin: Path, sandbox_root: Path, inner_cmd: list[str]) -> list[str]:
    return [
        str(proot_bin),
        "-0",
        "-r",
        str(sandbox_root),
        "-w",
        "/",
        "-b",
        "/dev/null",
        "-b",
        "/dev/urandom",
        *inner_cmd,
    ]


def sandbox_env() -> dict[str, str]:
    return {
        "PATH": "/usr/sbin:/usr/bin:/sbin:/bin",
        "HOME": "/root",
        "TMPDIR": "/tmp",
        "LC_ALL": "C",
        "LANG": "C",
        "LANGUAGE": "C",
        "DEBIAN_FRONTEND": "noninteractive",
        "APT_LISTCHANGES_FRONTEND": "none",
    }


def query_sandbox_version(proot_bin: Path, sandbox_root: Path) -> str:
    cmd = proot_cmd(
        proot_bin,
        sandbox_root,
        [
            "/usr/bin/dpkg-query",
            "-W",
            "-f=${db:Status-Status}\t${Version}\n",
            PKG_NAME,
        ],
    )
    proc = run_cmd(cmd, timeout=TIMEOUT_QUERY, env=sandbox_env())
    if proc.returncode != 0:
        raise E2EError(format_proc_failure("dpkg-query failed in sandbox", proc))
    out = proc.stdout.decode("utf-8", errors="replace").strip()
    parts = out.split("\t")
    if len(parts) != 2 or parts[0] != "installed" or not parts[1]:
        raise E2EError(f"unexpected dpkg-query output: {out!r}")
    return parts[1]


def install_helper_into_sandbox(repo_helper: Path, sandbox_root: Path) -> None:
    dst = sandbox_root / HELPER_REL
    dst.parent.mkdir(parents=True, exist_ok=True)
    os.chmod(dst.parent, 0o755)
    shutil.copy2(repo_helper, dst)
    os.chmod(dst, 0o755)


def generate_disposable_key(gnupg_home: Path) -> str:
    gnupg_home.mkdir(mode=0o700, parents=True, exist_ok=True)
    os.chmod(gnupg_home, 0o700)

    batch_spec = (
        "%echo Generating disposable rocky-apt E2E signing key\n"
        "Key-Type: RSA\n"
        "Key-Length: 2048\n"
        "Name-Real: Rocky APT E2E Disposable\n"
        "Name-Email: rocky-apt-e2e@localhost.invalid\n"
        "Expire-Date: 1d\n"
        "%no-protection\n"
        "%commit\n"
    ).encode("utf-8")

    env = dict(os.environ)
    env["GNUPGHOME"] = str(gnupg_home)
    env["LC_ALL"] = "C"

    gen = run_cmd(
        ["gpg", "--homedir", str(gnupg_home), "--batch", "--no-tty", "--generate-key"],
        timeout=TIMEOUT_GPG,
        env=env,
        input_bytes=batch_spec,
    )
    if gen.returncode != 0:
        raise E2EError(format_proc_failure("gpg --generate-key failed", gen))

    listing = run_cmd(
        [
            "gpg",
            "--homedir",
            str(gnupg_home),
            "--batch",
            "--no-tty",
            "--with-colons",
            "--list-secret-keys",
        ],
        timeout=TIMEOUT_GPG,
        env=env,
    )
    if listing.returncode != 0:
        raise E2EError(format_proc_failure("gpg --list-secret-keys failed", listing))

    for line in listing.stdout.decode("utf-8", errors="replace").splitlines():
        if line.startswith("fpr:"):
            fields = line.split(":")
            if len(fields) > 9 and re.fullmatch(r"[0-9A-F]{40}", fields[9]):
                return fields[9]

    raise E2EError("failed to extract 40-char uppercase GPG fingerprint")


def export_public_keyring(gnupg_home: Path, fpr: str, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    os.chmod(dest.parent, 0o755)

    env = dict(os.environ)
    env["GNUPGHOME"] = str(gnupg_home)
    env["LC_ALL"] = "C"

    proc = run_cmd(
        ["gpg", "--homedir", str(gnupg_home), "--batch", "--no-tty", "--export", fpr],
        timeout=TIMEOUT_GPG,
        env=env,
    )
    if proc.returncode != 0 or not proc.stdout:
        raise E2EError(format_proc_failure("gpg --export failed", proc))

    dest.write_bytes(proc.stdout)
    os.chmod(dest, 0o644)


def write_ledger(ledger_path: Path, ledger: dict[str, Any]) -> None:
    ledger["updated_utc"] = datetime.now(timezone.utc).isoformat()
    ledger_path.write_text(json.dumps(ledger, indent=2) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="End-to-end proot sandbox test for rocky-apt signed APT updates."
    )
    parser.add_argument(
        "--cleanup",
        action="store_true",
        help="Remove the unique test sandbox directory on success (default: preserve for cleanup ledger).",
    )
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parents[2]
    workspace_parent = repo_root.parent

    repo_helper = repo_root / "packaging" / "rocky-apt"
    feed_builder = repo_root / "tools" / "build-rocky-apt-feed.sh"
    milestone_dir = workspace_parent / "build" / "rocky-apt-milestone"
    orig_root = milestone_dir / "root"
    proot_bin = (
        workspace_parent
        / "build"
        / "rocky-inputs"
        / "proot-local"
        / "usr"
        / "bin"
        / "proot"
    )
    pkg_v1 = workspace_parent / "out" / f"hermes-gadget_{V1_VERSION}_arm64.deb"
    pkg_v2 = (
        workspace_parent
        / "build"
        / "github-rocky2-verified"
        / f"hermes-gadget_{V2_VERSION}_arm64.deb"
    )

    required_paths = [
        ("repo helper", repo_helper),
        ("feed builder", feed_builder),
        ("sandbox fixture root", orig_root),
        ("proot binary", proot_bin),
        ("rocky1 package", pkg_v1),
        ("rocky2 package", pkg_v2),
    ]
    for label, path in required_paths:
        if not path.exists():
            raise E2EError(f"missing required {label}: {path}")

    fixture_before = snapshot_fixture(orig_root)

    run_dir = Path(tempfile.mkdtemp(prefix="e2e-", dir=str(milestone_dir)))
    sandbox_root = run_dir / "root"
    gnupg_home = run_dir / "g"
    feed_dir = run_dir / "feed"
    ledger_path = run_dir / "cleanup-ledger.json"

    ledger: dict[str, Any] = {
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "status": "running",
        "repo_root": str(repo_root),
        "workspace_parent": str(workspace_parent),
        "orig_root_readonly": str(orig_root),
        "run_dir": str(run_dir),
        "sandbox_root": str(sandbox_root),
        "gnupg_home": str(gnupg_home),
        "feed_dir": str(feed_dir),
        "ledger_path": str(ledger_path),
        "steps": [],
        "versions": {},
    }
    write_ledger(ledger_path, ledger)

    server: http.server.ThreadingHTTPServer | None = None
    server_thread: threading.Thread | None = None
    request_log: list[str] = []

    def record_step(name: str, detail: str) -> None:
        ledger["steps"].append({"step": name, "status": "pass", "detail": detail})
        write_ledger(ledger_path, ledger)
        print(f"[PASS] {name}: {detail}", flush=True)

    try:
        # 1. Clone fixture root into unique sandbox directory via cp -a --reflink=auto
        cp_proc = run_cmd(
            ["cp", "-a", "--reflink=auto", str(orig_root), str(sandbox_root)],
            timeout=TIMEOUT_COPY,
        )
        if cp_proc.returncode != 0:
            raise E2EError(format_proc_failure("cp -a --reflink=auto failed", cp_proc))
        (sandbox_root / "tmp").mkdir(parents=True, exist_ok=True)
        os.chmod(sandbox_root / "tmp", 0o1777)
        record_step("clone_sandbox_root", f"copied to {sandbox_root}")

        # 2. Install repo packaging/rocky-apt into copied root
        install_helper_into_sandbox(repo_helper, sandbox_root)
        record_step("copy_helper_initial", str(sandbox_root / HELPER_REL))

        # 3. Downgrade sandbox copy to rocky1 via sandbox dpkg with TMPDIR=/tmp
        staged_v1 = sandbox_root / "tmp" / pkg_v1.name
        shutil.copy2(pkg_v1, staged_v1)
        try:
            downgrade = run_cmd(
                proot_cmd(
                    proot_bin,
                    sandbox_root,
                    ["/usr/bin/dpkg", "--install", f"/tmp/{pkg_v1.name}"],
                ),
                timeout=TIMEOUT_DPKG,
                env=sandbox_env(),
            )
            if downgrade.returncode != 0:
                raise E2EError(
                    format_proc_failure("sandbox dpkg downgrade to rocky1 failed", downgrade)
                )
        finally:
            if staged_v1.exists():
                staged_v1.unlink()

        # Re-ensure repo packaging/rocky-apt is the exact helper in the sandbox after downgrade
        install_helper_into_sandbox(repo_helper, sandbox_root)

        ver_after_downgrade = query_sandbox_version(proot_bin, sandbox_root)
        if ver_after_downgrade != V1_VERSION:
            raise E2EError(
                f"expected installed version {V1_VERSION} after downgrade, got {ver_after_downgrade}"
            )
        ledger["versions"]["after_downgrade"] = ver_after_downgrade
        record_step("downgrade_to_rocky1", f"dpkg-query verified {ver_after_downgrade}")

        # 4. Ensure missing enrollment in copied root and assert helper check exits 3
        sandbox_source_list = sandbox_root / SOURCE_LIST_REL
        if sandbox_source_list.exists() or sandbox_source_list.is_symlink():
            sandbox_source_list.unlink()

        check_unenrolled = run_cmd(
            proot_cmd(proot_bin, sandbox_root, [f"/{HELPER_REL}", "check"]),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if check_unenrolled.returncode != 3:
            raise E2EError(
                format_proc_failure(
                    "expected exit 3 for missing enrollment check", check_unenrolled
                )
            )
        record_step("check_missing_enrollment", "exit code 3 as expected")

        # 5. Generate disposable GPG key and build signed APT feed via tools/build-rocky-apt-feed.sh
        fpr = generate_disposable_key(gnupg_home)
        feed_env = dict(os.environ)
        feed_env["GNUPGHOME"] = str(gnupg_home)
        feed_env["ROCKY_APT_SIGNER"] = fpr
        feed_env["LC_ALL"] = "C"

        feed_proc = run_cmd(
            ["bash", str(feed_builder), str(feed_dir), str(pkg_v1), str(pkg_v2)],
            timeout=TIMEOUT_FEED,
            env=feed_env,
        )
        if feed_proc.returncode != 0:
            raise E2EError(
                format_proc_failure("build-rocky-apt-feed.sh failed", feed_proc)
            )
        served_v2 = feed_dir / "pool" / f"hermes-gadget_{V2_VERSION}_arm64.deb"
        if not (feed_dir / "InRelease").is_file() or not served_v2.is_file():
            raise E2EError(f"built feed missing expected artifacts in {feed_dir}")
        record_step("build_signed_feed", f"signer={fpr} feed={feed_dir}")

        # 6. Start loopback 127.0.0.1 ThreadingHTTPServer on ephemeral port
        class FeedHandler(QuietHandler):
            pass

        FeedHandler.request_log = request_log
        handler_cls = functools.partial(FeedHandler, directory=str(feed_dir))
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler_cls)
        port = server.server_address[1]
        server_thread = threading.Thread(
            target=server.serve_forever, kwargs={"poll_interval": 0.2}, daemon=True
        )
        server_thread.start()
        record_step("start_loopback_http", f"http://127.0.0.1:{port}/")

        # 7. Write exact source list and public keyring into the COPIED root
        sandbox_keyring = sandbox_root / KEYRING_REL
        export_public_keyring(gnupg_home, fpr, sandbox_keyring)

        sandbox_source_list.parent.mkdir(parents=True, exist_ok=True)
        os.chmod(sandbox_source_list.parent, 0o755)
        source_line = (
            f"deb [arch=arm64 signed-by=/{KEYRING_REL}] "
            f"http://127.0.0.1:{port}/ ./\n"
        )
        sandbox_source_list.write_text(source_line, encoding="utf-8")
        os.chmod(sandbox_source_list, 0o644)
        record_step("enroll_sandbox_copy", source_line.strip())

        # 8. Test helper check -> AVAILABLE 0.1.5+rocky2
        check_avail = run_cmd(
            proot_cmd(proot_bin, sandbox_root, [f"/{HELPER_REL}", "check"]),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if check_avail.returncode != 0:
            raise E2EError(format_proc_failure("rocky-apt check failed", check_avail))
        avail_out = check_avail.stdout.decode("utf-8", errors="replace").strip()
        expected_avail = f"AVAILABLE {V2_VERSION}"
        if avail_out != expected_avail:
            raise E2EError(
                f"expected {expected_avail!r}, got {avail_out!r}"
            )
        record_step("check_available", avail_out)

        # 9. Wrong-version install must be rejected
        wrong_install = run_cmd(
            proot_cmd(
                proot_bin, sandbox_root, [f"/{HELPER_REL}", "install", WRONG_VERSION]
            ),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if wrong_install.returncode == 0:
            raise E2EError(
                f"wrong-version install ({WRONG_VERSION}) unexpectedly succeeded"
            )
        ver_after_wrong = query_sandbox_version(proot_bin, sandbox_root)
        if ver_after_wrong != V1_VERSION:
            raise E2EError(
                f"expected {V1_VERSION} after wrong-version rejection, got {ver_after_wrong}"
            )
        ledger["versions"]["after_wrong_version"] = ver_after_wrong
        record_step(
            "reject_wrong_version",
            f"rejected {WRONG_VERSION} (exit={wrong_install.returncode}), still {ver_after_wrong}",
        )

        # 10. Tamper served v2 same size by 1 byte -> install must reject hash mismatch, rocky1 still installed
        genuine_v2_bytes = served_v2.read_bytes()
        genuine_v2_sha256 = hashlib.sha256(genuine_v2_bytes).hexdigest()
        tampered = bytearray(genuine_v2_bytes)
        tampered[-1] ^= 0x01
        served_v2.write_bytes(bytes(tampered))
        assert served_v2.stat().st_size == len(genuine_v2_bytes)

        tamper_install = run_cmd(
            proot_cmd(
                proot_bin, sandbox_root, [f"/{HELPER_REL}", "install", V2_VERSION]
            ),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if tamper_install.returncode == 0:
            raise E2EError("tampered v2 install unexpectedly succeeded")
        tamper_combined = (
            tamper_install.stdout.decode("utf-8", errors="replace")
            + "\n"
            + tamper_install.stderr.decode("utf-8", errors="replace")
        ).lower()
        if "hash sum mismatch" not in tamper_combined and "mismatch" not in tamper_combined:
            raise E2EError(
                format_proc_failure(
                    "tampered v2 install failed without hash mismatch diagnostic",
                    tamper_install,
                )
            )
        ver_after_tamper = query_sandbox_version(proot_bin, sandbox_root)
        if ver_after_tamper != V1_VERSION:
            raise E2EError(
                f"expected {V1_VERSION} still installed after tamper rejection, got {ver_after_tamper}"
            )
        ledger["versions"]["after_tamper"] = ver_after_tamper
        record_step(
            "reject_tampered_v2",
            f"rejected 1-byte tamper (exit={tamper_install.returncode}), still {ver_after_tamper}",
        )

        # 11. Restore genuine v2 -> same install command must succeed
        served_v2.write_bytes(genuine_v2_bytes)
        if sha256_file(served_v2) != genuine_v2_sha256:
            raise E2EError("failed to restore genuine v2 package bytes")

        genuine_install = run_cmd(
            proot_cmd(
                proot_bin, sandbox_root, [f"/{HELPER_REL}", "install", V2_VERSION]
            ),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if genuine_install.returncode != 0:
            raise E2EError(
                format_proc_failure(
                    f"genuine install of {V2_VERSION} failed", genuine_install
                )
            )
        ver_after_install = query_sandbox_version(proot_bin, sandbox_root)
        if ver_after_install != V2_VERSION:
            raise E2EError(
                f"expected {V2_VERSION} after install, got {ver_after_install}"
            )
        ledger["versions"]["after_genuine_install"] = ver_after_install
        record_step("install_genuine_v2", f"dpkg-query verified {ver_after_install}")

        # 12. Test helper check -> CURRENT
        check_current = run_cmd(
            proot_cmd(proot_bin, sandbox_root, [f"/{HELPER_REL}", "check"]),
            timeout=TIMEOUT_HELPER,
            env=sandbox_env(),
        )
        if check_current.returncode != 0:
            raise E2EError(
                format_proc_failure("rocky-apt check after upgrade failed", check_current)
            )
        current_out = check_current.stdout.decode("utf-8", errors="replace").strip()
        if current_out != "CURRENT":
            raise E2EError(f"expected 'CURRENT', got {current_out!r}")
        record_step("check_current", current_out)

        # 13. Verify qemu-aarch64 -cpu cortex-a53 -L / /usr/bin/hermes-gadget --version
        if (sandbox_root / "usr/bin/qemu-aarch64").exists() or (
            sandbox_root / "bin/qemu-aarch64"
        ).exists():
            qemu_cmd = proot_cmd(
                proot_bin,
                sandbox_root,
                [
                    "qemu-aarch64",
                    "-cpu",
                    "cortex-a53",
                    "-L",
                    "/",
                    "/usr/bin/hermes-gadget",
                    "--version",
                ],
            )
            qemu_env = sandbox_env()
        else:
            host_qemu = shutil.which("qemu-aarch64")
            if not host_qemu:
                raise E2EError(
                    "qemu-aarch64 not found in sandbox root or host PATH"
                )
            qemu_cmd = [
                host_qemu,
                "-cpu",
                "cortex-a53",
                "-L",
                str(sandbox_root),
                str(sandbox_root / "usr/bin/hermes-gadget"),
                "--version",
            ]
            qemu_env = dict(os.environ)

        qemu_proc = run_cmd(qemu_cmd, timeout=TIMEOUT_QEMU, env=qemu_env)
        if qemu_proc.returncode != 0:
            raise E2EError(
                format_proc_failure("qemu-aarch64 --version verification failed", qemu_proc)
            )
        qemu_ver_out = qemu_proc.stdout.decode("utf-8", errors="replace").strip()
        if not qemu_ver_out:
            qemu_ver_out = qemu_proc.stderr.decode("utf-8", errors="replace").strip()
        if not qemu_ver_out:
            raise E2EError("qemu-aarch64 --version produced empty output")
        ledger["versions"]["qemu_version_output"] = qemu_ver_out
        record_step("verify_qemu_version", qemu_ver_out)

        # 14. Verify original sandbox fixture was never modified
        fixture_after = snapshot_fixture(orig_root)
        if fixture_after != fixture_before:
            raise E2EError(
                "original sandbox fixture changed during test run!\n"
                f"before={fixture_before}\nafter={fixture_after}"
            )
        record_step("verify_fixture_preservation", f"unchanged: {orig_root}")

        ledger["status"] = "passed"
        ledger["http_requests_served"] = len(request_log)
        write_ledger(ledger_path, ledger)

        print(f"\nALL E2E CHECKS PASSED. Cleanup ledger: {ledger_path}", flush=True)
        return 0

    except Exception as exc:
        ledger["status"] = "failed"
        ledger["error"] = str(exc)
        write_ledger(ledger_path, ledger)
        print(f"\nE2E FAILED: {exc}", file=sys.stderr, flush=True)
        print(f"Cleanup ledger preserved at: {ledger_path}", file=sys.stderr, flush=True)
        return 1

    finally:
        if server is not None:
            server.shutdown()
            server.server_close()
        if server_thread is not None:
            server_thread.join(timeout=5)
        if gnupg_home.exists():
            try:
                run_cmd(
                    ["gpgconf", "--homedir", str(gnupg_home), "--kill", "gpg-agent"],
                    timeout=10,
                    env=dict(os.environ, GNUPGHOME=str(gnupg_home)),
                )
            except Exception:
                pass
        if args.cleanup and ledger.get("status") == "passed" and run_dir.exists():
            shutil.rmtree(run_dir)
            print(f"Cleaned up sandbox directory: {run_dir}", flush=True)


if __name__ == "__main__":
    sys.exit(main())
