// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// YSF frame layer against MMDVMHost's own classes (YSFFICH, YSFPayload,
// Golay24128): our encoder's output decoded by MMDVM, and MMDVM's encoder
// output decoded by us. This is the only external anchor available: there
// are no public YSF test vectors.
//
// Known MMDVM limits, handled here rather than worked around:
// - MMDVM reads MR as 2 bits (getMR masks & 0x03) although it writes 3, so
//   the cross-check only uses MR 0..2.
// - MMDVM has no setters for CM, DT, CS or SQL and no getters for CS or SQL,
//   so MMDVM-encoded FICH frames always carry CM 0, DT 0, CS 0, SQL 0.
// - MMDVM has no writer for a DN (DCH2) data block; the DN reverse direction
//   goes through its re-encode path (processVDMode2Data rewrites the DCH
//   clean after correcting it). The VW sub-header's DCH goes the same way
//   (processVoiceFRModeData).
//
// From lyra XE1POC's fork (tests/ysf/test_ysf_mmdvm.cc, commit a0469917; CREDITS.md). Changed here: it checks
// core/ysf (ysf.h) rather than the fork's src/ysf, with MMDVMHost pinned in fetch.sh; the Golay code is the one the
// FICH uses (ambeGolay24Encode/Decode), which corrects every pattern of up to three errors where MMDVM's refuses
// some, so each word checks that ours decodes right and that MMDVM, where it accepts, agrees (golay_check); the VW
// sub-header's DCH is checked too; whole DN, V/D mode 1 and VW calls from core/ysf's call layer, as the hotspot's YSF
// mode passes them (call_checks), are read by MMDVMHost frame by frame; failures count, and the run ends with PASS or
// FAIL rather than an assert.
#include "YSFFICH.h"
#include "YSFPayload.h"
#include "Golay24128.h"
extern "C" {
#include "ysf/ysf.h"
#include "dmr/ambe/ambeFec.h"
}
#include <cstdio>
#include <cstring>
#include <cstdlib>

static unsigned checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint32_t rnd_state = 0x12345678u;
static uint32_t rnd_next(void)
{
    rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5;
    return rnd_state;
}

static const char dest_cs[11] = "CQ        ";
static const char src_cs[11] = "XE1ARS    ";
static const char down_cs[11] = "XE1ARS-R  ";
static const char up_cs[11] = "XE1ARS    ";

static ysf_fec_work_t work;
static const unsigned PAYLOAD = 5 + 25;   /* the first payload byte: after the sync and the FICH */

/* One received word of up to three bit errors: the (24,12,8) code corrects every such pattern. Ours must decode it to
 * the sent data. MMDVM's decoder (the (23,12) syndrome table of the first 23 bits and a parity rule) refuses some:
 * every error in the overall parity bit with one in a data bit, and some three-bit patterns. A refusal is counted, not
 * failed, as the NXDN test counts frames only one side decodes; where MMDVM accepts a word, its data must be ours */
static unsigned mmdvm_refused;
static bool golay_check(uint32_t word, uint32_t data)
{
    uint16_t back1 = 0;
    unsigned int back2 = 0;
    bool ours = ambeGolay24Decode(word, &back1) >= 0 && back1 == data;
    bool ref = CGolay24128::decode24128(word, back2);
    if (!ref)
        mmdvm_refused++;
    return ours && (!ref || back2 == data);
}

static void golay_checks(void)
{
    /* Encode: every 12-bit value must match MMDVM's table. */
    for (uint32_t d = 0; d < 4096; d++) {
        uint32_t mine = ambeGolay24Encode((uint16_t)d);
        uint32_t ref = CGolay24128::encode24128(d);
        CHECK(mine == ref);
        if (mine != ref) { fprintf(stderr, "golay encode mismatch data %03X mine %06X ref %06X\n", d, mine, ref); return; }
    }
    fprintf(stderr, "golay encode: all 4096 values match MMDVM\n");
    /* Decode: every codeword with 0, 1 and 2 bit errors, and sampled codewords with every 3-bit error pattern
     * (golay_check). */
    unsigned patterns = 0, before = failures;
    for (uint32_t d = 0; d < 4096; d++) {
        uint32_t code = CGolay24128::encode24128(d);
        CHECK(golay_check(code, d));
        patterns++;
        for (unsigned i = 0; i < 24; i++) {
            CHECK(golay_check(code ^ (1u << i), d));
            patterns++;
            for (unsigned j = i + 1; j < 24; j++) {
                CHECK(golay_check(code ^ (1u << i) ^ (1u << j), d));
                patterns++;
            }
        }
    }
    for (unsigned t = 0; t < 64; t++) {
        uint32_t data = rnd_next() & 0xFFFu, code = CGolay24128::encode24128(data);
        for (unsigned i = 0; i < 24; i++)
            for (unsigned j = i + 1; j < 24; j++)
                for (unsigned k = j + 1; k < 24; k++) {
                    CHECK(golay_check(code ^ (1u << i) ^ (1u << j) ^ (1u << k), data));
                    patterns++;
                }
    }
    fprintf(stderr, "golay decode: %u error patterns, %u failed; MMDVM refused %u that ours corrects\n",
            patterns, failures - before, mmdvm_refused);
}

static ysf_fich_t mkfich(unsigned fi, unsigned fn, unsigned dt, unsigned dev, unsigned mr, unsigned dgid)
{
    ysf_fich_t f;
    memset(&f, 0, sizeof f);
    f.fi = (uint8_t)fi; f.fn = (uint8_t)fn; f.dt = (uint8_t)dt;
    f.dev = dev != 0; f.mr = (uint8_t)mr; f.dgid = (uint8_t)dgid;
    return f;
}

/* A frame with the sync and this FICH, the payload zero */
static void frame_start(uint8_t *frame, const ysf_fich_t *f)
{
    memset(frame, 0, YSF_FRAME_BYTES);
    ysf_frame_begin(frame);
    ysf_fich_put(frame, f);
}

static void fich_checks(void)
{
    /* Ours -> MMDVM. */
    static const struct { unsigned fi, fn, dt, dev, mr, dgid; } cases[] = {
        { 0, 0, 0, 0, 0, 42 }, { 1, 0, 0, 0, 0, 42 }, { 1, 5, 0, 0, 1, 0 },
        { 1, 7, 2, 1, 2, 127 }, { 2, 0, 1, 0, 0, 126 }, { 3, 3, 3, 1, 2, 1 },
    };
    for (unsigned t = 0; t < sizeof cases / sizeof *cases; t++) {
        ysf_fich_t f = mkfich(cases[t].fi, cases[t].fn, cases[t].dt, cases[t].dev, cases[t].mr, cases[t].dgid);
        f.cm = 1; f.bn = 2; f.bt = 3; f.ft = 6; f.voip = true;
        uint8_t frame[YSF_FRAME_BYTES];
        frame_start(frame, &f);
        CYSFFICH ref;
        bool ok = ref.decode(frame);
        CHECK(ok);
        if (!ok) continue;
        CHECK(ref.getFI() == cases[t].fi);
        CHECK(ref.getCM() == 1);
        CHECK(ref.getBN() == 2);
        CHECK(ref.getBT() == 3);
        CHECK(ref.getFN() == cases[t].fn);
        CHECK(ref.getFT() == 6);
        CHECK(ref.getDT() == cases[t].dt);
        CHECK(ref.getMR() == cases[t].mr);
        CHECK(ref.getDev() == (cases[t].dev != 0));
        CHECK(ref.getDGId() == cases[t].dgid);
    }
    /* MMDVM -> ours. */
    for (unsigned t = 0; t < sizeof cases / sizeof *cases; t++) {
        if (cases[t].dt != 0) continue;   /* MMDVM cannot set DT */
        CYSFFICH ref;
        ref.setFI((unsigned char)cases[t].fi);
        ref.setBN(2); ref.setBT(3);
        ref.setFN((unsigned char)cases[t].fn);
        ref.setFT(6);
        ref.setMR((unsigned char)cases[t].mr);
        ref.setVoIP(true);
        ref.setDev(cases[t].dev != 0);
        ref.setDGId((unsigned char)cases[t].dgid);
        uint8_t frame[YSF_FRAME_BYTES];
        memset(frame, 0, sizeof frame);
        ysf_frame_begin(frame);
        ref.encode(frame);
        ysf_fich_t f;
        CHECK(ysf_fich_get(frame, NULL, &work, &f) >= 0);
        CHECK(f.fi == cases[t].fi && f.fn == cases[t].fn && f.ft == 6);
        CHECK(f.bn == 2 && f.bt == 3 && f.mr == cases[t].mr && f.voip);
        CHECK(f.dev == (cases[t].dev != 0) && f.dgid == cases[t].dgid);
        CHECK(f.cm == 0 && f.dt == 0 && f.cs == 0 && !f.sql);
    }
    fprintf(stderr, "fich cross-check done\n");
}

static void dch_checks(void)
{
    uint8_t frame[YSF_FRAME_BYTES], csd1[20], csd2[20], out[20], out2[20];
    memcpy(csd1, dest_cs, 10); memcpy(csd1 + 10, src_cs, 10);
    memcpy(csd2, down_cs, 10); memcpy(csd2 + 10, up_cs, 10);

    /* Ours -> MMDVM: header. */
    ysf_fich_t hf = mkfich(YSF_FI_HEADER, 0, YSF_DT_VD1, 0, 0, 42);
    frame_start(frame, &hf);
    ysf_csd_put(frame, csd1, csd2);
    {
        CYSFPayload p;
        CHECK(p.processHeaderData(frame));
        CHECK(p.getDest() && !memcmp(p.getDest(), dest_cs, 10));
        CHECK(p.getSource() && !memcmp(p.getSource(), src_cs, 10));
        /* MMDVM rewrote the frame in place: our decoder still reads both channels. */
        CHECK(ysf_csd_get(frame, NULL, 0, &work, out) >= 0 && !memcmp(out, csd1, 20));
        CHECK(ysf_csd_get(frame, NULL, 1, &work, out2) >= 0 && !memcmp(out2, csd2, 20));
    }
    /* MMDVM -> ours: header. */
    frame_start(frame, &hf);
    {
        CYSFPayload p;
        p.writeHeader(frame, csd1, csd2);
        CHECK(ysf_csd_get(frame, NULL, 0, &work, out) >= 0 && !memcmp(out, csd1, 20));
        CHECK(ysf_csd_get(frame, NULL, 1, &work, out2) >= 0 && !memcmp(out2, csd2, 20));
    }
    /* Ours -> MMDVM: CC FN0 (V/D-1) and back with one flipped air bit. */
    ysf_fich_t cf = mkfich(YSF_FI_COMMS, 0, YSF_DT_VD1, 0, 0, 42);
    frame_start(frame, &cf);
    ysf_vd1_dch_put(frame, csd1);
    {
        CYSFPayload p;
        CHECK(p.processVDMode1Data(frame, 0));
        CHECK(p.getDest() && !memcmp(p.getDest(), dest_cs, 10));
        CHECK(p.getSource() && !memcmp(p.getSource(), src_cs, 10));
    }
    frame[PAYLOAD + 3] ^= 0x10;   /* one air-bit error */
    {
        CYSFPayload p;
        CHECK(p.processVDMode1Data(frame, 0));
        CHECK(p.getDest() && !memcmp(p.getDest(), dest_cs, 10));
    }
    /* MMDVM -> ours: one DCH1 block, read as the V/D-1 DCH (the same channel). */
    frame_start(frame, &cf);
    {
        CYSFPayload p;
        p.writeDataFRModeData1(csd1, frame);
        CHECK(ysf_vd1_dch_get(frame, NULL, &work, out) >= 0 && !memcmp(out, csd1, 20));
    }
    /* Ours -> MMDVM: DN CC FN0/FN1. */
    for (unsigned fn = 0; fn < 2; fn++) {
        ysf_fich_t df = mkfich(YSF_FI_COMMS, fn, YSF_DT_VD2, 0, 0, 42);
        frame_start(frame, &df);
        ysf_dch_put(frame, (const uint8_t *)(fn == 0 ? dest_cs : src_cs));
        CYSFPayload p;
        CHECK(p.processVDMode2Data(frame, (unsigned char)fn));
        if (fn == 0) CHECK(p.getDest() && !memcmp(p.getDest(), dest_cs, 10));
        else CHECK(p.getSource() && !memcmp(p.getSource(), src_cs, 10));
    }
    /* MMDVM -> ours: DN, through its re-encode path. Build a DN frame, flip
     * one air bit, let MMDVM correct and rewrite it, decode it ourselves. */
    {
        ysf_fich_t df = mkfich(YSF_FI_COMMS, 1, YSF_DT_VD2, 0, 0, 42);
        uint8_t clean[YSF_FRAME_BYTES];
        frame_start(frame, &df);
        ysf_dch_put(frame, (const uint8_t *)src_cs);
        memcpy(clean, frame, sizeof clean);
        frame[PAYLOAD + 1] ^= 0x04;
        CYSFPayload p;
        CHECK(p.processVDMode2Data(frame, 1));
        CHECK(!memcmp(frame, clean, sizeof frame));
        CHECK(ysf_dch_get(frame, NULL, &work, out) >= 0 && !memcmp(out, src_cs, 10));
    }
    /* Ours -> MMDVM: Data FR header-style CC FN0 (CSD1/CSD2). The function
     * returns ret1 && (fn == 0), so FN0 is the frame whose return value
     * means "both DCHs decoded". Flip one air bit in each DCH: MMDVM must
     * correct and rewrite both in place, restoring the clean frame. */
    {
        ysf_fich_t df = mkfich(YSF_FI_COMMS, 0, YSF_DT_DATA, 0, 0, 42);
        uint8_t clean[YSF_FRAME_BYTES];
        frame_start(clean, &df);
        ysf_csd_put(clean, csd1, csd2);
        memcpy(frame, clean, sizeof frame);
        frame[PAYLOAD + 5] ^= 0x20;    /* one air-bit error in DCH-1 */
        frame[PAYLOAD + 14] ^= 0x08;   /* one air-bit error in DCH-2 */
        CYSFPayload p;
        CHECK(p.processDataFRModeData(frame, 0));
        CHECK(p.getDest() && !memcmp(p.getDest(), dest_cs, 10));
        CHECK(p.getSource() && !memcmp(p.getSource(), src_cs, 10));
        CHECK(!memcmp(frame, clean, sizeof frame));
        CHECK(ysf_csd_get(frame, NULL, 0, &work, out) >= 0 && !memcmp(out, csd1, 20));
        CHECK(ysf_csd_get(frame, NULL, 1, &work, out2) >= 0 && !memcmp(out2, csd2, 20));
    }
    /* MMDVM -> ours: Data FR CC FN1 (CSD3 + DT1) via its writers. */
    {
        ysf_fich_t df = mkfich(YSF_FI_COMMS, 1, YSF_DT_DATA, 0, 0, 42);
        frame_start(frame, &df);
        uint8_t csd3[20], dt1[20];
        memcpy(csd3, "REM1      REM2      ", 20);
        memcpy(dt1, "DT1:0123456789ABCDE", 20);
        CYSFPayload p;
        p.writeDataFRModeData1(csd3, frame);
        p.writeDataFRModeData2(dt1, frame);
        CHECK(ysf_csd_get(frame, NULL, 0, &work, out) >= 0 && !memcmp(out, csd3, 20));
        CHECK(ysf_csd_get(frame, NULL, 1, &work, out2) >= 0 && !memcmp(out2, dt1, 20));
    }
    /* VW sub-header (FN 0, FT 1): our DCH (CSD3) accepted by MMDVM; then with one air-bit error, which MMDVM
     * corrects and rewrites, and we read back. */
    {
        ysf_fich_t vf = mkfich(YSF_FI_COMMS, 0, YSF_DT_VW, 0, 0, 42);
        vf.ft = 1;
        uint8_t csd3[20], clean[YSF_FRAME_BYTES];
        memcpy(csd3, "REM1      REM2      ", 20);
        frame_start(clean, &vf);
        ysf_vw_dch_put(clean, csd3);
        memcpy(frame, clean, sizeof frame);
        {
            CYSFPayload p;
            CHECK(p.processVoiceFRModeData(frame));
            CHECK(!memcmp(frame, clean, sizeof frame));
        }
        frame[PAYLOAD + 20] ^= 0x02;
        {
            CYSFPayload p;
            CHECK(p.processVoiceFRModeData(frame));
            CHECK(!memcmp(frame, clean, sizeof frame));
            CHECK(ysf_vw_dch_get(frame, NULL, &work, out) >= 0 && !memcmp(out, csd3, 20));
        }
    }
    fprintf(stderr, "dch cross-check done\n");
}

/* A voice frame with valid FEC: the 49 parameter bits of frame n, coded as the DMR side codes them */
static void voice_frame(unsigned n, uint8_t v[YSF_VOICE_BYTES])
{
    uint8_t bits[AMBE_PARAM_BITS];
    for (unsigned i = 0; i < AMBE_PARAM_BITS; i++)
        bits[i] = (uint8_t)(((n * 7u + i * 3u) >> (i % 5)) & 1u);
    ambeFecEncode(bits, v);
}

/* A whole call as core/ysf's call layer sends it, which is what the hotspot's YSF mode passes up as YSF_DATA: the
 * 120 on-air bytes of each frame, unchanged (docs/spec/hotspot-ysf.md). MMDVMHost's classes read it frame by frame:
 * the header and terminator's FICH and CSD, each communications frame's FICH, its DCH by the FN and its voice
 * channels' FEC, which a clean frame passes with no error. */
static void call_checks(uint8_t dt, const char *name)
{
    static const char callsign[11] = "N0CALL    ";
    ysf_tx_id_t tid;
    memset(&tid, 0, sizeof tid);
    tid.dgid = 42;
    tid.mr = YSF_MR_DIRECT;
    strcpy(tid.callsign, "N0CALL");
    strcpy(tid.radio_id, "K7Q2Z");
    uint8_t silence[YSF_VOICE_BYTES], zero[AMBE_PARAM_BITS] = { 0 };
    ambeFecEncode(zero, silence);

    ysf_call_tx_t t;
    ysf_call_tx_begin(&t, &tid, dt, false);
    CYSFPayload p;   /* one per call, as MMDVMHost keeps one: it takes each callsign once */
    unsigned frames = 0, heads = 0, terms = 0, comms = 0, data_ok = 0, data_want = 0, vch = 0, voice_errs = 0;
    for (unsigned guard = 0; guard < 10000 && !ysf_call_tx_done(&t); guard++) {
        uint16_t first;
        uint16_t r = ysf_call_tx_ready(&t, &first);
        if (r > 0) {
            /* The call layer sends a frame in pieces, each voice channel as it comes: the frame is whole when its last
             * piece is ready, before that piece is marked sent */
            if (t.nsyms == YSF_FRAME_SYMS && first + r == YSF_FRAME_SYMS && ysf_sync_errs(ysf_call_tx_syms(&t)) == 0) {
                uint8_t f[YSF_FRAME_BYTES];   /* a frame, not the preamble */
                memcpy(f, ysf_call_tx_syms(&t), sizeof f);
                frames++;
                CYSFFICH fich;
                bool ok = fich.decode(f);
                CHECK(ok);
                if (ok) {
                    CHECK(ysf_fich_fi_peek(f) == fich.getFI());   /* the FI read without FEC, as the hotspot reads it */
                    CHECK(fich.getDT() == dt && fich.getDGId() == 42 && fich.getMR() == YSF_MR_DIRECT);
                    unsigned fn = fich.getFN();
                    if (fich.getFI() == YSF_FI_HEADER || fich.getFI() == YSF_FI_TERM) {
                        heads += fich.getFI() == YSF_FI_HEADER;
                        terms += fich.getFI() == YSF_FI_TERM;
                        CYSFPayload h;
                        CHECK(h.processHeaderData(f));
                        CHECK(h.getSource() && !memcmp(h.getSource(), callsign, 10));
                    } else {
                        CHECK(fich.getFI() == YSF_FI_COMMS);
                        comms++;
                        if (dt == YSF_DT_VD2) {
                            bool want = fn <= 1;   /* MMDVMHost returns true for the callsign frames only */
                            data_want += want;
                            data_ok += p.processVDMode2Data(f, (unsigned char)fn) == want;
                            voice_errs += p.processVDMode2Audio(f);
                        } else if (dt == YSF_DT_VD1) {
                            bool want = fn == 0;
                            data_want += want;
                            data_ok += p.processVDMode1Data(f, (unsigned char)fn) == want;
                            voice_errs += p.processVDMode1Audio(f);
                        } else if (fn == 0 && fich.getFT() == 1) {
                            data_want++;   /* VW: the sub-header, its DCH, then two voice channels */
                            data_ok += p.processVoiceFRModeData(f);
                            voice_errs += p.processVoiceFRModeAudio2(f);
                        } else {
                            data_ok++;
                            voice_errs += p.processVoiceFRModeAudio5(f);
                        }
                    }
                }
            }
            ysf_call_tx_sent(&t, r);
        } else if (ysf_call_tx_wants_voice(&t) && vch < YSF_VCH_PER_FRAME * 12) {
            uint8_t v[YSF_VOICE_BYTES];
            voice_frame(vch + 1, v);
            CHECK(ysf_call_tx_voice(&t, v));
            vch++;
        } else if (!t.ending) {
            ysf_call_tx_end(&t, silence);
        } else {
            break;
        }
    }
    CHECK(ysf_call_tx_done(&t));
    CHECK(heads == 1 && terms == 1 && comms >= 12);
    CHECK(data_want > 0 && data_ok == comms);
    CHECK(voice_errs == 0);
    if (dt != YSF_DT_VW)
        CHECK(p.getSource() && !memcmp(p.getSource(), callsign, 10));
    fprintf(stderr, "%s call: %u frames (%u communications), %u DCH MMDVMHost took, %u voice FEC errors\n", name,
            frames, comms, data_want, voice_errs);
}

int main(void)
{
    golay_checks();
    fich_checks();
    dch_checks();
    call_checks(YSF_DT_VD2, "DN");
    call_checks(YSF_DT_VD1, "V/D mode 1");
    call_checks(YSF_DT_VW, "VW");
    if (failures) {
        printf("FAIL YSF MMDVM oracle: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("PASS YSF MMDVM oracle: %u checks, our FICH/DCH/Golay agree with MMDVMHost\n", checks);
    return 0;
}
