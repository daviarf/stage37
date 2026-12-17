/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Guilherme Ruppert (OrganVave)
 * Ported from setBfree's tone generator (src/tonegen.c, src/vibrato.c, GPL-2.0-or-later; Copyright (C) 2003-2004
 * Fredrik Kilander, 2003-2004 Robin Gareus, 2003-2004 Ken Restivo, 2008-2015 Robin Gareus, 2010 Will Panther). */
/* ORGAN: the tone generator (ORGAN.md). setBfree's oscGenerateFragment rewritten in integer C, with its data
 * (eng_organ_tables.h, tools/gen_organ_tables.py):
 *   - 91 wheels, each a 32-bit DDS on the shared sine (setBfree: looped wavetables; the same frequencies). A wheel
 *     turns while a key holds it and keeps its phase while it rests, as setBfree's wavetable position does.
 *   - the keys' contributions (wheel, bus, level: tapering and, if on, crosstalk) summed per wheel and bus;
 *     the drawbars weigh the buses (setting / 8, linear).
 *   - setBfree's fragment of 128 samples: key events and drawbar changes act at a fragment's start; a wheel that
 *     comes on runs the attack envelope (the contact click), one that goes off the release, over the fragment; a
 *     wheel already sounding steps to its new level at the next fragment. The firmware's blocks are CTL (32)
 *     samples: a fragment is four of them.
 *   - key compression (the level per keys down, ramped over a fragment) and the swell (a one-pole, 25 Hz).
 *   - percussion (setBfree's HIPASS_PERCUSSION build): the wheels' contacts on the 4' (or 2 2/3') bus, whatever the
 *     drawbar, as a first difference, with an envelope that falls 60 dB in 1 s (fast) or 4 s (slow) from the
 *     starting level (normal 11.0, soft 5.5132) and resets when no key is down. On: the whole mix steps to the
 *     swell x 0.60512 (normal; soft 1.0) and the 1' is muted, as setBfree does.
 *   - the scanner vibrato / chorus (setBfree's vibrato.c): a 1024-sample delay line read at 1 + amp + amp * sin
 *     samples, amp 3 / 6 / 9, the scanner at 7.25 Hz; the chorus mixes it with the dry at 0.7071. As setBfree
 *     (0.10.2): one scanner, fed by the upper and / or the lower manual by their own switches (OP_VIB_UP, OP_VIB_LO);
 *     the pedals and the percussion stay dry. The rest of the organ is dry; a patch with OP_VIB_ROUTE 0 routes both.
 * Keys use setBfree's numbers: 0..60 the upper manual (C..C), 64..124 the lower, 128..159 the pedals; buses 0..8
 * upper (16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1'), 9..17 lower, 18..26 pedals.
 * The output is in setBfree's units: 1.0 (one wheel at full level) = 32768.
 * ADVANCED EDIT (0.9.4): setBfree's other tone generator settings, from patch bytes 57..85 (the "zero is the default" coding):
 * the tuning, the attack and release click envelopes (rebuilt by org_env_build: setBfree's initEnvelopes with glibc's rand()
 * drawn from the same point), the percussion's times, levels and buses, the scanner's rate and depths. The defaults are the
 * tables of eng_organ_tables.h as they were, so a patch of zeros sounds as before. Built in the main loop (org_adv_poll).
 * 0.15.0: the crosstalk and the click gains (ATTACK / RELEASE GAIN) are removed; their bytes are reserved (see the enum).
 * Formats: wheel x Q15, the click envelopes Q14 (0.9.5), gains Q12 (up to 16.0 per wheel: about 61 keys on one wheel at full drawbars), levels Q18,
 * the percussion's envelope Q24 (the decay per block in Q16, the one 64-bit multiply per block). */
#include "eng_organ_tables.h"
#include "eng_organ_xt.c"             /* the crosstalk: setBfree's model, built into RAM (org_init) */

#define ORG_NWHEEL 92u                  /* 1..91 (0 unused, as setBfree's) */
#define ORG_NBUS 27u
#define ORG_NKEY 160u
#define ORG_FRAG 128u
#define ORG_SUB (ORG_FRAG / CTL)        /* firmware blocks per fragment */
#define ORG_QLEN 64u                    /* key messages per fragment (more are dropped, as a full queue) */
#define ORG_GMAX 65535                  /* gain ceiling, Q12 */
#define ORG_PERC_NORM (11u << 24)       /* the percussion envelope's start, Q24: setBfree's 11.0 x 1.0 */
#define ORG_PERC_SOFT (22582u << 12)    /* 11.0 x 0.5012 = 5.5132, Q24 */
#define ORG_PERC_FAST 65208u            /* the decay per block (32 samples), Q16: 60 dB in 1 s (10^(-96/44100)) */
#define ORG_PERC_SLOW 65454u            /* the same, 60 dB in 4 s (10^(-24/44100)) */
#define ORG_PERC_GAIN 19829u            /* the mix's gain while the percussion is on, normal: 0.60512, Q15 */
#define ORG_VIB_INC 706122u             /* the scanner's phase step: 7.25 Hz at 44.1 kHz, 2^32 * 7.25 / 44100 */
#define ORG_VIB_N 1024u                 /* the delay line: 1024 samples (setBfree's BUF_SIZE) */
#define ORG_VIB_CLAMP 65535.0f          /* the delay line's input: x / 8, clamped */

enum { ORG_ADD = 1, ORG_MOD = 2, ORG_REM = 4 };   /* setBfree's rflags: OR_ADD / ORF_MODIFIED / OR_REM */

typedef struct {
    float lvl[ORG_NBUS];                /* the bus levels (aot busLevel), Q18 units as floats (0.11.0: single precision) */
    float sum;                          /* the swell mix with the drawbars (aot sumSwell), Q12 units as a float */
    float pn;                           /* the percussion's contact gain: the perc bus's level, Q12 units, 0 while off */
    float gs, gd;                       /* this fragment: the start gain and the step the envelope scales, Q12 units */
    float pgs, pgd;                     /* the same for the percussion's contact gain */
    float ssum, sgs, sgd;               /* the part of sum that goes to the scanner (the manuals routed through it), and its start / step */
    const int16_t *env;                 /* this fragment's envelope (attack or release), or 0 */
    uint32_t ph;
    int16_t refc;                       /* contributions holding it (aot refCount) */
    int8_t acl;                         /* its place on the active list, -1 off */
    uint8_t rflags;
} org_wheel_t;

typedef struct {
    /* settings (any context; read at a fragment's start) */
    uint8_t bars[ORG_NBUS];             /* drawbars 0..8 */
    uint8_t temp;                       /* 0 gear 60 Hz, 1 gear 50 Hz, 2 equal */
    uint8_t perc, psoft, pfast, psel;   /* percussion: on, soft, fast, the 3rd harmonic (2 2/3') */
    uint8_t vibm;                       /* vibrato: 0 off, 1..3 VIB1..3, 4..6 CHO1..3 */
    uint8_t vup, vlo;                   /* the upper / the lower manual routed through the scanner (setBfree's RT_UPPRVIB / RT_LOWRVIB); the pedals never */
    int8_t ptrig;                       /* the drawbar the percussion mutes (setBfree's osc.perc.bus.trig; -1 none) */
    uint8_t pbusa, pbusb;               /* the percussion's buses: the 4' / 2 2/3' choice (osc.perc.bus.a / b) */
    uint8_t vamp2[3];                   /* the scanner's depth for VIB/CHO 1..3, in half samples (scanner.modulation.v1..v3 x 2) */
    uint32_t vinc;                      /* the scanner's phase step */
    uint32_t pe_norm, pe_soft;          /* the percussion envelope's start, Q24 (normal / soft) */
    uint16_t pdec_fast, pdec_slow;      /* its decay per block, Q16 */
    const int16_t (*atk)[128];          /* the attack / release envelopes in use (flash: setBfree's, or the RAM ones) */
    const int16_t (*rel)[128];
    const uint32_t (*wtab)[91];         /* the wheels' increments by temperament (flash, or scaled by the tuning) */
    uint16_t swell;                     /* the swell pedal, Q15 (32768 = 1.0) */
    uint32_t mg;                        /* the output volume (OP_EXPR), Q15: 10^(-i/20) (0.10.3) */
    /* state (the audio path) */
    org_wheel_t w[ORG_NWHEEL];
    uint8_t acl[ORG_NWHEEL];            /* the active list (activeOscList) */
    uint8_t nacl;
    uint8_t ins[ORG_NWHEEL];            /* the fragment's wheels, in active-list order (the core program) */
    uint8_t nins;
    uint8_t sub;                        /* the block within the fragment, 0..3 */
    uint8_t keys[ORG_NKEY];             /* 0 up, 1 down */
    uint32_t kage[ORG_NKEY], kseq;      /* when each key went down (a counter): the overload releases the oldest */
    uint8_t ndown;                      /* keys down (keyDownCount; at most 61 + 61 + 32) */
    uint8_t adown;                      /* keys down on the audio side (the fragment's messages applied) */
    uint8_t bars_cur[ORG_NBUS], temp_cur;
    uint8_t perc_cur, psoft_cur, pfast_cur, psel_cur, vibm_cur;
    uint8_t vup_cur, vlo_cur, vrt_cur;  /* the routing as the fragment saw it; vrt: the scanner is in use (a type on and a manual routed) */
    uint16_t pbus_cur;                  /* the percussion's buses as the fragment saw them */
    uint8_t q[ORG_QLEN], nq;            /* key messages: 1 on, 0 off */
    uint8_t qk[ORG_QLEN];
    float kcf, kcdf;                    /* key compression level and its step per sample (setBfree's keyCompLevel, float, 0.11.0) */
    int32_t sw;                         /* the swell's current gain, Q24 */
    int32_t pdg;                        /* the mix's gain for the percussion, Q15 (ORG_PERC_GAIN normal, else 32768) */
    uint32_t pe;                        /* the percussion envelope, Q24 */
    int32_t pz;                         /* the percussion's previous contact sample (the first difference) */
    uint32_t vpos, vst;                 /* the vibrato's delay line position and scanner phase */
    float vb[ORG_VIB_N];                /* the delay line, x / 8 (single precision, 0.11.0) */
} org_t;

static org_t org;
/* ADVANCED EDIT's RAM: the click envelopes */
static int16_t org_atk_ram[8][128] __attribute__((section(".pool")));
static int16_t org_rel_ram[8][128] __attribute__((section(".pool")));
/* what the click envelopes were built from (0: setBfree's defaults, the flash tables): the six click bytes 58..63 */
static uint8_t org_b_env[2];                            /* 0.18.7: the two click levels (bytes 59, 63) */
/* the CPU meter's second figure (0.9.28): TIMER5's time nested in the render (the key scan, USB audio), 1/256 of a half, averaged
 * as song.cpu_q8 (audio.c sets it). The overload check counts both: render + this is what it compares with 93 % */
static volatile uint32_t audio_t5_q8, audio_t5_rem;
/* DRAWBAR PRESET MODE (0.9.32, ARP: organ_app.c): the FM-1's keys pick a drawbar set instead of playing. The UI sets
 * org_dbp_mode; the key scan (seq.c keyboard_block) keeps the keys silent and leaves the key pressed last in org_dbp_key
 * (key + 1: 1 the lowest F .. 27 the highest G; 0 none), which the UI takes */
static volatile uint8_t org_dbp_mode, org_dbp_key;
static volatile uint16_t cpu_pop;       /* overload: blocks left of the "Warning: CPU High" popup (0.5 s; audio.c shed_voice arms it) */
static volatile uint8_t org_shed_req;   /* overload: release the oldest key at the next fragment (org_fragment) */

/* GLOBAL's TUNING (0.9.74): the wheels' increments scaled by hz / 440 in RAM, rebuilt when it changes (never per block);
 * at 440 the table is ORG_WINC itself, bit for bit */
static uint32_t org_wtab_ram[3][91];
static uint32_t org_tune_hz = 440;
static void org_set_tuning(uint32_t hz)
{
    uint32_t t, n;
    org_tune_hz = hz;
    for (t = 0; t < 3u; t++)
        for (n = 0; n < 91u; n++)
            org_wtab_ram[t][n] = (uint32_t)((uint64_t)ORG_WINC[t][n] * hz / 440u);
    org.wtab = org_wtab_ram;
}

static void org_init(void)
{
    uint32_t i;
    memset(&org, 0, sizeof org);
    memset(org_b_env, 0, sizeof org_b_env);
    for (i = 0; i < ORG_NWHEEL; i++)
        org.w[i].acl = -1;
    (void)org_xt_build(&ORG_XTP_DEF);                       /* setBfree's crosstalk model, the defaults (eng_organ_xt.c) */
    memset(org_xt_b, 0, sizeof org_xt_b);                  /* the settings the table holds: the defaults (bytes 0) */
    org.ptrig = 8;
    org.pbusa = 3;
    org.pbusb = 4;
    org.vamp2[0] = 6;
    org.vamp2[1] = 12;
    org.vamp2[2] = 18;
    org.vinc = ORG_VIB_INC;
    org.pe_norm = ORG_PERC_NORM;
    org.pe_soft = ORG_PERC_SOFT;
    org.pdec_fast = ORG_PERC_FAST;
    org.pdec_slow = ORG_PERC_SLOW;
    org.atk = ORG_ATK;
    org.rel = ORG_REL;
    org_set_tuning(org_tune_hz);                            /* (the tuning kept over an engine change) */
    org.pbus_cur = 3u | (4u << 4) | (9u << 8);
    org.swell = 32768;
    org.mg = 32768;                                         /* the output volume: full (OP_EXPR 0) */
    org.kcf = ORG_KEYCOMPF[0];
    org.sw = 32768 << 9;
    org.pdg = 32768;
    org.pe = ORG_PERC_NORM;
}

/* a key goes down (on) or up: queued for the next fragment, as setBfree's oscKeyOn / oscKeyOff */
static void org_key(uint32_t k, uint32_t on)
{
    if (k >= ORG_NKEY || (k > 60u && k < 64u) || (k > 124u && k < 128u))
        return;
    if (on && org.keys[k])
        org_key(k, 0);                  /* down again: up first (oscKeyOn) */
    if (!on && !org.keys[k])
        return;
    if (org.nq >= ORG_QLEN)
        return;
    if (on) {
        org.keys[k] = 1;
        org.ndown++;
        org.kage[k] = ++org.kseq;
        org.q[org.nq] = 1;
    } else {
        org.q[org.nq] = 0;
        org.keys[k] = 0;
        org.ndown--;
    }
    org.qk[org.nq++] = (uint8_t)k;
}

/* the key's contributions (org_xt_tab): *n entries and the bus offset (the lower manual: + 9) */
static const uint32_t *org_contrib(uint32_t k, uint32_t *n, uint32_t *boff)
{
    uint32_t tk = k < 128u ? k & 63u : k - 64u;               /* the lower manual reads the upper's entries */
    *boff = (k >= 64u && k < 128u) ? 9u : 0u;
    *n = org_xt_off[tk + 1u] - org_xt_off[tk];
    return org_xt_tab + org_xt_off[tk];
}

static __attribute__((noinline)) void org_msg(uint32_t k, uint32_t on)
{
    uint32_t n, boff, i;
    const uint32_t *c = org_contrib(k, &n, &boff);
    for (i = 0; i < n; i++) {
        uint32_t e = c[i], wn = e >> 25, b = ((e >> 20) & 31u) + boff;
        float lv = (float)(e & 0xFFFFFu);                    /* Q18 units, as floats (the levels of the wheels) */
        org_wheel_t *w = &org.w[wn];
        if (on) {
            if (w->refc == 0) {
                w->rflags = ORG_ADD;
                if (w->acl < 0) {
                    w->acl = (int8_t)org.nacl;
                    org.acl[org.nacl++] = (uint8_t)wn;
                }
            } else {
                w->rflags |= ORG_MOD;
            }
            w->lvl[b] += lv;
            w->refc++;
        } else {
            w->lvl[b] -= lv;
            w->refc--;
            if (w->refc == 0)                                             /* no key holds it: its levels are exactly 0 (no float residue) */
                memset(w->lvl, 0, sizeof w->lvl);
            w->rflags = w->refc == 0 ? ORG_REM : (uint8_t)(w->rflags | ORG_MOD);
        }
    }
}

/* the start of a fragment: the key messages, the drawbars, the percussion and the vibrato, then each active wheel's
 * gains and envelope for the fragment (setBfree's message queue, activated list and removal list) */
static __attribute__((noinline)) void org_fragment(void)
{
    uint32_t i, d, chg = 0, nrem = 0;
    uint8_t rem[ORG_NWHEEL];
    float kctf;
    uint8_t pc = org.perc ? 1u : 0u, psel = org.psel ? 1u : 0u, vm = org.vibm <= 6u ? org.vibm : 0u;
    if (org.adown == 0u)                                             /* setBfree: no key down, the envelope starts over */
        org.pe = org.psoft ? org.pe_soft : org.pe_norm;
    if (org_shed_req) {                                              /* CPU overload: the oldest key held lets go (never the last one) */
        uint32_t k, old = ORG_NKEY;
        org_shed_req = 0;
        if (org.ndown > 1u) {
            for (k = 0; k < ORG_NKEY; k++)
                if (org.keys[k] && (old == ORG_NKEY || org.kage[k] < org.kage[old]))
                    old = k;
            if (old < ORG_NKEY)
                org_key(old, 0);
        }
    }
    for (i = 0; i < org.nq; i++) {
        uint32_t on = org.q[i] & 1u;
        org_msg(org.qk[i], on);
        if (on)
            org.adown++;
        else if (org.adown)
            org.adown--;
    }
    org.nq = 0;
    for (d = 0; d < ORG_NBUS; d++)
        if (org.bars_cur[d] != org.bars[d]) {
            org.bars_cur[d] = org.bars[d] > 8u ? 8u : org.bars[d];
            chg = 1;
        }
    if (org.perc_cur != pc || org.psel_cur != psel)
        chg = 1;
    {
        uint16_t pb = (uint16_t)(org.pbusa | (org.pbusb << 4) | ((uint32_t)(org.ptrig + 1) << 8));
        if (pb != org.pbus_cur) {
            org.pbus_cur = pb;
            chg = 1;
        }
    }
    if (pc && !org.perc_cur)
        org.pz = 0;                                                  /* the first difference starts at the onset */
    org.perc_cur = pc;
    org.psel_cur = psel;
    org.psoft_cur = org.psoft ? 1u : 0u;
    org.pfast_cur = org.pfast ? 1u : 0u;
    org.pdg = (pc && !org.psoft_cur) ? ORG_PERC_GAIN : 32768;
    {
        uint8_t vu = org.vup ? 1u : 0u, vl = org.vlo ? 1u : 0u, vr = (vm && (vu || vl)) ? 1u : 0u;
        if (vu != org.vup_cur || vl != org.vlo_cur)
            chg = 1;                                                 /* the routing moved: every wheel's scanner share is new */
        if (vr != org.vrt_cur && !vr)
            memset(org.vb, 0, sizeof org.vb);                        /* the scanner is off: the delay line starts clean */
        org.vup_cur = vu;
        org.vlo_cur = vl;
        org.vrt_cur = vr;
    }
    org.vibm_cur = vm;
    org.temp_cur = org.temp < 3u ? org.temp : 0u;
    org.nins = 0;
    for (i = 0; i < org.nacl; i++) {
        uint32_t wn = org.acl[i];
        org_wheel_t *w = &org.w[wn];
        org.ins[org.nins++] = (uint8_t)wn;
        if (w->rflags & ORG_REM) {
            rem[nrem++] = (uint8_t)wn;
            w->env = org.rel[i & 7u];
            w->gs = w->sum;
            w->gd = -w->sum;
            w->pgs = w->pn;
            w->pgd = -w->pn;
            w->sgs = w->ssum;
            w->sgd = -w->ssum;
        } else {
            float old = w->rflags & ORG_ADD ? 0.0f : w->sum;
            float oldp = w->rflags & ORG_ADD ? 0.0f : w->pn;
            float olds = w->rflags & ORG_ADD ? 0.0f : w->ssum;
            if ((w->rflags & ORG_MOD) || chg || (w->rflags & ORG_ADD)) {
                float s = 0.0f, sc = 0.0f, pn;
                for (d = 0; d < ORG_NBUS; d++) {
                    float bb = (float)org.bars_cur[d];
                    if (org.perc_cur && (int32_t)d == org.ptrig)
                        bb = 0.0f;                                    /* the 1' (setBfree's trigger bus) is muted while the percussion is on */
                    s += w->lvl[d] * bb;                              /* Q18 * 0..8 (a float: no overflow) */
                    if ((d < 9u && org.vup_cur) || (d >= 9u && d < 18u && org.vlo_cur))
                        sc += w->lvl[d] * bb;                         /* the upper (0..8) or the lower (9..17) manual, if routed through the scanner */
                }
                s *= (1.0f / 512.0f);                                 /* / 8 (the drawbar law), Q18 -> Q12 */
                w->sum = s < 0.0f ? 0.0f : s > (float)ORG_GMAX ? (float)ORG_GMAX : s;
                sc *= (1.0f / 512.0f);
                w->ssum = sc < 0.0f ? 0.0f : sc > w->sum ? w->sum : sc;   /* the same law: with both manuals routed, ssum == sum */
                pn = org.perc_cur ? w->lvl[org.psel_cur ? org.pbusb : org.pbusa] * (1.0f / 64.0f) : 0.0f;   /* the perc bus, whatever its drawbar; Q18 -> Q12 */
                w->pn = pn < 0.0f ? 0.0f : pn > (float)ORG_GMAX ? (float)ORG_GMAX : pn;
            }
            w->gs = old;
            w->pgs = oldp;
            w->sgs = olds;
            if (w->rflags & ORG_ADD) {
                w->env = org.atk[i & 7u];
                w->gd = w->sum;
                w->pgd = w->pn;
                w->sgd = w->ssum;
            } else {
                w->env = 0;
                w->gd = 0;
                w->pgd = 0;
                w->sgd = 0;
            }
        }
        w->rflags = 0;
    }
    for (i = 0; i < nrem; i++) {                                    /* the removal list: the last fills the hole */
        org_wheel_t *v = &org.w[rem[i]];
        uint32_t pos = (uint32_t)v->acl;
        v->acl = -1;
        org.nacl--;
        if (org.nacl) {
            uint32_t mv = org.acl[org.nacl];
            if (mv != rem[i]) {
                org.acl[pos] = (uint8_t)mv;
                org.w[mv].acl = (int8_t)pos;
            }
        }
    }
    kctf = ORG_KEYCOMPF[org.ndown < 128u ? org.ndown : 127u];
    org.kcdf = (kctf - org.kcf) * (1.0f / (float)ORG_FRAG);            /* setBfree: (keyComp - level) / BUFFER_SIZE_SAMPLES */
}

/* the scanner's vibrato / chorus (setBfree's vibratoProc, in integer): the delay line holds x >> 3; a sample is
 * written at 1 + amp + amp * sin ahead of the read point, linear between the two cells, and read out when the
 * point reaches it. vibm 1..3 the vibrato (the wet alone), 4..6 the chorus (x + wet, at 0.7071). */
/* 0.11.0 (owner: setBfree's float path): the wheels sum in single precision, in Q15 units (a gain Q12 x 8 is Q15 per unit of
 * sine). The sine is setBfree's: a table of 1024 points with linear interpolation (ORG_SINEF, generated). Converted to the
 * integer path at the end of the fragment's block (f2i). */
static inline float sine_f(uint32_t ph)
{
    uint32_t i = ph >> 22;
    float a = ORG_SINEF[i];
    return a + (ORG_SINEF[i + 1u] - a) * (float)((ph >> 6) & 0xFFFFu) * (1.0f / 65536.0f);
}
static inline int32_t f2i(float v) { return v >= 0.0f ? (int32_t)(v + 0.5f) : -(int32_t)(0.5f - v); }

static __attribute__((noinline)) void org_vib(const float *x, float *o, uint32_t n)
{
    uint32_t i, amp2 = org.vamp2[((uint32_t)org.vibm_cur - 1u) % 3u];   /* the depth in half samples */
    float ampf = (float)amp2 * 0.5f;
    uint32_t vinc = org.vinc;                                     /* the scanner's phase step */
    uint32_t mixed = org.vibm_cur > 3u;
    uint32_t pos = org.vpos, st = org.vst;
    for (i = 0; i < n; i++) {
        float xs = x[i] * 0.125f, p, f, g, wet;
        uint32_t h, k;
        if (xs > ORG_VIB_CLAMP) xs = ORG_VIB_CLAMP;
        else if (xs < -ORG_VIB_CLAMP) xs = -ORG_VIB_CLAMP;
        p = (float)pos + 1.0f + ampf * (1.0f + sine_f(st));           /* the write point, in cells (setBfree's vibratoProc) */
        h = (uint32_t)p & 1023u;
        f = p - (float)(uint32_t)p;                                   /* the fraction between the two cells */
        k = (h + 1u) & 1023u;
        g = xs * f;
        org.vb[h] += xs - g;
        org.vb[k] += g;
        wet = org.vb[pos] * 8.0f;                                     /* back to x */
        org.vb[pos] = 0.0f;
        o[i] = mixed ? (x[i] + wet) * 0.70710678f : wet;              /* (x + wet) * 0.7071 */
        pos = (pos + 1u) & 1023u;
        st += vinc;
    }
    org.vpos = pos;
    org.vst = st;
}

/* a wheel on the percussion's bus: its sine once per sample, into the organ (y) and the contact (p) with their own gains
 * (the same ramps as the organ's), and the phase advanced. Not inlined (tests/target_budget.py counts it) */
static __attribute__((noinline)) void org_wheel_pc(org_wheel_t *w, uint32_t inc, uint32_t off, uint32_t n, float *y, float *p)
{
    uint32_t ph = w->ph, i;
    float g = w->gs * 8.0f, pg = w->pgs * 8.0f;
    if (w->env) {
        const int16_t *e = w->env + off;
        float gd = w->gd * (1.0f / 2048.0f), pgd = w->pgd * (1.0f / 2048.0f);
        for (i = 0; i < n; i++) {
            float s = sine_f(ph), ee = (float)e[i];
            y[i] += s * (g + ee * gd);
            p[i] += s * (pg + ee * pgd);
            ph += inc;
        }
    } else {
        for (i = 0; i < n; i++) {
            float s = sine_f(ph);
            y[i] += s * g;
            p[i] += s * pg;
            ph += inc;
        }
    }
    w->ph = ph;
}

/* a wheel on the scanner's bus (0.9.28): its sine once per sample, into the dry organ (y: its share that is not on the scanner,
 * sum - ssum), the scanner's input (ys: ssum) and, with p, the percussion's contact; the phase advanced. Not inlined
 * (tests/target_budget.py) */
static __attribute__((noinline)) void org_wheel_sc(org_wheel_t *w, uint32_t inc, uint32_t off, uint32_t n, float *y, float *ys)
{
    uint32_t ph = w->ph, i;
    float g = (w->gs - w->sgs) * 8.0f, sg = w->sgs * 8.0f;
    if (w->env) {
        const int16_t *e = w->env + off;
        float gd = (w->gd - w->sgd) * (1.0f / 2048.0f), sgd = w->sgd * (1.0f / 2048.0f);
        for (i = 0; i < n; i++) {
            float s = sine_f(ph), ee = (float)e[i];
            y[i] += s * (g + ee * gd);
            ys[i] += s * (sg + ee * sgd);
            ph += inc;
        }
    } else {
        for (i = 0; i < n; i++) {
            float s = sine_f(ph);
            y[i] += s * g;
            ys[i] += s * sg;
            ph += inc;
        }
    }
    w->ph = ph;
}
static __attribute__((noinline)) void org_wheel_scp(org_wheel_t *w, uint32_t inc, uint32_t off, uint32_t n, float *y, float *ys,
                                                   float *p)
{
    uint32_t ph = w->ph, i;
    float g = (w->gs - w->sgs) * 8.0f, sg = w->sgs * 8.0f, pg = w->pgs * 8.0f;
    if (w->env) {
        const int16_t *e = w->env + off;
        float gd = (w->gd - w->sgd) * (1.0f / 2048.0f), sgd = w->sgd * (1.0f / 2048.0f);
        float pgd = w->pgd * (1.0f / 2048.0f);
        for (i = 0; i < n; i++) {
            float s = sine_f(ph), ee = (float)e[i];
            y[i] += s * (g + ee * gd);
            ys[i] += s * (sg + ee * sgd);
            p[i] += s * (pg + ee * pgd);
            ph += inc;
        }
    } else {
        for (i = 0; i < n; i++) {
            float s = sine_f(ph);
            y[i] += s * g;
            ys[i] += s * sg;
            p[i] += s * pg;
            ph += inc;
        }
    }
    w->ph = ph;
}

/* add n (= CTL) samples to out[] (not inlined: tests/target_budget.py counts it) */
static __attribute__((noinline)) void org_render(int32_t *out, uint32_t n)
{
    int32_t p[CTL], q[CTL];
    float yf[CTL], pf[CTL], ysf[CTL], vf[CTL];                        /* the wheels' sums, single precision, Q15 units (0.11.0) */
    const float *vv = yf;
    uint32_t i, k, off;
    const uint32_t *winc;
    int32_t swt;
    uint8_t vr = org.vrt_cur;                                         /* the scanner is in use: ys takes the manuals routed through it */
    if (org.sub == 0u)
        org_fragment();
    off = org.sub * CTL;
    org.sub = (uint8_t)((org.sub + 1u) % ORG_SUB);
    winc = org.wtab[org.temp_cur];
    for (i = 0; i < n; i++) {
        yf[i] = 0.0f;
        pf[i] = 0.0f;
    }
    if (vr)
        for (i = 0; i < n; i++)
            ysf[i] = 0.0f;
    for (k = 0; k < org.nins; k++) {
        uint32_t wn = org.ins[k];
        org_wheel_t *w = &org.w[wn];
        uint32_t ph = w->ph, inc = winc[wn - 1u];
        float g = w->gs;
        if (vr && (w->sgs != 0.0f || w->sgd != 0.0f)) {                                /* on the scanner: the sine once, y the dry share */
            if (w->pgs != 0.0f || w->pgd != 0.0f)
                org_wheel_scp(w, inc, off, n, yf, ysf, pf);
            else
                org_wheel_sc(w, inc, off, n, yf, ysf);
            continue;
        }
        if (w->pgs != 0.0f || w->pgd != 0.0f) {                       /* on the percussion's bus: the sine once, both sums */
            org_wheel_pc(w, inc, off, n, yf, pf);
            continue;
        }
        if (w->env) {
            const int16_t *e = w->env + off;
            float gd = w->gd * (1.0f / 2048.0f), gq = g * 8.0f;
            float *yp = yf;
            for (i = n; i; i--) {
                *yp++ += sine_f(ph) * (gq + (float)*e++ * gd);
                ph += inc;
            }
        } else {
            float gq = g * 8.0f, *yp = yf;
            for (i = n; i; i--) {
                *yp++ += sine_f(ph) * gq;
                ph += inc;
            }
        }
        w->ph = ph;
    }
    for (i = 0; i < n; i++)                                           /* the percussion's contact: the integer path (its difference) */
        p[i] = f2i(pf[i]);
    if (vr) {                                                         /* the scanner: its manuals' sound, replaced by its wet; the rest stays dry */
        org_vib(ysf, vf, n);
        for (i = 0; i < n; i++)
            vf[i] += yf[i];                                           /* (yf holds only the dry share since 0.9.28) */
        vv = vf;
    }
    if (org.perc_cur) {                                               /* setBfree's first difference, then the envelope */
        int32_t pz = org.pz, pe = (int32_t)(org.pe >> 12);            /* pe Q12 */
        for (i = 0; i < n; i++) {
            int32_t dd = pz - p[i];                                   /* p[i - 1] - p[i] */
            dd = clamp(dd, -(1 << 20), (1 << 20) - 1);
            pz = p[i];
            q[i] = ((dd >> 5) * pe) >> 7;                             /* d * pe, Q12 * Q12 scaled back */
        }
        org.pz = pz;
        org.pe = (uint32_t)(((uint64_t)org.pe * (org.pfast_cur ? org.pdec_fast : org.pdec_slow)) >> 16);
    } else {
        for (i = 0; i < n; i++)
            q[i] = 0;
    }
    swt = (int32_t)(((((uint32_t)org.swell * (uint32_t)org.pdg) >> 15) * org.mg >> 15) << 9);   /* the output volume (EXPR) in the swell's target */
    for (i = 0; i < n; i++) {
        org.sw += mulq16(swt - org.sw, ORG_SWELL_TC);
        org.kcf += org.kcdf;
        out[i] += f2i((vv[i] + (float)q[i]) * ((float)org.sw * (1.0f / 16777216.0f)) * org.kcf);   /* the swell (Q24) x the key compression */
    }
}
