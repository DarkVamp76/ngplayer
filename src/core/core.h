/* Wiedergabe-Kern (Prototyp: MOD). GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct XSyn {              /* MED synth instrument: volume table + waveforms (used as envelopes) */
    uint8_t vtab[128], wtab[128]; int vn, vspd, wn, wspd;
    int nwf; int8_t *wf[64]; int wl[64]; int wls[64], wle[64], wloop[64];   /* waveforms (a hybrid's first one is its sample, with the sample's loop) */
    int hold, decay;           /* instrument hold / decay (volume script restart after hold ticks) */
} XSyn;
typedef struct { uint8_t note, inst, eff, par, vol1, eff2, par2; } XCell;   /* eff2/par2: second effect (DBM), 0 = none */   /* vol1: 0 = keine Volumenspalte, sonst Wert+1 */
typedef struct XSmp {
    uint32_t len, ls, le;      /* in Samples */
    int loop;                  /* Flag 8 */
    int is16;                  /* data zeigt auf int16_t, Laengen in Samples */
    int vol;                   /* 0..64 */
    uint32_t c2spd;
    int8_t *data;
    int pingpong;              /* XM: Loop-Typ 2 */
    int nofree;                /* data belongs to another XSmp (DBM instruments sharing one sample): do not free */
    int finetune, relnote, pan;/* XM: -128..127, -96..95, 0..255 */
    XSyn *syn;                 /* MED synth: volume table (optional) */
    struct XSmp *oct; int noct; uint8_t octmap[8]; int8_t octtr[8]; int octbase;   /* MED multi-octave sample: noct parts (data points into this sample's data), per octave the part and the transposition; octbase = sample transpose + play transpose in semitones */
    int is_adlib; uint8_t adlib[12];   /* S3M AdLib instrument (type 2): the 12 OPL bytes (mod / car 0x20, 0x40, 0x60, 0x80, 0xE0, then 0xC0), no sample */
} XSmp;
/* XM-Huellkurve */
typedef struct {
    int n;                     /* Punkte */
    uint16_t x[32]; uint8_t y[32];      /* XM: 12 points, DBM: up to 32 */
    int sus, ls, le;           /* Sustain-/Loop-Punktindex */
    int on, susen, loopen;     /* Flags */
} XEnv;
typedef struct {
    uint8_t keymap[96];
    XEnv venv, penv;
    int vibtype, vibsweep, vibdepth, vibrate;
    int fadeout;
    int nsmp; int smp[16];     /* Indizes in XSong.xsmp */
} XInst;
typedef struct {
    char title[21];
    int nch, nord, npat, nsmp, xchn;
    uint8_t orders[1024];
    int fmt;                   /* Format-ID wie im Original ([0x4e008]): 1 MOD, 2 S3M ... */
    int fast;                  /* Original [0x4e010] */
    int gvol;                  /* globale Lautstaerke 1..255 */
    int chpan[64];             /* Start-Pan je Kanal, -1 = Standard */
    int chen[64];              /* Kanal aktiv */
    XCell *pat;                /* npat * 64 * nch */
    XSmp smp[100];             /* 1..99 */
    int maxvol;                /* 0x40 */
    int speed, tempo;
    int echo;                  /* DBM: the echo DSP is in use (channels flagged in echo_on go through it) */
    uint8_t echo_on[64];       /* DBM: echo active for the channel at the start of the song */
    uint8_t echo_par[4];       /* DBM: delay, feedback, wet/dry mix, cross echo (0..255) */
    double mixgain;            /* > 0: extra output gain (1 = none); XM saved by ModPlug Tracker, which libopenmpt mixes much quieter */
    double tempo_exact;        /* > 0: tempo as a fraction (BPM), used instead of tempo until the song sets a new one */
    /* XM (fmt 4): Instrumente 1..ninst, Samples flach in xsmp[]; XCell.vol1 = roher Volumenspalten-Byte (0 = keiner) */
    XInst *inst; int ninst;
    XSmp *xsmp; int nxsmp;
    int linear;                /* XM: lineare Frequenztabelle */
    int xm_ft2;                /* XM: written by FastTracker 2 itself (arpeggio order as in FT2); other trackers use the order of libopenmpt */
    int restart;
    int *prows;                /* XM: Zeilen je Pattern (sonst 64) */
    uint8_t *prem;             /* fmt 1 (MED): how many more chunks of the same block follow this pattern (a block of more than 64 lines is split; a break goes past all of them) */
    uint8_t *plen;             /* fmt 1 (MED): Zeilen je Pattern, wenn kuerzer als 64 (0 oder NULL: 64) */
    int amiga;                 /* MOD: echtes Amiga-Format (M.K., M!K!, FLT4, 15 Samples) -> Paula-Tiefpass */
    int linpan;                /* 1 = linear pan law (DSM, like libopenmpt) instead of the S3M law */
    int has_adlib; uint8_t adlib_ch[64];   /* S3M: AdLib instruments are used; adlib_ch[ch] = OPL channel + 1 (0 = a sample channel) */
    int s3m_ni;                /* Scream Tracker 3 module: an instrument number without a note resets the volume but does not retrigger the sample */
    int med;                   /* MED / OctaMED (fmt 1, pt_tuning 0): PAL Amiga clock like libopenmpt */
    int pt_tuning;             /* fmt 1: 0 = 12 tone equal temperament (FAR, AMF, PSM, MED ...), 1 = ProTracker period table (MTM), 3 = DSM (integer ST3 period like S3M), 2 = real MOD (fmt 2, S3M: 1 = integer ST3 period table, 0 = exact; saved by Impulse Tracker): period table + PAL tuning + exact slides */
} XSong;

int  xmod_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok */
int  xxm_load(XSong *s, const uint8_t *buf, size_t len);    /* 0 = ok */
int  xs3m_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok */
/* FM detection: how the voices of a tracker song split into FM (OPL) and digital (sample) ones. Counts what the patterns really play, not what the instrument list holds. */
typedef struct { int fm_instr, smp_instr; int fm_notes, smp_notes; int fm_channels, smp_channels; } XFmInfo;
void xsong_fm_info(const XSong *s, XFmInfo *o);
int  stm_probe(const uint8_t *buf, size_t len);             /* 1 = Scream Tracker 2 file */
int  xstm_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (STM -> S3M replay) */
int  ptm_probe(const uint8_t *buf, size_t len);             /* 1 = Poly Tracker file */
int  xptm_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (PTM -> S3M replay) */
int  ult_probe(const uint8_t *buf, size_t len);             /* 1 = UltraTracker file */
int  xult_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (ULT -> S3M replay) */
int  sfx_probe(const uint8_t *buf, size_t len);              /* 15 / 31 = SoundFX 1.3 / 2.0, 0 = no */
int  xsfx_load(XSong *s, const uint8_t *buf, size_t len);      /* 0 = ok (-> MOD replay) */
int  dbm_probe(const uint8_t *buf, size_t len);              /* 1 = DigiBooster Pro (DBM0) */
int  xdbm_load(XSong *s, const uint8_t *buf, size_t len);      /* 0 = ok (-> XM replay) */
int  amf_probe(const uint8_t *buf, size_t len);              /* 1 = DSMI AMF ("AMF" + version 8..14) */
int  xamf_load(XSong *s, const uint8_t *buf, size_t len);      /* 0 = ok (-> MOD replay) */
int  dsm_probe(const uint8_t *buf, size_t len);              /* 1 = DSIK / Digisound DSM ("DSMF" RIFF) */
int  xdsm_load(XSong *s, const uint8_t *buf, size_t len);      /* 0 = ok (DSM -> MOD replay) */
int  asylum_probe(const uint8_t *buf, size_t len);          /* 1 = Asylum Music Format (Crusader) */
int  xasylum_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (-> MOD replay) */
int  mtm_probe(const uint8_t *buf, size_t len);             /* 1 = MultiTracker file */
int  xmtm_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (MTM -> MOD replay) */
int  psm_probe(const uint8_t *buf, size_t len);             /* 1 = Epic PSM16 file ("PSM\xFE") */
int  xpsm_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (PSM16 -> MOD replay) */
int  med_probe(const uint8_t *buf, size_t len);             /* 1 = OctaMED MMD0-MMD3 file */
int  xmed_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (MED -> MOD replay) */
int  far_probe(const uint8_t *buf, size_t len);             /* 1 = Farandole Composer file ("FAR\xFE") */
int  xfar_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (FAR -> MOD replay) */
int  mdl_probe(const uint8_t *buf, size_t len);             /* 1 = Digitrakker file ("DMDL") */
int  xmdl_load(XSong *s, const uint8_t *buf, size_t len);   /* 0 = ok (MDL -> XM replay) */
int  s669_probe(const uint8_t *buf, size_t len);            /* 1 = Composer 669 / UNIS 669 file */
int  xs669_load(XSong *s, const uint8_t *buf, size_t len);  /* 0 = ok (669 -> S3M replay) */
void xsong_free(XSong *s);

typedef struct XPlayer XPlayer;
typedef struct XXPlayer XXPlayer;
XXPlayer *xxm_new(const XSong *s, int rate);
void xxm_free(XXPlayer *p);
int xxm_render(XXPlayer *p, int16_t *out, int n);
#define XXM_STEMN 16384                       /* 3D test: the stem rings (see xm_replay.c) */
extern float xxm_stem_ring[12][XXM_STEMN]; extern volatile unsigned xxm_stem_w; extern volatile int xxm_stem_n, xxm_stem_rest; extern void *volatile xxm_stem_owner; int xxm_stem_n_for(const void *p);
extern signed char xxm_stem_map[64]; extern volatile int xxm_stem_next; void xxm_stem_reset(void);
/* the position (0 .. n-1) of channel i in the 3D test: with up to 16 channels simply i modulo n; with more (IT, big S3M) the channels that really sound are dealt out one after the other in the order they first sound */
static inline int xxm_stem_idx(int i, int nch, int n) { if (nch <= 16) return i % n; i &= 63; signed char m = xxm_stem_map[i]; if (m < 0) { m = (signed char)(xxm_stem_next++ % n); xxm_stem_map[i] = m; } return m; }
int xxm_order(const XXPlayer *p);
XPlayer *xplay_new(const XSong *s, int rate);
void xplay_free(XPlayer *p);
/* rendert n Stereo-Frames (int16 interleaved); liefert 0 am Songende */
int  xplay_render(XPlayer *p, int16_t *out, int nframes);
int  xplay_order(const XPlayer *p);
/* hardware mixer (DOS / SAM9407): the tick logic runs here, the card mixes (see the end of replay.c) */
typedef struct { const XSmp *smp; double pos, step, gl, gr; uint32_t len, ls, le; int loop, pingpong, active; unsigned gen; } XHwVoice;   /* gen: counts note starts / sample changes */
int  xplay_hw_tick(XPlayer *p);                         /* one tick without mixing; 0 at the end of the song */
int  xplay_hw_tempo(const XPlayer *p);                  /* beats per minute: a tick is 2.5 / tempo seconds */
void xplay_hw_get(const XPlayer *p, int ch, XHwVoice *o);
void xplay_hw_advance(XPlayer *p, int nsamples);        /* moves the voice positions on by nsamples output samples */
int  xplay_hw_seek(XPlayer *p, int dir);                /* previous (-1) / next (+1) order at row 0; 0 = none */
int  xplay_get_lowpass(const XPlayer *p);   /* -1 = nicht verfuegbar (XM) */
void xplay_set_lowpass(XPlayer *p, int on); /* Paula-Tiefpass (Standard: nur bei Amiga-MODs an) */
void xplay_set_fixe8(XPlayer *p, int on);   /* 1 = S8x/E8x setzen echten Pan (Original: fest 170) */
