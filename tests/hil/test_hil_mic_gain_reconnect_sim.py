# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594: the mic gain test gets its link back through Radio.reconnect, the one reconnect flow. The real Radio and DebugLink
over the fake serial port of test_hil_round7_sim: the chip's UID is read before any hold, the PTT release and the TX block
are confirmed before the writer is set up, and a failed wait leaves no foreign hold and no half-installed link."""
import pytest

from rfoundry_debug import INFO_CHIP, LINK_HOLD, PTT
from test_hil_round7_sim import OTHER_UID, RadioPort, ports, secured_radio  # noqa: F401  (ports: the fixture)
from test_mic_gain import wait_link


def test_the_uid_is_read_before_the_hold_and_the_release_and_block_before_the_grant(ports):
    radio, original = secured_radio(ports)
    original.closed = True
    restored = RadioPort()
    restored.limit = ("block", 0)
    restored.ptt_down = True
    ports.queue.append(restored)

    wait_link(radio, timeout=1)

    cmds = restored.cmds()
    assert cmds.index(INFO_CHIP) < cmds.index(LINK_HOLD), restored.sent
    assert PTT in cmds and not restored.ptt_down, restored.sent
    assert radio.link.secured and radio.link.s._port is restored


def test_a_foreign_radio_at_the_same_path_is_never_held_nor_installed(ports):
    radio, original = secured_radio(ports)
    original.closed = True
    foreign = RadioPort(uid=OTHER_UID)
    foreign.limit = ("block", 0)
    ports.queue.append(foreign)

    with pytest.raises(AssertionError, match="didn't answer"):
        wait_link(radio, timeout=1)

    assert LINK_HOLD not in foreign.cmds(), foreign.sent
    assert radio.link.s._port is not foreign


def test_an_ordinary_radio_that_restarted_is_blocked_and_secured_before_the_wait_ends(ports):
    radio, original = secured_radio(ports)
    original.closed = True
    restored = RadioPort()
    ports.queue.append(restored)

    wait_link(radio, timeout=1)

    assert radio.link.secured and restored.limit == ("block", 0), restored.sent


def test_a_wait_that_ends_unanswered_raises_and_nothing_is_installed(ports):
    radio, original = secured_radio(ports)
    original.closed = True
    old = radio.link

    def no_port():
        raise OSError("the cable is out")
    ports.default = no_port

    with pytest.raises(AssertionError, match="didn't answer"):
        wait_link(radio, timeout=1)

    assert len(ports.opened) == 1, "no second port was opened"
    assert radio.link is old
