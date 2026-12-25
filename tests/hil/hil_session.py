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
  confirm (before any fixture) UNKNOWN/LISTED BLOCKED, else stays      identity, hold, PTT released, block confirmed,
                                                                       then the port is granted
  revoke                      any             UNKNOWN                  the port is told the link may not write
  end of the run              any             ABSENT                   PTT released first; only then the limit is cleared

BLOCKED means the PTT was confirmed released and the block read back on the installed link, and the port (DebugLink.gate)
holds a proof of it (Radio.grant: the chip's UID, the limit as the radio reported it, its uptime). The proof is not a
flag: the port reads the radio again before every request that is not a read (there is no lease and no time window), and
the session reads it again at the start of every test (Radio.verify_protection), so a radio that restarted behind the same endpoint, another chip, or a changed limit
takes the grant back and the state is no longer trusted. Until the proof stands the port sends nothing but reads,
LINK_HOLD, the PTT release and the TX block, so no order of fixtures, no observer's exit and no failed transition can
write. Per event, what must be verified before it takes effect:

  event                       radio verified   firmware state            transport             test
  start-up / promote          UID read-only    txlim present (a read)    RF opt-in over air    none
  begin test (may transmit)   proof re-read    block read back, list     epoch unchanged       this test only
                                               read back after it
  any write in a test         proof re-read    limit as granted          same endpoint         the active one
  end test                    proof re-read    PTT released, block fresh the same            restore after both
  reset without reopen        UID, uptime      txlim off / uptime back   same endpoint         grant taken back,
                                                                                               block asked again
  restart / reopen            UID of the candidate  block, then list only  epoch moves          list: this test, exact
  end of run (a clear)        UID              PTT released, block fresh  the installed link   none: a clear is last

The TX limit itself changes only through the owner's transitions (DebugLink.owner_limit). Firmware without the test TX limit has no
block to confirm: its link is never granted, and a test that needs the radio skips (not_built) with nothing written.
Over the air nothing is released, blocked or granted (the radio refuses PTT, INFO_CHIP and writes there; a detour is
guarded by the request check), and no frame goes out without the run's RF opt-in.
A replacement link (reconnect, reacquire) is a read-only candidate first: it must answer as this radio's chip before
it holds the port, and it replaces the old link only after the PTT release, the block and the authorized list are
confirmed on it (Radio._install). A hold the radio did not confirm let go of stays on record (Radio.unsettled) until
a handback it confirms; end() reports what is left.
authorize() is the one check before a dependent effect (an opt-in test's first key, its restore).

Cleanup order, and why: PTT first (a key that stays down is the one thing that must stop), the TX block next (confirmed,
asked again once), and the restore only when the PTT is confirmed released: a restore is a series of requests on a
radio that may be transmitting. With the PTT unresolved the block is kept, also at the end of the run (nothing clears
it), the restore is not attempted and the failure is reported."""
import contextlib
import struct

import pytest

from rfoundry_hil import DebugLinkError, skip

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


def _air(r):
    return bool(getattr(getattr(r, "link", None), "air", False))


def ptt_up(r, tries=2):
    """PTT released and confirmed by the radio's answer: None, else the last error (a key-up can lose its reply on a
    shared cable line, so it is asked again once)"""
    if _air(r):
        return None                 # the radio refuses PTT over the air (dl_dmrip_air_allowed): nothing is sent
    err = None
    for _ in range(tries):
        try:
            release = getattr(r, "release_ptt", None)
            if release is not None:
                release(r.link)     # proven by the radio's state: an answer to the request proves only a frame was read
            else:
                r.link.ptt(False)
            return None
        except WIRE as e:
            err = e
    return err


def reblock(r, tries=2):
    """Every transmission blocked and the radio reporting it (Radio.tx_gate confirm): None, else the last error. Firmware
    without the test TX limit has no block to confirm: that is an error here, never a block."""
    if _air(r):
        return None                 # nothing can be set over the air; the request check guards each detour
    err = None
    for _ in range(tries):
        try:
            r.tx_gate(False, confirm=True)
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
        self._r = None              # the radio the last transition concerned: told when it may no longer write
        self.ceded = None           # the module whose fixture has the serial link (net, ws, ppp): nothing is read over it meanwhile

    @property
    def radio(self):
        return getattr(self.config, "_rfoundry_radio", None)

    def _go(self, to, why=None):
        if to not in EDGES[self.state]:
            raise AssertionError(f"TX session: {self.state} -> {to} is not a transition ({why})")
        self.trail.append((self.state, to, why))
        self.state = to
        self.why = why if to == UNKNOWN else None
        if to == UNKNOWN:
            revoke = getattr(self.radio or self._r, "revoke", None)
            if revoke is not None:
                revoke()            # the port refuses everything but the PTT release and the block until it is confirmed again

    def _confirmed(self, r, why="confirmed"):
        self._r = r
        self._go(BLOCKED, why)
        self.epoch = getattr(r, "epoch", 0)
        grant = getattr(r, "grant", None)
        if grant is not None:
            grant()                 # BLOCKED and a writable port are one fact

    # ── promotion ──
    def promote(self, r, start, shared):
        """The writer's start-up: the hold, then start(), which blocks transmission and does the once-per-run work. A
        failure is rolled back as far as the radio confirms, and always re-raised. start-up of a first promotion that
        ends with the limit this run set cleared gives the link back; one that cannot confirm that keeps the writer's
        authority (UNKNOWN). A renewal (a writer already held the link) never gives anything up."""
        prior = self.state != ABSENT
        self._r = r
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
            if r.tx_limit_on:
                r.tx_gate_end()     # PTT released and the block read back fresh first (Radio.tx_gate_end); either unconfirmed
                                    # raises and the limit stays: never cleared while the key may be down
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
    def test_scope(self, r, may_transmit, take, restore):
        """What a test that uses the radio runs inside: the gate (the list for a transmitting test, else the block), take()
        for the snapshot, and after the test the cleanup. A failure of the gate or of take() confirms the block again
        before it propagates, so a list that went out is never left under a failed setup."""
        self.require_confirmed()        # also where the run's hook is not installed: never gate over an unconfirmed state
        self._r = r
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
            self.end_test(r, restore, snap)

    def end_test(self, r, restore, snap):
        """The test is over: the PTT is released and the TX block asked for and read back fresh, whatever the test did (it
        could have lifted the block, the link could have changed, a reply could have been lost), and only then, with both
        confirmed and the port granted again, the restore. The port's proof is not discarded first: each cleanup frame is
        judged on fresh reads of the chip's identity, and none of it carries a send cutoff. Each phase runs whatever the
        one before raised; the failures are raised together. A PTT or a block not confirmed leaves the state UNKNOWN, the
        port revoked, and nothing is restored."""
        errors, unknown = [], []
        r.test_active = False           # a list is never put back for a test that has ended
        # The proof is not discarded to run the cleanup: each cleanup frame is judged by the port on fresh reads of the
        # chip's identity (revoking first removed that check and let the frames go to whatever answered)
        perr = ptt_up(r)
        if perr is not None:
            errors.append(perr)
            unknown.append(f"PTT not confirmed released ({perr})")
        berr = reblock(r)
        if berr is not None:
            errors.append(berr)
            unknown.append(f"the TX block is not confirmed ({berr})")
        if not unknown:
            self._confirmed(r, "test ended")    # grants the port: the restore is a series of writes
            try:
                restore(snap)
            except Exception as e:
                errors.append(e)
        else:
            # a restore is a series of writes (retune, power) that a transmit list or a key left down would let out
            errors.append(AssertionError("cleanup unconfirmed: " + "; ".join(unknown) + ", so the restore was not "
                                         "attempted and the TX block stays"))
            self._go(UNKNOWN, "; ".join(unknown))
        if len(errors) == 1:
            raise errors[0]
        if errors:
            raise CleanupError("; ".join(f"{type(e).__name__}: {e}" for e in errors)) from errors[0]

    # ── before anything runs ──
    def require_confirmed(self, write=True, ceded=None):
        """No test, and no fixture of any scope (module ones included: this runs before the test's setup begins), starts
        while a transition is unconfirmed, a transmit list may be in force, or the radio's link changed since the
        block was confirmed. The writer asks for a fresh PTT release and a confirmed block first; when that works the
        run goes on, else the test fails and nothing runs.

        write=False: the test writes nothing (an observer's, or a preflight that has not yet found the radio eligible). The
        evidence is read and the session says what it found (UNKNOWN), but no frame that changes the radio goes out for
        it: the recovery belongs to the first test that writes (it asks again with write=True). ceded: the key of the
        module whose fixture has the serial link (a network or PPP fixture). Nothing is read over a link that is not there
        or would end the fixture's PPP session; the link comes back through Radio.reconnect, and the next test that is not
        ceded confirms everything again."""
        if ceded is not None and self.ceded == ceded:
            return                      # the fixture owns the transport; its UDP link is a gated link of the radio (Radio.network_link)
        if ceded is None:
            self.ceded = None
        if self.state == ABSENT:
            # Nothing is confirmed yet, and the module's fixture may take the serial link before the session fixture
            # promotes the writer: the module's claim is on record from its first setup, so its next test finds it
            if ceded is not None:
                self.ceded = ceded
            return
        r = self.radio
        stale = r is not None and getattr(r, "epoch", 0) != self.epoch
        # BLOCKED is a cached word, not evidence: the port's proof (this chip, the limit it read back, an uptime that did
        # not go back) is read again before every write and at each test boundary, and a radio that restarted behind the same endpoint
        # is found here, before the test's fixtures
        unresolved = getattr(r, "limit_unresolved", None) if r is not None else None
        if unresolved and self.state == BLOCKED:
            self._go(UNKNOWN, "; ".join(unresolved))
        if self.state == BLOCKED and not stale and (r is None or not hasattr(r, "verify_protection")
                                                    or r.verify_protection()):
            if ceded is not None:
                self.ceded = ceded
            return
        why = self.why or ("a transmit list may still be in force" if self.state == LISTED else
                           "the radio's link changed since the TX block was confirmed" if stale else
                           "the radio's TX protection is no longer confirmed (it restarted, another chip answers, or "
                           "the limit changed)")
        if self.state == BLOCKED:
            self._go(UNKNOWN, why)
        if not write:
            # A test that writes nothing does not repair what an earlier test left (a list in force, a proof lost): that is a
            # write the test never asked for, to a radio it has not yet found eligible. It does not read the radio in that
            # state either: it waits (skip, kind state) for the first test that writes, or the end of the run
            skip("state", f"this run's TX protection is not confirmed ({why}); a read-only test neither repairs it nor reads "
                          "the radio meanwhile")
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
        if ceded is not None:
            self.ceded = ceded          # confirmed, with the serial link in hand: the fixture takes it from here
        print(f"rfoundry-hil: TX protection confirmed again ({why})")

    def authorize(self, r):
        """The check an opt-in fixture makes before its first dependent effect (a key, a restore): this radio's identity
        verified on the installed link, PTT released, the block read back and the port granted. Everything goes through
        require_confirmed, so the ordinary and the opt-in paths share one rule; firmware without the test TX limit never
        gets there (secure() fails for it: TxBlockError, missing)."""
        self.require_confirmed()
        if self.state != BLOCKED:
            pytest.fail(f"TX protection is {self.state}: no write is authorized", pytrace=False)

    # ── the end of the run ──
    def _add_owed(self, left):
        """What a start-up that never registered its Radio left unconfirmed (hil_plugin._keep_handbacks), said once"""
        for _, _, text in getattr(self.config, "_rfoundry_handbacks", []):
            if text not in "; ".join(left):
                left.append(text)
        self.config._rfoundry_handbacks = []

    def end(self):
        """The run's one end of the link. PTT is released first when anything is unresolved; the test TX limit this run set
        is cleared only when the PTT is confirmed released (an unresolved key keeps the block, which is then confirmed
        again and reported). The clear counts when the radio reports the limit off; when it cannot be cleared the block
        is asked for rather than leaving a list. The link is closed either way, its hold handed back. Returns what is
        unresolved as text, else None."""
        r = self.radio
        left = []
        cfg = self.config
        self.ceded = None               # no module owns a link of a run that is over
        if r is None:
            self.state, self.why = ABSENT, None
            self._add_owed(left)
            if left:
                print("rfoundry-hil: the run ended with its TX state unresolved: " + "; ".join(left))
            return "; ".join(left) or None
        cfg._rfoundry_radio = None
        cfg._rfoundry_radio_started = False
        cfg._rfoundry_owned_started = False
        try:
            if self.state in (UNKNOWN, LISTED):
                try:
                    r.hold_session()
                except WIRE:
                    pass
            if getattr(r, "tx_limit_absent", False) or _air(r):
                pass                    # nothing was set and nothing can be: no PTT, no clear, no write of any kind
            elif not r.tx_limit_on:
                if self.state != ABSENT and not getattr(getattr(r, "link", None), "read_only", False):
                    err = ptt_up(r)     # a writer's link: the key is released and confirmed, never assumed from the state
                    if err is not None:
                        left.append(f"PTT not confirmed released ({err}); the TX block stays")
            else:
                # The clear goes through Radio.tx_gate_end, which releases the PTT and reads the block back fresh first,
                # whatever state is cached (BLOCKED is not evidence that the key is up), and clears only when both are
                # confirmed. A failed clear is asked once more, except when the PTT is the failure: the block stays then.
                for attempt in range(2):
                    try:
                        r.tx_gate_end()
                        break
                    except WIRE as e:  # serial errors are OSErrors: the port may be gone
                        if getattr(e, "ptt", False):
                            left.append(f"{e}; the TX block stays")
                            break
                        if attempt:
                            left.append(f"the test TX limit could not be cleared ({e}); a restart clears it")
                if r.tx_limit_on:
                    reblock(r)          # a clear that failed must not leave a transmit list behind
        finally:
            try:
                r.close()
            except Exception:
                pass
            if getattr(getattr(r, "link", None), "handback_unsettled", None) is True:
                left.append("the hold on the debug link was not confirmed let go of: the radio may still hold its port "
                            "and watch this link")
            for where, text in sorted((getattr(r, "unsettled", None) or {}).items()):
                if text not in "; ".join(left):
                    left.append(text)       # a candidate or an earlier link that was let go of without the radio's word
            self._add_owed(left)
            self.state, self.why = ABSENT, None
        if left:
            print("rfoundry-hil: the run ended with its TX state unresolved: " + "; ".join(left))
        return "; ".join(left) or None


def secure(r):
    """PTT released and the block confirmed, both asked whatever the first returned, then the port granted: text of what
    is not confirmed, else None. A firmware without the test TX limit has no block to confirm, so nothing is written for
    it and its link is never granted. Over the air nothing can be set or released (the radio refuses both), nothing is
    gated, and this is None."""
    if _air(r):
        return None
    if getattr(r, "tx_limit_absent", False):
        return "the firmware has no test TX limit: no block can be confirmed, and nothing was written"
    errs = []
    err = ptt_up(r)
    if err is not None:
        errs.append(f"PTT not confirmed released ({err})")
    err = reblock(r)
    if err is not None:
        errs.append(f"the TX block is not confirmed ({err})")
    if not errs:
        try:
            grant = getattr(r, "grant", None)
            if grant is not None:
                grant()
        except WIRE as e:
            errs.append(f"the grant could not be made ({e})")
    return "; ".join(errs) or None


def secure_first(r):
    """The first thing a start-up does with a link: the PTT released and the block read back, the port granted, or
    TxBlockError (missing: this firmware has no test TX limit, so nothing can ever be confirmed blocked). Every key and
    setting of the start-up, and every restore, comes after this: until then the port sends nothing else."""
    from rfoundry_hil import TxBlockError
    err = secure(r)
    if err is not None:
        raise TxBlockError(err, missing=bool(getattr(r, "tx_limit_absent", False)))


def session_of(config):
    s = getattr(config, "_rfoundry_session", None)
    if s is None:
        s = config._rfoundry_session = TxSession(config)
    return s
