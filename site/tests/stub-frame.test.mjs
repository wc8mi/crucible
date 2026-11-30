// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A stub frame's body waits while its bytes still come (stub.js readBody, FRAME): a host that carries the reply at
// 2 KB/s instead of the stub's usual 280 KB/s must still get a whole 4 KB sector, and a line that goes quiet halfway
// must fail within the inactivity time. The old fixed deadline (500 ms + 0.2 ms a byte, 1.3 s here) failed the first
// with "frame short", every retry a little further (u46)
import { test } from "node:test";
import assert from "node:assert/strict";
import { Stub, FRAME, FrameError } from "../static/js/flasher/stub.js";

const N = 4103;	// an LZ4 or raw sector record as the MD-9600 read sent it

// A stream that delivers header + body in 64-byte chunks at rate bytes/s, stopping after stopAt bytes of body
function trickle({ rate = 2000, chunk = 64, stopAt = N } = {}) {
	const body = Uint8Array.from({ length: N }, (_, i) => (i * 7 + 3) & 0xFF);
	const sum = body.reduce((a, x) => (a + x) & 0xFF, 0);
	const s = {
		buf: new Uint8Array([0x02, 0x05, N >> 8, N & 0xFF, sum, 0x03]),
		clear() { s.buf = new Uint8Array(0); },
		take(n) { const o = s.buf.slice(0, n); s.buf = s.buf.slice(n); return o; },
		async write() {},
	};
	let sent = 0;
	const timer = setInterval(() => {
		if (sent >= stopAt) return clearInterval(timer);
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

test("a frame that stops halfway fails as short within the inactivity time", async () => {
	const { s, stop } = trickle({ rate: 64000, stopAt: 2048 });
	const stub = new Stub(s, { log: () => {} });
	const t0 = Date.now();
	try {
		await assert.rejects(stub.readFrame(3000), (e) => e instanceof FrameError && /frame short \(2048 of 4103 bytes\)/.test(e.message));
	} finally {
		stop();
	}
	const ms = Date.now() - t0;
	assert.ok(ms >= FRAME.idle && ms < FRAME.idle + 700, `${ms} ms`);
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
