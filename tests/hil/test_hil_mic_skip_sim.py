# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The microphone cable test is skipped before anything reaches a serial port, also with every opt-in given: no open,
so no PTT, no quiet over and no raw write. The same run with the skip mark taken off does try to open the port, so the
check can see it. An inner pytest run with serial_for_url replaced; no radio."""
import os
import subprocess
import sys

import pytest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PORT = "/dev/crucci-no-radio"
PLUGIN = """
import os
import serial

def refused(*a, **k):
    with open(os.environ["MIC_SKIP_OPENED"], "a") as f:
        f.write("opened\\n")
    raise OSError("no port in this run")

serial.serial_for_url = serial.Serial = refused

def pytest_collection_modifyitems(items):
    if os.environ.get("MIC_SKIP_UNMARK"):
        for item in items:
            item.function.pytestmark = [m for m in item.function.pytestmark if m.name != "skip"]
            item.own_markers[:] = [m for m in item.own_markers if m.name != "skip"]
"""


def inner(tmp_path, *options, unmark=False):
    (tmp_path / "mic_skip_plugin.py").write_text(PLUGIN)
    opened = tmp_path / "opened"
    env = dict(os.environ, MIC_SKIP_OPENED=str(opened), RFOUNDRY_PORT=PORT, RFOUNDRY_HIL_PORT=PORT,
               RFOUNDRY_HIL_RADIO_PORT=PORT, PYTHONPATH=os.pathsep.join(filter(None, [str(tmp_path),
                                                                                  os.environ.get("PYTHONPATH")])))
    env.pop("MIC_SKIP_UNMARK", None)
    if unmark:
        env["MIC_SKIP_UNMARK"] = "1"
    out = subprocess.run([sys.executable, "-m", "pytest", "-p", "mic_skip_plugin", "-p", "no:cacheprovider",
                          "tests/hil/test_mic_uart_inject.py", "-rs", "-q", "--radio-port", PORT, *options],
                         cwd=ROOT, env=env, capture_output=True, text=True, timeout=120).stdout
    return out, opened.exists()


@pytest.mark.parametrize("options", [(), ("--mic-inject", "--allow-rf"),
                                     ("--mic-inject", "--mic-inject-any", "--allow-rf")])
def test_the_microphone_test_is_skipped_before_the_port_is_opened(tmp_path, options):
    out, opened = inner(tmp_path, *options)
    assert "1 skipped" in out and "[not_built]" in out and "follow-up" in out, out
    assert not opened, out


def test_without_the_mark_the_same_run_reaches_for_the_port(tmp_path):
    out, opened = inner(tmp_path, "--mic-inject", "--allow-rf", unmark=True)
    assert opened, out
