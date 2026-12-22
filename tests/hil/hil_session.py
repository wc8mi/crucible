# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The one owner of a run's TX protection (hil_plugin.py's fixtures and hooks all go through it).

Before this module the writer's link mode, the test TX limit, the PTT and the transport were tracked apart, and each
fixture made part of a transition. This class holds the state and every change of it, so a transition either finishes
and is confirmed or leaves the state UNKNOWN, and no test (nor a fixture of any scope) starts while it is UNKNOWN.

States
  ABSENT   no writer: the link is the observer's read-only one, or there is none
  BLOCKED  a writer holds the link, PTT was confirmed released and every transmission blocked (read back as "block")
  LISTED   a radio_tx test's transmit list is in force (or may be: the request was sent)
  UNKNOWN  a transition is not confirmed (the reason is `why`); the writer keeps its authority to resolve it

Transitions (an edge not in EDGES raises: a bug here must not pass for a state)

  event                       from            to                       when
  promote (start-up)          ABSENT          BLOCKED                  hold, settings, block confirmed
  promote failed, first       ABSENT          ABSENT                   the limit this run set is cleared and read back
                              ABSENT          UNKNOWN                  it is not: the writer's authority stays
                              ABSENT          UNKNOWN                  the handback is not confirmed either (shared or not):
                                                                       the link stays with the session and end() reports it
  promote failed, renewal     BLOCKED/UNKNOWN BLOCKED, else UNKNOWN    prior ownership is kept: the block is confirmed
                                                                       again, never given up
  begin test (may transmit)   BLOCKED         LISTED                   the list is requested (a lost answer may hide it)
  begin test (blocked)        BLOCKED         BLOCKED
  begin test failed           BLOCKED/LISTED  BLOCKED, else UNKNOWN    the block is confirmed again before the error
  end test                    BLOCKED/LISTED  BLOCKED, else UNKNOWN    PTT released, then the block, then the restore
  transport changed           BLOCKED         (stale)                  the radio's link epoch moved since the last
                                                                       confirmation: confirmed again before any test
  confirm (before any fixture) UNKNOWN/LISTED BLOCKED, else stays      hold, PTT released, block confirmed
  end of the run              any             ABSENT                   PTT released first; only then the limit is cleared

BLOCKED also covers a firmware without the test TX limit (`legacy`: only the request check guards TX, nothing can be
confirmed). authorize() is the one check before a dependent effect (an opt-in test's first key, its restore): the
installed link's identity verified (Radio.verify_identity), PTT released, the block read back, and not legacy. A link
installed without UID evidence is read-only until its chip says it is this radio.

Cleanup order, and why: PTT first (a key that stays down is the one thing that must stop), the TX block next (confirmed,
asked again once), and the restore only when the PTT is confirmed released: a restore is a series of requests on a
radio that may be transmitting. With the PTT unresolved the block is kept, also at the end of the run (nothing clears
it), the restore is not attempted and the failure is reported."""
import contextlib
import struct

import pytest

from rfoundry_hil import DebugLinkError

# what a cleanup request can fail with: the transport, the port, or an answer too short to decode
WIRE = (DebugLinkError, OSError, struct.error)

ABSENT, BLOCKED, LISTED, UNKNOWN = "absent", "blocked", "listed", "unknown"

EDGES = {
    ABSENT: {ABSENT, BLOCKED, UNKNOWN},
    BLOCKED: {BLOCKED, LISTED, UNKNOWN, ABSENT},
    LISTED: {BLOCKED, LISTED, UNKNOWN, ABSENT},
    UNKNOWN: {BLOCKED, UNKNOWN, ABSENT},
}


class CleanupError(AssertionError):
    """Two or more cleanup phases after a test failed; each ran regardless of the others"""


def ptt_up(r, tries=2):
    """PTT released and confirmed by the radio's answer: None, else the last error (a key-up can lose its reply on a
    shared cable line, so it is asked again once)"""
    err = None
    for _ in range(tries):
        try:
            r.link.ptt(False)
            return None
        except WIRE as e:
            err = e
    return err


def reblock(r, tries=2):
    """Every transmission blocked and the radio reporting it (Radio.tx_gate confirm): None, else the last error. Firmware
    without the test TX limit has nothing to confirm; the request check (layer 1) is all there is there."""
    err = None
    for _ in range(tries):
        try:
            r.tx_gate(False, confirm=r.tx_limit_supported)
            return None
        except WIRE as e:
            err = e
    return err


class TxSession:
    def __init__(self, config):
        self.config = config
        self.state = ABSENT
        self.why = None             # while UNKNOWN: what is not confirmed
        self.epoch = None           # the radio's link epoch when the block was last confirmed or requested
        self.trail = []             # (from, to, reason) for every change: what a test of this class reads
        self.legacy = False         # BLOCKED without a confirmed block: firmware without the test TX limit (layer 1 only)

    @property
    def radio(self):
        return getattr(self.config, "_rfoundry_radio", None)

    def _go(self, to, why=None):
        if to not in EDGES[self.state]:
            raise AssertionError(f"TX session: {self.state} -> {to} is not a transition ({why})")
        self.trail.append((self.state, to, why))
        self.state = to
        self.why = why if to == UNKNOWN else None

    def _confirmed(self, r, why="confirmed"):
        self._go(BLOCKED, why)
        self.epoch = getattr(r, "epoch", 0)
        self.legacy = not getattr(r, "tx_limit_supported", True)

    # ── promotion ──
    def promote(self, r, start, shared):
        """The writer's start-up: the hold, then start(), which blocks transmission and does the once-per-run work. A
        failure is rolled back as far as the radio confirms, and always re-raised. start-up of a first promotion that
        ends with the limit this run set cleared gives the link back; one that cannot confirm that keeps the writer's
        authority (UNKNOWN). A renewal (a writer already held the link) never gives anything up."""
        prior = self.state != ABSENT
        try:
            r.hold_session()
            start()
        except BaseException:
            self._rollback(r, prior, shared)
            raise
        self._confirmed(r, "promoted")

    def _rollback(self, r, prior, shared):
        if prior:
            err = reblock(r)        # an earlier owner's confirmed block stands, or the failure stays active
            if err is None:
                self._confirmed(r, "a later start failed; the block was confirmed again")
            else:
                self._go(UNKNOWN, f"a later start failed and the TX block is not confirmed ({err})")
            return
        self.config._rfoundry_radio_started = False
        self.config._rfoundry_owned_started = False
        try:
            r.tx_gate_end()
        except Exception:
            pass
        if r.tx_limit_on:
            # not cleared: this run still owns the limit, so its writer stays and the end of the run clears it
            self._go(UNKNOWN, "the start-up failed and the test TX limit it set is not cleared")
            return
        unsettled = None
        try:
            if shared:
                r.release_hold()
            else:
                r.close()
        except Exception as e:
            unsettled = e
        if unsettled is None and getattr(getattr(r, "link", None), "handback_unsettled", None) is True:
            unsettled = "the radio did not confirm the handback"
        if unsettled is not None:
            # the radio may still hold its port and watch this link: the evidence stays with the session (end reports it)
            self._go(UNKNOWN, f"the start-up failed and the hold was not confirmed let go of ({unsettled})")
            return
        if not shared:
            self.config._rfoundry_radio = None
        self._go(ABSENT, "the start-up failed; nothing is left set")

    # ── one test ──
    @contextlib.contextmanager
    def test_scope(self, r, may_transmit, take, restore, reblock_after):
        """What a test that uses the radio runs inside: the gate (the list for a transmitting test, else the block), take()
        for the snapshot, and after the test the cleanup. A failure of the gate or of take() confirms the block again
        before it propagates, so a list that went out is never left under a failed setup."""
        self.require_confirmed()        # also where the run's hook is not installed: never gate over an unconfirmed state
        if self.state == ABSENT:        # a radio this session did not promote (a stand-in): its tests are still scoped
            self._go(BLOCKED, "adopted")
            self.epoch = getattr(r, "epoch", 0)
        if may_transmit:
            self._go(LISTED, "a transmitting test")      # before the request: it may land and its answer be lost
            r.test_active = True        # this test, and no other, may have its list put back after a restart
        try:
            r.tx_gate(may_transmit)
            self.epoch = getattr(r, "epoch", 0)
            snap = take()
        except BaseException:
            r.test_active = False
            err = reblock(r)
            if err is None:
                self._confirmed(r, "test setup failed; the block was confirmed again")
            else:
                self._go(UNKNOWN, f"test setup failed and the TX block is not confirmed ({err})")
            raise
        try:
            yield snap
        finally:
            self.end_test(r, restore, snap, reblock_after)

    def end_test(self, r, restore, snap, block):
        """PTT released, then the TX block (when the test could have lifted it, the PTT is unresolved or the link changed
        since the gate), then the restore, and only if the PTT is confirmed released. Each phase runs whatever the one
        before raised; the failures are raised together. A PTT or a block not confirmed leaves the state UNKNOWN."""
        errors, unknown = [], []
        r.test_active = False           # a list is never put back for a test that has ended
        perr = ptt_up(r)
        if perr is not None:
            errors.append(perr)
            unknown.append(f"PTT not confirmed released ({perr})")
        if block or perr is not None or getattr(r, "epoch", 0) != self.epoch:
            berr = reblock(r)
            if berr is not None:
                errors.append(berr)
                unknown.append(f"the TX block is not confirmed ({berr})")
        if not unknown:
            try:
                restore(snap)
            except Exception as e:
                errors.append(e)
        else:
            # a restore is a series of writes (retune, power) that a transmit list or a key left down would let out
            errors.append(AssertionError("cleanup unconfirmed: " + "; ".join(unknown) + ", so the restore was not "
                                         "attempted and the TX block stays"))
        if unknown:
            self._go(UNKNOWN, "; ".join(unknown))
        else:
            self._confirmed(r, "test ended")
        if len(errors) == 1:
            raise errors[0]
        if errors:
            raise CleanupError("; ".join(f"{type(e).__name__}: {e}" for e in errors)) from errors[0]

    # ── before anything runs ──
    def require_confirmed(self):
        """No test, and no fixture of any scope (module ones included: this runs before the test's setup begins), starts
        while a transition is unconfirmed, a transmit list may be in force, or the radio's link changed since the
        block was confirmed. The writer asks for a fresh PTT release and a confirmed block first; when that works the
        run goes on, else the test fails and nothing runs."""
        if self.state == ABSENT:
            return
        r = self.radio
        stale = r is not None and (getattr(r, "epoch", 0) != self.epoch or getattr(r, "identity_unverified", False))
        if self.state == BLOCKED and not stale:
            return
        why = self.why or ("a transmit list may still be in force" if self.state == LISTED else
                           "the radio's link changed since the TX block was confirmed")
        if self.state == BLOCKED:
            self._go(UNKNOWN, why)
        err = "the radio's link is gone"
        if r is not None:
            try:
                verify = getattr(r, "verify_identity", None)
                if verify is not None:
                    verify()            # the installed link is this radio, by its chip, before any write reaches it
                r.hold_session()
                err = secure(r)
            except WIRE as e:
                err = f"the hold or the identity: {e}"
        if err:
            if self.state == LISTED:
                self._go(UNKNOWN, why)
            pytest.fail(f"TX protection is unknown ({why}) and could not be confirmed again ({err}): no test runs until "
                        "it is", pytrace=False)
        self._confirmed(r, "confirmed again")
        print(f"rfoundry-hil: TX protection confirmed again ({why})")

    def authorize(self, r):
        """The check an opt-in fixture makes before its first dependent effect (a key, a restore): this radio's identity
        verified on the installed link, PTT released, the block read back, and a firmware that can confirm one. Raises
        TxBlockError (missing) for a legacy firmware. Everything goes through require_confirmed, so the ordinary and the
        opt-in paths share one rule."""
        self.require_confirmed()
        if self.state != BLOCKED:
            pytest.fail(f"TX protection is {self.state}: no write is authorized", pytrace=False)
        if self.legacy:
            from rfoundry_hil import TxBlockError
            raise TxBlockError("the firmware has no test TX limit: no confirmed block to authorize a write under",
                               missing=True)

    # ── the end of the run ──
    def end(self):
        """The run's one end of the link. PTT is released first when anything is unresolved; the test TX limit this run set
        is cleared only when the PTT is confirmed released (an unresolved key keeps the block, which is then confirmed
        again and reported). The clear counts when the radio reports the limit off; when it cannot be cleared the block
        is asked for rather than leaving a list. The link is closed either way, its hold handed back. Returns what is
        unresolved as text, else None."""
        r = self.radio
        left = []
        cfg = self.config
        if r is None:
            self.state, self.why = ABSENT, None
            return "; ".join(left) or None
        cfg._rfoundry_radio = None
        cfg._rfoundry_radio_started = False
        cfg._rfoundry_owned_started = False
        try:
            ptt_ok = True
            if self.state in (UNKNOWN, LISTED):
                try:
                    r.hold_session()
                except WIRE:
                    pass
                err = ptt_up(r)
                if err is not None:
                    ptt_ok = False
                    left.append(f"PTT not confirmed released ({err}); the TX block stays")
            if r.tx_limit_on and not ptt_ok:
                if reblock(r) is not None:
                    left.append("the TX block could not be confirmed either")
            else:
                cleared = False
                for attempt in range(2):        # a lost reply is asked again once; the clear is idempotent
                    if not r.tx_limit_on:
                        cleared = True
                        break
                    try:
                        r.tx_gate_end()
                    except WIRE as e:  # serial errors are OSErrors: the port may be gone
                        if attempt:
                            left.append(f"the test TX limit could not be cleared ({e}); a restart clears it")
                if r.tx_limit_on and not cleared:
                    reblock(r)                  # a clear that failed must not leave a transmit list behind
        finally:
            try:
                r.close()
            except Exception:
                pass
            if getattr(getattr(r, "link", None), "handback_unsettled", None) is True:
                left.append("the hold on the debug link was not confirmed let go of: the radio may still hold its port "
                            "and watch this link")
            self.state, self.why = ABSENT, None
        if left:
            print("rfoundry-hil: " + "; ".join(left))
        return "; ".join(left) or None


def secure(r):
    """PTT released and the block confirmed, both asked whatever the first returned: text of what is not confirmed, else None"""
    errs = []
    err = ptt_up(r)
    if err is not None:
        errs.append(f"PTT not confirmed released ({err})")
    err = reblock(r)
    if err is not None:
        errs.append(f"the TX block is not confirmed ({err})")
    return "; ".join(errs) or None


def session_of(config):
    s = getattr(config, "_rfoundry_session", None)
    if s is None:
        s = config._rfoundry_session = TxSession(config)
    return s
