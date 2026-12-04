// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// src/nxdn against MMDVMHost's NXDN classes (GPL-2.0-or-later, pinned in docs/protocol-sources.json), compiled
// on the host as an oracle: LICH, SACCH, FACCH1, CRC, layer 3, scrambler and the 72-bit voice frames must be
// bit-identical in both directions, including over channel errors.
//
// From lyra XE1POC's fork (tests/nxdn/test_nxdn_mmdvm.cc, commit cd501f2d9; CREDITS.md). Changed here: it checks
// core/nxdn (nxdn.h) rather than the fork's src/nxdn, MMDVMHost is
// pinned in fetch.sh, and the whole call is the one an MMDVM hotspot passes (docs/spec/hotspot-nxdn.md). Our frames
// are on air (scrambled behind the FSW); MMDVMHost's classes work on descrambled frames, so each comparison
// descrambles or scrambles with MMDVMHost's own table, which must equal our PN9 first.
#include "NXDNLICH.h"
#include "NXDNSACCH.h"
#include "NXDNFACCH1.h"
#include "NXDNAudio.h"
#include "NXDNDefines.h"
extern "C" {
#include "nxdn/nxdn.h"
#include "dmr/ambe/ambeFec.h"
}
#include <cassert>
#include <cstdio>
#include <cstring>

static uint32_t rnd = 0xC0FFEE11u;
static uint32_t next() { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

// MMDVMHost's scrambler table (NXDNControl.cpp): our PN9 must equal it
static const unsigned char MMDVM_SCRAMBLER[] = {
	0x00U, 0x00U, 0x00U, 0x82U, 0xA0U, 0x88U, 0x8AU, 0x00U, 0xA2U, 0xA8U, 0x82U, 0x8AU, 0x82U, 0x02U,
	0x20U, 0x08U, 0x8AU, 0x20U, 0xAAU, 0xA2U, 0x82U, 0x08U, 0x22U, 0x8AU, 0xAAU, 0x08U, 0x28U, 0x88U,
	0x28U, 0x28U, 0x00U, 0x0AU, 0x02U, 0x82U, 0x20U, 0x28U, 0x82U, 0x2AU, 0xAAU, 0x20U, 0x22U, 0x80U,
	0xA8U, 0x8AU, 0x08U, 0xA0U, 0xAAU, 0x02U };

// Bit positions in a frame (MSB first), MMDVMHost's offsets
static const unsigned LICH_AT = NXDN_FSW_LENGTH_BITS, SACCH_AT = LICH_AT + NXDN_LICH_LENGTH_BITS;
static const unsigned FACCH_AT = NXDN_FSW_LICH_SACCH_LENGTH_BITS;

static void flip(uint8_t *b, unsigned from, unsigned bits, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		unsigned k = from + next() % bits;
		b[k >> 3] ^= (uint8_t)(0x80u >> (k & 7));
	}
}

static void scramble(uint8_t *f)
{
	for (unsigned i = 0; i < 48; i++) f[i] ^= MMDVM_SCRAMBLER[i];
}

static bool bit(const uint8_t *b, unsigned k) { return (b[k >> 3] >> (7 - (k & 7))) & 1; }

static bool same_bits(const uint8_t *a, const uint8_t *b, unsigned from, unsigned n)
{
	for (unsigned k = from; k < from + n; k++)
		if (bit(a, k) != bit(b, k)) return false;
	return true;
}

int main()
{
	// The scrambler: each symbol nxdn_pn marks has its sign bit (the dibit's first) flipped
	uint8_t mask[48] = { 0 };
	for (unsigned s = 0; s < 192; s++)
		if (nxdn_pn((uint16_t)s)) mask[s / 4] |= (uint8_t)(0x80u >> (2 * (s % 4)));
	assert(memcmp(mask, MMDVM_SCRAMBLER, 48) == 0);

	// LICH: every value, both ways
	for (unsigned v = 0; v < 128; v++) {
		uint8_t rf = (uint8_t)(v >> 5), usc = (uint8_t)((v >> 3) & 3), opt = (uint8_t)((v >> 1) & 3), dir = (uint8_t)(v & 1);
		uint8_t ours[48] = { 0 }, theirs[48] = { 0 };
		nxdn_frame_begin(ours, NXDN_LICH(rf, usc, opt, dir));
		CNXDNLICH m;
		m.setRFCT(rf); m.setFCT(usc); m.setOption(opt); m.setDirection(dir);
		m.encode(theirs);
		scramble(theirs);
		// MMDVMHost computes parity only for the RFCT/FCT combinations it sends (0x80, 0xB0 upper nibbles); compare
		// the frames where its rule and the XOR of RFCT and FCT agree, and decode ours with it everywhere
		uint8_t up = (uint8_t)(NXDN_LICH(rf, usc, opt, dir) << 1) & 0xF0;
		bool mm_odd = up == 0x80 || up == 0xB0;
		bool xor_odd = (((up >> 7) ^ (up >> 6) ^ (up >> 5) ^ (up >> 4)) & 1) != 0;
		if (mm_odd == xor_odd) assert(same_bits(ours, theirs, LICH_AT, NXDN_LICH_LENGTH_BITS));
		uint8_t clear[48];
		memcpy(clear, ours, 48);
		scramble(clear);
		CNXDNLICH d;
		bool ok = d.decode(clear);
		assert(!(mm_odd == xor_odd) || ok);
		assert(d.getRFCT() == rf && d.getFCT() == usc && d.getOption() == opt && d.getDirection() == dir);
		if (mm_odd == xor_odd) assert(nxdn_lich_get(theirs, NULL) == (int)NXDN_LICH(rf, usc, opt, dir));
	}

	unsigned sacch_cases = 0, facch_cases = 0, err_cases = 0, sacch_disagree = 0, facch_disagree = 0;
	unsigned sacch_better = 0, facch_better = 0;
	nxdn_fec_work_t w;
	for (unsigned it = 0; it < 2000; it++) {
		// SACCH: ours encodes, MMDVMHost decodes, and the other way, then both with errors
		uint8_t ran = (uint8_t)(next() & 63), structure = (uint8_t)(next() & 3);
		uint32_t data = next() & 0x3FFFF;
		uint8_t in[NXDN_SACCH_BYTES] = { (uint8_t)(structure << 6 | ran), (uint8_t)(data >> 10), (uint8_t)(data >> 2),
						 (uint8_t)((data & 3) << 6) };
		uint8_t ours[48] = { 0 }, theirs[48] = { 0 };
		nxdn_sacch_put(ours, in);
		CNXDNSACCH ms;
		uint8_t raw[5] = { in[0], in[1], in[2], in[3], 0 };
		ms.setRaw(raw);
		ms.encode(theirs);
		scramble(theirs);
		assert(same_bits(ours, theirs, SACCH_AT, NXDN_SACCH_LENGTH_BITS));
		uint8_t out[NXDN_SACCH_BYTES];
		assert(nxdn_sacch_get(theirs, NULL, &w, out) == 0 && memcmp(out, in, NXDN_SACCH_BYTES) == 0);
		flip(ours, SACCH_AT, NXDN_SACCH_LENGTH_BITS, it % 4);
		bool ok = nxdn_sacch_get(ours, NULL, &w, out) >= 0;
		uint8_t clear[48];
		memcpy(clear, ours, 48);
		scramble(clear);
		CNXDNSACCH md;
		bool mok = md.decode(clear);
		// Past the code's reach the two decoders may land on different words: count who got it right
		// (MMDVMHost's data counted too: past the code's reach its CRC passes words whose data is wrong)
		uint8_t d18[3] = { 0 };
		if (mok) md.getData(d18);
		uint32_t mdata = (uint32_t)d18[0] << 10 | (uint32_t)d18[1] << 2 | (uint32_t)d18[2] >> 6;
		bool ours_right = ok && memcmp(out, in, NXDN_SACCH_BYTES) == 0;
		bool theirs_right = mok && md.getRAN() == ran && md.getStructure() == structure && mdata == data;
		sacch_disagree += theirs_right && !ours_right;
		sacch_better += ours_right && !theirs_right;
		if (ok && mok && it % 4 <= 1) {	// within the code's reach both read the same word
			uint32_t got = (uint32_t)out[1] << 10 | (uint32_t)out[2] << 2 | (uint32_t)out[3] >> 6;
			assert(NXDN_SR_RAN(out[0]) == md.getRAN() && (out[0] >> 6) == md.getStructure() && got == mdata);
		}
		if (it % 4 <= 1) assert(ours_right);	// one error always corrected
		sacch_cases++;

		// FACCH1
		uint8_t l3[NXDN_FACCH1_BYTES];
		for (unsigned i = 0; i < NXDN_FACCH1_BYTES; i++) l3[i] = (uint8_t)next();
		memset(ours, 0, 48); memset(theirs, 0, 48);
		unsigned which = it & 1;
		nxdn_facch1_put(ours, (uint8_t)which, l3);
		CNXDNFACCH1 mf;
		mf.setData(l3);
		mf.encode(theirs, FACCH_AT + which * NXDN_FACCH1_LENGTH_BITS);
		scramble(theirs);
		assert(same_bits(ours, theirs, FACCH_AT + which * NXDN_FACCH1_LENGTH_BITS, NXDN_FACCH1_LENGTH_BITS));
		uint8_t back[NXDN_FACCH1_BYTES];
		assert(nxdn_facch1_get(theirs, NULL, (uint8_t)which, &w, back) == 0 && memcmp(back, l3, NXDN_FACCH1_BYTES) == 0);
		flip(ours, FACCH_AT + which * 144, 144, it % 6);
		ok = nxdn_facch1_get(ours, NULL, (uint8_t)which, &w, back) >= 0;
		memcpy(clear, ours, 48);
		scramble(clear);
		CNXDNFACCH1 mfd;
		mok = mfd.decode(clear, FACCH_AT + which * NXDN_FACCH1_LENGTH_BITS);
		uint8_t mback[NXDN_FACCH1_BYTES] = { 0 };
		if (mok) mfd.getData(mback);
		bool f_ours = ok && memcmp(back, l3, NXDN_FACCH1_BYTES) == 0;
		bool f_theirs = mok && memcmp(mback, l3, NXDN_FACCH1_BYTES) == 0;
		facch_disagree += f_theirs && !f_ours;
		facch_better += f_ours && !f_theirs;
		if (f_ours && f_theirs) assert(memcmp(back, mback, NXDN_FACCH1_BYTES) == 0);
		if (it % 6 <= 1) assert(f_ours);
		facch_cases++;
		err_cases += it % 6;

		// Voice: the AMBE+2 FEC (shared with DMR) against MMDVMHost's NXDN audio coding, and nxdn_vch_put's place
		uint8_t params[2][AMBE_PARAM_BITS], packed[13] = { 0 }, theirs_v[18], ours_v[18];
		for (unsigned f = 0; f < 2; f++)
			for (unsigned i = 0; i < AMBE_PARAM_BITS; i++) {
				params[f][i] = next() & 1;
				unsigned k = f * AMBE_PARAM_BITS + i;
				packed[k >> 3] |= (uint8_t)(params[f][i] << (7 - (k & 7)));
			}
		CNXDNAudio audio;
		audio.encode(packed, theirs_v);
		ambeFecEncode(params[0], ours_v);
		ambeFecEncode(params[1], ours_v + 9);
		assert(memcmp(ours_v, theirs_v, 18) == 0);
		uint8_t vf[48] = { 0 }, vback[NXDN_EHR_BYTES];
		nxdn_vch_put(vf, (uint8_t)(it & 3), ours_v);
		nxdn_vch_get(vf, (uint8_t)(it & 3), vback);
		assert(memcmp(vback, ours_v, NXDN_EHR_BYTES) == 0);
	}

	// A whole call as core/nxdn sends it (and an MMDVM hotspot passes it), read by MMDVMHost's classes frame by frame:
	// the VCALL frame, the voice frames of the superframes, the TX_REL frame
	nxdn_vcall_t vc = { NXDN_MSG_VCALL, 0, NXDN_CALL_GROUP, NXDN_VOICE_4800_EHR, 4001, 200, NXDN_CIPHER_NONE, 0 };
	nxdn_call_tx_t tx;
	static const uint8_t silence[NXDN_EHR_BYTES] = { 0xb9, 0xe8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2a, 0x6b };
	unsigned frames = 0, voice = 0, head = 0, rel = 0, vch = 0;
	nxdn_call_tx_begin(&tx, &vc, 12, NXDN_DIR_INBOUND, false);
	for (unsigned guard = 0; guard < 10000 && !nxdn_call_tx_done(&tx); guard++) {
		uint16_t first;
		uint16_t r = nxdn_call_tx_ready(&tx, &first);
		if (r > 0) {
			if (tx.nsyms == NXDN_FRAME_SYMS && first == 0) {
				uint8_t f[48];
				memcpy(f, nxdn_call_tx_syms(&tx), 48);
				frames++;
				assert(f[0] == 0xCD && f[1] == 0xF5 && (f[2] & 0xF0) == 0x90);
				scramble(f);
				CNXDNLICH l;
				assert(l.decode(f) && l.getRFCT() == NXDN_LICH_RFCT_RDCH);
				CNXDNSACCH s;
				assert(s.decode(f) && s.getRAN() == 12);
				if (l.getFCT() == NXDN_LICH_USC_SACCH_SS) {
					voice++;
				} else {
					assert(l.getFCT() == NXDN_LICH_USC_SACCH_NS);
					CNXDNFACCH1 h;
					assert(h.decode(f, FACCH_AT));
					uint8_t d[10];
					h.getData(d);
					assert(((d[3] << 8) | d[4]) == 4001 && ((d[5] << 8) | d[6]) == 200);
					head += (d[0] & 0x3F) == NXDN_MESSAGE_TYPE_VCALL;
					rel += (d[0] & 0x3F) == NXDN_MESSAGE_TYPE_TX_REL;
				}
			}
			nxdn_call_tx_sent(&tx, r);
		} else if (nxdn_call_tx_wants_voice(&tx) && vch < 4 * 10) {
			uint8_t ehr[NXDN_EHR_BYTES];
			for (unsigned i = 0; i < NXDN_EHR_BYTES; i++) ehr[i] = (uint8_t)next();
			assert(nxdn_call_tx_voice(&tx, ehr));
			vch++;
		} else if (!tx.ending) {
			nxdn_call_tx_end(&tx, silence);
		} else {
			break;
		}
	}
	assert(head == 1 && rel == 1 && voice == 10 && frames == 12);
	printf("PASS NXDN frame layer equals MMDVMHost: scrambler, 128 LICH, %u SACCH, %u FACCH1 (%u injected bit errors; "
	       "see below for frames past the codes' reach), voice coding, a whole call\n",
	       sacch_cases, facch_cases, err_cases);
	// Ours is never worse overall: forcing the flushed end state and true erasures
	printf("  decoded right only by MMDVMHost: %u SACCH, %u FACCH1; only by ours: %u SACCH, %u FACCH1\n",
	       sacch_disagree, facch_disagree, sacch_better, facch_better);
	assert(sacch_disagree <= sacch_better && facch_disagree <= facch_better);
	return 0;
}
