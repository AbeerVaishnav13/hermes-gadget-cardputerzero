#!/usr/bin/env python3
"""Regression harness for observed Gh0stOS single-UID user namespace mapping.

Runs ``unshare --user`` with only the calling UID mapped to itself (selecting
supported util-linux flags), proves that root-owned ``/etc`` appears as the
kernel overflow UID (typically 65534) inside that user namespace while the
host ``/etc`` UID remains 0, and prints precise evidence.

Constraints:
- Standalone Python 3 standard library only.
- No sudo, no production changes, no writes outside a temporary scratch dir.
- Exits 77 when unprivileged user namespaces are denied (or unavailable).
"""

from __future__ import annotations

import argparse
import errno
import json
import os
import pwd
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from typing import Any

EXIT_PASS = 0
EXIT_FAIL = 1
EXIT_SKIP = 77

DEFAULT_OVERFLOW_UID = 65534
SYSCTL_PATHS = (
    "/proc/sys/user/max_user_namespaces",
    "/proc/sys/kernel/unprivileged_userns_clone",
    "/proc/sys/kernel/apparmor_restrict_unprivileged_userns",
    "/proc/sys/kernel/overflowuid",
    "/proc/sys/kernel/overflowgid",
)


def read_optional_text(path: str) -> str | None:
    try:
        with open(path, "r", encoding="utf-8") as fh:
            return fh.read()
    except OSError:
        return None


def read_overflow_uid(path: str = "/proc/sys/kernel/overflowuid") -> tuple[int, str]:
    raw = read_optional_text(path)
    if raw is not None:
        text = raw.strip()
        try:
            return int(text), path
        except ValueError:
            pass
    return DEFAULT_OVERFLOW_UID, f"default:{DEFAULT_OVERFLOW_UID}"


def resolve_uid_name(uid: int) -> str | None:
    try:
        return pwd.getpwuid(uid).pw_name
    except KeyError:
        return None


def stat_target(path: str) -> dict[str, Any]:
    st = os.stat(path)
    return {
        "path": path,
        "uid": st.st_uid,
        "uid_name": resolve_uid_name(st.st_uid),
        "gid": st.st_gid,
        "ino": st.st_ino,
        "dev": st.st_dev,
        "mode_octal": oct(stat.S_IMODE(st.st_mode)),
    }


def read_userns_link() -> str | None:
    try:
        return os.readlink("/proc/self/ns/user")
    except OSError:
        return None


def collect_sysctls() -> dict[str, str | None]:
    result: dict[str, str | None] = {}
    for path in SYSCTL_PATHS:
        raw = read_optional_text(path)
        result[path] = raw.strip() if raw is not None else None
    return result


def parse_id_map(text: str | None) -> list[tuple[int, int, int]]:
    if not text:
        return []
    entries: list[tuple[int, int, int]] = []
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) != 3:
            raise ValueError(f"Malformed id_map line: {raw_line!r}")
        entries.append((int(parts[0]), int(parts[1]), int(parts[2])))
    return entries


def is_inner_id_mapped(entries: list[tuple[int, int, int]], target_id: int) -> bool:
    return any(inner <= target_id < inner + length for inner, _outer, length in entries)


def format_id_map_entries(entries: list[tuple[int, int, int]]) -> str:
    if not entries:
        return "<empty>"
    return ", ".join(f"{inner}->{outer} (len={length})" for inner, outer, length in entries)


def _has_flag(help_text: str, flag: str) -> bool:
    pattern = re.escape(flag) + r"(?![A-Za-z0-9_-])"
    return re.search(pattern, help_text) is not None


def select_unshare_invocation(
    unshare_bin: str,
    host_uid: int,
    host_gid: int,
    probe_cmd: list[str],
) -> tuple[str, list[str], bool]:
    """Select supported util-linux unshare flags for mapping caller UID to itself."""
    help_proc = subprocess.run(
        [unshare_bin, "--help"],
        capture_output=True,
        text=True,
        check=False,
    )
    help_text = f"{help_proc.stdout}\n{help_proc.stderr}"

    user_flag = "--user" if _has_flag(help_text, "--user") else "-U"

    if _has_flag(help_text, "--map-current-user"):
        cmd = [unshare_bin, user_flag, "--map-current-user", "--", *probe_cmd]
        return "util-linux:--user --map-current-user", cmd, False

    if _has_flag(help_text, "--map-user"):
        cmd = [unshare_bin, user_flag, f"--map-user={host_uid}"]
        strategy = "util-linux:--user --map-user"
        if _has_flag(help_text, "--map-group"):
            cmd.append(f"--map-group={host_gid}")
            strategy += " --map-group"
        cmd.extend(["--", *probe_cmd])
        return strategy, cmd, False

    fallback_probe = [
        *probe_cmd,
        "--self-map-uid",
        str(host_uid),
        "--self-map-gid",
        str(host_gid),
    ]
    cmd = [unshare_bin, user_flag, "--", *fallback_probe]
    return "fallback:--user + self /proc/self/uid_map", cmd, True


def detect_unshare_version(unshare_bin: str) -> str | None:
    proc = subprocess.run(
        [unshare_bin, "--version"],
        capture_output=True,
        text=True,
        check=False,
    )
    out = (proc.stdout or proc.stderr or "").strip()
    return out.splitlines()[0] if out else None


def is_userns_denied(
    returncode: int,
    stderr: str,
    sysctls: dict[str, str | None],
) -> tuple[bool, str]:
    if returncode == EXIT_SKIP:
        return True, "inner probe exited 77 (userns mapping denied)"

    lower = stderr.lower()
    denial_markers = (
        ("operation not permitted", "EPERM (Operation not permitted)"),
        ("permission denied", "EACCES (Permission denied)"),
        ("function not implemented", "ENOSYS (Function not implemented)"),
        ("user namespaces are not enabled", "user namespaces disabled"),
        ("unprivileged user namespaces", "unprivileged user namespaces restricted"),
    )
    for needle, label in denial_markers:
        if needle in lower:
            return True, f"unshare denied: {label}"

    if "no space left on device" in lower and (
        "unshare" in lower
        or sysctls.get("/proc/sys/user/max_user_namespaces") == "0"
    ):
        return True, "unshare denied: ENOSPC (user.max_user_namespaces limit reached/0)"

    if "unshare failed" in lower and "invalid argument" in lower:
        return True, "unshare denied: EINVAL (kernel rejected CLONE_NEWUSER)"

    if returncode != 0:
        if sysctls.get("/proc/sys/user/max_user_namespaces") == "0":
            return True, "user.max_user_namespaces=0"
        if sysctls.get("/proc/sys/kernel/unprivileged_userns_clone") == "0":
            return True, "kernel.unprivileged_userns_clone=0"
        if sysctls.get("/proc/sys/kernel/apparmor_restrict_unprivileged_userns") == "1":
            return True, "kernel.apparmor_restrict_unprivileged_userns=1"

    return False, ""


def write_self_id_map(uid: int, gid: int | None) -> None:
    try:
        with open("/proc/self/setgroups", "w", encoding="utf-8") as fh:
            fh.write("deny")
    except FileNotFoundError:
        pass

    with open("/proc/self/uid_map", "w", encoding="utf-8") as fh:
        fh.write(f"{uid} {uid} 1\n")

    if gid is not None:
        with open("/proc/self/gid_map", "w", encoding="utf-8") as fh:
            fh.write(f"{gid} {gid} 1\n")


def run_internal_probe(
    out_path: str,
    target: str,
    self_map_uid: int | None,
    self_map_gid: int | None,
) -> int:
    if self_map_uid is not None:
        try:
            write_self_id_map(self_map_uid, self_map_gid)
        except OSError as exc:
            if exc.errno in (errno.EPERM, errno.EACCES, errno.ENOSPC, errno.ENOSYS):
                print(
                    f"userns self-map denied: {exc.strerror} (errno={exc.errno})",
                    file=sys.stderr,
                )
                return EXIT_SKIP
            raise

    overflow_uid, overflow_uid_source = read_overflow_uid()
    payload = {
        "uid": os.getuid(),
        "euid": os.geteuid(),
        "gid": os.getgid(),
        "egid": os.getegid(),
        "userns": read_userns_link(),
        "uid_map_raw": read_optional_text("/proc/self/uid_map"),
        "gid_map_raw": read_optional_text("/proc/self/gid_map"),
        "overflow_uid": overflow_uid,
        "overflow_uid_source": overflow_uid_source,
        "target": stat_target(target),
    }
    with open(out_path, "w", encoding="utf-8") as fh:
        json.dump(payload, fh, indent=2, sort_keys=True)
    return EXIT_PASS


def collect_host_snapshot(target: str) -> dict[str, Any]:
    overflow_uid, overflow_uid_source = read_overflow_uid()
    return {
        "uid": os.getuid(),
        "euid": os.geteuid(),
        "gid": os.getgid(),
        "egid": os.getegid(),
        "userns": read_userns_link(),
        "uid_map_raw": read_optional_text("/proc/self/uid_map"),
        "gid_map_raw": read_optional_text("/proc/self/gid_map"),
        "overflow_uid": overflow_uid,
        "overflow_uid_source": overflow_uid_source,
        "target": stat_target(target),
    }


def render_report(evidence: dict[str, Any], emit_json: bool) -> None:
    if emit_json:
        print(json.dumps(evidence, indent=2, sort_keys=True))
        return

    print("=== Gh0stOS User Namespace UID Map Regression Harness ===")
    print(f"Status      : {evidence['status']} (exit {evidence['exit_code']})")
    if evidence.get("reason"):
        print(f"Reason      : {evidence['reason']}")

    host_before = evidence.get("host_before")
    if host_before:
        t = host_before["target"]
        uid_map = parse_id_map(host_before.get("uid_map_raw"))
        print("\n[Host before unshare]")
        print(
            f"  process   : uid={host_before['uid']} euid={host_before['euid']} "
            f"gid={host_before['gid']} egid={host_before['egid']}"
        )
        print(f"  userns    : {host_before['userns']}")
        print(f"  uid_map   : {format_id_map_entries(uid_map)}")
        print(
            f"  overflow  : {host_before['overflow_uid']} "
            f"({host_before['overflow_uid_source']})"
        )
        print(
            f"  {t['path']:<9} : uid={t['uid']} ({t['uid_name'] or 'unmapped'}) "
            f"gid={t['gid']} ino={t['ino']} dev={t['dev']} mode={t['mode_octal']}"
        )

    unshare_info = evidence.get("unshare")
    if unshare_info:
        print("\n[unshare invocation]")
        print(f"  binary    : {unshare_info.get('binary')}")
        if unshare_info.get("version"):
            print(f"  version   : {unshare_info['version']}")
        print(f"  strategy  : {unshare_info.get('strategy')}")
        print(f"  argv      : {unshare_info.get('argv')}")
        print(f"  rc        : {unshare_info.get('returncode')}")
        if unshare_info.get("stderr"):
            print(f"  stderr    : {unshare_info['stderr'].strip()}")

    ns = evidence.get("namespace")
    if ns:
        t = ns["target"]
        uid_map = parse_id_map(ns.get("uid_map_raw"))
        gid_map = parse_id_map(ns.get("gid_map_raw"))
        print("\n[Inside unshare --user]")
        print(
            f"  process   : uid={ns['uid']} euid={ns['euid']} "
            f"gid={ns['gid']} egid={ns['egid']}"
        )
        print(f"  userns    : {ns['userns']}")
        print(f"  uid_map   : {format_id_map_entries(uid_map)}")
        print(f"  gid_map   : {format_id_map_entries(gid_map)}")
        print(
            f"  overflow  : {ns['overflow_uid']} ({ns['overflow_uid_source']})"
        )
        print(
            f"  {t['path']:<9} : uid={t['uid']} ({t['uid_name'] or 'unmapped'}) "
            f"gid={t['gid']} ino={t['ino']} dev={t['dev']} mode={t['mode_octal']}"
        )

    host_after = evidence.get("host_after")
    if host_after:
        t = host_after["target"]
        print("\n[Host after unshare]")
        print(
            f"  {t['path']:<9} : uid={t['uid']} ({t['uid_name'] or 'unmapped'}) "
            f"gid={t['gid']} ino={t['ino']} dev={t['dev']} mode={t['mode_octal']}"
        )

    sysctls = evidence.get("sysctls")
    if sysctls:
        print("\n[Kernel sysctls]")
        for path, val in sysctls.items():
            print(f"  {path} = {val if val is not None else '<unreadable>'}")

    checks = evidence.get("checks")
    if checks:
        print("\n[Assertions]")
        for chk in checks:
            mark = "PASS" if chk["passed"] else "FAIL"
            print(
                f"  [{mark}] {chk['name']}: "
                f"expected={chk['expected']} actual={chk['actual']}"
            )


def run_harness(target: str = "/etc", emit_json: bool = False) -> int:
    evidence: dict[str, Any] = {
        "status": "FAIL",
        "exit_code": EXIT_FAIL,
        "reason": "",
        "target": target,
    }

    if not sys.platform.startswith("linux"):
        evidence["status"] = "SKIP"
        evidence["exit_code"] = EXIT_SKIP
        evidence["reason"] = f"Linux user namespaces required (platform={sys.platform})"
        render_report(evidence, emit_json)
        return EXIT_SKIP

    sysctls = collect_sysctls()
    evidence["sysctls"] = sysctls

    host_before = collect_host_snapshot(target)
    evidence["host_before"] = host_before
    host_uid = host_before["uid"]
    host_gid = host_before["gid"]

    if host_uid == 0:
        evidence["status"] = "SKIP"
        evidence["exit_code"] = EXIT_SKIP
        evidence["reason"] = (
            "calling UID is 0; mapping caller UID to itself would map UID 0 "
            "instead of leaving root unmapped (run as non-root without sudo)"
        )
        render_report(evidence, emit_json)
        return EXIT_SKIP

    unshare_bin = shutil.which("unshare")
    if not unshare_bin:
        evidence["status"] = "SKIP"
        evidence["exit_code"] = EXIT_SKIP
        evidence["reason"] = "util-linux 'unshare' executable not found in PATH"
        render_report(evidence, emit_json)
        return EXIT_SKIP

    unshare_version = detect_unshare_version(unshare_bin)

    with tempfile.TemporaryDirectory(prefix="rocky_apt_namespace_") as tmpdir:
        probe_out = os.path.join(tmpdir, "probe_result.json")
        probe_cmd = [
            sys.executable,
            os.path.abspath(__file__),
            "--internal-probe",
            "--probe-out",
            probe_out,
            "--target",
            target,
        ]
        strategy, argv, needs_self_map = select_unshare_invocation(
            unshare_bin=unshare_bin,
            host_uid=host_uid,
            host_gid=host_gid,
            probe_cmd=probe_cmd,
        )

        proc = subprocess.run(
            argv,
            capture_output=True,
            text=True,
            check=False,
        )

        evidence["unshare"] = {
            "binary": unshare_bin,
            "version": unshare_version,
            "strategy": strategy,
            "needs_self_map": needs_self_map,
            "argv": argv,
            "returncode": proc.returncode,
            "stdout": proc.stdout,
            "stderr": proc.stderr,
        }

        host_after = collect_host_snapshot(target)
        evidence["host_after"] = host_after

        if proc.returncode != 0 or not os.path.exists(probe_out):
            denied, reason = is_userns_denied(proc.returncode, proc.stderr, sysctls)
            if denied:
                evidence["status"] = "SKIP"
                evidence["exit_code"] = EXIT_SKIP
                evidence["reason"] = reason
                render_report(evidence, emit_json)
                return EXIT_SKIP

            evidence["status"] = "FAIL"
            evidence["exit_code"] = EXIT_FAIL
            evidence["reason"] = (
                f"unshare probe failed unexpectedly (rc={proc.returncode}): "
                f"{proc.stderr.strip() or 'no stderr'}"
            )
            render_report(evidence, emit_json)
            return EXIT_FAIL

        with open(probe_out, "r", encoding="utf-8") as fh:
            ns_data = json.load(fh)

    evidence["namespace"] = ns_data

    ns_uid_map = parse_id_map(ns_data.get("uid_map_raw"))
    expected_overflow_uid = ns_data["overflow_uid"]

    checks = [
        {
            "name": "host_target_owned_by_root_before",
            "passed": host_before["target"]["uid"] == 0,
            "expected": 0,
            "actual": host_before["target"]["uid"],
        },
        {
            "name": "entered_distinct_user_namespace",
            "passed": (
                ns_data["userns"] is not None
                and host_before["userns"] is not None
                and ns_data["userns"] != host_before["userns"]
            ),
            "expected": f"!= {host_before['userns']}",
            "actual": ns_data["userns"],
        },
        {
            "name": "uid_map_contains_only_calling_uid_to_self",
            "passed": ns_uid_map == [(host_uid, host_uid, 1)],
            "expected": [(host_uid, host_uid, 1)],
            "actual": ns_uid_map,
        },
        {
            "name": "ns_process_uid_matches_calling_uid",
            "passed": ns_data["uid"] == host_uid and ns_data["euid"] == host_uid,
            "expected": (host_uid, host_uid),
            "actual": (ns_data["uid"], ns_data["euid"]),
        },
        {
            "name": "uid_0_unmapped_inside_userns",
            "passed": not is_inner_id_mapped(ns_uid_map, 0),
            "expected": False,
            "actual": is_inner_id_mapped(ns_uid_map, 0),
        },
        {
            "name": "ns_target_uid_appears_as_overflow",
            "passed": ns_data["target"]["uid"] == expected_overflow_uid,
            "expected": expected_overflow_uid,
            "actual": ns_data["target"]["uid"],
        },
        {
            "name": "ns_target_is_same_inode_as_host",
            "passed": (
                ns_data["target"]["ino"] == host_before["target"]["ino"]
                and ns_data["target"]["dev"] == host_before["target"]["dev"]
            ),
            "expected": (host_before["target"]["dev"], host_before["target"]["ino"]),
            "actual": (ns_data["target"]["dev"], ns_data["target"]["ino"]),
        },
        {
            "name": "host_target_uid_stays_0_after",
            "passed": host_after["target"]["uid"] == 0,
            "expected": 0,
            "actual": host_after["target"]["uid"],
        },
    ]
    evidence["checks"] = checks

    all_passed = all(chk["passed"] for chk in checks)
    if all_passed:
        evidence["status"] = "PASS"
        evidence["exit_code"] = EXIT_PASS
        evidence["reason"] = (
            f"in userns with uid_map {host_uid}->{host_uid} (len=1), "
            f"{target} appears as overflow UID {expected_overflow_uid} "
            f"while host {target} UID stays 0"
        )
    else:
        failed_names = [chk["name"] for chk in checks if not chk["passed"]]
        evidence["status"] = "FAIL"
        evidence["exit_code"] = EXIT_FAIL
        evidence["reason"] = f"failed assertions: {', '.join(failed_names)}"

    render_report(evidence, emit_json)
    return evidence["exit_code"]


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Regression harness proving root-owned /etc appears as overflow UID "
            "inside a single-UID identity-mapped user namespace while host UID stays 0."
        )
    )
    parser.add_argument(
        "--target",
        default="/etc",
        help="Root-owned host path to inspect (default: /etc).",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        dest="emit_json",
        help="Emit full structured evidence as JSON.",
    )
    parser.add_argument(
        "--internal-probe",
        action="store_true",
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--probe-out",
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--self-map-uid",
        type=int,
        default=None,
        help=argparse.SUPPRESS,
    )
    parser.add_argument(
        "--self-map-gid",
        type=int,
        default=None,
        help=argparse.SUPPRESS,
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_arg_parser().parse_args(argv)
    if args.internal_probe:
        if not args.probe_out:
            print("--probe-out is required with --internal-probe", file=sys.stderr)
            return EXIT_FAIL
        return run_internal_probe(
            out_path=args.probe_out,
            target=args.target,
            self_map_uid=args.self_map_uid,
            self_map_gid=args.self_map_gid,
        )
    return run_harness(target=args.target, emit_json=args.emit_json)


if __name__ == "__main__":
    sys.exit(main())
