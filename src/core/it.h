/* IT-Datenmodell + Loader (Impulse Tracker, nach Spezifikation). GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <stddef.h>

enum { IT_HAS_NOTE = 1, IT_HAS_INST = 2, IT_HAS_VOL = 4, IT_HAS_CMD = 8 };
typedef struct { uint8_t note, inst, vol, cmd, par, has; } ITCell;   /* note: 0..119, 254 = Cut, 255 = Off, 253 = Fade; cmd: 1=A .. 26=Z */

typedef struct {
    uint8_t flg, num, lpb, lpe, slb, sle;
    int16_t y[25]; uint16_t tick[25];     /* Volume/Pan: 0..64 bzw. -32..32; Pitch/Filter: -32..32 */
} ITEnv;                                   /* flg: 1 an, 2 Loop, 4 Sustain, 0x80 Filter (nur Pitch) */

typedef struct {
    int nna, dct, dca, fadeout, pps, ppc, gbv, dfp, rv, rp, ifc, ifr;
    char name[27];
    uint8_t note_map[120], smp_map[120];
    ITEnv venv, penv, pitchenv;
} ITInst;

typedef struct {
    char name[27];
    uint32_t len, lb, le, slb, sle, c5spd;
    int flags;                 /* IT-Flags: 2 16 Bit, 8 komprimiert, 16 Loop, 32 Sustain-Loop, 64 Pingpong, 128 Sustain-Pingpong */
    int is16, loop, sloop, pingpong, spingpong;
    int gvl, vol, dfp, cvt;
    int vis, vid, vir, vit;    /* Auto-Vibrato: Speed, Depth, Rate (Sweep), Typ */
    int ptft;                  /* DTM: 1 + ProTracker finetune nibble (0..15): note pitch from the ProTracker tuned period table; 0 = none */
    void *data;                /* int8_t bzw. int16_t, vorzeichenbehaftet, len Samples (links bzw. mono) */
    void *data2;               /* Stereo-Samples (IT-Flag 4, OpenMPT-Erweiterung): rechter Kanal, sonst NULL */
} ITSmp;

typedef struct {
    char title[27];
    int nord, ninst, nsmp, npat;
    int flags;                 /* 1 Stereo, 4 Instrumente, 8 linear, 16 alte Effekte, 32 Gxx-Link */
    int cwt, cmwt;
    int gv, mv, speed, tempo, sep, pwd;
    int mpt_tempo_mode;   /* OpenMPT extension chunk "..MT": 0 classic (truncated tick length), 1 alternative, 2 modern (exact fractional tick length); 0 when the file has none */
    int mpt_rpb;          /* OpenMPT extension chunk ".BPR": rows per beat (4 when the file has none) */
    int mpt_mixlevels;    /* OpenMPT extension chunk ".MMP": the mix levels of the file (0 original, 1..3 the 1.17 release candidates, 4 compatible, 5 FT2), -1 when the file has none */
    unsigned rsv;      /* header bytes 0x3C..0x3F: 0 in ModPlug files, a value in Impulse Tracker 2.14p4/p5 files (same cwtv/cmwt) */
    int okt;           /* 1 = built from an Oktalyzer module (portamento on every tick, note slides D/U/L/H as internal commands 27 down / 28 up) */
    int dtm;           /* 1 = built from a Digital Tracker module (ProTracker-like periods, libopenmpt kPeriodsAreHertz reset) */
    int schism_days;   /* Schism Tracker: Tage seit 2009-10-31 (aus cwt bzw. Header-Feld), sonst -1 */
    uint8_t chpan[64], chvol[64];
    uint8_t orders[256];
    ITInst *inst;              /* 1..ninst (Index 0 unbenutzt) */
    ITSmp *smp;                /* 1..nsmp */
    ITCell **pat;              /* npat Zeiger (NULL = leer 64 Zeilen), rows[] */
    int *rows;
    int nch;                   /* hoechster benutzter Kanal + 1 */
} ITSong;

ITSong *it_load(const uint8_t *buf, size_t len, int *err);   /* NULL bei Fehler, err < 0 */
void it_free(ITSong *s);
size_t umx_extract(uint8_t *b, size_t n);                        /* Unreal package: moves the tracker module to the start of b, returns its length (0 = none) */
int  gdm_probe(const uint8_t *b, size_t n);                       /* 1 = GDM (BWSB / 2GDM) */
uint8_t *gdm_convert(const uint8_t *b, size_t n, size_t *outn);   /* the same module as an S3M image (malloc), NULL on error */
int  okt_probe(const uint8_t *b, size_t n);                        /* 1 = Oktalyzer (OKTASONG) */
ITSong *okt_load(const uint8_t *b, size_t n, int *err);         /* OKT -> ITSong, played by the IT engine */
int  dtm_probe(const uint8_t *buf, size_t len);              /* 1 = Digital Tracker module ("D.T.") */
ITSong *dtm_load(const uint8_t *buf, size_t len, int *err);   /* DTM -> ITSong, played by the IT engine */

typedef struct ITPlayer ITPlayer;
ITPlayer *itp_new(const ITSong *s, int rate);
void itp_free(ITPlayer *p);
int itp_render(ITPlayer *p, int16_t *out, int nframes);   /* liefert 0 am Songende */

/* Hardware mixing (DOS / SAM9407): tick logic from the engine, mixing on the card */
typedef struct { const ITSmp *smp; double pos, step, gl, gr; uint32_t len, ls, le; int loop, pingpong, active, master; unsigned gen; } ITHwVoice;
int  itp_hw_tick(ITPlayer *p);                                 /* one tick without mixing; 0 at the end of the song */
int  itp_hw_tempo(const ITPlayer *p);
void itp_hw_get(const ITPlayer *p, int slot, ITHwVoice *o);     /* slot 0..191 (64 channels + NNA slots) */
void itp_hw_advance(ITPlayer *p, int nsamples);                 /* moves the voice positions on by one tick */
void itp_pos(const ITPlayer *p, int *ord, int *pat, int *row);
int  itp_hw_seek(ITPlayer *p, int dir);                     /* previous (-1) / next (+1) order at row 0, voices cut; 0 = none */
