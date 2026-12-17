/* SPDX-License-Identifier: GPL-3.0-only
 * O piano eletrico do Frodhes (Copyright (C) Leonardo Mirabal, GPL-3.0-only) dentro do PALCO: gpl/frodhes/rhodes.c e as
 * suas tabelas sao copias sem alteracao de firmware/src e firmware/gen. Aqui fica so a cola: os botoes do timbre, as
 * notas e a saida em float. O motor tem as suas proprias vozes (10) e um so timbre por vez. */
#ifdef PLAT_HOST
#ifndef DINGHY_HOST
#define DINGHY_HOST                     /* o caminho portatil do motor (os mesmos bits) */
#endif
#endif
#define RH_VOICES 10u
#pragma push_macro("H")
#pragma push_macro("N")
#pragma push_macro("FS")
#pragma push_macro("PM")
#undef H
#undef N
#undef FS
#undef PM
#define RH_T_REED 256u                   /* sem o piano de palheta (WHURLI): rh_type e de 8 bits, nunca chega la. Unica mudanca em rhodes.c: o #ifndef */
#include "frodhes/rhodes.c"
#include "frodhes/fx_tables.h"
#pragma pop_macro("H")
#pragma pop_macro("N")
#pragma pop_macro("FS")
#pragma pop_macro("PM")
static int fd_tone = -1;
static void fd_set(const pkb_rhodes *R, float tone)       /* tone: o botao de brilho, 0..1 */
{
    int t = (int)R->tone + (int)((tone - 0.5f) * 80.0f);
    t = t < 0 ? 0 : t > 127 ? 127 : t;
    rh_type = (uint8_t)(R->type & 3u);
    rh_bark_s = (int32_t)KN_P64(R->bark & 127u);
    rh_bark_g = (int32_t)KN_P64I(R->bark & 127u);
    rh_bell = (int32_t)KN_P32(R->bell & 127u);
    rh_ham = (int32_t)KN_HAM(R->ham & 127u);
    rh_k_decay = (int32_t)DECAY_K[R->decay & 127u];
    rh_k_rel = (int32_t)DECAY_K[R->rel & 127u];
    rh_tone_off = (t - 64) * (1 << 18);
    fd_tone = t;
}
static void fd_key(int note, int vel, int on)
{
    if (on)
        rh_note_on((uint32_t)note, (uint32_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel));
    else
        rh_note_off((uint32_t)note, 0u);
}
/* um bloco, somado em l e r. Devolve 0 quando o motor esta parado */
static int fd_render(float *l, float *r, int n, float gain)
{
    static int32_t b[64];
    int i;
    if (rh_quiet())
        return 0;
    rh_render(b, (uint32_t)n);
    gain *= 1.0f / 32768.0f;
    for (i = 0; i < n; i++) {
        float y = (float)b[i] * gain;
        l[i] += y;
        r[i] += y;
    }
    return 1;
}
