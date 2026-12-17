/* SPDX-License-Identifier: GPL-3.0-only */
/* (este arquivo inclui codigo GPL-3.0 da pasta gpl/; as partes escritas para o PALCO tambem valem sob MPL-2.0)
 * PIANO    soma de modos (cada harmonico medido de um piano real, com seu decaimento) + o ataque gravado, 22,05 kHz
 * FM       6 operadores, os 32 algoritmos e os envelopes do DX7 (le vozes de DX7)
 * RHODES   tine + captador nao linear
 * STRINGS  ensemble de ondas dente de serra com filtro
 * ORGAO    o orgao de rodas e a caixa rotativa do OrganVave / setBfree (gpl/)
 * SYNTH    o sintetizador do FMini-1: tres osciladores e o filtro em escada (gpl/)
 * AMOSTRA  gravacoes curtas em ADPCM, com loop e decaimento calculado */
#include "palco.h"
#include "fastmath.h"
#if defined(PLAT_HOST) || defined(__wasm__)
#define POOL
#else
#define POOL __attribute__((section(".pool")))
#endif
#define FS 44100.0f
#define N PK_BLK
#define H (PK_BLK / 2)
#define NV 40
#define NPV 14                               /* vozes de piano */
#define NFV 14                               /* vozes de FM */
#define NSV 24                               /* vozes de amostra */
#define PM 64                                /* modos por voz */
#define FIN_STEP (1.0f / 44.0f)              /* piano: a nota entra em 2 ms */
#define MODE_BUDGET 460                      /* modos ao mesmo tempo, todas as vozes */
#define SINB 11
#define SINN (1u << SINB)

static float sintab[SINN + 1];
static inline float tsin(uint32_t ph)
{
    uint32_t i = ph >> (32 - SINB);
    float f = (float)(int32_t)((ph >> (32 - SINB - 15)) & 0x7FFFu) * (1.0f / 32768.0f);
    return sintab[i] + (sintab[i + 1] - sintab[i]) * f;
}
static inline float qsin(uint32_t ph) { return sintab[ph >> (32 - SINB)]; }
static float hz(float note) { return 440.0f * fm_exp2f((note - 69.0f) * (1.0f / 12.0f)); }
static uint32_t inc_of(float f) { return (uint32_t)(f * (4294967296.0f / FS)); }
static uint32_t rng = 22222u;
static inline float noise(void) { rng = rng * 1664525u + 1013904223u; return (float)(int32_t)rng * (1.0f / 2147483648.0f); }
static float dec(float tau) { return fm_expf(-(float)N / FS / tau); }

static const pkb_head *bank;
typedef struct {
    uint8_t on, part, type, note, rel, ts;   /* ts: o pad do timbre (brilho, efeito) */
    uint8_t die;                             /* cedeu o lugar: some em DIE blocos (sem estalo) e so entao sai */
    uint8_t key;                             /* a tecla que a tocou (a nota ja leva a oitava da parte) */
    int8_t slot;
    uint32_t age;
    float vel, env, lev, f, sg;              /* env: amortecimento (1 tocando) */
    const void *prm;
    uint32_t p[6], inc[6];
    float e[6], d[6], x[6];
    float z[4], c;
    float fp[6], dt[6];
} voice_t;
static voice_t v_[NV];
static uint32_t clock_;
static struct {
    uint8_t slot;
    int semis;
    float lev, levt, meter;
} part_[2];
static float tone_[NSLOT], fxa[NSLOT], rev_amt, rvs[2], bend_r, mod_, prel = 1.0f;   /* rvs: reverb de cada parte; rev_amt: o maior dos dois */
static int sus, cap_drop, load_;            /* load_: a carga medida do processador, em % (pk_load) */
static uint32_t heldk[4];
static const float SGT[NTYPE] = {1.0f, 0.13f, 0.42f, 0.46f, 0.26f, 0.50f, 0.62f};
static const float SEND[NTYPE] = {0.55f, 0.75f, 0.60f, 1.15f, 0.45f, 0.70f, 0.50f};
static const uint8_t CAP[NTYPE] = {NPV, NFV, 14, 12, 0, 16, 8};   /* amostra: 16 notas; as camadas dividem as NSV leituras */

const pkb_slot *pk_slot(int i) { return bank && (unsigned)i < NSLOT && bank->slot[i].type < NTYPE ? &bank->slot[i] : 0; }
static int type_of(int part)
{
    const pkb_slot *s = pk_slot(part_[part].slot);
    return s ? s->type : -1;
}

/* ------------------------------------------------------------------ orgao */
/* O orgao e a caixa rotativa do OrganVave (GPL-3.0, portados do setBfree): gpl/organvave.c */
#ifndef PK_NO_ORGAN
#include "gpl/organvave.c"
#else                                        /* firmware sem o orgao e a Leslie: o timbre fica mudo */
static void ov_init(void) {}
static void ov_all_off(void) {}
static void ov_key(int note, int on) { (void)note; (void)on; }
static void ov_set(const uint8_t *bars, int perc, int vib, int flags) { (void)bars; (void)perc; (void)vib; (void)flags; }
static int ov_render(float *l, float *r, float gain, int fast, float tone, float speed) { (void)l; (void)r; (void)gain; (void)fast; (void)tone; (void)speed; return 0; }
#endif
static struct {
    uint8_t cnt[128];
    const pkb_organ *reg;
    int keys, fast, part, ts;
    float gain;
} og;
static void organ_keys(void)                 /* as teclas foram zeradas: solta tudo */
{
    int n;
    og.keys = 0;
    for (n = 0; n < 128; n++)
        og.keys += og.cnt[n] != 0;
    if (!og.keys)
        ov_all_off();
}
static void organ_set(const pkb_organ *r, int part, int ts)
{
    og.reg = r;
    og.part = part;
    og.ts = ts;
    {   /* registros cheios saem no mesmo volume dos de tres barras */
        float sm = 0.0f;
        int b;
        for (b = 0; b < 9; b++)
            sm += (float)(r->bars[b] > 8 ? 8 : r->bars[b]);
        og.gain = fm_rsqrtf(fm_maxf(sm, 8.0f) * (1.0f / 24.0f));
    }
    ov_set(r->bars, r->perc, r->rsv[0], r->rsv[1]);
}
static void organ_on(int note)
{
    if (og.cnt[note] || !og.reg)
        return;
    og.cnt[note] = 1;
    og.keys++;
    ov_key(note, 1);
}
static void organ_off(int note)
{
    if (!og.cnt[note])
        return;
    og.cnt[note] = 0;
    og.keys--;
    ov_key(note, 0);
}
static int organ_render(float *l, float *r)
{
    return ov_render(l, r, og.gain, og.fast, tone_[og.ts], fxa[og.ts]);
}

/* ------------------------------------------------------------------ ADPCM (IMA, 4 bits) */
static const int16_t STEP[89] = {7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,
    130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,
    1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
    15289,16818,18500,20350,22385,24623,27086,29794,32767};
static const int8_t IDXT[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static inline int adpcm(int *pred, int *idx, int code)
{
    int st = STEP[*idx], df = st >> 3, p;
    if (code & 4) df += st;
    if (code & 2) df += st >> 1;
    if (code & 1) df += st >> 2;
    p = *pred + ((code & 8) ? -df : df);
    *pred = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
    p = *idx + IDXT[code & 7];
    *idx = p < 0 ? 0 : p > 88 ? 88 : p;
    return *pred;
}

/* ------------------------------------------------------------------ piano */
typedef struct { float a, b, y1, y2, g; } mode_t_;
typedef struct {
    mode_t_ m[PM];
    uint8_t bus[PM];
    int n;
    const uint8_t *ad;                       /* ataque: ADPCM das duas camadas */
    int alen, apos, pred[2], idx[2];
    float ph, inc, s0, s1, wa, wb, ag, fin;
} pv_t;
static pv_t pv[NPV] POOL;
static uint8_t pv_used[NPV], fv_used[NFV], sv_used[NSV];

static float atk_next(pv_t *q)
{
    int i = q->apos++;
    const uint8_t *a = q->ad + (i >> 1), *b = a + ((q->alen + 1) >> 1);
    int sh = (i & 1) * 4;
    return (float)adpcm(&q->pred[0], &q->idx[0], *a >> sh & 15) * q->wa + (float)adpcm(&q->pred[1], &q->idx[1], *b >> sh & 15) * q->wb;
}
static void piano_start(voice_t *v)
{
    const pkb_piano *P = (const pkb_piano *)v->prm;
    const pk_zone *Z = (const pk_zone *)(P + 1), *z;
    const pk_mode *M = (const pk_mode *)(Z + P->nzone);
    pv_t *q = &pv[v->slot];
    int i, n, k = 0, room, j, now = 0, lite;
    float ratio, w[3], vel = v->vel, tn = (tone_[v->ts] - 0.5f) * 2.0f, g;
    while (k + 1 < (int)P->nzone && (int)v->note - Z[k].note > Z[k + 1].note - (int)v->note)
        k++;
    z = &Z[k];
    ratio = fm_exp2f((float)((int)v->note - z->note) * (1.0f / 12.0f));
    /* tres camadas medidas (pp, mf, ff): a forca da tecla mistura continuamente */
    w[0] = w[1] = w[2] = 0.0f;
    if (vel < 0.30f) {
        w[0] = 0.35f + vel * 2.1666f;
    } else if (vel < 0.68f) {
        w[1] = (vel - 0.30f) / 0.38f;
        w[0] = 1.0f - w[1];
    } else {
        w[2] = fm_minf((vel - 0.68f) / 0.32f, 1.0f);
        w[1] = 1.0f - w[2];
    }
    g = z->scale * v->sg;
    n = z->n;
    for (i = 0; i < NPV; i++)
        if (i != v->slot && pv_used[i])
            now += pv[i].n;
    /* em layer com o orgao (que com a Leslie leva metade do processador) o piano toca com menos harmonicos por nota:
     * ficam os mais fortes, e o acorde novo nao estoura o bloco */
    lite = pk_slot(part_[0].slot) && pk_slot(part_[1].slot) && (type_of(0) == T_ORGAN || type_of(1) == T_ORGAN);
    room = (lite ? 170 : MODE_BUDGET) - now;
    room = room < (lite ? 16 : 24) ? (lite ? 16 : 24) : room;
    n = n > room ? room : n;                 /* os modos vem do mais forte para o mais fraco */
    n = n > (lite ? 30 : PM) ? (lite ? 30 : PM) : n;
    for (i = j = 0; i < n; i++) {
        const pk_mode *m = &M[z->first + i];
        float om = m->w * ratio, re, im, rr, c, s, sh;
        if (om > 3.0f)
            continue;
        re = w[0] * m->re[0] + w[1] * m->re[1] + w[2] * m->re[2];
        im = w[0] * m->im[0] + w[1] * m->im[1] + w[2] * m->im[2];
        /* brilho: inclina o espectro em volta de 700 Hz */
        sh = fm_exp2f(tn * 0.55f * fm_clampf(fm_log2f(om * (22050.0f / 6.2831853f / 700.0f)), -2.0f, 3.5f));
        rr = fm_expf(-m->s * ratio);
        c = fm_cosf(om);
        s = fm_sinf(om);
        q->m[j].g = g * sh;
        q->m[j].a = 2.0f * rr * c;
        q->m[j].b = rr * rr;
        /* x[n] = Re(C e^{(-s+jw)n}): os dois valores antes do primeiro */
        q->m[j].y1 = (re * c + im * s) / rr;
        q->m[j].y2 = (re * (c * c - s * s) + im * 2.0f * s * c) / (rr * rr);
        q->bus[j++] = (uint8_t)m->bus;
    }
    q->n = j;
    q->ad = (const uint8_t *)(M + P->nmode) + z->atk;
    q->alen = z->alen;
    q->apos = 0;
    q->pred[0] = q->pred[1] = 0;
    q->idx[0] = q->idx[1] = 20;
    q->wa = (w[0] * z->k0 + w[1]) * z->sc[0];
    q->wb = w[2] * z->sc[1];
    q->ag = g * (1.0f + 0.3f * tn);
    q->inc = ratio;
    q->ph = 0.0f;
    q->fin = 0.0f;
    q->s0 = atk_next(q);
    q->s1 = atk_next(q);
}
static void piano_voice(voice_t *v, float *bl, float *br)
{
    pv_t *q = &pv[v->slot];
    float bus[3][H], e0 = v->env, e1, emax = 0.0f, lv = part_[v->part].lev;
    int i, k;
    for (i = 0; i < H; i++)
        bus[0][i] = bus[1][i] = bus[2][i] = 0.0f;
    for (k = 0; k < q->n; k++) {
        mode_t_ *m = &q->m[k];
        float a = m->a, b = m->b, y1 = m->y1, y2 = m->y2, g = m->g, *o = bus[q->bus[k]], y;
        for (i = 0; i < H; i += 2) {
            y = a * y1 - b * y2;
            y2 = a * y - b * y1;
            o[i] += y * g;
            o[i + 1] += y2 * g;
            y1 = y2;
            y2 = y;
        }
        m->y1 = y1;
        m->y2 = y2;
        y = (fm_fabsf(y1) + fm_fabsf(y2)) * g;
        if (y > emax)
            emax = y;
        /* um modo que ja nao se ouve sai: a energia do ressonador contra -100 dB */
        if (((clock_ + (uint32_t)k) & 31u) == 0u &&
            (y1 * y1 + b * y2 * y2 - a * y1 * y2) * g * g < 1e-10f * (1.0f - 0.25f * a * a / b)) {
            q->n--;
            q->m[k] = q->m[q->n];
            q->bus[k] = q->bus[q->n];
        }
    }
    if (q->apos < q->alen) {
        for (i = 0; i < H; i++) {
            bus[2][i] += (q->s0 + (q->s1 - q->s0) * q->ph) * q->ag;
            q->ph += q->inc;
            while (q->ph >= 1.0f) {
                q->ph -= 1.0f;
                q->s0 = q->s1;
                q->s1 = q->apos < q->alen ? atk_next(q) : 0.0f;
            }
        }
        emax = 1.0f;
    }
    /* abafador: graves demoram mais; as ultimas teclas nao tem abafador */
    e1 = e0;
    if (v->rel && v->note < 90)
        e1 = e0 * fm_expf(-(float)N / FS / ((0.05f + 0.0016f * (float)(90 - (int)v->note)) * prel));
    {
        float st = (e1 - e0) * (1.0f / H) * lv, e = e0 * lv, fi = q->fin;
        for (i = 0; i < H; i++) {
            float m = bus[2][i], a = bus[0][i], b = bus[1][i], w = e * fi * (2.0f - fi);
            bl[i] += (m + a + b) * w;
            br[i] += (m + 0.45f * a + 2.0f * b) * w;   /* o outro microfone */
            e += st;
            if (fi < 1.0f)
                fi = fi + FIN_STEP > 1.0f ? 1.0f : fi + FIN_STEP;
        }
        q->fin = fi;
    }
    v->env = e1;
    v->lev = emax * e1;
    if (!q->n || e1 < 1e-4f)
        v->on = 0;
}

/* ------------------------------------------------------------------ FM (DX7) */
/* por operador, do 6 ao 1: saida (0 som, 1 e 2 barras), 4 soma, 0x10/0x20 entrada da barra 1/2, 0x40 recebe e 0x80
 * devolve a realimentacao */
static const uint8_t ALG[32][6] = {
    {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14},
    {0x41, 0x11, 0x94, 0x01, 0x11, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0x41, 0x94, 0x01, 0x14, 0x01, 0x14},
    {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14},
    {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14}, {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
    {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14},
    {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14}, {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14}, {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14},
    {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04},
    {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04}};
static const uint8_t LVL[20] = {0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46};
static const uint8_t VELD[64] = {0, 70, 86, 97, 106, 114, 121, 126, 132, 138, 142, 148, 152, 156, 160, 163, 166, 170, 173, 174,
    178, 181, 184, 186, 189, 190, 194, 196, 198, 200, 202, 205, 206, 209, 211, 214, 216, 218, 220, 222, 224, 225, 227, 229,
    230, 232, 233, 235, 237, 238, 240, 241, 242, 243, 244, 246, 246, 248, 249, 250, 251, 252, 253, 254};
static const uint8_t EXPS[33] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 14, 16, 19, 23, 27, 33, 39, 47, 56, 66, 80, 94, 110, 126, 142,
    158, 174, 190, 206, 222, 238, 250};
static const float PMS_T[8] = {0.0f, 0.0264f, 0.0534f, 0.0889f, 0.1612f, 0.2769f, 0.4967f, 1.0f};
static const float AMS_T[4] = {0.0f, 66.0f, 109.0f, 255.0f};
typedef struct {
    uint32_t ph[6], inc[6], lfo;
    float u[6], g[6], tg[6], tgt[6][4], fb0, fb1, fbk, ramp, rampk;
    uint8_t qr[6][4], rq[6], st[6], up[6], fixed[6], mute[6];
    const uint8_t *alg;
} fmv_t;
static fmv_t fv[NFV] POOL;

static int outlvl(int l) { return l >= 20 ? 28 + l : LVL[l < 0 ? 0 : l]; }
static int scurve(int group, int depth, int curve)
{
    int s = curve == 0 || curve == 3 ? (group * depth * 329) >> 12 : (EXPS[group > 32 ? 32 : group] * depth * 329) >> 15;
    return curve < 2 ? -s : s;
}
static void eg_set(fmv_t *q, int k, int st)
{
    q->st[k] = (uint8_t)st;
    if (st < 3 || st == 4) {
        int s = st == 4 ? 3 : st;
        q->tg[k] = q->tgt[k][s];
        q->rq[k] = q->qr[k][s];
        q->up[k] = q->tg[k] > q->u[k];
    }
}
static void eg_run(fmv_t *q, int k, int n)   /* as taxas do DX7: sobe em curva, desce reto em dB */
{
    while (n > 0 && q->st[k] != 3 && q->st[k] != 5) {
        int c = n > 8 ? 8 : n, r = q->rq[k];
        float inc = (float)((4 + (r & 3)) << (2 + (r >> 2))) * (1.0f / 65536.0f) * (float)c, u = q->u[k];
        n -= c;
        if (q->up[k]) {
            if (u < 1716.0f)
                u = 1716.0f;
            u += (float)(17 - (int)(u * (1.0f / 256.0f))) * inc;
            if (u >= q->tg[k]) {
                q->u[k] = q->tg[k];
                eg_set(q, k, q->st[k] + 1);
                continue;
            }
        } else {
            u -= inc;
            if (u <= q->tg[k]) {
                q->u[k] = q->tg[k];
                eg_set(q, k, q->st[k] + 1);
                continue;
            }
        }
        q->u[k] = u;
    }
}
static void fm_start(voice_t *v)
{
    const uint8_t *P = (const uint8_t *)v->prm;
    fmv_t *q = &fv[v->slot];
    int note = (int)v->note + (int)P[144] - 24, vel = (int)(v->vel * 127.0f + 0.5f), k, s, x, lfs = P[137];
    float f = hz((float)note), lf;
    x = note / 3 - 7;
    x = x < 0 ? 0 : x > 31 ? 31 : x;
    for (k = 0; k < 6; k++) {
        const uint8_t *o = P + 21 * k;
        int off = note - (int)o[8] - 17, ol, t, qd = (o[13] * x) >> 3;
        float fr;
        ol = outlvl(o[16] > 99 ? 99 : o[16]) + (off >= 0 ? scurve((off + 1) / 3, o[10], o[12] & 3) : scurve(-(off - 1) / 3, o[9], o[11] & 3));
        ol = ol > 127 ? 127 : ol < 0 ? 0 : ol;
        t = (o[15] & 7) * ((int)VELD[(vel > 127 ? 127 : vel) >> 1] - 239) + 7;
        ol = ol * 32 + (t >= 0 ? t >> 3 : -((7 - t) >> 3)) * 16;
        for (s = 0; s < 4; s++) {
            int r = ((o[s] > 99 ? 99 : o[s]) * 41 >> 6) + qd, lv = (outlvl(o[4 + s] > 99 ? 99 : o[4 + s]) >> 1) * 64 + ol - 4256;
            q->qr[k][s] = (uint8_t)(r > 63 ? 63 : r);
            q->tgt[k][s] = (float)(lv < 16 ? 16 : lv);
        }
        q->u[k] = q->tgt[k][3];
        q->g[k] = 0.0f;
        eg_set(q, k, 0);
        q->fixed[k] = o[17] & 1;
        if (q->fixed[k])
            fr = fm_exp2f(3.3219281f * ((float)(o[18] & 3) + (float)o[19] * 0.01f));
        else
            fr = f * (o[18] ? (float)(o[18] & 31) : 0.5f) * (1.0f + (float)o[19] * 0.01f) * fm_exp2f((float)((int)o[20] - 7) * (0.45f / 1200.0f));
        q->mute[k] = fr > 19500.0f;
        q->inc[k] = inc_of(fr);
        q->ph[k] = 0;
    }
    q->alg = ALG[P[134] & 31];
    q->fbk = (P[135] & 7) ? 0.5f * fm_exp2f((float)(P[135] & 7) - 7.0f) : 0.0f;
    q->fb0 = q->fb1 = 0.0f;
    lf = lfs <= 50 ? 0.062f + (float)lfs * 0.17f : 8.6f * fm_expf((float)(lfs - 50) * 0.0355f);
    q->lfo = 0;
    v->inc[0] = inc_of(lf);
    q->ramp = P[138] ? 0.0f : 1.0f;          /* atraso do LFO */
    q->rampk = (float)N / FS / (0.05f + (float)P[138] * (float)P[138] * 0.0004f);
}
static inline uint32_t cyc(float m) { return (uint32_t)((int32_t)(m * 268435456.0f)) << 4; }
static void fm_voice(voice_t *v, float *l, float *r)
{
    const uint8_t *P = (const uint8_t *)v->prm;
    fmv_t *q = &fv[v->slot];
    float b1[N], b2[N], out[N], g1[6], gs[6], lv, pm, am, tn = (tone_[v->ts] - 0.5f) * 800.0f, top = 0.0f, sg = v->sg;
    float *bus[3];
    uint32_t inc[6];
    int ncar = 0;
    uint8_t has[3] = {1, 0, 0};
    int i, k, j, live = 0;
    bus[0] = out, bus[1] = b1, bus[2] = b2;
    q->lfo += v->inc[0] * N;
    q->ramp = q->ramp + q->rampk > 1.0f ? 1.0f : q->ramp + q->rampk;
    switch (P[142]) {
    case 1: lv = 1.0f - (float)(q->lfo >> 8) * (2.0f / 16777216.0f); break;
    case 2: lv = (float)(q->lfo >> 8) * (2.0f / 16777216.0f) - 1.0f; break;
    case 3: lv = q->lfo < 0x80000000u ? 1.0f : -1.0f; break;
    case 4: lv = tsin(q->lfo); break;
    default: lv = fm_fabsf((float)(int32_t)q->lfo * (1.0f / 1073741824.0f)) - 1.0f; break;
    }
    pm = bend_r * fm_exp2f(lv * PMS_T[P[143] & 7] * ((float)P[139] * (1.0f / 99.0f) * q->ramp + mod_));
    am = (1.0f - lv) * 0.5f * (float)P[140] * (1.0f / 99.0f) * q->ramp;
    for (i = 0; i < N; i++)
        out[i] = 0.0f;
    for (k = 0; k < 6; k++) {
        float u, a;
        int car = !(q->alg[k] & 3);
        eg_run(q, k, N);
        u = q->u[k] - am * AMS_T[P[21 * k + 14] & 3] + (car ? 0.0f : tn);
        a = u <= 17.0f || q->mute[k] ? 0.0f : fm_exp2f((fm_minf(u, 4100.0f) - 3840.0f) * (1.0f / 256.0f));
        if (car) {
            ncar++;
            top = a > top ? a : top;
            live |= q->st[k] < 3 || (q->st[k] == 3 && q->u[k] > 400.0f) || q->st[k] == 4;
        } else {
            a *= 2.0f;                       /* modulador: em ciclos de fase (nivel 99 = 2 ciclos) */
        }
        g1[k] = a;
        gs[k] = (a - q->g[k]) * (1.0f / N);
        inc[k] = q->fixed[k] ? q->inc[k] : (uint32_t)((float)q->inc[k] * pm);
    }
    for (k = 0; k < 6; k++) {
        uint8_t f = q->alg[k];
        if (f & 0x40) {                      /* um laco de realimentacao: de k ate o operador que devolve */
            float fb0 = q->fb0, fb1 = q->fb1, g[3], s[3], fk = q->fbk, *d, cs;
            uint32_t ph[3], ic[3];
            int n, m, add;
            for (j = k; !(q->alg[j] & 0x80) && j < 5; j++)
                ;
            n = j - k + 1;
            n = n > 3 ? 3 : n;
            for (m = 0; m < n; m++) {
                g[m] = q->g[k + m], s[m] = gs[k + m], ph[m] = q->ph[k + m], ic[m] = inc[k + m];
                if (m < n - 1 && (q->alg[k + m] & 3) == 0)
                    g[m] *= 2.0f, s[m] *= 2.0f;      /* no meio do laco e sempre modulador */
            }
            f = q->alg[k + n - 1];
            d = bus[f & 3];
            add = (f & 4) && has[f & 3];
            cs = (f & 3) ? 1.0f : 2.0f;      /* a realimentacao usa a saida em ciclos */
            for (i = 0; i < N; i++) {
                float xm = (fb0 + fb1) * fk, y = 0.0f;
                for (m = 0; m < n; m++) {
                    y = tsin(ph[m] + cyc(xm)) * g[m];
                    xm = y;
                    g[m] += s[m];
                    ph[m] += ic[m];
                }
                fb0 = fb1;
                fb1 = y * cs;
                d[i] = add ? d[i] + y : y;
            }
            has[f & 3] = 1;
            for (m = 0; m < n; m++)
                q->ph[k + m] = ph[m];
            q->fb0 = fm_flush(fb0), q->fb1 = fm_flush(fb1);
            k += n - 1;
        } else {
            float g = q->g[k], s = gs[k], *d = bus[f & 3];
            const float *in = (f & 0x10) && has[1] ? b1 : (f & 0x20) && has[2] ? b2 : 0;
            uint32_t ph = q->ph[k], ic = inc[k];
            if ((f & 4) && has[f & 3]) {
                if (in)
                    for (i = 0; i < N; i++, g += s, ph += ic)
                        d[i] += tsin(ph + cyc(in[i])) * g;
                else
                    for (i = 0; i < N; i++, g += s, ph += ic)
                        d[i] += tsin(ph) * g;
            } else if (in) {
                for (i = 0; i < N; i++, g += s, ph += ic)
                    d[i] = tsin(ph + cyc(in[i])) * g;
            } else {
                for (i = 0; i < N; i++, g += s, ph += ic)
                    d[i] = tsin(ph) * g;
            }
            has[f & 3] = 1;
            q->ph[k] = ph;
        }
    }
    for (k = 0; k < 6; k++)
        q->g[k] = g1[k];
    {
        static const float CN[7] = {1.0f, 1.6f, 1.22f, 1.0f, 0.87f, 0.77f, 0.71f};   /* mais portadoras, menos cada uma */
        float e0 = v->env, e1 = e0;
        sg *= CN[ncar];
        for (i = 0; i < N; i++) {
            float y = out[i] * sg;
            l[i] += y;
            r[i] += y;
        }
        (void)e1;
    }
    v->lev = top;
    if (!live || (v->rel && top < 2e-4f))
        v->on = 0;
}
static void fm_release(voice_t *v)
{
    int k;
    for (k = 0; k < 6; k++)
        if (fv[v->slot].st[k] != 5)
            eg_set(&fv[v->slot], k, 4);
}

/* ------------------------------------------------------------------ amostras */
typedef struct {
    const uint8_t *d;
    uint32_t len, loop, pos, hold;
    int pred, idx, lpred, lidx, saved, done, fmt;
    float vdep, fc, fenv, fa, fd, fs, fk, me, ic1, ic2;
    uint32_t vinc, vdel, vph;
    int mst;
    float sm, s0, s1, s2, ph, inc, a, ak, dk, g, lp, k0, damp, dcy, flo;
} sv_t;
static sv_t sv[NSV];
static float samp_next(sv_t *q)
{
    uint32_t i = q->pos;
    if (i >= q->len) {
        if (q->loop >= q->len || (!q->saved && !q->fmt)) {
            q->done = 1;
            return 0.0f;
        }
        i = q->loop;
        q->pred = q->lpred, q->idx = q->lidx;
    }
    if (q->fmt == 1) {                       /* 16 bits */
        q->pos = i + 1u;
        return (float)(int16_t)(q->d[i * 2u] | q->d[i * 2u + 1u] << 8) * (1.0f / 32768.0f);
    }
    if (q->fmt == 2) {                       /* 8 bits com escala por bloco de 32 */
        const uint8_t *b = q->d + (i >> 5) * 33u;
        q->pos = i + 1u;
        return (float)((int)(int8_t)b[1u + (i & 31u)] << b[0]) * (1.0f / 32768.0f);
    }
    if (i == q->loop && !q->saved)
        q->lpred = q->pred, q->lidx = q->idx, q->saved = 1;
    q->pos = i + 1u;
    return (float)adpcm(&q->pred, &q->idx, q->d[i >> 1] >> ((i & 1u) * 4u) & 15) * (1.0f / 32768.0f);
}
/* abre uma camada: zp aponta a zona (32 bytes, ou 48 com vibrato e filtro: palco.h) */
static void samp_open(voice_t *v, sv_t *q, const pkb_samp *S, const uint8_t *zp, int zs)
{
    const pkb_szone *z = (const pkb_szone *)zp;
    float vs = fm_clampf(S->velsens, 0.0f, 1.0f);
    q->d = (const uint8_t *)S + z->off;
    q->len = z->len;
    q->loop = z->loop;
    q->pos = 0;
    q->pred = q->idx = q->saved = q->done = 0;
    q->inc = z->rate * fm_exp2f((float)((int)v->note - (int)z->root) * (1.0f / 12.0f)) / FS;
    q->ph = 0.0f;
    q->fmt = z->fmt;
    q->sm = 0.0f;
    q->s0 = samp_next(q);
    q->s1 = samp_next(q);
    q->s2 = samp_next(q);
    q->a = 0.0f;
    q->ak = 1.0f / (fm_maxf(S->attack, 0.001f) * FS);
    q->hold = (uint32_t)(z->hold * FS / N);
    q->dk = fm_expf(-z->decay * (float)N / FS);
    q->dcy = 1.0f;
    q->flo = fm_clampf(S->floor, 0.0f, 1.0f);
    q->g = z->gain * (1.0f - vs + vs * v->vel * v->vel) * v->sg;
    q->k0 = 1.0f - vs * 0.55f * (1.0f - v->vel);
    q->damp = S->damp;
    q->lp = 0.0f;
    q->vdep = 0.0f, q->vinc = 0u, q->vdel = 0u, q->vph = 0u;
    q->fc = 0.0f, q->ic1 = q->ic2 = 0.0f;
    if (zs >= 48) {
        const uint8_t *x = zp + 32;
        q->vdep = (float)x[1];
        q->vinc = inc_of((float)x[2] * 0.1f) * N;
        q->vdel = (uint32_t)((float)x[3] * 0.02f * FS / N);
        q->fc = (float)(x[4] | x[5] << 8);
        q->fenv = (float)(int16_t)(x[6] | x[7] << 8);
        q->fa = (float)N / FS / fm_maxf(fm_exp2f(((float)x[8] * 100.0f - 12000.0f) * (1.0f / 1200.0f)), 0.002f);
        q->fd = (float)N / FS / fm_maxf(fm_exp2f(((float)x[9] * 100.0f - 12000.0f) * (1.0f / 1200.0f)), 0.002f);
        q->fs = (float)x[10] * 0.01f;
        q->fk = fm_maxf(0.3f, 1.414f * fm_exp2f(-(float)x[11] * 0.166f));
        q->me = 0.0f, q->mst = 0;
    }
}
static void samp_start(voice_t *v)
{
    const pkb_samp *S = (const pkb_samp *)v->prm;
    const uint8_t *z0 = (const uint8_t *)(S + 1);
    int zs = S->rsv[0] >= 48u ? (int)S->rsv[0] : 32, k, n = (int)S->nzone, a = -1, b = -1;
    if (zs == 32) {                          /* formato antigo: a primeira zona que alcanca a nota */
        for (a = 0; a + 1 < n && v->note > z0[a * 32 + 1]; a++)
            ;
    } else {                                 /* com faixa de teclas: ate duas camadas na mesma nota */
        int best = 0, bd = 999;
        for (k = 0; k < n; k++) {
            const uint8_t *z = z0 + k * zs;
            int d = v->note < z[32] ? z[32] - v->note : v->note > z[1] ? v->note - z[1] : 0;
            if (!d) {
                if (a < 0) a = k;
                else if (b < 0) b = k;
            }
            if (d < bd)
                bd = d, best = k;
        }
        if (a < 0)
            a = best;
    }
    samp_open(v, &sv[v->slot], S, z0 + a * zs, zs);
    v->p[0] = 0xFFu;                         /* a segunda camada, se houver vaga */
    if (b >= 0) {
        for (k = 0; k < NSV && sv_used[k]; k++)
            ;
        if (k < NSV) {
            sv_used[k] = 1;
            v->p[0] = (uint32_t)k;
            samp_open(v, &sv[k], S, z0 + b * zs, zs);
        }
    }
    v->d[0] = fm_expf(-(float)N / FS / fm_maxf(S->release, 0.01f));
}
static void samp_layer(voice_t *v, sv_t *q, float *l, float *r, float env0, float env1)
{
    float e0 = env0 * q->dcy, e1, k, inc = q->inc * bend_r, a = q->a, ak = q->ak, lp = q->lp, ph = q->ph, st, e;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, ic1 = q->ic1, ic2 = q->ic2;
    int i, flt = 0;
    if (q->hold)
        q->hold--;
    else if (q->dcy > q->flo)
        q->dcy = fm_maxf(q->flo, q->dcy * q->dk);
    e1 = env1 * q->dcy;
    if (q->vdep > 0.0f || mod_ > 0.001f) {   /* vibrato: o do timbre (depois do atraso) mais a roda de modulacao */
        float dep = mod_ * 50.0f;
        if (q->vdel)
            q->vdel--;
        else
            dep += q->vdep;
        inc *= fm_exp2f(dep * tsin(q->vph) * (1.0f / 1200.0f));
        q->vph += q->vinc ? q->vinc : inc_of(5.5f) * N;
    }
    if (q->fc > 0.0f) {                      /* o filtro do timbre: abre com o seu envelope e com a forca do toque */
        float c, f, x, g;
        if (!q->mst) {
            q->me += q->fa;
            if (q->me >= 1.0f)
                q->me = 1.0f, q->mst = 1;
        } else if (q->me > q->fs) {
            q->me = fm_maxf(q->fs, q->me - q->fd);
        }
        c = q->fc + q->fenv * q->me - 2400.0f * (1.0f - v->vel) + (tone_[v->ts] - 0.5f) * 2400.0f;
        f = 8.176f * fm_exp2f(c * (1.0f / 1200.0f));
        if (f < 15000.0f) {
            f = fm_maxf(f, 60.0f);
            x = 3.14159265f * f / FS;
            g = x * (1.0f + x * x * (0.333333f + x * x * 0.133333f));
            a1 = 1.0f / (1.0f + g * (g + q->fk));
            a2 = g * a1;
            a3 = g * a2;
            flt = 1;
        }
    }
    k = fm_clampf((0.25f + 1.5f * tone_[v->ts]) * q->k0 * (1.0f - q->damp * (1.0f - q->dcy)), 0.03f, 1.0f);
    if (q->fc > 0.0f)
        k = 1.0f;                            /* (o brilho ja age no filtro do timbre) */
    e = e0 * q->g;
    st = (e1 - e0) * q->g * (1.0f / N);
    for (i = 0; i < N; i++) {
        float c1 = 0.5f * (q->s1 - q->sm), c2 = q->sm - 2.5f * q->s0 + 2.0f * q->s1 - 0.5f * q->s2;
        float c3 = 0.5f * (q->s2 - q->sm) + 1.5f * (q->s0 - q->s1);
        float y = ((c3 * ph + c2) * ph + c1) * ph + q->s0;       /* leitura cubica (Hermite): sem a aspereza da reta */
        ph += inc;
        while (ph >= 1.0f) {
            ph -= 1.0f;
            q->sm = q->s0;
            q->s0 = q->s1;
            q->s1 = q->s2;
            q->s2 = samp_next(q);
        }
        if (flt) {
            float v3 = y - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            y = v2;
        }
        lp += (y - lp) * k;
        a = a + ak > 1.0f ? 1.0f : a + ak;
        y = lp * e * a;
        e += st;
        l[i] += y;
        r[i] += y;
    }
    q->a = a;
    q->lp = fm_flush(lp);
    q->ic1 = fm_flush(ic1), q->ic2 = fm_flush(ic2);
    q->ph = ph;
}
static void samp_voice(voice_t *v, float *l, float *r)
{
    sv_t *q = &sv[v->slot], *q2 = v->p[0] < NSV ? &sv[v->p[0]] : 0;
    float env0 = v->env;
    if (v->rel)
        v->env *= v->d[0];
    samp_layer(v, q, l, r, env0, v->env);
    if (q2)
        samp_layer(v, q2, l, r, env0, v->env);
    v->lev = v->env * fm_maxf(q->dcy, q2 ? q2->dcy : 0.0f);
    if ((q->done && (!q2 || q2->done)) || v->lev < 2e-4f)
        v->on = 0;
}

/* ------------------------------------------------------------------ Rhodes */
/* O piano eletrico do Frodhes (GPL-3.0): gpl/frodhes.c. Um motor so, com as suas vozes, como o orgao */
#ifndef PK_NO_RHODES
#include "gpl/frodhes.c"
#else                                        /* firmware sem o Rhodes (143 KB a menos): o timbre fica mudo */
static int fd_tone = -1;
static void fd_set(const pkb_rhodes *R, float tone) { (void)R; (void)tone; }
static void fd_key(int note, int vel, int on) { (void)note; (void)vel; (void)on; }
static int fd_render(float *l, float *r, int n, float gain) { (void)l; (void)r; (void)n; (void)gain; return 0; }
#endif
static struct { uint8_t cnt[128]; const pkb_rhodes *prm; int part, ts, live; } re;
static void rhodes_set(const pkb_rhodes *R, int part, int ts)
{
    re.prm = R;
    re.part = part;
    re.ts = ts;
    fd_set(R, tone_[ts]);
}
static void rhodes_on(int note, int vel)
{
    if (!re.prm)
        return;
    re.cnt[note] = 1;
    re.live = 1;
    fd_key(note, (int)(127.0f * fm_exp2f(0.6f * fm_log2f((float)(vel < 1 ? 1 : vel) * (1.0f / 127.0f))) + 0.5f), 1);   /* toque mais facil: o motor tem 20 dB do fraco ao forte */
}
static void rhodes_off(int note)
{
    if (!re.cnt[note])
        return;
    re.cnt[note] = 0;
    fd_key(note, 0, 0);
}
static void rhodes_all_off(void)
{
    int n;
    for (n = 0; n < 128; n++)
        if (re.cnt[n])
            rhodes_off(n);
}

/* ------------------------------------------------------------------ strings */
static void st_start(voice_t *v)
{
    const pkb_strings *S = (const pkb_strings *)v->prm;
    int i;
    for (i = 0; i < 6; i++) {
        v->fp[i] = 0.4999f + 0.4999f * noise();
        v->p[i] = (uint32_t)i * 715827882u + v->age * 7919u;
    }
    v->env = 0.0f;
    for (i = 0; i < 4; i++)
        v->z[i] = 0.0f;
    v->x[0] = S->attack, v->x[1] = S->release, v->x[2] = S->detune, v->x[3] = S->cutoff;
    v->c = (0.55f + 0.45f * v->vel) * v->sg;
}
static inline float saw(float *p, float dt, float idt)
{
    float t = *p, y = 2.0f * t - 1.0f;
    if (t < dt) {
        float q = t * idt;
        y -= q + q - q * q - 1.0f;
    } else if (t > 1.0f - dt) {
        float q = (t - 1.0f) * idt;
        y -= q * q + q + q + 1.0f;
    }
    t += dt;
    *p = t >= 1.0f ? t - 1.0f : t;
    return y;
}
static void st_voice(voice_t *v, float *l, float *r)
{
    static const float DET[5] = {-0.0036f, -0.0015f, 0.0003f, 0.0019f, 0.0035f}, LFO[5] = {5.3f, 4.6f, 5.9f, 4.9f, 5.6f};
    float env = v->env, tgt = v->rel ? 0.0f : 1.0f, k = v->rel ? 0.00011f * v->x[1] : (0.00022f + 0.00035f * v->vel) * v->x[0];
    float f = v->f * bend_r / FS, idt[5], fc, g, q = 1.25f, z0 = v->z[0], z1 = v->z[1], z2 = v->z[2], z3 = v->z[3];
    int i, o;
    for (o = 0; o < 5; o++) {
        v->p[o] += inc_of(LFO[o]) * N;
        v->dt[o] = f * (1.0f + DET[o] * v->x[2] + (0.0016f + 0.003f * mod_) * qsin(v->p[o]));
        idt[o] = 1.0f / v->dt[o];
    }
    fc = (650.0f + 1500.0f * v->vel + v->f * 1.6f) * fm_exp2f((tone_[v->ts] - 0.5f) * 3.2f + v->x[3] + 2.5f * mod_) * (0.55f + 0.45f * env);   /* a roda de modulacao abre o filtro */
    g = fm_tanf(FM_PI * fm_minf(fc, 11000.0f) / FS);
    {
        float a1 = 1.0f / (1.0f + g * (g + q)), a2 = g * a1, a3 = g * a2;
        for (i = 0; i < N; i++) {
            float a = saw(&v->fp[0], v->dt[0], idt[0]), b = saw(&v->fp[1], v->dt[1], idt[1]), c = saw(&v->fp[2], v->dt[2], idt[2]);
            float d = saw(&v->fp[3], v->dt[3], idt[3]), e = saw(&v->fp[4], v->dt[4], idt[4]), xl, xr, t, y, gg;
            xl = a + 0.45f * d + 0.7f * c;
            xr = e + 0.45f * b + 0.7f * c;
            t = xl - z1;
            y = a1 * z0 + a2 * t;
            xl = z1 + a2 * z0 + a3 * t;
            z0 = 2.0f * y - z0;
            z1 = 2.0f * xl - z1;
            t = xr - z3;
            y = a1 * z2 + a2 * t;
            xr = z3 + a2 * z2 + a3 * t;
            z2 = 2.0f * y - z2;
            z3 = 2.0f * xr - z3;
            env += (tgt - env) * k;
            gg = env * v->c * 0.30f;
            l[i] += xl * gg;
            r[i] += xr * gg;
        }
    }
    v->z[0] = z0;
    v->z[1] = z1;
    v->z[2] = z2;
    v->z[3] = z3;
    v->env = env;
    v->lev = env;
    if (v->rel && env < 4e-4f)
        v->on = 0;
}

/* ------------------------------------------------------------------ sintetizador */
/* O sintetizador do FMini-1 (GPL-3.0): gpl/fmini.c */
#include "gpl/fmini.c"
static fy_voice fyv[NV];
static uint32_t sy_blk = 0xFFFFFFFFu;
static void sy_start(voice_t *v)
{
    fy_voice *q = &fyv[v - v_];
    int i;
    for (i = 0; i < 8; i++)
        q->s[i] = 0;
    q->env = q->env_out = q->stage = 0;
    fy_note_on(q, (const uint8_t *)v->prm, v->note, 0);
}
static void sy_legato(voice_t *v, int note)
{
    v->note = (uint8_t)note;
    fy_note_on(&fyv[v - v_], (const uint8_t *)v->prm, note, 1);
}
static void sy_voice(voice_t *v, float *l, float *r)
{
    const uint8_t *P = (const uint8_t *)v->prm;
    fy_voice *q = &fyv[v - v_];
    float t[N];
    int i, on;
    if (sy_blk != clock_) {                  /* o ruido e o LFO sao um so por bloco */
        sy_blk = clock_;
        fy_block(P);
        fy_lfo_ph += (uint32_t)(0.05f * fm_exp2f(9.6438562f * (float)(P[45] & 127) * (1.0f / 127.0f)) * ((float)N / FS * 4294967296.0f));
    }
    if (v->rel) {
        q->gate = 0;
        if (q->stage && q->stage != 3)
            q->stage = 3;
    }
    for (i = 0; i < N; i++)
        t[i] = 0.0f;
    on = fy_render(q, P, t, v->sg, (int)((tone_[v->ts] - 0.5f) * 64.0f), (int32_t)(fm_log2f(bend_r) * 192.0f),
                   (int32_t)(mod_ * 127.0f), v->vel, fm_exp2f);
    for (i = 0; i < N; i++) {
        l[i] += t[i];
        r[i] += t[i];
    }
    v->lev = (float)q->env * (1.0f / 16777216.0f);
    if (!on)
        v->on = 0;
}

/* ------------------------------------------------------------------ vozes */
static void vfree(voice_t *v)
{
    if (v->type == T_PIANO) pv_used[v->slot] = 0;
    else if (v->type == T_FM) fv_used[v->slot] = 0;
    else if (v->type == T_SAMPLE) {
        sv_used[v->slot] = 0;
        if (v->p[0] < NSV)
            sv_used[v->p[0]] = 0;
    }
}
static void kill(voice_t *v)
{
    if (v->on)
        vfree(v);
    v->on = 0;
}
static void vrel(voice_t *v)
{
    if (!v->rel && v->type == T_FM)
        fm_release(v);
    v->rel = 1;
}
#define DIE 12                               /* blocos do fade de quem cede o lugar: 9 ms */
static float score(const voice_t *v) { return v->lev + (v->rel ? 0.0f : 10.0f) - (float)(clock_ - v->age) * 1e-6f - (v->die ? 100.0f : 0.0f); }
static voice_t *steal_(int type, int live)   /* a mais fraca ja solta primeiro; depois a mais antiga. live: so as que nao estao saindo */
{
    voice_t *b = 0;
    int i;
    for (i = 0; i < NV; i++)
        if (v_[i].on && (type < 0 || v_[i].type == type) && !(live && v_[i].die) && (!b || score(&v_[i]) < score(b)))
            b = &v_[i];
    return b;
}
static voice_t *steal(int type) { return steal_(type, 0); }   /* para tirar na hora: quem ja esta saindo vai primeiro */
static void choke(voice_t *v) { kill(v); }   /* cede o lugar na hora (o fade de saida foi reprovado no teclado, 18/12) */
static int take(uint8_t *used, int n)
{
    int i;
    for (i = 0; i < n - 1 && used[i]; i++)
        ;
    used[i] = 1;
    return i;
}
static int8_t ksem[2][128];                  /* a oitava (em semitons) com que cada tecla foi tocada em cada parte: trocar a
                                              * oitava nao corta nada, e a tecla solta a nota que ela mesma ligou */
static void start(int part, int note, int vel)
{
    const pkb_slot *S = pk_slot(part_[part].slot);
    int type, i, n = 0, pn = note + part_[part].semis, cap;
    voice_t *v = 0;
    ksem[part][note & 127] = (int8_t)part_[part].semis;
    if (!S || pn < 12 || pn > 120)
        return;
    type = S->type;
    if (type == T_ORGAN) {
        if (og.part == part)
            organ_on(pn);
        return;
    }
    if (type == T_RHODES) {
        if (re.part == part)
            rhodes_on(pn, vel);
        return;
    }
    if (type == T_SYNTH && ((const uint8_t *)bank + S->off)[44]) {
        for (i = 0; i < NV; i++)
            if (v_[i].on && v_[i].type == T_SYNTH && v_[i].part == part) {
                if (v_[i].rel) {
                    kill(&v_[i]);
                } else {                     /* ligado: a nota muda sem novo ataque */
                    v_[i].key = (uint8_t)note;
                    sy_legato(&v_[i], pn);
                    return;
                }
            }
    }
    for (i = 0; i < NV; i++)
        if (v_[i].on && v_[i].type == type && !v_[i].die) {
            n++;
            if (v_[i].part == part && v_[i].note == pn)
                vrel(&v_[i]);
        }
    cap = CAP[type] - cap_drop;
    if (pk_slot(part_[0].slot) && pk_slot(part_[1].slot)) {   /* com layer cada tecla soa duas vezes: menos notas por timbre */
        cap = cap * 5 / 8;
        if (type != T_ORGAN && (type_of(0) == T_ORGAN || type_of(1) == T_ORGAN))   /* o orgao com Leslie ja leva metade do processador */
            cap = cap * 3 / 4;
        if (cap < 4)
            cap = 4;
    }
    while (n-- >= cap && (v = steal_(type, 1)) != 0)
        choke(v);
    if (load_ > 80 && (v = steal_(-1, 1)) != 0 && v->rel)   /* perto do limite: tira so um resto de nota ja solta, nunca uma nota segurada */
        choke(v);
    if (type == T_PIANO || type == T_FM)     /* a nota nova precisa de um lugar livre na hora: sai quem ja estava saindo */
        for (;;) {
            const uint8_t *u = type == T_PIANO ? pv_used : fv_used;
            int nu = type == T_PIANO ? NPV : NFV;
            for (i = 0; i < nu && u[i]; i++)
                ;
            if (i < nu || (v = steal(type)) == 0)
                break;
            kill(v);
        }
    if (type == T_SAMPLE)                    /* com camadas uma nota usa duas leituras: garante uma livre */
        for (;;) {
            for (i = 0; i < NSV && sv_used[i]; i++)
                ;
            if (i < NSV || (v = steal(T_SAMPLE)) == 0)
                break;
            kill(v);
        }
    for (v = 0, i = 0; i < NV && !v; i++)
        if (!v_[i].on)
            v = &v_[i];
    if (!v) {
        v = steal(-1);
        kill(v);
    }
    v->on = 1;
    v->part = (uint8_t)part;
    v->type = (uint8_t)type;
    v->ts = part_[part].slot;
    v->note = (uint8_t)pn;
    v->key = (uint8_t)note;
    v->rel = 0;
    v->die = 0;
    v->age = clock_;
    v->vel = (float)vel * (1.0f / 127.0f);
    v->env = 1.0f;
    v->lev = 1.0f;
    v->f = hz((float)pn);
    v->sg = SGT[type];
    v->prm = (const uint8_t *)bank + S->off;
    if (type == T_PIANO) {
        v->slot = (int8_t)take(pv_used, NPV);
        piano_start(v);
    } else if (type == T_FM) {
        v->slot = (int8_t)take(fv_used, NFV);
        fm_start(v);
    } else if (type == T_SAMPLE) {
        v->slot = (int8_t)take(sv_used, NSV);
        samp_start(v);
    } else if (type == T_SYNTH) {
        sy_start(v);
    } else {
        st_start(v);
    }
}
void pk_note_on(int note, int vel)
{
    int p;
    if (note < 0 || note > 127)
        return;
    heldk[note >> 5] |= 1u << (note & 31);
    for (p = 0; p < 2; p++)
        start(p, note, vel);
}
static void release(int p, int note)
{
    int i, pn = note + ksem[p][note & 127];
    if (pn >= 0 && pn < 128 && og.part == p)     /* tambem depois de trocar de timbre: a nota do orgao que ficou soando */
        organ_off(pn);
    if (type_of(p) == T_RHODES) {
        if (pn >= 0 && pn < 128 && re.part == p)
            rhodes_off(pn);
        return;
    }
    for (i = 0; i < NV; i++)
        if (v_[i].on && v_[i].part == p && v_[i].key == note) {
            if (v_[i].type == T_SYNTH && !v_[i].rel && ((const uint8_t *)v_[i].prm)[44]) {
                int k, o;                    /* mono: volta para a tecla mais aguda que continua apertada */
                for (k = 127; k >= 0; k--)
                    if ((heldk[k >> 5] >> (k & 31) & 1u) && k != note && (o = k + ksem[p][k]) >= 12 && o <= 120)
                        break;
                if (k >= 0) {
                    v_[i].key = (uint8_t)k;
                    sy_legato(&v_[i], k + ksem[p][k]);
                    continue;
                }
            }
            vrel(&v_[i]);
        }
}
void pk_note_off(int note)
{
    int p;
    if (note < 0 || note > 127)
        return;
    heldk[note >> 5] &= ~(1u << (note & 31));
    if (!sus)
        for (p = 0; p < 2; p++)
            release(p, note);
}
void pk_sustain(int on)
{
    int i, p;
    if (sus && !on)
        for (p = 0; p < 2; p++)
            for (i = 0; i < 128; i++)
                if (!(heldk[i >> 5] >> (i & 31) & 1u))
                    release(p, i);
    sus = on;
}
static void part_release(int p)              /* a troca de timbre deixa as notas antigas acabarem */
{
    int i;
    for (i = 0; i < NV; i++)
        if (v_[i].on && v_[i].part == p)
            vrel(&v_[i]);
    if (type_of(p) == T_ORGAN && og.part == p) {
        for (i = 0; i < 128; i++)
            og.cnt[i] = 0;
        organ_keys();
    }
    if (re.part == p)
        rhodes_all_off();
}
void pk_all_off(void)
{
    int i;
    for (i = 0; i < 4; i++)
        heldk[i] = 0;
    part_release(0);
    part_release(1);
}
void pk_part(int p, int slot)
{
    const pkb_slot *S;
    int i;
    /* troca sem corte: as notas apertadas (ou presas no pedal) seguem com o timbre antigo ate a tecla soltar;
     * as novas ja saem com o novo. So o piano eletrico, que e um motor unico, solta as suas. */
    if (re.part == p)
        rhodes_all_off();
    part_[p].slot = (uint8_t)slot;
    S = pk_slot(slot);
    if (S && S->type == T_ORGAN && og.part != p && !(type_of(!p) == T_ORGAN && og.part == !p)) {   /* o orgao muda de parte: solta as teclas da outra */
        for (i = 0; i < 128; i++)
            og.cnt[i] = 0;
        organ_keys();
    }
    if (S && S->type == T_ORGAN && !(type_of(!p) == T_ORGAN && og.part == !p))   /* um orgao so: o primeiro fica */
        organ_set((const pkb_organ *)((const uint8_t *)bank + S->off), p, slot);
    if (S && S->type == T_RHODES && !(type_of(!p) == T_RHODES && re.part == !p))
        rhodes_set((const pkb_rhodes *)((const uint8_t *)bank + S->off), p, slot);
}
void pk_part_oct(int p, int s) { part_[p].semis = s; }   /* vale para as proximas notas; as que soam continuam */
void pk_level(int p, float g) { part_[p].levt = g; }
void pk_tone(int s, float v) { if ((unsigned)s < NSLOT) tone_[s] = v; }
void pk_fx(int s, float v) { if ((unsigned)s < NSLOT) fxa[s] = v; }
void pk_release(float v) { prel = fm_exp2f((fm_clampf(v, 0.0f, 1.0f) - 0.25f) * 8.0f); }   /* piano: 0,25 = o natural; de 4x mais curto a 64x mais longo */
void pk_reverb2(int p, float v) { rvs[p & 1] = v * v; rev_amt = rvs[0] > rvs[1] ? rvs[0] : rvs[1]; }
void pk_reverb(float v) { pk_reverb2(0, v); pk_reverb2(1, v); }
void pk_leslie(int f) { og.fast = f; }
void pk_mod(float v) { mod_ = v; }
void pk_bend(float s)
{
    float r = s == 0.0f ? 1.0f : fm_exp2f(s * (1.0f / 12.0f)), c = r / bend_r;
    int i, k;
    if (r == bend_r)
        return;
    for (i = 0; i < NV; i++)                 /* piano: gira os polos; a = 2 r cos w */
        if (v_[i].on && v_[i].type == T_PIANO) {
            pv_t *q = &pv[v_[i].slot];
            q->inc *= c;
            for (k = 0; k < q->n; k++) {
                float rr = fm_sqrtf(q->m[k].b), x = fm_clampf(q->m[k].a / (2.0f * rr), -1.0f, 1.0f);
                float sn = fm_sqrtf(1.0f - x * x), y = sn < fm_fabsf(x) ? sn / fm_fabsf(x) : fm_fabsf(x) / sn, w, dw;
                w = y * (0.9998660f + y * y * (-0.3302995f + y * y * (0.1801410f + y * y * (-0.0851330f + y * y * 0.0208351f))));
                w = sn < fm_fabsf(x) ? w : 1.5707963f - w;
                w = x < 0.0f ? 3.1415927f - w : w;
                dw = w * (c - 1.0f);
                q->m[k].a = 2.0f * rr * (x * fm_cosf(dw) - sn * fm_sinf(dw));
            }
        }
    bend_r = r;
}
void pk_panic(void)
{
    int i;
    pk_all_off();
    for (i = 0; i < NV; i++)
        kill(&v_[i]);
}
void pk_load(int pct) { load_ = pct; }
void pk_shed(void)                           /* perto do limite: solta a nota mais fraca antes de travar */
{
    voice_t *v = steal_(-1, 1);
    if (v && v->rel)
        choke(v);
    if (cap_drop < 2)
        cap_drop++;
}
int pk_voices(void)
{
    int i, n = og.keys;
    for (i = 0; i < NV; i++)
        n += v_[i].on;
    return n;
}
float pk_meter(int p) { return part_[p].meter; }
/* O banco que o site cola logo depois da imagem do firmware (variantes -DPK_BANK_EXT): no primeiro multiplo de 16
 * depois do fim de .data na flash. 0: esta compilacao leva o banco dentro dela. */
const void *pk_bank_ext(void)
{
#if defined(PK_BANK_EXT) && !defined(PLAT_HOST)
    extern char _data_load[], _data_start[], _data_end[];
    return (const void *)(((uintptr_t)_data_load + (uintptr_t)(_data_end - _data_start) + 15u) & ~(uintptr_t)15u);
#else
    return 0;
#endif
}
int pk_bank(const void *b)
{
    const pkb_head *h = (const pkb_head *)b;
    int i;
    pk_panic();
    og.reg = 0;
    organ_keys();
    bank = 0;
    part_[0].slot = part_[1].slot = S_OFF;
    if (!h || h->magic != PKB_MAGIC || h->size < sizeof *h)
        return -1;
    for (i = 0; i < NSLOT; i++)
        if (h->slot[i].type < NTYPE && (h->slot[i].off > h->size || h->slot[i].len > h->size - h->slot[i].off))
            return -1;
    bank = h;
    return 0;
}

const uint8_t *pk_ctlmap(void)
{
    const uint8_t *m;
    if (!bank || !bank->ctl || bank->ctl > bank->size || bank->size - bank->ctl < PKC_SIZE)
        return 0;
    m = (const uint8_t *)bank + bank->ctl;
    return (m[0] | m[1] << 8 | m[2] << 16 | (uint32_t)m[3] << 24) == PKC_MAGIC ? m : 0;
}

/* ------------------------------------------------------------------ efeitos e saida */
#define LIM_T 0.80f
#define CHL 2048u
static float cho[2][CHL] POOL;
static uint32_t cho_w, cho_ph;
#define RVN 8
static const uint16_t RVL[RVN] = {1423, 1637, 1879, 2137, 2393, 2671, 2903, 3167};
static float rvb[RVN][3200] POOL;
static uint16_t rvp[RVN];
static float rvz[RVN], rvg[RVN], rin1, rin2;
static float hist[2][2][12];                 /* 22,05 -> 44,1 kHz */
static const float HB[6] = {0.6295f, -0.1928f, 0.0951f, -0.0482f, 0.0224f, -0.0086f};
static uint32_t trem;
void pk_revsize(float v)                     /* o tamanho da sala: 0 = 0,7 s, 0,5 = 2,3 s (o de sempre), 1 = 7,5 s */
{
    float t = 0.7f * fm_exp2f(fm_clampf(v, 0.0f, 1.0f) * 3.42f);
    int k;
    for (k = 0; k < RVN; k++)
        rvg[k] = fm_exp2f(-9.9657843f * (float)RVL[k] / (FS * t));
}
static float dcx[2], dcy[2], wid[2];
static int og_tail, cho_tail, ptail[2];

static void up2(const float *in, float *out, float *h)
{
    int i, k;
    float b[H + 12];
    for (k = 0; k < 12; k++)
        b[k] = h[k];
    for (i = 0; i < H; i++)
        b[i + 12] = in[i];
    for (i = 0; i < H; i++) {
        const float *c = b + i + 6;          /* o meio do filtro: entre c[-1] e c[0] */
        out[2 * i] += c[-1];
        out[2 * i + 1] += HB[0] * (c[0] + c[-1]) + HB[1] * (c[1] + c[-2]) + HB[2] * (c[2] + c[-3]) + HB[3] * (c[3] + c[-4]) +
                          HB[4] * (c[4] + c[-5]) + HB[5] * (c[5] + c[-6]);
    }
    for (k = 0; k < 12; k++)
        h[k] = b[H + k];
}

static float limit(float a)
{
    float y = fm_fabsf(a);
    if (y <= 0.86f)                          /* so uma rede de seguranca: o limitador ja segurou antes */
        return a;
    return (a > 0.0f ? 1.0f : -1.0f) * (0.86f + 0.12f * (y - 0.86f) / (0.12f + y - 0.86f));
}

#include "ambi.c"
static int am_tail;
void pk_render(float *ol, float *or_)
{
    static float bl[2][N], br[2][N], ql[2][H], qr[2][H], gl[N], gr[N], ca[N], cb[N];
    float rs[N];
    uint8_t act[2] = {0, 0}, pact[2] = {0, 0};
    int i, k, p, chin = 0, amin = 0;
    float am[N], amsh = 0.0f, amtone = 0.5f, tl[N], tr[N];
    for (i = 0; i < N; i++)
        ol[i] = or_[i] = rs[i] = ca[i] = cb[i] = 0.0f;
    for (p = 0; p < 2; p++) {
        part_[p].lev += (part_[p].levt - part_[p].lev) * 0.06f;
        part_[p].meter *= 0.985f;
    }
    for (k = 0; k < NV; k++) {
        voice_t *v = &v_[k];
        if (!v->on)
            continue;
        p = v->part;
        if (v->type == T_PIANO) {            /* o piano soma ja com o volume da parte, a 22,05 kHz */
            if (!pact[p]) {
                pact[p] = 1;
                for (i = 0; i < H; i++)
                    ql[p][i] = qr[p][i] = 0.0f;
            }
            wid[p] = fxa[v->ts];
        } else if (!act[p]) {
            act[p] = 1;
            for (i = 0; i < N; i++)
                bl[p][i] = br[p][i] = 0.0f;
        }
        {
            int pn_ = v->type == T_PIANO, len = pn_ ? H : N, dying = v->die;
            float *dl = pn_ ? ql[p] : bl[p], *dr = pn_ ? qr[p] : br[p];
            if (dying) {                     /* cedendo o lugar: toca a parte, descendo ate zero */
                for (i = 0; i < len; i++)
                    tl[i] = tr[i] = 0.0f;
                dl = tl, dr = tr;
            }
            if (pn_) piano_voice(v, dl, dr);
            else if (v->type == T_FM) fm_voice(v, dl, dr);
            else if (v->type == T_SAMPLE) samp_voice(v, dl, dr);
            else if (v->type == T_SYNTH) sy_voice(v, dl, dr);
            else st_voice(v, dl, dr);
            if (dying) {
                float g = (float)dying * (1.0f / DIE), st = -1.0f / (DIE * (float)len);
                float *ol_ = pn_ ? ql[p] : bl[p], *or2 = pn_ ? qr[p] : br[p];
                for (i = 0; i < len; i++) {
                    ol_[i] += tl[i] * g;
                    or2[i] += tr[i] * g;
                    g += st;
                }
                if (!--v->die)
                    v->on = 0;
            }
        }
        if (!v->on)
            vfree(v);
    }
    if (re.live) {                           /* o Rhodes entra no barramento da sua parte, antes do efeito */
        p = re.part;
        if (!act[p]) {
            act[p] = 1;
            for (i = 0; i < N; i++)
                bl[p][i] = br[p][i] = 0.0f;
        }
        if (fd_tone != (int)re.prm->tone + (int)((tone_[re.ts] - 0.5f) * 80.0f))
            fd_set(re.prm, tone_[re.ts]);
#ifndef PK_NO_RHODES
        rh_bend_t = (int32_t)((bend_r - 1.0f) * 1073741824.0f);
#endif
        re.live = fd_render(bl[p], br[p], N, SGT[T_RHODES] * 7.0f);
    }
    for (p = 0; p < 2; p++) {
        const pkb_slot *S = pk_slot(part_[p].slot);
        float g = part_[p].lev, sd = (S ? SEND[S->type] : 0.6f) * 0.5f, pk = 0.0f;
        int fx = S ? S->fx : FX_NONE, ts = part_[p].slot < NSLOT ? part_[p].slot : 0;
        if (pact[p])
            ptail[p] = 2;
        if (ptail[p]) {                      /* piano: abertura (0 mono, 0.5 como gravado, 1 dobrada) e 44,1 kHz */
            if (!pact[p])
                for (i = 0; i < H; i++)
                    ql[p][i] = qr[p][i] = 0.0f;
            ptail[p]--;
            for (i = 0; i < H; i++) {
                float m = 0.5f * (ql[p][i] + qr[p][i]), d = (ql[p][i] - qr[p][i]) * wid[p];
                ql[p][i] = m + d;
                qr[p][i] = m - d;
            }
            for (i = 0; i < N; i++)
                gl[i] = gr[i] = 0.0f;
            up2(ql[p], gl, hist[p][0]);
            up2(qr[p], gr, hist[p][1]);
            for (i = 0; i < N; i++) {
                float a = gl[i], b = gr[i];
                ol[i] += a;
                or_[i] += b;
                rs[i] += (a + b) * SEND[T_PIANO] * 0.5f * rvs[p];
                a = fm_fabsf(a);
                pk = a > pk ? a : pk;
            }
        }
        if (act[p]) {
            if (fx == FX_TREMOLO) {
                float dpt = fm_minf(1.0f, fxa[ts] + mod_) * 0.55f, m0, m1;
                uint32_t d = inc_of(4.9f) * N;
                m0 = qsin(trem) * dpt, m1 = qsin(trem + d) * dpt;
                trem += d;
                for (i = 0; i < N; i++) {
                    float m = m0 + (m1 - m0) * (float)i * (1.0f / N);
                    bl[p][i] *= 1.0f + m;
                    br[p][i] *= 1.0f - m;
                }
            }
            if (fx == FX_CHORUS) {
                float m = fxa[ts] * 0.9f * g;
                chin = 1;
                for (i = 0; i < N; i++)
                    ca[i] += bl[p][i] * m, cb[i] += br[p][i] * m;
            }
            if (fx == FX_AMBI || fx == FX_SHIMMER) {
                float m = fxa[ts] * g;
                if (!amin)
                    for (i = 0; i < N; i++)
                        am[i] = 0.0f;
                amin = 1;
                if (fx == FX_SHIMMER)
                    amsh = 0.60f;
                amtone = tone_[ts];
                for (i = 0; i < N; i++)
                    am[i] += (bl[p][i] + br[p][i]) * m;
            }
            for (i = 0; i < N; i++) {
                float a = bl[p][i] * g, b = br[p][i] * g;
                ol[i] += a;
                or_[i] += b;
                rs[i] += (a + b) * sd * rvs[p];
                a = fm_fabsf(a);
                pk = a > pk ? a : pk;
            }
        }
        if (pk > part_[p].meter)
            part_[p].meter = pk;
    }
    if (og.keys)
        og_tail = 1700;
    if (og_tail) {
        float g = part_[og.part].lev * SGT[T_ORGAN], pk = 0.0f;
        og_tail--;
        for (i = 0; i < N; i++)
            gl[i] = gr[i] = 0.0f;
        if (!organ_render(gl, gr))
            og_tail = 0;
        if (type_of(og.part) != T_ORGAN && !og.keys && og_tail < 400)
            g *= (float)og_tail * (1.0f / 400.0f);
        for (i = 0; i < N; i++) {
            float a = gl[i] * g, b = gr[i] * g;
            ol[i] += a;
            or_[i] += b;
            rs[i] += (a + b) * SEND[T_ORGAN] * 0.5f * rvs[og.part & 1];
            a = fm_fabsf(a);
            pk = a > pk ? a : pk;
        }
        if (type_of(og.part) == T_ORGAN && pk > part_[og.part].meter)
            part_[og.part].meter = pk;
    }
    /* coro: um so, cada parte manda a sua dose */
    if (chin)
        cho_tail = 80;
    if (cho_tail) {
        float t0, t1, t2, t3, w;
        uint32_t d = inc_of(0.62f) * N;
        cho_tail--;
        t0 = 520.0f + 150.0f * tsin(cho_ph), t1 = 520.0f + 150.0f * tsin(cho_ph + d);
        t2 = 520.0f + 150.0f * tsin(cho_ph + 0x60000000u), t3 = 520.0f + 150.0f * tsin(cho_ph + 0x60000000u + d);
        cho_ph += d;
        for (i = 0; i < N; i++) {
            float yl, yr, q, f;
            uint32_t n, j = cho_w;
            cho[0][j] = ca[i];
            cho[1][j] = cb[i];
            w = (float)i * (1.0f / N);
            q = t0 + (t1 - t0) * w;
            n = (uint32_t)q;
            f = q - (float)n;
            yl = cho[1][(j - n) & (CHL - 1u)];
            yl += (cho[1][(j - n - 1u) & (CHL - 1u)] - yl) * f;
            q = t2 + (t3 - t2) * w;
            n = (uint32_t)q;
            f = q - (float)n;
            yr = cho[0][(j - n) & (CHL - 1u)];
            yr += (cho[0][(j - n - 1u) & (CHL - 1u)] - yr) * f;
            cho_w = (j + 1u) & (CHL - 1u);
            ol[i] += yl;
            or_[i] += yr;
        }
    }
    if (amin)
        am_tail = 300;
    if (am_tail) {                           /* ambiencia: a cauda segue ate sumir */
        if (!amin)
            for (i = 0; i < N; i++)
                am[i] = 0.0f;
        if (am_render(am, ol, or_, N, 0.90f + 0.07f * am_shim, amin ? amsh : am_shim, 0.35f + 0.5f * amtone + 0.5f * am_shim, 1.1f + am_shim) > 2e-4f && am_tail < 300)
            am_tail = 300;
        am_tail--;
    }
    /* sala: rede de 8 atrasos */
    if (rev_amt > 0.0001f)
        for (i = 0; i < N; i++) {
            float x, sum = 0.0f, y[RVN];
            rin1 += (rs[i] - rin1) * 0.42f;  /* tira o brilho e o grave da entrada */
            rin2 += (rin1 - rin2) * 0.018f;
            x = (rin1 - rin2) * 0.35f;
            for (k = 0; k < RVN; k++) {
                rvz[k] += (rvb[k][rvp[k]] - rvz[k]) * 0.40f;
                y[k] = rvz[k] * rvg[k];
                sum += y[k];
            }
            sum *= 0.25f;
            for (k = 0; k < RVN; k++) {
                float in = y[k] - sum + ((k & 1) ? -x : x);
                rvb[k][rvp[k]] = fm_fabsf(in) < 1e-15f ? 0.0f : in;
                if (++rvp[k] >= RVL[k])
                    rvp[k] = 0;
            }
            ol[i] += (y[0] + y[2] - y[4] - y[6]) * 1.5f;
            or_[i] += (y[1] + y[3] - y[5] - y[7]) * 1.5f;
        }
    {   /* saida: tira o DC; o limitador olha um bloco a frente (0,7 ms) e so mexe no volume, sem dobrar a onda */
        static float dl[2][N], lg = 1.0f, need0 = 1.0f;
        static int lhold;
        float pk = 0.0f, need, g1, st, g;
        for (i = 0; i < N; i++) {
            float y = ol[i] - dcx[0] + 0.9985f * dcy[0], a;
            dcx[0] = ol[i];
            dcy[0] = fm_flush(y);
            ol[i] = y;
            a = fm_fabsf(y);
            pk = a > pk ? a : pk;
            y = or_[i] - dcx[1] + 0.9985f * dcy[1];
            dcx[1] = or_[i];
            dcy[1] = fm_flush(y);
            or_[i] = y;
            a = fm_fabsf(y);
            pk = a > pk ? a : pk;
        }
        need = pk > LIM_T ? LIM_T / pk : 1.0f;
        g1 = need < need0 ? need : need0;    /* o bloco que sai agora e o que acabou de chegar */
        if (g1 < lg) {
            lhold = 400;                     /* segura 0,3 s: as batidas de um acorde nao mexem no volume */
        } else if (lhold) {
            lhold--;
            g1 = lg;
        } else {
            g1 = lg + (g1 - lg) * 0.02f;
        }
        st = (g1 - lg) * (1.0f / N);
        g = lg;
        for (i = 0; i < N; i++) {
            float a = dl[0][i], b = dl[1][i];
            dl[0][i] = ol[i];
            dl[1][i] = or_[i];
            g += st;
            ol[i] = limit(a * g);
            or_[i] = limit(b * g);
        }
        lg = g1;
        need0 = need;
    }
    clock_++;
    if (cap_drop && !(clock_ & 8191u))       /* ~6 s sem aperto: devolve uma voz */
        cap_drop--;
}

void pk_init(void)
{
    uint32_t i, k;
    for (i = 0; i <= SINN; i++)
        sintab[i] = fm_sin_turns((float)(i & (SINN - 1u)) / (float)SINN);
    ov_init();
    am_init();
    fy_init(fm_sin_turns, fm_expf, fm_exp2f);
    for (k = 0; k < RVN; k++) {
        rvg[k] = fm_exp2f(-9.9657843f * (float)RVL[k] / (FS * 2.3f));   /* -60 dB em 2,3 s (pk_revsize muda) */
        for (i = 0; i < 3200u; i++)
            rvb[k][i] = 0.0f;
    }
    for (k = 0; k < 2u; k++) {
        part_[k].slot = S_OFF;
        part_[k].lev = part_[k].levt = 0.8f;
        wid[k] = 0.5f;
        for (i = 0; i < CHL; i++)
            cho[k][i] = 0.0f;
    }
    for (i = 0; i < NSLOT; i++)
        tone_[i] = 0.5f, fxa[i] = 0.5f;
    bend_r = 1.0f;
    pk_reverb(0.316f);
}
