/* TFMX (The Final Musicsystem eXtended, Chris Huelsbeck): Datenmodell, Loader, Replayer.
 * GPL-3.0-or-later. Die Semantik der Makro-/Pattern-/Trackstep-Befehle folgt dem
 * ScummVM-Decoder (audio/mods/tfmx.cpp, GPL-3.0-or-later); Code und Datenstrukturen sind eigene Arbeit. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "core.h"

typedef struct { uint16_t start, end, tempo; } TfmxSub;

typedef struct {
    uint8_t *mdat; size_t nmdat;             /* Songdatei (mdat.* / *.tfx), Kopie */
    int8_t  *smpl; size_t nsmpl;             /* Sampledatei (smpl.* / *.sam), Kopie */
    char text[6][41];                        /* 6 Textzeilen des Headers */
    TfmxSub sub[32];
    uint32_t ts, pt, mt;                     /* Offsets Trackstep-, Pattern-, Makrotabelle */
    int npat, nmac, ntrk;                    /* Eintraege bzw. Trackstep-Zeilen */
    int pal;                                 /* Header-Flag PAL (Bit 1) */
    int v1;                                  /* frueher TFMX-Replayer (ungeskalte Effekte, andere Ausfuehrungsreihenfolge) */
} TfmxSong;

/* Fehler: -1 kein TFMX, -2 beschaedigt/abgeschnitten, -3 Speicher */
TfmxSong *tfmx_load(const uint8_t *mdat, size_t nm, const uint8_t *smpl, size_t ns, int *err);
void tfmx_free(TfmxSong *s);
int tfmx_subsongs(const TfmxSong *s, int *idx, int max);  /* Indizes der echten Subsongs (mit Musik, ohne Duplikate), liefert die Anzahl (mind. 1) */
int tfmx_subsong_count(const TfmxSong *s);                /* benutzbare Subsongs (mind. 1) */

/* Dateinamen: mdat.NAME + smpl.NAME  oder  NAME.tfx + NAME.sam (Gross-/Kleinschreibung egal).
 * tfmx_partner: path = Songdatei -> out = Sampledatei. 0 ok, 1 Songname, aber Partner fehlt, -1 kein Songname. */
int tfmx_partner(const char *path, char *out, size_t cap);
int tfmx_is_sample_name(const char *path);                /* 1 bei smpl.* / *.sam */
int tfmx_is_song_name(const char *path);                  /* 1 bei mdat.* / *.tfx */

typedef struct TfmxPlayer TfmxPlayer;
TfmxPlayer *tfp_new(const TfmxSong *s, int sub, int rate);
void tfp_free(TfmxPlayer *p);
int  tfp_render(TfmxPlayer *p, int16_t *out, int nframes); /* Stereo; liefert 0 am Songende */
void tfp_set_interp(TfmxPlayer *p, int on);                  /* lineare Interpolation (Standard: an) */
int  tfp_get_lowpass(const TfmxPlayer *p);
void tfp_set_lowpass(TfmxPlayer *p, int on);                 /* Paula-Tiefpass ca. 4,9 kHz (Standard: an) */
void tfp_set_scope(TfmxPlayer *p, float *buf, int len);    /* 4 Kanaele, Ring pro Kanal */
unsigned tfp_scope_pos(const TfmxPlayer *p);
int  tfp_chan_pan(const TfmxPlayer *p, int ch);            /* 0 links, 1 rechts (Amiga: 0,3 links; 1,2 rechts) */
/* Notenansicht: Zeile = Pattern-Tick innerhalb einer Trackstep-Zeile; kind: 0 leer, 1 Note, 2 Portamento, 3 Key-Up, 4 Vibrato, 5 Huellkurve */
typedef struct { uint8_t kind, note, macro, vol; int8_t fine; } TfmxCell;
void tfp_view_prepare(TfmxPlayer *p);                      /* intern: Ansicht vorberechnen (von tfp_new aufgerufen) */
int  tfp_row(const TfmxPlayer *p);                         /* aktuelle Zeile in der Trackstep-Zeile */
int  tfp_view_rows(TfmxPlayer *p, int trackrow);           /* Zeilen der Trackstep-Zeile (0 bei Kommandozeilen) */
TfmxCell tfp_view_cell(TfmxPlayer *p, int trackrow, int row, int chan);
int  tfp_voices(const TfmxPlayer *p);                      /* 4, im 7-Stimmen-Modus 7 (Stimmen 3..6 teilen sich einen Paula-Kanal) */
int  tfp_pos(const TfmxPlayer *p);                         /* aktuelle Trackstep-Zeile */

/* Hardware-mixing interface (ngDream on the SAM9407): the player does not mix, a card plays the Paula channels as voices.
 * tfp_hw_tick: one tick without mixing (0 at the end of the song); tfp_hw_tick_hz / tfp_hw_tempo: its rate (tick = 2.5 / tempo seconds);
 * tfp_hw_get: a channel as XHwVoice (smp = tfp_hw_sample: the whole sample file as one 8 bit sample, pos / ls / le / len are byte offsets into it,
 * gen counts DMA starts); tfp_hw_advance: moves the positions on by the output samples the card has played. Channels 0 .. tfp_voices - 1. */
int    tfp_hw_tick(TfmxPlayer *p);
double tfp_hw_tick_hz(const TfmxPlayer *p);
int    tfp_hw_tempo(const TfmxPlayer *p);
const XSmp *tfp_hw_sample(const TfmxPlayer *p);
void   tfp_hw_get(const TfmxPlayer *p, int ch, XHwVoice *o);
void   tfp_hw_advance(TfmxPlayer *p, int nsamples);
void   tfp_hw_loop(const TfmxPlayer *p, int ch, uint32_t *ls, uint32_t *le); /* the loop a channel runs after the end of the running segment (AddBegin / AddLen) */
