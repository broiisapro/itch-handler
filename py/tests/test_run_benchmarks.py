"""Tests for scripts/run_benchmarks.sh with stand-ins for the machine and the programs."""

import os
import shutil
import subprocess
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "run_benchmarks.sh"


def program(path: Path, body: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"#!/usr/bin/env bash\n{body}\n")
    path.chmod(0o755)
    return path


class Machine:
    """A repository holding the script, and a PATH with a made-up Mac on it."""

    def __init__(self, root: Path):
        self.root = root
        self.repo = root / "repo"
        self.results = root / "results"
        self.calls = root / "calls"
        self.input = root / "day.gz"
        self.input.write_bytes(b"x")
        (self.repo / "scripts").mkdir(parents=True)
        self.script = self.repo / "scripts" / SCRIPT.name
        shutil.copy(SCRIPT, self.script)

        self.bin = root / "bin"
        self.load("0.80")
        self.power("AC Power", low_power=0)
        program(self.bin / "caffeinate", 'shift\nexec "$@"')
        program(self.bin / "vm_stat", 'echo "Swapouts:  7."')
        program(self.bin / "cmake", f'echo "cmake $*" >>"{self.calls}"')
        self.itch = self.fake_itch(self.root / "itch")

    def load(self, value: str) -> None:
        program(self.bin / "sysctl", f'echo "{{ {value} 1.00 1.00 }}"')

    def power(self, source: str, low_power: int) -> None:
        program(
            self.bin / "pmset",
            f"""if [[ "$*" == "-g batt" ]]; then
  echo "Now drawing from '{source}'"
else
  echo " lowpowermode         {low_power}"
fi""",
        )

    def fake_itch(self, path: Path, status: int = 0) -> Path:
        return program(path, f'echo "itch $*" >>"{self.calls}"\necho "the table"\nexit {status}')

    def run(self, *args: str, built: bool = False, **env: str) -> subprocess.CompletedProcess:
        command = ["bash", str(self.script), "--input", str(self.input), "--out", str(self.results)]
        if not built:
            command += ["--itch", str(self.itch)]
        path = f"{self.bin}{os.pathsep}{os.environ['PATH']}"
        return subprocess.run(
            [*command, *args],
            env=os.environ
            | {"PATH": path, "HOME": str(self.root), "ITCH_SETTLE_SECONDS": "0"}
            | env,
            capture_output=True,
            text=True,
            timeout=60,
        )

    def called(self) -> list[str]:
        return self.calls.read_text().splitlines() if self.calls.exists() else []

    def saved(self) -> list[Path]:
        return sorted(self.results.iterdir()) if self.results.exists() else []


@pytest.fixture
def mac(tmp_path) -> Machine:
    return Machine(tmp_path)


def test_a_quiet_mac_runs_all_three_modes_five_times(mac):
    result = mac.run()
    assert result.returncode == 0, result.stderr
    assert mac.called() == [
        f"itch bench --input {mac.input} --mode decode,book,e2e --repetitions 5"
        " --threads 1,2 --inflate zlib,zlib-ng"
    ]
    [saved] = mac.saved()
    assert saved.name.startswith("benchmark-") and saved.suffix == ".txt"
    lines = saved.read_text().splitlines()
    assert "power: AC, Low Power Mode off" in lines
    assert "load before: 0.80 (limit 2.5)" in lines
    assert "the table" in lines
    assert lines[-2:] == ["load after: 0.80", "swapped out during the run: 0 MB"]
    assert "TRIAL" not in saved.read_text()
    assert "the table" in result.stdout


@pytest.mark.parametrize(
    ("setup", "said"),
    [
        (lambda mac: mac.load("6.20"), "busy: load average 6.20"),
        (lambda mac: mac.power("Battery Power", 0), "on battery"),
        (lambda mac: mac.power("AC Power", 1), "Low Power Mode"),
    ],
)
def test_it_refuses_a_mac_that_is_not_ready(mac, setup, said):
    setup(mac)
    result = mac.run()
    assert result.returncode == 1
    assert said in result.stderr
    assert mac.called() == []
    assert mac.saved() == []


def test_it_waits_at_the_start_for_a_load_that_is_still_falling(mac):
    # Apps that were just closed leave the average high. After one wait it has fallen.
    mac.load("6.20")
    quiet = r'#!/usr/bin/env bash\necho "{ 0.80 1.00 1.00 }"\n'
    program(mac.bin / "sleep", f"""printf '{quiet}' >"{mac.bin / "sysctl"}" """)
    result = mac.run(ITCH_SETTLE_SECONDS="600")
    assert result.returncode == 0, result.stderr
    assert "load average 6.20, the limit is 2.5" in result.stdout
    [saved] = mac.saved()
    assert "load before: 0.80 (limit 2.5)" in saved.read_text().splitlines()


def test_a_load_that_cannot_be_compared_counts_as_busy(mac):
    # An awk that fails whenever it is given values to compare.
    program(mac.bin / "awk", '[[ "$1" == -v ]] && exit 2\nexec /usr/bin/awk "$@"')
    result = mac.run()
    assert result.returncode == 1
    assert "busy" in result.stderr
    assert mac.called() == []


def test_a_load_that_cannot_be_read_is_refused(mac):
    program(mac.bin / "sysctl", "echo nothing")
    result = mac.run()
    assert result.returncode == 1
    assert "can't read the load average" in result.stderr


def swapping(mac: Machine, pages: int) -> None:
    """A vm_stat that counts `pages` more swapped out each time it is asked."""
    count = mac.root / "swapouts"
    program(
        mac.bin / "vm_stat",
        f"""n=$(cat "{count}" 2>/dev/null || echo 640)
echo $((n + {pages})) >"{count}"
echo "Mach Virtual Memory Statistics: (page size of 16384 bytes)"
echo "Swapouts:                                $n." """,
    )


def test_a_run_that_swapped_is_kept_but_marked_as_unusable(mac):
    swapping(mac, 100_000)
    result = mac.run()
    assert result.returncode == 1
    assert "ran short of memory" in result.stderr
    [saved] = mac.saved()
    lines = saved.read_text().splitlines()
    assert "swapped out during the run: 1562 MB" in lines
    assert lines[-1] == "DO NOT USE: the machine ran short of memory during the run"


@pytest.mark.parametrize(("pages", "megabytes"), [(0, 0), (6000, 93)])
def test_little_or_no_swapping_is_only_written_down(mac, pages, megabytes):
    swapping(mac, pages)
    assert mac.run().returncode == 0
    assert f"swapped out during the run: {megabytes} MB" in mac.saved()[0].read_text()


def test_the_load_limit_can_be_given_and_is_written_down(mac):
    mac.load("3.10")
    assert mac.run("--max-load", "4").returncode == 0
    assert "load before: 3.10 (limit 4)" in mac.saved()[0].read_text()


def test_a_trial_runs_anywhere_on_a_short_piece_and_says_so(mac):
    mac.load("9.00")
    mac.power("Battery Power", 1)
    result = mac.run("--trial")
    assert result.returncode == 0, result.stderr
    assert mac.called() == [
        f"itch bench --input {mac.input} --mode decode,book,e2e --repetitions 5"
        " --threads 1,2 --inflate zlib,zlib-ng --max-messages 2000000"
    ]
    [saved] = mac.saved()
    assert saved.name.startswith("trial-")
    assert saved.read_text().startswith("TRIAL RUN: not a measurement\n")


@pytest.mark.parametrize(
    "args",
    [
        ("--repetitions", "4"),
        ("--repetitions", "many"),
        ("--max-load", "low"),
        ("--input",),
        ("--speed",),
    ],
)
def test_wrong_usage(mac, args):
    result = mac.run(*args)
    assert result.returncode == 2, result.stderr
    assert mac.called() == []


def test_more_runs_can_be_asked_for(mac):
    assert mac.run("--repetitions", "9").returncode == 0
    assert "--repetitions 9 " in mac.called()[0]


def test_a_missing_input_is_refused_before_anything_is_built(mac):
    mac.input.unlink()
    result = mac.run(built=True)
    assert result.returncode == 1
    assert "fetch_sample.py" in result.stderr
    assert mac.called() == []


def test_a_failed_benchmark_leaves_no_result_file(mac):
    mac.fake_itch(mac.itch, status=1)
    assert mac.run().returncode == 1
    assert mac.saved() == []


def test_it_builds_the_release_program_and_uses_it(mac):
    mac.fake_itch(mac.repo / "build" / "release" / "itch")
    result = mac.run(built=True)
    assert result.returncode == 0, result.stderr
    assert mac.called()[:2] == ["cmake --preset release", "cmake --build --preset release"]
    assert mac.called()[2].startswith("itch bench ")


def test_it_waits_after_building_and_gives_up_if_the_mac_stays_busy(mac):
    mac.fake_itch(mac.repo / "build" / "release" / "itch")
    # The build leaves the machine busy.
    program(mac.bin / "cmake", f"""echo "{{ 7.00 1.00 1.00 }}" >"{mac.root}/load" """)
    program(mac.bin / "sysctl", f'cat "{mac.root}/load" 2>/dev/null || echo "{{ 0.50 1 1 }}"')
    result = mac.run(built=True, ITCH_SETTLE_SECONDS="0")
    assert result.returncode == 1
    assert "busy: load average 7.00" in result.stderr
    assert mac.saved() == []


def test_uncommitted_changes_are_refused(mac):
    git = ["git", "-C", str(mac.repo), "-c", "user.name=t", "-c", "user.email=t@example.com"]
    subprocess.run([*git, "init", "-q"], check=True)
    subprocess.run([*git, "add", "."], check=True)
    subprocess.run([*git, "commit", "-qm", "x", "--no-gpg-sign"], check=True)
    mac.script.write_text(mac.script.read_text() + "# changed\n")
    mac.fake_itch(mac.repo / "build" / "release" / "itch")
    result = mac.run(built=True)
    assert result.returncode == 1
    assert "uncommitted" in result.stderr
    assert mac.saved() == []
