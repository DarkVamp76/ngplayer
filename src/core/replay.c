#include <stdlib.h>
#include <stdio.h>
/* Replayer + einfacher Mixer, Verhalten nach dem Referenz-Player (siehe STATUS.md). GPL-3.0-or-later */
#include "core.h"
#include "tables.h"
#include "period.h"
#include "opl/opl3.h"
#define PK 256
#include <math.h>
/* S3M (fmt 2): gleichstufige Frequenz, gemessen am Original (60 Noten): Hz = floor(c2spd * 2^((n-48)/12)); Periode = 14318184/Hz in PK-Aufloesung */
/* Test: Periode ueber die ganzzahlige Hz-Frequenz zurueckfuehren (Rundungsrueckkopplung des Originals) */
static double hzq(double x){ static int m=-1; if(m<0){const char*e=getenv("XHZ"); m=e?atoi(e):0;} return m==1?floor(x+0.5):m==2?ceil(x):floor(x); }
static int qef(void){ static int m=-1; if(m<0){const char*e=getenv("XQ"); m=e?atoi(e):1;} return m; }
static double g_clk = 14318184.0;      /* 4 x Amiga clock: the period unit of the replayer; MOD uses the PAL clock (set in xplay_new) so that slide steps are ProTracker period units */
static int g_exact = 0;   /* DSM: slides keep the exact period, the step uses the exact rate */
static int qmod(void){ return g_clk == 14318184.0 && !g_exact && getenv("XNOQM") == NULL; }   /* MOD (PAL clock): slides keep the exact period like ProTracker / libopenmpt; the hz quantisation of the old tuning only with XMODNTSC */
static int g_qc = 0;
static int qper(int per){ int qc = g_qc;
    if (per <= 0) return per; double hz = hzq(g_clk * PK / per); if (hz <= 0) return per;
    double v = g_clk * PK / hz; return qc==1 ? (int)ceil(v) : qc==2 ? (int)(v+0.5) : (int)v; }
/* S3M: Rate = (c2spd * ST[halbton]) >> (16 - Oktave), ST = floor(2^(s/12) * 65536) -- gemessen an 58/60 Noten (ngp_calib_notes) */
static const uint32_t ST16[12] = {65536, 69432, 73561, 77935, 82570, 87480, 92681, 98193, 104031, 110217, 116771, 123715};
static int period_fine(const XSong *s, int note, uint32_t c2spd){
    if (s->fmt == 1 && s->pt_tuning == 3 && c2spd && note >= 0) {   /* DSM: libopenmpt's integer ST3 period (as for S3M) */
        static const uint32_t T3[12] = {1712,1616,1524,1440,1356,1280,1208,1140,1076,1016,960,907};
        int d = note / 12 - 4; uint64_t num = (uint64_t)8363 * T3[note % 12];
        uint64_t pp = d >= 0 ? num / ((uint64_t)c2spd << d) : (num << -d) / c2spd; if (pp < 1) pp = 1;
        return (int)(14318184.0 * PK * (double)pp / (8363.0 * 1712.0));
    }
    if (s->fmt == 1 && (s->pt_tuning == 2 || s->med) && getenv("XMODHZ") == NULL && getenv("XMODNTSC") == NULL && c2spd && note >= 0x18 && note < 0x18 + 84) {
        /* real MOD: the tuned ProTracker period of the note, as libopenmpt plays it (finetune table, quarter period steps) */
        int ft = 0; for (int i = 0; i < 16; i++) if (c2spd == ngp_finetune_c2spd_mod[i]) { ft = i; break; }
        int k = note - 0x18 - 12, oct = k >= 0 ? k / 12 : -1 - (-k - 1) / 12, n = k - oct * 12;      /* k = 0: C-1 (856) */
        double per = oct < 0 ? ngp_pt_tuned4[ft][n] * (double)(1 << -oct) / 4.0 : oct < 3 ? ngp_pt_tuned4[ft][oct * 12 + n] / 4.0 : ngp_pt_tuned4[ft][24 + n] / 4.0 / (double)(1 << (oct - 2));
        return (int)(g_clk * PK / (g_clk / 4.0 / per));
    }
    if (s->fmt == 1 && s->pt_tuning && getenv("XMODHZ") == NULL && getenv("XMODNTSC") == NULL && c2spd && note >= 0x18 && note < 0x18 + 84) {
        /* MOD (PAL): the real ProTracker period of the note (table, not the 12 tone equal temperament) at the tuning of the sample: hz = c2spd * 428 / period */
        double hz = (double)c2spd * 428.0 / ngp_pt_periods[note - 0x18];
        return (int)(g_clk * PK / hz);
    }
    if ((s->fmt == 2 || (s->fmt == 1 && getenv("XMODHZ") == NULL)) && c2spd && note >= 0) {
        int d = note / 12 - 4;
        uint64_t hz;
        if (s->fmt == 2 && s->pt_tuning) {   /* S3M: integer ST3 period table like libopenmpt */
            static const uint32_t T3[12] = {1712,1616,1524,1440,1356,1280,1208,1140,1076,1016,960,907};
            /* libopenmpt: period = 8363 * T / (c2spd << octave) as an integer (ST3 units), frequency = 8363 * 1712 / period */
            uint64_t num = (uint64_t)8363 * T3[note % 12];
            uint64_t pp = d >= 0 ? num / ((uint64_t)c2spd << d) : (num << -d) / c2spd;
            if (pp < 1) pp = 1;
            return (int)(14318184.0 * PK * (double)pp / (8363.0 * 1712.0));
        } else {
        uint64_t m = (uint64_t)c2spd * ST16[note % 12];
        hz = (16 - d >= 0) ? (m >> (16 - d)) : (m << (d - 16));
        }
        if (hz < 1) hz = 1;
        return (int)(14318184.0 * PK / (double)hz);
    }
    return (int)ngp_period_generic_k(note, c2spd, PK);
}   /* Periodenaufloesung: Original rechnet offenbar mit Nachkommaanteil (gemessen an ICEFRONT) */
#include <stdlib.h>
#include <string.h>

#define NCH 32

typedef struct { int n, cur, nextpos, ticks, spd, steps, started, init, first, hold, hold_arm, decay, vfac, vstep, pstep, padd, lin, venv, venvpos, vibenv, vibspd, vibdep, vibpos, vibval, arp_off, arp_n, arp_i; } SynS;   /* one MED synth script (see synth_init) */
typedef struct {
    int inst, smp, lastnote, d0, c2spd;
    int p74, p80, pD4, v44, vD8, vE8, pan5c;
    int m78, m7c, m84, m90, mb0, mcc;
    int vpos, vspd, vdep, tpos, tspd, tdep;
    int cnt164, arp16c, dcf, e0f, trig, start38;
    int eff, par;                    /* aktuelle Zelle */
    int rt;                          /* Instrumentwechsel bei dieser Note */
    int swap;                        /* Sample live tauschen (Note+Inst+3xx) */
    uint32_t len, ls, le; int loop;  /* Kopie der Sampledaten */
    const int8_t *data;
    int loop_row, loop_cnt, loop_ord, loop_g;     /* loop_ord: the order (chunk) of the loop start: a MED block of more than 64 lines is several orders */
    int is16, m168, mA4, mA8;
    int sd_on, sd_tick; XCell sd_cell;   /* S3M SDx: verzoegerte Zeile */
    const XSyn *sy; int sw_wave; SynS sx[2];  /* MED synth: volume script [0] and waveform script [1] (OctaMED instrument scripts) */
} Ch;

typedef struct { int on; int is16; double pos, step; const int8_t *data; uint32_t len, ls, le; int loop; int vol, pan; double volf; int hold; const XSmp *pend; unsigned gen; } Voice;   /* pend: MOD sample number without a note - latched, taken over when the current loop / sample ends */

int xplay_solo = -1;
unsigned long long xplay_mute = 0;   /* Bit n = Kanal n stumm (alle Formate) */
#define XFMT4(p) ((*(const XSong *const *)(p))->fmt == 4)
struct XPlayer {
    const XSong *s; int rate;
    Ch ch[NCH]; Voice v[NCH];
    int order, row, tick, speed, tempo; double tempof;   /* tempof: tempo as a fraction (0 = use tempo) */
    int started;                     /* the first tick has been rendered (real MOD: the first tick still runs at the start tempo, like libopenmpt) */
    int d_ord, d_row;                /* Anzeigeposition: Zeile, die gerade gespielt wird */
    float *scb; int scl; unsigned scn;   /* Scope-Ringpuffer je Kanal (scb[ch*scl + pos]) */
    int delay_cnt, in_delay;
    int jump_ord, jump_row, have_jump, loop_jump;
    uint8_t vis[1024][64];
    int gvol, fix_e8;
    int done; double acc;
    int lp; double lpa, lpl, lpr;    /* Paula-Tiefpass (A500: RC ca. 4,9 kHz): an/aus, Koeffizient, Zustand L/R */
    int has_opl; opl3_chip chip; uint8_t opl_on[9]; int opl_vol[9]; uint8_t opl_patch[9][12];   /* S3M AdLib channels: the OPL2 chip (one per player), which channels sound, the patch they play */
    int led, led_force; double lb0, lb1, lb2, la1, la2, lz[2][4];   /* A500 LED filter (E00 on / E01 off): 2-pole low-pass 3275 Hz, state per side: x1 x2 y1 y2 */
};

static int clampi(int v, int lo, int hi){ return v < lo ? lo : v > hi ? hi : v; }

static const int8_t synth_sin[64] = {0,12,25,37,49,60,71,81,90,98,106,112,117,122,125,126,127,126,125,122,117,112,106,98,90,81,71,60,49,37,25,12,0,-12,-25,-37,-49,-60,-71,-81,-90,-98,-106,-112,-117,-122,-125,-126,-127,-126,-125,-122,-117,-112,-106,-98,-90,-81,-71,-60,-49,-37,-25,-12};
/* MED synth / hybrid instrument: two scripts (volume table [0], waveform table [1]) run by one interpreter, a step every `spd` ticks.
 * Commands as OctaMED documents them (OpenMPT's Load_med / InstrumentSynth is the written-down reference): 00-40 set volume (volume script) / waveform number (waveform script),
 * F0 SPD step speed, F1 WAI wait, F2/F3 CHD/CHU volume (volume script) or pitch (waveform script) change speed, F4/F5 EN1/EN2 one-shot / looping volume envelope (a waveform as the curve)
 * or VBD/VBS vibrato depth / speed, F6 reset pitch (waveform script), F7 VWF vibrato waveform (waveform script), FA JWV/JWS jump the other script, FB HLT, FC ARP ... FD ARE arpeggio,
 * FE JMP, FF END; hold / decay of the instrument start a volume-script jump. */
static void synth_init(Ch *c, const XSyn *sy){
    c->sy = sy; c->sw_wave = -1;
    for (int i = 0; i < 2; i++) {
        SynS *t = &c->sx[i]; memset(t, 0, sizeof *t);
        t->spd = 1; t->vfac = 16384; t->arp_off = -1; t->venv = -1; t->vibenv = -1; t->hold = 255; t->first = i == 0 ? sy->vspd : sy->wspd;
        t->n = i == 0 ? sy->vn : sy->wn;
        if (t->n > 128) t->n = 128;
    }
    if (sy->hold) { c->sx[0].hold_arm = sy->hold; }
}
static int synth_env(const XSyn *sy, int env, int pos){
    if (env < 0 || env >= sy->nwf || !sy->wf[env] || pos < 0 || pos >= sy->wl[env]) return 0;
    return sy->wf[env][pos];
}
static int synth_event(Ch *c, int i){      /* one script command; returns 1 when it ends the step */
    const XSyn *sy = c->sy; SynS *t = &c->sx[i]; const uint8_t *tab = i == 0 ? sy->vtab : sy->wtab;
    int p = t->cur, b = tab[p], isv = i == 0;
    #define ARG() (p + 1 < t->n ? tab[++p] : (p++, 0))
    switch (b) {
    case 0xFF: case 0xFB: t->nextpos = 0xFFFF; return 1;
    case 0xFE: t->nextpos = ARG(); return 0;
    case 0xFD: break;
    case 0xFC: { int n = 0, first = p + 1; while (p + 1 < t->n) { int v = tab[++p]; if (v >= 0x80) break; n++; }
                 if (!n) break; t->arp_off = first; t->arp_n = n; t->arp_i = 0; t->nextpos = p + 1; return 1; }
    case 0xFA: { int tgt = ARG(); SynS *o = &c->sx[isv ? 1 : 0]; o->nextpos = tgt; o->ticks = 0; o->steps = 0; break; }
    case 0xF7: if (!isv) { t->vibenv = ARG(); t->venvpos = 0; } break;
    case 0xF6: if (!isv) { t->lin = 0; t->padd = 0; t->nextpos = p + 1; return 1; } break;
    case 0xF5: if (isv) { t->venv = (ARG() & 0x3F) | 0x80; t->venvpos = 0; } else t->vibspd = ARG(); break;
    case 0xF4: if (isv) { t->venv = ARG() & 0x3F; t->venvpos = 0; } else t->vibdep = ARG(); break;
    case 0xF3: if (isv) t->vstep = (int16_t)(ARG() * 256); else t->pstep = (int16_t)(ARG() * 4); break;
    case 0xF2: if (isv) t->vstep = (int16_t)(-(int)ARG() * 256); else t->pstep = (int16_t)(-(int)ARG() * 4); break;
    case 0xF1: { int a = ARG(); t->ticks = (a > 1 ? a : 1) - 1; t->nextpos = p + 1; return 1; }
    case 0xF0: t->spd = ARG(); break;
    default:
        if (isv) { if (b <= 64) { t->vfac = b * 256; t->nextpos = p + 1; return 1; } }
        else if (b < 0xF0) {
            if (b < sy->nwf && sy->wf[b] && b != c->sw_wave) {
                c->sw_wave = b; c->data = sy->wf[b]; c->len = (uint32_t)sy->wl[b]; c->ls = (uint32_t)sy->wls[b]; c->le = (uint32_t)sy->wle[b]; c->loop = sy->wloop[b]; c->is16 = 0; c->swap = 1;
            }
            t->nextpos = p + 1; return 1;
        }
        break;
    }
    #undef ARG
    t->nextpos = p + 1; return 0;
}
static void synth_script(Ch *c, int i){
    const XSyn *sy = c->sy; SynS *t = &c->sx[i];
    if (!t->started) { t->started = 1; t->spd = 1; t->steps = 0; t->init = 1; }
    if (t->hold != 255) { if (!t->hold--) t->nextpos = t->decay; }
    if (t->spd && !t->steps--) {
        t->steps = t->spd - 1;
        if (t->init) { t->init = 0; t->spd = t->first; t->steps = t->first ? t->first - 1 : 0; if (i == 0 && sy->hold) { t->hold = sy->hold; t->decay = sy->decay; } }   /* the first command of every script: SPD, then HLD */
        if (t->vstep) t->vfac = clampi(t->vfac + t->vstep, 0, 16384);
        if (t->pstep) t->padd -= t->pstep;
        if (t->venv >= 0) {
            t->vfac = clampi((synth_env(sy, t->venv & 0x7F, t->venvpos) + 128) * 64, 0, 16384);
            if (t->venvpos < 127) t->venvpos++; else if (t->venv & 0x80) t->venvpos = 0;
        }
        if (t->ticks) t->ticks--;
        else for (int guard = 0; guard < 12; guard++) {
            if (t->nextpos >= t->n) break;
            t->cur = t->nextpos;
            if (synth_event(c, i)) break;
        }
    }
    if (t->arp_off >= 0 && t->arp_n) { t->lin = 16 * (i == 0 ? sy->vtab : sy->wtab)[t->arp_off + t->arp_i]; t->arp_i = (t->arp_i + 1) % t->arp_n; }
    if (t->vibdep) {
        int off = t->vibpos / 16;
        t->vibval = t->vibenv < 0 ? synth_sin[(off * 2) % 64] : synth_env(sy, t->vibenv, off);
        t->vibpos = (t->vibpos + t->vibspd) % (32 * 16);
    }
}
/* the period of a synth note: the pitch change of the waveform script, the vibrato and the arpeggio (periods are 4 x Amiga, PK fixed point) */
static int synth_period(const Ch *c, int per){
    double pd = 0; int lin = 0;
    for (int i = 0; i < 2; i++) { const SynS *t = &c->sx[i]; pd += t->padd; lin += t->lin; if (t->vibdep) pd += t->vibval * t->vibdep / 64; }
    double r = per + pd * PK;
    if (lin) r *= pow(2.0, -lin / 192.0);
    return r < 1 ? 1 : (int)(r + 0.5);
}
static void synth_step(Ch *c){
    if (!c->sy) return;
    synth_script(c, 0); synth_script(c, 1);
}

/* ---- S3M AdLib (OPL2) channels: a note of an AdLib instrument is played by the OPL chip (Nuked-OPL3); the replayer's period / volume of the channel drive the chip each tick ---- */
static const uint8_t opl_mod_off[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
static void opl_w(XPlayer *p, unsigned reg, unsigned v){ OPL3_WriteRegBuffered(&p->chip, (uint16_t)reg, (uint8_t)v); }
static int opl_chan(const XPlayer *p, int chn){ return p->has_opl && chn < 64 ? (int)p->s->adlib_ch[chn] - 1 : -1; }
static void opl_level(XPlayer *p, int oc, int vol){          /* vol 0..64 (channel volume incl. the global one): the carrier level (and the modulator too when the two operators are added) */
    const uint8_t *pt = p->opl_patch[oc]; unsigned mo = opl_mod_off[oc], co = mo + 3;
    int cl = 63 - (63 - (pt[3] & 63)) * vol / 64; if (cl < 0) cl = 0; if (cl > 63) cl = 63;
    opl_w(p, 0x40 + co, (pt[3] & 0xC0) | (unsigned)cl);
    int ml = pt[2] & 63;
    if (pt[10] & 1) { ml = 63 - (63 - ml) * vol / 64; if (ml < 0) ml = 0; if (ml > 63) ml = 63; }
    opl_w(p, 0x40 + mo, (pt[2] & 0xC0) | (unsigned)ml);
    p->opl_vol[oc] = vol;
}
static void opl_freq(XPlayer *p, int oc, double hz, int key){     /* hz = the pitch of the note; the block is the lowest one that gives an F-number below 1024 */
    int blk = 0; double fn = 0;
    for (blk = 0; blk < 8; blk++) { fn = hz * (double)(1 << (20 - blk)) / 49716.0; if (fn < 1024.0) break; }
    if (blk > 7) { blk = 7; fn = 1023; }
    int f = (int)(fn + 0.5); if (f > 1023) f = 1023; if (f < 0) f = 0;
    opl_w(p, 0xA0 + oc, (unsigned)f & 0xFF);
    opl_w(p, 0xB0 + oc, (unsigned)(((f >> 8) & 3) | (blk << 2) | (key ? 0x20 : 0)));
}
static void opl_note_off(XPlayer *p, int chn){
    int oc = opl_chan(p, chn); if (oc < 0 || !p->opl_on[oc]) return;
    p->opl_on[oc] = 0;
    /* key off: the same F-number with the key bit clear (the release runs on) */
    opl_w(p, 0xB0 + oc, 0);
}
static void opl_note_on(XPlayer *p, int chn, Ch *c){
    int oc = opl_chan(p, chn); if (oc < 0) return;
    const XSmp *m = &p->s->smp[c->inst]; if (!m->is_adlib) return;
    const uint8_t *pt = m->adlib; unsigned mo = opl_mod_off[oc], co = mo + 3;
    opl_w(p, 0xB0 + oc, 0);                                      /* key off first so the envelope restarts */
    memcpy(p->opl_patch[oc], pt, 12);
    opl_w(p, 0x20 + mo, pt[0]); opl_w(p, 0x20 + co, pt[1]);
    opl_w(p, 0x60 + mo, pt[4]); opl_w(p, 0x60 + co, pt[5]);
    opl_w(p, 0x80 + mo, pt[6]); opl_w(p, 0x80 + co, pt[7]);
    opl_w(p, 0xE0 + mo, pt[8]); opl_w(p, 0xE0 + co, pt[9]);
    opl_w(p, 0xC0 + oc, (pt[10] & 0x0F) | 0x30);                 /* feedback + connection; both outputs on (OPL3 stereo bits, harmless in OPL2 mode) */
    p->opl_on[oc] = 1;
    opl_level(p, oc, 0);                                         /* the real level follows in the same tick (opl_update) */
}
static void opl_update(XPlayer *p, int chn, Ch *c){              /* once per tick, after the effects: pitch and volume of a sounding AdLib channel */
    int oc = opl_chan(p, chn); if (oc < 0 || !p->opl_on[oc]) return;
    int vol = (int)((double)c->v44 * p->gvol / 255.0 + 0.5); if (vol > 64) vol = 64; if (vol < 0) vol = 0;
    if (vol != p->opl_vol[oc]) opl_level(p, oc, vol);
    if (c->p74 > 0) opl_freq(p, oc, (g_clk * PK / c->p74) / 32.0, 1);
}

static void trigger_note(XPlayer *p, int chn, Ch *c, const XCell *x){
    const XSong *s = p->s; int note;
    if (x->note == 0x7f && c->inst) { opl_note_off(p, chn); p->v[chn].on = 0; c->vD8 = 0; c->vE8 = 0; c->trig = 0; return; }
    int inst_ok = x->inst && x->inst <= s->nsmp;
    c->rt = inst_ok;
    { static int xl=-1; if(xl<0) xl=getenv("XLIVE")!=NULL; c->swap = xl && s->fmt == 1 && inst_ok && x->note && (x->eff == 3 || x->eff == 5); }
    int keepold = (getenv("XRT2") || s->pt_tuning == 2) && s->fmt == 1 && (x->eff == 3 || x->eff == 5) && inst_ok && c->inst;   /* MOD: a new sample with a tone portamento is only latched */
    if (inst_ok) { note = x->note ? x->note : c->lastnote; if (!keepold) c->inst = x->inst; }
    else note = x->note;
    if (!c->inst || !note || note >= 0x7f) return;
    { static int ni=-1; if(ni<0) ni=getenv("XNOINS")==NULL;
      if (ni && (s->fmt == 1 || s->s3m_ni) && inst_ok && !x->note && c->smp) {          /* an instrument number without a note: the volume is reset, the sample is not restarted (MOD, and Scream Tracker 3 modules) */
          const XSmp *m0 = &s->smp[c->inst];
          if (m0->vol <= s->maxvol) c->vD8 = c->v44 = m0->vol;
          c->vE8 = c->v44; if (s->fmt == 1 && s->pt_tuning == 2 && m0 != &s->smp[c->smp]) {
              Voice *vv = &p->v[chn]; vv->pend = m0;
              if (!vv->on && m0->loop && m0->len) {   /* the old sample has ended: the latched one's repeat part starts at once */
                  const XSmp *q = m0; vv->pend = NULL; vv->is16 = q->is16; vv->data = q->data; vv->len = q->len; vv->ls = q->ls; vv->le = q->le > q->len ? q->len : q->le; vv->loop = q->loop; vv->pos = 0; vv->on = 1; vv->gen++;   /* measured: the new sample starts from its beginning here, at a loop end from its loop start */
              }
          } else p->v[chn].pend = NULL;
          return; } }
    const XSmp *m = &s->smp[c->inst];
    c->smp = c->inst;
    if (m->syn) { if (!(x->eff == 3 || x->eff == 5) || !c->sy) synth_init(c, m->syn); } else c->sy = NULL;
    int octsh = s->med ? m->octbase : 0; const XSmp *mq = m;                    /* MED multi-octave sample: the part and the transposition follow the note */
    if (m->noct) {
        int rel = (x->note ? x->note : c->lastnote) - 36 + m->octbase, oc;
        if (rel < 0) rel = -rel % 12;
        oc = rel / 12; if (oc > 7) oc = 7;
        mq = &m->oct[m->octmap[oc]]; octsh = m->octbase + m->octtr[oc];
    }
    if (m->noct && !inst_ok) { c->len = mq->len; c->ls = mq->ls; c->le = mq->le; c->loop = mq->loop; c->data = mq->data; c->is16 = mq->is16; }
    if (inst_ok) {
        { const XSmp *mv = keepold ? &s->smp[x->inst] : m; if (mv->vol <= s->maxvol) c->vD8 = c->v44 = mv->vol; }
        c->c2spd = m->c2spd;
        c->len = mq->len; c->ls = mq->ls; c->le = mq->le; c->loop = mq->loop; c->data = mq->data; c->is16 = mq->is16;
        c->cnt164 = 0; c->m168 = 0;
    }
    if (s->med && x->note) {     /* libopenmpt wraps the high notes of an instrument down by octaves (note map of the instrument) */
        int real = note + 13 + m->octbase, offs = 61 + (s->med == 2 ? 36 : 24);
        if (real >= offs) octsh -= (real - offs + 12) / 12 * 12;
    }
    c->d0 = octsh;                                /* (a multi-octave sample shifts the note) */
    c->lastnote = note;
    c->vE8 = c->v44;
    int per = period_fine(p->s, note + c->d0, keepold && s->pt_tuning == 2 ? s->smp[x->inst].c2spd : c->c2spd);   /* the target period follows the finetune of the latched sample */
    { static int tn=-1; if(tn<0) tn=getenv("XNOTPN")==NULL;
      if (tn && s->fmt == 1 && (x->eff == 3 || x->eff == 5) && c->pD4 && p->v[chn].on) { c->p80 = per; c->p74 = c->pD4; }
      else c->p80 = c->pD4 = per; }
    c->trig = 1; c->start38 = 0; p->v[chn].pend = (keepold && x->inst != c->smp && s->pt_tuning == 2) ? &s->smp[x->inst] : NULL;
    if (!(c->mb0 & 0x80)) c->tpos = 0;
    { static int xv=-1; if(xv<0){const char*e=getenv("XV"); xv=e?atoi(e):0;} static int nv=-1; if(nv<0) nv=getenv("XNOVR")==NULL;
      int keep = nv && s->fmt == 1 && (x->eff == 3 || x->eff == 5);
      if (!(c->mb0 & 0x08) && !((xv&1) && p->s->fmt==2) && !keep) c->vpos = 0; }
}

/* 0x38e83 */
static void volslide(XPlayer *p, Ch *c, int par, int tick){
    if (!par || !tick) return;
    int hi = par >> 4, lo = par & 15;
    if (hi == 0 || lo == 0) c->vD8 = c->v44 + hi - lo;
    c->vD8 = clampi(c->vD8, 0, p->s->maxvol);
}
/* 0x38a79 */
static void vib_step(Ch *c, int tick, int p_is_mod){
    int d = (p_is_mod ? ngp_vibrato_delta_mod : ngp_vibrato_delta)((int8_t)c->vpos, c->mb0 & 3, c->vdep);
    { static int nv=-1; if(nv<0) nv=getenv("XNOVIB")!=NULL; if(nv) d=0; }
    c->p74 = c->pD4 + d * PK;
    if (tick) c->vpos = (int8_t)(c->vpos + c->vspd);
}
/* 0x38b9c */
static void trem_step(XPlayer *p, Ch *c, int tick){
    int idx = (c->tpos >> 2) & 0x1f, wf = (c->mb0 >> 4) & 3, v;
    if (wf == 0) v = ngp_vib_sine[idx];
    else if (wf == 1) { v = idx << 3; if (c->tpos < 0) v = 255 - v; }
    else v = 255;
    int d = (v * c->tdep) >> 6;
    if (c->tpos >= 0) c->v44 = clampi(c->vD8 + d, -999999, p->s->maxvol);
    else c->v44 = c->vD8 - d < 0 ? 0 : c->vD8 - d;
    if (tick) c->tpos += c->tspd;
}

static void e_sub(XPlayer *p, int chn, Ch *c, int par, int tick){
    int h = par >> 4, x = par & 15, mx = p->s->maxvol;
    switch (h) {
    case 0: if (!tick && p->s->fmt == 1) p->led = !(x & 1); break;   /* MOD E00 = LED filter on, E01 = off */
    case 1: if (!tick) c->pD4 -= (x << 2) * PK; break;
    case 2: if (!tick) c->pD4 += (x << 2) * PK; break;
    case 4: c->mb0 = (c->mb0 & 0xf0) | x; break;
    case 5: if (p->s->fmt == 1 && p->s->pt_tuning == 3) break;   /* DSM: no finetune command in libopenmpt */
        c->c2spd = (p->s->fmt == 1 && (p->s->pt_tuning == 2 || p->s->med)) ? ngp_finetune_c2spd_mod[x] : ngp_finetune_c2spd[x];
            c->pD4 = period_fine(p->s, c->lastnote + c->d0, c->c2spd); break;
    case 7: c->mb0 = (c->mb0 & 0x0f) | (x << 4); break;
    case 8: c->pan5c = ngp_pan_tab[x]; break;   /* gemessen: S8x setzt echten Pan */
    case 9: if (x) { if (c->cnt164 == 0) { c->trig = 1; c->cnt164 = x; } c->cnt164--; } break;
    case 10: if (!tick) { if (!x) x = c->m90 >> 4; else c->m90 = (c->m90 & 15) + (x << 4);
                          c->vD8 = clampi(c->vD8 + x, -99999, mx); } break;
    case 11: if (!tick) { if (!x) x = c->m90 & 15; else c->m90 = (c->m90 & 0xf0) + x;
                          c->vD8 -= x; if (c->vD8 < 0) c->vD8 = 0; } break;
    case 12: if (tick >= x) p->v[chn].on = 0; break;
    case 13: if (p->s->fmt == 2) break;   /* S3M SDx: in do_tick behandelt (gemessen) */
             if (tick == x) { c->trig = 1; c->vE8 = c->vD8; } else c->trig = 0; break;
    case 14: if (!tick && !p->in_delay) p->delay_cnt = x + 1; break;
    default: break;
    }
}


/* S3M D (0x38F7D): Speicher +0x84, schnelle Slides per Flag */
static void dslide(XPlayer *p, Ch *c, int par, int tick){
    if (par) c->m84 = par; else par = c->m84;
    int lo = par & 15, hi = par >> 4, fast = (p->s->fast & 0x40) != 0;
    if (lo == 0) { if (tick || fast) c->vD8 += hi; }
    else if (hi == 0) { if (tick || fast) c->vD8 -= lo; }
    else if (lo == 15 && !tick) { c->vD8 += hi ? hi : 15; }
    else if (hi == 15 && !tick) { c->vD8 -= lo ? lo : 15; }
    c->vD8 = clampi(c->vD8, 0, p->s->maxvol);
}
/* S3M I (0x395C9) */
static void tremor(Ch *c, int par){
    int on = (par >> 4) + 1, off = (par & 15) + 1;
    c->m168 %= (on + off);
    c->v44 = (c->m168 < on) ? c->vD8 : 0;
    c->m168++;
}
/* S3M Q (0x3966E) */
static void retrig_q(XPlayer *p, Ch *c, int par, int tick){
    int hi = par >> 4, lo = par & 15;
    if (lo) { c->mA8 = hi; c->mA4 = lo; }
    if (hi) c->mA8 = hi;
    if (c->mA4 > 0) {
        if (c->cnt164 == 0) {
            c->trig = 1; c->cnt164 = c->mA4;
            if (tick) {
                switch (c->mA8) {
                case 1: case 2: case 3: case 4: case 5: c->vD8 -= 1 << (c->mA8 - 1); break;
                case 6: c->vD8 = (c->vD8 * 2) / 3; break;
                case 7: c->vD8 >>= 1; break;
                case 9: case 10: case 11: case 12: case 13: c->vD8 += 1 << (c->mA8 - 9); break;
                case 14: c->vD8 = (c->vD8 * 3) / 2; break;
                case 15: c->vD8 <<= 1; break;
                default: break;
                }
                c->vD8 = clampi(c->vD8, 0, 0x40);
            }
        }
        c->cnt164--;
    }
}

/* 669 (Composer / UNIS): slides run in Hz per tick, not in period steps. Period and frequency are linked by
 * Hz = 14318184 * PK / period (see v->step). */
static int hz_shift(int per, double dhz){
    if (per <= 0) return per;
    double hz = 14318184.0 * PK / per + dhz;
    if (hz < 50.0) hz = 50.0;
    if (hz > 64000.0) hz = 64000.0;
    return (int)(14318184.0 * PK / hz);
}

static void do_effect(XPlayer *p, int chn, Ch *c, int tick){
    int e = c->eff, par = c->par, mx = p->s->maxvol;
    c->dcf = c->e0f = 0;
    c->arp16c = c->lastnote;
    /* Phase 1 */
    switch (e) {
    case 0x0A: if (par) c->m84 = par; else par = c->m84;
               volslide(p, c, par, tick); c->vE8 = c->vD8; par = c->par; break;
    case 0x08: if (!tick && p->s->fmt == 1 && p->s->pt_tuning == 3) c->pan5c = par; break;   /* DSM: set panning (the loader scales 0..0x80 to 0..255) */
    case 0x0C: { int v = par > mx ? mx : par; c->vD8 = c->vE8 = v; } break;
    case 0x0E: e_sub(p, chn, c, par, tick); break;
    case 0x0F: if (!tick && !p->in_delay && par) { if (par < 0x20 || (par == 0x20 && !(p->s->fmt == 1 && (p->s->pt_tuning == 1 || p->s->pt_tuning == 2)))) p->speed = par;   /* MTM and MOD (ProTracker, libopenmpt): 0x20 is already a tempo */ else { p->tempo = par; p->tempof = 0; } } break;
    case 0x10: if (!tick && !p->in_delay && (par & 0x7f)) p->speed = par & 0x7f; break;
    case 0x11: case 0x17: case 0x18: dslide(p, c, par, tick); c->vE8 = c->vD8; break;
    case 0x16: if (!tick && !p->in_delay && par >= 0x20) { p->tempo = par; p->tempof = 0; } break;
    case 0x1C: if (!tick && !p->in_delay) { p->tempo = 256 + par; p->tempof = 0; } break;      /* MED: a tempo of 256..511 BPM */
    case 0x1D: if (!tick && !p->in_delay) { p->tempo = 512 + par; p->tempof = 0; } break;      /* MED: a tempo of 512..767 BPM */
    case 0x1E: if (!tick && !p->in_delay) { p->tempo = 768 + par; p->tempof = 0; } break;      /* MED: a tempo of 768 BPM and more (up to 1023) */
    case 0x1B: if (!tick && !p->in_delay && par >= 0x10) { p->tempo = par * 2; p->tempof = 0; } break;      /* MED: a tempo above 255 (BPM mode: up to 510), the value is half of the BPM */
    case 0x1A: if (!tick) p->gvol = par > 255 ? 255 : par; break;
    case 0x24: break;   /* gemessen: Zxx hat im Original keine Wirkung */
    default: break;
    }
    /* Phase 2: nur mit Instrument und Sample */
    if (!c->inst || !c->smp) goto fin;
    switch (e) {
    case 0:
        if (par) {
            int k = tick % 3;
            if (k == 1) c->arp16c += par >> 4; else if (k == 2) c->arp16c += par & 15;
            c->p74 = period_fine(p->s, c->arp16c + c->d0, c->c2spd); c->dcf = 1;
        } break;
    case 1: if (par) c->m78 = par << 2; if (tick) { if (qmod() && p->s->fmt == 1) c->pD4 = qper(c->pD4); c->pD4 -= c->m78 * PK; } break;
    case 2: if (par) c->m78 = par << 2; if (tick) { if (qmod() && p->s->fmt == 1) c->pD4 = qper(c->pD4); c->pD4 += c->m78 * PK; } break;
    case 3: if (!(p->s->fmt == 1 && getenv("XRT") && c->rt && !p->v[chn].on)) c->trig = 0; if (par) c->m7c = par << 2;
            if (!tick && p->s->fmt == 1 && getenv("XTPR")) c->p74 = c->pD4;
            if (tick || (p->s->fmt == 1 && getenv("XTP0"))) { c->p74 = c->pD4 = ngp_tporta_normal((p->s->fmt == 2 || (qmod() && p->s->fmt == 1)) ? qper(c->p74) : c->p74, c->p80, c->m7c * PK); }
            c->dcf = 1; break;
    case 4: if (par & 15) c->vdep = par & 15; if (par & 0xf0) c->vspd = (par & 0xf0) >> 2;
            vib_step(c, tick, p->s->fmt == 1 && p->s->pt_tuning == 2); c->dcf = 1; break;
    case 5: if (!(p->s->fmt == 1 && getenv("XRT") && c->rt && !p->v[chn].on)) c->trig = 0;
            if (!tick && p->s->fmt == 1 && getenv("XTPR")) c->p74 = c->pD4;
            if (tick || (p->s->fmt == 1 && getenv("XTP0"))) { c->p74 = c->pD4 = ngp_tporta_normal((p->s->fmt == 2 || (qmod() && p->s->fmt == 1)) ? qper(c->p74) : c->p74, c->p80, c->m7c * PK); }
            volslide(p, c, par, tick); c->dcf = 1; c->vE8 = c->vD8; break;
    case 6: vib_step(c, tick, p->s->fmt == 1 && p->s->pt_tuning == 2); volslide(p, c, par, tick); c->dcf = 1; c->vE8 = c->vD8; break;
    case 7: if (par & 15) c->tdep = par & 15; if (par & 0xf0) c->tspd = (par & 0xf0) >> 2;
            trem_step(p, c, tick); c->e0f = 1; break;
    case 0x12: if (par) c->m78 = par; else par = c->m78;
               { int hi = par >> 4, lo = par & 15; if (qef() && p->s->fmt == 2 && (tick || hi >= 14)) c->pD4 = qper(c->pD4);
                 if (hi == 15) { if (!tick) c->pD4 += (lo << 2) * PK; }
                 else if (hi == 14) { if (!tick) c->pD4 += lo * PK; }
                 else if (tick) c->pD4 += (par << 2) * PK; } break;
    case 0x13: if (par) c->m78 = par; else par = c->m78;
               { int hi = par >> 4, lo = par & 15; if (qef() && p->s->fmt == 2 && (tick || hi >= 14)) c->pD4 = qper(c->pD4);
                 if (hi == 15) { if (!tick) c->pD4 -= (lo << 2) * PK; }
                 else if (hi == 14) { if (!tick) c->pD4 -= lo * PK; }
                 else if (tick) c->pD4 -= (par << 2) * PK; } break;
    case 0x14: tremor(c, par); c->e0f = 1; break;
    case 0x15: retrig_q(p, c, par, tick); break;
    case 0x17: vib_step(c, tick, p->s->fmt == 1 && p->s->pt_tuning == 2); c->dcf = 1; break;
    case 0x18: c->trig = 0;
               if (tick || (p->s->fmt == 1 && getenv("XTP0"))) { c->p74 = c->pD4 = ngp_tporta_normal((p->s->fmt == 2 || (qmod() && p->s->fmt == 1)) ? qper(c->p74) : c->p74, c->p80, c->m7c * PK); }
               c->dcf = 1; break;
    case 0x30: c->pD4 = hz_shift(c->pD4, par * 80.0); break;                          /* 669 slide up, every tick */
    case 0x31: c->pD4 = hz_shift(c->pD4, -par * 80.0); break;                         /* 669 slide down */
    case 0x32: c->trig = 0;                                                            /* 669 slide to the note on the line */
               { int cur = c->p74 > 0 ? c->p74 : c->pD4;
                 if (c->p80 > 0 && cur > 0) {
                     double K = 14318184.0 * PK, ch = K / cur, th = K / c->p80, st = par * 40.0;
                     if (ch < th) { ch += st; if (ch > th) ch = th; } else if (ch > th) { ch -= st; if (ch < th) ch = th; }
                     c->p74 = c->pD4 = (int)(K / ch);
                 } }
               c->dcf = 1; break;
    case 0x33: c->p74 = hz_shift(c->pD4, par * 80.0); c->dcf = 1; break;              /* 669 frequency adjust (constant offset) */
    case 0x34: c->p74 = (tick & 1) ? hz_shift(c->pD4, par * 668.0) : c->pD4; c->dcf = 1; break;   /* 669 vibrato: two-state wobble */
    case 9: if (par) c->mcc = par << 8;
            { uint32_t off = (uint32_t)c->mcc;
              if (p->s->fmt == 1 && p->s->pt_tuning == 1 && c->loop && c->le > c->ls && off >= c->le) off = (off - c->ls) % (c->le - c->ls) + c->ls;      /* MTM (libopenmpt): an offset beyond the loop end wraps around in the loop */
              if (p->s->med && (off >= (uint32_t)c->len || (c->loop && off >= (uint32_t)c->le))) off = c->loop ? c->ls : 0;      /* MED (libopenmpt): an offset beyond the sample or the loop end starts at the loop start */
              c->start38 = (int)(off > c->len ? c->len : off); } break;
    default: break;
    }
fin:
    if (!c->e0f) c->v44 = c->vD8;
    if (!c->dcf) c->p74 = c->pD4;
}

static int final_vol(int v44, int maxv, int gvol){
    int t = (v44 * 0x40) >> 3; t = (t * 0x10000) >> 16; t *= gvol; int u = t >> 7; u *= 128;
    return (u / maxv) >> 3;
}

static int xlive_on(void){ static int x=-1; if(x<0) x=getenv("XLIVE")!=NULL; return x; }
static void voice_update(XPlayer *p, int chn){
    Ch *c = &p->ch[chn]; Voice *v = &p->v[chn];
    if (c->trig && !c->len && p->has_opl && opl_chan(p, chn) >= 0 && c->inst && p->s->smp[c->inst].is_adlib) { c->trig = 0; opl_note_on(p, chn, c); }
    if (c->trig && c->len) {
        c->trig = 0;
        v->on = 1; v->is16 = c->is16; v->data = c->data; v->len = c->len; v->ls = c->ls;
        v->le = c->le > c->len ? c->len : c->le; v->loop = c->loop;
        v->pos = c->start38; v->gen++;
        if (v->pos >= v->len) v->on = 0;
        v->hold = 0; c->swap = 0;
    } else if (c->swap) {
        c->swap = 0;
        v->is16 = c->is16; v->data = c->data; v->len = c->len; v->ls = c->ls;
        v->le = c->le > c->len ? c->len : c->le; v->loop = c->loop;
        if (v->hold && v->pos < v->len) { v->on = 1; v->hold = 0; }
    }
    { static int fv=-1; if(fv<0){const char*e=getenv("XFV"); fv=e?atoi(e):2;}
      double ex = (double)c->v44 * p->gvol / p->s->maxvol; if (c->sy) ex = ex * c->sx[0].vfac / 16384.0 * c->sx[1].vfac / 16384.0; if (ex > 255) ex = 255; if (ex < 0) ex = 0;
      int old = clampi(final_vol(c->v44, p->s->maxvol, p->gvol), 0, 255);
      if (fv == 1) { v->vol = (int)(ex + 0.5); v->volf = v->vol; }
      else if (fv == 2) { v->volf = ex; v->vol = (int)(ex + 0.5); }
      else if (fv == 3) { v->vol = (int)ex; v->volf = v->vol; }
      else { v->vol = old; v->volf = old; } }
    v->pan = clampi(c->pan5c, 0, 255);
    if (p->has_opl) opl_update(p, chn, c);
    int pe = c->p74; if (c->sy) pe = synth_period(c, pe);
    v->step = pe > 0 ? ((p->s->fmt == 2 && p->s->pt_tuning) || (p->s->fmt == 1 && p->s->pt_tuning == 3) ? g_clk * PK / pe : hzq(g_clk * PK / pe)) / p->rate : 0.0;   /* S3M (ST3 table): exact rate like libopenmpt */
}

XPlayer *xplay_new(const XSong *s, int rate){
    if (s->fmt == 4) return (XPlayer *)xxm_new(s, rate);
    XPlayer *p = calloc(1, sizeof *p);
    { const char*e=getenv("XQC"); g_qc = e ? atoi(e) : (s->fmt == 1 ? 2 : 0); }
    g_exact = (s->fmt == 1 && s->pt_tuning == 3);
    g_clk = (s->fmt == 1 && s->pt_tuning == 2 && !getenv("XMODNTSC") && !getenv("XMODHZ")) ? 14187579.6 : 14318184.0;
    if (s->med && !getenv("XMEDNTSC")) g_clk = 14187579.6;     /* OctaMED: PAL Amiga clock (4 x 3546894.9), as libopenmpt plays MED */     /* MOD: PAL clock (4 x 3546894.9) */
    p->s = s; p->rate = rate; p->speed = s->speed; p->tempo = s->tempo; p->tempof = s->tempo_exact; p->gvol = s->gvol ? s->gvol : 255;
    for (int i = 0; i < NCH; i++) p->ch[i].pan5c = (s->fmt == 1 && s->chpan[i] < 0) ? ((i % 4 == 0 || i % 4 == 3) ? 60 : 195) : (s->chpan[i] >= 0 ? s->chpan[i] : 128);
    if (s->has_adlib) { p->has_opl = 1; OPL3_Reset(&p->chip, (uint32_t)rate); opl_w(p, 1, 0x20); opl_w(p, 0xBD, 0); }
    p->tick = 0; p->acc = 0;
    p->lp = (s->fmt == 1 && s->amiga) ? 1 : 0;
    if (getenv("XLP")) p->lp = atoi(getenv("XLP")) ? (s->fmt == 1) : 0;   /* XLP=0 off, XLP=1 force on (MOD/MED family) */
    p->lpa = 1.0 - exp(-6.283185307179586 * 4900.0 / rate);
    { double w0 = 6.283185307179586 * 3275.0 / rate, al = sin(w0) / (2.0 * 0.7071067811865476), co = cos(w0), a0 = 1.0 + al;
      p->lb0 = (1.0 - co) / 2.0 / a0; p->lb1 = (1.0 - co) / a0; p->lb2 = p->lb0; p->la1 = -2.0 * co / a0; p->la2 = (1.0 - al) / a0;
      p->led = 0; { const char *e = getenv("XLED"); p->led_force = e ? atoi(e) : 0; } }
    return p;
}
void xplay_free(XPlayer *p){ if (XFMT4(p)) { xxm_free((XXPlayer *)p); return; } free(p); }
int xxm_pos(const void *p, int *ord, int *row);
void xxm_set_scope(void *p, float *buf, int len);
unsigned xxm_scope_pos(const void *p);
void xplay_set_scope(XPlayer *p, float *buf, int len){ if (XFMT4(p)) { xxm_set_scope(p, buf, len); return; } p->scb = buf; p->scl = len; p->scn = 0; }
int xxm_chan_pan(const void *p, int ch);
int xplay_chan_pan(const XPlayer *p, int ch){ if (XFMT4(p)) return xxm_chan_pan(p, ch); return p->v[ch].pan; }
unsigned xplay_scope_pos(const XPlayer *p){ if (XFMT4(p)) return xxm_scope_pos(p); return p->scn; }
int xplay_pos(const XPlayer *p, int *ord, int *row){ if (XFMT4(p)) return xxm_pos(p, ord, row); *ord = p->d_ord; *row = p->d_row; return 0; }
int xplay_order(const XPlayer *p){ if (XFMT4(p)) return xxm_order((const XXPlayer *)p); return p->order; }

static void skip_markers(XPlayer *p){
    const XSong *s = p->s;
    while (p->order < s->nord && s->orders[p->order] >= 0xFE) {
        if (s->orders[p->order] == 0xFF) { p->done = 1; return; }
        p->order++; p->row = 0;
    }
    if (p->order >= s->nord) p->done = 1;
}

static void do_tick(XPlayer *p){
    const XSong *s = p->s;
    if (p->tick == 0 && !p->in_delay) {
        skip_markers(p);
        if (p->done) return;
        int pat = s->orders[p->order];
        if (p->vis[p->order][p->row] && !p->loop_jump) { p->done = 1; return; }
        p->vis[p->order][p->row] = 1; p->loop_jump = 0;
        p->d_ord = p->order; p->d_row = p->row;
        for (int i = 0; i < s->nch; i++) {
            static const XCell empty = {0};
            const XCell *x = pat < s->npat ? &s->pat[((size_t)pat*64 + p->row)*s->nch + i] : &empty;
            Ch *c = &p->ch[i];
            c->eff = x->eff; c->par = x->par;
            c->sd_on = 0;
            if (s->fmt == 2 && x->eff == 0x0E && (x->par >> 4) == 13) {
                /* gemessen (ngp_calib_sd): Note, Instrument und Volumenspalte erst bei Tick x (1..speed-1); sonst verloren */
                c->sd_on = 1; c->sd_tick = x->par & 15; c->sd_cell = *x;
                continue;
            }
            trigger_note(p, i, c, x);
            if (x->vol1 && x->vol1 - 1 <= s->maxvol) c->vD8 = c->v44 = c->vE8 = x->vol1 - 1;   /* Volumenspalte, Tick 0 (0x3A9F1) */
        }
    }
    for (int i = 0; i < s->nch; i++) {
        Ch *c = &p->ch[i];
        if (c->sd_on && p->tick > 0 && p->tick == c->sd_tick && !p->in_delay) {
            c->sd_on = 0;
            trigger_note(p, i, c, &c->sd_cell);
            if (c->sd_cell.vol1 && c->sd_cell.vol1 - 1 <= s->maxvol) c->vD8 = c->v44 = c->vE8 = c->sd_cell.vol1 - 1;
        }
        do_effect(p, i, c, p->tick); synth_step(c); voice_update(p, i);
    }
}

static void advance(XPlayer *p){
    const XSong *s = p->s; p->tick++;
    if (p->tick < p->speed) return;
    p->tick = 0;
    if (p->delay_cnt > 0) { p->delay_cnt--; if (p->delay_cnt > 0) { p->in_delay = 1; return; } }
    p->in_delay = 0;
    int pat = s->orders[p->order], jo = -1, jr = -1, loopto = -1, loop_ord_to = -1;
    for (int i = 0; pat < s->npat && i < s->nch; i++) {
        const XCell *x = &s->pat[((size_t)pat*64 + p->row)*s->nch + i];
        Ch *c = &p->ch[i];
        if (x->eff == 0x0B) { jo = x->par; if (jr < 0) jr = 0; }
        else if (x->eff == 0x0D) { jr = (x->par >> 4) * 10 + (x->par & 15); if (jo < 0) jo = p->order + 1 + (s->prem ? s->prem[pat] : 0); }
        else if (x->eff == 0x0E && (x->par >> 4) == 6) {
            int n = x->par & 15;
            int fo = p->order; if (s->prem) while (fo > 0 && s->prem[s->orders[fo - 1]] == s->prem[s->orders[fo]] + 1) fo--;      /* first chunk of the block (a MED block of more than 64 lines is several orders) */
            if (!n) { c->loop_row = p->row; c->loop_ord = p->order; c->loop_g = (p->order - fo) * 64 + p->row; }
            else { if (c->loop_cnt == 0) c->loop_cnt = n; else c->loop_cnt--;
                   if (c->loop_cnt > 0) {
                       if (s->prem) { /* libopenmpt: the loop row counts in the whole block, and a channel that never set one loops to the start of the block */
                           int to = fo + c->loop_g / 64; loopto = c->loop_g % 64; if (to < p->order) loop_ord_to = to; else if (to > p->order) loopto = c->loop_row; }
                       else loopto = c->loop_row; } }
        }
    }
    if (loopto >= 0 && (jo < 0 || s->fmt == 2)) {      /* S3M: a pattern loop that jumps wins over a break or jump on the same row (libopenmpt: edge_-_abraham.s3m, SB3 and C16 on row 63) */
        /* E6x pattern loop: the rows of the loop are meant to be played again, so forget that they were visited
         * (otherwise the song-end detection takes the repeat for a loop of the whole song and stops after the first pass) */
        if (loop_ord_to >= 0) {          /* the loop runs over several chunks of one block: forget them all, go back to the first */
            for (int r = loopto; r < 64; r++) p->vis[loop_ord_to][r] = 0;
            for (int o = loop_ord_to + 1; o < p->order; o++) for (int r = 0; r < 64; r++) p->vis[o][r] = 0;
            for (int r = 0; r <= p->row && r < 64; r++) p->vis[p->order][r] = 0;
            p->order = loop_ord_to;
        } else
        for (int r = loopto; r <= p->row && r < 64; r++) p->vis[p->order][r] = 0;
        p->row = loopto; p->loop_jump = 1; return;
    }
    if (jo >= 0) { p->order = jo; p->row = jr < 0 ? 0 : jr; }
    else if (++p->row >= (s->plen && s->plen[s->orders[p->order]] ? s->plen[s->orders[p->order]] : 64)) { p->row = 0; p->order++; }
    if (p->row >= 64) p->row = 0;
    if (p->order >= s->nord) { p->done = 1; }
    else skip_markers(p);
}

static double xpos_t = 0;
/* Interpolation (XINT env: 0 = linear, 1 = cubic, 2 = 8-tap windowed sinc) */
static int g_int = -1;
static float sinc_tab[257][8];
static void interp_init(void) {
    const char *e = getenv("XINT"); g_int = e ? atoi(e) : 0;
    for (int f = 0; f <= 256; f++) {
        double fr = f / 256.0, sum = 0, w[8];
        for (int k = 0; k < 8; k++) {
            double x = (k - 3) - fr, sc = fabs(x) < 1e-9 ? 1.0 : sin(3.141592653589793 * x) / (3.141592653589793 * x);
            double hw = 0.5 + 0.5 * cos(3.141592653589793 * x / 4.0);   /* Hann window over +-4 samples */
            w[k] = sc * hw; sum += w[k];
        }
        for (int k = 0; k < 8; k++) sinc_tab[f][k] = (float)(w[k] / sum);
    }
}
static inline double smp_at(const Voice *v, int64_t i) {
    if (v->loop && v->le > v->ls && i >= (int64_t)v->le) i = v->ls + (i - v->le) % (v->le - v->ls);
    if (i < 0) i = 0;
    if (i >= (int64_t)v->len) i = (int64_t)v->len - 1;
    if (i < 0) return 0;
    return v->is16 ? ((const int16_t *)v->data)[i] / 32768.0 : v->data[i] / 128.0;
}
int xplay_render(XPlayer *p, int16_t *out, int n){
    if (g_int < 0) interp_init();
    if (XFMT4(p)) return xxm_render((XXPlayer *)p, out, n);
    int done_frames = 0;
    const XSong *s = p->s;
    double master = 96.0 / 256.0;      /* gemessen am Original (Kalibrier-MOD, 4 Kanaele): fester Gain je Kanal */
    if (s->mixgain > 0) master *= s->mixgain;   /* S3M: Pre-Amp aus dem Master-Volume wie libopenmpt */
    while (done_frames < n) {
        if (p->done) break;
        if (p->acc <= 0) {
            { static int xp=-1; if(xp<0) xp=getenv("XPOS")!=NULL; if(xp && p->tick==0) fprintf(stderr,"POS %.2f %d %d sp%d tp%d\n", xpos_t, p->order, p->row, p->speed, p->tempo); }
            double tmp0 = p->tempof > 0 ? p->tempof : (double)p->tempo;       /* tempo before the first row is processed */
            do_tick(p);
            if (p->done) break;
            { static int tk=-1; if(tk<0){const char*e=getenv("XTK"); tk=e?atoi(e):1;}
              double tmp = p->tempof > 0 ? p->tempof : (double)p->tempo;
              if (!p->started && s->pt_tuning == 2) tmp = tmp0;                /* libopenmpt: a tempo command in the very first row only counts from the second tick on */
              p->started = 1;
              double t = p->rate * 2.5 / tmp;
              if (tk == 1 && tmp > 0) { long long raw = (long long)(tmp * 10000.0 + 0.5); if (raw > 0) t = (double)((long long)p->rate * 50000LL / (raw * 2)); }      /* libopenmpt keeps the tempo as a fixed point number (4 decimals) and cuts the tick length: 715.909 BPM is 153 samples per tick, not 154 */
              p->acc += tk==1 ? (double)(long)t : tk==2 ? (double)(long)(t+0.5) : t; }
            advance(p);
        }
        int chunk = (int)p->acc; if (chunk < 1) chunk = 1;
        if (chunk > n - done_frames) chunk = n - done_frames;
        xpos_t += (double)chunk / p->rate;
        for (int f = 0; f < chunk; f++) {
            double l = 0, r = 0, cs[NCH], sv[12] = {0}; int sn = xxm_stem_n_for(p); if (sn > 12) sn = 12;
            for (int i = 0; i < s->nch; i++) cs[i] = 0;
            for (int i = 0; i < s->nch; i++) {
                Voice *v = &p->v[i];
                if ((xplay_solo >= 0 && i != xplay_solo) || ((xplay_mute >> i) & 1)) { if (v->on) v->pos += v->step; if (v->loop && v->on) { while (v->pos >= v->le) v->pos -= (v->le - v->ls); } else if (v->on && v->pos >= v->len) { v->on = 0; if (xlive_on()) { v->hold = 1; v->pos = v->len; } } continue; }
                if (!v->on || !v->vol) { if (v->on) v->pos += v->step; continue; }
                if (v->pos < 0 || v->pos >= v->len) {   /* a sample swap can leave pos behind a shorter sample: wrap into the loop or stop */
                    if (v->pos >= 0 && v->loop && v->le > v->ls) { while (v->pos >= v->le) v->pos -= (v->le - v->ls); }
                    else { v->on = 0; continue; }
                }
                uint32_t i0 = (uint32_t)v->pos;
                double fr = v->pos - i0;
                double sm;
                if (g_int == 0) {
                    uint32_t i1 = i0 + 1;
                    if (v->loop && i1 >= v->le) i1 = v->ls + (i1 - v->le);
                    double s0, s1;
                    if (v->is16) { const int16_t *d16 = (const int16_t *)v->data; s0 = d16[i0] / 32768.0; s1 = (i1 < v->len) ? d16[i1] / 32768.0 : s0; }
                    else { s0 = v->data[i0] / 128.0; s1 = (i1 < v->len) ? v->data[i1] / 128.0 : s0; }
                    sm = (s0 + (s1 - s0) * fr) * (v->volf / 255.0);
                } else if (g_int == 1) {   /* cubic (Catmull-Rom) */
                    double a = smp_at(v, (int64_t)i0 - 1), b = smp_at(v, i0), c = smp_at(v, (int64_t)i0 + 1), d = smp_at(v, (int64_t)i0 + 2);
                    double c1 = 0.5 * (c - a), c2 = a - 2.5 * b + 2.0 * c - 0.5 * d, c3 = 0.5 * (d - a) + 1.5 * (b - c);
                    sm = (((c3 * fr + c2) * fr + c1) * fr + b) * (v->volf / 255.0);
                } else {                   /* windowed sinc, 8 taps */
                    const float *w = sinc_tab[(int)(fr * 256.0 + 0.5)];
                    double acc = 0;
                    for (int k = 0; k < 8; k++) acc += w[k] * smp_at(v, (int64_t)i0 - 3 + k);
                    sm = acc * (v->volf / 255.0);
                }
                cs[i] = sm;
                { double pr = s->linpan ? (v->pan >= 255 ? 1.0 : v->pan / 256.0) : v->pan == 128 ? 0.5 : (1.0 + 30.0 * v->pan / 255.0) / 32.0;   /* pan 128 (mono S3M, never made by the ST3 pan table): exactly centred; S3M gemessen: R = (2n+1)/32, n=pan>>4; MOD vorlaeufig */
                  pr = pr < 0 ? 0 : pr > 1 ? 1 : pr;
                  if (sn) sv[xxm_stem_idx(i, s->nch, sn)] += sm; l += sm * (1.0 - pr); r += sm * pr; }
                v->pos += v->step;
                if (v->pend && ((v->loop && v->pos >= v->le) || (!v->loop && v->pos >= v->len))) {   /* latched sample takes over at the loop end: plays its repeat part */
                    const XSmp *q = v->pend; v->pend = NULL;
                    v->is16 = q->is16; v->data = q->data; v->len = q->len; v->ls = q->ls; v->le = q->le > q->len ? q->len : q->le; v->loop = q->loop;
                    v->pos = q->loop ? q->ls : 0; if (!q->loop) v->on = 0;
                }
                if (v->loop) { while (v->pos >= v->le) v->pos -= (v->le - v->ls); }
                else if (v->pos >= v->len) { v->on = 0; if (xlive_on()) { v->hold = 1; v->pos = v->len; } }
            }
            int16_t ofr[2] = { 0, 0 };
            if (p->has_opl) {                                    /* the OPL2 chip: one frame; its channel outputs feed the scopes / level meters of the AdLib channels */
                OPL3_GenerateResampled(&p->chip, ofr);
                const int16_t *co = OPL3_ChannelOutput(&p->chip);
                for (int i = 0; i < s->nch && i < 64; i++) { int oc = (int)s->adlib_ch[i] - 1; if (oc >= 0 && co) cs[i] = co[oc] * 1.15 / 32768.0 / master; }
            }
            if (p->scb) { unsigned w = p->scn & (unsigned)(p->scl - 1); for (int i = 0; i < s->nch; i++) p->scb[(size_t)i * p->scl + w] = (float)(cs[i] * master * 2.0); p->scn++; }
            if (sn) { unsigned w = xxm_stem_w; for (int i = 0; i < 12; i++) xxm_stem_ring[i][w & (XXM_STEMN - 1)] = (float)(sv[i] * master); __atomic_store_n(&xxm_stem_w, w + 1, __ATOMIC_RELEASE); }      /* 3D test, see xm_replay.c */
            l *= master * 32767; r *= master * 32767;
            if (p->has_opl) { l += ofr[0] * 1.15; r += ofr[1] * 1.15; }
            if (p->lp) { p->lpl += p->lpa * (l - p->lpl); p->lpr += p->lpa * (r - p->lpr); l = p->lpl; r = p->lpr; }
            if (p->lp && (p->led || p->led_force)) {
                for (int sd = 0; sd < 2; sd++) {
                    double *z = p->lz[sd], x0 = sd ? r : l;
                    double y = p->lb0 * x0 + p->lb1 * z[0] + p->lb2 * z[1] - p->la1 * z[2] - p->la2 * z[3];
                    z[1] = z[0]; z[0] = x0; z[3] = z[2]; z[2] = y;
                    if (sd) r = y; else l = y;
                }
            }
            out[(done_frames + f)*2]     = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            out[(done_frames + f)*2 + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
        done_frames += chunk; p->acc -= chunk;
    }
    return done_frames;
}

/* Diagnose: Kanalzustand pro Tick (Format wie ocpref/ocp_trace) */
#include <stdio.h>
int xplay_trace(XPlayer *p, int nticks, FILE *o){
    const XSong *s = p->s;
    for (int t = 0; t < nticks && !p->done; t++) {
        int tr[NCH];
        for (int i = 0; i < s->nch; i++) p->ch[i].trig = 0;
        do_tick(p);
        if (p->done) break;
        fprintf(o, "T%d", t); if (getenv("XROW")) fprintf(stderr, "T%d ord%d row%d spd%d\n", t, p->order, p->row, p->speed);
        for (int i = 0; i < s->nch; i++) {
            Ch *c = &p->ch[i]; tr[i] = c->trig;
            voice_update(p, i);
            Voice *v = &p->v[i];
            fprintf(o, " | %d s%d i%d f%d v%d p%d", tr[i], v->on, c->smp, (int)(v->step * p->rate), v->vol, v->pan);
        }
        fprintf(o, "\n");
        advance(p);
    }
    return 0;
}

void xplay_set_fixe8(XPlayer *p, int on){ p->fix_e8 = on; }
void xplay_set_lowpass(XPlayer *p, int on){ if (!XFMT4(p)) p->lp = on ? 1 : 0; }
int  xplay_get_lowpass(const XPlayer *p){ return XFMT4(p) ? -1 : p->lp; }

/* ---------------- Hardware-mixer interface (DOS player for the SAM9407): the engine runs the tick logic, the card mixes ----------------
 * xplay_hw_tick runs one tick without mixing (what xplay_render does before it mixes the samples of the tick), xplay_hw_get reports a channel's voice,
 * xplay_hw_advance moves the voice positions on by the samples the card has mixed. XM / DBM / MDL (the XXPlayer) are dispatched like in xplay_render. */
int  xxm_hw_tick(XXPlayer *p);
int  xxm_hw_tempo(const XXPlayer *p);
void xxm_hw_get(const XXPlayer *p, int ch, XHwVoice *o);
void xxm_hw_advance(XXPlayer *p, int n);
int  xxm_hw_seek(XXPlayer *p, int dir);
int xplay_hw_tick(XPlayer *p){
    if (XFMT4(p)) return xxm_hw_tick((XXPlayer *)p);
    if (p->done) return 0;
    do_tick(p);
    if (p->done) return 0;
    p->started = 1;
    advance(p);
    return 1;
}
int xplay_hw_tempo(const XPlayer *p){
    if (XFMT4(p)) return xxm_hw_tempo((const XXPlayer *)p);
    return p->tempof > 0 ? (int)(p->tempof + 0.5) : p->tempo;
}
void xplay_hw_get(const XPlayer *p, int ch, XHwVoice *o){
    if (XFMT4(p)) { xxm_hw_get((const XXPlayer *)p, ch, o); return; }
    const XSong *s = p->s; const Voice *v = &p->v[ch];
    memset(o, 0, sizeof *o);
    o->gen = v->gen;
    if (!v->on || !v->data || !v->len) return;
    for (int k = 1; k <= s->nsmp; k++) if (s->smp[k].data == v->data && s->smp[k].len == v->len) { o->smp = &s->smp[k]; break; }
    if (!o->smp) return;
    double master = 96.0 / 256.0; if (s->mixgain > 0) master *= s->mixgain;
    double pr = s->linpan ? (v->pan >= 255 ? 1.0 : v->pan / 256.0) : v->pan == 128 ? 0.5 : (1.0 + 30.0 * v->pan / 255.0) / 32.0;
    pr = pr < 0 ? 0 : pr > 1 ? 1 : pr;
    double vol = v->volf / 255.0 * master;
    o->pos = v->pos; o->step = v->step; o->len = v->len; o->ls = v->ls; o->le = v->le; o->loop = v->loop; o->pingpong = 0;
    o->gl = vol * (1.0 - pr); o->gr = vol * pr; o->active = v->vol > 0;
}
void xplay_hw_advance(XPlayer *p, int n){
    if (XFMT4(p)) { xxm_hw_advance((XXPlayer *)p, n); return; }
    for (int i = 0; i < p->s->nch && i < NCH; i++) {
        Voice *v = &p->v[i];
        if (!v->on) continue;
        v->pos += v->step * n;
        if (v->pend && ((v->loop && v->pos >= v->le) || (!v->loop && v->pos >= v->len))) {      /* a latched sample takes over at the loop end */
            const XSmp *q = v->pend; v->pend = NULL;
            v->is16 = q->is16; v->data = q->data; v->len = q->len; v->ls = q->ls; v->le = q->le > q->len ? q->len : q->le; v->loop = q->loop;
            v->pos = q->loop ? q->ls : 0; v->gen++; if (!q->loop) v->on = 0;
        }
        if (v->loop && v->le > v->ls) { if (v->pos >= v->le) v->pos = v->ls + fmod(v->pos - v->ls, (double)(v->le - v->ls)); }
        else if (v->pos >= v->len) v->on = 0;
    }
}
int xplay_hw_seek(XPlayer *p, int dir){
    if (XFMT4(p)) return xxm_hw_seek((XXPlayer *)p, dir);
    const XSong *s = p->s; int o = p->d_ord;
    do { o += dir; } while (o >= 0 && o < s->nord && s->orders[o] >= 0xFE);
    if (o < 0 || o >= s->nord) return 0;
    p->order = o; p->row = 0; p->tick = 0; p->in_delay = 0; p->delay_cnt = 0; p->loop_jump = 0; p->done = 0;
    memset(p->vis, 0, sizeof p->vis);
    for (int i = 0; i < NCH; i++) { p->v[i].on = 0; p->v[i].pend = NULL; p->v[i].gen++; p->ch[i].trig = 0; }
    return 1;
}
