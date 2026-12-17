/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 William (PALCO): esta cola.
 * O orgao e a caixa rotativa sao do OrganVave, Copyright (C) 2026 Guilherme Ruppert, GPL-3.0-only, por sua vez portados
 * do setBfree (GPL-2.0-or-later; Fredrik Kilander, Robin Gareus, Ken Restivo, Will Panther). Os arquivos eng_*.c/h desta
 * pasta sao copias sem alteracao; eng_organ_core.c sao as primeiras 576 linhas de eng_organ.c (o gerador de som). */
/* Aqui: o que o PALCO precisa para tocar esse orgao como um timbre do banco (barras, percussao, vibrato, Leslie). */
#include <stdint.h>
#ifndef OV_NO_LIBC_DECL
void *memset(void *, int, __SIZE_TYPE__);
void *memcpy(void *, const void *, __SIZE_TYPE__);
#endif
#ifndef CTL
#define CTL 32u
#define OV_CTL_OWN
#endif
static inline int32_t ov_clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int32_t ov_mulq16(int32_t a, uint32_t b) { return (int32_t)(((int64_t)a * (int64_t)b) >> 16); }
#define clamp(v, lo, hi) ov_clampi((int32_t)(v), (int32_t)(lo), (int32_t)(hi))
#define mulq16(a, b) ov_mulq16((a), (b))
#include "eng_organ_core.c"
#define ROT_NO_CLOSE                         /* mudancas em eng_rotary.c: o #ifndef ROT_NO_CLOSE em rot_samples e o ROT_RAM_SECT */
#define ROT_RAM                              /* como no OrganVave: as tabelas da caixa (16 KB) na RAM; lidas da flash a cada amostra, pesam */
#define ROT_RAM_SECT __attribute__((section(".pool")))
#include "eng_rotary.c"
#undef clamp
#undef mulq16

#define OV_IDLE 1500                         /* blocos de silencio (1,1 s) ate a caixa ser esvaziada */
static rot_t ov_rot;
static struct {
    uint8_t cnt[61];
    int idle, fast, deg;
    float lpl, lpr;
} ov;

/* PALCO: a velocidade e continua (key 0..100), entre as duas rotacoes do setBfree: corneta 0,672 / 6,5 Hz, tambor 0,600 / 5,955 Hz */
static void ov_speed(int key)
{
    float v = (float)key * 0.01f;
    rot_target(&ov_rot, rot_inc((uint32_t)(672.0f * fm_exp2f(v * 3.274f))), rot_inc((uint32_t)(600.0f * fm_exp2f(v * 3.311f))));
}
static void ov_init(void)
{
    org_init();
    rot_load_tables();
    rot_init(&ov_rot);
    memset(&ov, 0, sizeof ov);
    ov.deg = 180;
    rot_mic(&ov_rot, 180u);
    ov.idle = OV_IDLE;
    ov_speed(0);
    ov_rot.inc_h = ov_rot.tgt_h;             /* liga ja girando devagar */
    ov_rot.inc_d = ov_rot.tgt_d;
    ov_rot.acdc_h = ov_rot.acdc_d = 0;
}
/* bars: as nove barras 0..8; perc 0 nao, 2 segundo harmonico (4'), 3 terceiro (2 2/3'); vib 0 nao, 1..3 V1..V3, 4..6 C1..C3;
 * flags: bit 0 percussao rapida, bit 1 percussao suave */
static void ov_set(const uint8_t *bars, int perc, int vib, int flags)
{
    int i;
    for (i = 0; i < 27; i++)
        org.bars[i] = (uint8_t)(i < 9 ? (bars[i] > 8 ? 8 : bars[i]) : 0);
    org.perc = perc ? 1u : 0u;
    org.psel = perc == 3 ? 1u : 0u;
    org.pfast = (uint8_t)(flags & 1);
    org.psoft = (uint8_t)(flags >> 1 & 1);
    org.vibm = (uint8_t)(vib >= 0 && vib <= 6 ? vib : 0);
    org.vup = 1;
    org.vlo = 0;
}
static void ov_key(int note, int on)         /* o manual de cima do setBfree: teclas 0..60 = notas 36..96 */
{
    int k = note - 36;
    while (k < 0) k += 12;
    while (k > 60) k -= 12;
    if (on) {
        if (!ov.cnt[k]++)
            org_key((uint32_t)k, 1);
    } else if (ov.cnt[k] && !--ov.cnt[k]) {
        org_key((uint32_t)k, 0);
    }
}
static void ov_all_off(void)
{
    uint32_t k;
    for (k = 0; k < 61u; k++) {
        if (org.keys[k])
            org_key(k, 0);
        ov.cnt[k] = 0;
    }
}
/* soma um bloco (CTL quadros) em l e r. gain: 1.0 = uma roda cheia em 1.0. tone 0..1 (0.5 neutro), width 0..1 (o angulo
 * entre os dois microfones). Devolve 0 quando ja esta em silencio. */
static int ov_render(float *l, float *r, float gain, int fast, float tone, float speed)
{
    int32_t m[CTL], xin[CTL], ol[CTL], orr[CTL], pk = 0;
    uint32_t i;
    int deg = 180, key = fast ? 100 : (int)((speed < 0.0f ? 0.0f : speed > 1.0f ? 1.0f : speed) * 100.0f + 0.5f);   /* o botao gira de lento a rapido */
    float c = tone >= 0.5f ? 1.0f : 0.06f + 1.88f * tone, s = gain * (16.0f / 32768.0f);
    if (key != ov.fast) {
        ov.fast = key;
        ov_speed(key);
    }
    if (deg != ov.deg) {
        ov.deg = deg;
        rot_mic(&ov_rot, (uint32_t)deg);
    }
    for (i = 0; i < CTL; i++)
        m[i] = 0;
    if (org.nins || org.nq || org.nacl)
        org_render(m, CTL);
    for (i = 0; i < CTL; i++) {              /* como no OrganVave: a caixa recebe o orgao 24 dB abaixo e devolve depois */
        int32_t v = m[i] >> 1, a = v < 0 ? -v : v;
        pk = a > pk ? a : pk;
        xin[i] = ov_clampi(v >> 4, -32767, 32767);
    }
    if (pk >= 8) {
        ov.idle = 0;
    } else if (ov.idle < OV_IDLE && ++ov.idle == OV_IDLE) {
        rot_flush(&ov_rot);
        ov.lpl = ov.lpr = 0.0f;
    }
    if (ov.idle >= OV_IDLE)
        return 0;
    rot_block(&ov_rot, xin, ol, orr, CTL);
    for (i = 0; i < CTL; i++) {
        ov.lpl += ((float)ol[i] * s - ov.lpl) * c;
        ov.lpr += ((float)orr[i] * s - ov.lpr) * c;
        l[i] += ov.lpl;
        r[i] += ov.lpr;
    }
    return 1;
}
#ifdef OV_CTL_OWN
#undef CTL
#endif
