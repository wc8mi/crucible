// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A simulated radio's transmit power tuning (DL_CMD_PATUNE, docs/spec/debuglink.md 3.31), for the tests and the
// editor's #sim-patune mode. It keeps the radio's rules: a request over 64 bytes is refused (status 6), ROW holds one
// band's rows until COMMIT, COMMIT stores a whole band or nothing (range, rising rows, the first row at first_min or
// more so the lowest tuned level transmits: factory values count), CLEAR removes every own value. A level that can't
// transmit reads back as none. The values are made up, shaped like a two-band radio's: four rows, five and nine
// points; a test can give its own factory rows ({ factory: [band 0 rows, ...] }). { unused: [band 0 rows, ...] } makes
// rows no level uses, as a radio whose levels on a band come from some rows only: INFO lists them, COMMIT refuses an
// own value there and leaves them out of the rising check. #sim-patune&rows=unused

export const REQ_MAX = 64;
const NONE = 0xFFFF;

const BANDS = [
	{ name: "VHF", hz: [136000000, 145500000, 155000000, 164500000, 174000000], min: 55, max: 218, first_min: 56,
		factory: [[60, 66, 71, 78, 84], [64, 70, 75, 84, 90], [74, 80, 83, 94, 100], [90, 112, 118, 108, 120]] },
	{ name: "UHF", hz: [400000000, 410000000, 420000000, 430000000, 440000000, 450000000, 460000000, 470000000, 480000000],
		min: 28, max: 218, first_min: 29, factory: [[42, 43, 44, 50, 58, 65, 72, 79, 87], [54, 55, 56, 62, 70, 78, 86, 94, 102],
			[72, 73, 74, 83, 93, 101, 109, 114, 119], [92, 95, 98, 103, 109, 116, 123, 128, 133]] },
];
const ROWS = ["5 W", "10 W", "25 W", "40 W"];

// A first band's factory rows from a real radio whose first row is under first_min at 136 and 155 MHz (53, 54 under
// 56): the radio refuses every store of that band until both are raised (u120). #sim-patune&factory=refused
export const REFUSED_FIRST = [[53, 57, 54, 59, 63], [61, 62, 58, 63, 71], [74, 72, 68, 69, 82], [93, 127, 129, 93, 91]];
// The second band's levels from its top row only: its first three rows feed none (#sim-patune&rows=unused)
export const UNUSED_ROWS = [[], [0, 1, 2]];
const LEVELS = 6;

export class FakePaTune {
	constructor({ ignored = [], fixed = [], factory = [], unused = [] } = {}) {
		this.fixed = fixed;	// the levels whose drive the rows don't make
		this.bands = BANDS.map((b, i) => {
			const f = factory[i] ? factory[i].map((r) => [...r]) : b.factory;
			return { ...b, factory: f, own: f.map((r) => r.map(() => NONE)), ignored: ignored.includes(i), unused: unused[i] || null };
		});
		this.held = null;	// {band, rows: [row values or undefined]}
		this.transmitting = false;
		this.requests = [];	// every request's length, so a test can check none went over REQ_MAX
		this.commits = 0;
		this.clears = 0;
	}

	// A request's payload -> the reply's payload (status byte first)
	answer(p) {
		this.requests.push(p.length);
		if (p.length > REQ_MAX) return [6];
		const op = p[0];
		if (op === 0 && p.length === 1) return [0, ...new TextEncoder().encode(this.info())];
		if (op === 1 && p.length === 2) return p[1] < this.bands.length ? [0, ...this.get(this.bands[p[1]])] : [2];
		if (op === 2 && p.length >= 3) return this.row(p);
		if (op === 3 && p.length === 1) {
			this.held = null;
			if (this.transmitting) return [7];
			for (const b of this.bands) b.own = b.factory.map((r) => r.map(() => NONE));
			this.clears++;
			return [0];
		}
		if (op === 4 && p.length === 2) return this.commit(p[1]);
		return [2];
	}

	info() {
		let s = `patune.unit=drive step\npatune.rows=${ROWS.length}\npatune.levels=${LEVELS}\npatune.bands=${this.bands.length}\n` +
			`patune.fixed=${this.fixed.join("|")}\n`;
		ROWS.forEach((n, r) => { s += `patune.row.${r}.name=${n}\n`; });
		this.bands.forEach((b, i) => {
			s += `patune.${i}.name=${b.name}\npatune.${i}.points=${b.hz.length}\npatune.${i}.hz=${b.hz.join("|")}\n` +
				`patune.${i}.min=${b.min}\npatune.${i}.max=${b.max}\npatune.${i}.ignored=${b.ignored ? 1 : 0}\n` +
				`patune.${i}.first_min=${b.first_min}\n` + (b.unused ? `patune.${i}.unused=${b.unused.join("|")}\n` : "");
		});
		return s;
	}

	// The values in force at a point: own where set (and the band not ignored), else factory
	force(b, r, i) {
		return b.own[r][i] !== NONE && !b.ignored ? b.own[r][i] : b.factory[r][i];
	}

	get(b) {
		const out = [];
		const put = (v) => out.push(v & 0xFF, v >> 8);
		for (const r of b.factory) r.forEach(put);
		for (const r of b.own) r.forEach(put);
		// each level between two rows, as DAC counts (x16): a made-up spread, rising with the rows; the levels on the
		// first row don't transmit where it is under first_min, as a radio's lowest tuned level can't
		const at = [[0, 0], [0, 0.5], [1, 0], [2, 0], [2, 0.6], [3, 0]];
		for (let l = 0; l < LEVELS; l++) b.hz.forEach((_, i) => {
			// a band with unused rows: each level a part of the top row, the only one in use
			if (b.unused) return put(Math.round(this.force(b, ROWS.length - 1, i) * 16 * (l + 1) / LEVELS));
			const [r, f] = at[l];
			if (r === 0 && this.force(b, 0, i) < b.first_min) return put(NONE);
			const lo = this.force(b, r, i), hi = r + 1 < ROWS.length ? this.force(b, r + 1, i) : lo;
			put(Math.round((lo + (hi - lo) * f) * 16));
		});
		return out;
	}

	row(p) {
		const bi = p[1], r = p[2], b = this.bands[bi];
		if (!b || r >= ROWS.length || p.length !== 3 + 2 * b.hz.length) return [2];
		if (this.held?.band !== bi) this.held = { band: bi, rows: [] };
		this.held.rows[r] = b.hz.map((_, i) => p[3 + 2 * i] | (p[4 + 2 * i] << 8));
		return [0];
	}

	commit(bi) {
		const held = this.held;
		this.held = null;
		const b = this.bands[bi];
		if (!b) return [2];
		if (this.transmitting) return [7];
		if (held?.band !== bi || ROWS.some((_, r) => !held.rows[r])) return [2];
		const v = held.rows;
		const used = (r) => !(b.unused || []).includes(r);
		for (const [r, row] of v.entries()) for (const x of row) if (x !== NONE && (!used(r) || x < b.min || x > b.max)) return [2];
		for (let i = 0; i < b.hz.length; i++) {
			const eff = v.map((row, r) => (row[i] !== NONE ? row[i] : b.factory[r][i]));
			if (used(0) && eff[0] < b.first_min) return [2];
			const inUse = eff.filter((_, r) => used(r));
			for (let r = 1; r < inUse.length; r++) if (inUse[r] <= inUse[r - 1]) return [2];
		}
		b.own = v.map((row) => [...row]);
		b.ignored = false;
		this.commits++;
		return [0];
	}
}
