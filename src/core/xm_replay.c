/* XM-Replayer (FT2-Semantik, Prototyp; wird gegen Referenz-Renders kalibriert). GPL-3.0-or-later */
#include "core.h"
#include "xm_amiga.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#define MAXCH 64
static const uint8_t vib_tab[32] = {0,24,49,74,97,120,141,161,180,197,212,224,235,244,250,253,255,253,250,244,235,224,212,197,180,161,141,120,97,74,49,24};

typedef struct XXPlayer XXPlayer;
typedef struct {
    int inst, smpi;            /* aktuelles Instrument (1..), Sample-Index in xsmp, -1 = keins */
    int note;                  /* letzte Note 1..96 (ohne Relnote) */
    double per, tper;          /* Periode (linear: 7680-..., amiga: FT2-Einheiten), kontinuierlich */
    int vol, pan, ft;
    int keyon, fade, kopend;
    int venvt, penvt;
    int avpos, avcnt;
    int m_porta, m_tp, m_vs, m_vd, m_vpos, m_ts, m_td, m_tpos, m_vsl, m_psl, m_fvs, m_off, m_arp, m_ret, m_rv, m_gvs, m_tr, m_fine1;
    int vwave, twave;
    int cutdelay;
    /* Ausgabe */
    int on, dir; double pos; double step; int ovol, opan; /* ovol 0..64*... */
    double fvol;
    int trig, trigoff;
    int dnote, dinst, dvol;    /* verzoegerte Note (EDx) */
    int tr_on, tr_cnt;
    /* Crossfade der alten Stimme beim Retrigger */
    int xf; int osmpi, odir; double opos, ostep, ofvol; int oopan;
    double pprev; int pinst;   /* Pan-Rampe wie Lautstaerke */
    double vprev; int vinst;   /* Lautstaerke-Rampe ueber den Tick: Start (vorheriger Tick) / sofort */
    int m_eau, m_ead;          /* EAx/EBx Gedaechtnis */
    unsigned gen;              /* counts note starts / retriggers / sample offsets (hardware mixer interface) */
    int rev;                   /* DBM E3x: the sample plays backwards from its end and then ping-pongs over its whole length */
} XCh;

struct XXPlayer {
    const XSong *s;  /* muss erstes Feld sein (Dispatch in replay.c) */ int rate;
    int speed, tempo, gvol;
    int order, row, tick, nrows, done;
    int d_ord, d_row;          /* Anzeigeposition */
    float *scb; int scl; unsigned scn;   /* Scope-Ringpuffer */
    int loop_row[MAXCH], loop_cnt[MAXCH];
    int jump_ord, jump_row, brk_row, pj_set, pdelay, repeat;     /* brk_row / pj_set: a Dxx and a Bxx of the same row work together (Bxx the order, Dxx the row) */
        /* repeat: the row is being repeated by a pattern delay (EEx): no new notes/effects at tick 0 */
    double acc;
    int first, eloop, pd_flag, e6_flag, npstart; double tsec;      /* pd_flag: the row has an EEx (a loop end on it skips the first row of the loop); e6_flag: the row has an E6x loop end; npstart: the row the loop jumped to last (FT2: a pattern that ends on a row with an E6x goes on at this row of the next one) */
    int tkpos, tklen;          /* Position im aktuellen Tick / Ticklaenge in Samples */
    uint8_t seen[256 * 256 / 8];
    XCh ch[MAXCH];
    /* DBM echo DSP (after the DigiBooster Pro echo as implemented by OpenMPT / libdigibooster3): a stereo delay with feedback and cross echo
     * for the channels that are switched on in eon[] */
    float *edl; int ebuf, epos, edelay;
    uint8_t eon[MAXCH], epar[4];
    float e_pmix, e_nmix, e_pcpb, e_pcnb, e_ncpb, e_ncnb;
};

static int xf_len(void){ static int v = -1; if (v < 0) { const char *e = getenv("XMXF"); v = e ? atoi(e) : 40; } return v; }
static void start_xf(XCh *c){ if (c->on && c->smpi >= 0 && xf_len() > 0) { c->xf = xf_len(); c->osmpi = c->smpi; c->odir = c->dir; c->opos = c->pos; c->ostep = c->step; c->ofvol = c->fvol; c->oopan = c->opan; } }
static int rd_inst_smp(const XSong *s, int inst, int note, int *smpi){
    if (inst < 1 || inst > s->ninst) { *smpi = -1; return 0; }
    const XInst *I = &s->inst[inst];
    if (!I->nsmp || note < 1 || note > 96) { *smpi = -1; return 0; }
    int k = I->keymap[note - 1]; if (k >= I->nsmp) k = 0;
    *smpi = I->smp[k]; return 1;
}
static double note_period(const XSong *s, int note, int relnote, int ft){
    int n = note + relnote;           /* 1-basiert */
    if (s->linear && n > 119) n = 119;   /* libopenmpt caps the note (after the relative note) at 119 and adds the finetune afterwards (measured: period 128 - ft/2 for every note >= 119) */
    if (s->linear) return 7680.0 - (n - 1) * 64 - (double)(ft / 2);      /* FT2 / libopenmpt: integer division of the finetune (truncates towards zero), 0.78 cents for odd values */
    {   /* Amiga frequencies: libopenmpt's table (ProTracker periods with its own finetune steps), octaves above halve (floor), below double */
        int k = n - 1, oct = k >= 0 ? k / 12 : -((-k + 11) / 12), idx = k - oct * 12;
        int fi = ft < -128 ? 0 : (ft > 127 ? 255 : ft + 128);
        int v = ngp_xm_amiga_period[idx][fi], sh = oct - 4;
        if (sh < 0) v <<= (-sh > 8 ? 8 : -sh); else v >>= (sh > 15 ? 15 : sh);
        return (double)(v < 1 ? 1 : v);
    }
}
static double period_hz(const XSong *s, double per){
    if (per < (s->linear ? 1.0 : 30.0)) per = s->linear ? 1.0 : 30.0;   /* libopenmpt's highest pitch: period 30 (Amiga frequencies); linear: the note is capped at 119 instead (note_period), finetune added afterwards */
    if (s->linear) return 8363.0 * pow(2.0, (4608.0 - per) / 768.0);
    return 14317456.0 / per;
}
static int clampi(int v, int lo, int hi){ return v < lo ? lo : v > hi ? hi : v; }

static int env_val(const XEnv *e, int pos){
    int n = e->n; if (n <= 0) return 64;
    if (pos >= e->x[n - 1]) return e->y[n - 1];
    for (int i = 0; i < n - 1; i++) if (pos >= e->x[i] && pos < e->x[i + 1]) {
        int dx = e->x[i + 1] - e->x[i]; if (dx <= 0) return e->y[i];
        return e->y[i] + ((int)e->y[i + 1] - (int)e->y[i]) * (pos - e->x[i]) / dx;
    }
    return e->y[0];
}
static void env_adv(const XEnv *e, int *pos, int keyon){
    if (!e->on || e->n <= 0) return;
    if (!(e->susen && keyon && *pos == e->x[e->sus < e->n ? e->sus : 0])) (*pos)++;
    if (e->loopen && e->le < e->n && *pos >= e->x[e->le]) *pos = e->x[e->ls < e->n ? e->ls : 0];
    if (*pos > e->x[e->n - 1] && !e->loopen) *pos = e->x[e->n - 1];
}

static void echo_recalc(XXPlayer *p){
    int dl = p->epar[0] ? p->epar[0] : 167;                              /* a delay of 0 behaves like 167 (measured on DigiBooster Pro 2.21) */
    p->edelay = (int)(((int64_t)dl * p->rate + 250) / 500);
    if (p->edelay >= p->ebuf) p->edelay = p->ebuf - 1;
    int fb = p->epar[1], mix = p->epar[2], cr = p->epar[3];
    p->e_pmix = mix * (1.0f / 256.0f); p->e_nmix = (256 - mix) * (1.0f / 256.0f);
    p->e_pcpb = (float)(cr * fb) * (1.0f / 65536.0f);              p->e_pcnb = (float)(cr * (256 - fb)) * (1.0f / 65536.0f);
    p->e_ncpb = (float)((cr - 256) * fb) * (1.0f / 65536.0f);      p->e_ncnb = (float)((cr - 256) * (fb - 256)) * (1.0f / 65536.0f);
}
static void echo_init(XXPlayer *p){
    const XSong *s = p->s;
    if (!s->echo) return;
    p->ebuf = (p->rate >> 1) + (p->rate >> 6);
    p->edl = (float *)calloc((size_t)p->ebuf * 2, sizeof(float));
    if (!p->edl) return;
    memcpy(p->eon, s->echo_on, sizeof p->eon > sizeof s->echo_on ? sizeof s->echo_on : sizeof p->eon);
    memcpy(p->epar, s->echo_par, 4);
    echo_recalc(p);
}
XXPlayer *xxm_new(const XSong *s, int rate){
    XXPlayer *p = calloc(1, sizeof *p);
    p->s = s; p->rate = rate; p->speed = s->speed; p->tempo = s->tempo; p->gvol = 64;
    echo_init(p);
    p->nrows = s->npat ? s->prows[s->orders[0]] : 64; p->first = 1;
    p->jump_ord = p->jump_row = p->brk_row = -1; p->pj_set = 0; p->pd_flag = p->e6_flag = p->npstart = 0;
    p->seen[0] |= 1;                       /* the start position counts as visited: a jump back to order 0 row 0 ends the song (it played twice before) */
    for (int i = 0; i < MAXCH; i++) { p->ch[i].smpi = -1; p->ch[i].pan = 128; p->ch[i].fade = 32768; }
    return p;
}
void xxm_free(XXPlayer *p){
    if (p) free(p->edl); free(p); }
int xxm_order(const XXPlayer *p){ return p->order; }
void xxm_set_scope(void *pp, float *buf, int len){ XXPlayer *p = pp; p->scb = buf; p->scl = len; p->scn = 0; }
int xxm_chan_pan(const void *pp, int ch){ return ((const XXPlayer *)pp)->ch[ch].opan; }
unsigned xxm_scope_pos(const void *pp){ return ((const XXPlayer *)pp)->scn; }
int xxm_pos(const void *pp, int *ord, int *row){ const XXPlayer *p = pp; *ord = p->d_ord; *row = p->d_row; return 0; }
extern int xplay_solo;
extern unsigned long long xplay_mute;

static const XCell *cell(const XXPlayer *p, int ch){
    const XSong *s = p->s; int pat = s->orders[p->order]; size_t base = 0;
    for (int i = 0; i < pat; i++) base += (size_t)s->prows[i] * s->nch;
    return &s->pat[base + (size_t)p->row * s->nch + ch];
}

static void trigger(XXPlayer *p, XCh *c, int note, int inst, int hasinst, int tp){
    c->vinst = 1; c->pinst = 1;
    const XSong *s = p->s;
    if (note == 97) {                       /* Key-Off */
        c->keyon = 0;
        if (c->inst >= 1 && !s->inst[c->inst].venv.on) { start_xf(c); c->vol = 0; }
        return;
    }
    if (hasinst) {
        if (inst >= 1 && inst <= s->ninst) c->inst = inst;
    }
    int ni = c->inst;
    if (note >= 1 && note <= 96) {
        int si; rd_inst_smp(s, ni, note, &si);
        if (si < 0 || !s->xsmp[si].len) { if (!tp) { c->smpi = si; } if (si < 0) return; }
        XSmp *m = &s->xsmp[si];
        double per = note_period(s, note, m->relnote, tp && c->smpi == si ? c->ft : m->finetune);
        if (tp) { c->tper = per; if (hasinst && c->smpi >= 0) { XSmp *cm = &s->xsmp[c->smpi]; c->vol = cm->vol; c->pan = cm->pan; } }
        else {
            start_xf(c);
            c->rev = 0;
            c->smpi = si; c->ft = m->finetune; c->note = note;
            c->per = c->tper = per;
            c->on = m->len > 0; c->pos = 0; c->dir = 1; c->gen++; c->avpos = 0; c->avcnt = 0;
            c->m_vpos = (c->vwave & 4) ? c->m_vpos : 0; c->m_tpos = (c->twave & 4) ? c->m_tpos : 0;
            if (hasinst) { c->vol = m->vol; c->pan = m->pan; }
        }
        if (!tp || hasinst) { c->keyon = 1; c->fade = 32768; c->venvt = c->penvt = 0; c->avpos = 0; c->avcnt = 0; }   /* an instrument number restarts the auto-vibrato as well, also with a tone portamento */
    } else if (hasinst && ni >= 1 && c->smpi >= 0) {   /* nur Instrument: Lautstaerke/Pan aus dem NEUEN Instrument (Sample der letzten Note) */
        int si2; rd_inst_smp(s, ni, c->note, &si2); if (si2 < 0) si2 = c->smpi;
        XSmp *m = &s->xsmp[si2];
        c->vol = m->vol; c->pan = m->pan; c->keyon = 1; c->fade = 32768; c->venvt = c->penvt = 0;
    }
}

static void volslide(int *v, int par){ int u = par >> 4, d = par & 15; if (u) *v += u; else *v -= d; *v = clampi(*v, 0, 64); }

static void do_row_cell(XXPlayer *p, int chn, XCh *c, const XCell *x, int second){
    const XSong *s = p->s;
    int eff = x->eff, par = x->par, vc = x->vol1;
    int tpvol = (vc >> 4) == 0xF || eff == 3 || eff == 5 || x->eff2 == 3 || x->eff2 == 5;     /* a tone portamento in the second effect slot (DBM) counts too */
    if (!second) c->trig = 0;
    if (eff == 0x0E && (par >> 4) == 0x0D && (par & 15)) { c->dnote = x->note ? x->note : -1; c->dinst = x->inst; c->dvol = vc; }
    else {
        if (x->note || x->inst) trigger(p, c, x->note, x->inst, x->inst != 0, tpvol && x->note != 97);
    }
    if (eff == 9 && par) c->m_off = par;
    if (eff == 9 && !(eff == 0x0E)) { XSmp *m = c->smpi >= 0 ? &s->xsmp[c->smpi] : NULL; if (m && x->note && c->m_off) { c->pos = c->m_off * 256.0; c->gen++; if (c->pos >= m->len) c->on = 0; } }
    /* Volumenspalte Tick 0 */
    if (vc >= 0x10 && vc <= 0x50) { c->vol = vc - 0x10; c->vinst = 1; }
    switch (vc >> 4) {
    case 0x6: if ((vc & 15) == 15) c->vol = clampi(c->vol - 15, 0, 64); break;   /* gemessen: 6F/7F wirken auch in Tick 0 */
    case 0x7: if ((vc & 15) == 15) c->vol = clampi(c->vol + 15, 0, 64); break;
    case 0x8: c->vol = clampi(c->vol - (vc & 15), 0, 64); break;
    case 0x9: c->vol = clampi(c->vol + (vc & 15), 0, 64); break;
    case 0xA: if (vc & 15) c->m_vs = vc & 15; break;
    case 0xB: if (vc & 15) c->m_vd = vc & 15; break;
    case 0xC: c->pan = (vc & 15) * 16 + 8; c->pinst = 1; break;   /* gemessen: x*16+8 */
    case 0xF: if (vc & 15) c->m_tp = (vc & 15) * 16; break;
    }
    int hi = par >> 4, lo = par & 15;
    switch (eff) {
    case 1: case 2: { if (par) c->m_porta = par; int sp = c->m_porta;
            if (sp >= 0xF0) c->per += (eff == 1 ? -4 : 4) * (sp & 15); } break;   /* gemessen: 1xx/2xx FF = Feinslide 4*x in Tick 0 (S3M-Semantik) */
    case 3: if (par) c->m_tp = par; break;
    case 4: if (hi) c->m_vs = hi; if (lo) c->m_vd = lo; break;
    case 5: case 6: case 0xA: if (par) c->m_vsl = par; break;
    case 7: if (hi) c->m_ts = hi; if (lo) c->m_td = lo; break;
    case 8: c->pan = par; c->pinst = 1; break;
    case 0xB: p->npstart = 0; p->jump_ord = par; p->pj_set = 1; p->jump_row = p->brk_row >= 0 ? p->brk_row : 0; break;      /* Bxx: the order; the row is the one of a Dxx of the same row (either channel order), else 0 */
    case 0xC: c->vol = clampi(par, 0, 64); c->vinst = 1; break;
    case 0xD: p->npstart = 0; p->brk_row = hi * 10 + lo; if (!p->pj_set) p->jump_ord = p->order + 1; p->jump_row = p->brk_row; break;      /* Dxx: the row (decimal); the order is the next one unless a Bxx of the same row names one */
    case 0x0F: if (par) { if (par < 32) p->speed = par; else p->tempo = par; } break;
    case 0x22: if (par) p->speed = par; break;  /* any speed 1..255 (MDL) */
    case 0x10: p->gvol = clampi(par, 0, 64); break;
    case 0x11: if (par) c->m_gvs = par; break;
    case 0x14: if (par == 0) { c->keyon = 0; if (c->inst >= 1 && !s->inst[c->inst].venv.on) { start_xf(c); c->vol = 0; } } break;
    case 0x15: c->venvt = par; break;
    case 0x19: if (par) c->m_psl = par; break;
    case 0x35:       /* DBM E3x: play the sample backwards (from its end, ping-pong over the whole sample) */
        if (c->smpi >= 0 && s->xsmp[c->smpi].len > 0) { c->rev = 1; c->dir = -1; c->pos = (double)(s->xsmp[c->smpi].len - 1); c->on = 1; c->gen++; }
        break;
    case 0x30:       /* DBM 1Fxy: echo off/on (x: 0 = this channel, 1 = all channels; y: 0 = on, 1 = off) */
        if (p->edl && (par >> 4) <= 2 && (par & 15) <= 1) { if ((par >> 4) == 1) { for (int k = 0; k < s->nch; k++) p->eon[k] = (par & 15) == 0; } else p->eon[chn] = (par & 15) == 0; }
        break;
    case 0x31: case 0x32: case 0x33: case 0x34:      /* DBM Wxx/Xxx/Yxx/Zxx: echo delay / feedback / mix / cross (xx / 8 of 32 steps) */
        if (p->edl) { p->epar[eff - 0x31] = (uint8_t)((double)((par / 8) * 127 / 32) * 255.0 / 127.0 + 0.5); echo_recalc(p); }
        break;
    case 0x1B: if (par) c->m_rv = par; break;
    case 0x1D: if (par) c->m_tr = par; break;
    case 0x21: if (hi == 1) { int d = lo ? lo : 0; (void)d; c->per -= lo; } else if (hi == 2) c->per += lo; break;
    case 0x0E:
        switch (hi) {
        case 1: if (lo) c->m_fine1 = lo; c->per -= 4 * lo; break;
        case 2: c->per += 4 * lo; break;
        case 4: c->vwave = lo; break;
        case 5: c->ft = (lo - 8) * 16; break;
        case 6: if (!lo) p->loop_row[chn] = p->row; else { p->e6_flag = 1; if (p->loop_cnt[chn] == 0) p->loop_cnt[chn] = lo; else p->loop_cnt[chn]--; if (p->loop_cnt[chn]) { p->npstart = p->loop_row[chn]; p->jump_ord = p->order; p->jump_row = p->loop_row[chn]; p->eloop = 1; } } break;
        case 7: c->twave = lo; break;
        case 8: c->pan = lo * 17; c->pinst = 1; break;
        case 0xA: if (lo) c->m_eau = lo; c->vol = clampi(c->vol + c->m_eau, 0, 64); break;
        case 0xB: if (lo) c->m_ead = lo; c->vol = clampi(c->vol - c->m_ead, 0, 64); break;
        case 0xE: p->pdelay = lo; p->pd_flag = 1; break;
        }
        break;
    }
    if (eff == 0x0E && hi == 0xC) c->cutdelay = lo; else if (!second) c->cutdelay = -1;
    if (c->cutdelay == 0) c->vol = 0;
}

static double sine64(int pos, int wave){
    pos &= 63; wave &= 3;
    if (wave == 0) { static int m = -1; if (m < 0) { const char *e = getenv("XMSIN"); m = e ? atoi(e) : 0; } if (m == 1) return 256.0 * sin(pos * M_PI / 32.0); if (m == 2) return floor(256.0 * sin(pos * M_PI / 32.0) + 0.5); return (pos < 32 ? vib_tab[pos] : -vib_tab[pos - 32]); }
    if (wave == 1) { int v = (32 - pos) * 8; return v > 255 ? 255 : v < -255 ? -255 : v; }
    return pos < 32 ? 255 : 0;       /* gemessen: Rechteck = 255/0 */
}

static void do_tick_effects(XXPlayer *p, int chn, XCh *c, const XCell *x){
    const XSong *s = p->s; int eff = x->eff, par = x->par, hi = par >> 4, lo = par & 15, vc = x->vol1, t = p->tick;
    if (t == 0) return;
    /* Volumenspalte */
    switch (vc >> 4) {
    case 0x6: c->vol = clampi(c->vol - (vc & 15), 0, 64); break;
    case 0x7: c->vol = clampi(c->vol + (vc & 15), 0, 64); break;
    case 0xD: c->pan = clampi(c->pan - 4 * (vc & 15), 0, 255); break;
    case 0xE: c->pan = clampi(c->pan + 4 * (vc & 15), 0, 255); break;
    }
    int tporta = (eff == 3 || eff == 5 || (vc >> 4) == 0xF);
    if (tporta) {
        int sp = 4 * c->m_tp;
        if (c->per < c->tper) { c->per += sp; if (c->per > c->tper) c->per = c->tper; }
        else if (c->per > c->tper) { c->per -= sp; if (c->per < c->tper) c->per = c->tper; }
    }
    switch (eff) {
    case 0x14: if (t == par) { c->keyon = 0; if (c->inst >= 1 && !p->s->inst[c->inst].venv.on) { start_xf(c); c->vol = 0; } } break;
    case 1: if (c->m_porta < 0xF0) c->per -= 4 * c->m_porta; break;
    case 2: if (c->m_porta < 0xF0) c->per += 4 * c->m_porta; break;
    case 5: volslide(&c->vol, c->m_vsl); break;
    case 6: volslide(&c->vol, c->m_vsl); break;
    case 0xA: volslide(&c->vol, c->m_vsl); break;
    case 0x11: volslide(&p->gvol, c->m_gvs); break;
    case 0x19: { int u = c->m_psl >> 4, d = c->m_psl & 15; if (u) c->pan = clampi(c->pan + 4 * u, 0, 255); else c->pan = clampi(c->pan - 4 * d, 0, 255); } break;
    case 0x0E:
        if (hi == 0xC && t == lo) c->vol = 0;
        if (hi == 0xD && t == lo) { trigger(p, c, c->dnote > 0 ? c->dnote : 0, c->dinst, c->dinst != 0, 0); if (c->dvol >= 0x10 && c->dvol <= 0x50) c->vol = c->dvol - 0x10; }
        if (hi == 9 && lo && t % lo == 0) { start_xf(c); c->pos = 0; c->on = 1; c->gen++; }
        break;
    case 0x1B: { int rl = c->m_rv & 15, rh = c->m_rv >> 4;
        if (rl && t % rl == 0) { start_xf(c); c->pos = 0; c->on = 1; c->gen++; static const int add[16]={0,-1,-2,-4,-8,-16,0,0,0,1,2,4,8,16,0,0};
            if (rh == 6) c->vol = c->vol * 2 / 3; else if (rh == 7) c->vol >>= 1; else if (rh == 0xE) c->vol = c->vol * 3 / 2; else if (rh == 0xF) c->vol *= 2; else c->vol += add[rh];
            c->vol = clampi(c->vol, 0, 64); } } break;
    }
    (void)s; (void)chn; (void)hi; (void)lo;
}

static void do_tick(XXPlayer *p){
    const XSong *s = p->s; p->tkpos = 0;
    if (p->tick == 0) { p->d_ord = p->order; p->d_row = p->row; }
    if (getenv("XPOS") && p->tick == 0) fprintf(stderr, "POS %.2f %d %d sp%d tp%d\n", p->tsec, p->order, p->row, p->speed, p->tempo);
    if (getenv("XMDBG") && p->tick == 0) fprintf(stderr, "ROW o%d(p%d) r%d sp%d tp%d\n", p->order, s->orders[p->order], p->row, p->speed, p->tempo);
    for (int i = 0; i < s->nch; i++) {
        XCh *c = &p->ch[i]; const XCell *x = cell(p, i);
        if (c->kopend == 2) { start_xf(c); c->vol = 0; c->kopend = 0; }
        if (p->tick == 0 && p->repeat) {
            /* repeated row (pattern delay): the notes are not retriggered; tick-0 effects are not executed again */
        } else if (p->tick == 0) {
            if (x->eff == 0x0E && (x->par >> 4) == 0xD && (x->par & 15)) { c->dnote = x->note; c->dinst = x->inst; c->dvol = x->vol1; }
            do_row_cell(p, i, c, x, 0);
            if (x->eff2 || x->par2) { XCell x2 = {0}; x2.eff = x->eff2; x2.par = x->par2; do_row_cell(p, i, c, &x2, 1); }       /* second effect (DBM) */
        } else if (x->eff == 0x0E && (x->par >> 4) == 0xD && p->tick == (x->par & 15)) {
            do_tick_effects(p, i, c, x);
        } else do_tick_effects(p, i, c, x);
        if (p->tick > 0 && (x->eff2 || x->par2)) { XCell x2 = {0}; x2.eff = x->eff2; x2.par = x->par2; do_tick_effects(p, i, c, &x2); }
        if (c->kopend == 1) c->kopend = 2;
        /* Ausgabe-Parameter */
        XSmp *m = c->smpi >= 0 ? &s->xsmp[c->smpi] : NULL;
        if (!m) { c->step = 0; continue; }
        int eff = x->eff, par = x->par, vc = x->vol1;
        if (!((eff == 0 && par) || eff == 4 || eff == 6) && ((x->eff2 == 0 && x->par2) || x->eff2 == 4 || x->eff2 == 6)) { eff = x->eff2; par = x->par2; }   /* arpeggio/vibrato from the second slot */
        double per = c->per;
        if (eff == 0 && par) {
            /* FastTracker 2: base, x, y, base, x, y ...; every other tracker (libopenmpt): the remaining ticks of the row decide: tick 0 = base, then (speed - tick) % 3 with 1 = x, 2 = y */
            int a = s->xm_ft2 ? p->tick % 3 : (p->tick == 0 ? 0 : (p->speed - p->tick) % 3);
            int semi = a == 1 ? par >> 4 : a == 2 ? par & 15 : 0;
            if (s->linear) per -= 64 * semi;
            else if (semi) per = per * note_period(s, c->note + semi, m->relnote, c->ft) / note_period(s, c->note, m->relnote, c->ft);     /* the table period of the arpeggio note */
        }
        if (eff == 4 || eff == 6 || (vc >> 4) == 0xB) {
            double v = sine64(c->m_vpos, c->vwave); per += v * c->m_vd / 32.0; if (p->tick > 0) { c->m_vpos += c->m_vs; c->m_vpos &= 63; }
        }
        { const XInst *I = &s->inst[c->inst];
          if (I->vibdepth) {
              int amp = I->vibdepth << 8;   /* depth in 1/256 steps: libopenmpt grows it by (depth * 256) / sweep per tick while the key is down */
              if (I->vibsweep) { if (c->keyon) c->avcnt++; amp = c->avcnt * ((I->vibdepth << 8) / I->vibsweep); if (amp > (I->vibdepth << 8)) amp = I->vibdepth << 8; }
              c->avpos += I->vibrate; int ap = c->avpos & 255;   /* libopenmpt: the position advances before it is used; 256 steps per cycle */
              double wv = I->vibtype == 0 ? (double)lround(sin(ap * 2 * M_PI / 256.0) * 64) : I->vibtype == 1 ? (ap < 128 ? 64 : -64) : I->vibtype == 2 ? (double)(((64 - (ap >> 1)) & 127) - 64) : (double)(((64 + (ap >> 1)) & 127) - 64);
              per += floor(-(wv * amp) / (64.0 * 256.0));   /* libopenmpt cuts the period offset towards zero (depth 1 must stay silent except at the peaks) */
          } }
        if (eff == 0x21 && 0) {}
        /* Huellkurven */
        int ev = 64, pv = 32; const XInst *I = &s->inst[c->inst];
        if (I->venv.on) { ev = env_val(&I->venv, c->venvt); env_adv(&I->venv, &c->venvt, c->keyon); } 
        if (I->penv.on) { pv = env_val(&I->penv, c->penvt); env_adv(&I->penv, &c->penvt, c->keyon); }
        if (!c->keyon) { c->fade -= I->fadeout; if (c->fade < 0) c->fade = 0; }
        double fv = (double)c->vol / 64.0 * ev / 64.0 * c->fade / 32768.0 * p->gvol / 64.0;
        if (eff == 7) { double v = sine64(c->m_tpos, c->twave); (void)v; }
        if (getenv("XMDBG2") && i == 0) fprintf(stderr, "T%d vol%d keyon%d fade%d ev%d fv%.3f inst%d smpi%d on%d\n", p->order * 64 * 6 + p->row * 6 + p->tick, c->vol, c->keyon, c->fade, ev, fv, c->inst, c->smpi, c->on);
        c->vprev = c->fvol; c->fvol = fv < 0 ? 0 : fv; if (c->vinst || c->vprev <= 0 || c->fvol <= 0) { c->vprev = c->fvol; c->vinst = 0; }   /* aus/zu Stille: sofort */
        c->pprev = c->opan; c->opan = clampi(c->pan + (pv - 32) * (128 - abs(c->pan - 128)) / 32, 0, 255); if (c->pinst) { c->pprev = c->opan; c->pinst = 0; }
        c->step = period_hz(s, per) / p->rate;
    }
}

static void advance(XXPlayer *p){
    const XSong *s = p->s;
    if (++p->tick < p->speed + (p->tick >= p->speed ? 0 : 0)) return;
    p->tick = 0;
    if (p->pdelay > 0) { p->pdelay--; p->tick = 0; p->repeat = 1; return; }     /* pattern delay: stay on this row for (EEx) more rows */
    p->repeat = 0;
    int no = p->order, nr = p->row + 1;
    int jumped = 0;
    if (p->jump_ord >= 0) { jumped = (p->jump_ord != p->order || p->jump_row <= p->row) && !p->eloop; no = p->jump_ord; nr = p->jump_row; if (p->eloop && p->pd_flag) nr++; p->jump_ord = -1; if (no != p->order && p->jump_row >= 0) { } }
    else if (nr >= p->nrows) { no++; nr = p->e6_flag ? p->npstart : 0; p->npstart = 0; }
    if (p->jump_row >= 0 && p->jump_ord < 0) { }
    p->jump_row = -1; p->brk_row = -1; p->pj_set = 0;
    if (no >= s->nord) { p->done = 1; return; }
    if (jumped) { if (p->seen[(no * 256 + nr) >> 3] & (1 << ((no * 256 + nr) & 7))) { p->done = 1; return; } }
    p->order = no; p->row = nr; p->eloop = 0; p->pd_flag = p->e6_flag = 0;
    p->seen[(no * 256 + nr) >> 3] |= 1 << ((no * 256 + nr) & 7);
    p->nrows = s->prows[s->orders[p->order]];
    if (p->row >= p->nrows) p->row = 0;
}

static double read_smp(const XSmp *m, double pos, int *ended){
    uint32_t i0 = (uint32_t)pos; if (i0 >= m->len) { *ended = 1; return 0; }
    double fr = pos - i0; uint32_t i1 = i0 + 1;
    if (m->loop && !m->pingpong && i1 >= m->le) i1 = m->ls + (i1 - m->le);
    if (i1 >= m->len) i1 = i0;
    double s0, s1;
    if (m->is16) { const int16_t *d = (const int16_t *)m->data; s0 = d[i0] / 32768.0; s1 = d[i1] / 32768.0; }
    else { s0 = m->data[i0] / 128.0; s1 = m->data[i1] / 128.0; }
    return s0 + (s1 - s0) * fr;
}
static void adv_pos(const XSmp *m, double *pos, int *dir, double step, int *on){
    *pos += *dir * step;
    if (m->loop) {
        if (m->pingpong) {
            if (*dir > 0 && *pos >= m->le) { *pos = 2.0 * m->le - *pos; *dir = -1; }
            if (*dir < 0 && *pos < m->ls) { *pos = 2.0 * m->ls - *pos; *dir = 1; }
        } else while (*pos >= m->le) *pos -= (m->le - m->ls);
    } else if (*pos >= m->len) *on = 0;
}
/* 3D test: with xxm_stem_n > 0 the first xxm_stem_n channels do not go into the stereo mix; each goes mono (pre-pan, scaled like the output) into its own ring, which the iOS
 * app plays through Apple's 3D mixer from fixed positions around the listener. Written by the audio callback, read by the AVAudioEngine render threads. */
float xxm_stem_ring[12][XXM_STEMN]; volatile unsigned xxm_stem_w; volatile int xxm_stem_n, xxm_stem_rest; void *volatile xxm_stem_owner;     /* only the player instance that is heard writes the rings (the length probe renders a second one, faster than real time) */
signed char xxm_stem_map[64]; volatile int xxm_stem_next;
void xxm_stem_reset(void) { for (int i = 0; i < 64; i++) xxm_stem_map[i] = -1; xxm_stem_next = 0; }
int xxm_stem_n_for(const void *p) { return p == xxm_stem_owner ? xxm_stem_n : 0; }
//        /* rest: what the other voices do: 0 = they go to the center (stem 1), 1 = muted */
static void pan_add(double sm, int pan, double *l, double *r){
    /* XM pan law as libopenmpt: square root (equal power), L = sqrt(1-p), R = sqrt(p), p = pan/255. Scaled by 1/sqrt(2) so that a centered voice keeps the
     * level of the former linear law (0.5 per side); hard panned voices are 3 dB quieter than before. Measured on 9 XM files: with the plain square root law
     * the RMS ratio to libopenmpt goes from 0.72 to 1.00 and the left/right balance matches (e.g. 1.31 vs 1.33 for mpxvm_fumix121, linear: 1.52). */
    double pr = pan / 255.0; pr = pr < 0 ? 0 : pr > 1 ? 1 : pr;
    *l += sm * 0.70710678 * sqrt(1.0 - pr); *r += sm * 0.70710678 * sqrt(pr);
}
int xxm_render(XXPlayer *p, int16_t *out, int n){
    const XSong *s = p->s; int done = 0;
    double master = 96.0 / 256.0;
    if (s->mixgain > 0) master *= s->mixgain;
    { const char *e = getenv("XMGAIN"); if (e) master = atof(e); }
    while (done < n) {
        if (p->done) break;
        if (p->acc <= 0) {
            do_tick(p);
            p->tklen = (int)(p->rate * 2.5 / p->tempo); p->acc += (double)p->tklen;
            advance(p);
            if (p->done && p->acc <= 0) break;
        }
        int chunk = (int)p->acc; if (chunk < 1) chunk = 1; if (chunk > n - done) chunk = n - done;
        for (int f = 0; f < chunk; f++) {
            double l = 0, r = 0, el = 0, er = 0, cs[MAXCH], sv[12] = {0}; int sn = xxm_stem_n_for(p); if (sn > 12) sn = 12;
            for (int i = 0; i < s->nch; i++) cs[i] = 0;
            for (int i = 0; i < s->nch; i++) {
                XCh *c = &p->ch[i];
                int solo_skip = (xplay_solo >= 0 && i != xplay_solo) || ((xplay_mute >> i) & 1);
                double *tl = (p->edl && p->eon[i]) ? &el : &l, *tr = (p->edl && p->eon[i]) ? &er : &r;      /* channels with the echo switched on feed the echo */
                double gnew = 1.0;
                if (c->xf > 0) {                          /* alte Stimme ausblenden */
                    int L = xf_len(); double w = (double)(c->xf - 1) / L; gnew = 1.0;
                    { static int md = -1; if (md < 0) { const char *e = getenv("XMMODE"); md = e ? atoi(e) : 0; } if (md == 1) { w = 1; gnew = 0; } else if (md == 2) { w = 0; gnew = 1; } }
                    const XSmp *om = &s->xsmp[c->osmpi]; int oon = 1, en = 0;
                    if (!solo_skip) { double v = read_smp(om, c->opos, &en); if (!en) { if (sn) sv[xxm_stem_idx(i, s->nch, sn)] += v * c->ofvol * w; pan_add(v * c->ofvol * w, c->oopan, tl, tr); cs[i] += v * c->ofvol * w; } }
                    adv_pos(om, &c->opos, &c->odir, c->ostep, &oon); c->xf--;
                }
                if (!c->on || c->smpi < 0) continue;
                const XSmp *m = &s->xsmp[c->smpi]; XSmp rvs;
                if (c->rev) { rvs = *m; rvs.loop = 1; rvs.pingpong = 1; rvs.ls = 0; rvs.le = rvs.len; m = &rvs; }
                if (!solo_skip) { int en = 0; double v = read_smp(m, c->pos, &en); if (en) { c->on = 0; continue; }
                    double rf = p->tklen > 0 ? (double)(p->tkpos + 1) / p->tklen : 1.0; if (rf > 1) rf = 1;
                    double vol = c->vprev + (c->fvol - c->vprev) * rf;
                    if (sn) sv[xxm_stem_idx(i, s->nch, sn)] += v * vol * gnew; pan_add(v * vol * gnew, (int)(c->pprev + (c->opan - c->pprev) * rf + 0.5), tl, tr); cs[i] += v * vol * gnew; }
                adv_pos(m, &c->pos, &c->dir, c->step, &c->on);
            }
            if (p->edl) {                          /* echo DSP: output = dry * (1 - mix) + delayed * mix; the delay line is fed with the dry + feedback mix */
                int rp = p->epos - p->edelay; if (rp < 0) rp += p->ebuf;
                float il = (float)el, ir = (float)er, dl = p->edl[rp * 2], dr = p->edl[rp * 2 + 1];
                float al = il * p->e_ncnb + ir * p->e_pcnb + dl * p->e_ncpb + dr * p->e_pcpb;
                float ar = ir * p->e_ncnb + il * p->e_pcnb + dr * p->e_ncpb + dl * p->e_pcpb;
                if (fabsf(al) < 1e-24f) al = 0; if (fabsf(ar) < 1e-24f) ar = 0;
                p->edl[p->epos * 2] = al; p->edl[p->epos * 2 + 1] = ar;
                if (++p->epos >= p->ebuf) p->epos = 0;
                l += il * p->e_nmix + dl * p->e_pmix; r += ir * p->e_nmix + dr * p->e_pmix;
            }
            p->tkpos++;
            if (p->scb) { unsigned w = p->scn & (unsigned)(p->scl - 1); for (int i = 0; i < s->nch; i++) p->scb[(size_t)i * p->scl + w] = (float)(cs[i] * master * 2.0); p->scn++; }
            if (sn) { unsigned w = xxm_stem_w; for (int i = 0; i < 12; i++) xxm_stem_ring[i][w & (XXM_STEMN - 1)] = (float)(sv[i] * master); __atomic_store_n(&xxm_stem_w, w + 1, __ATOMIC_RELEASE); }
            l *= master * 32767; r *= master * 32767;
            out[(done + f) * 2]     = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            out[(done + f) * 2 + 1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
        done += chunk; p->acc -= chunk; p->tsec += (double)chunk / p->rate;
    }
    return done;
}

/* ---------------- Hardware-mixer interface (see replay.c, xplay_hw_*) ---------------- */
int xxm_hw_tick(XXPlayer *p){
    if (p->done) return 0;
    do_tick(p);
    p->tklen = (int)(p->rate * 2.5 / p->tempo);
    advance(p);
    return 1;
}
int xxm_hw_tempo(const XXPlayer *p){ return p->tempo; }
void xxm_hw_get(const XXPlayer *p, int chn, XHwVoice *o){
    const XSong *s = p->s; const XCh *c = &p->ch[chn];
    memset(o, 0, sizeof *o);
    o->gen = c->gen;
    if (!c->on || c->smpi < 0) return;
    const XSmp *m = &s->xsmp[c->smpi]; if (!m->len || !m->data) return;
    double master = 96.0 / 256.0; if (s->mixgain > 0) master *= s->mixgain;
    double pr = c->opan / 255.0; pr = pr < 0 ? 0 : pr > 1 ? 1 : pr;
    double vol = c->fvol * master * 0.70710678;                 /* the square root pan law of pan_add */
    o->smp = m; o->pos = c->pos; o->step = c->step; o->len = m->len; o->ls = m->ls; o->le = m->le; o->loop = m->loop; o->pingpong = m->pingpong;
    o->gl = vol * sqrt(1.0 - pr); o->gr = vol * sqrt(pr); o->active = c->fvol > 0;
}
void xxm_hw_advance(XXPlayer *p, int n){
    const XSong *s = p->s;
    for (int i = 0; i < s->nch && i < MAXCH; i++) {
        XCh *c = &p->ch[i];
        if (!c->on || c->smpi < 0) continue;
        const XSmp *m = &s->xsmp[c->smpi];
        c->pos += c->dir * c->step * n;
        if (m->loop && m->le > m->ls) {
            if (m->pingpong) {
                double ll = (double)(m->le - m->ls), t = fmod(c->pos - m->ls, 2.0 * ll); if (t < 0) t += 2.0 * ll;
                if (c->pos >= m->le || c->pos < m->ls) { if (t < ll) { c->pos = m->ls + t; c->dir = 1; } else { c->pos = m->le - (t - ll); c->dir = -1; } }
            } else if (c->pos >= m->le) c->pos = m->ls + fmod(c->pos - m->ls, (double)(m->le - m->ls));
        } else if (c->pos >= m->len || c->pos < 0) c->on = 0;
        if (p->tklen > 0 && c->xf > 0) c->xf = 0;
    }
    p->tkpos += n;
}
int xxm_hw_seek(XXPlayer *p, int dir){
    const XSong *s = p->s; int o = p->d_ord;
    do { o += dir; } while (o >= 0 && o < s->nord && s->orders[o] >= 254);
    if (o < 0 || o >= s->nord || s->orders[o] >= s->npat) return 0;
    p->order = o; p->row = 0; p->tick = 0; p->repeat = 0; p->pdelay = 0; p->done = 0;
    p->jump_ord = p->jump_row = p->brk_row = -1; p->pj_set = 0; p->eloop = 0; p->pd_flag = p->e6_flag = 0; p->npstart = 0;
    memset(p->seen, 0, sizeof p->seen); p->seen[(o * 256) >> 3] |= 1 << ((o * 256) & 7);
    p->nrows = s->prows[s->orders[o]];
    for (int i = 0; i < MAXCH; i++) { p->ch[i].on = 0; p->ch[i].xf = 0; p->ch[i].gen++; }
    return 1;
}
