# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The run's TX protection and its cleanup, through the real fixtures in an inner pytest session over a fake debug link
(No radio: these run anywhere). Every transition of the test TX limit and of PTT is confirmed or surfaced, and a run
whose protection is unknown runs no further test:

  - the block after a transmitting test is confirmed; a failure is a teardown error and no later test runs unprotected;
  - a writer that promoted the link keeps its authority until its own TX limit is cleared and read back as off;
  - each cleanup phase (PTT release, reblock, restore) runs whatever the one before raised, except that no restore
    runs while the PTT is not confirmed released (hil_session.py);
  - a targeted restore (VFO frequency) is sent only after the radio reported the VFO the snapshot was taken on;
  - the snapshot and its identity come from one view."""
import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
import test_hil_preflight_sim as S

pytest_plugins = ["pytester"]

EXTRA = '''

@pytest.mark.radio_tx
def test_tx(radio):
    pass


def test_watch(radio_observer):
    assert radio_observer.core()["txlim"] != "list", "RAN under the transmit list"


def test_moves_ordinary(radio):
    radio.link.zone_pos(2)


@pytest.mark.radio_preflight(check=lambda r: None)
def test_moves_owned(radio_preflighted):
    radio_preflighted.link.zone_pos(2)


def test_vfo_moves_ordinary(radio):
    radio.link.vfo_index, radio.link.rx_hz = "1", "446000000"


@pytest.mark.radio_preflight(check=lambda r: None)
def test_vfo_moves_owned(radio_preflighted):
    radio_preflighted.link.vfo_index, radio_preflighted.link.rx_hz = "1", "446000000"
'''


class Link(S.FakeLink):
    """FakeLink with a VFO index and frequency, and failures injected per operation (before the operation takes effect)."""

    def __init__(self, **kw):
        self.fail = {}                  # operation -> exceptions raised one per call
        self.vfo_index, self.rx_hz, self.vfo_sets = "0", "146520000", []
        self.view_hook = None
        self.read_only_saw = []         # the TX limit every read-only read of the core view saw
        super().__init__(**kw)

    def _write(self, what):
        q = self.fail.get(what)
        if q:
            exc = q.pop(0)              # None: this call goes through
            if exc is not None:
                self.attempts.append(what)
                raise exc
        super()._write(what)

    def view(self, sections):
        out = super().view(sections)
        if self.read_only and "core" in sections:
            self.read_only_saw.append(self.txlim)
        if "core" in sections:
            out.update(vfo_index=self.vfo_index, rx_hz=self.rx_hz)
        if self.view_hook:
            self.view_hook(self)
        return out

    def release(self):
        """the hold handed back (the real link does; the fake had none, so a demotion never took effect)"""

    def vfo_set(self, hz):
        super().vfo_set(hz)
        self.vfo_sets.append((self.vfo_index, hz))
        self.rx_hz = str(hz)


@pytest.fixture
def world(monkeypatch):
    monkeypatch.setattr(S, "FakeLink", Link)
    monkeypatch.setattr(S, "INNER_TESTS", S.INNER_TESTS + EXTRA)
    monkeypatch.setattr(S, "INNER_CONFTEST", S.INNER_CONFTEST.replace(
        "restore_radio)", "restore_radio, radio_observer)"))
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])
    return lambda **kw: S.world(monkeypatch, **kw)


def fail_block(link, *, after_list=True, times=99, exc=D.DebugLinkError):
    """tx_limit(block=True) raises from the first time a list was set (the transmitting test's reblock on)"""
    orig, state = link.tx_limit, {"list": False, "n": 0}

    def tx_limit(block=False, mhz=()):
        if mhz:
            state["list"] = True
        elif block and (state["list"] or not after_list) and state["n"] < times:
            state["n"] += 1
            raise exc("port gone")
        orig(block, mhz)
    link.tx_limit = tx_limit


def outcomes(res):
    return res.parseoutcomes()


# ── findings 1 and 2: a block that fails is not forgotten, and the writer keeps its cleanup authority ────────────

def test_a_reblock_that_fails_after_a_transmitting_test_is_surfaced_and_no_test_runs_under_the_list(pytester, world):
    link = world()
    fail_block(link)
    res = S.run_inner(pytester, "test_tx", "test_watch")
    res.stdout.fnmatch_lines(["*ERROR at teardown of test_tx*"])
    assert "RAN under the transmit list" not in res.stdout.str()
    assert not [k for k in outcomes(res) if k == "failed"]
    # The end cannot read the block back, so it clears nothing: a clear needs the PTT released and the block confirmed
    # fresh first (Radio.tx_gate_end). The limit stays (RAM only, a restart clears it) and the run reports it.
    assert link.txlim == "list" and (False, ()) not in link.tx_limits
    assert res.ret != 0 and "unresolved" in res.stdout.str()


def test_a_reblock_that_fails_once_is_retried_and_confirmed_before_the_next_test(pytester, world):
    link = world()
    fail_block(link, times=1)
    res = S.run_inner(pytester, "test_tx", "test_watch")
    assert outcomes(res) == {"passed": 2}       # confirmed block: nothing left unresolved
    assert link.tx_limits[-2:] == S.BLOCK_THEN_CLEAR


def test_an_unconfirmed_reblock_is_a_failure_not_a_pass(pytester, world):
    link = world()
    orig = link.tx_limit

    def tx_limit(block=False, mhz=()):
        orig(block, mhz)
        if block and link.tx_limits.count((True, ())) > 1:
            link.txlim = "list"          # the radio takes the request and still shows the list
    link.tx_limit = tx_limit
    res = S.run_inner(pytester, "test_tx", "test_watch")
    # a list is only asked for from a block the radio shows: it shows a list instead, so no list is requested at all
    res.stdout.fnmatch_lines(["*ERROR at setup of test_tx*"])
    assert "RAN under the transmit list" not in res.stdout.str()
    assert not [m for _, m in link.tx_limits if m], link.tx_limits


def test_a_failed_promotion_with_a_lost_clear_still_clears_at_the_end_of_the_run(pytester, world):
    link = world(auto_lock="30", fail_key=1)
    orig, lost = link.tx_limit, []

    def tx_limit(block=False, mhz=()):
        if not block and not mhz and not lost:
            lost.append(1)
            raise D.DebugLinkError("lost")
        orig(block, mhz)
    link.tx_limit = tx_limit
    res = S.run_inner(pytester, "test_clean")
    assert outcomes(res).get("errors", 0) >= 1
    assert lost and link.txlim == "off"          # the run's own clear went through as the writer it was


def test_a_clear_the_radio_does_not_confirm_is_reported_at_the_end(pytester, world):
    link = world()
    orig = link.tx_limit

    def tx_limit(block=False, mhz=()):
        orig(block, mhz)
        if not block and not mhz:
            link.txlim = "block"        # accepted, and still blocking: not cleared
    link.tx_limit = tx_limit
    res = S.run_inner(pytester, "test_clean")
    assert outcomes(res).get("errors") == 1
    res.stdout.fnmatch_lines(["*TX limit*"])


# ── finding 4: the cleanup phases are independent, and an uncertain PTT release fails closed ─────────────────────

@pytest.mark.parametrize("test", ["test_moves_ordinary", "test_moves_owned"])
def test_a_ptt_release_that_fails_once_does_not_skip_the_restore(pytester, world, test):
    link = world()
    link.fail["ptt"] = [OSError("one-shot")]
    S.run_inner(pytester, test)
    assert (link.z, link.p) == (0, 0)
    assert link.ptt_calls and link.ptt_calls[-1] is False


@pytest.mark.parametrize("test", ["test_moves_ordinary", "test_moves_owned"])
def test_a_ptt_release_that_cannot_be_confirmed_blocks_skips_the_restore_surfaces_and_stops_the_run(pytester, world, test):
    link = world()
    link.fail["ptt"] = [OSError("gone")] * 99
    res = S.run_inner(pytester, test, "test_watch")
    # the PTT release is the first thing the start-up confirms: with it unconfirmed nothing runs, no key and no setting goes
    # out, and the block (asked for whatever the PTT said) stays to the end of the run
    assert (link.z, link.p) == (0, 0) and link.keys == [] and link.attempts.count("key") == 0
    assert link.tx_limits[0] == (True, ()) and link.tx_limits[-1] == (True, ())
    assert (False, ()) not in link.tx_limits and link.txlim == "block"             # and nothing clears it
    res.stdout.fnmatch_lines([f"*ERROR at setup of {test}*"])
    res.stdout.fnmatch_lines(["*ERROR at setup of test_watch*"])      # nothing runs with the PTT state unknown


@pytest.mark.parametrize("test", ["test_moves_ordinary", "test_moves_owned"])
def test_a_failing_restore_still_blocks_and_releases_ptt(pytester, world, test):
    link = world()
    link.fail["zone_pos"] = [None] + [D.DebugLinkError("x")] * 99      # the test's own move goes through
    res = S.run_inner(pytester, test)
    assert outcomes(res).get("errors") == 1
    assert link.ptt_calls[-1] is False
    assert link.tx_limits[-2:] == S.BLOCK_THEN_CLEAR


# ── finding 3: a targeted restore is checked against its destination, from one view ──────────────────────────────

@pytest.mark.parametrize("test", ["test_vfo_moves_ordinary", "test_vfo_moves_owned"])
def test_the_vfo_frequency_is_never_written_to_another_vfo(pytester, world, test):
    link = world(vfo="1")
    res = S.run_inner(pytester, test)
    assert link.vfo_sets == []
    assert outcomes(res).get("errors") == 1
    res.stdout.fnmatch_lines(["*cleanup unconfirmed*"])


def test_the_vfo_frequency_is_still_restored_on_the_same_vfo(world):
    link = world(vfo="1")
    r = H.Radio("fake")
    snap = r.snapshot_owned()
    link.rx_hz = "446000000"            # the test retuned the same VFO
    r.restore_owned(snap)
    assert link.vfo_sets == [("0", 146520000)] and link.rx_hz == "146520000"


def test_a_snapshot_and_its_identity_come_from_one_view(world):
    link = world()
    seen = []

    def move(l):
        seen.append(1)
        if len(seen) == 1:
            l.p = 2                     # the radio changes channel after the first read
    link.view_hook = move
    r = H.Radio("fake")
    snap = r.snapshot_owned()
    ident = dict(zip(H.Radio.OWNED_IDENTITY, snap["identity"]))
    assert (ident["zone_pos"], ident["zone_index"]) == (snap["zone_pos"], snap["zone_index"])
    assert ident["channel_number"] == snap["channel_number"] and ident["mode"] == snap["mode"]


# ── the sweep: every order of the fixtures against every failure of a transition ─────────────────────────────────

def _clear_fails(link, n):
    orig, left = link.tx_limit, [n]

    def tx_limit(block=False, mhz=()):
        if not block and not mhz and left[0] > 0:
            left[0] -= 1
            raise D.DebugLinkError("clear lost")
        orig(block, mhz)
    link.tx_limit = tx_limit


FAILURES = {
    "none": lambda link: None,
    "reblock-once": lambda link: fail_block(link, times=1),
    "reblock-always": lambda link: fail_block(link),
    "reblock-oserror": lambda link: fail_block(link, exc=OSError),
    "ptt-once": lambda link: link.fail.update(ptt=[OSError("once")]),
    "ptt-always": lambda link: link.fail.update(ptt=[OSError("always")] * 99),
    "ptt-error": lambda link: link.fail.update(ptt=[D.DebugLinkError("always")] * 99),
    "clear-once": lambda link: _clear_fails(link, 1),
    "clear-always": lambda link: _clear_fails(link, 99),
    "restore-fails": lambda link: link.fail.update(zone_pos=[None, None] + [D.DebugLinkError("x")] * 99),
}
ORDERS = [("test_tx", "test_watch"), ("test_watch", "test_tx", "test_watch"), ("test_tx", "test_clean", "test_watch"),
          ("test_clean", "test_tx", "test_watch"), ("test_ordinary", "test_tx", "test_moves_owned", "test_watch"),
          ("test_watch", "test_clean", "test_ordinary"), ("test_moves_ordinary", "test_watch", "test_tx"),
          ("test_tx", "test_tx", "test_watch")]


@pytest.mark.parametrize("failure", FAILURES)
@pytest.mark.parametrize("names", ORDERS, ids="-".join)
def test_no_order_and_no_failure_leaves_the_radio_unprotected_without_saying_so(pytester, world, names, failure):
    link = world()
    FAILURES[failure](link)
    res = S.run_inner(pytester, *names)
    assert "list" not in link.read_only_saw, "a read-only test read the radio while it permitted autonomous traffic"
    assert "RAN under the transmit list" not in res.stdout.str()
    if link.txlim != "off":             # whatever is left set at the end of the run is an unresolved, surfaced failure
        assert res.ret != 0 and "unresolved" in res.stdout.str() or "unresolved" in res.stderr.str(), (link.txlim, res.stdout.str())
    if failure in ("none", "reblock-once", "ptt-once", "clear-once"):
        assert link.txlim == "off"      # one lost request is retried or finished by the end of the run
