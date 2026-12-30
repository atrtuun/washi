"""Regression tests for tools/rebuild_snap.sh and the snap-rebuild Makefile target."""

from __future__ import annotations

import os
import shutil
import stat
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
REBUILD_SCRIPT = REPO_ROOT / "tools" / "rebuild_snap.sh"
MAKEFILE = REPO_ROOT / "Makefile"


def _write_exe(path: Path, content: str) -> None:
    """Create an executable script at *path*."""
    path.write_text(content, encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)


def _setup_hermetic_env(
    tmp_path: Path,
    *,
    sudo_v_exit: int = 0,
    display: str = ":0",
) -> tuple[Path, Path, Path, dict[str, str]]:
    """Build an isolated copy of rebuild_snap.sh with stubbed system tools."""
    repo = tmp_path / "repo"
    tools_dir = repo / "tools"
    bin_dir = tmp_path / "bin"
    tools_dir.mkdir(parents=True)
    bin_dir.mkdir(parents=True)

    script_copy = tools_dir / "rebuild_snap.sh"
    shutil.copy2(REBUILD_SCRIPT, script_copy)

    log_file = tmp_path / "events.log"
    pid_file = tmp_path / "dummy.pid"

    _write_exe(bin_dir / "lxc", "#!/usr/bin/env bash\nexit 0\n")
    _write_exe(
        bin_dir / "snapcraft",
        f"""#!/usr/bin/env bash
printf 'snapcraft %s\\n' "$*" >> "{log_file}"
if [[ "${{1:-}}" == "pack" ]]; then
    : > "{repo}/washi_1.0.0_amd64.snap"
fi
""",
    )
    _write_exe(
        bin_dir / "sudo",
        f"""#!/usr/bin/env bash
printf 'sudo %s\\n' "$*" >> "{log_file}"
if [[ "${{1:-}}" == "-v" ]]; then
    exit {sudo_v_exit}
fi
exec "$@"
""",
    )
    _write_exe(
        bin_dir / "snap",
        f"""#!/usr/bin/env bash
printf 'snap %s\\n' "$*" >> "{log_file}"
""",
    )
    _write_exe(
        bin_dir / "setsid",
        f"""#!/usr/bin/env bash
printf 'setsid %s\\n' "$*" >> "{log_file}"
""",
    )
    _write_exe(
        bin_dir / "pgrep",
        f"""#!/usr/bin/env bash
if [[ "$*" == *"-f ^/snap/washi/"* ]] && [[ -s "{pid_file}" ]]; then
    pid="$(<"{pid_file}")"
    if [[ -r "/proc/$pid/stat" ]] && ! grep -q ') Z ' "/proc/$pid/stat"; then
        printf '%s\\n' "$pid"
        exit 0
    fi
fi
exit 1
""",
    )

    env = os.environ.copy()
    env["PATH"] = f"{bin_dir}:{env.get('PATH', '')}"
    if display:
        env["DISPLAY"] = display
    else:
        env.pop("DISPLAY", None)
        env.pop("WAYLAND_DISPLAY", None)

    return script_copy, log_file, pid_file, env


def _spawn_dummy_snap_process(log_file: Path, pid_file: Path) -> subprocess.Popen[str]:
    """Start a dummy child process that logs SIGTERM and exits cleanly."""
    ready_file = pid_file.with_suffix(".ready")
    code = (
        "import pathlib, signal, sys, time\n"
        f"log = pathlib.Path({str(log_file)!r})\n"
        f"ready = pathlib.Path({str(ready_file)!r})\n"
        "def on_term(signum, frame):\n"
        "    with log.open('a', encoding='utf-8') as fh:\n"
        "        fh.write('process:SIGTERM\\n')\n"
        "        fh.flush()\n"
        "    sys.exit(0)\n"
        "signal.signal(signal.SIGTERM, on_term)\n"
        "ready.write_text('ready', encoding='utf-8')\n"
        "while True:\n"
        "    time.sleep(0.1)\n"
    )
    proc = subprocess.Popen([sys.executable, "-c", code], text=True)
    pid_file.write_text(str(proc.pid), encoding="utf-8")

    deadline = time.monotonic() + 5.0
    while not ready_file.exists():
        if proc.poll() is not None:
            raise AssertionError("Dummy process exited before installing SIGTERM handler")
        if time.monotonic() >= deadline:
            raise AssertionError("Timed out waiting for dummy process signal handler")
        time.sleep(0.02)

    return proc


class RebuildSnapTest(unittest.TestCase):
    def test_rebuild_snap_syntax_is_valid(self):
        result = subprocess.run(
            ["bash", "-n", str(REBUILD_SCRIPT)],
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_makefile_snap_rebuild_has_no_setup_prerequisite(self):
        target_lines = [
            line
            for line in MAKEFILE.read_text(encoding="utf-8").splitlines()
            if line.startswith("snap-rebuild:")
        ]
        self.assertEqual(len(target_lines), 1)
        prerequisites = target_lines[0].split("##", 1)[0].split(":", 1)[1].split()
        self.assertEqual(prerequisites, [])

    def test_rebuild_snap_stops_installs_in_place_and_relaunches_when_running(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, log_file, pid_file, env = _setup_hermetic_env(
                Path(tmp), display=":0"
            )
            proc = _spawn_dummy_snap_process(log_file, pid_file)
            try:
                result = subprocess.run(
                    ["bash", str(script)],
                    capture_output=True,
                    text=True,
                    env=env,
                )
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertEqual(proc.wait(timeout=2), 0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=2)

            events = log_file.read_text(encoding="utf-8").splitlines()
            self.assertFalse(any(line.startswith("snap remove") for line in events))
            self.assertEqual(
                events,
                [
                    "snapcraft clean washi --use-lxd",
                    "snapcraft pack --use-lxd",
                    "sudo -v",
                    "process:SIGTERM",
                    "sudo snap install ./washi_1.0.0_amd64.snap --dangerous",
                    "snap install ./washi_1.0.0_amd64.snap --dangerous",
                    "setsid -f snap run washi",
                ],
            )

    def test_rebuild_snap_skips_relaunch_when_not_running(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, log_file, _pid_file, env = _setup_hermetic_env(
                Path(tmp), display=":0"
            )
            result = subprocess.run(
                ["bash", str(script)],
                capture_output=True,
                text=True,
                env=env,
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

            events = log_file.read_text(encoding="utf-8").splitlines()
            self.assertIn("snap install ./washi_1.0.0_amd64.snap --dangerous", events)
            self.assertFalse(any(line.startswith("setsid ") for line in events))

    def test_rebuild_snap_keeps_app_running_if_sudo_auth_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, log_file, pid_file, env = _setup_hermetic_env(
                Path(tmp), sudo_v_exit=1, display=":0"
            )
            proc = _spawn_dummy_snap_process(log_file, pid_file)
            try:
                result = subprocess.run(
                    ["bash", str(script)],
                    capture_output=True,
                    text=True,
                    env=env,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertIsNone(proc.poll())
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=2)

            events = log_file.read_text(encoding="utf-8").splitlines()
            self.assertFalse(any(line.startswith("snap install") for line in events))
            self.assertNotIn("process:SIGTERM", events)

    def test_rebuild_snap_deps_cleans_both_parts_in_one_call(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, log_file, _pid_file, env = _setup_hermetic_env(
                Path(tmp), display=":0"
            )
            result = subprocess.run(
                ["bash", str(script), "--deps"],
                capture_output=True,
                text=True,
                env=env,
            )
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

            events = log_file.read_text(encoding="utf-8").splitlines()
            clean_events = [
                line for line in events if line.startswith("snapcraft clean")
            ]
            self.assertEqual(clean_events, ["snapcraft clean runtime-deps washi --use-lxd"])

    def test_rebuild_snap_rejects_unknown_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            for bad_flag in ("--dep", "--fast"):
                case_dir = tmp_path / bad_flag.lstrip("-")
                script, log_file, _pid_file, env = _setup_hermetic_env(
                    case_dir, display=":0"
                )
                result = subprocess.run(
                    ["bash", str(script), bad_flag],
                    capture_output=True,
                    text=True,
                    env=env,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("Usage:", result.stderr)
                self.assertFalse(log_file.exists())

    def test_rebuild_snap_help_exits_zero_without_running_snapcraft(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, log_file, _pid_file, env = _setup_hermetic_env(
                Path(tmp), display=":0"
            )
            result = subprocess.run(
                ["bash", str(script), "--help"],
                capture_output=True,
                text=True,
                env=env,
            )
            self.assertEqual(result.returncode, 0)
            self.assertIn("Usage:", result.stdout)
            self.assertFalse(log_file.exists())


if __name__ == "__main__":
    unittest.main()
