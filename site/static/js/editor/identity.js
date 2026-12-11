// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Whose name, DMR ID and boot text a write to a radio sends: the codeplug's, or the radio's own kept (transport.js
// keepIdentity, IDENTITY). Kept by default in a run of radios; never for the radio the codeplug's own came from, or a
// name changed in it would be dropped. Anything in doubt falls on keeping: a wrong name, ID and boot text is worse
// than one not written, and the write dialog shows the choice.

import { IDENTITY, keepIdentity } from "../codeplug/transport.js";

// A chip UID that tells radios apart, else null: some flash chips answer a UID request with all ones or zeros
// (the first word may be mixed with the rest)
export function usableUid(uid) {
	return uid && !/^.{8}(f{16}|0{16})$/i.test(uid) ? uid : null;
}

// The radio whose identity the codeplug being edited carries, by its chip UID: it holds through an unplugged cable
export class IdentityOwner {
	uid = null;	// null: a file's, or a radio's that doesn't say its UID

	// uid: the radio a codeplug was read from, null for a file, a draft or a new one
	loaded(uid) {
		this.uid = usableUid(uid);
	}

	// A write that kept the radio's identity leaves the codeplug's as it was: still the other radio's
	wrote(uid, kept) {
		if (!kept) this.uid = usableUid(uid);
	}

	is(uid) {
		return !!this.uid && this.uid === uid;
	}
}

// Both writes of file to a radio holding have, the codeplug's identity (file) and the radio's own (kept), each {want,
// plan, bytes, ...} as plan(want) gives it. differs: there is an identity to keep. keep: which one the write starts with.
// own: the radio is the codeplug's (IdentityOwner). remembered: the choice at the last write
export async function planIdentity({ file, have, plan, own, remembered }) {
	const want = keepIdentity(file, have);
	const differs = IDENTITY.some(([a, b]) => want.bytes.subarray(a, b).some((x, i) => x !== file.bytes[a + i]));
	// the kept one is planned only when there is something to keep: each plan is a pass over every block's CRC
	const plans = { file: { want: file, ...await plan(file) } };
	plans.kept = differs ? { want, ...await plan(want) } : plans.file;
	return { ...plans, differs, keep: differs && remembered && !own };
}
