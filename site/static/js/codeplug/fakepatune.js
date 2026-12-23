// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A simulated radio's calibration slots (DL_CMD_PATUNE, docs/spec/debuglink.md 3.31), for the tests and the editor's
// #sim-patune mode: INFO, LEVEL_INFO, SLOT_LIST and SLOT_STORE of a radio that calibrates itself (level_menu), with the
// VFO the page tunes. It keeps the radio's rules for a slot write: the radio must be on the slot's frequency, the old
// values must match what the slot holds, a frequency lives in one slot (with blocks, one slot a 10 MHz block), every
// drive must be one the level takes, and the levels of a slot as a whole keep their order unless the radio is free
// (debuglink_patune.c). A radio holds 3 slots, or 4 with the calibration menu's 10 MHz blocks ({ slotCount: 4 }).
// check: the firmware has level_check (SLOT_STORE's check and restore flags); held: level_restore too, so a restore's
// writes are held until its last one and stored together (settings.c pa_stage_write), the default with check;
// slotCheck: a 0.15 test build's CHECK alone (slot_check). A firmware without either check checks a write by 0.15's
// rule (pa_presets_valid). base: the factory drives everywhere.

import { RADIO_OP, PATUNE_SLOT } from "../flasher/link.js";

export const REQ_MAX = 64;

export class FakePaTune {
	constructor({ levelSlots = "some", slotCount = 3, check = true, blocks = slotCount === 4, free = false, base = null,
		held = check, slotCheck = false } = {}) {
		Object.assign(this, { check, blocks, free, fixedBase: base, held, slotCheck });
		this.stage = null;	// a held restore's slots
		this.temporary = false;	// the channel has temporary changes (GET_VIEW core temporary=1 in memory mode)
		this.untunable = new Set();	// frequencies the VFO doesn't take
		this.onStore = null;	// called after each write
		this.loseReply = null;	// (flags) => true: the write is made, its answer lost
		this.listFail = false;	// SLOT_LIST fails once a write was made
		this.stores = [];	// {slot, flags} of each write
		this.checks = [];	// the slots checked (CHECK)
		this.txStuck = false;	// the radio ignores a transmit frequency (VFO_TX)
		this.noVfoTx = false;	// a firmware without VFO_TX (0.15.10): the op is refused
		this.modeStuck = false;	// the radio stays in its VFO when asked back to memory mode
		this.lose = -1;	// a slot the radio reads back empty after a write (a mismatch)
		// the VFO the page tunes (RADIO, GET_VIEW sections 0 and 1, answered through FakeCpsRadio); restored counts the
		// restores the radio was told of
		this.vfo = { on: false, hz: 446000000, tx: 441000000, mode: "dmr", tones: { 1: "ctcss:885", 2: "none:0" } };
		this.restored = 0;
		this.slotCount = slotCount;
		const first = [{ hz: 146000000, drives: [985, 0, 0, 0, 0] },
			levelSlots === "full" ? { hz: 436000000, drives: [640, 0, 0, 0, 0] } : null,
			{ hz: 446000000, drives: [660, 1120, 0, 0, 0] }];
		this.levelSlots = Array.from({ length: slotCount }, (_, i) => first[i] || null);
		this.levelSlotWrites = 0;
		this.transmitting = false;
		this.requests = [];	// every request's length, so a test can check none went over REQ_MAX
	}

	// A request's payload -> the reply's payload (status byte first)
	answer(p) {
		this.requests.push(p.length);
		if (p.length > REQ_MAX) return [6];
		const op = p[0];
		if (op === 0 && p.length === 1) return [0, ...new TextEncoder().encode(this.info())];
		if (op === 8 && p.length === 1) return this.levelInfo();
		if (op === 11 && p.length === 1) return this.listFail && this.stores.length ? null : this.slots();
		if (op === 12) {
			const reply = this.store(p);
			return reply[0] === 0 && this.loseReply?.(p.length === 43 ? p[42] : 0) ? null : reply;
		}
		return [2];
	}

	info() {
		return "patune.level_guide=1\npatune.level_slots=1\npatune.level_step=16\npatune.level_menu=1\n" +
			(this.check ? "patune.level_check=1\n" : "") + (this.check && this.held ? "patune.level_restore=1\n" : "") +
			(this.slotCheck ? "patune.slot_check=1\n" : "");
	}

	// GET_VIEW sections 0 (core) and 1 (channel), the keys the page reads
	view(section) {
		const v = this.vfo;
		return section === 0 ? `vfo=${v.on ? 1 : 0}\nrx_hz=${v.hz}\ntx_hz=${v.tx}\ntemporary=${this.temporary && !v.on ? 1 : 0}\n` :
			`ch.mode=${v.mode}\nch.rx_tone=${v.tones[2]}\nch.tx_tone=${v.tones[1]}\n`;
	}

	// RADIO: the VFO operations; the reply's payload (status byte first)
	radio(p) {
		const v = this.vfo, d = new DataView(Uint8Array.from(p).buffer);
		if (p[0] === RADIO_OP.VFO) {
			if (p[1] === 1 || !this.modeStuck) v.on = p[1] === 1;
		} else if (p[0] === RADIO_OP.VFO_SET) {
			// a repeater offset carries within one band only, as the radio keeps it
			const hz = d.getUint32(1, true), offset = (hz < 300e6) === (v.hz < 300e6) ? v.tx - v.hz : 0;
			if (!this.untunable.has(hz)) [v.hz, v.tx] = [hz, hz + offset];
		} else if (p[0] === RADIO_OP.VFO_TX) {
			if (this.noVfoTx) return [2];
			if (v.on && !this.txStuck) v.tx = d.getUint32(1, true) || v.hz;
		} else if (p[0] === RADIO_OP.DMR_FIELDS) v.mode = ["fm", "dmr", "p25", "nxdn", "ysf", "m17", "dstar"][p[1]];
		else if (p[0] === RADIO_OP.TONE) {
			// the firmware takes tones in FM only (radio_sm.c)
			if (v.mode === "fm") v.tones[p[1]] = `${["none", "ctcss", "dcs", "dcs_inv"][p[2]]}:${d.getUint16(3, true)}`;
		}
		else return [1];
		return [0];
	}

	get base() {
		if (this.fixedBase) return this.fixedBase;
		return this.vfo.tx < 280e6 ? [965, 1088, 1380, 1692, 2066] : [608, 1088, 1380, 1692, 2066];
	}

	// A level's limits: between its neighbors' factory drives, or the factory drive's ±100 with a fixed base
	bounds(i) {
		const base = this.base;
		if (this.fixedBase) return [Math.max(1, base[i] - 100), base[i] + 100];
		return [base[i - 1] || 1, base[i + 1] ? base[i + 1] - 1 : base[i]];
	}

	valid(step, i) {
		const [min, max] = this.bounds(i);
		return step === 0 || (step >= min && step <= max);
	}

	// LEVEL_INFO of the frequency the VFO is on: ready once the VFO is FM, simplex and without a transmit tone
	levelInfo() {
		const v = this.vfo, base = this.base, hz = v.tx;
		const ready = v.on && v.mode === "fm" && v.hz === v.tx && v.tones[1].startsWith("none:");
		const previous = this.levelSlots.find((slot) => slot?.hz === hz)?.drives || base.map(() => 0);
		const names = ["−L", "L", "M", "H", "H+"];
		let s = `hz=${hz}\nready=${ready ? 1 : 0}\nlevels=5\ntrial=0\ntoken=0\npulse_ms=2000\n${this.free ? "free=1\n" : ""}`;
		base.forEach((step, i) => {
			const [min, max] = this.bounds(i);
			s += `level.${i}=${step}|${min}|${max}|${previous[i]}|${names[i]}\n`;
		});
		return [0, ...new TextEncoder().encode(s)];
	}

	slots() {
		const bytes = new Uint8Array(1 + 20 * this.slotCount);
		const v = new DataView(bytes.buffer);
		this.levelSlots.forEach((slot, id) => {
			if (!slot || id === this.lose) return;
			v.setUint32(1 + 20 * id, slot.hz, true);
			slot.drives.forEach((drive, i) => v.setUint16(5 + 20 * id + 2 * i, drive, true));
		});
		return bytes;
	}

	// The firmware's order check on a slot's levels as proposed (debuglink_patune.c): an override under a level below it,
	// or a level under the override below it
	outOfOrder(drives) {
		if (this.free) return false;
		let top = 0, last = 0, overridden = false;
		return this.base.some((ref, i) => {
			const at = drives[i] || ref;
			const bad = (drives[i] && at < top) || (overridden && at < last);
			top = Math.max(top, at);
			if (drives[i]) [overridden, last] = [true, at];
			return bad;
		});
	}

	// 0.15's rule (pa_presets_valid): no level under the one below it where the factory drives rise there
	legacyOutOfOrder(drives) {
		if (this.free) return false;
		let prev = 0, prevBase = 0;
		return this.base.some((ref, i) => {
			const at = drives[i] || ref;
			const bad = i > 0 && ref >= prevBase && at < prev;
			[prev, prevBase] = [at, ref];
			return bad;
		});
	}

	store(p) {
		const flags = p.length === 43 ? p[42] : 0;
		// PATUNE_SLOT's flags; a 0.15 test build takes CHECK and LAST, 0.15.10 LAST only
		const known = this.check ? 15 : this.slotCheck ? 3 : 1;
		if ((p.length !== 42 && p.length !== 43) || (flags & ~known) || ((flags & 2) && flags !== 2) ||
		    ((flags & 8) && !(flags & 4))) return [2];
		const v = new DataView(Uint8Array.from(p).buffer);
		const tunedHz = this.vfo.tx, base = this.base;
		const id = p[1];
		if (id >= this.levelSlots.length) return [2];
		const hz = v.getUint32(2, true);
		const drives = Array.from({ length: 8 }, (_, i) => v.getUint16(10 + 2 * i, true));
		const clear = drives.every((drive) => drive === 0);
		if (hz !== tunedHz || this.transmitting) return [7];
		if (drives.some((value, i) => i < base.length ? !this.valid(value, i) : value !== 0)) return [2];
		if (!clear && (this.check ? this.outOfOrder(drives) : this.legacyOutOfOrder(drives))) return [2];
		if (flags === 2) {
			this.checks.push(id);
			return [0];
		}
		// a held restore's writes go to a copy of the slots, stored at its last write (settings.c pa_stage_write)
		const restore = !!(flags & PATUNE_SLOT.RESTORE) && this.held;
		if (restore && (flags & PATUNE_SLOT.FIRST)) this.stage = this.levelSlots.slice();
		if (!restore) this.stage = null;
		const slots = restore ? this.stage : this.levelSlots;
		if (!slots) return [7];
		const cur = slots[id];
		const inPlace = cur?.hz === hz;
		if ((cur?.hz || 0) !== v.getUint32(6, true) ||
		    drives.some((_, i) => (cur?.drives[i] || 0) !== v.getUint16(26 + 2 * i, true)) ||
		    slots.some((slot, i) => i !== id && slot?.hz === hz) || (clear && cur?.hz !== hz) ||
		    // one slot a 10 MHz block, but a restore may put an older firmware's pair back (settings.c pa_store)
		    (!clear && this.blocks && !inPlace && !(flags & PATUNE_SLOT.RESTORE) && slots.some((slot, i) => i !== id && slot &&
			Math.floor(slot.hz / 10e6) === Math.floor(hz / 10e6)))) {
			this.stage = null;
			return [7];
		}
		slots[id] = clear ? null : { hz, drives: drives.slice(0, base.length) };
		if (restore && (flags & PATUNE_SLOT.LAST)) [this.levelSlots, this.stage] = [this.stage, null];
		this.levelSlotWrites++;
		this.stores.push({ slot: id, flags });
		if (flags & 1) this.restored++;
		this.onStore?.(this);
		return [0];
	}
}
