// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Reads on a Mac (serialread.js readMode): the read mode's query and platform rules, and a model of the macOS serial
// path Chrome reads through, where a big reply of raw flash loses bytes and small ones read everything: the STM32F4
// stub's READ records, and the running firmware's codeplug (CPS R) and memory (READ_MEM) reads (link.js). Run with
// site/tests/run.sh, or: node --test site/tests/
//
// The model follows the mechanism lightplayer's defect write-ups describe (CREDITS.md): Chrome opens the port with
// PARMRK set, so the tty queues a data 0xFF twice in its 1,024 slots; IOSerialBSDClient hands the tty at most
// 1,020 - queued bytes a pass, counted one slot a byte in an unsigned number that wraps once the doubling has pushed
// the queue past 1,020, and from then on each pass hands it a whole kilobyte, which the full tty drops. Bytes the
// tty has no room for while the count is right stay in the driver (USB backpressure): nothing is lost then.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";

import { crc32, equal } from "../static/js/flasher/bytes.js";
import { FakeRadio, simulation, randomBytes, rng } from "../static/js/flasher/fake.js";
import { F4Stub, f4Image, readMode, unescaping, escapeFF, APP_BASE, BLOCK, MEM_SPI, PEEK_SMALL, SUM_SMALL, OP } from "../static/js/flasher/f4stub.js";
import { FRAME, StubError } from "../static/js/flasher/stub.js";
import { Link, LinkError } from "../static/js/flasher/link.js";
import { readMode as pageMode, PIECE_SMALL } from "../static/js/flasher/serialread.js";

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const json = (n) => JSON.parse(readFileSync(join(DIR, n), "utf8"));
const fb = json("flash-boards.json");
const stubJson = json("f4-stub.json");
const image = f4Image(stubJson);
const FLASH_BASE = 0x08000000;
// a loader board with a codec in the internal flash, so an update reads the codec descriptor
const V6 = { stubVersion: 6 };	// a loader from before ESCAPE: the page falls back to small PEEKs
const BOARD = Object.keys(fb.f4stub.boards).find((id) => fb.f4stub.boards[id].codec);
const at = (radio, addr, n) => radio.flash.subarray(addr - FLASH_BASE, addr - FLASH_BASE + n);

const TTY_SLOTS = 1024, TTY_HIGHWATER = 1020;

// A link.js stream seen through the Mac's tty. inner: the radio's stream, whose replies land in inner.buf at once (USB
// full speed outruns the page). lag: ms between the page's reads of the tty. lost counts the bytes the tty dropped.
function macTty(inner, { lag = 2 } = {}) {
	let pending = [];	// in the driver, not yet handed to the tty
	let queue = [];		// in the tty: data bytes
	let slots = 0;		// the tty's slots those take (0xFF twice)
	let page = new Uint8Array(0), lastRead = Date.now();
	const t = {
		lost: 0, wraps: 0,
		dropAt: -1,	// a test's own loss: the byte that many bytes on from now is dropped as it arrives
		get buf() { read(); return page; },
		clear() { read(); page = new Uint8Array(0); },
		take(n) { read(); const o = page.slice(0, n); page = page.slice(n); return o; },
		async write(data) { await inner.write(data); arrive(); },
		async close() { await inner.close?.(); },
	};
	// IOSerialBSDClient's passes: each gives the tty what its count says fits, the count wrapping past 1,020
	const feed = () => {
		while (pending.length) {
			const room = slots <= TTY_HIGHWATER ? TTY_HIGHWATER - slots : TTY_SLOTS;	// UInt32 wrap, MIN(..., 1024)
			if (room === 0) return;
			if (slots > TTY_HIGHWATER) t.wraps++;
			for (const b of pending.splice(0, room)) {
				const cost = b === 0xFF ? 2 : 1;
				if (slots + cost > TTY_SLOTS) t.lost++;		// ttyinput at MAX_INPUT: dropped
				else { queue.push(b); slots += cost; }
			}
		}
	};
	const arrive = () => {
		if (inner.buf.length) {
			const b = [...inner.take(inner.buf.length)];
			if (t.dropAt >= 0 && t.dropAt < b.length) { b.splice(t.dropAt, 1); t.lost++; t.dropAt = -1; }
			else if (t.dropAt >= 0) t.dropAt -= b.length;
			pending.push(...b);
			feed();
		}
	};
	// The page's read: whatever the tty holds, once lag ms have passed since the last one
	const read = () => {
		arrive();
		if (Date.now() - lastRead < lag) return;
		lastRead = Date.now();
		if (queue.length) {
			const b = Uint8Array.from(queue);
			const next = new Uint8Array(page.length + b.length);
			next.set(page);
			next.set(b, page.length);
			page = next;
			queue = [];
			slots = 0;
		}
		feed();
	};
	return t;
}

// Firmware-like flash: code with runs of 0xFF padding, as a real image has
function firmware(seed, size) {
	const d = randomBytes(rng(seed), size);
	for (let o = 0; o < size; o += 512) d.fill(0xFF, o + 400, o + 512);
	d.set([0xFC, 0xFF, 0x01, 0x20], 0);
	return d;
}

async function radioWith(boardId = BOARD, opts = {}) {
	const sim = await simulation(fb, boardId, 7);
	const radio = new FakeRadio(sim, { state: "rfoundry", spiSize: 0x200000, ...opts });
	radio.flash.set(firmware(1, 0x30000), APP_BASE - FLASH_BASE);
	const ops = [];
	const op = radio.stubOp.bind(radio);
	radio.stubOp = (o, p, reply) => { ops.push(o); op(o, p, reply); };
	return { sim, radio, ops };
}

// The hand-over over the plain stream, then every byte from the radio through the Mac's tty: the tty goes under the
// page's decoding, and a HELLO starts the session over it (ESCAPE again from a v7 loader)
async function enterMac(radio, read, log = () => {}) {
	const s = new F4Stub(radio.serialStream(), { log, reopen: async () => radio.serialStream(), board: fb.f4stub.boards[radio.board.id], read });
	await s.enterFromRFoundry(image, () => {}, { entry: stubJson.run });
	s.s = macTty(s.s.plain ?? s.s);
	await s.hello();
	await s.configure();
	return s;
}

async function shortIdle(fn) {
	const idle = FRAME.idle;
	FRAME.idle = 60;
	try { return await fn(); } finally { FRAME.idle = idle; }
}

test("read mode: escaped records (384-byte PEEKs from an older loader) on macOS, 4 KB records elsewhere", () => {
	for (const p of ["MacIntel", "macOS", "MacPPC"]) assert.deepEqual(readMode("", p), { how: "escape", n: PEEK_SMALL, why: "macOS", bad: null }, p);
	for (const p of ["Linux x86_64", "Win32", "Windows", "Linux", "", "CrOS"]) assert.deepEqual(readMode("", p), { how: "read", n: BLOCK, why: "default", bad: null }, p);
	assert.equal(readMode().how, "read");
});

test("read mode: ?serialread= overrides the platform, and a value it doesn't know is logged and ignored", () => {
	assert.deepEqual(readMode("?serialread=read", "MacIntel"), { how: "read", n: BLOCK, why: "?serialread=read", bad: null });
	assert.deepEqual(readMode("?serialread=Escape", "Win32"), { how: "escape", n: PEEK_SMALL, why: "?serialread=Escape", bad: null });
	assert.deepEqual(readMode("?serialread=peek", "Linux x86_64"), { how: "peek", n: PEEK_SMALL, why: "?serialread=peek", bad: null });
	assert.deepEqual(readMode("?serialread=peek:256", "Win32"), { how: "peek", n: 256, why: "?serialread=peek:256", bad: null });
	assert.deepEqual(readMode("?version=v0.4.1&serialread=PEEK:4096", "MacIntel"), { how: "peek", n: 4096, why: "?serialread=PEEK:4096", bad: null });
	assert.equal(readMode("?serialread=peek:1", "").n, 1);
	for (const bad of ["peek:0", "peek:4097", "peek:", "peek:abc", "slow", "", "readx"]) {
		const q = `?serialread=${encodeURIComponent(bad)}`;
		assert.deepEqual(readMode(q, "MacIntel"), { how: "escape", n: PEEK_SMALL, why: "macOS", bad }, bad);
		assert.deepEqual(readMode(q, "Linux x86_64"), { how: "read", n: BLOCK, why: "default", bad }, bad);
	}
});

test("the stub's log names the read mode at the start, and a bad override", () => {
	const lines = [];
	new F4Stub({}, { log: (l) => lines.push(l), read: readMode("?serialread=nope", "MacIntel") });
	assert.deepEqual(lines, ["?serialread=nope is not read, escape or peek[:1-4096]: ignored",
		"flash reads: 4 KB READ records with no 0xFF on the wire (ESCAPE); 384-byte PEEKs from a loader older than v7 (macOS)"]);
	lines.length = 0;
	new F4Stub({}, { log: (l) => lines.push(l), read: readMode("?serialread=peek", "MacIntel") });
	assert.deepEqual(lines, ["flash reads: 384-byte PEEKs, one at a time (?serialread=peek)"]);
	lines.length = 0;
	new F4Stub({}, { log: (l) => lines.push(l), read: readMode("?serialread=read", "MacIntel") });
	assert.deepEqual(lines, ["flash reads: 4 KB READ records (?serialread=read)"]);
});

test("the Mac tty model: bytes without 0xFF arrive whole however late the page reads; 0xFF in a burst is lost", async () => {
	const inner = { buf: new Uint8Array(0), take(n) { const o = this.buf.slice(0, n); this.buf = this.buf.slice(n); return o; }, async write() {} };
	const clean = randomBytes(rng(3), 8192).map((b) => (b === 0xFF ? 0xFE : b));
	const tty = macTty(inner, { lag: 1 });
	inner.buf = clean;
	let got = new Uint8Array(0);
	for (let i = 0; i < 200 && got.length < clean.length; i++) {
		await new Promise((r) => setTimeout(r, 1));
		got = new Uint8Array([...got, ...tty.take(tty.buf.length)]);
	}
	assert.ok(equal(got, clean), "no 0xFF: the driver holds back what the tty can't take");
	assert.equal(tty.lost, 0);
	const tty2 = macTty(inner, { lag: 1 });
	inner.buf = new Uint8Array(4096).fill(0xFF);
	await new Promise((r) => setTimeout(r, 5));
	tty2.take(tty2.buf.length);
	assert.ok(tty2.lost > 0 && tty2.wraps > 0, "a 4 KB burst of 0xFF wraps the count and drops bytes");
});

test("macOS: 4 KB READ records of firmware lose bytes in the tty and the read gives up (the stall seen on a Mac)", async () => {
	const { radio } = await radioWith();
	const lines = [];
	const s = await enterMac(radio, readMode("?serialread=read", "MacIntel"), (l) => lines.push(l));
	await shortIdle(() => assert.rejects(s.readFlash(APP_BASE, BLOCK), (e) => e instanceof StubError && /no clean read/.test(e.message)));
	assert.ok(s.s.lost > 0);
	assert.ok(lines.some((l) => /stalled after \d+ of 4103 bytes/.test(l)), "the log shows the short record");
});

test("macOS, v6 loader: small PEEKs, one in flight, read the same flash byte for byte; blank blocks are not read", async () => {
	const { radio, ops } = await radioWith(BOARD, V6);
	const s = await enterMac(radio, readMode("", "MacIntel"));
	const start = APP_BASE + 0x2C000, n = 0x8000;	// the image's last 16 KB, then 16 KB of erased flash
	radio.flash.fill(0xFF, start + 0x4000 - FLASH_BASE, start + n - FLASH_BASE);
	ops.length = 0;
	const got = await shortIdle(() => s.readFlash(start, n));
	assert.ok(equal(got, at(radio, start, n)));
	assert.equal(s.s.lost, 0, "nothing dropped");
	assert.ok(!ops.includes(OP.READ));
	assert.equal(ops.filter((o) => o === OP.PEEK).length, 4 * Math.ceil(BLOCK / PEEK_SMALL), "4 written blocks, 11 PEEKs each");
});

test("macOS, v6 loader: a 1 MB read through the Mac tty reads every byte; its CRCs come in SUMS replies of 64 blocks", async () => {
	const { radio, ops } = await radioWith(BOARD, V6);
	const s = await enterMac(radio, readMode("", "MacIntel"));
	// firmware in every 16th block, the rest erased: 256 CRCs (1,280 bytes in one SUMS before) and few PEEKs. Each
	// firmware block's CRC-32 holds a 0xFF byte, so a SUMS reply too big for the tty loses bytes
	const n = 0x100000;
	radio.flash.fill(0xFF, 0, n);
	for (let b = 0, seed = 10; b < n / BLOCK; b += 16) {
		let blk;
		do blk = firmware(seed++, BLOCK); while (![0, 8, 16, 24].some((sh) => ((crc32(blk) >>> sh) & 0xFF) === 0xFF));
		radio.flash.set(blk, b * BLOCK);
	}
	ops.length = 0;
	const got = await shortIdle(() => s.readFlash(FLASH_BASE, n));
	assert.ok(equal(got, radio.flash.subarray(0, n)));
	assert.equal(s.s.lost, 0, "nothing dropped");
	assert.equal(ops.filter((o) => o === OP.SUMS).length, n / BLOCK / SUM_SMALL);
	assert.equal(ops.filter((o) => o === OP.PEEK).length, (n / BLOCK / 16) * Math.ceil(BLOCK / PEEK_SMALL));
});

test("macOS, v6 loader: a PEEK the tty damages anyway is asked for again, and a block that differs from the radio's CRC is read again", async () => {
	const { radio } = await radioWith(BOARD, V6);
	const lines = [];
	const s = await enterMac(radio, readMode("", "MacIntel"), (l) => lines.push(l));
	// the SUMS reply for two blocks (16 bytes with its header) arrives whole, then the first PEEK reply loses a byte
	// in the tty (short: asked for again); the first PEEK of the second block arrives whole but with a bit flipped
	// inside a frame whose checksum matches (only the block's CRC catches it)
	s.s.dropAt = 16 + 100;
	const op = radio.stubOp;
	let flipped = false;
	radio.stubOp = (o, p, reply) => op(o, p, (st, body) => {
		const addr = ((p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]) >>> 0;
		if (o === OP.PEEK && addr === APP_BASE + BLOCK && !flipped) { flipped = true; body = body.slice(); body[10] ^= 0x01; }
		return reply(st, body);
	});
	const got = await shortIdle(() => s.readFlash(APP_BASE, 2 * BLOCK));
	assert.ok(equal(got, at(radio, APP_BASE, 2 * BLOCK)));
	assert.ok(lines.some((l) => /op 0x2: reply short/.test(l)), "the short reply was asked for again");
	assert.ok(lines.some((l) => /block does not match the radio's CRC, reading again/.test(l)), "the damaged block was read again");
});

test("macOS, v6 loader: a whole update through the Mac tty: the codec guard's read and the shared sector read come in small PEEKs", async () => {
	const { sim, radio, ops } = await radioWith(BOARD, V6);
	const owned = fb.f4stub.boards[BOARD].owned;
	const s = await enterMac(radio, readMode("", "MacIntel"));
	const img = firmware(2, 0x48000);
	ops.length = 0;
	const r = await shortIdle(() => s.writeImage(owned, [[APP_BASE, img]]));
	assert.ok(r.written > 0);
	assert.ok(equal(at(radio, APP_BASE, img.length), img));
	for (const [a, d] of sim.codecSegments) assert.ok(equal(at(radio, a, d.length), d), `codec ${a.toString(16)}`);
	assert.equal(s.s.lost, 0);
	assert.ok(!ops.includes(OP.READ), "no READ record on a Mac");
	assert.ok(ops.includes(OP.PEEK), "the codec descriptor was read, in PEEKs");
	await s.resetChip();
	assert.equal(radio.running, "rfoundry");
});

test("unescaping: an escape split between two reads decodes; clear() drops a half-read one", async () => {
	const inner = { buf: new Uint8Array(0), take(n) { const o = this.buf.slice(0, n); this.buf = this.buf.slice(n); return o; }, clear() { this.buf = new Uint8Array(0); }, async write() {}, baud: 7 };
	const u = unescaping(inner);
	const data = new Uint8Array([1, 0xFF, 0xFE, 2, 0xFF]);
	const w = escapeFF(data);
	assert.deepEqual([...w], [1, 0xFE, 1, 0xFE, 0, 2, 0xFE, 1]);
	inner.buf = w.slice(0, 2);
	assert.deepEqual([...u.buf], [1]);
	inner.buf = w.slice(2);
	assert.deepEqual([...u.take(9)], [...data], "buf only looks; take has the whole reply");
	inner.buf = new Uint8Array([0xFE]);
	assert.equal(u.buf.length, 0);
	u.clear();
	inner.buf = new Uint8Array([1]);
	assert.deepEqual([...u.buf], [1], "the escape before clear() is gone");
	assert.equal(u.plain, inner);
	assert.equal(u.baud, 7);
});

test("macOS, v7 loader: ESCAPE: 1 MB of internal flash and 256 KB of SPI flash in 4 KB READ records, nothing lost", async () => {
	const { radio, ops } = await radioWith();
	const lines = [];
	const s = await enterMac(radio, readMode("", "MacIntel"), (l) => lines.push(l));
	assert.ok(ops.includes(OP.ESCAPE) && s.s.plain, "the page reads through its decoding");
	const n = 0x100000;
	radio.flash.fill(0xFF, 0, n);
	for (let b = 0; b < n / BLOCK; b += 2) radio.flash.set(firmware(b + 20, BLOCK), b * BLOCK);	// padding 0xFF in every one
	radio.spi.set(firmware(99, 0x40000), 0);
	ops.length = 0;
	const got = await shortIdle(() => s.readFlash(FLASH_BASE, n));
	assert.ok(equal(got, radio.flash.subarray(0, n)));
	const spi = await shortIdle(() => s.readFlash(0, 0x40000, { mem: MEM_SPI }));
	assert.ok(equal(spi, radio.spi.subarray(0, 0x40000)));
	const tty = s.s.plain;
	assert.equal(tty.lost, 0, "nothing dropped");
	assert.equal(tty.wraps, 0, "no 0xFF reached the tty: its count never wrapped");
	assert.ok(ops.includes(OP.READ) && !ops.includes(OP.PEEK));
	assert.ok(!lines.some((l) => /reading again|short|stalled/.test(l)), "no retry");
});

test("macOS, v7 loader: a whole update: READ records and full-size SUMS, escaped, no PEEK", async () => {
	const { sim, radio, ops } = await radioWith();
	const owned = fb.f4stub.boards[BOARD].owned;
	const s = await enterMac(radio, readMode("", "MacIntel"));
	const img = firmware(2, 0x48000);
	ops.length = 0;
	const r = await shortIdle(() => s.writeImage(owned, [[APP_BASE, img]]));
	assert.ok(r.written > 0);
	assert.ok(equal(at(radio, APP_BASE, img.length), img));
	for (const [a, d] of sim.codecSegments) assert.ok(equal(at(radio, a, d.length), d), `codec ${a.toString(16)}`);
	assert.equal(s.s.plain.lost, 0);
	assert.ok(!ops.includes(OP.PEEK) && !s.small, "no small reads with ESCAPE");
	await s.resetChip();
	assert.equal(radio.running, "rfoundry");
});

test("macOS, v7 loader: each HELLO reads plain and turns ESCAPE on again", async () => {
	const { radio, ops } = await radioWith();
	const s = await enterMac(radio, readMode("", "MacIntel"));
	const before = ops.filter((o) => o === OP.ESCAPE).length;
	await s.hello();
	await s.hello();
	assert.equal(ops.filter((o) => o === OP.ESCAPE).length, before + 2);
	assert.ok(s.s.plain && !s.s.plain.plain, "one layer of decoding, not one per HELLO");
	assert.ok(equal(await shortIdle(() => s.readFlash(APP_BASE, 2 * BLOCK)), at(radio, APP_BASE, 2 * BLOCK)));
});

test("macOS, v6 loader: no ESCAPE is sent; the log says the internal flash comes in PEEKs", async () => {
	const { radio, ops } = await radioWith(BOARD, V6);
	const lines = [];
	const s = await enterMac(radio, readMode("", "MacIntel"), (l) => lines.push(l));
	assert.ok(!ops.includes(OP.ESCAPE) && !s.s.plain);
	assert.equal(lines.filter((l) => l === "loader v6 has no ESCAPE: internal flash reads are 384-byte PEEKs, one at a time").length, 1, "once");
	assert.ok(s.small);
});

test("Linux and Windows keep the 4 KB READ records", async () => {
	const { radio, ops } = await radioWith();
	const s = new F4Stub(radio.serialStream(), { log: () => {}, reopen: async () => radio.serialStream(), board: fb.f4stub.boards[BOARD], read: readMode("", "Linux x86_64") });
	await s.enterFromRFoundry(image, () => {}, { entry: stubJson.run });
	await s.configure();
	ops.length = 0;
	assert.ok(equal(await s.readFlash(APP_BASE, 2 * BLOCK), at(radio, APP_BASE, 2 * BLOCK)));
	assert.ok(ops.includes(OP.READ) && !ops.includes(OP.PEEK) && !ops.includes(OP.ESCAPE), "plain: no ESCAPE either");
});

// ---- the running firmware's reads (link.js): codeplug R and debug link READ_MEM

const MAC = pageMode("", "MacIntel"), PLAIN = pageMode("?serialread=read", "MacIntel");

// A RadioFoundry radio behind the Mac's tty, with 32 KB of mostly erased SPI flash and padded code in the MCU flash
async function firmwareRadio() {
	const { radio } = await radioWith();
	const spi = firmware(2, 0x8000);
	spi.fill(0xFF, 0x2000, 0x6000);
	radio.spi.set(spi, 0x10000);
	const sizes = [];
	const answer = radio.serialAnswer.bind(radio);
	radio.serialAnswer = (req) => {
		if (req[0] === 0x52) sizes.push((req[6] << 8) | req[7]);
		else if (req[0] === 0xA5 && req[2] === 0x0C) sizes.push(req[10] | (req[11] << 8));	// payload from byte 6: addr, then n
		return answer(req);
	};
	const tty = macTty(radio.serialStream());
	return { radio, spi, sizes, tty };
}

test("Mac: a 32 KB codeplug read at full size loses bytes in the tty and never completes", async () => {
	const { tty } = await firmwareRadio();
	const link = new Link(tty, { timeout: 100, read: PLAIN });
	assert.equal(link.piece, null);
	await assert.rejects(link.cpsRead(1, 0x10000, 0x8000, 1), LinkError);
	assert.ok(tty.lost > 0);
});

test("Mac: the same 32 KB in 384-byte codeplug reads arrives whole", async () => {
	const { spi, sizes, tty } = await firmwareRadio();
	const link = new Link(tty, { read: MAC });
	assert.equal(link.piece, PIECE_SMALL);
	const r = await link.cpsDump(1, 0x10000, 0x8000);
	assert.ok(r.complete);
	assert.ok(equal(r.data, spi));
	assert.equal(tty.lost, 0);
	assert.equal(tty.wraps, 0);
	assert.equal(sizes.length, Math.ceil(0x8000 / PIECE_SMALL));
	assert.ok(sizes.every((n) => n <= PIECE_SMALL));
});

test("Mac: READ_MEM of erased flash at 1,000 bytes loses bytes; in 384-byte pieces 32 KB arrives whole", async () => {
	const { radio, tty } = await firmwareRadio();
	const blank = FLASH_BASE + 0xF8000;	// erased internal flash: every byte 0xFF
	radio.flash.fill(0xFF, blank - FLASH_BASE, blank - FLASH_BASE + 0x8000);
	await assert.rejects(new Link(tty, { timeout: 100, read: PLAIN }).readMem(blank, 1000), LinkError);
	assert.ok(tty.lost > 0);

	const next = await firmwareRadio();
	next.radio.flash.fill(0xFF, blank - FLASH_BASE, blank - FLASH_BASE + 0x4000);
	const link = new Link(next.tty, { read: MAC });
	const want = at(next.radio, APP_BASE, 0x4000);
	assert.ok(equal(await link.readMem(APP_BASE, 0x4000), want));
	assert.ok(equal(await link.readMem(blank, 0x4000), at(next.radio, blank, 0x4000)));
	assert.equal(next.tty.lost, 0);
	assert.equal(next.sizes.length, 2 * Math.ceil(0x4000 / PIECE_SMALL));
	assert.ok(next.sizes.every((n) => n <= PIECE_SMALL));
});

test("Linux and Windows read at full size: no cap on the codeplug or memory reads", async () => {
	for (const p of ["Linux x86_64", "Win32"]) assert.equal(new Link(null, { read: pageMode("", p) }).piece, null, p);
	assert.equal(new Link(null).piece, null);	// no page: the default
	assert.equal(new Link(null, { read: pageMode("?serialread=peek:256", "Win32") }).piece, 256);
	const { radio, sizes } = await firmwareRadio();
	const r = await new Link(radio.serialStream()).cpsDump(1, 0x10000, 0x8000);
	assert.ok(r.complete);
	assert.deepEqual(sizes, [0x8000]);
});
