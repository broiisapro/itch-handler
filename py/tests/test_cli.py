import subprocess
import sys
from importlib.metadata import version


def run(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-m", "itchtools", *args], capture_output=True, text=True, check=False
    )


def test_version_is_the_installed_one():
    result = run("--version")
    assert result.returncode == 0
    assert result.stdout == f"itchtools {version('itchtools')}\n"


def test_no_command_is_wrong_usage():
    result = run()
    assert result.returncode == 2
    assert "usage: itchtools" in result.stderr
