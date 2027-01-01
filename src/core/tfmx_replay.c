/* TFMX-Replayer: Tick-Player mit Paula-Modell. GPL-3.0-or-later
 * Befehlssemantik nach ScummVM audio/mods/tfmx.cpp (GPL-3.0-or-later); eigene Umsetzung. */
#include "tfmx.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern unsigned long long xplay_mute;   /* Bit n = Kanal n stumm (alle Formate) */

#define PAULA_CLK 3546895.0

static const uint16_t NOTE[64] = {
    1710,1614,1524,1438,1357,1281,1209,1141,1077,1017, 960, 908,
     856, 810, 764, 720, 680, 642, 606, 571, 539, 509, 480, 454,
     428, 404, 381, 360, 340, 320, 303, 286, 270, 254, 240, 227,
     214, 202, 191, 180, 170, 160, 151, 143, 135, 127, 120, 113,
     214, 202, 191, 180, 170, 160, 151, 143, 135, 127, 120, 113,
     214, 202, 191, 180 };

typedef struct {
    int note, prev, rel, fine;               /* Note, vorige Note, relative Lautstaerke, Feinstimmung */
    int mo, step, wait, run, keyup, sfx, defer, dmaint, ret_mo, ret_step;
    uint8_t loop; int v1, t1, nd;
    float tail;                  /* letzter Ausgabewert: klingt nach DMA-Aus kurz aus (kein Knacken) */            /* v1: fruehe Replayer-Variante; t1: Turrican-Variante; nd: Noten ohne Feinstimmung */
    int vol;                                 /* Kanal-Lautstaerke 0..64 */
    int per, ref;                            /* Paula-Periode / Referenzperiode */
    int env_d, env_s, env_c, env_e;          /* Huellkurve */
    int vl, vc, vd, vv;                      /* Vibrato */
    int pd, pc, pskip, pv;                   /* Portamento */
    int abl, abc, abd;                       /* AddBegin */
    int rstart, rlen;                        /* Paula-Register (Start in Bytes, Laenge in Worten) */
    int sl, slv;                             /* remembered length (words): a deferred DMA-off writes len=1 to Paula only; DMA-on reloads the macro's length */
    int cs, cl; double pos; int dma;         /* laufende Wiedergabe: Start, Laenge (Bytes), Position */
    unsigned gen;                            /* counts DMA starts (hardware interface) */
} Chan;

typedef struct { int cmd, off, expose, step, wait; uint8_t loop; } Pat;

struct TfmxPlayer {
    const TfmxSong *s; int rate;
    Chan c[8]; Pat p[8];
    int interp;                              /* 1 = lineare Interpolation zwischen den Samplewerten */
    int lp; float lpa, lpl, lpr;             /* Paula-Tiefpass (A500: RC-Glied ca. 4,9 kHz): an/aus, Koeffizient, Filterzustand L/R */
    XSmp blob;                               /* the whole sample file as one 8 bit sample (hardware interface) */
    int nv; uint8_t cm[8];                   /* Stimmenzahl (4 oder 8 im 7-Stimmen-Modus) und Kanal-Zuordnung */
    int tpos, tloop, start, stop;            /* Trackstep-Position/-Schleife */
    int pskip, pcount;
    double tick_hz, spt, acc;
    int done, started;
    float *tl, *tr, *tsc; int tlen, toff, tcap;
    float *scb; int scl; unsigned scn;
    int trow;                                /* Zeile (Pattern-Tick) innerhalb der aktuellen Trackstep-Zeile */
    struct VRow *vr; int nvr, vfrozen;       /* Cache der Notenansicht je Trackstep-Zeile; nach dem Start eingefroren (Threadsicherheit) */
};

static inline unsigned B(const TfmxSong *s, size_t o) { return o < s->nmdat ? s->mdat[o] : 0; }
static inline uint32_t R32(const TfmxSong *s, size_t o) { return B(s,o) << 24 | B(s,o+1) << 16 | B(s,o+2) << 8 | B(s,o+3); }
static inline int S8(int v) { return v > 127 ? v - 256 : v; }
static inline int S16(int v) { return v > 32767 ? v - 65536 : v; }
static inline size_t MACRO(const TfmxSong *s, int i) { return R32(s, s->mt + 4u * (i & 127)); }
static inline size_t PATT(const TfmxSong *s, int i) { return R32(s, s->pt + 4u * (i & 127)); }

static void clear_fx(Chan *c) { c->abl = 0; c->env_s = 0; c->vl = 0; c->pd = 0; }

/* Noten unter 0 (Note + negativer Offset): 13 zusaetzliche tiefe Perioden, darunter nicht weiter */
static const uint16_t NOTE_LOW[13] = { 3420,3228,3048,2876,2714,2562,2562,2418,2282,2154,2034,1920,1816 };
static int note_period(int n) {
    int8_t v = (int8_t)n;
    if (v >= 0) return NOTE[v & 0x3F];
    return NOTE_LOW[(v < -13 ? -13 : v) + 13];
}

static void set_note_f(Chan *c, int n, int ft, int fine) {
    if (c->v1) c->ref = (note_period(n) + S16(ft & 0xFFFF) + fine) & 0xFFFF;                 /* v1: Feinstimmung addiert */
    else c->ref = (int)(((uint32_t)note_period(n) * (uint16_t)(ft + fine + 256)) >> 8) & 0xFFFF;
    if (!c->pd) c->per = c->ref;
}
static void set_note(Chan *c, int n, int ft) { set_note_f(c, n, ft, c->fine); }

static void note_cmd(TfmxPlayer *p, int n, int p1, int p2, int p3) {
    Chan *c = &p->c[p->cm[p2 & 7]];
    if (n < 0xC0) {
        c->prev = c->note; c->note = n; c->mo = p1 & 127; c->rel = p2 >> 4; c->fine = c->nd ? 0 : S8(p3);
        c->step = 0; c->wait = 0; c->run = 1; c->sfx = 0; c->loop = 0xFF; c->dmaint = 0; c->defer = 0;
        c->ret_mo = c->ret_step = 0; c->keyup = 0;
    } else if (n < 0xF0) {
        c->pskip = p1; c->pc = 1;
        if (!c->pd) c->pv = c->ref;
        c->pd = p3; c->note = n & 0x3F; c->ref = NOTE[c->note];
    } else if (n == 0xF5) c->keyup = 1;
    else if (n == 0xF6) { c->vl = p1 & 0xFE; c->vc = p1 / 2; c->vd = S8(p3); c->vv = 0; }
    else if (n == 0xF7) { c->env_d = p1; c->env_c = c->env_s = (p2 >> 4) + 1; c->env_e = S8(p3); }
}

static void macro_run(TfmxPlayer *p, Chan *c) {
    const TfmxSong *s = p->s;
    int defer = c->defer;
    for (;;) {
        size_t o = MACRO(s, c->mo) + 4u * (unsigned)c->step;
        if (o + 4 > s->nmdat) { c->run = 0; return; }
        int op = (int)B(s,o), a = (int)B(s,o+1), b = (int)B(s,o+2), e = (int)B(s,o+3), w = b << 8 | e, brk = 0;
        c->step++;
        if (c->v1 && op >= 0x1A && !(c->t1 && (op == 0x1A || op == 0x1C || op == 0x1D))) continue;   /* v1: Befehle ab 0x1A sind NOPs (Turrican: 1A/1C/1D bleiben) */
        switch (op) {
        case 0: case 0x13:
            if (op == 0) clear_fx(c);
            c->dma = 0; c->defer = defer = (a != 0);
            if (defer) { if (!c->slv) { c->sl = c->rlen; c->slv = 1; } c->per = 4; c->rlen = 1; }
            if (b || e) c->vol = (int8_t)((b ? 0 : c->rel * 3) + e);
            break;
        case 1:
            if (c->slv) { c->rlen = c->sl; c->slv = 0; }
            c->dmaint = 0; c->cs = c->rstart; c->cl = (c->rlen < 1 ? 1 : c->rlen) * 2; c->pos = 0.0; c->dma = 1; c->gen++;
            /* Heuristik (gegen die Referenz abgeglichen, Jim Power): Wurde DMA-aus verzoegert (Parameter != 0) und steht das Makro in einem
             * Unterprogramm (Goto), das mit einem Wait weitergeht, beendet das DMA-an den Tick. Die allgemeine Regel ist noch unbekannt. */
            if (defer && c->ret_mo && B(s, MACRO(s, c->mo) + 4u * (unsigned)c->step) == 4) brk = 1;
            c->defer = defer = 0;
            break;
        case 2: c->abl = 0; c->rstart = a << 16 | w; break;
        case 3: c->rlen = w; c->slv = 0; break;
        case 4: c->wait = w; brk = 1; break;
        case 0x10: if (c->keyup) break; /* fall through */
        case 5:
            if (c->loop != 0) { if (c->loop == 0xFF) c->loop = (uint8_t)a; c->step = w; }
            c->loop--;
            break;
        case 6: c->mo = a & 127; c->step = w; c->loop = 0xFF; break;
        case 7: c->run = 0; c->step--; return;
        case 8:
            set_note(c, c->note + a, w);
            if (c->ref > 0 && c->ref < 113) { c->ref = 113; if (!c->pd) c->per = 113; }   /* Paula cannot play periods below 113 (Jim Power macro 51 asks for 56) */
            brk = 1; break;
        case 9: set_note_f(c, a, w, c->v1 ? 0 : c->fine); brk = 1; break;     /* v1: SetNote ignoriert die Feinstimmung der Note */
        case 0xA: clear_fx(c); break;
        case 0xB:
            c->pskip = a; c->pc = 1;
            if (c->v1 || !c->pd) c->pv = c->ref;
            c->pd = w; break;
        case 0xC:
            c->vl = (c->v1 && !c->t1) ? (a & 0xFE) : a; c->vc = a / 2; c->vd = S8(e);
            if (!c->pd) { c->per = c->ref; c->vv = 0; }
            break;
        case 0xD: case 0xE:
            if (b == 0xFE && (!c->v1 || c->t1)) set_note(c, c->note + a, 0);
            c->vol = (int8_t)(op == 0xD ? c->rel * 3 + e : e);        /* Lautstaerke ist ein vorzeichenbehaftetes Byte (0xFC = -4) */
            break;
        case 0xF: c->env_d = a; c->env_c = c->env_s = b; c->env_e = S8(e); break;
        case 0x11: c->abl = c->abc = a; c->abd = S16(w); c->rstart += c->abd; break;
        case 0x12: c->rlen = (c->rlen + S16(w)) & 0xFFFF; c->slv = 0; break;
        case 0x14:
            if (c->keyup || c->loop == 0) { c->loop = 0xFF; break; }
            if (c->loop == 0xFF) c->loop = (uint8_t)e;
            c->loop--; c->step--; return;
        case 0x15: c->ret_mo = c->mo; c->ret_step = c->step; c->mo = a & 127; c->step = w; break;
        case 0x16: c->mo = c->ret_mo; c->step = c->ret_step; break;
        case 0x17: c->ref = w; if (!c->pd) c->per = c->ref; break;
        case 0x18: c->rstart += w & 0xFFFE; c->rlen = (c->rlen - w / 2) & 0xFFFF; c->slv = 0; break;
        case 0x19: c->abl = 0; c->rstart = 0; c->rlen = 1; break;
        case 0x1A: c->dmaint = w + 1; c->run = 0; brk = 1; break;
        case 0x1C: if (c->note > a) c->step = w; break;
        case 0x1D: if (c->vol > a) c->step = w; break;
        case 0x1F: set_note(c, c->prev + a, w); brk = 1; break;
        case 0x21: note_cmd(p, c->note, a, c->rel << 4 | b, e); break;
        default: brk = 1; break;
        }
        if (brk && !defer) return;
    }
}

static void effects(Chan *c) {
    if (c->abl && !c->v1) { c->rstart += c->abd; if (--c->abc == 0) { c->abc = c->abl; c->abd = -c->abd; } }
    if (c->vl) {
        c->vv += c->vd;
        if (--c->vc == 0) { c->vc = c->vl; c->vd = -c->vd; }
        if (!c->pd) c->per = c->v1 ? (c->ref + c->vv) & 0xFFFF : (int)(((uint32_t)c->ref * (uint16_t)(2048 + c->vv)) >> 11) & 0xFFFF;
    }
    if (c->pd && --c->pc == 0) {
        c->pc = c->pskip;
        int reset = 1, per = c->ref, v = c->pv;
        if (per > v) { v = c->v1 ? v + c->pd : (int)(((uint32_t)v * (uint16_t)(256 + c->pd)) >> 8); reset = per <= v; }
        else if (per < v) { v = c->v1 ? v - c->pd : (int)(((uint32_t)v * (uint16_t)(256 - c->pd)) >> 8); reset = per >= v; }
        if (reset) { c->pd = 0; c->pv = c->per = per & 0x7FF; }   /* Ziel erreicht: Periode exakt auf den Zielwert setzen */
        else c->per = c->pv = v & 0x7FF;
    }
    if (c->env_s) {
        int cnt = c->env_c--;
        if (cnt == 0) {
            c->env_c = c->env_s;
            int v = c->vol, reset;
            if (c->env_e > v) { v += c->env_d; reset = c->env_e <= v; }
            else { v -= c->env_d; reset = v <= 0 || c->env_e >= v; }
            if (reset) { c->env_s = 0; v = c->env_e; }
            c->vol = v;
        }
    }
}

static int track_run(TfmxPlayer *p, int inc) {
    const TfmxSong *s = p->s;
    if (inc) {
        if (p->tpos == p->stop) { p->tpos = p->start; p->done = 1; }
        else p->tpos++;
    }
    for (int guard = 0; guard < 4096; guard++) {
        size_t o = s->ts + 16u * (unsigned)p->tpos;
        if (o + 16 > s->nmdat) return 0;
        unsigned t[8]; for (int i = 0; i < 8; i++) t[i] = B(s,o+2*i) << 8 | B(s,o+2*i+1);
        if (t[0] != 0xEFFE) {
            for (int i = 0; i < 8; i++) {
                int pn = t[i] >> 8, ex = S8(t[i] & 0xFF);
                Pat *pt = &p->p[i];
                if (pn < 0x80) { pt->cmd = pn; pt->off = (int)PATT(s, pn); pt->expose = ex; pt->step = 0; pt->wait = 0; pt->loop = 0xFF; }
                else { pt->cmd = pn; pt->expose = ex; }
            }
            return 1;
        }
        switch (t[1]) {
        case 0: p->done = 1; return 0;
        case 1:
            if (p->tloop != 0) {
                if (p->tloop < 0) p->tloop = (int)t[3];
                if ((int)t[2] <= p->tpos) p->done = 1;          /* Rueckwaertssprung = Songende (einmal gespielt) */
                p->tpos = (int)t[2]; continue;
            }
            p->tloop--; break;
        case 2: p->pskip = p->pcount = (int)t[2]; break;
        case 3:                              /* 7-Stimmen-Modus: Tempo setzen (BPM = 12500 / (100 + x)) */
            if (S16((int)t[3]) >= 0) {                  /* Wort 3 >= 0: Tempo aus dem Low-Byte von Wort 3 */
                int x = S8((int)(t[3] & 0xFF)); if (x < -0x20) x = -0x20;
                p->tick_hz = (125.0 * 100.0 / (100.0 + x)) * 0.4;
                p->spt = p->rate / p->tick_hz;
            }
            break;
        default: break;
        }
        if (p->tpos == p->stop) { p->done = 1; return 0; }
        p->tpos++;
    }
    return 0;
}

static int pattern_run(TfmxPlayer *p, Pat *pt) {
    const TfmxSong *s = p->s;
    for (int guard = 0; guard < 65536; guard++) {
        size_t o = (size_t)pt->off + 4u * (unsigned)pt->step;
        if (o + 4 > s->nmdat) { pt->cmd = 0xFF; return 0; }
        int b0 = (int)B(s,o), b1 = (int)B(s,o+1), b2 = (int)B(s,o+2), b3 = (int)B(s,o+3);
        pt->step++;
        if (b0 < 0xF0) {
            int dw = 0, n = (b0 + pt->expose) & 0xFF;
            if (b0 < 0xC0) { if (b0 >= 0x80) { pt->wait = b3; b3 = 0; dw = 1; } n &= 0x3F; }
            note_cmd(p, n, b1, b2, b3);
            if (dw) return 0;
        } else {
            int w = b2 << 8 | b3;
            switch (b0 & 0xF) {
            case 0: pt->cmd = 0xFF; pt->step--; return 1;
            case 1:
                if (pt->loop != 0) { if (pt->loop == 0xFF) pt->loop = (uint8_t)b1; pt->step = w; }
                pt->loop--; break;
            case 2: pt->off = (int)PATT(s, b1); pt->step = w; break;
            case 3: pt->wait = b1; return 0;
            case 4: case 14: pt->cmd = 0xFF; pt->step--; return 0;
            case 5: p->c[p->cm[b2 & 7]].keyup = 1; break;
            case 6: case 7: note_cmd(p, b0, b1, b2, b3); break;
            default: break;                  /* Subroutine, Fade, Lock, Cue: noch nicht umgesetzt */
            }
        }
    }
    return 0;
}

static void advance_patterns(TfmxPlayer *p) {
    p->trow++;
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < 8; i++) {
            Pat *pt = &p->p[i];
            if (pt->cmd < 0x90) {
                if (!pt->wait) {
                    if (pattern_run(p, pt)) { if (track_run(p, 1)) { p->trow = 0; again = 1; break; } else return; }
                } else pt->wait--;
            } else if (pt->cmd == 0xFE) {
                pt->cmd = 0xFF;
                Chan *c = &p->c[p->cm[pt->expose & 7]]; c->run = 0; c->dma = 0;
            }
        }
    }
}

/* sample at position q relative to the current segment start; beyond its end the loop (rstart, rlen) continues */
static inline float tf_at(const TfmxSong *s, const Chan *c, long q) {
    long idx;
    if (q >= c->cl) { long ll = (c->rlen < 1 ? 1 : c->rlen) * 2; idx = c->rstart + (q - c->cl) % ll; }
    else idx = c->cs + q;
    if (idx < 0) idx = 0;
    if ((size_t)idx >= s->nsmpl) idx = (long)s->nsmpl - 1;
    return (float)s->smpl[idx];
}

static void gen_ch(TfmxPlayer *p, Chan *c, float *o, int n, int mute) {
    const TfmxSong *s = p->s;
    for (int i = 0; i < n; i++) o[i] = 0.0f;
    if (!c->dma || c->per < 1 || !s->nsmpl) {
        float t = c->tail;
        for (int i = 0; i < n && t != 0.0f; i++) { t *= 0.37f; if (t > -1e-5f && t < 1e-5f) t = 0.0f; o[i] = t; }
        c->tail = t;
        return;
    }
    double step = PAULA_CLK / c->per / p->rate;
    int vol = c->vol < 0 ? 0 : c->vol > 64 ? 64 : c->vol;
    int filled = 0;
    while (filled < n) {
        int need = (int)ceil((c->cl - c->pos) / step); if (need < 1) need = 1;
        int k = n - filled < need ? n - filled : need;
        for (int j = 0; j < k; j++) {
            double fp = c->pos + j * step;
            long ip = (long)fp;
            float v;
            if (step > 1.0) {
                /* Paula plays far above the output rate (e.g. a 2-byte loop at period 56 = 31 kHz): point sampling would fold that
                 * into audible aliasing (whistling). Average the held sample values over the output interval instead (box filter). */
                double a = fp, win = 2.0 * step, e = fp + win, acc = 0;     /* window of two output intervals: first zero at fs/2 */
                for (long q = (long)a; (double)q < e; q++) {
                    double lo = (double)q > a ? (double)q : a, hi = (double)(q + 1) < e ? (double)(q + 1) : e;
                    acc += tf_at(s, c, q) * (hi - lo);
                }
                v = (float)(acc / win);
            } else {
                long idx = c->cs + ip;
                if (idx < 0) idx = 0;
                if ((size_t)idx >= s->nsmpl) idx = (long)s->nsmpl - 1;
                v = (float)s->smpl[idx];
                if (p->interp) {                 /* naechster Wert: im Durchlauf oder - am Ende - der Schleifenanfang */
                    long i1 = ip + 1 < c->cl ? c->cs + ip + 1 : c->rstart;
                    if (i1 < 0) i1 = 0;
                    if ((size_t)i1 >= s->nsmpl) i1 = (long)s->nsmpl - 1;
                    v += ((float)s->smpl[i1] - v) * (float)(fp - (double)ip);
                }
            }
            o[filled + j] = mute ? 0.0f : v / 128.0f * (float)vol / 64.0f;
        }
        c->pos += k * step; filled += k;
        if (c->pos >= c->cl) {
            c->pos -= c->cl; c->cs = c->rstart; c->cl = (c->rlen < 1 ? 1 : c->rlen) * 2;
            if (c->dmaint > 0 && --c->dmaint == 0) c->run = 1;
            if (c->pos >= c->cl) c->pos = 0.0;
        }
    }
    if (vol == 0) {                          /* Lautstaerke 0 bei laufendem DMA: wie beim Abschalten ausklingen statt hart auf 0 springen */
        float t = c->tail;
        for (int i = 0; i < n; i++) { t *= 0.37f; if (t > -1e-5f && t < 1e-5f) t = 0.0f; o[i] = t; }
    }
    c->tail = n > 0 ? o[n - 1] : 0.0f;
}

/* the position update of gen_ch without the mixing: n output samples at the step of the channel (hardware interface) */
static void adv_ch(const TfmxSong *s, Chan *c, double step, int n) {
    if (!c->dma || c->per < 1 || !s->nsmpl) return;
    int filled = 0;
    while (filled < n) {
        int need = (int)ceil((c->cl - c->pos) / step); if (need < 1) need = 1;
        int k = n - filled < need ? n - filled : need;
        c->pos += k * step; filled += k;
        if (c->pos >= c->cl) {
            c->pos -= c->cl; c->cs = c->rstart; c->cl = (c->rlen < 1 ? 1 : c->rlen) * 2;
            if (c->dmaint > 0 && --c->dmaint == 0) c->run = 1;
            if (c->pos >= c->cl) c->pos = 0.0;
        }
    }
}

static void seq_step(TfmxPlayer *p) {
    if (p->pcount == 0) { p->pcount = p->pskip; advance_patterns(p); }
    else p->pcount--;
}

static void tick_logic(TfmxPlayer *p) {      /* the part of a tick that runs the sequencer, the effects and the macros, without mixing */
    if (p->s->v1 & 1) seq_step(p);                /* v1: erst Sequencer, dann Effekte/Makros */
    for (int i = 0; i < p->nv; i++) {
        Chan *c = &p->c[i];
        if (c->sfx > 0) effects(c);
        if (c->run) { if (!c->wait) macro_run(p, c); else c->wait--; }
        if (c->sfx >= 0) c->sfx = 1;
    }
    if (!(p->s->v1 & 1)) seq_step(p);
}

static void do_tick(TfmxPlayer *p) {
    tick_logic(p);
    p->acc += p->spt;
    int n = (int)p->acc; p->acc -= n;
    if (n < 1) n = 1;
    if (n > p->tcap) n = p->tcap;
    for (int i = 0; i < p->nv; i++) gen_ch(p, &p->c[i], p->tsc + (size_t)i * p->tcap, n, (int)((xplay_mute >> i) & 1));
    for (int i = 0; i < n; i++) {
        float c3 = p->tsc[3 * p->tcap + i];
        if (p->nv > 4) {                     /* 7-Stimmen-Modus: Stimmen 3..6 werden zu Paula-Kanal 4 zusammengemischt (Stimme 7 bleibt stumm); die Einzelstimmen bleiben fuer Scope/Anzeige erhalten */
            c3 += p->tsc[(size_t)4 * p->tcap + i] + p->tsc[(size_t)5 * p->tcap + i] + p->tsc[(size_t)6 * p->tcap + i];
            c3 = c3 > 1.0f ? 1.0f : c3 < -1.0f ? -1.0f : c3;
        }
        float l = (p->tsc[i] + c3) * 0.5f;
        float r = (p->tsc[p->tcap + i] + p->tsc[2 * p->tcap + i]) * 0.5f;
        if (p->lp) { p->lpl += p->lpa * (l - p->lpl); p->lpr += p->lpa * (r - p->lpr); l = p->lpl; r = p->lpr; }
        p->tl[i] = l; p->tr[i] = r;
    }
    p->tlen = n; p->toff = 0;
}

TfmxPlayer *tfp_new(const TfmxSong *s, int sub, int rate) {
    if (!s || sub < 0 || sub >= 32 || rate < 8000) return NULL;
    TfmxPlayer *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->s = s; p->rate = rate; p->interp = 1; p->trow = -1;
    p->blob.len = p->blob.le = (uint32_t)s->nsmpl; p->blob.vol = 64; p->blob.c2spd = 8363; p->blob.data = (int8_t *)s->smpl;
    p->lp = 1; p->lpa = 1.0f - expf(-6.2831853f * 4900.0f / (float)rate);   /* A500: Tiefpass 1. Ordnung bei ca. 4,9 kHz */
    const TfmxSub *b = &s->sub[sub];
    p->start = b->start; p->stop = b->end; p->tpos = b->start; p->tloop = -1;
    /* Tick-Takt wie die gaengigen Player: Tempo < 0x10 = 50 Hz mit Pattern-Teiler, sonst Tempo = BPM, Tick = BPM * 2/5 Hz */
    if (b->tempo >= 0x10) { p->tick_hz = (double)(((unsigned)b->tempo << 8) * 2 / 5) / 256.0; p->pskip = 0; }
    else { p->tick_hz = 50.0; p->pskip = b->tempo; }
    p->spt = rate / p->tick_hz;
    p->tcap = rate / 10 + 8;                 /* reicht auch fuer sehr langsame Tempi (>= 10 Hz) */
    p->tl = calloc((size_t)p->tcap, sizeof(float)); p->tr = calloc((size_t)p->tcap, sizeof(float));
    p->tsc = calloc((size_t)p->tcap * 8, sizeof(float));
    if (!p->tl || !p->tr || !p->tsc) { tfp_free(p); return NULL; }
    p->nv = 4;
    for (int i = 0; i < 8; i++) p->cm[i] = (uint8_t)(i & 3);
    for (int r = b->start; r <= b->end && r < 0x800; r++) {       /* Trackstep-Kommando 3 schaltet den 7-Stimmen-Modus ein */
        size_t o = s->ts + 16u * (unsigned)r;
        if (B(s, o) == 0xEF && B(s, o + 1) == 0xFE && B(s, o + 2) == 0 && B(s, o + 3) == 3) p->nv = 8;
    }
    if (p->nv == 8) { p->cm[3] = 7; p->cm[4] = 3; p->cm[5] = 4; p->cm[6] = 5; p->cm[7] = 6; }
    for (int i = 0; i < 8; i++) { p->c[i].v1 = s->v1 & 1; p->c[i].t1 = (s->v1 >> 1) & 1; p->c[i].nd = (s->v1 >> 2) & 1; p->c[i].sfx = -1; p->c[i].per = p->c[i].ref = 4; p->c[i].rlen = 1; p->c[i].cl = 2; p->c[i].loop = 0xFF; }
    for (int i = 0; i < 8; i++) p->p[i].cmd = 0xFF;
    p->pcount = 0;
    if (!track_run(p, 0)) p->done = 1;
    tfp_view_prepare(p);
    p->done = p->done && 0;                  /* ein Fehlschlag beim ersten Laden beendet nur, wenn keine Zeile ladbar war */
    return p;
}

static void view_free(TfmxPlayer *p);
void tfp_free(TfmxPlayer *p) { if (!p) return; view_free(p); free(p->tl); free(p->tr); free(p->tsc); free(p); }

int tfp_render(TfmxPlayer *p, int16_t *out, int nframes) {
    int done = 0;
    while (done < nframes) {
        if (p->toff >= p->tlen) {
            if (p->done) break;
            do_tick(p);
        }
        int k = p->tlen - p->toff; if (k > nframes - done) k = nframes - done;
        for (int i = 0; i < k; i++) {
            float l = p->tl[p->toff + i] * 32767.0f, r = p->tr[p->toff + i] * 32767.0f;
            out[2 * (done + i)] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            out[2 * (done + i) + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
            if (p->scb) {
                unsigned w = p->scn & (unsigned)(p->scl - 1);
                for (int c = 0; c < (p->nv > 4 ? 7 : 4); c++) p->scb[(size_t)c * p->scl + w] = p->tsc[(size_t)c * p->tcap + p->toff + i];
                p->scn++;
            }
        }
        p->toff += k; done += k;
    }
    return done;
}

void tfp_set_interp(TfmxPlayer *p, int on) { if (p) p->interp = on ? 1 : 0; }
void tfp_set_lowpass(TfmxPlayer *p, int on) { if (p) p->lp = on ? 1 : 0; }
int  tfp_get_lowpass(const TfmxPlayer *p) { return p ? p->lp : 0; }
void tfp_set_scope(TfmxPlayer *p, float *buf, int len) { p->scb = buf; p->scl = len; p->scn = 0; }
unsigned tfp_scope_pos(const TfmxPlayer *p) { return p->scn; }
int tfp_chan_pan(const TfmxPlayer *p, int ch) { (void)p; return (ch == 1 || ch == 2) ? 1 : 0; }
int tfp_voices(const TfmxPlayer *p) { return p->nv > 4 ? 7 : 4; }
int tfp_pos(const TfmxPlayer *p) { return p->tpos; }

/* ================================================================== Notenansicht
 * TFMX-Patterns haben keine feste Zeilenzahl: jede Stimme laeuft mit eigenem Pattern, Waits dehnen die Zeit.
 * Fuer die Anzeige wird eine Trackstep-Zeile ohne Klangerzeugung "trocken" simuliert (gleiche Befehlslogik wie
 * pattern_run); Zeile = Pattern-Tick, die Zeilenzahl ergibt sich aus dem ersten Pattern-Ende. */
#define VMAXROWS 512
typedef struct VRow { int rows; TfmxCell *cell; Pat fin[8]; int hasfin; } VRow;       /* cell[row * 8 + Kanal]; fin: Pattern-Zustand am Ende (fuer "Pattern fortsetzen" 0x80..0x8F) */
static VRow *vget(TfmxPlayer *p, int tpos);

static void vput(TfmxPlayer *p, TfmxCell *c, int row, int chan, int kind, int note, int macro, int vol, int fine) {
    if (row >= VMAXROWS || chan < 0 || chan > 7) return;
    TfmxCell *x = &c[row * 8 + chan];
    if (kind >= 3 && (x->kind == 1 || x->kind == 2)) return;     /* Note im selben Tick geht vor Key-Up/Vibrato/Huellkurve */
    x->kind = (uint8_t)kind; x->note = (uint8_t)note; x->macro = (uint8_t)macro; x->vol = (uint8_t)vol; x->fine = (int8_t)fine;
    (void)p;
}

static int vpattern_run(TfmxPlayer *p, Pat *pt, int row, TfmxCell *c) {
    const TfmxSong *s = p->s;
    for (int guard = 0; guard < 65536; guard++) {
        size_t o = (size_t)pt->off + 4u * (unsigned)pt->step;
        if (o + 4 > s->nmdat) { pt->cmd = 0xFF; return 0; }
        int b0 = (int)B(s,o), b1 = (int)B(s,o+1), b2 = (int)B(s,o+2), b3 = (int)B(s,o+3);
        pt->step++;
        if (b0 < 0xF0) {
            int dw = 0, n = (b0 + pt->expose) & 0xFF;
            if (b0 < 0xC0) { if (b0 >= 0x80) { pt->wait = b3; b3 = 0; dw = 1; } n &= 0x3F; }
            if (n < 0xC0) vput(p, c, row, p->cm[b2 & 7], 1, n, b1 & 127, b2 >> 4, S8(b3));
            else vput(p, c, row, p->cm[b2 & 7], 2, n & 0x3F, b1, b2 >> 4, S8(b3));
            if (dw) return 0;
        } else {
            int w = b2 << 8 | b3;
            switch (b0 & 0xF) {
            case 0: pt->cmd = 0xFF; pt->step--; return 1;
            case 1:
                if (pt->loop != 0) { if (pt->loop == 0xFF) pt->loop = (uint8_t)b1; pt->step = w; }
                pt->loop--; break;
            case 2: pt->off = (int)PATT(s, b1); pt->step = w; break;
            case 3: pt->wait = b1; return 0;
            case 4: case 14: pt->cmd = 0xFF; pt->step--; return 0;
            case 5: vput(p, c, row, p->cm[b2 & 7], 3, 0, 0, 0, 0); break;
            case 6: vput(p, c, row, p->cm[b2 & 7], 4, 0, b1, 0, S8(b3)); break;
            case 7: vput(p, c, row, p->cm[b2 & 7], 5, 0, b1, b2 >> 4, S8(b3)); break;
            default: break;
            }
        }
    }
    return 0;
}

static void vsim(TfmxPlayer *p, int tpos, VRow *out) {
    const TfmxSong *s = p->s;
    out->rows = 0; out->cell = NULL; out->hasfin = 0;
    size_t o = s->ts + 16u * (unsigned)tpos;
    if (o + 16 > s->nmdat) return;
    unsigned t[8]; for (int i = 0; i < 8; i++) t[i] = B(s,o+2*i) << 8 | B(s,o+2*i+1);
    if (t[0] == 0xEFFE) return;                              /* Kommandozeile: keine Noten */
    TfmxCell *tmp = calloc((size_t)VMAXROWS * 8, sizeof(TfmxCell));
    if (!tmp) return;
    Pat q[8];
    const VRow *pv = NULL;                                   /* vorige Mustertabellenzeile: Zustand fuer "Pattern fortsetzen" */
    { static int depth; int j = tpos - 1;
      while (j >= 0 && B(s, s->ts + 16u * (unsigned)j) == 0xEF && B(s, s->ts + 16u * (unsigned)j + 1) == 0xFE) j--;
      if (j >= 0 && depth < 48) { depth++; pv = vget(p, j); depth--; } }
    for (int i = 0; i < 8; i++) {
        int pn = t[i] >> 8, ex = S8(t[i] & 0xFF);
        memset(&q[i], 0, sizeof q[i]);
        q[i].cmd = pn; q[i].expose = ex; q[i].loop = 0xFF;
        if (pn < 0x80) q[i].off = (int)PATT(s, pn);
        else if (pn < 0x90) {
            if (pv && pv->hasfin && pv->fin[i].cmd < 0x90) { q[i] = pv->fin[i]; q[i].cmd = pn; q[i].expose = ex; }
            else q[i].cmd = 0xFF;
        }
    }
    int rows = VMAXROWS;
    for (int k = 0; k < VMAXROWS && rows == VMAXROWS; k++) {
        for (int i = 0; i < 8; i++) {
            Pat *pt = &q[i];
            if (pt->cmd < 0x90) {
                if (!pt->wait) { if (vpattern_run(p, pt, k, tmp)) { rows = k; break; } }
                else pt->wait--;
            }
        }
    }
    if (rows < 1) rows = 1;
    memcpy(out->fin, q, sizeof q); out->hasfin = 1;
    out->rows = rows;
    out->cell = realloc(tmp, (size_t)rows * 8 * sizeof(TfmxCell));
    if (!out->cell) { free(tmp); out->rows = 0; }
}

static VRow *vget(TfmxPlayer *p, int tpos) {
    if (!p || tpos < 0 || tpos >= 0x800) return NULL;
    if (tpos >= p->nvr && p->vfrozen) return NULL;
    if (tpos >= p->nvr) {
        int n = tpos + 64; if (n > 0x800) n = 0x800;
        VRow *nv = realloc(p->vr, (size_t)n * sizeof(VRow));
        if (!nv) return NULL;
        for (int i = p->nvr; i < n; i++) { nv[i].rows = -1; nv[i].cell = NULL; }
        p->vr = nv; p->nvr = n;
    }
    VRow *v = &p->vr[tpos];
    if (v->rows < 0) { if (p->vfrozen) return NULL; vsim(p, tpos, v); }
    return v;
}

static void view_free(TfmxPlayer *p) {
    for (int i = 0; i < p->nvr; i++) free(p->vr[i].cell);
    free(p->vr); p->vr = NULL; p->nvr = 0;
}

void tfp_view_prepare(TfmxPlayer *p) {            /* alle Trackstep-Zeilen des Subsongs vorberechnen, danach nur noch lesen */
    for (int t = p->start; t <= p->stop && t < 0x800; t++) vget(p, t);
    p->vfrozen = 1;
}
int tfp_row(const TfmxPlayer *p) { return p ? (p->trow < 0 ? 0 : p->trow) : 0; }
int tfp_view_rows(TfmxPlayer *p, int trackrow) { VRow *v = vget(p, trackrow); return v ? v->rows : 0; }
TfmxCell tfp_view_cell(TfmxPlayer *p, int trackrow, int row, int chan) {
    TfmxCell e; memset(&e, 0, sizeof e);
    VRow *v = vget(p, trackrow);
    if (!v || !v->cell || row < 0 || row >= v->rows || chan < 0 || chan > 7) return e;
    return v->cell[row * 8 + chan];
}

/* ---- hardware-mixing interface (ngDream): a sound card plays the Paula channels as voices ----
 * tfp_hw_tick runs one tick without mixing, tfp_hw_get reports the state of a Paula channel (the whole sample file is one 8 bit sample, positions
 * are byte offsets into it), tfp_hw_advance moves the positions on by the samples the card has played. What the card does not have: the Paula
 * low-pass, and the register latching at the end of a loop (new start and length are used at once). */
int tfp_hw_tick(TfmxPlayer *p) {
    if (p->done) return 0;
    tick_logic(p);
    p->started = 1;
    return 1;
}
double tfp_hw_tick_hz(const TfmxPlayer *p) { return p->tick_hz; }
int tfp_hw_tempo(const TfmxPlayer *p) { return (int)(p->tick_hz * 2.5 + 0.5); }
const XSmp *tfp_hw_sample(const TfmxPlayer *p) { return &p->blob; }
void tfp_hw_get(const TfmxPlayer *p, int ch, XHwVoice *o) {
    memset(o, 0, sizeof *o);
    if (ch < 0 || ch >= (p->nv > 4 ? 7 : 4)) return;
    const Chan *c = &p->c[ch]; const TfmxSong *s = p->s;
    o->gen = c->gen;
    if (!c->dma || c->per < 1 || !s->nsmpl) return;
    long ls = c->rstart, le = (long)c->cs + c->cl, pos = (long)c->cs;   /* le: end of the running segment, it is the loop end only after the first wrap (then cs = rstart) */
    if (ls < 0) ls = 0;
    if ((size_t)ls >= s->nsmpl) ls = (long)s->nsmpl - 1;
    if ((size_t)le > s->nsmpl) le = (long)s->nsmpl;
    if (pos < 0) pos = 0;
    if (le <= ls) { ls = pos; if (le <= ls) le = ls + 1; }   /* the running segment lies before the loop: ls is only a placeholder, the real loop comes from tfp_hw_loop */
    o->smp = &p->blob;
    o->pos = (double)(pos < 0 ? 0 : pos) + c->pos; o->step = PAULA_CLK / c->per / p->rate;
    o->len = (uint32_t)s->nsmpl; o->ls = (uint32_t)ls; o->le = (uint32_t)le; o->loop = 1; o->pingpong = 0;
    int vol = c->vol < 0 ? 0 : c->vol > 64 ? 64 : c->vol;
    double g = 0.5 * vol / 64.0;                         /* the two channels of a side are added and halved, like in do_tick */
    int right = ch == 1 || ch == 2;
    o->gl = right ? 0.0 : g; o->gr = right ? g : 0.0;
    o->active = vol > 0 && !((xplay_mute >> ch) & 1);
}
void tfp_hw_loop(const TfmxPlayer *p, int ch, uint32_t *ls, uint32_t *le) {
    const Chan *c = &p->c[ch]; size_t n = p->s->nsmpl;
    long a = c->rstart, b = c->rstart + (long)(c->rlen < 1 ? 1 : c->rlen) * 2;
    if (a < 0) a = 0;
    if (n && (size_t)a >= n) a = (long)n - 1;
    if ((size_t)b > n) b = (long)n;
    if (b <= a) b = a + 1;
    *ls = (uint32_t)a; *le = (uint32_t)b;
}
void tfp_hw_advance(TfmxPlayer *p, int nsamples) {
    if (nsamples < 1) return;
    for (int i = 0; i < p->nv; i++) {
        Chan *c = &p->c[i];
        if (c->per < 1) continue;
        adv_ch(p->s, c, PAULA_CLK / c->per / p->rate, nsamples);
    }
}
