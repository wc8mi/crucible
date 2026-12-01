// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A stub frame's body waits while its bytes still come (stub.js readBody, FRAME): a host that carries the reply at
// 2 KB/s instead of the stub's usual 280 KB/s must still get a whole 4 KB sector; one that pauses 3 s halfway (Chrome
// on macOS; the STM32F4 stub from version 6 waits 10 s for it) too; a line that goes quiet halfway must fail within the
// inactivity time and say it stalled. The old fixed deadline (500 ms + 0.2 ms a byte, 1.3 s here) failed the first two
// with "frame short", every retry a little further (u46)
import { test } from "node:test";
import assert from "node:assert/strict";
import { Stub, FRAME, FrameError } from "../static/js/flasher/stub.js";

const N = 4103;	// a raw 4 KB sector record (7-byte record header + 4096)

// A stream that delivers header + body in 64-byte chunks at rate bytes/s, stopping after stopAt bytes of body
// (and none for pause ms once pauseAt bytes of it are sent)
function trickle({ rate = 2000, chunk = 64, stopAt = N, pauseAt = -1, pause = 0 } = {}) {
	const body = Uint8Array.from({ length: N }, (_, i) => (i * 7 + 3) & 0xFF);
	const sum = body.reduce((a, x) => (a + x) & 0xFF, 0);
	const s = {
		buf: new Uint8Array([0x02, 0x05, N >> 8, N & 0xFF, sum, 0x03]),
		clear() { s.buf = new Uint8Array(0); },
		take(n) { const o = s.buf.slice(0, n); s.buf = s.buf.slice(n); return o; },
		async write() {},
	};
	let sent = 0, resume = 0;
	const timer = setInterval(() => {
		if (sent >= stopAt) return clearInterval(timer);
		if (sent === pauseAt && !resume) resume = Date.now() + pause;
		if (Date.now() < resume) return;
		const part = body.subarray(sent, Math.min(stopAt, sent + chunk));
		const b = new Uint8Array(s.buf.length + part.length);
		b.set(s.buf);
		b.set(part, s.buf.length);
		s.buf = b;
		sent += part.length;
	}, (chunk * 1000) / rate);
	return { s, body, stop: () => clearInterval(timer) };
}

test("a 4 KB frame at 2 KB/s in 64-byte chunks arrives whole, with one slow link note", async () => {
	const { s, body, stop } = trickle();
	const log = [];
	const stub = new Stub(s, { log: (m) => log.push(m) });
	const t0 = Date.now();
	try {
		const [status, got] = await stub.readFrame(3000);
		assert.equal(status, 0x05);
		assert.deepEqual(got, body);
	} finally {
		stop();
	}
	assert.ok(Date.now() - t0 > 1320, "slower than the old fixed deadline: it would have come up short");
	assert.equal(log.filter((m) => m.startsWith("slow link:")).length, 1, log.join("\n"));
	await stub.readBody(0);	// noted once only
	assert.equal(log.filter((m) => m.startsWith("slow link:")).length, 1);
});

test("the page waits longer than the STM32F4 stub's 10 s for a packet to be taken", () => {
	assert.ok(FRAME.idle > 10000, `${FRAME.idle} ms`);
});

test("a frame that pauses 3 s halfway arrives whole, with one pause note and no slow link note", async () => {
	const { s, body, stop } = trickle({ rate: 64000, pauseAt: 2048, pause: 3000 });
	const log = [];
	const stub = new Stub(s, { log: (m) => log.push(m) });
	try {
		const [status, got] = await stub.readFrame(3000);
		assert.equal(status, 0x05);
		assert.deepEqual(got, body);
	} finally {
		stop();
	}
	const paused = log.filter((m) => m.startsWith("the link paused "));
	assert.equal(paused.length, 1, log.join("\n"));
	const ms = Number(paused[0].split(" ")[3]);
	assert.ok(ms >= 2900 && ms < 3700 && paused[0].includes(" after 2048 of 4103 bytes"), paused[0]);
	assert.ok(!log.some((m) => m.startsWith("slow link:")), log.join("\n"));
});

test("a frame that stops halfway fails as short within the inactivity time and says it stalled", async (t) => {
	const idle = FRAME.idle;
	FRAME.idle = 1500;	// a short limit here, so the test stays quick
	t.after(() => { FRAME.idle = idle; });
	const { s, stop } = trickle({ rate: 64000, stopAt: 2048 });
	const log = [];
	const stub = new Stub(s, { log: (m) => log.push(m) });
	const t0 = Date.now();
	try {
		await assert.rejects(stub.readFrame(3000), (e) => e instanceof FrameError && /frame short \(2048 of 4103 bytes\)/.test(e.message));
	} finally {
		stop();
	}
	const ms = Date.now() - t0;
	assert.ok(ms >= FRAME.idle && ms < FRAME.idle + 700, `${ms} ms`);
	const stalled = log.filter((m) => /^stalled after 2048 of 4103 bytes \(no byte for 1[5-9]\d\d ms\)$/.test(m));
	assert.equal(stalled.length, 1, log.join("\n"));
	assert.ok(!log.some((m) => m.startsWith("slow link:")), "a stall is not called a slow link");
});

test("a fast frame is not noted as slow", async () => {
	const { s, stop } = trickle({ rate: 2000000, chunk: 4103 });
	const log = [];
	const stub = new Stub(s, { log: (m) => log.push(m) });
	try {
		await stub.readFrame(3000);
	} finally {
		stop();
	}
	assert.ok(!log.some((m) => m.startsWith("slow link:")));
});
