# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""The HIL tests' hooks and fixtures (README.md): the radio and the SDR bench, the radio restored after every test,
opt-in skips, skip kinds on the reports, and the boards' own tests (boards/<id>/hil) skipped on other radios.
conftest.py registers this module as a plugin, so all of it reaches tests outside tests/hil too."""
import os

import pytest

import bringup_plugin
from hil_run import SERIAL_OFF, RigError
from rfoundry_hil import (DebugLinkError, Radio, SdrBench, TxBlockError, board_id, find_network_radios, find_ports, need_radio_tx,
                          skip, skip_kind, skip_mark)

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def own_board(path):
    """The board a test file belongs to (boards/<id>/hil/test_*.py), or None for a shared test."""
    parts = os.path.relpath(str(path), ROOT).split(os.sep)
    return parts[1] if len(parts) == 4 and parts[0] == "boards" and parts[2] == "hil" else None


def marked(item, name):
    """The test carries the marker (its own, its class's or its module's). Not item.keywords, which also holds the
    names of the directories above the test: a checkout in a directory named rf would be taken for the rf marker"""
    return item.get_closest_marker(name) is not None


def pytest_collection_modifyitems(config, items):
    for item in items:
        if (marked(item, "rf") or marked(item, "radio_tx")) and not config.getoption("--allow-rf"):
            if marked(item, "audio_smoke"):
                item.add_marker(skip_mark("opt_in", "DMR AUDIO NOT CHECKED: transmits; run the bench pass with "
                                                    "--allow-rf (README.md, Default bench pass)"))
            else:
                item.add_marker(skip_mark("opt_in", "transmits: run with --allow-rf"))
        elif marked(item, "usb_switch") and not config.getoption("--allow-usb-switch"):
            item.add_marker(skip_mark("opt_in", "re-enumerates the radio as a network adapter: run with "
                                                "--allow-usb-switch"))
        elif marked(item, "codeplug_write") and not config.getoption("--allow-codeplug-write"):
            item.add_marker(skip_mark("opt_in", "writes the codeplug: run with --allow-codeplug-write"))
        elif marked(item, "reboot") and not config.getoption("--allow-reboot"):
            item.add_marker(skip_mark("opt_in", "restarts the radio: run with --allow-reboot"))
        elif marked(item, "manual") and not config.getoption("--manual") and \
                not (marked(item, "by_ear") and config.getoption("--microphone")):
            item.add_marker(skip_mark("opt_in", "needs a person at the radio: run with --manual -s" +
                                      (", or --microphone to listen with it" if marked(item, "by_ear") else "")))


@pytest.hookimpl(wrapper=True)
def pytest_runtest_makereport(item, call):
    """A skip's kind (rfoundry_hil.skip) on its report (report.skip_kind) and in the test's user properties, which the
    JUnit XML writes: what a bring-up run and its result records read."""
    report = yield
    if report.skipped and not hasattr(report, "wasxfail"):
        report.skip_kind = skip_kind(call.excinfo.value if call.excinfo else report)
        if report.skip_kind and ("skip_kind", report.skip_kind) not in item.user_properties:
            item.user_properties.append(("skip_kind", report.skip_kind))
    return report


def _radio_object(pytestconfig, observe=False):
    """The run's one Radio on the debug link, opened once (the radio and radio_observer fixtures share it, so the port is
    never opened twice). Opening and ping only: with observe, not even a LINK_HOLD."""
    r = getattr(pytestconfig, "_rfoundry_radio", None)
    if r is not None:
        return r
    port = pytestconfig.getoption("--radio-port")
    if not port and not find_ports() and not find_network_radios():
        bringup_plugin.no_radio(pytestconfig, "no radio on USB (1FC9:0094, or one in USB network mode answering on "
                                            "UDP): plug it in or give --radio-port "
                                            "(DMR audio not checked either)")
    try:
        r = Radio(port, observe=True) if observe else Radio(port)
    except DebugLinkError as e:
        bringup_plugin.no_radio(pytestconfig, f"radio not reachable: {e}")
    try:
        r.ping()
    except BaseException as e:
        try:
            r.close()       # the port and any hold go back; a failure of the close never hides the error
        except Exception:
            pass
        if not isinstance(e, DebugLinkError):
            raise
        bringup_plugin.no_radio(pytestconfig, f"the radio doesn't answer the debug link (firmware without "
                                              f"CONFIG_DEBUGLINK?): {e}")
    pytestconfig._rfoundry_radio = r
    return r


@pytest.fixture(scope="session")
def observer_link(pytestconfig):
    """The run's debug link for observe_only tests: open, and nothing else. None of the radio fixture's start-up work
    runs for it (auto lock and language reset, the test TX limit, the firmware record), and nothing runs after it
    (restore, PTT release, TX limit off): reads only, and no LINK_HOLD. The radio fixture, when other tests in the run
    ask for it, does its own start-up on the same link."""
    r = _radio_object(pytestconfig, observe=True)
    yield r
    if not getattr(pytestconfig, "_rfoundry_radio_started", False):
        _end_or_fail(pytestconfig)      # else the radio fixture owns the end of the run and does it


@pytest.fixture
def radio_observer(observer_link):
    """The radio for a test marked observe_only. While the test runs its link sends no hold, not even the refresh of a
    hold the radio fixture took on the shared link."""
    observer_link.observing(True)
    yield observer_link
    observer_link.observing(False)


UNKNOWN = "_rfoundry_tx_unknown"    # on the pytest config: why this run's TX protection is not confirmed, else unset


def _end_session(pytestconfig):
    """The one end of the run's link, whichever fixture finishes first (the other finds nothing left to do). The session
    owns the writer state it promoted: the test TX limit is cleared if this run set it and has not cleared it, whether
    an ordinary test or only a test that owns the radio (radio_preflighted) promoted the link, then the link is closed.
    The limit is RAM state that survives a closed port, so closing alone would leave every transmission blocked. The
    clear is the writer's own (Radio.tx_gate_end takes the hold again if a failed start-up gave it up) and counts only
    when the radio reports the limit off. Returns what is still unresolved (the limit, or a PTT not confirmed
    released) as text, else None; the link is closed either way."""
    r = getattr(pytestconfig, "_rfoundry_radio", None)
    if r is None:
        return None
    pytestconfig._rfoundry_radio = None
    pytestconfig._rfoundry_radio_started = False
    pytestconfig._rfoundry_owned_started = False
    left = []
    try:
        if getattr(pytestconfig, UNKNOWN, None):
            try:
                r.hold_session()
                r.link.ptt(False)
            except (DebugLinkError, OSError) as e:
                left.append(f"PTT not confirmed released ({e})")
        for attempt in range(2):        # a lost reply is asked again once; the clear is idempotent
            if not r.tx_limit_on:
                break
            try:
                r.tx_gate_end()
            except (DebugLinkError, OSError) as e:     # serial errors are OSErrors: the port may be gone
                if attempt:
                    left.append(f"the test TX limit could not be cleared ({e}); a restart clears it")
    finally:
        try:
            r.close()
        except Exception:
            pass
    if left:
        print("rfoundry-hil: " + "; ".join(left))
    return "; ".join(left) or None


def _end_or_fail(pytestconfig):
    left = _end_session(pytestconfig)
    if left:
        pytest.fail(f"the run ended with its TX state unresolved: {left}", pytrace=False)


def pytest_sessionfinish(session):
    """The run's link is ended even when no fixture's teardown ran (a start-up that failed before any yield, a limit it
    could not clear then): the last chance to clear what this run set, reported in the exit status"""
    if _end_session(session.config):
        session.exitstatus = pytest.ExitCode.TESTS_FAILED


def _abandon_start(pytestconfig, r, shared):
    """The radio fixture's start-up failed: let go of what it took. The run's own TX limit is cleared first, verified.
    When that is not confirmed the link keeps its writer's hold and stays open and registered, so the session's end
    clears the limit as the writer it is (_end_session) and reports what is left; nothing is demoted before then. A link
    the observer opened stays open for it, as a read-only link; one this fixture opened is closed (that releases its hold)."""
    pytestconfig._rfoundry_radio_started = False
    pytestconfig._rfoundry_owned_started = False
    try:
        r.tx_gate_end()
    except Exception:
        pass
    if r.tx_limit_on:
        return
    if shared:
        try:
            r.release_hold()
        except Exception:
            pass
    else:
        try:
            r.close()
        except Exception:
            pass
        pytestconfig._rfoundry_radio = None


@pytest.fixture(scope="session")
def radio(pytestconfig):
    shared = getattr(pytestconfig, "_rfoundry_radio", None) is not None
    r = _radio_object(pytestconfig)
    try:
        r.hold_session()     # a link first opened by the observer holds the port from here
        bringup_plugin.remember_firmware(pytestconfig, r)
        run = pytestconfig.pluginmanager.get_plugin("rfoundry-hil-run")
        if run is not None:
            run.firmware_seen(dict(r.version()))
        if r.auto_lock_off():
            print("rfoundry-hil: auto lock was on (a run cut short in test_auto_lock?): set back to Off")
        lang = r.language_english()
        if lang:
            print(f"rfoundry-hil: the radio's language was {lang}: set back to English (the tests read English text)")
        r.tx_gate(False)        # blocked from the start: module fixtures run before any test's own gate
    except BaseException:
        _abandon_start(pytestconfig, r, shared)
        raise
    pytestconfig._rfoundry_radio_started = True      # only a complete start-up: the observer closes the link otherwise
    yield r
    _end_or_fail(pytestconfig)


class CleanupError(AssertionError):
    """Two or more cleanup phases after a test failed; each ran regardless of the others"""


def _ptt_up(r, tries=2):
    """PTT released and confirmed by the radio's answer: None, else the last error (a key-up can lose its reply on a
    shared cable line, so it is asked again once)"""
    err = None
    for _ in range(tries):
        try:
            r.link.ptt(False)
            return None
        except (DebugLinkError, OSError) as e:
            err = e
    return err


def _reblock(r, tries=2):
    """Every transmission blocked and the radio reporting it (Radio.tx_gate confirm): None, else the last error. Firmware
    without the test TX limit has nothing to confirm; the request check (layer 1) is all there is there."""
    err = None
    for _ in range(tries):
        try:
            r.tx_gate(False, confirm=r.tx_limit_supported)
            return None
        except (DebugLinkError, OSError) as e:
            err = e
    return err


def _teardown(config, r, restore, snap, reblock):
    """The cleanup after a test that used the radio: the PTT release, the restore and (reblock) the TX block each run
    whatever the one before raised, then every failure is raised together. A PTT release or a TX block that is not
    confirmed leaves the run's TX protection unknown (UNKNOWN): no later test starts until a fresh release and block are
    confirmed (_require_tx_protection), so nothing runs, even read-only, under a list or a key that may still be down."""
    errors, unknown = [], []
    err = _ptt_up(r)
    if err is not None:
        errors.append(err)
        unknown.append(f"PTT not confirmed released ({err})")
    try:
        restore(snap)
    except Exception as e:
        errors.append(e)
    if reblock or err is not None:
        err = _reblock(r)
        if err is not None:
            errors.append(err)
            unknown.append(f"the TX block is not confirmed ({err})")
    if unknown:
        setattr(config, UNKNOWN, "; ".join(unknown))
    if len(errors) == 1:
        raise errors[0]
    if errors:
        raise CleanupError("; ".join(f"{type(e).__name__}: {e}" for e in errors)) from errors[0]


def _require_tx_protection(config):
    """No test runs while a transition of the run's TX protection is unconfirmed (UNKNOWN). The run's own writer asks
    for a fresh release of PTT and a confirmed block first; when that works the run goes on, else the test fails."""
    why = getattr(config, UNKNOWN, None)
    if not why:
        return
    r = getattr(config, "_rfoundry_radio", None)
    err = None
    if r is None:
        err = "the radio's link is gone"
    else:
        try:
            r.hold_session()
        except (DebugLinkError, OSError) as e:
            err = e
        if err is None:
            err = _ptt_up(r) or _reblock(r)
    if err is not None:
        pytest.fail(f"TX protection is unknown ({why}) and could not be confirmed again ({err}): no test runs until "
                    "it is", pytrace=False)
    delattr(config, UNKNOWN)
    print(f"rfoundry-hil: TX protection confirmed again ({why})")


@pytest.fixture(autouse=True)
def board_only(request):
    """A board's own test runs only on that board's radio: other_board anywhere else."""
    _require_tx_protection(request.config)
    bid = own_board(request.node.path)
    if bid is None:
        return
    # observe_only: the board check reads the version over the open link, with none of the radio fixture's start-up work
    # (a write to the radio's settings, its TX limit, its restore after the test)
    if request.node.get_closest_marker("observe_only") is not None:
        only_on(bid, request.getfixturevalue("radio_observer"))
        return
    # radio_preflight: the same, read-only, around the check alone. radio_preflighted promotes the link to the run's
    # writer after its own eligibility check, so the link must not stay read-only for the test (radio_observer would)
    if request.node.get_closest_marker("radio_preflight") is not None:
        link = request.getfixturevalue("observer_link")
        link.observing(True)
        try:
            only_on(bid, link)
        finally:
            link.observing(False)
        return
    only_on(bid, request.getfixturevalue("radio"))


def only_on(bid, radio):
    """Skip other_board unless the radio is board bid."""
    name = radio.version().get("board", "")
    if board_id(name) != bid:
        skip("other_board", f"a test of boards/{bid}; this radio is {board_id(name) or name or 'unknown'}")


@pytest.fixture(autouse=True)
def radio_can_tx(request):
    """A radio_tx test on a radio that can't transmit: not_built."""
    if request.node.get_closest_marker("radio_tx") is not None and "radio" in request.fixturenames:
        need_radio_tx(request.getfixturevalue("radio"))


@pytest.fixture(autouse=True)
def restore_radio(request):
    """Every test that uses the radio leaves it as it found it (channel / VFO, zone, power, squelch, monitor), and runs
    with every transmission blocked unless marked radio_tx (Radio.tx_gate). A radio_tx test is blocked again after it,
    so nothing between tests (module fixtures, a module without the radio's serial link) can transmit."""
    # test_tcp_services.py's module fixture "net" has the radio on the network (its serial link closed) for the whole
    # module and puts it back on serial itself: nothing to snapshot over serial then; so does test_webctl_ctl.py's
    # "ws", whose test puts the radio back where it was. test_ppp_link.py's "ppp" has PPP on the serial port, which
    # a debug link frame there would end (ppp.md 4); its tests change nothing
    if "radio" not in request.fixturenames or any(f in request.fixturenames for f in SERIAL_OFF):
        yield
        return
    r = request.getfixturevalue("radio")
    if getattr(r.link, "air", False):
        # Over the air the radio refuses every write (debuglink.md 7.3), so a test can only change it in a detour,
        # which the radio puts back itself: nothing to snapshot, and each read would be a burst on the channel
        r.tx_gate(False)
        yield
        return
    may_transmit = "radio_tx" in request.keywords
    r.tx_gate(may_transmit)
    snap = r.snapshot()
    try:
        yield
    finally:
        # a radio_tx test is blocked again after it, confirmed; an ordinary test already was
        _teardown(request.config, r, r.restore, snap, may_transmit)


@pytest.fixture
def radio_preflighted(request, observer_link):
    """The radio for a test that owns it from its first key, marked radio_preflight(check=...). check(radio) reads the
    radio and returns why this test cannot run on it as it is now, or None; it runs on the read-only link, so a write
    raises. A radio that is not eligible skips the test (kind state) with nothing written: no auto lock or language
    reset, no key, no TX limit, no restore. An eligible one is promoted to the run's writer: the hold, the TX block (confirmed in force, or
    the test skips: not_built), then
    the auto lock and language reset (no key goes out before the block), the check again with the same identity, the
    TX limit (blocked unless the test is radio_tx), and a snapshot. The restore after the test is Radio.restore_owned: the channel first, and no raw Monitor request or key at
    all; the TX block is set again even if the restore raises. Ordinary tests keep the radio fixture and restore_radio unchanged."""
    mark = request.node.get_closest_marker("radio_preflight")
    # check= by keyword: pytest reads a mark given one bare function as a decoration of that function
    check = mark.kwargs.get("check") if mark is not None else None
    if check is None:
        raise pytest.UsageError("radio_preflighted needs @pytest.mark.radio_preflight(check=function)")

    def eligible(r):
        r.observing(True)
        try:
            return check(r)
        finally:
            r.observing(False)

    pre = observer_link
    if getattr(pre.link, "air", False):
        skip("state", "over the air the radio refuses writes: this test needs the cable")
    why = eligible(pre)
    if why:
        skip("state", why)
    first = pre.identity()
    r = pre
    may_transmit = request.node.get_closest_marker("radio_tx") is not None
    try:
        _owned_start(request.config, r)         # the hold and the confirmed TX block come before any key
        why = eligible(r)                             # the settings reset may have moved the radio
        if why is None and r.identity() != first:
            why = "the radio moved while it was prepared"
        if why:
            skip("state", why)
        if may_transmit:
            need_radio_tx(r)
        r.tx_gate(may_transmit)
        snap = r.snapshot_owned()
        if snap["identity"] != first:
            skip("state", "the radio moved while it was prepared")
    except BaseException:
        # nothing keyed: the limit goes back to the block it was set to first, confirmed or surfaced like any other
        if r.tx_limit_on:
            err = _reblock(r)
            if err is not None:
                setattr(request.config, UNKNOWN, f"the TX block is not confirmed ({err})")
        raise
    try:
        yield r
    finally:
        # the restore after the test is restore_owned; the TX block is set again, confirmed, even if the restore raised
        _teardown(request.config, r, r.restore_owned, snap, True)


def _owned_start(pytestconfig, r):
    """The writer's promotion for a test that owns the radio, in the order that blocks transmission before any key: the
    hold, the TX block confirmed as in force (without the test TX limit there is nothing to stop what the radio sends by
    itself, so the test skips, not_built), then, once per run, the settings reset (auto lock, language). The run's link
    stays the session's to end (_end_session): when it was promoted here, the limit is cleared there. After the radio
    fixture's own start-up the writer is already promoted: the hold and the block are renewed and nothing more."""
    ordinary = getattr(pytestconfig, "_rfoundry_radio_started", False)
    try:
        r.hold_session()
        r.tx_gate(False, confirm=True)
        if not ordinary and not getattr(pytestconfig, "_rfoundry_owned_started", False):
            bringup_plugin.remember_firmware(pytestconfig, r)
            run = pytestconfig.pluginmanager.get_plugin("rfoundry-hil-run")
            if run is not None:
                run.firmware_seen(dict(r.version()))
            if r.auto_lock_off():
                print("rfoundry-hil: auto lock was on (a run cut short in test_auto_lock?): set back to Off")
            lang = r.language_english()
            if lang:
                print(f"rfoundry-hil: the radio's language was {lang}: set back to English (the tests read English "
                      "text)")
            pytestconfig._rfoundry_owned_started = True
    except TxBlockError as e:
        if not ordinary:
            _abandon_start(pytestconfig, r, True)
        if e.missing:
            skip("not_built", f"{e}: this test needs every transmission blocked before its first key")
        raise
    except BaseException:
        if not ordinary:
            _abandon_start(pytestconfig, r, True)
        raise


@pytest.fixture(scope="session")
def sdr_bench(pytestconfig):
    b = SdrBench(allow_rf=pytestconfig.getoption("--allow-rf"),
                 wait_max=pytestconfig.getoption("--bench-wait-max"), api=pytestconfig.getoption("--bench-api"),
                 api_rx=pytestconfig.getoption("--bench-api-rx"),
                 api_level=pytestconfig.getoption("--bench-api-level"),
                 continue_on_bench_error=pytestconfig.getoption("--continue-on-bench-error"))
    if not b.api:
        skip("bench", "no bench board: give --bench-api HOST[:PORT] (no bench test runs, the DMR audio smoke neither)")
    if not b.reachable():
        # Given and not there: the rig is broken, and every bench test would skip; the run stops (hil_run.py)
        raise RigError(f"bench board {b.api} (receive {b.api_rx}) not answering on the line protocol, with a TX "
                       "frequency and its receiver running")
    yield b
    b.remove_run_dirs()


@pytest.fixture(scope="session")
def sdr_bench_2(pytestconfig):
    """A second bench transmitter (--bench-api-2), for a test that needs two signals at once"""
    api = pytestconfig.getoption("--bench-api-2")
    if not api:
        skip("bench", "no second bench transmitter: give --bench-api-2 HOST[:PORT]")
    b = SdrBench(allow_rf=pytestconfig.getoption("--allow-rf"), wait_max=pytestconfig.getoption("--bench-wait-max"),
                 api=api, api_level=pytestconfig.getoption("--bench-api-level"),
                 continue_on_bench_error=pytestconfig.getoption("--continue-on-bench-error"))
    if not b.reachable():
        skip("bench", f"the second bench board {b.api} not answering on the line protocol, with a TX frequency and "
                      "its receiver running")
    yield b
    b.remove_run_dirs()


@pytest.fixture
def shots(pytestconfig, tmp_path):
    d = pytestconfig.getoption("--shots")
    if d:
        os.makedirs(d, exist_ok=True)
        return d
    return str(tmp_path)


@pytest.fixture
def backup_dir(pytestconfig, tmp_path):
    """Where codeplug_write tests keep their codeplug backups (--codeplug-backup-dir, else the test's tmp dir)."""
    return pytestconfig.getoption("--codeplug-backup-dir") or str(tmp_path)
