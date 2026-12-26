/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ngPlayer - OpenGL-3.3-Oberflaeche. Renderer-Schicht (gfx.inc) stammt aus ngSid.
 *
 *   ngplayer [--screenshot out.bmp [--frames N]] [datei.mod|s3m|stm|ptm|ult|669|mtm|med|psm|far|xm|it | ordner ...]
 *
 * Tasten: Leertaste Pause, Links/Rechts Subsong (TFMX) bzw. Order spulen, Strg+Links/Rechts Order spulen, Hoch/Runter Titel, +/- Lautstaerke, R Neustart,
 *         F/F11 Vollbild, Esc Ende. Maus: Playlist anklicken, Lautstaerkebalken ziehen.
 *         Dateien/Ordner per Drag & Drop auf das Fenster.
 */
#define _DEFAULT_SOURCE
#include "font_data.h"
#include "song.h"
#include "midi.h"
#include "tfmx.h"
#include "net.h"
#include "xr.h"
#include "version.h"

#include <SDL2/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <fcntl.h>
#endif
#include <limits.h>
#ifdef _WIN32
#include "win.h"
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "gfx.inc"

/* ================================================================== Palette */
static const col BG0 = { 0.035f, 0.043f, 0.078f, 1 };
static const col BG1 = { 0.070f, 0.090f, 0.150f, 1 };
static const col CARD = { 0.082f, 0.102f, 0.168f, 1 };
static const col CARDHI = { 0.105f, 0.130f, 0.208f, 1 };
static const col EDGE = { 0.22f, 0.27f, 0.42f, 1 };
static const col TXT = { 0.92f, 0.94f, 1.0f, 1 };
static const col DIM = { 0.52f, 0.58f, 0.74f, 1 };
static const col FAINT = { 0.30f, 0.35f, 0.50f, 1 };
static const col VC[3] = { { 0.24f, 0.88f, 1.0f, 1 }, { 1.0f, 0.36f, 0.80f, 1 }, { 1.0f, 0.76f, 0.28f, 1 } };
static const col OKC = { 0.35f, 0.95f, 0.55f, 1 };
static const col WARN = { 1.0f, 0.45f, 0.35f, 1 };

/* the touch operating systems (iOS, Android): the phone layout, no volume slider (the device has its buttons), import buttons, finger drag */
#if (defined(__APPLE__) && TARGET_OS_IPHONE) || defined(__ANDROID__)
#define NG_TOUCHOS 1
#else
#define NG_TOUCHOS 0
#endif
#ifdef __ANDROID__
int android_safe_insets(float *l, float *t, float *r, float *b);    /* android_glue.c: the system bars and the display cutout in pixels */
void android_pick_files(void);                                       /* android_glue.c: the system file dialog; the chosen files arrive as drop events */
#define ios_safe_insets(w, l, t, r, b) android_safe_insets(l, t, r, b)
#define ios_pick_files android_pick_files
void android_media_update(const char *title, const char *artist, const char *album, int playing, double pos, double dur);   /* android_glue.c: the media notification (lock screen, headset buttons) */
int android_media_poll(void);                                        /* android_glue.c: a command of the notification: 0 play, 1 pause, 2 next, 3 previous, -1 none */
static volatile int g_bg;                                            /* the app is not in front: no drawing, the sound goes on (foreground service) */
#endif

/* ================================================================== Audio / Zustand */
#ifdef __EMSCRIPTEN__
#define AUDIO_SAMPLES 2048
#elif defined(__APPLE__) && TARGET_OS_IPHONE
#define AUDIO_SAMPLES 4096                         /* iOS: AirPlay and Bluetooth need larger buffers, small ones crackle */
#else
#define AUDIO_SAMPLES 1024
#endif
#define RING 8192
static int g_rate = 44100;
static int g_surr_off;                 /* Apple TV: the user switched the automatic surround off (kept in settings.ini) */
static SDL_AudioDeviceID g_dev;
#ifdef _WIN32
static int g_wsurr = -1;               /* Windows surround: -1 = automatic (the output device has 6 or 8 channels), 0 = stereo, 1 = 7.1 (Windows downmixes or virtualizes it); key U, kept in settings.ini */
static volatile int g_wout = 2;        /* the channel count the audio device was opened with: 2, 6 (5.1) or 8 (7.1); the voices of a module go to their own speakers */
#endif
static Song *g_song;
static int g_paused, g_ended;
static float g_vol = 0.8f;
static int g_midi_hw;                       /* MIDI files: 1 = the output is real MIDI hardware (key H; Linux), saved in the settings */
/* ngplayer.conf (next to settings.ini, written by hand; the player only changes the two midi lines when the MIDI output is chosen in the Setup window): midi_output = last | hardware | soundfont, midi_device = a part of the name or client:port */
static int g_conf_midi;                      /* 0 = as last time (settings.ini), 1 = always the hardware, 2 = always the SoundFont */
static char g_conf_dev[128];
static int g_hw_user_off;                    /* the hardware was switched off with H in this session: no new attempt when a MIDI file starts */
static char g_set_dev[96];                   /* the MIDI port chosen in the Setup window (client name), saved in settings.ini */
static const char *midi_dev(void) { const char *e = getenv("NGPLAYER_MIDI_OUT"); return e && *e ? e : g_conf_dev[0] ? g_conf_dev : g_set_dev[0] ? g_set_dev : NULL; }
static int vol_drag;                 /* a finger / the pointer holds the volume slider */
static volatile unsigned long long g_frames;
static float g_lag_ms = 46.0f;                 /* A/V sync: how long the picture is held back behind the rendered sound (iOS: the latency of the output route) */
static float ringL[RING], ringR[RING];
#if defined(__APPLE__) && TARGET_OS_IPHONE
#define DRING 262144                           /* iOS: 5.9 s of the output, so that the analysis can be delayed by the latency of the route (AirPlay: about 2 s) */
static float dringL[DRING], dringR[DRING];
#endif
static volatile unsigned ringpos;
static float peakL, peakR;
#ifdef _WIN32
static float g_chpk[8];                                   /* peak of every output channel since the last picture (surround output) */
#endif
static char g_error[160];

/* Zeilenwechsel-Ereignisse: der Audio-Thread meldet jede neue Zeile mit der Sample-Position, an der sie beginnt */
typedef struct { int order, pattern, row, nrows; unsigned long long frame; } RowEv;
#define EVN 1024
static RowEv evq[EVN];
static unsigned ev_w;                         /* Schreibindex (Audio-Thread) */
static unsigned long long g_rendered;         /* insgesamt gerenderte Frames */
static int g_lastord = -1, g_lastrow = -1;
static unsigned g_cb_seq;                     /* zaehlt Callbacks */
static unsigned long long g_cb_rendered;      /* g_rendered am Ende des letzten Callbacks */
static Uint64 g_cb_time;                      /* Zeitstempel des letzten Callbacks */
#if defined(__APPLE__) && TARGET_OS_IPHONE
static unsigned scope_wp(unsigned wp) {
    double el = (double)(SDL_GetPerformanceCounter() - g_cb_time) / (double)SDL_GetPerformanceFrequency() * (double)g_rate;
    if (el < 0) el = 0; if (el > AUDIO_SAMPLES) el = AUDIO_SAMPLES;
    return wp - (unsigned)AUDIO_SAMPLES + (unsigned)el;
}
#else
static unsigned scope_wp(unsigned wp) { return wp; }
#endif
static int g_resync = 1;
#ifdef __EMSCRIPTEN__
/* Web: while a new song starts, the sound is held back until the silent media element of the lock screen has its track for the song (see probe_start).
 * Each swap of that element makes iOS drop the Web Audio output for a moment; this way the drop-out happens before the first note, not in the middle of it. */
static volatile int g_hold; static Uint32 g_hold_t;
#else
#define g_hold 0
#endif

extern volatile int xxm_stem_n, xxm_stem_rest;                      /* xm_replay.c: the 3D test */
#ifdef _WIN32
#define XXM_STEMN 16384
extern float xxm_stem_ring[12][XXM_STEMN]; extern volatile unsigned xxm_stem_w; void xxm_stem_reset(void);
#endif
static void audio_cb(void *ud, Uint8 *stream, int len) {
    (void)ud;
    int16_t *o = (int16_t *)stream;
#ifdef _WIN32
    const int nc = g_wout;                                     /* 2, 6 or 8 output channels */
    int16_t st[64];                                            /* the stereo mix of one chunk when the output has more channels */
#else
    const int nc = 2;
#endif
    int n = len / (2 * nc);
    if (!g_song || g_paused || g_ended || g_hold) { if (g_song) song_midi_idle(g_song); memset(stream, 0, (size_t)len); g_resync = 1; return; }
    if (xxm_stem_n) song_stem_attach(g_song);                 /* the 3D test: this is the instance that is heard */
    int done = 0, hwmute = (song_is_midi(g_song) && midi_hardware_on()) || song_stem_active(g_song);          /* (surround: the stereo mix feeds the pictures only) */
    while (done < n) {
        int k = n - done < 32 ? n - done : 32;
#ifdef _WIN32
        int16_t *dst = nc > 2 ? st : o + done * 2;
#else
        int16_t *dst = o + done * 2;
#endif
        int got = song_render(g_song, dst, k);
        if (got < 0) got = 0;
#ifdef _WIN32
        unsigned stem_base = __atomic_load_n(&xxm_stem_w, __ATOMIC_ACQUIRE) - (unsigned)(got > 0 ? got : 0);   /* the voices of these frames were just written to the rings */
        int stem_on = nc > 2 && song_stem_active(g_song);
#endif
        for (int i = 0; i < got; i++) {
            int16_t *p = dst + i * 2;
            float l = p[0] * g_vol, r = p[1] * g_vol;
            p[0] = (int16_t)l; p[1] = (int16_t)r;
            float fl = l / 32768.0f, fr = r / 32768.0f;       /* (the picture gets the mix) */
            if (hwmute) p[0] = p[1] = 0;                         /* MIDI hardware: the SoundFont synth runs for the pictures only, the sound comes from the device */
#ifdef _WIN32
            if (nc > 2) {                                        /* surround: every voice to its own speaker (SDL order FL FR FC LFE BL BR SL SR) */
                static const int m4[4] = { 0, 1, 4, 5 }, m5[5] = { 0, 2, 1, 4, 5 }, m7[7] = { 0, 2, 1, 4, 5, 6, 7 };
                int nsn = xxm_stem_n; const int *sm = nsn == 4 ? m4 : nsn == 5 ? m5 : m7; if (nsn > 7) nsn = 7;
                int16_t *q = o + (size_t)(done + i) * (size_t)nc;
                for (int c = 0; c < nc; c++) q[c] = 0;
                if (nsn && stem_on) {
                    unsigned ri = (stem_base + (unsigned)i) & (XXM_STEMN - 1);
                    for (int j = 0; j < nsn; j++) { float v = xxm_stem_ring[j][ri] * g_vol; if (v > 1.0f) v = 1.0f; if (v < -1.0f) v = -1.0f; if (sm[j] < nc) q[sm[j]] = (int16_t)(v * 32767.0f); }
                } else { q[0] = p[0]; q[1] = p[1]; }
                for (int c = 0; c < nc && c < 8; c++) { float a = fabsf((float)q[c]) * (1.0f / 32768.0f); if (a > g_chpk[c]) g_chpk[c] = a; }
            }
#endif
            ringL[ringpos % RING] = fl; ringR[ringpos % RING] = fr;
#if defined(__APPLE__) && TARGET_OS_IPHONE
            dringL[ringpos % DRING] = fl; dringR[ringpos % DRING] = fr;
#endif
            ringpos++;
            if (fabsf(fl) > peakL) peakL = fabsf(fl);
            if (fabsf(fr) > peakR) peakR = fabsf(fr);
        }
        SongPos sp; song_pos(g_song, &sp);
        if (sp.order != g_lastord || sp.row != g_lastrow) {
            g_lastord = sp.order; g_lastrow = sp.row;
            RowEv *e = &evq[ev_w % EVN];
            e->order = sp.order; e->pattern = sp.pattern; e->row = sp.row; e->nrows = sp.nrows; e->frame = g_rendered;
            __sync_synchronize();
            ev_w++;
        }
        g_rendered += (unsigned long long)got;
        g_frames += (unsigned)got;
        done += got;
        if (got < k) { memset(o + (size_t)done * nc, 0, (size_t)(n - done) * (size_t)nc * 2); g_ended = 1; break; }
    }
    g_cb_rendered = g_rendered;
    g_cb_time = SDL_GetPerformanceCounter();
    g_cb_seq++;
}

/* ================================================================== Playlist */
typedef struct { char *path; char *key; char label[128]; int ma_id; int fmt; } entry;   /* fmt: -1 not yet determined, 0 unknown, else FMT_* */   /* key: Sortierschluessel (Ordner + Anzeigename) */
#ifdef __EMSCRIPTEN__
static void ma_need_download(int idx);        /* Mod Archive list of the web build, see below */
static void ma_sync_web(int force);
#endif
static entry *pl;
static int npl, cur = -1;
static float list_scroll;
#if defined(__APPLE__) && TARGET_OS_IPHONE
int ios_safe_insets(SDL_Window *win, float *l, float *t, float *r, float *b);      /* ios_glue.m */
int ios_is_testflight(void);                                                      /* ios_glue.m: a TestFlight build (not the App Store one) */
void ios_media_setup(void);                                                       /* ios_glue.m: lock screen / CarPlay (Now Playing, remote commands) */
void ios_media_update(const char *title, const char *artist, const char *album, int playing, double pos, double duration);
int ios_media_poll(void);
void ios_media_modes(int rnd, int rpt);                                           /* ios_glue.m: RND / RPT state for the CarPlay buttons */
void ios_media_set_list(int start, int n, const char *const *labels, const char *const *tags, const unsigned *rgb, int cur);      /* ios_glue.m: a window of the playlist for the first CarPlay screen (labels of the entries start .. start+n-1, their format tags and colours 0xRRGGBB, cur = the playing one) */
int ios_audio_event_poll(void);                                                    /* ios_glue.m: 1 = the route changed / an interruption ended (reopen the output), 2 = pause (the route fell back to the built-in speaker) */
void ios_media_set_cover_icon(const char *fmtname);                                  /* ios_glue.m: the format picture that the next ios_media_set_cover draws at the lower right ("" = none) */
void ios_media_set_cover(const unsigned char *px, int w, int h);                    /* ios_glue.m: the cover of the song (RGBA, bottom row first, as glReadPixels gives it); NULL = none */
void ios_media_set_cover_text(const char *title, const char *by, float ar, float ag, float ab, float br, float bg, float bb);   /* ios_glue.m: a cover drawn on the CPU (for the background, where the GPU may not be used): gradient from the colour a to b, title, artist */
int ios_media_set_cover_card(int kind, const char *title, const char *by, float ar, float ag, float ab, const char *rows, const char *fmtname);   /* ios_glue.m: the bundled picture card-<kind>.png of the sound card (without text) with the title, the artist and "ngPlayer" written on it, as the cover; 0 = there is none (then the CPU cover is drawn) */
float ios_output_latency_ms(void);                                               /* ios_glue.m: latency of the current output route in ms (AirPlay: ~2000) */
void ios_audio_longform(void);                                                    /* ios_glue.m: AirPlay 2 (HomePod) needs the long-form route sharing policy */
void ios_airplay_place(SDL_Window *win, float x, float y, float size, int visible);   /* ios_glue.m: the native AirPlay button over the window (points) */
int ios_music_dir(char *out, int outlen);                                          /* ios_glue.m: Documents/Music, with the files bundled with the app copied in */
void ios_pick_files(void);                                                       /* ios_glue.m: the document picker of the Files app; the chosen files are copied to Documents/Music and arrive as drop events */
int ios_carplay_connected(void);                                                  /* ios_glue.m: a CarPlay screen is connected (the cover is then the information screen also in the foreground) */
int ios_launched_in_background(void);                                         /* ios_glue.m: started by the system in the background (CarPlay / lock screen play command): do not play by itself */
int ios_app_active(void);                                                        /* ios_glue.m: the app is in the foreground */
int ios_hinge_status(SDL_Window *win);                                       /* ios_glue.m: -1 no hinge (iPhone, iPad), 1 closed, 2 partly open, 3 open (iPhone Duo) */
#endif
#if defined(__APPLE__) && TARGET_OS_OSX
void mac_airplay_place(SDL_Window *win, float x, float y, float size, int visible);   /* macos_glue.m: the AirPlay symbol over the window (opens the Sound settings) */
void mac_setup(void);                                                              /* macos_glue.m: File menu (Open...), media keys / Now Playing */
void mac_media_update(const char *title, const char *artist, const char *album, int playing, double pos, double duration);
int mac_media_poll(void);                                                          /* 0 play, 1 pause, 2 next, 3 previous, -1 nothing */
#endif
static int g_mobile;                  /* Touch-Geraet (Web): schlanker Modus mit weniger Ueberblend-Effekten */
static void view_persist(void);       /* remembers the view (web: localStorage, iOS: settings file; the desktop saves at the end) */
#if defined(__APPLE__) && TARGET_OS_TV
#define NG_TV 1                       /* Apple TV: random mode only, the Siri Remote (Left/Right = views, Select = new random module, Down/Up = the loaded modules) */
#else
#define NG_TV 0
#endif
#define NVIEW 6                       /* Pattern, Scopes, Orb, Voxel, Mixer (MIDI only), Info */
static int g_vmode;                   /* 0 = Pattern, 1 = Orb, 2 = Voxel, 3 = Scopes, 4 = Info, 5 = Mixer (MIDI files only) (key V / buttons); the tab order is VIEW_ORDER */
static float g_sa_r;                                        /* iPhone Duo closed: the width (view units) of the system status column on the right (clock, Wi-Fi, camera); the top cards stay left of it, the rest runs over the full width */
static int g_duo;                                           /* iPhone Duo opened: two pages, the left one is the phone layout, the right one shows the pattern */
static const int VIEW_ORDER[6] = { 0, 3, 1, 2, 5, 4 };   /* PATTERN, SCOPES, ORB, VOXEL, MIXER, INFO */
static int view_ok(int i);
static int nview(void);
static void view_step(int d);
static int g_portrait, g_plopen;      /* Hochformat (Handy): gestapeltes Layout, Playlist als Overlay */
static int list_follow;
static int g_pltab;                      /* playlist tab: 0 = FILES (local), 1 = MOD ARCHIVE (online) */
static int *pl_vis, nvis, cvis;        /* visible entries of the active tab, position of the playing song in it */

/* The Player modules are often named the Amiga way, with the type in front: P61A.NAME */
static int tp_prefix_name(const char *n) {
    const char *b = strrchr(n, '/'); b = b ? b + 1 : n;
    static const char *const px[] = { "p61a.", "p60a.", "p50a.", "p41a.", "p40a.", "p40b.", "p30a.", "p22a.", "p61.", "p60.", NULL };
    for (int i = 0; px[i]; i++) if (!strncasecmp(b, px[i], strlen(px[i]))) return 1;
    return 0;
}
static int is_mod_name(const char *n) {
    if (tp_prefix_name(n)) return 1;
    if (tfmx_is_song_name(n)) return 1;          /* mdat.NAME / NAME.tfx; smpl.* und .sam sind nur Sampledaten */
    const char *d = strrchr(n, '.');
    if (!d) return 0;
    static const char *ext[] = { ".mod", ".s3m", ".stm", ".ptm", ".ult", ".669", ".mtm", ".med", ".psm", ".far", ".mdl", ".mmd0", ".mmd1", ".mmd2", ".mmd3", ".xm", ".it", ".dmf", ".amf", ".dsm", ".sfx", ".ahx", ".dbm", ".dtm", ".amd", ".mad", ".a2m", ".a2t", ".hsq", ".sqx", ".sdb", ".agd", ".ha2", ".rad", ".lds", ".ld0", ".umx", ".gdm", ".ml", ".okt", ".p61a", ".p60a", ".p50a", ".p41a", ".p40a", ".p40b", ".p30a", ".p22a", ".p61", ".p60", ".aon", ".aon4", ".aon8", ".sa", ".fc", ".fc13", ".fc14", ".smod", ".bp", ".bp3", ".sndmon", ".sd1", ".sid1", ".sd2", ".sid2", NULL };
    for (int i = 0; ext[i]; i++) if (!strcasecmp(d, ext[i])) return 1;
    if (NG_MIDI && (!strcasecmp(d, ".mid") || !strcasecmp(d, ".midi") || !strcasecmp(d, ".kar") || !strcasecmp(d, ".rmi") || !strcasecmp(d, ".m32"))) return 1;      /* MIDI files (through the SoundFont) */
    return 0;
}

/* ---- File format badge in front of each list entry (colour per format) ---- */
enum { FMT_NONE, FMT_MOD, FMT_S3M, FMT_XM, FMT_IT, FMT_STM, FMT_PTM, FMT_ULT, FMT_669, FMT_MTM, FMT_MED, FMT_PSM, FMT_FAR, FMT_MDL, FMT_DMF, FMT_TFMX, FMT_AMF, FMT_SFX, FMT_AHX, FMT_DBM, FMT_DSM, FMT_DTM, FMT_AMD, FMT_MAD, FMT_A2M, FMT_HERAD, FMT_RAD, FMT_LDS, FMT_UMX, FMT_GDM, FMT_ML, FMT_OKT, FMT_TP, FMT_AON, FMT_SA, FMT_FC, FMT_BP, FMT_SD1, FMT_SD2, FMT_MIDI, FMT_COUNT };
static const char *const FMT_NAME[FMT_COUNT] = { "", "MOD", "S3M", "XM", "IT", "STM", "PTM", "ULT", "669", "MTM", "MED", "PSM", "FAR", "MDL", "DMF", "TFMX", "AMF", "SFX", "AHX", "DBM", "DSM", "DTM", "AMD", "MAD", "A2M", "HERAD", "RAD", "LDS", "UMX", "GDM", "ML", "OKT", "P61", "AON", "SA", "FC", "BP", "SD1", "SD2", "MIDI" };
static const col FMT_COL[FMT_COUNT] = {
    { 0.5f, 0.5f, 0.5f, 1 }, { 1.00f, 0.76f, 0.28f, 1 }, { 0.35f, 0.95f, 0.55f, 1 }, { 0.24f, 0.88f, 1.00f, 1 }, { 1.00f, 0.36f, 0.80f, 1 },
    { 0.30f, 0.85f, 0.75f, 1 }, { 0.65f, 0.50f, 1.00f, 1 }, { 1.00f, 0.55f, 0.25f, 1 }, { 1.00f, 0.42f, 0.38f, 1 }, { 0.75f, 0.95f, 0.30f, 1 },
    { 0.40f, 0.60f, 1.00f, 1 }, { 0.90f, 0.45f, 1.00f, 1 }, { 0.85f, 0.75f, 0.55f, 1 }, { 0.55f, 1.00f, 0.85f, 1 }, { 1.00f, 0.60f, 0.65f, 1 }, { 0.85f, 0.88f, 1.00f, 1 }, { 0.95f, 0.62f, 0.50f, 1 }, { 0.80f, 0.78f, 0.45f, 1 }, { 0.55f, 0.90f, 0.30f, 1 }, { 0.40f, 0.78f, 0.95f, 1 }, { 0.95f, 0.85f, 0.35f, 1 }, { 0.62f, 0.80f, 0.95f, 1 }, { 0.95f, 0.55f, 0.35f, 1 }, { 0.85f, 0.45f, 0.55f, 1 }, { 0.55f, 0.75f, 0.95f, 1 }, { 0.95f, 0.72f, 0.30f, 1 }, { 0.45f, 0.85f, 0.55f, 1 }, { 0.95f, 0.60f, 0.45f, 1 }, { 0.60f, 0.85f, 0.40f, 1 }, { 0.95f, 0.50f, 0.70f, 1 }, { 0.45f, 0.75f, 1.00f, 1 }, { 0.90f, 0.80f, 0.40f, 1 }, { 0.70f, 0.90f, 0.55f, 1 }, { 0.95f, 0.55f, 0.85f, 1 }, { 0.40f, 0.85f, 0.90f, 1 }, { 1.00f, 0.70f, 0.30f, 1 }, { 0.55f, 0.95f, 0.75f, 1 }, { 0.95f, 0.45f, 0.45f, 1 }, { 0.50f, 0.65f, 1.00f, 1 }, { 0.75f, 0.65f, 1.00f, 1 } };
static int fmt_from_name(const char *fn) {
    if (tp_prefix_name(fn)) return FMT_TP;
    if (tfmx_is_song_name(fn)) return FMT_TFMX;
    const char *d = strrchr(fn, '.');
    if (!d) return FMT_NONE;
    static const struct { const char *ext; int f; } map[] = { {".mod", FMT_MOD}, {".s3m", FMT_S3M}, {".xm", FMT_XM}, {".it", FMT_IT}, {".stm", FMT_STM}, {".ptm", FMT_PTM},
        {".ult", FMT_ULT}, {".669", FMT_669}, {".mtm", FMT_MTM}, {".med", FMT_MED}, {".mmd0", FMT_MED}, {".mmd1", FMT_MED}, {".mmd2", FMT_MED}, {".mmd3", FMT_MED},
        {".psm", FMT_PSM}, {".far", FMT_FAR}, {".mdl", FMT_MDL}, {".dmf", FMT_DMF}, {".amf", FMT_AMF}, {".sfx", FMT_SFX}, {".ahx", FMT_AHX}, {".dbm", FMT_DBM}, {".dsm", FMT_DSM}, {".dtm", FMT_DTM}, {".amd", FMT_AMD}, {".mad", FMT_MAD}, {".a2m", FMT_A2M}, {".a2t", FMT_A2M}, {".hsq", FMT_HERAD}, {".sqx", FMT_HERAD}, {".sdb", FMT_HERAD}, {".agd", FMT_HERAD}, {".ha2", FMT_HERAD}, {".rad", FMT_RAD}, {".lds", FMT_LDS}, {".ld0", FMT_LDS}, {".umx", FMT_UMX}, {".gdm", FMT_GDM}, {".ml", FMT_ML}, {".okt", FMT_OKT}, {".p61a", FMT_TP}, {".p60a", FMT_TP}, {".p50a", FMT_TP}, {".p41a", FMT_TP}, {".p40a", FMT_TP}, {".p40b", FMT_TP}, {".p30a", FMT_TP}, {".p22a", FMT_TP}, {".p61", FMT_TP}, {".p60", FMT_TP}, {".aon", FMT_AON}, {".aon4", FMT_AON}, {".aon8", FMT_AON}, {".sa", FMT_SA}, {".fc", FMT_FC}, {".fc13", FMT_FC}, {".fc14", FMT_FC}, {".smod", FMT_FC}, {".bp", FMT_BP}, {".bp3", FMT_BP}, {".sndmon", FMT_BP}, {".sd1", FMT_SD1}, {".sid1", FMT_SD1}, {".sd2", FMT_SD2}, {".sid2", FMT_SD2}, { NULL, 0 } };
    for (int i = 0; map[i].ext; i++) if (!strcasecmp(d, map[i].ext)) return map[i].f;
    if (!strcasecmp(d, ".mid") || !strcasecmp(d, ".midi") || !strcasecmp(d, ".kar") || !strcasecmp(d, ".rmi") || !strcasecmp(d, ".m32")) return FMT_MIDI;      /* MIDI files: the badge (they play only where NG_MIDI is on) */
    return FMT_NONE;
}
/* Mod Archive downloads are all cached as <id>.mod, so look at the file contents */
static int fmt_sniff(const char *path) {
    unsigned char b[1100]; size_t n = 0; FILE *f = fopen(path, "rb");
    if (f) { n = fread(b, 1, sizeof b, f); fclose(f); }
    if (n < 4) return FMT_NONE;
    if (n >= 128 && (!memcmp(b + 60, "SONG", 4) || !memcmp(b + 124, "SO31", 4))) return FMT_SFX;   /* SoundFX */
    if (n >= 16 && !memcmp(b, "DBM0", 4)) return FMT_DBM;
    if (n >= 16 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "DSMF", 4)) return FMT_DSM;   /* DSIK DSM */
    if (n >= 14 && !memcmp(b, "THX", 3) && b[3] <= 1) return FMT_AHX;   /* AHX */
    if (!memcmp(b, "IMPM", 4)) return FMT_IT;
    if (n >= 22 && !memcmp(b, "D.T.", 4)) return FMT_DTM;
    if (n >= 130 && !memcmp(b, "MAD+", 4)) return FMT_MAD;
    if (n >= 18 && !memcmp(b, "RAD by REALiTY!!", 16)) return FMT_RAD;
    if (n >= 20 && (!memcmp(b, "_A2module_", 10) || !memcmp(b, "_A2tiny_module_", 15))) return FMT_A2M;
    if (n >= 1072 && (!memcmp(b + 1062, "<o\xefQU\xeeRoR", 9) || !memcmp(b + 1062, "MaDoKaN96", 9))) return FMT_AMD;
    if (n >= 17 && !memcmp(b, "Extended Module: ", 17)) return FMT_XM;
    if (n > 0x30 && !memcmp(b + 0x2C, "SCRM", 4)) return FMT_S3M;
    if (n > 0x30 && !memcmp(b + 0x2C, "PTMF", 4)) return FMT_PTM;
    if (!memcmp(b, "MMD", 3) && b[3] >= '0' && b[3] <= '3') return FMT_MED;
    if (!memcmp(b, "MTM", 3)) return FMT_MTM;
    if (!memcmp(b, "DDMF", 4)) return FMT_DMF;
    if (!memcmp(b, "DMDL", 4)) return FMT_MDL;
    if (!memcmp(b, "FAR\xFE", 4)) return FMT_FAR;
    if (n >= 24 && !memcmp(b, "ASYLUM Music Format V1.0", 24)) return FMT_AMF;      /* Crusader */
    if (!memcmp(b, "AMF", 3) && b[3] >= 8 && b[3] <= 14) return FMT_AMF;           /* DSMI */
    if (!memcmp(b, "PSM\xFE", 4) || !memcmp(b, "PSM ", 4)) return FMT_PSM;
    if (!memcmp(b, "MAS_UTrack_V00", 14)) return FMT_ULT;
    if ((b[0] == 'i' && b[1] == 'f') || (b[0] == 'J' && b[1] == 'N')) return FMT_669;
    if (n > 0x30 && !memcmp(b + 0x14, "!Scream!", 8)) return FMT_STM;
    if (n > 0x30 && !memcmp(b + 0x14, "BMOD2STM", 8)) return FMT_STM;
    if (n >= 1084) { const unsigned char *m = b + 1080; if (!memcmp(m, "M.K.", 4) || !memcmp(m, "M!K!", 4) || !memcmp(m, "FLT", 3) || !memcmp(m, "CD81", 4) || !memcmp(m, "OKTA", 4) || (m[1] == 'C' && m[2] == 'H' && m[3] == 'N') || (m[2] == 'C' && m[3] == 'H')) return FMT_MOD; }
    return FMT_NONE;
}
static int entry_fmt(entry *e) {
    if (e->fmt < 0) { const char *b = strrchr(e->path, '/'); e->fmt = e->ma_id > 0 ? fmt_sniff(e->path) : fmt_from_name(b ? b + 1 : e->path); if (e->ma_id > 0 && e->fmt == FMT_NONE) e->fmt = fmt_from_name(b ? b + 1 : e->path); }
    return e->fmt;
}
/* Draws the badge at (x, y = top) and returns the width to advance (the same for every format so the names line up) */
#define FMT_BADGE_W 36.0f
static float draw_fmt_badge_f(float x, float y, int f, int isc) {
    if (f > 0 && f < FMT_COUNT) {
        float tw = text_width(FMT_NAME[f], 10.5f);
        rrect(x, y, FMT_BADGE_W, 17, 4, alpha(FMT_COL[f], isc ? 0.32f : 0.20f));
        text(x + (FMT_BADGE_W - tw) / 2, y + 2.5f, 10.5f, FMT_COL[f], FMT_NAME[f]);
    }
    return FMT_BADGE_W + 7.0f;
}
static float draw_fmt_badge(float x, float y, entry *e, int isc) { return draw_fmt_badge_f(x, y, entry_fmt(e), isc); }

#ifdef _WIN32
/* Windows: paths from the command line, drag & drop and the file dialog come with '\\'; the player works with '/' (Windows takes both) */
#define WIN_SLASH(path) char path##_w[PATH_MAX * 2]; snprintf(path##_w, sizeof path##_w, "%s", path); for (char *q_ = path##_w; *q_; q_++) if (*q_ == '\\') *q_ = '/'; path = path##_w
#else
#define WIN_SLASH(path) (void)0
#endif
static void add_file(const char *path) {
    WIN_SLASH(path);
    pl = (entry *)realloc(pl, sizeof(entry) * (size_t)(npl + 1));
    pl[npl].path = strdup(path);
    pl[npl].ma_id = 0;                           /* >0: stammt vom The Mod Archive (Modul-ID) */
    pl[npl].fmt = -1;
    const char *b = strrchr(path, '/');
    const char *fn = b ? b + 1 : path;
    if (tfmx_is_song_name(fn)) {                 /* TFMX: Namensschema mdat.X / X.tfx ist kein sinnvoller Anzeigename */
        char nm[128];
        size_t n = strlen(fn);
        if (!strncasecmp(fn, "mdat.", 5)) snprintf(nm, sizeof nm, "%s", fn + 5);
        else { snprintf(nm, sizeof nm, "%s", fn); if (n > 4) nm[n - 4] = 0; }
        snprintf(pl[npl].label, sizeof pl[npl].label, "%s TFMX", nm);
    } else snprintf(pl[npl].label, sizeof pl[npl].label, "%s", fn);
    if (strstr(path, "/modarchive/")) {          /* kept download: <id>.mod in the modarchive folder (iOS) is a Mod Archive song again, after a restart too */
        char *e; long id = strtol(fn, &e, 10);
        if (e != fn && id > 0 && !strcasecmp(e, ".mod")) { pl[npl].ma_id = (int)id; snprintf(pl[npl].label, sizeof pl[npl].label, "ModArchive #%ld", id); }
    }
    {   /* Sortierschluessel: Ordner + Anzeigename, damit TFMX-Songs nach ihrem Namen (nicht nach 'mdat.') einsortiert werden */
        size_t dl = b ? (size_t)(b + 1 - path) : 0;
        size_t kl = dl + strlen(pl[npl].label) + 1;
        pl[npl].key = (char *)malloc(kl);
        if (pl[npl].key) { memcpy(pl[npl].key, path, dl); strcpy(pl[npl].key + dl, pl[npl].label); }
    }
    npl++;
}

static int cmp_entry(const void *a, const void *b) {
    const entry *x = (const entry *)a, *y = (const entry *)b;
    return strcasecmp(x->key ? x->key : x->path, y->key ? y->key : y->path);
}

static void add_path(const char *path, int depth) {
    WIN_SLASH(path);
    struct stat st;
    if (stat(path, &st)) return;
    if (S_ISDIR(st.st_mode)) {
        if (depth > 4) return;
        DIR *d = opendir(path);
        if (!d) return;
        int first = npl;
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            char sub[1024];
            snprintf(sub, sizeof sub, "%s/%s", path, de->d_name);
            add_path(sub, depth + 1);
        }
        closedir(d);
        qsort(pl + first, (size_t)(npl - first), sizeof(entry), cmp_entry);
    } else if (is_mod_name(path)) {
        add_file(path);
    }
}

static void unload(void) {
    if (g_dev) SDL_LockAudioDevice(g_dev);
    Song *old = g_song;
    g_song = NULL;
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    song_close(old);
}

static int ov_reset, view_reset = 1;
static float pat_disp;
static int pat_last_order = -1, pat_last_nrows = 64, pat_ch0;

#if defined(__APPLE__) && TARGET_OS_IPHONE
#define SCOPE_LEN 8192                              /* iOS: more than one audio buffer (4096) plus the window of a scope */
#else
#define SCOPE_LEN 2048
#endif
static float g_scope[64 * SCOPE_LEN];
/* The write position of the scope buffers jumps by one audio buffer per callback (iOS: 4096 samples = about 11 times a second), the picture would too. The window
 * follows the time instead: it is one buffer behind the newest sample right after a callback and slides up to it until the next one. */
static unsigned scope_wp(unsigned wp);

static int g_open_sub;   /* gewaehlter Subsong (TFMX), bleibt bei R/Spulen erhalten */

/* List label: Mod Archive titles are cut to 20 characters + "..." and always get a separate "#ID" tag (drawn after the title,
 * so fit_text can never cut it off), so the module can always be found again. tag stays empty for other entries. */
/* A title that is too long for its row: for the playing row (and the row under the pointer) the text runs slowly to the end and back
 * instead of being cut with "...". There is no clipping in the drawing layer, so the text moves in whole characters. slot 0 = playing row,
 * slot 1 = row under the pointer; the run starts (with a pause) when the row becomes active. */
static void marquee_fit(char *s, float maxw, float size, int slot, int id, int active) {
    if (!active || text_width(s, size) <= maxw) { fit_text(s, maxw, size); return; }
    static int mid[2] = { -1, -1 }; static Uint32 mt0[2], mlast[2];
    Uint32 now = SDL_GetTicks();
    if (mid[slot] != id || now - mlast[slot] > 300) { mid[slot] = id; mt0[slot] = now; }
    mlast[slot] = now;
    int off[300], nc = 0;                                           /* byte offset of every character (UTF-8) */
    for (int i = 0; s[i] && nc < 299; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) off[nc++] = i;
    off[nc] = (int)strlen(s);
    int last = 0;                                                    /* the first start from which the rest fits */
    while (last < nc - 1) { if (text_width(s + off[last], size) <= maxw) break; last++; }
    if (last <= 0) { fit_text(s, maxw, size); return; }
    const float pause = 1.4f, speed = 5.0f;                          /* seconds, characters per second */
    float run = (float)last / speed, per = 2 * (pause + run), t = fmodf((now - mt0[slot]) / 1000.0f, per), pos;
    if (t < pause) pos = 0; else if (t < pause + run) pos = (t - pause) * speed; else if (t < 2 * pause + run) pos = (float)last; else pos = (float)last - (t - 2 * pause - run) * speed;
    int a = (int)(pos + 0.5f); if (a < 0) a = 0; if (a > last) a = last;
    int e = a; char tmp[300];
    while (e < nc) {                                                 /* as many characters as fit */
        int n = off[e + 1] - off[a]; if (n >= (int)sizeof tmp) break;
        memcpy(tmp, s + off[a], (size_t)n); tmp[n] = 0;
        if (text_width(tmp, size) > maxw) break;
        e++;
    }
    int n = off[e] - off[a]; memmove(s, s + off[a], (size_t)n); s[n] = 0;
}

static void list_label(char *dst, size_t cap, char *tag, size_t tcap, const entry *e) {
    snprintf(dst, cap, "%s", e->label); tag[0] = 0;
    if (e->ma_id <= 0) return;
    char id[24]; snprintf(id, sizeof id, "#%d", e->ma_id);
    { size_t b = 0; while (dst[b] == ' ' || dst[b] == '\t') b++; if (!dst[b]) snprintf(dst, cap, "ModArchive"); }   /* empty title */
    size_t n = strlen(dst), il = strlen(id);
    snprintf(tag, tcap, " %s", id);
    if (n >= il && !strcmp(dst + n - il, id)) {              /* no title found: label is "ModArchive #172325" -> ID flush right as well */
        n -= il; while (n > 0 && dst[n - 1] == ' ') n--;
        dst[n] = 0; return;
    }
    int chars = 0; size_t cut = 0;
    for (size_t i = 0; i < n; i++) { if (((unsigned char)dst[i] & 0xC0) != 0x80) { if (chars == 20) { cut = i; break; } chars++; } }
    if (!cut) return;
    while (cut > 0 && dst[cut - 1] == ' ') cut--;
    snprintf(dst + cut, cap - cut, "...");
}
#if defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
static void probe_start(int idx);
#endif
static void play_index_sub(int idx, int sub) {
    if (idx < 0 || idx >= npl) return;
#ifdef __EMSCRIPTEN__
    /* Web: Mod Archive entries restored from the saved list have no file yet (the virtual file system is empty after a reload): fetch it first */
    if (pl[idx].ma_id > 0 && access(pl[idx].path, R_OK)) { ma_need_download(idx); return; }
#endif
    char err[128] = "";
    Song *s = song_open_sub(pl[idx].path, g_rate, sub, err, sizeof err);
    unload();
    cur = idx;
#ifdef __EMSCRIPTEN__
    /* Adresszeile = teilbarer Link: #<ID> bei Mod-Archive-Titeln, sonst ohne Hash (replaceState loest kein hashchange aus) */
    EM_ASM({ try { history.replaceState(null, '', $0 ? '#' + $0 : location.pathname + location.search); } catch (e) {} }, pl[idx].ma_id);
#endif
    song_set_mute(0);
    list_follow = 1;
    if (g_pltab != 2) g_pltab = pl[idx].ma_id > 0;                  /* (the FAV tab stays) */
    g_frames = 0; g_ended = 0; g_paused = 0;
    pat_last_order = -1; pat_disp = 0; pat_ch0 = 0;
    ov_reset = 1;
    ringpos = 0; memset(ringL, 0, sizeof ringL); memset(ringR, 0, sizeof ringR);
#if defined(__APPLE__) && TARGET_OS_IPHONE
    memset(dringL, 0, sizeof dringL); memset(dringR, 0, sizeof dringR);
#endif
    if (!s) { snprintf(g_error, sizeof g_error, "%s: %s", pl[idx].label, err); return; }
    g_error[0] = 0;
    memset(g_scope, 0, sizeof g_scope);
    song_scope_enable(s, g_scope, SCOPE_LEN);
#ifdef __EMSCRIPTEN__
    g_hold = 1; g_hold_t = SDL_GetTicks();         /* released again in probe_start, at the latest after 700 ms (media_sync) */
#endif
    if (g_dev) SDL_LockAudioDevice(g_dev);
    if (NG_HWMIDI && g_conf_midi == 1 && !g_hw_user_off && song_is_midi(s) && !midi_hardware_on()) g_midi_hw = midi_set_hardware(1, midi_dev());      /* ngplayer.conf: always the hardware; it was not there at the start: try again */
    g_song = s;
    g_rendered = 0; g_lastord = g_lastrow = -1; g_resync = 1;
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    view_reset = 1;
    g_open_sub = s ? song_subsong(s) : 0;
#if defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
    probe_start(s ? idx : -1);        /* length of the song for the lock screen */
#endif
}
static void play_index(int idx) { play_index_sub(idx, 0); }

/* ================================================================== Analyse (FFT, Spektrum, Pegel) */
#define NBANDS 64
#define FFTN 2048
static float band[NBANDS], bandpk[NBANDS], bandhold[NBANDS];
static float vu[2], vupk[2], vuhold[2];
#ifdef _WIN32
static float vu8[8], vupk8[8], vuhold8[8];             /* the same for the channels of the surround output */
#endif
static float g_beat;    /* 1 bei erkanntem Beat, klingt schnell ab: treibt den Puls der Soundchip-Grafik */
static float scopeL[RING], scopeR[RING];   /* Momentaufnahme fuer die Anzeige */

static void fft(double *re, double *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        double ang = -2 * M_PI / len, wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < n; i += len) {
            double cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = i + k + len / 2;
                double tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                double nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
}

static void analyse(float dt) {
    static double re[FFTN], im[FFTN], win[FFTN];
    static int init;
    if (!init) { for (int i = 0; i < FFTN; i++) win[i] = 0.5 - 0.5 * cos(2 * M_PI * i / (FFTN - 1.0)); init = 1; }
    float pl_, pr_;
    unsigned pos;
    if (g_dev) SDL_LockAudioDevice(g_dev);
#if defined(__APPLE__) && TARGET_OS_IPHONE
    {   /* the picture follows the sound that is heard, not the sound that was just rendered: the window of the analysis ends g_lag_ms before the newest sample */
        unsigned lagS = (unsigned)(g_lag_ms * (float)g_rate / 1000.0f); if (lagS > DRING - RING - 1) lagS = DRING - RING - 1;
        static unsigned last_end;
        pos = ringpos; unsigned end = pos - lagS;
        for (int i = 0; i < RING; i++) { unsigned k = (end - RING + (unsigned)i) % DRING; scopeL[i] = dringL[k]; scopeR[i] = dringR[k]; }
        unsigned nn = end - last_end; if ((int)nn < 0 || nn > 16384) nn = 16384;
        float kl = 0, kr = 0;
        for (unsigned i = 0; i < nn; i++) { unsigned k = (end - nn + i) % DRING; float a = fabsf(dringL[k]), b = fabsf(dringR[k]); if (a > kl) kl = a; if (b > kr) kr = b; }
        last_end = end; pl_ = kl; pr_ = kr; peakL = peakR = 0;
    }
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
#else
    memcpy(scopeL, ringL, sizeof ringL); memcpy(scopeR, ringR, sizeof ringR);
    pos = ringpos; pl_ = peakL; pr_ = peakR; peakL = peakR = 0;
#ifdef _WIN32
    float cpk[8]; memcpy(cpk, g_chpk, sizeof cpk); memset(g_chpk, 0, sizeof g_chpk);
#endif
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    /* Ringpuffer linearisieren: aelteste Probe zuerst */
    static float lin[RING][2];
    for (int i = 0; i < RING; i++) { unsigned k = (pos + (unsigned)i) % RING; lin[i][0] = scopeL[k]; lin[i][1] = scopeR[k]; }
    for (int i = 0; i < RING; i++) { scopeL[i] = lin[i][0]; scopeR[i] = lin[i][1]; }
#endif
    for (int i = 0; i < FFTN; i++) { int k = RING - FFTN + i; re[i] = 0.5 * (scopeL[k] + scopeR[k]) * win[i]; im[i] = 0; }
    fft(re, im, FFTN);
    float mag[FFTN / 2 + 1];
    for (int i = 0; i <= FFTN / 2; i++) mag[i] = (float)(sqrt(re[i % FFTN] * re[i % FFTN] + im[i % FFTN] * im[i % FFTN]) / (FFTN / 4.0));
    double fmin = 40.0, fmax = 17000.0, binhz = (double)g_rate / FFTN;
    for (int b = 0; b < NBANDS; b++) {
        double f0 = fmin * pow(fmax / fmin, (double)b / NBANDS), f1 = fmin * pow(fmax / fmin, (double)(b + 1) / NBANDS);
        double b0 = f0 / binhz, b1 = f1 / binhz;
        float m = 0;
        if (b1 - b0 < 1.0) {
            double c = (b0 + b1) / 2; int i0 = (int)c; double fr = c - i0;
            m = (float)(mag[i0] * (1 - fr) + mag[i0 + 1] * fr);
        } else {
            for (int i = (int)ceil(b0); i <= (int)b1 && i <= FFTN / 2; i++) if (mag[i] > m) m = mag[i];
        }
        float db = 20.0f * log10f(m + 1e-7f);
        float val = (db + 66.0f) / 66.0f + (float)b / NBANDS * 0.10f;
        if (val < 0) val = 0;
        if (val > 1) val = 1;
        if (val > band[b]) band[b] += (val - band[b]) * 0.65f;
        else { band[b] -= dt * 1.3f; if (band[b] < val) band[b] = val; }
        if (band[b] >= bandpk[b]) { bandpk[b] = band[b]; bandhold[b] = 0.45f; }
        else if (bandhold[b] > 0) bandhold[b] -= dt;
        else { bandpk[b] -= dt * 0.55f; if (bandpk[b] < band[b]) bandpk[b] = band[b]; }
    }
    {   /* Beat: Bass oder Hi-Hat/Rauschen springt ueber den eigenen gleitenden Mittelwert (Schlaege) */
        static float slow[2], last[2], since = 1;
        float e[2] = { 0, 0 };
        int lo1 = (int)(220.0 / binhz) + 1, h0 = (int)(3500.0 / binhz), h1 = (int)(12000.0 / binhz);
        for (int i = 1; i <= lo1; i++) e[0] += mag[i] * mag[i];
        for (int i = h0; i <= h1 && i <= FFTN / 2; i++) e[1] += mag[i] * mag[i];
        e[0] = sqrtf(e[0]); e[1] = sqrtf(e[1]);
        since += dt;
        int hitb = 0;
        for (int k = 0; k < 2; k++) {
            if (e[k] > 1.5f * slow[k] + 0.006f && e[k] > 1.10f * last[k]) hitb = 1;
            slow[k] += (e[k] - slow[k]) * (1.0f - expf(-dt / 0.40f));
            last[k] = e[k];
        }
        if (hitb && since > 0.11f) { g_beat = 1; since = 0; }
        g_beat *= expf(-dt * 7.0f);
    }
    float pk[2] = { pl_, pr_ };
    for (int c = 0; c < 2; c++) {
        float db = 20.0f * log10f(pk[c] + 1e-6f), val = (db + 48.0f) / 48.0f;
        if (val < 0) val = 0;
        if (val > 1) val = 1;
        if (val > vu[c]) vu[c] = val; else { vu[c] -= dt * 1.6f; if (vu[c] < val) vu[c] = val; }
        if (vu[c] >= vupk[c]) { vupk[c] = vu[c]; vuhold[c] = 0.8f; }
        else if (vuhold[c] > 0) vuhold[c] -= dt;
        else { vupk[c] -= dt * 0.5f; if (vupk[c] < vu[c]) vupk[c] = vu[c]; }
    }
#ifdef _WIN32
    for (int c = 0; c < 8; c++) {
        float db = 20.0f * log10f(cpk[c] + 1e-6f), val = (db + 48.0f) / 48.0f;
        if (val < 0) val = 0;
        if (val > 1) val = 1;
        if (val > vu8[c]) vu8[c] = val; else { vu8[c] -= dt * 1.6f; if (vu8[c] < val) vu8[c] = val; }
        if (vu8[c] >= vupk8[c]) { vupk8[c] = vu8[c]; vuhold8[c] = 0.8f; }
        else if (vuhold8[c] > 0) vuhold8[c] -= dt;
        else { vupk8[c] -= dt * 0.5f; if (vupk8[c] < vu8[c]) vupk8[c] = vu8[c]; }
    }
#endif
}

/* ================================================================== UI-Helfer */
#define MOB_BTN_W 34.0f                                           /* width of the per-row menu button (touch devices) */
static float mx, my;
static int click, clickx, clicky, mouse_down, click_ctrl;
static int rclick, rclickx, rclicky;                       /* right mouse button */
static int lp_on, lp_fired, lp_swallow, lp_x, lp_y;        /* long press on a touch screen = right click */
static Uint32 lp_t;
static int sw_idx = -1; static float sw_off, sw_tgt;       /* swipe actions of a list row (touch): the entry and how far its row is shifted (< 0 left, > 0 right) */
static int ctx_idx = -1, ctx_favk = -1; static float ctx_x, ctx_y;      /* ctx_favk: the menu of an entry of the FAV tab (Share, Remove favorite) */        /* context menu ("Share") of a Mod Archive entry in the list */
static float toast_t; static char toast_txt[48];
#ifdef _WIN32
static void settings_save(void);
/* ---- Windows surround: the audio device is opened with 6 or 8 channels, the voices of the module go to their own speakers (Windows Sonic / Dolby Atmos for Headphones, or a real 5.1 / 7.1 setup) --- */
static int win_out_want(void) {
    if (g_wsurr == 0) return 2;
    if (g_wsurr == 1) return 8;
    SDL_AudioSpec ds; char *nm = NULL; int ch = 2; SDL_zero(ds);
    if (SDL_GetDefaultAudioInfo(&nm, &ds, 0) == 0) ch = ds.channels;
    if (nm) SDL_free(nm);
    fprintf(stderr, "Audio: the default output device has %d channels\n", ch);
    return ch >= 8 ? 8 : ch >= 6 ? 6 : 2;
}
static void win_audio_open(void) {
    if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
    int wc = win_out_want();
    for (;;) {
        SDL_AudioSpec want, have; SDL_zero(want); SDL_zero(have);
        want.freq = g_rate; want.format = AUDIO_S16SYS; want.channels = (Uint8)wc; want.samples = AUDIO_SAMPLES; want.callback = audio_cb;
        g_wout = wc;
        g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (g_dev && have.channels == wc) { g_rate = have.freq; SDL_PauseAudioDevice(g_dev, 0); fprintf(stderr, "Audio: %d channels\n", wc); return; }
        if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
        if (wc <= 2) { g_wout = 2; return; }
        wc = 2;                                                   /* the multichannel output did not open: stereo as before */
    }
}
static void win_surr_sync(void) {                                /* every frame: which voices the engines hand out for the song that plays (0 = none: stereo mix) */
    int want = 0;
    if (g_wout > 2 && g_song) {
        const char *f = song_format(g_song);
        static const char *const ok[] = { "XM", "DBM", "MDL", "IT", "OKT", "DTM", "S3M", "STM", "669", "ULT", "PTM", "MTM", "FAR", "PSM", "AMF", "DSM", "MED", "SFX" };
        if (!strcmp(f, "MOD")) want = 4;
        else for (unsigned k = 0; k < sizeof ok / sizeof *ok; k++) if (!strcmp(f, ok[k])) want = g_wout >= 8 ? 7 : 5;
    }
    if (want != xxm_stem_n) { xxm_stem_reset(); xxm_stem_n = want; }
}
static void win_surr_set(int mode) {                             /* the Setup window: 0 = automatic, 1 = stereo, 2 = surround (7.1 or the device's own 5.1) */
    int w = mode == 0 ? -1 : mode == 1 ? 0 : 1;
    if (w == g_wsurr) return;
    g_wsurr = w;
    win_audio_open();
    if (g_wout <= 2) snprintf(toast_txt, sizeof toast_txt, g_wsurr == 1 ? "Surround: no multichannel output" : "Stereo");
    else snprintf(toast_txt, sizeof toast_txt, "Surround: %d channels", g_wout);
    toast_t = 2.2f; settings_save();
}
#endif
/* ---- Favorites: Mod Archive modules (id + title), the FAV tab of the list. favorites.txt next to settings.ini ("id<TAB>title" per line), in the browser localStorage ---- */
typedef struct { int id; char title[96]; char path[512]; char dev[96]; } fav_t;      /* dev: a MIDI file plays on this output (a port key, "sf" = the SoundFont, "" = as chosen in the Setup window) */      /* id > 0: a Mod Archive module; id == 0: a file on the disk (path; gone = removed from the favorites) */
#define FAV_MAX 512
static fav_t g_fav[FAV_MAX]; static int g_nfav;
static int settings_path(char *out, size_t n, int mkdir_p);
static void ma_start_id(int id);
static int ma_busy(void);
#ifdef __EMSCRIPTEN__
EM_JS(void, web_fav_store, (const char *s), { try { localStorage.setItem('ngp.favs', UTF8ToString(s)); } catch (e) {} });
EM_JS(void, web_fav_fetch, (char *buf, int cap), { var s = ''; try { s = localStorage.getItem('ngp.favs') || ''; } catch (e) {} stringToUTF8(s, buf, cap); });
#endif
static int fav_find(int id) { if (id <= 0) return -1; for (int i = 0; i < g_nfav; i++) if (g_fav[i].id == id) return i; return -1; }
static int fav_find_path(const char *p) { if (!p || !*p) return -1; for (int i = 0; i < g_nfav; i++) if (g_fav[i].id == 0 && !strcmp(g_fav[i].path, p)) return i; return -1; }
static void fav_save(void) {
#ifdef __EMSCRIPTEN__
    static char t[FAV_MAX * 112 + 16]; size_t n = 0; t[0] = 0;
    for (int i = 0; i < g_nfav; i++) if (g_fav[i].id > 0) n += (size_t)snprintf(t + n, sizeof t - n, "%d\t%s\n", g_fav[i].id, g_fav[i].title);
    web_fav_store(t);
#else
    char path[1000], *sl; FILE *f;
    if (!settings_path(path, sizeof path, 1) || !(sl = strrchr(path, '/'))) return;
    snprintf(sl + 1, sizeof path - (size_t)(sl + 1 - path), "favorites.txt");
    if (!(f = fopen(path, "w"))) return;
    for (int i = 0; i < g_nfav; i++) { if (g_fav[i].id > 0) fprintf(f, "%d\t%s\n", g_fav[i].id, g_fav[i].title); else if (g_fav[i].dev[0]) fprintf(f, "F\t%s\t%s\t%s\n", g_fav[i].path, g_fav[i].title, g_fav[i].dev); else fprintf(f, "F\t%s\t%s\n", g_fav[i].path, g_fav[i].title); }      /* "F<TAB>path<TAB>title": a file (older versions skip the line) */
    fclose(f);
#endif
}
static void fav_load(void) {
    g_nfav = 0;
#ifdef __EMSCRIPTEN__
    static char buf[FAV_MAX * 112 + 16]; web_fav_fetch(buf, sizeof buf);
    for (char *ln = strtok(buf, "\n"); ln && g_nfav < FAV_MAX; ln = strtok(NULL, "\n")) {
        char *tab = strchr(ln, '\t'); int id = atoi(ln); if (id <= 0) continue;
        g_fav[g_nfav].id = id; snprintf(g_fav[g_nfav].title, sizeof g_fav[g_nfav].title, "%s", tab && tab[1] ? tab + 1 : "ModArchive"); g_nfav++;
    }
#else
    char path[1000], line[256], *sl; FILE *f;
    if (!settings_path(path, sizeof path, 0) || !(sl = strrchr(path, '/'))) return;
    snprintf(sl + 1, sizeof path - (size_t)(sl + 1 - path), "favorites.txt");
    if (!(f = fopen(path, "r"))) return;
    int gone = 0;
    while (fgets(line, sizeof line, f) && g_nfav < FAV_MAX) {
        char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
        if (line[0] == 'F' && line[1] == '\t') {                  /* a file on the disk: kept only while it exists */
            char *pa = line + 2, *tb = strchr(pa, '\t'), *dv = NULL; if (tb) { *tb++ = 0; dv = strchr(tb, '\t'); if (dv) *dv++ = 0; }
            if (!*pa) continue;
            if (access(pa, R_OK)) { gone = 1; continue; }
            fav_t *e = &g_fav[g_nfav]; e->id = 0; snprintf(e->path, sizeof e->path, "%s", pa); snprintf(e->title, sizeof e->title, "%s", tb && *tb ? tb : "file"); snprintf(e->dev, sizeof e->dev, "%s", dv ? dv : ""); g_nfav++;
            continue;
        }
        char *tab = strchr(line, '\t'); int id = atoi(line); if (id <= 0) continue;
        g_fav[g_nfav].id = id; g_fav[g_nfav].path[0] = 0; g_fav[g_nfav].dev[0] = 0; snprintf(g_fav[g_nfav].title, sizeof g_fav[g_nfav].title, "%s", tab && tab[1] ? tab + 1 : "ModArchive"); g_nfav++;
    }
    fclose(f);
    if (gone) fav_save();                                          /* files that are no longer there are taken out of the favorites file too */
#endif
}
static void fav_toggle(int id, const char *title) {                  /* a favorite on / off (the title is what the FAV tab shows) */
    int k = fav_find(id);
    if (k >= 0) { memmove(g_fav + k, g_fav + k + 1, sizeof(fav_t) * (size_t)(g_nfav - k - 1)); g_nfav--; snprintf(toast_txt, sizeof toast_txt, "Removed from favorites"); }
    else if (g_nfav < FAV_MAX) {
        g_fav[g_nfav].id = id; snprintf(g_fav[g_nfav].title, sizeof g_fav[g_nfav].title, "%s", title && *title ? title : "ModArchive");
        for (char *c = g_fav[g_nfav].title; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
        g_nfav++; snprintf(toast_txt, sizeof toast_txt, "Added to favorites");
    }
    toast_t = 1.8f; fav_save();
}
static int fav_find_entry(int i) { if (i < 0 || i >= npl) return -1; return pl[i].ma_id > 0 ? fav_find(pl[i].ma_id) : fav_find_path(pl[i].path); }      /* the favorite of a list entry (a Mod Archive id or the path of a file) */
static void fav_remove_k(int k) {
    if (k < 0 || k >= g_nfav) return;
    memmove(g_fav + k, g_fav + k + 1, sizeof(fav_t) * (size_t)(g_nfav - k - 1)); g_nfav--;
    snprintf(toast_txt, sizeof toast_txt, "Removed from favorites"); toast_t = 1.8f; fav_save();
}
static void fav_toggle_entry(int idx) {          /* a list entry: favorite on / off (a Mod Archive module by its id, a file by its path) */
    if (idx < 0 || idx >= npl) return;
    if (pl[idx].ma_id > 0) { fav_toggle(pl[idx].ma_id, pl[idx].label); return; }
#ifndef __EMSCRIPTEN__
    if (!pl[idx].path || !pl[idx].path[0]) return;
    char ab[PATH_MAX]; const char *pa = realpath(pl[idx].path, ab) ? ab : pl[idx].path;
    int k = fav_find_path(pa);
    if (k >= 0) { fav_remove_k(k); return; }
    if (g_nfav >= FAV_MAX || strlen(pa) >= sizeof g_fav[0].path) return;
    fav_t *e = &g_fav[g_nfav]; e->id = 0; e->dev[0] = 0; snprintf(e->path, sizeof e->path, "%s", pa); snprintf(e->title, sizeof e->title, "%s", pl[idx].label);
    for (char *c = e->title; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
    g_nfav++; snprintf(toast_txt, sizeof toast_txt, "Added to favorites"); toast_t = 1.8f; fav_save();
#endif
}
#define CTX_W 150.0f
#define CTX_ROW 30.0f
/* The list menu: Share for Mod Archive entries, Remove for all. Items are numbered 0 Share, 3 Remove (the Mod Archive page is the #id link in the Info view). */
static int ctx_acts(int idx, int *act) {
    int n = 0, ma = idx >= 0 && idx < npl && pl[idx].ma_id;
#ifdef __EMSCRIPTEN__
    if (ma) {
#endif
    act[n++] = 0;                                             /* Share (a Mod Archive module: the link, a file: its path); the Mod Archive page is the #id link in the Info view */
    act[n++] = 4;                                             /* add / remove favorite (also files, not in the browser) */
#ifdef __EMSCRIPTEN__
    }
#endif
    act[n++] = 3;
    return n;
}
static int ctx_n(int idx) { int a[5]; return ctx_acts(idx, a); }
#define CTX_H(idx) (ctx_n(idx) * CTX_ROW + 2.0f)
static int hit(float x, float y, float w, float h) { return mx >= x && mx < x + w && my >= y && my < y + h; }
static int clicked(float x, float y, float w, float h) { return click && clickx >= x && clickx < x + w && clicky >= y && clicky < y + h; }

static float chip(float x, float y, const char *label, col c, int lit) {
    float w = text_width(label, 12) + 14;
    if (lit) { rrect(x, y, w, 20, 6, alpha(c, 0.22f)); text(x + 7, y + 3, 12, c, label); }
    else { rrect(x, y, w, 20, 6, alpha(FAINT, 0.18f)); text(x + 7, y + 3, 12, alpha(FAINT, 0.9f), label); }
    return w + 5;
}
static float g_card_r = 14;                                  /* the corner radius of the next card(); the cards in the corners of the Duo follow the rounded corners of its display */
static void card(float x, float y, float w, float h, int hover) {
    shadow(x, y + 6, w, h, g_card_r, 22, C(0, 0, 0, 0.5f));
    rrect(x, y, w, h, g_card_r, alpha(EDGE, hover ? 0.75f : 0.45f));
    rrect(x + 1, y + 1, w - 2, h - 2, g_card_r - 1, hover ? CARDHI : CARD);
}
static void card_r(float x, float y, float w, float h, float r) { g_card_r = r; card(x, y, w, h, 0); g_card_r = 14; }
static void mmss(char *buf, size_t cap, double sec) { int s = (int)sec; snprintf(buf, cap, "%d:%02d", s / 60, s % 60); }

static float glow_l, glow_r;
static double g_dt;
static void draw_pattern(float x, float y, float w, float h);
static void draw_voxel(float x, float y, float w, float h);
static void draw_info_tv(float x, float y, float w, float h);
static const char *best_played_on(int kind);
/* Umschalter Pattern | Orb oben in der Karte (auch per Touch/Klick) */
static float view_cw(void) { return g_portrait && !NG_TV ? (nview() > 5 ? 48 : 56) : 62; }      /* width of one tab (5 of them: on a phone they must leave room for the ORD / ROW text on the left) */
static int view_ok(int i) { return i != 5 || (g_song && song_is_midi(g_song)); }            /* the mixer is for MIDI files */
static int nview(void) { int n = 0; for (int k = 0; k < NVIEW; k++) if (view_ok(VIEW_ORDER[k])) n++; return n; }
static void view_step(int d) {                                  /* the next (d = 1) or previous (d = -1) tab that exists for this song */
    int t = 0; for (int k = 0; k < NVIEW; k++) if (VIEW_ORDER[k] == g_vmode) t = k;
    for (int n = 0; n < NVIEW; n++) { t = (t + d + NVIEW) % NVIEW; if (view_ok(VIEW_ORDER[t])) break; }
    g_vmode = VIEW_ORDER[t]; view_persist();
}
static void view_switch(float x, float y, float w) {
    if (g_duo && g_ox > 0) return;                              /* Duo opened: the tabs sit on the left page only */
    float cw = view_cw(), bx = NG_TV ? x + w / 2 - nview() * cw / 2.0f : g_portrait ? x + w - 14 - nview() * cw + 4 : x + w / 2 - nview() * cw / 2.0f, by = y + 8;
    static const char *const NAME[6] = { "PATTERN", "ORB", "VOXEL", "SCOPES", "INFO", "MIXER" };
    int slot = 0;
    for (int t = 0; t < NVIEW; t++) {
        int i = VIEW_ORDER[t];
        if (!view_ok(i)) continue;
        int sl = slot++;
        if (g_duo && i == 0) continue;                         /* Duo opened: the pattern has its own page (the slot stays empty, the others keep their place) */
        float xx = bx + sl * cw;
        int on = (i == g_vmode), hv = hit(xx, by, cw - 4, 20);
        rrect(xx, by, cw - 4, 20, 6, on ? alpha(VC[2], 0.25f) : alpha(FAINT, hv ? 0.30f : 0.16f));
        const char *tn = (i == 0 && g_song && song_is_midi(g_song)) ? "ROLL" : NAME[i];                     /* MIDI: the piano roll */
        text(xx + (cw - 4 - text_width(tn, 11)) / 2, by + 4, 11, on ? VC[2] : alpha(DIM, 0.9f), tn);
        if (clicked(xx, by, cw - 4, 20)) { g_vmode = i; view_persist(); click = 0; }
    }
}

/* ---------------------------------------------------------------- Abspiel-Position fuer die Anzeige
 * Der Audio-Thread meldet jeden Zeilenwechsel mit der Sample-Position (evq). Hier wird daraus eine zeit-
 * kontinuierliche Scroll-Position (Zeile + Bruchteil) gebildet, synchron zum Gehoerten:
 *   gehoert(t) = t * rate + clk_off - Latenz,  clk_off wird langsam an die Callback-Zeitstempel gekoppelt. */
static SongPos g_view;           /* aktuelle Zeile (zum Gehoerten synchron) */
static int g_view_valid;
static float g_pos;              /* Zeile + Bruchteil, relativ zur Order von g_view */
static RowEv pq[EVN]; static unsigned pq_r, pq_w;
static unsigned ev_r;
static unsigned long long view_cur_frame;
static double view_interval;
static double clk_off; static int clk_init, was_running;
static unsigned last_cb_seq;
static int g_view_snap;          /* 1 = letzter Ereigniswechsel war ein Sprung */

static void view_update(void) {
    double freq = (double)SDL_GetPerformanceFrequency();
    if (view_reset) {
        if (g_dev) SDL_LockAudioDevice(g_dev);
        ev_r = ev_w; last_cb_seq = g_cb_seq;
        if (g_dev) SDL_UnlockAudioDevice(g_dev);
        pq_r = pq_w = 0; g_view_valid = 0; clk_init = 0; was_running = 0; g_pos = 0;
        view_interval = g_rate * 0.12; view_cur_frame = 0; view_reset = 0;
    }
    if (!g_song) return;
    int running = !(g_paused || g_ended);
    if (running && !was_running) clk_init = 0;
    was_running = running;
    unsigned seq; unsigned long long cbr; Uint64 cbt; unsigned w;
    if (g_dev) SDL_LockAudioDevice(g_dev);
    w = ev_w; seq = g_cb_seq; cbr = g_cb_rendered; cbt = g_cb_time;
    if (w - ev_r > EVN) ev_r = w - 1;
    for (; ev_r != w; ev_r++) pq[pq_w++ % EVN] = evq[ev_r % EVN];
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    if (pq_w - pq_r > EVN) pq_r = pq_w - 1;

    double lagf = g_lag_ms * g_rate / 1000.0;
    if (seq != last_cb_seq && running) {
        last_cb_seq = seq;
        double sample = (double)cbr - lagf - ((double)cbt / freq) * g_rate;
        if (!clk_init) { clk_off = sample; clk_init = 1; } else clk_off += (sample - clk_off) * 0.03;
    }
    if (!clk_init) return;
    double heard = ((double)SDL_GetPerformanceCounter() / freq) * g_rate + clk_off;
    if (!running) { /* Pause/Ende: Position einfrieren */ return; }
    while (pq_r != pq_w && (double)pq[pq_r % EVN].frame <= heard) {
        RowEv e = pq[pq_r % EVN]; pq_r++;
        if (g_view_valid) {
            int normal = (e.order == g_view.order && e.row == g_view.row + 1) ||
                         (e.order == g_view.order + 1 && e.row == 0 && g_view.row == g_view.nrows - 1);
            if (normal) { double iv = (double)(e.frame - view_cur_frame); if (iv > g_rate * 0.004 && iv < g_rate * 4.0) view_interval = iv; }
            g_view_snap = !normal;
        } else g_view_snap = 1;
        g_view.order = e.order; g_view.pattern = e.pattern; g_view.row = e.row; g_view.nrows = e.nrows;
        view_cur_frame = e.frame; g_view_valid = 1;
    }
    if (!g_view_valid) return;
    double frac = (heard - (double)view_cur_frame) / view_interval;
    if (frac < 0) frac = 0;
    if (frac > 0.999) frac = 0.999;
    float target = (float)g_view.row + (float)frac;
    static int last_ord = -1; static float last_pos;
    /* nie rueckwaerts laufen, solange wir in derselben Order und innerhalb einer Zeile bleiben */
    if (g_view.order == last_ord && !g_view_snap && last_pos - target > 0 && last_pos - target < 0.6f) target = last_pos;
    g_view_snap = 0;
    last_ord = g_view.order; last_pos = target;
    g_pos = target;
}

/* ---------------------------------------------------------------- Pattern-Ansicht */
static const col FXC[6] = { { 0.30f, 0.35f, 0.50f, 1 }, { 1.0f, 0.76f, 0.28f, 1 }, { 0.24f, 0.88f, 1.0f, 1 },
                            { 1.0f, 0.36f, 0.80f, 1 }, { 1.0f, 0.45f, 0.35f, 1 }, { 0.35f, 0.95f, 0.55f, 1 } };
static int pat_visch = 8;         /* zuletzt berechnete Zahl sichtbarer Kanaele */
static int g_decimal;             /* Zeilenzaehler dezimal (S3M/IT) statt hex */

/* virtuelle Zeile relativ zur aktuellen Order -> Pattern/Zeile (mit Vor-/Nachbar-Pattern) */
static int resolve_row(const SongPos *sp, int vr, int *pat, int *row, int *other) {
    *other = 0;
    if (vr >= 0 && vr < sp->nrows) { *pat = sp->pattern; *row = vr; return 1; }
    if (vr >= sp->nrows) {
        int p = song_order_pattern(g_song, sp->order + 1);
        if (p < 0) return 0;
        int n = song_pattern_rows(g_song, p), r = vr - sp->nrows;
        if (r >= n) return 0;
        *pat = p; *row = r; *other = 1; return 1;
    }
    int p = song_order_pattern(g_song, sp->order - 1);
    if (p < 0) return 0;
    int n = song_pattern_rows(g_song, p), r = n + vr;
    if (r < 0) return 0;
    *pat = p; *row = r; *other = 1; return 1;
}

#include "scope3d.inc"
/* Scope of one voice: rising zero crossing as trigger; drawing area bx..bx+bw, centre line mid, height sh. The curve values go to the GPU pass. */
static void chan_scope(int c, float bx2, float mid2, float bw2, float sh2, float lw, int vis) {
    (void)lw;
    unsigned wp = scope_wp(song_scope_pos(g_song));
    const float *sb = g_scope + (size_t)c * SCOPE_LEN;
    enum { SPAN = 360 };
    int start = SPAN;
    float peak = 0;
    for (int k = 1; k <= SPAN + 700; k++) { float v = sb[(wp - (unsigned)k) & (SCOPE_LEN - 1)]; if (fabsf(v) > peak) peak = fabsf(v); }
    for (int k = SPAN + 1; k < SPAN + 700; k++) {
        float a = sb[(wp - (unsigned)k) & (SCOPE_LEN - 1)], b = sb[(wp - (unsigned)k + 1) & (SCOPE_LEN - 1)];
        if (a < 0 && b >= 0) { start = k; break; }
    }
    static float sgain[64];
    float want = peak > 0.004f ? 0.85f / peak : 1.0f;
    if (want > 10) want = 10;
    if (want < 1) want = 1;
    if (sgain[c] < 1) sgain[c] = 1;
    sgain[c] += (want - sgain[c]) * (want < sgain[c] ? 0.5f : 0.08f);
    float amp = sh2 * 0.46f;
    int np = bw2 < 40 ? 32 : SC_NP;
    float vals[SC_NP];
    for (int j = 0; j < np; j++) {
        float v = sb[(wp - (unsigned)start + (unsigned)((long)j * SPAN / np)) & (SCOPE_LEN - 1)] * sgain[c];
        vals[j] = v > 1 ? 1 : (v < -1 ? -1 : v);
    }
    rect(bx2, mid2, bw2, 1, alpha(FAINT, 0.25f));
    sc_add(vals, np, bx2, mid2, bw2, amp, peak > 0.004f ? 1.0f : 0.35f, c % 3, vis);
}

/* One voice tile: scope, live panning, number, mute (click = mute, Ctrl+click = solo). Two phases: phase 0 draws the tile, the scope and the pan track, phase 1
 * (after the one additive pass that draws the pan glows of all tiles) the knob, number, click and mute. A blend switch per tile costs a lot on a phone GPU. */
static float tl_mx[64], tl_py[64]; static col tl_lc[64];      /* per voice, from phase 0 to phase 1 */
static void chan_tile(int c, float bx0, float by0, float bwd, float bht, int phase) {
    unsigned long long mm = song_get_mute(), all = song_channels(g_song) >= 64 ? ~0ULL : ((1ULL << song_channels(g_song)) - 1);
    if (phase == 0) {
        rrect(bx0, by0, bwd, bht, 7, C(0.02f, 0.03f, 0.055f, 1));
        float sh2 = bht - 24, mid2 = by0 + 5 + sh2 / 2;
        chan_scope(c, bx0 + 6, mid2, bwd - 12, sh2, 1.0f, !((mm >> c) & 1));
        /* Panning in Echtzeit, links -> rechts */
        static float pan_disp[64];
        float pw = bwd - 12, px0 = bx0 + 6, py = by0 + bht - 13;
        float pt = (float)song_chan_pan(g_song, c);
        pan_disp[c] += (pt - pan_disp[c]) * 0.35f;
        float pn = pan_disp[c] / 255.0f, mxp = px0 + pw * pn, midx = px0 + pw * 0.5f;
        col lc2 = VC[c % 3];
        rrect(px0, py + 3, pw, 4, 2, alpha(FAINT, 0.30f));
        rect(midx - 0.5f, py, 1, 10, alpha(FAINT, 0.7f));
        float fx0 = mxp < midx ? mxp : midx, fw = fabsf(mxp - midx);
        if (fw > 1) rrect(fx0, py + 3, fw, 4, 2, alpha(lc2, 0.55f));
        tl_mx[c] = mxp; tl_py[c] = py; tl_lc[c] = lc2;
        return;
    }
    rrect(tl_mx[c] - 4, tl_py[c] + 1, 8, 8, 4, mix(tl_lc[c], C(1, 1, 1, 1), 0.35f));
    char nb[16]; snprintf(nb, sizeof nb, "%02d", c + 1);
    text(bx0 + 6, by0 + 2, 10, alpha(FAINT, 1.0f), nb);
    if (clicked(bx0, by0, bwd, bht)) {
        if (click_ctrl) mm = (mm == (all & ~(1ULL << c))) ? 0 : (all & ~(1ULL << c));
        else mm ^= 1ULL << c;
        song_set_mute(mm);
    }
    if ((mm >> c) & 1) {
        rrect(bx0, by0, bwd, bht, 7, C(0.02f, 0.03f, 0.055f, 0.72f));
        text(bx0 + bwd - text_width("MUTE", 10) - 6, by0 + 2, 10, WARN, "MUTE");
    }
}

/* SCOPES view: one tile per voice in a grid that fills the card */
static void draw_scopes(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    if (!g_portrait) text(x + 18, y + 12, 12, DIM, "SCOPES");
    view_switch(x, y, w);
    if (!g_song) { text(x + 18, y + 44, 14, FAINT, "No song loaded."); return; }
    int nch = song_channels(g_song);
    if (nch > 64) nch = 64;
    int show[64], nshow = 0;                              /* all the channels, MIDI too (16: the grid stays the same from file to file, like the channel list) */
    for (int c = 0; c < nch; c++) show[nshow++] = c;
    nch = nshow;
    float ax = x + 14, ay = y + 40, aw = w - 28, ah = h - 40 - 12;
    if (aw < 60 || ah < 40 || nch < 1) return;
    int bestc = 1; float bestd = 1e9f;
    for (int cols = 1; cols <= nch; cols++) {            /* the column count that gives tiles closest to 2.6 : 1 */
        int rows = (nch + cols - 1) / cols;
        float tw = aw / cols, th = ah / rows, d = fabsf(logf((tw / th) / 2.6f));
        if (th < 34) d += 5;
        if (d < bestd) { bestd = d; bestc = cols; }
    }
    int cols = bestc, rows = (nch + cols - 1) / cols;
    float gap = 6, tw = (aw - gap * (cols - 1)) / cols, th = (ah - gap * (rows - 1)) / rows;
    sc_begin();
    for (int j = 0; j < nch; j++) chan_tile(show[j], ax + (j % cols) * (tw + gap), ay + (j / cols) * (th + gap), tw, th, 0);
    set_additive(1);                                                     /* the pan glows of all tiles in one additive pass */
    for (int j = 0; j < nch; j++) blob(tl_mx[show[j]], tl_py[show[j]] + 5, 9, alpha(tl_lc[show[j]], 0.30f));
    set_additive(0);
    for (int j = 0; j < nch; j++) chan_tile(show[j], ax + (j % cols) * (tw + gap), ay + (j / cols) * (th + gap), tw, th, 1);
    sc_draw(1.0f);                                                       /* all scope lines in one instanced GPU pass */
}


/* ---------------------------------------------------------------- MIDI: the piano roll (instead of the pattern) and the heard time */
static col midi_hue(float h) {                          /* a colour per MIDI channel: hue 0..1, full saturation, a little darker than white */
    float h6 = (h - floorf(h)) * 6.0f, f = h6 - floorf(h6), q = 1.0f - f; int i = (int)h6 % 6; const float v = 0.95f;
    float r = 0, g = 0, b = 0;
    switch (i) { case 0: r = v; g = v * f; break; case 1: r = v * q; g = v; break; case 2: g = v; b = v * f; break; case 3: g = v * q; b = v; break; case 4: r = v * f; b = v; break; default: r = v; b = v * q; }
    return C(r, g, b, 1);
}
static double midi_heard_sec(void) { return g_song && song_is_midi(g_song) ? song_midi_grid_sec(g_song, (double)g_view.order * 16.0 + (double)g_pos) : 0.0; }
static void midi_keyname(char *o, int k) {
    static const char *const KN[12] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
    int oct = k / 12 - 1; if (oct < 0) oct = 0;
    snprintf(o, 4, "%s%d", KN[k % 12], oct % 10);
}
/* The MIXER view (MIDI): one strip per channel, what a mixing desk shows: the program, the knobs of pan, reverb and chorus send, the level meter (with a peak line), the fader
 * (CC 7) and next to it the expression (CC 11), the sustain pedal, the modulation wheel and the pitch wheel. A click on the top of a strip mutes the channel (Ctrl: all the others). */
static float mx_vu[16], mx_pk[16];
static void mx_knob(float cx, float cy, float r, float v, col c) {
    rrect(cx - r, cy - r, 2 * r, 2 * r, r, alpha(FAINT, 0.34f));
    rrect(cx - r + 1.5f, cy - r + 1.5f, 2 * r - 3, 2 * r - 3, r - 1.5f, C(0.05f, 0.07f, 0.13f, 0.95f));
    float a = (v - 0.5f) * 4.71238898f;                                        /* 270 degrees around the top */
    float xy[4] = { cx + sinf(a) * r * 0.22f, cy - cosf(a) * r * 0.22f, cx + sinf(a) * r * 0.86f, cy - cosf(a) * r * 0.86f };
    polyline(xy, 2, 1.1f, 1.5f, c);
}
static void mx_fit(char *o, size_t cap, const char *s, float maxw, float size) {         /* the text, cut with a dot where it does not fit */
    snprintf(o, cap, "%s", s); size_t n = strlen(o);
    while (n > 2 && text_width(o, size) > maxw) { o[--n] = 0; if (n > 2) o[n - 1] = '.'; }
}
static void draw_mixer(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    if (!g_portrait) text(x + 18, y + 12, 12, DIM, "MIXER");
    view_switch(x, y, w);
    if (!g_song || !song_is_midi(g_song)) return;
    int kn = 0; const int mt32 = !strcmp(song_midi_standard(g_song, &kn), "MT-32");      /* the MT-32 has one reverb for all parts (set by SysEx) and no chorus: no send knobs, the reverb of the file in the header instead */
    if (mt32 && !g_portrait) {
        int rv[3]; static const char *const RM[4] = { "Room", "Hall", "Plate", "Tap delay" }; char rb[96];
        if (song_midi_mt32_reverb(g_song, rv) && rv[0] >= 0 && rv[0] < 4) snprintf(rb, sizeof rb, "MT-32 REVERB  %s   time %d   level %d", RM[rv[0]], rv[1] >= 0 ? rv[1] + 1 : 0, rv[2] >= 0 ? rv[2] : 0);
        else snprintf(rb, sizeof rb, "MT-32: one reverb for all parts, no chorus");
        text(x + 18 + text_width("MIXER", 12) + 18, y + 12, 11, alpha(DIM, 0.9f), rb);
    }
    float ax = x + 12, ay = y + 40, aw = w - 24, ah = h - 40 - (g_portrait ? 42 : 10), gap = 4;      /* (a phone: the RPT / RND buttons sit in the bottom corner of the card) */
    int cols = (aw - gap * 15) / 16 >= 46 ? 16 : 8, rows = 16 / cols;
    float sw = (aw - gap * (cols - 1)) / cols, sh = (ah - gap * (rows - 1)) / rows;
    if (sw < 28 || sh < 120) return;
    unsigned long long mm = song_get_mute(), all = 0xFFFFULL;
    float dt = (float)g_dt; if (dt > 0.1f) dt = 0.1f;
    float kr = sw * 0.14f; if (kr > 12) kr = 12; if (kr < 6) kr = 6;
    const float fs = sw >= 60 ? 10.0f : 9.0f; const int slim = sw < 60;                  /* narrow strips (a phone): short labels */
    for (int c = 0; c < 16; c++) {
        SongMidiChan mc; song_midi_chan(g_song, c, &mc);
        float sx = ax + (c % cols) * (sw + gap), sy = ay + (c / cols) * (sh + gap);
        int used = mc.used, muted = (int)((mm >> c) & 1);
        col hue = midi_hue((float)c / 16.0f);
        float dim = used ? 1.0f : 0.45f;
        rrect(sx, sy, sw, sh, 8, alpha(FAINT, used ? 0.20f : 0.09f));
        /* header: the channel number in its colour, D for the drum channel, the program */
        char nb[8]; snprintf(nb, sizeof nb, "%02d", c + 1);
        text(sx + 6, sy + 5, fs + 1, alpha(hue, dim), nb);
        if (mc.drum) { const char *dl = slim ? "D" : "DRUMS"; text(sx + sw - 6 - text_width(dl, fs - 1), sy + 6, fs - 1, alpha(VC[2], 0.9f), dl); }
        char pn[48]; mx_fit(pn, sizeof pn, used ? song_midi_program_name(mc.program, mc.drum) : "-", sw - 10, fs);
        text(sx + 6, sy + 5 + fs + 4, fs, used ? TXT : alpha(DIM, 0.6f), pn);
        if (clicked(sx, sy, sw, 5 + 2 * fs + 10)) {
            if (click_ctrl) mm = (mm == (all & ~(1ULL << c))) ? 0 : (all & ~(1ULL << c)); else mm ^= 1ULL << c;
            song_set_mute(mm);
        }
        /* the indicators: sustain pedal, modulation wheel, pitch wheel */
        float iy = sy + 5 + 2 * fs + 12, ih = 11;
        float pw = (sw - 12 - 8) / 3.0f;
        col onc = alpha(VC[0], 0.95f), offc = alpha(FAINT, 0.18f);
        rrect(sx + 6, iy, pw, ih, 4, mc.sustain ? alpha(VC[0], 0.30f) : offc);
        { const char *l = slim ? "S" : "SUS"; text(sx + 6 + (pw - text_width(l, fs - 2)) / 2, iy + 1, fs - 2, mc.sustain ? onc : alpha(DIM, 0.5f), l); }
        rrect(sx + 10 + pw, iy, pw, ih, 4, mc.mod > 3 ? alpha(VC[1], 0.18f + 0.5f * mc.mod / 127.0f) : offc);
        { const char *l = slim ? "M" : "MOD"; text(sx + 10 + pw + (pw - text_width(l, fs - 2)) / 2, iy + 1, fs - 2, mc.mod > 3 ? alpha(VC[1], 0.95f) : alpha(DIM, 0.5f), l); }
        float bx0 = sx + 14 + 2 * pw; rrect(bx0, iy, pw, ih, 4, offc);                              /* the pitch wheel: a marker left / right of the middle */
        { float bm = bx0 + pw / 2 + mc.bend * (pw / 2 - 3); rect(bx0 + pw / 2 - 0.5f, iy + 2, 1, ih - 4, alpha(DIM, 0.4f)); rect(bm - 1.5f, iy + 1, 3, ih - 2, fabsf(mc.bend) > 0.02f ? alpha(VC[2], 0.95f) : alpha(DIM, 0.45f)); }
        /* the knobs: pan, reverb, chorus */
        float ky = iy + ih + 8 + kr, kx0 = sx + sw / 2 - (2 * 2.35f * kr);
        float pan01 = mc.pan / 127.0f, rv = mc.reverb / 127.0f, ch = mc.chorus / 127.0f;
        float kxs[3] = { sx + sw * 0.22f, sx + sw * 0.5f, sx + sw * 0.78f }; (void)kx0;
        if (mt32) {                                                                              /* only the pan knob, in the middle */
            mx_knob(sx + sw / 2, ky, kr * 1.15f, pan01, alpha(hue, dim));
            const char *pl = slim ? "P" : "PAN"; text(sx + sw / 2 - text_width(pl, fs - 2) / 2, ky + kr * 1.15f + 3, fs - 2, alpha(DIM, 0.8f), pl);
        } else {
            mx_knob(kxs[0], ky, kr, pan01, alpha(hue, dim)); mx_knob(kxs[1], ky, kr, rv, alpha(VC[0], dim)); mx_knob(kxs[2], ky, kr, ch, alpha(VC[2], dim));
            const char *kl[3] = { slim ? "P" : "PAN", slim ? "R" : "REV", slim ? "C" : "CHO" };
            for (int k = 0; k < 3; k++) text(kxs[k] - text_width(kl[k], fs - 2) / 2, ky + kr + 3, fs - 2, alpha(DIM, 0.8f), kl[k]);
        }
        /* the meter, the fader and the expression */
        float my0 = ky + kr + 3 + fs + 6, my1 = sy + sh - fs - 12, mh = my1 - my0;
        if (mh < 30) continue;
        float db = mc.out > 1e-4f ? 15.0f + 0.52f * 20.0f * log10f(mc.out) : 0.0f; float fr = db < 0 ? 0 : db > 15 ? 1.0f : db / 15.0f;
        if (muted) fr = 0;
        if (fr > mx_vu[c]) mx_vu[c] = fr; else { mx_vu[c] -= dt * 1.6f; if (mx_vu[c] < fr) mx_vu[c] = fr; }
        if (mx_vu[c] >= mx_pk[c]) mx_pk[c] = mx_vu[c]; else mx_pk[c] -= dt * 0.5f;
        if (mx_pk[c] < mx_vu[c]) mx_pk[c] = mx_vu[c];
        float inner = sw - 12, mw = inner * 0.36f, fw = inner * 0.36f, ew = 4;
        float mx0 = sx + 6, fx0 = mx0 + mw + (inner - mw - fw - ew - 3) , ex0 = sx + sw - 6 - ew;
        int nseg = 18; float segh = mh / nseg;
        for (int k = 0; k < nseg; k++) {
            float yy = my1 - (k + 1) * segh; int lit = mx_vu[c] * nseg > k + 0.3f;
            col sc = k < 11 ? C(0.25f, 0.9f, 0.55f, 1) : k < 15 ? C(1.0f, 0.82f, 0.30f, 1) : C(1.0f, 0.38f, 0.32f, 1);
            rect(mx0, yy + 1, mw, segh - 1.5f, alpha(sc, lit ? 0.95f * (muted ? 0.4f : 1.0f) : 0.10f));
        }
        if (mx_pk[c] > 0.03f) { int pk = (int)(mx_pk[c] * nseg); if (pk > nseg - 1) pk = nseg - 1; rect(mx0, my1 - (pk + 1) * segh + 1, mw, 2, alpha(TXT, 0.85f)); }
        /* the fader: the slot, the marks, the cap at the level of CC 7 */
        float fcx = fx0 + fw / 2, ftop = my0 + 6, fbot = my1 - 6;
        rect(fcx - 1.5f, my0, 3, mh, C(0.03f, 0.04f, 0.09f, 0.9f));
        for (int mk = 0; mk < 3; mk++) { float v = mk == 0 ? 0.0f : mk == 1 ? 100.0f / 127.0f : 1.0f; float yy = fbot - v * (fbot - ftop); rect(fcx + 5, yy, 4, 1, alpha(DIM, 0.35f)); }
        float capy = fbot - (mc.volume / 127.0f) * (fbot - ftop);
        rrect(fcx - fw * 0.42f, capy - 5, fw * 0.84f, 10, 3, alpha(muted ? DIM : TXT, 0.95f));
        rect(fcx - fw * 0.32f, capy - 0.5f, fw * 0.64f, 1, C(0.1f, 0.12f, 0.2f, 1));
        /* the expression: a thin bar of its own (full = CC 11 at 127) */
        rect(ex0, my0, ew, mh, alpha(FAINT, 0.18f));
        rect(ex0, my1 - mh * (mc.expr / 127.0f), ew, mh * (mc.expr / 127.0f), alpha(VC[1], mc.expr < 127 ? 0.8f : 0.35f));
        /* the value of the fader */
        char vb[8]; snprintf(vb, sizeof vb, "%d", mc.volume);
        text(sx + (sw - text_width(vb, fs)) / 2, sy + sh - fs - 7, fs, alpha(TXT, dim), vb);
        if (muted) { rrect(sx, sy, sw, sh, 8, C(0.02f, 0.03f, 0.055f, 0.55f)); text(sx + (sw - text_width("MUTE", fs)) / 2, sy + sh / 2 - fs / 2, fs, WARN, "MUTE"); }
    }
}

static void draw_midi_roll(float x, float y, float w, float h) {
    static SongMidiNote nb[8192];
    static float klo = 48, khi = 84;
    const int duo_pat = g_duo && g_ox > 0;
    if (!g_portrait) text(x + 18, y + 12, 12, DIM, "PIANO ROLL");
    view_switch(x, y, w);
    if (!g_song) { text(x + 18, y + 44, 14, FAINT, "No song loaded."); return; }
    if (!g_view_valid) return;
    char hb[64]; snprintf(hb, sizeof hb, "BAR %d / %d  BEAT %d", g_view.order + 1, song_norders(g_song), g_view.row / 4 + 1);
    if (g_portrait) { if (text_width(hb, 12) > w - 258 - 26) snprintf(hb, sizeof hb, "BAR %d / %d", g_view.order + 1, song_norders(g_song)); text(x + 18, y + 12, 12, DIM, hb); }
    else text_right(x + w - 18, y + 12, 12, DIM, hb);
    const float kw = 40, bot = 12;
    float ry = y + 34 + (duo_pat ? 52.0f : 0.0f), rh = h - (ry - y) - bot, rx = x + 14 + kw, rw = w - 28 - kw;
    if (rw < 60 || rh < 60) return;
    SongMidiChan dc; song_midi_chan(g_song, 9, &dc);
    float drumh = dc.used ? fminf(fmaxf(rh * 0.17f, 34.0f), 80.0f) : 0.0f, gapd = dc.used ? 8.0f : 0.0f, noth = rh - drumh - gapd;
    const double span = 8.0, before = 2.2, T = midi_heard_sec(), t0 = T - before, t1 = t0 + span;
    int n = song_midi_notes(g_song, t0, t1, nb, 8192);
    /* the key range of what is in view, eased, at least two octaves */
    int lo = 127, hi = 0;
    for (int i = 0; i < n; i++) if (nb[i].ch != 9) { if (nb[i].key < lo) lo = nb[i].key; if (nb[i].key > hi) hi = nb[i].key; }
    if (lo <= hi) {
        float tl = (float)(lo > 3 ? lo - 3 : 0), th = (float)(hi < 124 ? hi + 3 : 127);
        if (th - tl < 24) { float mid = (tl + th) / 2; tl = mid - 12; th = mid + 12; }
        klo += (tl - klo) * 0.08f; khi += (th - khi) * 0.08f;
    }
    float kh = noth / (khi - klo + 1.0f);
    #define KEY_Y(k) (ry + noth - ((float)(k) - klo + 1.0f) * kh)
    /* rows: black keys darker, an octave line at every C */
    for (int k = (int)floorf(klo); k <= (int)ceilf(khi); k++) {
        float yy = KEY_Y(k);
        if (yy < ry - 1 || yy + kh > ry + noth + 1) continue;
        int pc = k % 12, black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        if (black) rect(rx, yy, rw, kh, alpha(FAINT, 0.07f));
        if (pc == 0) rect(rx, yy + kh - 1, rw, 1, alpha(FAINT, 0.28f));
    }
    /* beats and bars */
    {   double gp = (double)g_view.order * 16.0 + (double)g_pos;
        for (int b = (int)(gp / 4) * 4 - 160; b <= (int)gp + 320; b += 4) {
            if (b < 0) continue;
            double tb = song_midi_grid_sec(g_song, (double)b); float xx = rx + (float)((tb - t0) / span) * rw;
            if (xx < rx || xx > rx + rw) continue;
            rect(xx, ry, 1, noth + gapd + drumh, alpha(FAINT, (b % 16 == 0) ? 0.30f : 0.10f));
        }
    }
    /* the notes of the pitched channels */
    unsigned lit[128]; memset(lit, 0, sizeof lit); int litc[128];
    for (int i = 0; i < n; i++) {
        const SongMidiNote *m = &nb[i]; if (m->ch == 9) continue;
        float x0 = rx + (float)((m->t0 - t0) / span) * rw, x1 = rx + (float)((m->t1 - t0) / span) * rw;
        if (x1 < rx || x0 > rx + rw) continue;
        if (x0 < rx) x0 = rx; if (x1 > rx + rw) x1 = rx + rw;
        float yy = KEY_Y(m->key), nh = kh > 3 ? kh - 1 : 2, nw = x1 - x0 < 2 ? 2 : x1 - x0;
        col c = midi_hue((float)m->ch / 16.0f);
        int on = m->t0 <= T && T <= m->t1;
        if (on) { lit[m->key] = 1; litc[m->key] = m->ch; }
        rrect(x0, yy + 0.5f, nw, nh, nh > 5 ? 3 : 1, alpha(on ? mix(c, C(1, 1, 1, 1), 0.45f) : c, 0.38f + 0.52f * (float)m->vel / 127.0f));
    }
    /* the drums: five lanes (kick, snare, hats, toms, cymbals / other) */
    if (dc.used) {
        float dy = ry + noth + gapd, lh = drumh / 5.0f;
        rrect(rx, dy, rw, drumh, 6, alpha(FAINT, 0.07f));
        for (int i = 0; i < n; i++) {
            const SongMidiNote *m = &nb[i]; if (m->ch != 9) continue;
            int k = m->key, lane = (k == 35 || k == 36) ? 0 : (k == 38 || k == 40 || k == 39 || k == 37) ? 1 : (k == 42 || k == 44 || k == 46) ? 2 : (k >= 41 && k <= 50 && k != 42 && k != 44 && k != 46 && k != 49) ? 3 : 4;
            float xx = rx + (float)((m->t0 - t0) / span) * rw; if (xx < rx || xx > rx + rw) continue;
            float age = (float)(T - m->t0), flash = age >= 0 && age < 0.15f ? 1.0f - age / 0.15f : 0.0f;
            rrect(xx, dy + lane * lh + 1, 5, lh - 2, 2, alpha(mix(VC[2], C(1, 1, 1, 1), 0.6f * flash), 0.55f + 0.4f * (float)m->vel / 127.0f));
        }
    }
    /* the playhead */
    rect(rx + (float)(before / span) * rw - 1, ry, 2, noth + gapd + drumh, alpha(TXT, 0.65f));
    /* the keyboard at the left: the sounding keys light up in the colour of their channel */
    for (int k = (int)floorf(klo); k <= (int)ceilf(khi); k++) {
        float yy = KEY_Y(k);
        if (yy < ry - 1 || yy + kh > ry + noth + 1) continue;
        int pc = k % 12, black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        col kc = lit[k] ? midi_hue((float)litc[k] / 16.0f) : (black ? alpha(FAINT, 0.62f) : alpha(TXT, 0.34f));
        rect(x + 14, yy, black ? kw * 0.62f : kw, kh > 2 ? kh - 0.5f : kh, kc);
        if (pc == 0 && kh >= 9) { char kn[8]; midi_keyname(kn, k); text(x + 14 + kw - text_width(kn, 9) - 2, yy + kh / 2 - 5, 9, lit[k] ? C(0.02f, 0.05f, 0.1f, 1) : DIM, kn); }
    }
    #undef KEY_Y
}

static void draw_pattern(float x, float y, float w, float h) {
    if (!(g_duo && g_ox > 0)) card_r(x, y, w, h, g_duo ? 30.0f : 14.0f);              /* (the Duo draws the wide card itself, the content is narrower than the card; its corner follows the display) */
    if (g_song && song_is_midi(g_song)) { draw_midi_roll(x, y, w, h); return; }          /* MIDI: the piano roll */
    if (!g_portrait) text(x + 18, y + 12, 12, DIM, "PATTERN");
    view_switch(x, y, w);
    if (!g_song) { text(x + 18, y + 44, 14, FAINT, "No song loaded."); return; }
    if (!g_view_valid) return;
    SongPos sp = g_view;
    int nch = song_channels(g_song);
    char hb[64];
    snprintf(hb, sizeof hb, "ORD %02d  PAT %02d  ROW %02d/%02d", sp.order + 1, sp.pattern, sp.row, sp.nrows);
    if (g_portrait) {   /* room: info on the left, the switch on the right: the text gets shorter until it fits left of the tabs (they start 258 from the right edge) */
        float room = w - (nview() * view_cw() - 4 + 14) - 18 - 8;           /* the tabs start (NVIEW * width - 4 + 14) from the right edge */
        if (text_width(hb, 12) > room) snprintf(hb, sizeof hb, "ORD %02d  ROW %02d/%02d", sp.order + 1, sp.row, sp.nrows);
        if (text_width(hb, 12) > room) snprintf(hb, sizeof hb, "ROW %02d/%02d", sp.row, sp.nrows);
        if (text_width(hb, 12) > room) snprintf(hb, sizeof hb, "%02d/%02d", sp.row, sp.nrows);       /* a narrow phone with 5 tabs: only the row */
        text(x + 18, y + 12, 12, DIM, hb);
    }
    else text_right(x + w - 18, y + 12, 12, DIM, hb);

    pat_disp = g_pos;

    int wide = nch <= 6;
    float fs = wide ? 14.0f : (nch <= 8 ? 12.0f : 11.0f), rowh = wide ? 19.0f : (nch <= 8 ? 17.0f : 16.0f);
    float wn = text_width("C#4", fs), wi = text_width("00", fs), wv = text_width("v00", fs), wf = text_width("000", fs) + text_width("A", fs);
    float gap = fs * (nch > 8 ? 0.38f : 0.55f);
    float rn_w = 34;
    float ax0 = x + 14 + rn_w, avail = w - 28 - rn_w;
    /* Detailstufe: 0 = Note Inst Vol Fx, 1 = ohne Vol, 2 = nur Note Inst. Wird eng, faellt erst Vol, dann Fx weg,
     * damit moeglichst alle Stimmen in die Spalten passen. */
    float cw = 0;
    int vis = 1, lvl = 0, tryl;
    for (tryl = 0; tryl < 3; tryl++) {
        cw = wn + wi + (tryl < 1 ? wv : 0) + (tryl < 2 ? wf : 0) + gap * (4 - tryl) + 6;
        if ((int)(avail / cw) >= nch) break;
    }
    lvl = tryl < 3 ? tryl : 2;      /* passt nichts komplett: kompakteste Stufe, damit moeglichst viele Stimmen sichtbar sind */
    cw = wn + wi + (lvl < 1 ? wv : 0) + (lvl < 2 ? wf : 0) + gap * (4 - lvl) + 6;
    vis = (int)(avail / cw);
    const int duo_pat = g_duo && g_ox > 0;                     /* the pattern card of the opened Duo: wide, full height */
    if (duo_pat && vis < nch) { int v2 = (int)(avail / (cw - 4)); if (v2 > vis) { vis = v2 > nch ? nch : v2; cw = avail / (float)vis; } }       /* one more column when the padding may shrink a little: the columns fill the card */
    if (vis < 1) vis = 1;
    if (vis > nch) vis = nch;
    pat_visch = vis;
#if NG_TOUCHOS
    {                                                         /* iOS (iPhone, iPad, Duo): a finger moves the columns sideways (the number bar above stays for taps = mute) */
        static int pd, ch_start; static float px0;
        int inside = mx >= x && mx < x + w && my >= y + 34 + (duo_pat ? 52 : 0) + 26 && my < y + h;
        if (mouse_down) {
            if (!pd && inside) { pd = 1; px0 = mx; ch_start = pat_ch0; }
            if (pd) pat_ch0 = ch_start - (int)lroundf((mx - px0) / cw);
        } else pd = 0;
        static int tch = -2;
        if (tch == -2) { const char *e = getenv("NGPLAYER_TEST_CH0"); tch = e ? atoi(e) : -1; }      /* test aid: start with this first column */
        if (tch >= 0 && !pd) pat_ch0 = tch;
    }
#endif
    if (pat_ch0 > nch - vis) pat_ch0 = nch - vis;
    if (pat_ch0 < 0) pat_ch0 = 0;
    float used = cw * vis, ox = (duo_pat && nch > vis) ? ax0 : ax0 + (avail - used) / 2;       /* Duo, more channels than columns: the first column sits next to the row numbers */

    /* Kanalkoepfe (Scope + Panning je Stimme). Passen nicht alle Stimmen in die Pattern-Spalten, bekommen ALLE Stimmen
     * ein Kopf-Raster mit je max. 16 pro Zeile (oben), das Pattern darunter scrollt mit Nummernleiste. */
    float hy = y + 34 + (duo_pat ? 52.0f : 0.0f), hh = 0;       /* the PATTERN view shows the notes only; the scopes have their own tab (SCOPES); Duo: below the time and Wi-Fi of the system */
    int strip = nch > vis;
    float labh = 16;
    {   /* number bar of the visible columns: click = mute, Ctrl+click = solo */
        for (int i = 0; i < vis; i++) {
            char nb[16]; snprintf(nb, sizeof nb, "%02d", pat_ch0 + i + 1);
            float lx = ox + i * cw + 2;
            int c2 = pat_ch0 + i, muted = (int)((song_get_mute() >> c2) & 1);
            rrect(lx, hy + hh + 6, cw - 4, 14, 5, alpha(muted ? WARN : VC[0], muted ? 0.22f : 0.10f));
            text(lx + 6, hy + hh + 8, 10, muted ? WARN : alpha(DIM, 1.0f), nb);
            if (clicked(lx, hy + hh + 6, cw - 4, 14)) {
                unsigned long long mm = song_get_mute(), all = nch >= 64 ? ~0ULL : ((1ULL << nch) - 1);
                if (click_ctrl) mm = (mm == (all & ~(1ULL << c2))) ? 0 : (all & ~(1ULL << c2));
                else mm ^= 1ULL << c2;
                song_set_mute(mm);
            }
        }
    }
    (void)strip;
    /* Zeilenbereich */
    float ry0 = hy + hh + 8 + labh, ry1 = y + h - 10 - (g_portrait ? 28 : 0);      /* portrait: RPT / RND sit in the lower right corner of the card, the rows end above them */
    int nrows_vis = (int)((ry1 - ry0) / rowh);
    float mid = (ry0 + ry1) / 2 - rowh / 2;
    /* Playhead */
    rrect(x + 10, mid - 1, w - 20, rowh + 2, 7, alpha(VC[0], 0.14f));
    rrect(x + 10, mid + 3, 3, rowh - 6, 1.5f, VC[0]);
    set_additive(1);
    blob(x + w / 2, mid + rowh / 2, 150, alpha(VC[0], 0.05f));
    set_additive(0);
    int half = nrows_vis / 2 + 2;
    int base = (int)floorf(pat_disp);
    float frac = pat_disp - (float)base;
    for (int k = -half; k <= half; k++) {
        int vr = base + k;
        float yy = mid + ((float)k - frac) * rowh;
        if (yy < ry0 - 2 || yy + rowh > ry1 + 2) continue;
        int pat, row, other;
        if (!resolve_row(&sp, vr, &pat, &row, &other)) continue;
        float dist = fabsf((float)k - frac);
        float fade = 1.0f - dist / (float)(half + 1) * 0.40f;
        if (other) fade *= 0.65f;
        int cur_row = (vr == sp.row);
        char rb[16];
        if (g_decimal) snprintf(rb, sizeof rb, "%02d", row); else snprintf(rb, sizeof rb, "%02X", row);
        col rc = cur_row ? TXT : (row % 4 == 0 ? DIM : FAINT);
        text(x + 18, yy + 2, fs, alpha(rc, fade), rb);
        if (row % 4 == 0) rect(ox, yy + rowh - 1, used, 1, alpha(FAINT, 0.10f * fade));
        for (int i = 0; i < vis; i++) {
            int c = pat_ch0 + i;
            SongCell cell; song_cell(g_song, pat, row, c, &cell);
            float cx = ox + i * cw + 4;
            col nc = cell.has_note ? (cell.note[0] == '=' || cell.note[0] == '^' || cell.note[0] == '~' ? WARN : TXT) : FAINT;
            if (!cell.has_note) nc = alpha(FAINT, 0.75f);
            text(cx, yy + 2, fs, alpha(cell.has_note ? mix(nc, C(1, 1, 1, 1), cur_row ? 0.3f : 0) : nc, fade), cell.note);
            cx += wn + gap;
            int hi = cell.inst[0] != '.';
            text(cx, yy + 2, fs, alpha(hi ? mix(DIM, VC[0], 0.5f) : alpha(FAINT, 0.75f), fade), cell.inst);
            cx += wi + gap;
            if (lvl < 1) {
                int hv = cell.vol[0] != '.';
                text(cx, yy + 2, fs, alpha(hv ? FXC[cell.volclass < 6 ? cell.volclass : 5] : alpha(FAINT, 0.75f), fade), cell.vol);
                cx += wv + gap;
            }
            if (lvl < 2) {
                int hf = cell.fx[0] != '.';
                text(cx, yy + 2, fs, alpha(hf ? FXC[cell.fxclass < 6 ? cell.fxclass : 5] : alpha(FAINT, 0.75f), fade), cell.fx);
            }
        }
    }
    /* Kanal-Scrollleiste, wenn nicht alle Kanaele passen */
    if (vis < nch) {
        float sx = x + 14 + rn_w, sw = w - 28 - rn_w, sy2 = y + h - 7, tw = sw * vis / nch;
        /* the mouse: drag the bar, or click the track (the bar centres on the click); a strip of 14 px around the 3 px line */
        static int sbd, sb_was; static float sb_off;
        int over = hit(sx, sy2 - 7, sw, 14), press = mouse_down && !sb_was;      /* press: the button went down in this frame */
        sb_was = mouse_down;
        if (mouse_down) {
            if (!sbd && over && press) {
                float tx = sx + sw * pat_ch0 / nch;
                sbd = 1; sb_off = (mx >= tx && mx < tx + tw) ? mx - tx : tw / 2;
                click = 0;
            }
            if (sbd) {
                int c0 = (int)lroundf((mx - sb_off - sx) / sw * nch);
                if (c0 > nch - vis) c0 = nch - vis;
                if (c0 < 0) c0 = 0;
                pat_ch0 = c0;
            }
        } else sbd = 0;
        float th = (over || sbd) ? 6.0f : 3.0f;
        rrect(sx, sy2 + 1.5f - th / 2, sw, th, th / 2, alpha(FAINT, over || sbd ? 0.4f : 0.25f));
        rrect(sx + sw * pat_ch0 / nch, sy2 + 1.5f - th / 2, tw, th, th / 2, alpha(VC[0], sbd ? 1.0f : 0.7f));
    }
}

static void draw_spectrum(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    text(x + 18, y + 10, 12, DIM, "SPECTRUM");
    float bx = x + 18, bw = w - 36, by0 = y + 30, avail = h - 30 - 20, bh = avail * 0.80f, base = by0 + bh;
    for (int g = 0; g <= 3; g++) rect(bx, by0 + bh * g / 3.0f, bw, 1, alpha(FAINT, 0.20f));
    float step = bw / NBANDS, barw = step * 0.68f, refl = avail * 0.20f;
    for (int b = 0; b < NBANDS; b++) {
        float xx = bx + b * step + (step - barw) / 2, hh2 = band[b] * bh, u = (float)b / (NBANDS - 1);
        col lo = u < 0.5f ? mix(VC[0], VC[1], u * 2) : mix(VC[1], VC[2], (u - 0.5f) * 2);
        col top = mix(lo, C(1, 1, 1, 1), 0.35f);
        if (hh2 > 1) {
            rect_grad(xx, base - hh2, barw, hh2, top, alpha(lo, 0.35f));
            float rh2 = hh2 * 0.35f < refl ? hh2 * 0.35f : refl;
            rect_grad(xx, base + 2, barw, rh2, alpha(lo, 0.22f), alpha(lo, 0.0f));
        }
        if (bandpk[b] > 0.02f) rect(xx, base - bandpk[b] * bh - 3, barw, 2, alpha(top, 0.95f));
    }
    if (!g_mobile) set_additive(1);
    for (int b = 0; !g_mobile && b < NBANDS; b += 2) {
        float u = (float)b / (NBANDS - 1);
        col lo = u < 0.5f ? mix(VC[0], VC[1], u * 2) : mix(VC[1], VC[2], (u - 0.5f) * 2);
        blob(bx + (b + 0.5f) * step, base - band[b] * bh, 12 + band[b] * 8, alpha(lo, 0.10f * band[b]));
    }
    set_additive(0);
    static const struct { double f; const char *l; } AX[] = { { 100, "100" }, { 1000, "1k" }, { 10000, "10k" } };
    for (int i = 0; i < 3; i++) {
        float xx = bx + bw * (float)(log(AX[i].f / 40.0) / log(17000.0 / 40.0));
        text(xx - text_width(AX[i].l, 11) / 2, y + h - 18, 11, alpha(DIM, 0.8f), AX[i].l);
    }
}

/* ================================================================== Orb: Geodaetennetz, vom Spektrum verformt
 * Ikosaeder, zweimal unterteilt (162 Knoten, 480 Kanten, 320 Dreiecke), leicht verrauscht. Knoten und Dreiecke werden vom
 * Spektrum nach aussen gedrueckt und leuchten auf; Aequator = Bass, Pole = Hoehen. */
#define OB_V 162
#define OB_F 320
#define OB_E 480
static float ob_u[OB_V][3];
static int ob_f[OB_F][3], ob_e[OB_E][2], ob_nv, ob_nf, ob_ne;
static float orb_bs[NBANDS];            /* geglaettetes Spektrum */

static int ob_mid(int a, int b) {       /* Mittelpunkt zweier Knoten (mit Nachschlagen, damit Knoten nicht doppelt entstehen) */
    float m[3];
    for (int k = 0; k < 3; k++) m[k] = 0.5f * (ob_u[a][k] + ob_u[b][k]);
    float l = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    for (int k = 0; k < 3; k++) m[k] /= l;
    for (int i = 0; i < ob_nv; i++)
        if (fabsf(ob_u[i][0] - m[0]) + fabsf(ob_u[i][1] - m[1]) + fabsf(ob_u[i][2] - m[2]) < 1e-4f) return i;
    for (int k = 0; k < 3; k++) ob_u[ob_nv][k] = m[k];
    return ob_nv++;
}
static void ob_init(void) {
    const float g = 1.61803399f;
    static const float iv[12][3] = { {-1, 1, 0}, {1, 1, 0}, {-1, -1, 0}, {1, -1, 0}, {0, -1, 1}, {0, 1, 1}, {0, -1, -1}, {0, 1, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, -1}, {-1, 0, 1} };
    static const int itri[20][3] = { {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},{1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
                                     {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},{4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1} };
    (void)g;
    ob_nv = 12; ob_nf = 20;
    for (int i = 0; i < 12; i++) {
        float l = sqrtf(iv[i][0] * iv[i][0] + iv[i][1] * iv[i][1] + iv[i][2] * iv[i][2]);
        for (int k = 0; k < 3; k++) ob_u[i][k] = iv[i][k] / l;
    }
    for (int i = 0; i < 20; i++) for (int k = 0; k < 3; k++) ob_f[i][k] = itri[i][k];
    for (int pass = 0; pass < 2; pass++) {
        static int nf2[OB_F][3];
        int n2 = 0;
        for (int i = 0; i < ob_nf; i++) {
            int a = ob_f[i][0], b = ob_f[i][1], c = ob_f[i][2];
            int ab = ob_mid(a, b), bc = ob_mid(b, c), ca = ob_mid(c, a);
            int t[4][3] = { {a, ab, ca}, {b, bc, ab}, {c, ca, bc}, {ab, bc, ca} };
            for (int k = 0; k < 4; k++) { nf2[n2][0] = t[k][0]; nf2[n2][1] = t[k][1]; nf2[n2][2] = t[k][2]; n2++; }
        }
        for (int i = 0; i < n2; i++) for (int k = 0; k < 3; k++) ob_f[i][k] = nf2[i][k];
        ob_nf = n2;
    }
    unsigned seed = 12345u;                              /* leichtes Rauschen: wirkt organischer als das glatte Raster */
    for (int i = 0; i < ob_nv; i++) {
        for (int k = 0; k < 3; k++) { seed = seed * 1664525u + 1013904223u; ob_u[i][k] += ((float)(seed >> 8) / 16777216.0f - 0.5f) * 0.10f; }
        float l = sqrtf(ob_u[i][0] * ob_u[i][0] + ob_u[i][1] * ob_u[i][1] + ob_u[i][2] * ob_u[i][2]);
        for (int k = 0; k < 3; k++) ob_u[i][k] /= l;
    }
    ob_ne = 0;                                           /* Kanten: jede Seite eines Dreiecks einmal */
    for (int i = 0; i < ob_nf; i++)
        for (int k = 0; k < 3; k++) {
            int a = ob_f[i][k], b = ob_f[i][(k + 1) % 3], dup = 0;
            if (a > b) { int tmp = a; a = b; b = tmp; }
            for (int j = 0; j < ob_ne; j++) if (ob_e[j][0] == a && ob_e[j][1] == b) { dup = 1; break; }
            if (!dup && ob_ne < OB_E) { ob_e[ob_ne][0] = a; ob_e[ob_ne][1] = b; ob_ne++; }
        }
}

#include "orb3d.inc"
static void draw_orb(float x, float y, float w, float h) {
    static int init;
    static float t, spin;
    if (!init) { ob_init(); init = 1; }
    float dt = (float)g_dt;
    if (dt > 0.1f) dt = 0.1f;
    float beat = g_paused ? 0.0f : g_beat;
    if (!g_paused) { t += dt; spin += dt * (0.16f + 0.35f * beat); }
    card(x, y, w, h, 0);
    text(x + 18, y + 10, 12, DIM, "ORB");
    for (int b = 0; b < NBANDS; b++) {      /* Nachbarbaender mischen: weichere Wellen */
        float l = band[b > 0 ? b - 1 : b], r = band[b < NBANDS - 1 ? b + 1 : b];
        float v = 0.5f * band[b] + 0.25f * (l + r);
        orb_bs[b] += (v - orb_bs[b]) * (v > orb_bs[b] ? 0.7f : 0.25f);
    }
    float cx = x + w / 2, cy = y + h / 2 + 6, R = 0.34f * (w < h ? w : h);
    set_additive(1);
    blob(cx, cy, R * (0.60f + 0.12f * beat), alpha(VC[0], 0.05f + 0.08f * beat));
    ob_gpu_draw(cx, cy, R, spin, t, beat, orb_bs);                       /* the mesh is moved, projected and shaded on the GPU */
    set_additive(0);
    view_switch(x, y, w);
}

/* ================================================================== Voxel spectrum
 * The spectrum as 3D voxel columns in perspective: one long column per frequency band running from the front into the depth (to the horizon); the height
 * is the current level of the band and the same along the whole depth. Same colours as the spectrum bars (VC[0] -> VC[1] -> VC[2]), light tops, fog in the
 * distance. Drawn back to front (depth blocks), outer columns first, with front, top and inner side faces. */
static float vx_lv[NBANDS];
#include "voxel3d.inc"
static void draw_voxel(float x, float y, float w, float h) {
    float dt = (float)g_dt; if (dt > 0.1f) dt = 0.1f;
    (void)dt;
    for (int b = 0; b < NBANDS; b++) {           /* mix neighbouring bands a little and smooth in time: calm columns */
        float l = band[b > 0 ? b - 1 : b], r = band[b < NBANDS - 1 ? b + 1 : b];
        float v = 0.6f * band[b] + 0.2f * (l + r);
        vx_lv[b] += (v - vx_lv[b]) * (v > vx_lv[b] ? 0.75f : 0.22f);
    }
    card(x, y, w, h, 0);
    text(x + 18, y + 10, 12, DIM, "VOXEL");
    float ax = x + 12, ay = y + 34, aw = w - 24, ah = h - 46;
    if (aw < 60 || ah < 60) { view_switch(x, y, w); return; }
    /* Real voxels, drawn on the GPU: cubes of one unit edge stacked per band as high as its level (whole cubes, with seams). The field is
     * a short one that starts away from the front edge. */
    const int NSEG = g_mobile ? 8 : 14;
    const float Z0 = 18.0f, CAMY = 17.0f, CW = 1.0f, CUBE = 0.84f, SEAM = 0.05f;
    float hor = ay + ah * 0.20f, cx = ax + aw * 0.5f, fx = aw * 0.178f * Z0 / 12.0f, fy = ah * 0.72f;
    col fogc = mix(BG1, VC[1], 0.20f);
    rect_grad(ax, ay, aw, ah, mix(BG0, VC[0], 0.03f), mix(BG1, VC[1], 0.14f));       /* backdrop */
    if (!xr_active()) {   /* floor lines towards the vanishing point */
        float zf = Z0 + NSEG * CW;
        for (int b = 0; b <= NBANDS; b += 8) {
            float wx = (b - NBANDS / 2) * CW;
            float xy[4] = { cx + wx / Z0 * fx, hor + CAMY / Z0 * fy, cx + wx / zf * fx, hor + CAMY / zf * fy };
            polyline(xy, 2, 0.5f, 3.0f, alpha(FAINT, 0.18f));
        }
    }
    if (xr_active()) {                                     /* VR: the cubes stand in the room in front of the panel (xr.c); here only the backdrop stays */
        float cols3[15] = { VC[0].r, VC[0].g, VC[0].b, VC[1].r, VC[1].g, VC[1].b, VC[2].r, VC[2].g, VC[2].b, fogc.r, fogc.g, fogc.b, BG0.r, BG0.g, BG0.b };
        xr_voxel(ax, ay, aw, ah, vx_lv, cols3);
        view_switch(x, y, w);
        return;
    }
    gfx_tex *vt = vx_render(aw, ah, fx, fy, 2.0f * (hor - ay) / ah - 1.0f, CAMY, Z0, NSEG, CUBE, SEAM, vx_lv, VC[0], VC[1], VC[2], fogc, BG0);
    tex_quad(vt, ax, ay, aw, ah, C(1, 1, 1, 1));
    view_switch(x, y, w);
}

/* Pegel: zwei waagerechte Balken */
static void draw_level(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    text(x + 18, y + 10, 12, DIM, "LEVEL");
    enum { SEG = 22 };
    int nb = 2; const float *lv = vu, *lp = vupk; const char *nm[8] = { "L", "R", "C", "LFE", "BL", "BR", "SL", "SR" };
#ifdef _WIN32
    if (g_wout > 2 && xxm_stem_n) { nb = g_wout > 8 ? 8 : g_wout; lv = vu8; lp = vupk8; }      /* surround output: a bar for every speaker (SDL order FL FR FC LFE BL BR SL SR) */
#else
    nm[0] = "L"; nm[1] = "R";
#endif
    float lw = nb > 2 ? 30.0f : 22.0f;
    float bx = x + 18 + lw, bw = w - 18 - lw - 18, sg = bw / SEG;
    float gap = nb > 2 ? 5.0f : 12.0f, top = y + 34, bh = (h - 34 - 10 - (nb - 1) * gap) / nb;
    if (nb == 2) bh = 22; if (bh > 22) bh = 22; if (bh < 4) bh = 4;
    for (int c = 0; c < nb; c++) {
        float yy = top + c * (bh + gap);
        text(x + 18, yy + (bh > 13 ? 3 : -2), nb > 2 ? 11 : 13, DIM, nm[c]);
        for (int i = 0; i < SEG; i++) {
            float lvl = (float)(i + 1) / SEG;
            col base = lvl > 0.9f ? WARN : (lvl > 0.72f ? VC[2] : OKC);
            int on = lv[c] >= lvl - 0.5f / SEG;
            rrect(bx + i * sg + 1, yy, sg - 2, bh, bh > 8 ? 2 : 1, alpha(base, on ? 0.95f : 0.12f));
        }
        int pi = (int)(lp[c] * SEG);
        if (pi > 0 && pi <= SEG) {
            float lvl = (float)pi / SEG;
            col base = lvl > 0.9f ? WARN : (lvl > 0.72f ? VC[2] : OKC);
            rrect(bx + (pi - 1) * sg + 1, yy, sg - 2, bh, bh > 8 ? 2 : 1, mix(base, C(1, 1, 1, 1), 0.4f));
        }
    }
}

/* ---------------------------------------------------------------- Kanaluebersicht */
static float ch_lvl[64], ch_pk[64], ch_pkhold[64];
static char ch_note[64][4];
static char ch_fx[64][24];
static int ch_fxcls[64];
static float ch_fxage[64], ch_noteage[64];
static int ov_last_order = -1, ov_last_row = -1;

static int overview_cols(int nch) { if (NG_TV) return nch <= 8 ? 1 : (nch <= 16 ? 2 : (nch <= 32 ? 4 : 6));      /* the Apple TV: a wide card, many columns, so the views below stay (52 voices: 9 rows) */
    if (g_portrait) return nch <= 8 ? 1 : (nch <= 16 ? 2 : 3); return nch <= 10 ? 1 : (nch <= 20 ? 2 : 3); }
static float overview_height(int nch) {
    int cols = overview_cols(nch), rows = (nch + cols - 1) / cols;
    float rh = g_portrait ? 16.0f : (cols == 1 ? 17.0f : 15.0f);
    return 38.0f + rows * rh + 10.0f;
}

/* MIDI: what each channel plays, from the notes of the file at the time that is heard (the levels have no scope of their own) */
static void midi_overview(float dt) {
    static SongMidiNote nb[2048]; static double lastonset[16];
    double T = midi_heard_sec(); int n = song_midi_notes(g_song, T - 0.6, T, nb, 2048);
    float val[16] = { 0 }; double onset[16]; int key[16] = { 0 };
    for (int c = 0; c < 16; c++) onset[c] = -1;
    for (int i = 0; i < n; i++) {
        const SongMidiNote *m = &nb[i]; int c = m->ch & 15; float a = (float)m->vel / 127.0f;
        if (T >= m->t0 && T <= m->t1) a *= 0.35f + 0.65f * expf(-(float)(T - m->t0) * 5.0f);
        else if (T > m->t1) a *= 0.35f * expf(-(float)(T - m->t1) * 9.0f);
        else continue;
        if (a > val[c]) val[c] = a;
        if (T >= m->t0 && m->t0 > onset[c]) { onset[c] = m->t0; key[c] = m->key; }
    }
    for (int c = 0; c < 16; c++) {
        SongMidiChan mc; song_midi_chan(g_song, c, &mc);
        float v = powf(fminf(val[c], 1.0f), 0.6f);
        if (v > ch_lvl[c]) ch_lvl[c] += (v - ch_lvl[c]) * 0.7f; else { ch_lvl[c] -= dt * 1.8f; if (ch_lvl[c] < v) ch_lvl[c] = v; }
        if (ch_lvl[c] >= ch_pk[c]) { ch_pk[c] = ch_lvl[c]; ch_pkhold[c] = 0.5f; }
        else if (ch_pkhold[c] > 0) ch_pkhold[c] -= dt;
        else { ch_pk[c] -= dt * 0.6f; if (ch_pk[c] < ch_lvl[c]) ch_pk[c] = ch_lvl[c]; }
        ch_noteage[c] += dt;
        if (onset[c] >= 0 && onset[c] != lastonset[c]) {
            lastonset[c] = onset[c]; ch_noteage[c] = 0;
            if (c == 9) snprintf(ch_note[c], sizeof ch_note[c], "%d", key[c]);
            else { char kn[8]; midi_keyname(kn, key[c]); snprintf(ch_note[c], sizeof ch_note[c], "%s", kn); }
        }
        if (mc.used) { snprintf(ch_fx[c], sizeof ch_fx[c], "%s", song_midi_program_name(mc.program, mc.drum)); ch_fxcls[c] = 5; ch_fxage[c] = 0; }
        else { ch_fx[c][0] = 0; ch_note[c][0] = 0; }
    }
}
static void overview_update(float dt) {
    if (!g_song) return;
    if (ov_reset) { memset(ch_lvl, 0, sizeof ch_lvl); memset(ch_pk, 0, sizeof ch_pk); memset(ch_note, 0, sizeof ch_note); memset(ch_fx, 0, sizeof ch_fx); ov_last_order = -1; ov_reset = 0; }
    if (!g_view_valid) return;
    if (song_is_midi(g_song)) { midi_overview(dt); return; }
    SongPos sp = g_view;
    int nch = song_channels(g_song);
    if (nch > 64) nch = 64;
    /* Pegel je Kanal aus dem Scope-Puffer: Spitzenwert der letzten ~600 Frames */
    unsigned wp = scope_wp(song_scope_pos(g_song));
    for (int c = 0; c < nch; c++) {
        const float *sb = g_scope + (size_t)c * SCOPE_LEN;
        float pk = 0;
        for (int k = 1; k <= 600; k++) { float v = fabsf(sb[(wp - (unsigned)k) & (SCOPE_LEN - 1)]); if (v > pk) pk = v; }
        float val = powf(fminf(pk / 0.7f, 1.0f), 0.6f);
        if (val > ch_lvl[c]) ch_lvl[c] += (val - ch_lvl[c]) * 0.7f; else { ch_lvl[c] -= dt * 1.8f; if (ch_lvl[c] < val) ch_lvl[c] = val; }
        if (ch_lvl[c] >= ch_pk[c]) { ch_pk[c] = ch_lvl[c]; ch_pkhold[c] = 0.5f; }
        else if (ch_pkhold[c] > 0) ch_pkhold[c] -= dt;
        else { ch_pk[c] -= dt * 0.6f; if (ch_pk[c] < ch_lvl[c]) ch_pk[c] = ch_lvl[c]; }
        ch_fxage[c] += dt; ch_noteage[c] += dt;
    }
    /* neue Zeile -> Note/Effekt der Zeile uebernehmen */
    if (sp.order != ov_last_order || sp.row != ov_last_row) {
        ov_last_order = sp.order; ov_last_row = sp.row;
        for (int c = 0; c < nch; c++) {
            SongCell cell; song_cell(g_song, sp.pattern, sp.row, c, &cell);
            if (cell.has_note) { memcpy(ch_note[c], cell.note, 4); ch_noteage[c] = 0; }
            int isv = 0;
            const char *nm = song_fx_name(g_song, &cell, &isv);
            if (nm) {
                if (isv) snprintf(ch_fx[c], sizeof ch_fx[c], "%s %s", nm, cell.vol + 1);
                else snprintf(ch_fx[c], sizeof ch_fx[c], "%s %s", nm, cell.fx + 1);
                ch_fxcls[c] = isv ? cell.volclass : cell.fxclass;
                ch_fxage[c] = 0;
            }
        }
    }
}

static float g_ov_fullw;                                              /* the closed Duo: the full width of the channels card (its content keeps clear of the status column) */
static void draw_overview(float x, float y, float w, float h) {
    card(x, y, g_sa_r > 0 ? g_ov_fullw : w, h, 0);
    if (!g_song) return;
    int nch = song_channels(g_song);
    if (nch > 64) nch = 64;
    int cols = overview_cols(nch), rows = (nch + cols - 1) / cols;
    float rh = g_portrait ? 16.0f : (cols == 1 ? 17.0f : 15.0f), fs = cols == 1 ? 12.0f : 11.0f;
    {   /* the card may be shorter than the list wants (low window): more columns first, then slightly tighter rows, so that no row runs out of the card */
        const float rhmin = 12.5f, room = h - 48.0f;
        int maxc = 4;                                       /* in the narrow layout too: a fourth column is better than a smaller pattern */
        while (cols < maxc && rows * rhmin > room) { cols++; rows = (nch + cols - 1) / cols; }
        if (cols > 1 && rh == (g_portrait ? 16.0f : 17.0f)) rh = g_portrait ? 16.0f : 15.0f;
        if (rows * rh > room) { rh = room / rows; if (rh < rhmin) rh = rhmin; }
        if (cols > 1) fs = 11.0f;
    }
    text(x + 18, y + 10, 12, DIM, "CHANNELS");
    float cwid = (w - 36) / cols;
    float panw = cwid * 0.17f; if (panw < 54) panw = 54; if (panw > 150) panw = 150;
    float barw = cwid * 0.26f; if (barw < 64) barw = 64; if (barw > 300) barw = 300;
    if (g_portrait) barw = cwid * (cols == 1 ? 0.55f : (cols == 2 ? 0.48f : (cols == 3 ? 0.42f : 0.34f)));
    for (int c = 0; c < nch; c++) {
        int col_i = c / rows, row_i = c % rows;
        float cx = x + 18 + col_i * cwid, cy = y + 32 + row_i * rh;
        if (cy + rh > y + h - 2) continue;                    /* never draw outside the card */
        col lc = VC[c % 3];
        /* Nummer */
        char nb[8]; snprintf(nb, sizeof nb, "%02d", c + 1);
        text(cx, cy + 1, fs, alpha(FAINT, 1.0f), nb);
        /* Volumebar */
        float bx = cx + 22, bh = rh - 6;
        rrect(bx, cy + 2, barw, bh, 3, alpha(FAINT, 0.16f));
        float lw = barw * ch_lvl[c];
        if (xr_active()) {                                     /* VR: the bar is a box growing out of the panel (xr.c) */
            col l2 = ch_lvl[c] > 0.9f ? WARN : (ch_lvl[c] > 0.72f ? VC[2] : lc); float rgb[3] = { l2.r, l2.g, l2.b };
            xr_bar(bx, cy + 2, barw, bh, ch_lvl[c], rgb, ch_pk[c]);
        } else
        if (lw > 1.5f) {
            col l2 = ch_lvl[c] > 0.9f ? WARN : (ch_lvl[c] > 0.72f ? VC[2] : lc);
            rrect(bx, cy + 2, lw, bh, 3, alpha(l2, 0.85f));
            rect_grad(bx + 1, cy + 3, lw - 2, bh * 0.5f, alpha(C(1, 1, 1, 1), 0.28f), alpha(C(1, 1, 1, 1), 0.0f));
        }
        if (ch_pk[c] > 0.03f && !xr_active()) rect(bx + barw * ch_pk[c] - 1, cy + 2, 2, bh, alpha(mix(lc, C(1, 1, 1, 1), 0.5f), 0.9f));
        /* Note */
        float nx = bx + barw + 10;
        float na = ch_noteage[c] < 0.25f ? 1.0f : 0.55f;
        text(nx, cy + 1, fs, ch_note[c][0] ? alpha(TXT, na) : alpha(FAINT, 0.4f), ch_note[c][0] ? ch_note[c] : "...");
        if (g_portrait) continue;           /* Hochformat: ohne Effekttext und Panning */
        /* Effekt (blendet nach kurzer Zeit aus) */
        float ex = nx + text_width("C#4", fs) + 12, ew = cx + cwid - panw - 14 - ex;
        if (ch_fx[c][0]) {
            float fa = ch_fxage[c] < 0.5f ? 1.0f : (1.0f - (ch_fxage[c] - 0.5f) / 0.8f);
            if (fa > 0.02f) {
                char fb[40]; snprintf(fb, sizeof fb, "%s", ch_fx[c]);
                fit_text(fb, ew > 20 ? ew : 20, fs);
                text(ex, cy + 1, fs, alpha(FXC[ch_fxcls[c] < 6 ? ch_fxcls[c] : 5], fa), fb);
            }
        }
        /* Panning */
        float px = cx + cwid - panw - 4;
        int pan = song_chan_pan(g_song, c);
        for (int d = 0; d < 9; d++) rect(px + (panw - 2) * d / 8.0f, cy + rh / 2, 2, 2, alpha(FAINT, d == 4 ? 0.9f : 0.5f));
        float mxp = px + (panw - 6) * (float)pan / 255.0f;
        float act = 0.35f + 0.65f * ch_lvl[c];
        set_additive(1);
        blob(mxp + 3, cy + rh / 2 + 1, 7, alpha(lc, 0.25f * act));
        set_additive(0);
        rrect(mxp, cy + rh / 2 - 3, 6, 7, 3, alpha(mix(lc, C(1, 1, 1, 1), 0.3f), act));
    }
}


/* ---------------------------------------------------------------- Logo (ngPlayer) */
static const int LG_BAR[6][3] = { {26,70,60}, {48,44,86}, {70,24,106}, {92,54,76}, {114,36,94}, {136,78,52} }; /* x, y, h im 160er Raster */
static void draw_logo(float x, float y, float s) {
    float k = s / 160.0f;
    col cy = C(0.133f, 0.827f, 0.933f, 1), pk = C(0.957f, 0.447f, 0.714f, 1);
    rrect(x - 1, y - 1, s + 2, s + 2, 36 * k + 1, C(1, 1, 1, 0.10f));
    rrect(x, y, s, s, 36 * k, C(0.055f, 0.086f, 0.149f, 1));
    for (int i = 0; i < 6; i++)
        rrect(x + LG_BAR[i][0] * k, y + LG_BAR[i][1] * k, 14 * k, LG_BAR[i][2] * k, 5 * k, (i & 1) ? pk : cy);
    rrect(x + 26 * k, y + 140 * k, 124 * k, 3 * k, 1.5f * k, alpha(cy, 0.35f));
}
#define TAGLINE "Ultimate Tracker Player"      /* the same line in every version (Linux, Web, iOS, macOS) */
#if defined(__APPLE__) || defined(__ANDROID__)
/* Apple versions: no wax seal with the version number. On iOS its place (top right corner of the card) takes the AirPlay button: a native view
 * (AVRoutePickerView, see ios_glue.m) put over the window; here only the round background is drawn and the place is remembered for the frame. */
static float g_ap_x, g_ap_y, g_ap_r; static int g_ap_seen;
#if TARGET_OS_IPHONE || defined(__ANDROID__)
static void ma_show(int on);
/* Two round buttons for the iPhone / iPad (no menu bar, no keyboard shortcut): 0 = open files from the device (the document picker), 1 = enter a Mod Archive ID */
#if defined(__APPLE__) && !TARGET_OS_TV
static void spatial_cycle(void); extern volatile int xxm_stem_n; int ios_spatial_active(void);
static void draw_surround_btn(float cx, float cy, float r) {          /* four small speakers round a centre point; lit while the 3D mixer is on */
    int hv = hit(cx - r, cy - r, 2 * r, 2 * r), on = ios_spatial_active();
    rrect(cx - r, cy - r, 2 * r, 2 * r, r, on ? alpha(VC[0], 0.35f) : C(0.13f, 0.18f, 0.28f, hv ? 1.0f : 0.92f));
    col c = on ? VC[0] : (hv ? TXT : DIM);
    for (int k = 0; k < 4; k++) {                                   /* four speakers (box + cone) facing the middle, three small wave dots in front of each, a listener dot in the centre */
        float dx = k == 0 ? 0.0f : k == 1 ? 1.0f : k == 2 ? 0.0f : -1.0f, dy = k == 0 ? -1.0f : k == 1 ? 0.0f : k == 2 ? 1.0f : 0.0f, px = -dy, py = dx;
#define SP(a, b) cx + r * ((a) * dx + (b) * px), cy + r * ((a) * dy + (b) * py)
        float bo = 0.90f, bi = 0.74f, co = 0.56f;
        tri(SP(bo, -0.15f), SP(bo, 0.15f), SP(bi, 0.15f), c); tri(SP(bo, -0.15f), SP(bi, 0.15f), SP(bi, -0.15f), c);                     /* the box */
        tri(SP(bi, -0.15f), SP(bi, 0.15f), SP(co, 0.34f), c); tri(SP(bi, -0.15f), SP(co, 0.34f), SP(co, -0.34f), c);                       /* the cone */
        for (int w = -1; w <= 1; w++) { float a = w == 0 ? 0.40f : 0.36f, b = w * 0.25f; rrect(cx + r * (a * dx + b * px) - r * 0.055f, cy + r * (a * dy + b * py) - r * 0.055f, r * 0.11f, r * 0.11f, r * 0.055f, c); }
#undef SP
    }
    rrect(cx - r * 0.10f, cy - r * 0.10f, r * 0.20f, r * 0.20f, r * 0.10f, c);
    if (clicked(cx - r - 4, cy - r - 4, 2 * r + 8, 2 * r + 8)) { click = 0; spatial_cycle(); }
}
#endif
static void draw_import_btn(float cx, float cy, float r, int kind) {
    int hv = hit(cx - r, cy - r, 2 * r, 2 * r);
    rrect(cx - r, cy - r, 2 * r, 2 * r, r, C(0.13f, 0.18f, 0.28f, hv ? 1.0f : 0.92f));
    col c = hv ? TXT : DIM;
    if (kind == 0) {                                                       /* a folder */
        rrect(cx - r * 0.50f, cy - r * 0.40f, r * 0.45f, r * 0.24f, r * 0.08f, c);
        rrect(cx - r * 0.50f, cy - r * 0.26f, r * 1.00f, r * 0.64f, r * 0.12f, c);
    } else {
        float tw = text_width("#", 16);
        text(cx - tw / 2, cy - 9, 16, c, "#");
    }
    if (clicked(cx - r - 4, cy - r - 4, 2 * r + 8, 2 * r + 8)) { click = 0; if (kind == 0) ios_pick_files(); else ma_show(1); }
}
#endif
static void draw_apple_corner(float cx, float cy, float r) {
#if TARGET_OS_IPHONE
    rrect(cx - r, cy - r, 2 * r, 2 * r, r, alpha(BG0, 0.0f));
    set_additive(0);
    rrect(cx - r, cy - r, 2 * r, 2 * r, r, C(0.13f, 0.18f, 0.28f, 0.92f));
    g_ap_x = cx; g_ap_y = cy; g_ap_r = r; g_ap_seen = 1;
#else
    (void)cx; (void)cy; (void)r;
#endif
}
#endif
/* ---------------------------------------------------------------- Wachssiegel (Meilenstein, oben rechts in der Logo-Box) */
#define SEAL_TEXT "2.10"         /* Text im Siegel: hier aendern */
#define SEAL_ROT 0.7854f         /* Drehung im Uhrzeigersinn (45 Grad) */
static void seal_lobes(float cx, float cy, float r, col c) {
    static const float lr[12] = { 1.00f, 0.93f, 1.05f, 0.96f, 1.02f, 0.92f, 1.04f, 0.97f, 1.01f, 0.94f, 1.06f, 0.95f };
    rrect(cx - r * 0.84f, cy - r * 0.84f, r * 1.68f, r * 1.68f, r * 0.84f, c);
    for (int i = 0; i < 12; i++) {
        float a = i * 0.5236f + 0.3f + SEAL_ROT, d = r * 0.78f * lr[i], lrad = r * 0.24f * lr[(i + 5) % 12];
        rrect(cx + cosf(a) * d - lrad, cy + sinf(a) * d - lrad, lrad * 2, lrad * 2, lrad, c);
    }
}
/* Stateless fire: every particle lives in cycles (phase = time * speed), its randomness comes from a hash of (particle, cycle),
 * so no per-particle state is needed. Additive blobs: white-yellow core -> orange -> red -> gone. */
static float fhash(unsigned n) { n = n * 747796405u + 2891336453u; n = ((n >> ((n >> 28) + 4)) ^ n) * 277803737u; n = (n >> 22) ^ n; return (float)(n & 0xFFFF) / 65535.0f; }
static col fire_col(float u) {
    if (u < 0.16f) return mix(C(1.00f, 0.90f, 0.50f, 1), C(1.00f, 0.60f, 0.12f, 1), u / 0.16f);
    if (u < 0.55f) return mix(C(1.00f, 0.60f, 0.12f, 1), C(0.90f, 0.20f, 0.04f, 1), (u - 0.16f) / 0.39f);
    return mix(C(0.90f, 0.20f, 0.04f, 1), C(0.35f, 0.05f, 0.04f, 1), (u - 0.55f) / 0.45f);
}
/* front = 0: flames licking out behind the seal; front = 1: shorter tongues rising from the wax surface (over the lettering) */
static void seal_flames(float cx, float cy, float r, float t, float beat, float flick, int front) {
    int n = g_mobile ? 10 : 22;
    float pow_ = 1.0f + 0.55f * beat;
    for (int i = 0; i < n; i++) {
        float sp = 0.85f + 0.9f * fhash((unsigned)i * 7 + 1);
        float ph = t * sp + fhash((unsigned)i * 3 + 2) * 8.0f, cyc = floorf(ph), u = ph - cyc;
        unsigned sd = (unsigned)i * 131u + (unsigned)cyc * 17u + (front ? 9001u : 0u);
        float a = -2.3f + (fhash(sd) + fhash(sd + 1) - 1.0f) * (front ? 1.6f : 2.6f);             /* around the rim, biased to the upper left */
        float ro = front ? r * (0.45f + 0.5f * fhash(sd + 4)) : r * 0.85f;
        float ox = cx + cosf(a) * ro, oy = cy + sinf(a) * ro;
        float dx = cosf(a) * 0.55f - 0.55f, dy = sinf(a) * 0.45f - 0.55f, dl = sqrtf(dx * dx + dy * dy);   /* outwards + wind to the upper left */
        dx /= dl; dy /= dl;
        float L = r * (front ? 0.8f : 1.3f + 1.5f * fhash(sd + 2)) * pow_, ue = powf(u, 0.8f);
        float wob = sinf(u * 9.0f + fhash(sd + 5) * 6.0f) * r * 0.16f * u;
        float px = ox + dx * L * ue - dy * wob, py = oy + dy * L * ue + dx * wob;
        float sz = r * (front ? 0.30f : 0.42f) * (0.6f + 0.7f * fhash(sd + 3)) * (1.0f - 0.85f * u);
        float al = (u < 0.12f ? u / 0.12f : 1.0f) * powf(1.0f - u, 1.3f) * (front ? 0.16f : 0.30f);
        col c = fire_col(u);
        blob(px, py, sz * 1.9f, alpha(c, 0.06f * al));                             /* soft halo */
        blob(px, py, sz, alpha(c, 0.5f * al));
        float u2 = u > 0.06f ? u - 0.06f : 0.0f, ue2 = powf(u2, 0.8f);            /* trailing blob: makes the tongue longer */
        blob(ox + dx * L * ue2 - dy * wob * 0.8f, oy + dy * L * ue2 + dx * wob * 0.8f, sz * 0.8f, alpha(fire_col(u2), 0.45f * al));
    }
    if (front) return;
    int nt = g_mobile ? 6 : 11, np = g_mobile ? 6 : 9;                             /* flame tongues: S-shaped, thinning towards the tip, the tips curl upwards (heat rises) */
    for (int k = 0; k < nt; k++) {
        float fk = (float)k;
        float ak = -3.0f + (fk - (nt - 1) * 0.5f) * (3.0f / (float)nt) + 0.12f * sinf(t * 1.7f + fk * 2.3f);
        float len = r * (1.0f + 0.9f * fhash((unsigned)k * 19 + 3)) * (0.78f + 0.26f * sinf(t * (5.0f + fk * 0.7f) + fk) + 0.10f * sinf(t * 17.0f + fk * 1.9f)) * (1.0f + 0.5f * beat);
        float dx = cosf(ak) * 0.8f - 0.5f, dy = sinf(ak) * 0.8f - 0.2f, dl = sqrtf(dx * dx + dy * dy);
        dx /= dl; dy /= dl;
        float bx = cx + cosf(ak) * r * 0.86f, by = cy + sinf(ak) * r * 0.86f, ph = t * 3.4f + fk * 1.7f;
        float pts[2 * 12];
        for (int m = 0; m < np; m++) {
            float sf = (float)m / (float)(np - 1);
            float sw = r * 0.30f * sinf(sf * 4.2f + ph) * sf;                       /* S-curve, flickering along the flame */
            pts[2 * m] = bx + dx * len * sf - dy * sw;
            pts[2 * m + 1] = by + dy * len * sf + dx * sw - r * 0.85f * sf * sf;    /* rising curl */
        }
        float g = 0.55f + 0.45f * flick;
        blob(bx, by, r * 0.5f, alpha(C(1.0f, 0.35f, 0.06f, 1), 0.14f * g));
        static const float LW[3] = { 0.26f, 0.16f, 0.075f }, LF[3] = { 1.0f, 0.72f, 0.42f }, LA[3] = { 0.26f, 0.34f, 0.46f };
        static const col LC[3] = { { 0.92f, 0.16f, 0.04f, 1 }, { 1.00f, 0.52f, 0.08f, 1 }, { 1.00f, 0.92f, 0.55f, 1 } };
        for (int ly = 0; ly < 3; ly++) {
            int ns = (int)((np - 1) * LF[ly] + 0.5f);
            for (int m = 0; m < ns; m++) {                                          /* one ribbon piece per segment: width tapers to the tip */
                float tp = (float)m / (float)ns, w = r * LW[ly] * powf(1.0f - tp, 0.85f) + 0.4f;
                polyline(pts + 2 * m, 2, w, 1.5f, alpha(LC[ly], LA[ly] * g * (1.0f - 0.4f * tp)));
            }
        }
    }
    int ne = g_mobile ? 6 : 14;                                                    /* embers: small sparks flying away, drifting left with the wind */
    for (int i = 0; i < ne; i++) {
        float sp = 0.35f + 0.5f * fhash((unsigned)i * 11 + 5);
        float ph = t * sp + fhash((unsigned)i * 5 + 6) * 9.0f, cyc = floorf(ph), u = ph - cyc;
        unsigned sd = (unsigned)i * 977u + (unsigned)cyc * 31u;
        float a = -1.5708f + (fhash(sd) - 0.5f) * 2.6f;
        float L = r * (1.8f + 2.4f * fhash(sd + 1)), ue = 1.0f - (1.0f - u) * (1.0f - u);
        float px = cx + cosf(a) * r * 0.8f + (cosf(a) * 0.6f - 0.7f * u) * L * ue + sinf(u * 14.0f + fhash(sd + 2) * 6.0f) * r * 0.10f;
        float py = cy + sinf(a) * r * 0.8f + (sinf(a) * 0.6f - 1.0f) * L * ue * 0.9f;
        float fl = 0.6f + 0.4f * sinf(t * 23.0f + (float)i * 4.1f), al = (u < 0.08f ? u / 0.08f : 1.0f) * (1.0f - u) * fl;
        blob(px, py, 1.1f + 0.9f * fhash(sd + 3), alpha(mix(C(1.0f, 0.85f, 0.4f, 1), C(1.0f, 0.4f, 0.1f, 1), u), 0.95f * al));
    }
}
/* Molten wax drops: now and then a drop swells at the lower rim of the seal, lets go, falls over the card (cooling from glowing orange to dark red) and splashes. */
static void seal_drop(float cx, float cy, float r, float t, float off, float per) {
    float tt = t + off, ph = fmodf(tt, per);
    unsigned cyc = (unsigned)(tt / per) * 7u + (unsigned)(off * 10.0f);
    const float TF = 1.3f, TD = 0.95f, TS = 0.4f;                                  /* swelling, falling, splash (seconds) */
    float a = 1.5708f + (fhash(cyc + 1) - 0.5f) * 1.5f;                            /* somewhere along the lower rim */
    float bx = cx + cosf(a) * r * 0.9f, by = cy + sinf(a) * r * 0.9f;
    col hot = C(1.00f, 0.52f, 0.12f, 1), wax = C(0.68f, 0.07f, 0.09f, 1), hi = C(1.00f, 0.80f, 0.55f, 1);
    if (ph < TF) {                                                                 /* hanging: the drop swells and sags */
        float u = ph / TF, w = r * (0.06f + 0.18f * u * u), sag = r * 0.30f * u * u * u;
        col c = mix(hot, wax, 0.45f);
        rrect(bx - w, by - w * 0.5f, w * 2, w * 1.5f + sag, w, c);
        rrect(bx - w * 0.35f, by - w * 0.1f, w * 0.5f, w * 0.7f, w * 0.25f, alpha(hi, 0.6f));
    } else if (ph < TF + TD) {                                                     /* falling */
        float v = (ph - TF) / TD, w = r * 0.24f, y = by + r * 0.25f + r * 3.6f * v * v, st = w * (0.4f + 1.4f * v);
        float fa = v > 0.85f ? (1.0f - v) / 0.15f : 1.0f;
        col c = mix(hot, wax, v);
        set_additive(1); blob(bx, y, w * 2.6f, alpha(hot, 0.35f * (1.0f - v) * fa)); set_additive(0);
        rrect(bx - w * 0.8f, y - st, w * 1.6f, w + st, w * 0.8f, alpha(c, fa));                                   /* stretched tear */
        rrect(bx - w * 0.3f, y - st * 0.2f, w * 0.5f, w * 0.7f, w * 0.25f, alpha(hi, 0.55f * (1.0f - v) * fa));
    } else if (ph < TF + TD + TS) {                                                /* splash on the card */
        float u = (ph - TF - TD) / TS, y = by + r * 0.25f + r * 3.6f, rr = r * (0.10f + 0.35f * u), pts[2 * 13];
        for (int i = 0; i < 13; i++) { float an = i * 6.2832f / 12; pts[2 * i] = bx + cosf(an) * rr; pts[2 * i + 1] = y + sinf(an) * rr * 0.35f; }
        polyline(pts, 13, 1.6f, 1.0f, alpha(mix(hot, wax, 0.6f), 0.7f * (1.0f - u)));
    }
}
static void draw_seal(float cx, float cy, float r, const char *label) {
    { static int off = -1; if (off < 0) off = getenv("NGPLAYER_TEST_NOSEAL") != NULL; if (off) return; }      /* test hook: no seal (the Apple apps have none; for store screenshots made on Linux) */
    static float age;                                                              /* Sekunden seit Programmstart */
    age += (float)g_dt;
    const float T1 = 0.30f;                                                        /* Dauer des Falls bis zum Aufschlag */
    float since = age - T1, sc, al, heat;
    if (age < T1) { float u = age / T1; sc = 1.0f + 1.0f * (1 - u) * (1 - u); al = u < 0.4f ? u / 0.4f : 1.0f; heat = 1.0f; }
    else { sc = 1.0f - 0.10f * expf(-since * 9.0f) * sinf(since * 18.0f); al = 1.0f; heat = expf(-since * 1.1f); }
    float beat = g_paused ? 0.0f : g_beat;
    float flick = 0.5f + 0.25f * sinf(age * 13.0f) + 0.15f * sinf(age * 7.3f + 1.0f) + 0.10f * sinf(age * 31.0f);   /* fire flicker, 0..1 */
    float burn = 0.34f + 0.16f * flick + 0.12f * beat;                             /* the seal burns all the time: wax stays glowing */
    if (heat < burn) heat = burn;
    float gl = heat + 0.35f + 0.25f * flick + 0.25f * beat;                        /* glow + flicker + pulse with the beat */
    col dk = mix(C(0.34f, 0.03f, 0.05f, 1), C(0.80f, 0.20f, 0.05f, 1), heat * 0.6f);
    col md = mix(C(0.68f, 0.07f, 0.09f, 1), C(1.00f, 0.45f, 0.10f, 1), heat * 0.85f);
    col lt = mix(C(0.90f, 0.26f, 0.22f, 1), C(1.00f, 0.88f, 0.45f, 1), heat);
    r *= sc;
    set_additive(1);                                                               /* Glut hinter dem Siegel */
    blob(cx, cy, r * (1.25f + 0.35f * heat), alpha(C(1.0f, 0.32f, 0.06f, 1), 0.12f * gl * al));
    blob(cx, cy, r * (0.85f + 0.35f * heat), alpha(C(1.0f, 0.32f, 0.06f, 1), 0.24f * gl * al));
    seal_flames(cx, cy, r, age, beat, flick, 0);                                          /* flames licking out behind the seal */
    set_additive(0);
    blob(cx + 1.5f, cy + 3.0f, r * 0.55f, C(0, 0, 0, 0.55f * al));                 /* Schatten */
    seal_lobes(cx + 0.8f, cy + 1.0f, r, alpha(dk, al));                            /* dunkler Rand unten rechts */
    seal_lobes(cx - 0.4f, cy - 0.5f, r, alpha(md, al));                            /* Wachskoerper */
    float ri = r * 0.70f;                                                          /* eingedrueckte Mulde */
    rrect(cx - ri + 0.9f, cy - ri + 0.9f, ri * 2, ri * 2, ri, alpha(lt, 0.75f * al));
    rrect(cx - ri - 0.9f, cy - ri - 0.9f, ri * 2, ri * 2, ri, alpha(dk, al));
    rrect(cx - ri + 0.9f, cy - ri + 0.9f, (ri - 0.9f) * 2, (ri - 0.9f) * 2, ri - 0.9f, alpha(mix(md, dk, 0.12f), al));
    float ts = r * 0.80f, tx = cx - text_width(label, ts) / 2, ty = cy - ts * 0.44f;
    text_rot(cx + 0.8f, cy + 0.8f, SEAL_ROT, tx + 0.8f, ty + 0.8f, ts, alpha(dk, al), label);              /* erhabene Schrift, gedreht */
    text_rot(cx - 0.5f, cy - 0.5f, SEAL_ROT, tx - 0.5f, ty - 0.5f, ts, alpha(lt, 0.85f * al), label);
    text_rot(cx, cy, SEAL_ROT, tx, ty, ts, alpha(mix(md, lt, 0.35f), al), label);
    set_additive(1);
    blob(cx - r * 0.35f, cy - r * 0.42f, r * 0.30f, alpha(C(1, 0.9f, 0.8f, 1), 0.30f * al));   /* Glanz */
    blob(cx, cy, r * 0.5f, alpha(C(1.0f, 0.55f, 0.15f, 1), 0.40f * heat * al));                /* heisses Wachs */
    float gs = sinf(age * 1.3f);                                                   /* Glanzpunkt wandert am Rand entlang */
    if (gs > 0) { float g6 = gs * gs * gs * gs * gs * gs, ga = age * 0.9f; blob(cx + cosf(ga) * r * 0.8f, cy + sinf(ga) * r * 0.8f, r * 0.16f, alpha(C(1, 0.85f, 0.7f, 1), 0.55f * g6)); }
    if (since > 0 && since < 0.55f) {                                              /* Druckwelle beim Aufschlag */
        float u = since / 0.55f, rr = r * (1.0f + 1.3f * u), pts[2 * 25];
        for (int i = 0; i < 25; i++) { float an = i * 6.2832f / 24; pts[2 * i] = cx + cosf(an) * rr; pts[2 * i + 1] = cy + sinf(an) * rr; }
        polyline(pts, 25, 2.0f, 3.0f, alpha(C(1.0f, 0.55f, 0.2f, 1), 0.55f * (1 - u) * (1 - u)));
    }
    if (since > 0 && since < 1.0f) {                                               /* Funken */
        for (int i = 0; i < 12; i++) {
            float an = i * 0.5236f + 0.4f + 0.3f * sinf(i * 2.7f), sp = r * (1.8f + (i % 4) * 0.55f);
            float dd = sp * 0.35f * (1.0f - expf(-5.0f * since)), fa = 1.0f - since;
            blob(cx + cosf(an) * dd, cy + sinf(an) * dd + 14.0f * since * since, 1.3f + 0.4f * (i % 3), alpha(C(1.0f, 0.7f, 0.25f, 1), 0.9f * fa * fa));
        }
    }
    seal_flames(cx, cy, r, age, beat, flick, 1);                                          /* tongues over the wax */
    set_additive(0);
    seal_drop(cx, cy, r, age, 0.0f, 5.3f);                                         /* drips: two with different rhythms */
    seal_drop(cx, cy, r, age, 2.9f, 8.1f);
}
/* ---------------------------------------------------------------- Soundchips (Kopfzeile)
   Gezeichnet mit den vorhandenen Primitiven (Koordinaten im 320x200-Raster, Chip um 160,100). */
#define BEATC C(0.133f, 0.827f, 0.933f, 1)      /* Akzentfarbe des Beat-Pulses (Cyan wie das Logo) */
static float chip_tsz(float fs, float k) { float z = fs * k; return z < 7.0f ? 7.0f : z; }
static void chip_dip(float x, float y, float h, float beat) {            /* Paula, DIP-48 (MOS 8364R7); h = Hoehe, Breite = 5 * h */
    float k = h / 100.0f;
    col pin = mix(C(0.62f, 0.65f, 0.70f, 1), BEATC, 0.55f * beat), body = C(0.23f, 0.24f, 0.255f, 1), ink = mix(C(0.79f, 0.80f, 0.83f, 1), C(1, 1, 1, 1), 0.5f * beat), dimple = C(0.09f, 0.095f, 0.10f, 1);
    float x0 = 10, x1 = 490, pw = (x1 - x0) / 24.0f;
    for (int i = 0; i < 24; i++) {
        float px = x0 + i * pw + pw * 0.22f;
        rect(x + px * k, y, pw * 0.56f * k, 12 * k, pin);
        rect(x + px * k, y + 88 * k, pw * 0.56f * k, 12 * k, pin);
    }
    rrect(x + (x0 - 4) * k - 1, y + 11 * k - 1, (x1 - x0 + 8) * k + 2, 78 * k + 2, 3 * k + 1, C(0.07f, 0.07f, 0.08f, 1));
    rrect(x + (x0 - 4) * k, y + 11 * k, (x1 - x0 + 8) * k, 78 * k, 3 * k, body);
    rrect(x + (95 - 12) * k, y + (50 - 12) * k, 24 * k, 24 * k, 12 * k, dimple);
    rrect(x + (415 - 12) * k, y + (50 - 12) * k, 24 * k, 24 * k, 12 * k, dimple);
    float cx = x + 250 * k, z;
    z = chip_tsz(15, k); text(cx - text_width("MOS", z) / 2, y + 36 * k - z * 0.8f, z, ink, "MOS");
    z = chip_tsz(17, k); text(cx - text_width("8364R7", z) / 2, y + 57 * k - z * 0.8f, z, ink, "8364R7");
    z = chip_tsz(14, k); text(cx - text_width("1589  27", z) / 2, y + 77 * k - z * 0.8f, z, ink, "1589  27");
}
/* Which chip: 5 = the Amiga 500 (TFMX, AHX, SoundFX, Musicline, MOD and MED up to 4 channels; the drawn Paula chip, kind 0, is not used any more), 1 = GF1 (up to 14 voices), 2 = InterWave (15 to 32 voices), 3 = Terratec EWS64 (more than 32 voices),
 * 4 = the AdLib Gold card (the pure FM formats, Yamaha OPL3), 8 = the Sound Blaster AWE32 (FM next to samples) */
static int chip_kind_of(const char *f, int n) {
    if (!strcmp(f, "MIDI")) return 6;                                  /* the MIDI sound module */
    if (!strcmp(f, "AMD") || !strcmp(f, "MAD") || !strcmp(f, "A2M") || !strcmp(f, "HERAD") || !strcmp(f, "RAD") || !strcmp(f, "LDS")) return 4;
    if (!strcmp(f, "TFMX") || !strcmp(f, "AHX") || !strcmp(f, "SFX") || !strcmp(f, "ML") || !strcmp(f, "OKT") || !strcmp(f, "AON") || !strcmp(f, "SA") || !strcmp(f, "FC") || !strcmp(f, "BP") || !strcmp(f, "SD1") || !strcmp(f, "SD2") || ((!strcmp(f, "MOD") || !strcmp(f, "MED")) && n <= 4)) {     /* the Amiga formats that run on the four Paula voices (Musicline also with 8 voices: they are mixed into the four) */
        return 5;                                                      /* the Amiga 500 (desktop and web) */
    }
    return n > 32 ? 3 : (n >= 15 ? 2 : 1);
}
static int chip_kind_song(const Song *sg) {                    /* MIDI: the black module for files written for the MT-32, the other one for the rest */
    if (song_is_midi(sg)) { int known; return !strcmp(song_midi_standard(sg, &known), "MT-32") ? 7 : 6; }
    if (song_fm_in_sample_format(sg)) return 8;                        /* FM in a format that can also hold samples (S3M with AdLib instruments): the Sound Blaster AWE32 (OPL3 and wavetable); the pure FM formats keep the AdLib Gold */
    return chip_kind_of(song_format(sg), song_channels(sg));
}
/* "MT32" in the title, the file name, the folders of the path or the name of the MIDI interface that plays it: the file is meant for the Roland MT-32 (the black module, "best played on MT-32"),
 * also when the file itself does not say so. Spaces, dashes and case do not matter (MT-32, mt 32, MT32). */
static int has_mt32(const char *t) {
    char n[600]; size_t k = 0;
    for (; t && *t && k + 1 < sizeof n; t++) if (isalnum((unsigned char)*t)) n[k++] = (char)tolower((unsigned char)*t);
    n[k] = 0; return strstr(n, "mt32") != NULL;
}
/* Which Roland module a name says (title, file name, folders, label or name of the MIDI interface; spaces, dashes and case do not matter): 1 = MT-32, 2 = SC-55 (also SC-155 and the SC-55mkII),
 * 3 = SC-88 (also the SC-88 Pro and SC-8820), 0 = none. The first one named wins. */
static int module_in_name(const char *t) {
    char n[600]; size_t k = 0;
    for (; t && *t && k + 1 < sizeof n; t++) if (isalnum((unsigned char)*t)) n[k++] = (char)tolower((unsigned char)*t);
    n[k] = 0;
    const char *m = strstr(n, "mt32"), *y = strstr(n, "mu80"), *a = strstr(n, "sc88"), *b = strstr(n, "sc55"), *c = strstr(n, "sc155");
    if (!b || (c && c < b)) b = c;
    const char *best = NULL; int r = 0;
    if (m) { best = m; r = 1; }
    if (b && (!best || b < best)) { best = b; r = 2; }
    if (a && (!best || a < best)) { best = a; r = 3; }
    if (y && (!best || y < best)) { best = y; r = 4; }
    return r;
}
static const char *ml_get(const char *key);
static int module_port_in_use(void) {                /* the MIDI output in use is an interface called MT32, SC55 / SC155 or SC88 (its own label, or the name of the port): 0 none, 1 MT-32, 2 SC-55, 3 SC-88 */
#if NG_HWMIDI
    if (!midi_hardware_on()) return 0;
    static char oid[32]; static int res; const char *id = midi_output_id();
    if (strcmp(oid, id)) {
        snprintf(oid, sizeof oid, "%s", id); res = module_in_name(midi_output_name());
        MidiOutPort p[16]; int n = midi_output_ports(p, 16);
        for (int i = 0; i < n && !res; i++) if (!strcmp(p[i].id, id)) { const char *l = ml_get(p[i].key); res = module_in_name(p[i].client); if (!res) res = module_in_name(p[i].label); if (!res && l) res = module_in_name(l); }
    }
    return res;
#else
    return 0;
#endif
}
static int module_hint(void) {                       /* the module the file is meant for, as far as a name says: the MIDI interface in use first, then the title, file name and folders */
    if (!g_song || !song_is_midi(g_song)) return 0;
    static const Song *cs; static int cc = -2, cr; static char coid[32]; const char *oid = NG_HWMIDI && midi_hardware_on() ? midi_output_id() : "";
    if (cs != g_song || cc != cur || strcmp(coid, oid)) {
        cs = g_song; cc = cur; snprintf(coid, sizeof coid, "%s", oid);
        cr = module_port_in_use();
        if (!cr && cur >= 0 && cur < npl) { cr = module_in_name(pl[cur].label); if (!cr) cr = module_in_name(pl[cur].path); }
        if (!cr) cr = module_in_name(song_title(g_song));
        if (!cr && song_midi_xg(g_song)) cr = 4;             /* the file sends XG System On (Yamaha): the MU80 (a single XG effect message in a GM file does not count) */
        if (!cr && song_midi_sc88(g_song)) cr = 3;           /* nothing named: the file itself sends SC-88 only GS messages (measured: 17 of 28 SC-88 demo files, none of the 13 SC-55 demos) */
    }
    return cr;
}
static int mt32_hint(void) { return module_hint() == 1; }
static int chip_kind(void) {
    static int tk = -1; if (tk < 0) { const char *e = getenv("NGPLAYER_TEST_KIND"); tk = e ? atoi(e) : 0; }      /* test: this chip for every MIDI file (9 = the single-height module) */
    if (tk > 0 && g_song && song_is_midi(g_song)) return tk;
    int h = g_song ? module_hint() : 0;
    if (h == 1) return 7;                                /* MT-32 */
    if (h == 3) return 9;                                /* SC-88 */
    if (h == 4) return 10;                               /* MU80 */
    if (h == 2) return 6;                                /* SC-55 */
    return chip_kind_song(g_song);
}
#include "card3d.inc"
/* The display of the MT-32 module: the title of the MIDI file in its 2 x 20 character LCD. The front picture of the module (the baked panel with an empty green display) is drawn into a render
 * target and the characters on top of it, in the cells of a character LCD; the 3D card uses that target as its front picture instead of the baked one. Done again when the title changes. */
/* the Sound Canvas style module: the 16 channel bar graph of its display runs with the real levels of the MIDI channels (the rest of the front is the baked picture) */
#include "lcd_font.h"
/* a text in the dot matrix of the display of the MU80 module (the font of the MT-32 module, 5 x 9 dots), pw = the pitch of the dots in texture pixels */
static void lcd_dots(float x, float y, float pw, const char *s, col c) {
    for (int i = 0; s[i]; i++) {
        int ci = (unsigned char)s[i]; if (ci < 32 || ci > 126) ci = '?';
        const unsigned char *g = lcd_font[ci - 32];
        for (int r = 0; r < 9; r++) for (int k = 0; k < 5; k++) if ((g[r] >> (4 - k)) & 1) rect(x + (i * 6 + k) * pw, y + r * pw, pw * 0.88f, pw * 0.88f, c);
    }
}
static void lcd_dot(float x, float y, float r, col c) { rrect(x - r, y - r, 2 * r, 2 * r, r, c); }
/* a name of a General MIDI instrument in 8 characters: the words are put together; while that is too long the first word is dropped, the rest is cut ("Acoustic Grand Piano" -> "Piano") */
static void short_inst(const char *n, char out[9]) {
    char w[8][32]; int nw = 0; const char *p = n;
    while (*p && nw < 8) {
        while (*p == ' ') p++;
        int l = 0; while (*p && *p != ' ' && l < 31) { if (*p != '(' && *p != ')') w[nw][l++] = *p; p++; }
        if (l) { w[nw][l] = 0; nw++; }
    }
    int f = 0; while (f < nw - 1) { int tot = 0; for (int i = f; i < nw; i++) tot += (int)strlen(w[i]); if (tot <= 8) break; f++; }
    out[0] = 0; for (int i = f; i < nw; i++) { if (strlen(out) + strlen(w[i]) > 8) { strncat(out, w[i], 8 - strlen(out)); break; } strcat(out, w[i]); }
}
static void module_bars_update(void) {
#if NG_MIDI
    const int kind = chip_kind();
    if (!g_song || !song_is_midi(g_song) || (kind != 6 && kind != 9 && kind != 10)) return;
    const int mi = kind - 1, k88 = kind == 9, kn = kind == 10; c3_setup(mi);
    C3Gl *g = &c3gl[mi]; const C3Model *m = &C3M[mi];
    /* the bar of a part follows the level of the sound it makes (the peak of its dry signal, dB), like the display of the real module: rows = 15.0 + 0.52 * dB of the 15 rows above the bottom row
     * (first fit 13.0: the measured heights were too low, raised after a check by eye), fitted on two videos of an SC-155 (Doom 2 songs: Barrels 'o' Fun and ENTRYWAY, 12 parts, residual 1.5 rows).
     * Like the real display: 16 rows, the bottom one always lit, and a single peak segment above the bar that stays for 0.7 s and then falls about 2 rows a second (measured on the same videos). */
    static float pk[16], hold[16]; static int bar_shown[16], mark_shown[16], have;
    float dt = (float)g_dt; if (dt > 0.1f) dt = 0.1f;
    int bar[16], mark[16]; static float lvl[16], sv[5]; static int sel, prev[12], have_sv;
    SongMidiChan sc[16];
    for (int c = 0; c < 16; c++) {
        SongMidiChan mc; song_midi_chan(g_song, c, &mc); sc[c] = mc;
        float rf = mc.out > 1e-4f ? 15.0f + 0.52f * 20.0f * log10f(mc.out) : 0.0f; rf = rf < 0 ? 0 : rf > 15 ? 15 : rf;
        if (rf >= pk[c]) { pk[c] = rf; hold[c] = 0.7f; } else if (hold[c] > 0) hold[c] -= dt; else pk[c] -= 2.0f * dt;
        if (pk[c] < rf) pk[c] = rf;
        lvl[c] = rf; bar[c] = (int)(rf + 0.5f); int mk = (int)(pk[c] + 0.5f); mark[c] = mk > bar[c] ? mk : 0;
    }
    int st[12] = {0};
    if (kn) {   /* the part the display of the MU80 shows: the one that is the loudest now (the shown one stays until another is clearly louder) */
        static float dwell; dwell += dt; int best = sel; if (dwell > 1.0f) for (int c = 0; c < 16; c++) if (sc[c].used && lvl[c] > lvl[best] + 3.0f) best = c;
        if (best != sel) dwell = 0;
        if (!sc[sel].used) for (int c = 0; c < 16; c++) if (sc[c].used) { best = c; break; }
        sel = best; const SongMidiChan *q = &sc[sel];
        const float tg[5] = { (float)q->volume, (float)q->expr, (float)q->pan, (float)q->reverb, (float)q->chorus };      /* volume, expression, pan and the sends glide to their values (about 0.15 s) instead of jumping */
        const float ak = 1.0f - expf(-dt / 0.15f);
        for (int i = 0; i < 5; i++) sv[i] = !have_sv ? tg[i] : sv[i] + (tg[i] - sv[i]) * ak;
        have_sv = 1;
        st[0] = sel; st[1] = q->program; st[2] = q->bank; st[3] = q->drum; st[4] = (int)(sv[0] + 0.5f); st[5] = (int)(sv[1] + 0.5f); st[6] = (int)(sv[2] + 0.5f); st[7] = (int)(sv[3] + 0.5f); st[8] = (int)(sv[4] + 0.5f); st[9] = q->used;
    }
    if (g->lcd && have && !memcmp(bar_shown, bar, sizeof bar) && !memcmp(mark_shown, mark, sizeof mark) && !memcmp(st, prev, sizeof st)) return;
    if (!g->lcd) g->lcd = gfx_tex_create(m->tw, m->th, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET);
    if (!g->lcd || !gfx_target_begin(g->lcd, 0, 0, 0, 1)) return;
    gfx_set_params((float)m->tw, (float)m->th, 1.0f); gfx_set_texture(fonttex);
    set_additive(0);
    tex_quad(g->tex, 0, 0, (float)m->tw, (float)m->th, C(1, 1, 1, 1));                              /* the baked front */
    const float kx = (float)m->tw / (kn ? 2040.0f : k88 ? 1860.0f : 1744.0f), ky = (float)m->th / (kn ? 800.0f : k88 ? 540.0f : 352.0f);                              /* the bar graph of tools/make_module_panel.py (1744 x 352): x 668 .. 1030, its bottom row at 252 */
    const float bx0 = kn ? 531.0f : 668.0f, bx1 = kn ? 931.0f : k88 ? 1100.0f : 1030.0f, cw = (bx1 - bx0) / 16.0f, pitch = kn ? 10.0f : k88 ? 8.4f : 7.8f, ybot = kn ? 206.0f : k88 ? 280.0f : 252.0f, rowh = kn ? 7.0f : k88 ? 6.0f : 5.4f;      /* (tools/make_sc88_panel.py: 1860 x 540, tools/make_mu80_panel.py: 2040 x 800) */
    const int rows = kn ? 12 : 16;
    const col on = kn ? C(20 / 255.0f, 54 / 255.0f, 12 / 255.0f, 1) : k88 ? C(66 / 255.0f, 36 / 255.0f, 4 / 255.0f, 1) : C(64 / 255.0f, 36 / 255.0f, 4 / 255.0f, 1), off = kn ? C(96 / 255.0f, 176 / 255.0f, 30 / 255.0f, 1) : k88 ? C(244 / 255.0f, 184 / 255.0f, 36 / 255.0f, 1) : C(244 / 255.0f, 186 / 255.0f, 38 / 255.0f, 1);
    if (kn) {   /* the green of the display under the 12 rows of the bars (the backlight is a little darker at the top) */
        rect_grad(bx0 * kx, 80.0f * ky, (bx1 - bx0) * kx, 127.0f * ky, C(0.92f * 116 / 255.0f, 0.92f * 206 / 255.0f, 0.92f * 34 / 255.0f, 1), C(0.995f * 116 / 255.0f, 0.995f * 206 / 255.0f, 0.995f * 34 / 255.0f, 1));
    } else {   /* the amber of the display over the 14 rows of the baked picture (the same lamp gradient), then 16 rows */
        float y0 = k88 ? 140.0f : 124.0f, y1 = k88 ? 290.0f : 257.0f, ya = k88 ? 52.0f : 70.0f, hh = k88 ? 254.0f : 210.0f, dk = k88 ? 0.08f : 0.07f, ga = k88 ? 196.0f : 201.0f, ba = k88 ? 44.0f : 48.0f;
        float k0 = 1.0f - dk * (y0 - ya) / hh, k1 = 1.0f - dk * (y1 - ya) / hh;
        rect_grad(bx0 * kx, y0 * ky, (bx1 - bx0) * kx, (y1 - y0) * ky, C(k0, ga / 255.0f * k0, ba / 255.0f * k0, 1), C(k1, ga / 255.0f * k1, ba / 255.0f * k1, 1));
    }
    for (int c = 0; c < 16; c++) for (int k = 0; k < rows; k++) {
        float x = bx0 + c * cw, yy = ybot - k * pitch;
        const int b = kn ? (bar[c] * 11 + 7) / 15 : bar[c], mk = kn ? (mark[c] * 11 + 7) / 15 : mark[c];
        int lit = k == 0 || k <= b || k == mk;
        rect((x + 2) * kx, (yy - rowh) * ky, (cw - 6) * kx, rowh * ky + 0.5f, lit ? on : off);
    }
    if (kn) {   /* the live texts and symbols of the display (tools/make_mu80_panel.py leaves them out) */
        const SongMidiChan *q = &sc[sel]; const col ink = on;
        char nm[9], b[32]; short_inst(midi_gm_name(q->program, q->drum), nm);
        if (q->used) {
            lcd_dots(952.0f * kx, 88.0f * ky, 8.0f * kx, nm, ink);
            snprintf(b, sizeof b, "%03d>%03d", q->bank & 127, q->program + 1); lcd_dots(952.0f * kx, 172.0f * ky, 6.2f * kx, b, ink);
            snprintf(b, sizeof b, "%02d", sel + 1); lcd_dots(536.0f * kx, 258.0f * ky, 5.4f * kx, b, ink);
            snprintf(b, sizeof b, "A%02d", sel + 1); lcd_dots(632.0f * kx, 258.0f * ky, 5.4f * kx, b, ink);
            for (int v = 0; v < 2; v++) for (int i = 0; i < 5; i++) {      /* the level bars of volume and expression */
                float val = v ? sv[1] : sv[0]; col cc = i < (int)(val * 5 / 127 + 0.5f) ? ink : off;
                rect((900 + v * 60 + i * 9) * kx, (266 + (4 - i) * 3) * ky, 5 * kx, (46 - (4 - i) * 3) * ky, cc);
            }
            const float pcx = 1059.0f, pcy = 289.0f, pa = (sv[2] - 64) / 64.0f * 2.35f;      /* the pan knob: a ring and a pointer (up = centre, 135 degrees to each side) */
            for (int i = 0; i < 28; i++) { float a = i * 6.2832f / 28; lcd_dot((pcx + 22 * cosf(a)) * kx, (pcy + 22 * sinf(a)) * ky, 2.4f * kx, ink); }
            for (int i = 0; i <= 5; i++) lcd_dot((pcx + sinf(pa) * i * 3.4f) * kx, (pcy - cosf(pa) * i * 3.4f) * ky, 2.6f * kx, ink);
            const float fv[3] = { sv[3], sv[4], 0 };
            for (int f = 0; f < 3; f++) for (int j = 0; j < 3; j++) {         /* the send fans: REV, CHO, VAR (no data for the variation) */
                const int lit = j < (int)(fv[f] * 3 / 127 + 0.9f); const float x0 = 1100.0f + f * 46.0f, cy = 276.0f + (2 - j) * 8.0f + 16.0f;
                for (int i = 0; i < 12; i++) { float a = (215.0f + i * 110.0f / 11.0f) * 0.017453f; lcd_dot((x0 + 19 + 19 * cosf(a)) * kx, (cy + 16 * sinf(a)) * ky, 2.1f * kx, lit ? ink : off); }
            }
        }
    }
    flush();
    gfx_target_end(g->lcd);
    memcpy(prev, st, sizeof st);
    memcpy(bar_shown, bar, sizeof bar); memcpy(mark_shown, mark, sizeof mark); have = 1;
#endif
}
/* a title that says nothing ("untitled", "Untitled 2", "no title", "unnamed", "new song"): it is not shown, the label of the list (a favorite's own name, else the file name) is */
static const char *real_title(const char *t) {
    if (!t) return "";
    while (*t == ' ') t++;
    static const char *const bad[] = { "untitled", "no title", "notitle", "unnamed", "noname", "new song", "new file", "nameless", NULL };
    for (int i = 0; bad[i]; i++) if (!strncasecmp(t, bad[i], strlen(bad[i]))) { const char *r = t + strlen(bad[i]); while (*r == ' ' || (*r >= '0' && *r <= '9') || *r == '_' || *r == '-') r++; if (!*r) return ""; }
    return t;
}
static const char *cur_name(const char *none) {          /* the name of the playing list entry: a favorite's own name, else the label (the file name) */
    if (cur < 0 || cur >= npl) return none;
    int k = fav_find_entry(cur);
    return k >= 0 && g_fav[k].title[0] ? g_fav[k].title : pl[cur].label;
}
static void module_lcd_update(void) {
#if NG_MIDI
    if (!g_song || !song_is_midi(g_song) || chip_kind() != 7) return;
    const int mi = 6; c3_setup(mi);
    C3Gl *g = &c3gl[mi]; const C3Model *m = &C3M[mi];
    char t[160]; const char *tt = real_title(song_midi_lcd(g_song)); if (!tt[0]) tt = real_title(song_title(g_song));              /* the text the file sends to the display of the device, else the title */
    snprintf(t, sizeof t, "%s", tt[0] ? tt : cur_name("MT-32"));
    enum { cols = 20 }; int n = (int)strlen(t);
    char vis[cols + 1];                                                                               /* what the 20 cells show: the title, centred; a longer one is replaced by "ngPlayer is cool" */
    if (n > cols) { snprintf(t, sizeof t, "ngPlayer is cool"); n = (int)strlen(t); }                  /* a title that does not fit into the 20 cells: this text instead of the marquee */
    memset(vis, ' ', cols); memcpy(vis + (cols - n) / 2, t, (size_t)n);
    vis[cols] = 0;
    static char shown[cols + 1]; static int shown_led = -1;
    const int led = midi_activity();                                                                  /* the MIDI lamp blinks with the messages that go to the hardware */
    if (g->lcd && !strcmp(shown, vis) && led == shown_led) return;
    if (!g->lcd) g->lcd = gfx_tex_create(m->tw, m->th, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET);
    if (!g->lcd || !gfx_target_begin(g->lcd, 0, 0, 0, 1)) return;
    gfx_set_params((float)m->tw, (float)m->th, 1.0f); gfx_set_texture(fonttex);
    set_additive(0);
    tex_quad(g->tex, 0, 0, (float)m->tw, (float)m->th, C(1, 1, 1, 1));                              /* the baked panel (the card model flips the picture, a render target is stored the other way up) */
    const float lx = MT_LCD_X0 * (float)m->tw, ly = MT_LCD_Y0 * (float)m->th, lw = (MT_LCD_X1 - MT_LCD_X0) * (float)m->tw, lh = (MT_LCD_Y1 - MT_LCD_Y0) * (float)m->th;
    /* the backlit LCD of the device (colours from photos of it): a bright green window; the 20 cells of 5 x 7 dots (+ 2 rows for the descenders and the cursor row below) use the inner
     * 70 % of the height, a green frame stays all round; the dots that are off stay visible as a darker grid */
    const col winc = C(0.47f, 0.70f, 0.03f, 1), offc = C(0.36f, 0.56f, 0.03f, 1), onc = C(0.93f, 1.0f, 0.15f, 1);
    rrect(lx, ly, lw, lh, 4.0f, winc);
    const float iw = lw * 0.94f, ih = lh * 0.70f, ix = lx + (lw - iw) / 2, iy = ly + (lh - ih) / 2, cw = iw / cols, px = cw / 6.0f, py = ih / 10.0f, dw = px * 0.88f, dh = py * 0.88f;
    for (int i = 0; i < cols; i++) {
        int ci = (unsigned char)vis[i]; if (ci < 32 || ci > 126) ci = '?';
        const unsigned char *g = lcd_font[ci - 32];
        for (int r = 0; r < 9; r++) for (int c = 0; c < 5; c++) {
            const int on = (g[r] >> (4 - c)) & 1;
            rect(ix + i * cw + (c + 0.5f) * px + (px - dw) / 2, iy + r * py + (py - dh) / 2, dw, dh, on ? onc : offc);
        }
        for (int c = 0; c < 5; c++) rect(ix + i * cw + (c + 0.5f) * px + (px - dw) / 2, iy + 9 * py + (py - dh) / 2, dw, dh, offc);       /* the cursor row (nothing lit) */
    }
    {   /* the lamp (its place in tools/make_module_panel_mt.py): dark when idle (it is on the baked picture), lit green with a glow while a message goes out */
        const float cx = 0.4525f * (float)m->tw, cy = 0.4788f * (float)m->th, r = 0.0212f * (float)m->th;
        if (led) { rrect(cx - r * 2.2f, cy - r * 2.2f, r * 4.4f, r * 4.4f, r * 2.2f, C(0.35f, 1.0f, 0.25f, 0.22f)); rrect(cx - r * 1.2f, cy - r * 1.2f, r * 2.4f, r * 2.4f, r * 1.2f, C(0.55f, 1.0f, 0.40f, 1)); }
    }
    flush();
    gfx_target_end(g->lcd);
    shown_led = led;
    snprintf(shown, sizeof shown, "%s", vis);
#endif
}
static float chips_width_k(int k, float h) {
    if (k == 0) return 5.0f * h * 0.5f;                            /* Paula: a flat strip (5:1), at half height */
    return 1.12f * h * c3_box_aspect(k - 1);                       /* the rotating 3D sound card */
}
static float chips_width(float h) {                       /* Breite des Chipbereichs (0 = keiner) */
    if (!g_song) return 0;
    return chips_width_k(chip_kind(), h);
}
static struct { gfx_tex *tex; float x, y, w, h, b, ox, oy; } c3_top;      /* ox / oy: the page / card offset (g_ox, g_oy) at the time it was put aside: the flush runs when they are 0 again */
static int chip_swing;                                  /* set while the Info page draws its card: the swinging picture instead of the turning one */
static void draw_chip_k(int k, float x, float y, float h, float beat) {
    float cw = chips_width_k(k, h), sc = 1.0f + 0.07f * beat;
    float gx = x + cw / 2, gy = y + h / 2;
    if (beat > 0.01f) {                                   /* Glow hinter dem Chip */
        set_additive(1);
        blob(gx, gy, (k == 0 ? cw * 0.30f : h * 0.55f) * (1.0f + 0.4f * beat), alpha(BEATC, 0.55f * beat));
        set_additive(0);
    }
    if (k > 0) c3_px[chip_swing ? 1 : 0] = cw * sc * view_scale * (chip_swing ? 1.0f : C3_OVER);           /* how large the card is shown, in pixels (the off-screen picture is made to fit) */
    float hh = h * sc;                                    /* leicht wachsen, um die Mitte */
    float xx = x - (cw * sc - cw) / 2, yy = y - (hh - h) / 2;
    if (k == 0) chip_dip(xx, yy + hh * 0.25f, hh * 0.5f, beat);            /* the chip is half as high as the slot: centred in it */
    else {
        float b = 1.0f + 0.30f * beat, qx = xx, qy = yy + hh * 0.57f - hh * 0.56f, qw = cw * sc, qh = hh * 1.12f;
        if (xr_active()) {                                /* VR: the card is a real 3D model in front of the panel (xr.c): the same meshes, drawn per eye */
            C3Gl *g = &c3gl[k - 1]; const C3Model *cm = &C3M[k - 1];
            if (g->ready) xr_card(chip_swing ? 1 : 0, g->mesh[0], g->mesh[1], g->lcd ? g->lcd : g->tex, g->mesh[2], g->btex, qx + qw / 2, qy + qh / 2, qw,
                                  chip_swing ? C3_SWING_AMP * sinf(c3_swing_t * 1.1f) : c3_ang, cm->tilt > 0 ? cm->tilt : 0.17f, cm->fit > 0 ? cm->fit : 0.95f);
        }
        else if (chip_swing) tex_quad(c3_texture_swing(k - 1), qx, qy, qw, qh * c3_info_stretch(k - 1), C(b, b, b, 1));
        else {                                            /* the header card: a larger picture around the same card, drawn later on top of everything (chip_top_flush) */
            c3_top.tex = c3_texture(k - 1); c3_top.b = b; c3_top.ox = GFX_OX; c3_top.oy = GFX_OY;
            c3_top.x = qx - qw * (C3_OVER - 1) / 2; c3_top.y = qy - qh * (C3_OVER - 1) / 2; c3_top.w = qw * C3_OVER; c3_top.h = qh * C3_OVER;
        }
    }
}
static void chip_top_flush(void) {                       /* the turning card of the header, the topmost layer of the frame */
    if (!c3_top.tex) return;
    flush();
    tex_quad(c3_top.tex, c3_top.x + c3_top.ox - GFX_OX, c3_top.y + c3_top.oy - GFX_OY, c3_top.w, c3_top.h, C(c3_top.b, c3_top.b, c3_top.b, 1));
    flush();
    c3_top.tex = NULL;
}
static void draw_chips(float x, float y, float h) {
    if (!g_song) return;
    draw_chip_k(chip_kind(), x, y, h, g_paused ? 0.0f : g_beat);
}
/* XTC-style water ripples behind the logo: one source per channel, amplitude follows the channel level */
static void logo_waves(float x, float y, float w, float h) {
    static float wt;
    wt += (float)g_dt;
    float src[16 * 4];
    int n = g_song ? song_channels(g_song) : 8;
    if (n > 16) n = 16;
    if (n < 1) n = 1;
    for (int i = 0; i < 16; i++) {
        float *p = src + 4 * i;
        p[0] = p[1] = p[2] = p[3] = 0;
        if (i >= n) continue;
        float lv;
        if (g_song) lv = g_paused ? 0.0f : ch_lvl[i];
        else lv = 0.35f + 0.35f * sinf(wt * 1.1f + i * 1.7f);          /* idle: gentle pulsing */
        if (lv < 0) lv = 0;
        p[0] = (n > 1 ? (i - (n - 1) * 0.5f) * (w - 40) / 15.0f : 0.0f);
        p[1] = h * 0.14f;
        p[2] = powf(lv, 0.7f);
        p[3] = i * 1.3f;
    }
    ripples(x + 1, y + 1, w - 2, h - 2, 13, wt, src);
}
static int lg_inside(float px, float py, float x, float y, float w, float h, float r) {
    float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
    float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
    if (px < x || px > x + w || py < y || py > y + h) return 0;
    float dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy <= r * r;
}
static SDL_Surface *make_icon(int n) {
    SDL_Surface *su = SDL_CreateRGBSurfaceWithFormat(0, n, n, 32, SDL_PIXELFORMAT_RGBA32);
    if (!su) return NULL;
    Uint8 *px = su->pixels;
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
        float fx = (i + 0.5f) * 160.0f / n, fy = (j + 0.5f) * 160.0f / n;
        Uint8 *p = px + j * su->pitch + i * 4; p[0] = p[1] = p[2] = p[3] = 0;
        if (!lg_inside(fx, fy, 0, 0, 160, 160, 36)) continue;
        p[0] = 14; p[1] = 22; p[2] = 38; p[3] = 255;
        for (int b = 0; b < 6; b++)
            if (lg_inside(fx, fy, LG_BAR[b][0], LG_BAR[b][1], 14, LG_BAR[b][2], 5)) {
                if (b & 1) { p[0] = 244; p[1] = 114; p[2] = 182; } else { p[0] = 34; p[1] = 211; p[2] = 238; }
            }
    }
    return su;
}

static void next_prev(int d) {      /* stays inside the group (local files / Mod Archive) of the current song */
    if (npl <= 0) return;
    int grp = cur >= 0 ? pl[cur].ma_id > 0 : g_pltab, i = cur < 0 ? -1 : cur;
    for (int n = 0; n < npl; n++) {
        i += d;
        if (i < 0) i = npl - 1;
        if (i >= npl) i = 0;
        if ((pl[i].ma_id > 0) == grp) { play_index(i); return; }
    }
}

/* playlist tabs: indices of the entries of the active tab */
static int pl_count_tab(int tab) { if (tab == 2) return g_nfav; int n = 0; for (int i = 0; i < npl; i++) if ((pl[i].ma_id > 0) == (tab == 1)) n++; return n; }
/* Remove an entry from the list (the file itself stays untouched). The playing song moves on to the next one of its group, or stops. */
static void pl_remove(int i) {
    if (i < 0 || i >= npl) return;
    sw_idx = -1; sw_off = sw_tgt = 0;
    if (i == cur) { if (pl_count_tab(pl[i].ma_id > 0) > 1) next_prev(1); else { unload(); cur = -1; } }
#if NG_TOUCHOS
    if (pl[i].ma_id > 0 && pl[i].path && strstr(pl[i].path, "/modarchive/")) unlink(pl[i].path);      /* a kept download goes with its entry */
#endif
    free(pl[i].path); free(pl[i].key);
    memmove(pl + i, pl + i + 1, sizeof(entry) * (size_t)(npl - i - 1));
    npl--;
    if (cur > i) cur--;
    ctx_idx = -1; ctx_favk = -1;
#ifdef __EMSCRIPTEN__
    ma_sync_web(1);
#endif
}
static int g_favfilt;                                   /* FAV tab: show only the favorites of this file format (FMT_*), 0 = all (a click on the badge of a row sets it, the chip on top takes it away) */
static int fav_vis[FAV_MAX], fav_nvis;                  /* the favorites that are shown: indexes into g_fav */
static int fav_fmt(const fav_t *fv);
static void fav_build_vis(void) {
    fav_nvis = 0;
    if (g_favfilt) {                                    /* (the formats are looked up only with a filter on, and a few times a second) */
        static Uint32 t_last; static int n_last = -1, f_last = -1; static int vis_c[FAV_MAX], nvc;
        Uint32 now = SDL_GetTicks();
        if (n_last != g_nfav || f_last != g_favfilt || now - t_last > 400) {
            nvc = 0; for (int k = 0; k < g_nfav; k++) if (fav_fmt(&g_fav[k]) == g_favfilt) vis_c[nvc++] = k;
            n_last = g_nfav; f_last = g_favfilt; t_last = now;
        }
        if (nvc == 0) g_favfilt = 0;                    /* nothing of this format is left: the filter goes */
        else { for (int i = 0; i < nvc && vis_c[i] < g_nfav; i++) fav_vis[fav_nvis++] = vis_c[i]; return; }
    }
    for (int k = 0; k < g_nfav; k++) fav_vis[fav_nvis++] = k;
}
static int fav_pos(int k) { for (int i = 0; i < fav_nvis; i++) if (fav_vis[i] == k) return i; return -1; }      /* the place of a favorite among the shown ones */
static void pl_build_vis(void) {
    pl_vis = (int *)realloc(pl_vis, sizeof(int) * (size_t)(npl > 0 ? npl : 1));
    nvis = 0; cvis = -1;
    if (g_pltab == 2) { if (g_nfav > npl) pl_vis = (int *)realloc(pl_vis, sizeof(int) * (size_t)g_nfav); for (int k = 0; k < g_nfav; k++) pl_vis[k] = 0; fav_build_vis(); nvis = fav_nvis; return; }      /* the FAV tab: the rows are the favorites (fav_rows), not entries of the list */
    for (int i = 0; i < npl; i++) if ((pl[i].ma_id > 0) == (g_pltab == 1)) { if (i == cur) cvis = nvis; pl_vis[nvis++] = i; }
}
/* FILES | MOD ARCHIVE tabs; tap_mode: use the tap flag instead of clicked() (touch overlay) */
static void pl_tabs(float x, float y, float w, int tap_mode, int tap) {
    const char *nm[3] = { "FILES", "ARCHIVE", "FAV" };
    int ntab = 3;                                          /* FILES | ARCHIVE (Mod Archive) | FAV */
    float bw = (w - 36 - 8 * (ntab - 1)) / (float)ntab;
    for (int t = 0; t < ntab; t++) {
        float bx = x + 18 + t * (bw + 8), by = y;
        char lb[48]; snprintf(lb, sizeof lb, "%s  %d", nm[t], pl_count_tab(t));
        int on = g_pltab == t, hv = hit(bx, by, bw, 24);
        rrect(bx, by, bw, 24, 7, on ? alpha(VC[2], 0.25f) : alpha(FAINT, hv ? 0.30f : 0.16f));
        text(bx + (bw - text_width(lb, 11)) / 2, by + 6, 11, on ? VC[2] : alpha(DIM, 0.9f), lb);
        int hitnow = tap_mode ? (tap && mx >= bx && mx < bx + bw && my >= by && my < by + 24) : clicked(bx, by, bw, 24);
        if (hitnow) { g_pltab = t; list_scroll = 0; list_follow = 1; if (!tap_mode) click = 0; }
    }
}

/* a favorite plays: a module that is in the list plays at once, else it is fetched from the Mod Archive (the web player through the page) */
static void fav_play(int id) {
    for (int i = 0; i < npl; i++) if (pl[i].ma_id == id) { play_index(i); return; }
    if (ma_busy()) { snprintf(toast_txt, sizeof toast_txt, "Still loading ..."); toast_t = 1.5f; return; }
    snprintf(toast_txt, sizeof toast_txt, "Loading the favorite ..."); toast_t = 2.0f; ma_start_id(id);
}
/* a favorite plays: a Mod Archive module as above, a file from its path (it joins the list; a file that is gone is taken out of the favorites) */
static void fav_apply_dev(int k);
static void fav_play_k(int k) {
    if (k < 0 || k >= g_nfav) return;
    if (g_fav[k].id > 0) { fav_play(g_fav[k].id); return; }
#ifndef __EMSCRIPTEN__
    if (access(g_fav[k].path, R_OK)) { snprintf(toast_txt, sizeof toast_txt, "File is gone: favorite removed"); toast_t = 2.5f; memmove(g_fav + k, g_fav + k + 1, sizeof(fav_t) * (size_t)(g_nfav - k - 1)); g_nfav--; fav_save(); return; }
    fav_apply_dev(k);                                                  /* a MIDI favorite with its own output: the output is switched before the song starts */
    for (int i = 0; i < npl; i++) if (pl[i].path && !strcmp(pl[i].path, g_fav[k].path)) { play_index(i); return; }
    add_path(g_fav[k].path, 0);
    for (int i = 0; i < npl; i++) if (pl[i].path && !strcmp(pl[i].path, g_fav[k].path)) { play_index(i); return; }
#endif
}
/* the FAV tab is the active list: next / previous and the end of a song step through the favorites (one that is not in the list yet is fetched from the Mod Archive).
 * 0 = not in the favorites mode (the caller does what it did before) */
static int fav_step(int d) {
    if (g_pltab != 2 || g_nfav <= 0 || cur < 0 || cur >= npl) return 0;
    int k = fav_find_entry(cur); if (k < 0) return 0;
    fav_build_vis(); int n = fav_nvis, p = fav_pos(k); if (n <= 0) return 0;         /* only the shown favorites (the file format filter) */
    fav_play_k(fav_vis[p < 0 ? (d > 0 ? 0 : n - 1) : ((p + d) % n + n) % n]);
    return 1;
}
/* the rows of the FAV tab: title, #id and an x that removes the favorite (always on touch, on hover with a pointer); a click / tap plays it. use_tap: the tap flag (touch) instead of clicked() */
/* the format of a favorite (for the badge): a file by its name, a Mod Archive module by its entry in the list or its cached file; remembered (no file reads per frame) */
static int fav_fmt(const fav_t *fv) {
    static struct { int id; char path[512]; int f; } c[2 * FAV_MAX]; static int nc;
    for (int i = 0; i < nc; i++) if (c[i].id == fv->id && (fv->id > 0 || !strcmp(c[i].path, fv->path))) {
        if (c[i].f == FMT_NONE && fv->id > 0) for (int j = 0; j < npl; j++) if (pl[j].ma_id == fv->id) { c[i].f = entry_fmt(&pl[j]); break; }      /* downloaded since */
        return c[i].f;
    }
    int f = FMT_NONE;
    if (fv->id <= 0) { const char *b = strrchr(fv->path, '/'); f = fmt_from_name(b ? b + 1 : fv->path); }
    else {
        for (int j = 0; j < npl; j++) if (pl[j].ma_id == fv->id) { f = entry_fmt(&pl[j]); break; }
        char dir[900], fp[1100];
        if (f == FMT_NONE && !net_cache_dir(dir, sizeof dir)) { snprintf(fp, sizeof fp, "%s/modarchive/%d.mod", dir, fv->id); f = fmt_sniff(fp); }
    }
    if (nc < 2 * FAV_MAX) { c[nc].id = fv->id; snprintf(c[nc].path, sizeof c[nc].path, "%s", fv->id > 0 ? "" : fv->path); c[nc].f = f; nc++; }
    return f;
}
/* ---- touch scrolling of the lists like iOS: the rows follow the finger pixel by pixel, past the ends with a rubber band; after a swipe the list coasts on and
 * slows down, pulled past an end it springs back. A finger on a coasting list only stops it (no tap). Both lists (sidebar on the iPad, overlay on the phone). */
static float ls_vel, ls_prev_my;                  /* rows per second; the finger in the last frame */
static int ls_stopper;                            /* this touch came down on a moving list */
static Uint32 ls_wheel_t; static float ls_dim = 8, ls_mx;     /* the last wheel / trackpad event; the visible rows and the last row the list may start at (from ls_physics) */
static int ls_wheel_active(void) { return ls_wheel_t && SDL_GetTicks() - ls_wheel_t < 90; }
/* A wheel or trackpad scroll in the touch layout (iPad with a trackpad): the list follows it, with resistance past an end (rubber band); when the fingers lift, the list
 * coasts on with the speed of the last events and springs back (ls_physics). A coarse mouse wheel (long pauses between notches) just steps. d = rows. */
static void ls_wheel(float d) {
    Uint32 t = SDL_GetTicks(); float dt = ls_wheel_t ? (float)(t - ls_wheel_t) / 1000.0f : 1.0f;
    float over = list_scroll < 0 ? -list_scroll : (list_scroll > ls_mx ? list_scroll - ls_mx : 0);
    if (over > 0 && ((list_scroll < 0 && d < 0) || (list_scroll > ls_mx && d > 0))) d /= 1.0f + 8.0f * over / ls_dim;      /* pushing further out: it gets heavy */
    list_scroll += d;
    if (list_scroll < -0.5f * ls_dim) list_scroll = -0.5f * ls_dim;                    /* and never further than half the visible rows */
    if (list_scroll > ls_mx + 0.5f * ls_dim) list_scroll = ls_mx + 0.5f * ls_dim;
    ls_wheel_t = t;
    if (dt < 0.2f) { float v = d / (dt > 0.004f ? dt : 0.004f); ls_vel = ls_vel * 0.5f + v * 0.5f; if (ls_vel > 80) ls_vel = 80; if (ls_vel < -80) ls_vel = -80; }
    else ls_vel = 0;
}
static float ls_rubber(float d, float dim) { return (1.0f - 1.0f / (d * 0.55f / dim + 1.0f)) * dim; }
static void ls_press(void) { ls_stopper = fabsf(ls_vel) > 1.5f; ls_vel = 0; ls_prev_my = my; }
/* every frame: down = a finger is on the list, drag = it moves the list (raw = where the list would be without ends) */
static void ls_physics(int down, int drag, float raw, float rh, int vis_rows, int maxscroll) {
    static Uint32 last; static int last_tab = -1;
    Uint32 nowt = SDL_GetTicks(); float dts = last ? (float)(nowt - last) / 1000.0f : 0.016f; last = nowt;
    if (dts > 0.1f) dts = 0.1f;
    if (g_pltab != last_tab) { ls_vel = 0; last_tab = g_pltab; }
    float dim = vis_rows > 1 ? (float)vis_rows : 1.0f, mx2 = (float)maxscroll;
    ls_dim = dim; ls_mx = mx2;
    if (ls_wheel_active() && !down) { ls_prev_my = my; return; }               /* a trackpad scroll is going on: its events move the list */
    if (drag) {
        list_scroll = raw < 0 ? -ls_rubber(-raw, dim) : raw > mx2 ? mx2 + ls_rubber(raw - mx2, dim) : raw;
        if (dts > 0) { float v = (ls_prev_my - my) / rh / dts; ls_vel = ls_vel * 0.6f + v * 0.4f; }
    } else if (!down) {
        if (fabsf(ls_vel) > 0.05f) { list_scroll += ls_vel * dts; ls_vel *= expf(-2.2f * dts); } else ls_vel = 0;      /* coasting (iOS: about 0.998 per ms) */
        if (list_scroll < 0) { ls_vel *= expf(-18.0f * dts); if (fabsf(ls_vel) < 2.0f) { list_scroll += (0 - list_scroll) * fminf(1.0f, dts * 9.0f); if (list_scroll > -0.002f) list_scroll = 0; } }
        else if (list_scroll > mx2) { ls_vel *= expf(-18.0f * dts); if (fabsf(ls_vel) < 2.0f) { list_scroll += (mx2 - list_scroll) * fminf(1.0f, dts * 9.0f); if (list_scroll < mx2 + 0.002f) list_scroll = mx2; } }
    } else ls_vel = 0;                                                      /* the finger rests */
    ls_prev_my = my;
}
static const char *fav_dev_name(const char *dev, char *out, size_t n);
static void fav_rows(float x, float ry, float w, float rh, float sc, int vis_rows, float ybot, int use_tap, int tap) {
    if (g_nfav <= 0) { text(x + 18, ry + 6, 13, FAINT, "No favorites yet."); text(x + 18, ry + 26, 12, FAINT, "Right click or hold an entry: Add favorite (key S)"); return; }
    { static int once; if (!once) { once = 1; const char *tf = getenv("NGPLAYER_TEST_FAVFILT"); if (tf) for (int f = 1; f < FMT_COUNT; f++) if (!strcmp(tf, FMT_NAME[f])) g_favfilt = f; } }      /* (test hook: the filter from the start) */
    if (g_favfilt) {                                                            /* the filter on: the chip with the format and an x on top, a click takes the filter away */
        char fl[24]; snprintf(fl, sizeof fl, "%s  \xd7", FMT_NAME[g_favfilt]); float cw = text_width(fl, 11) + 20, cx = x + 18, cy = ry - 28;
        int hv = hit(cx, cy, cw, 22), on = use_tap ? (tap && mx >= cx && mx < cx + cw && my >= cy && my < cy + 22) : clicked(cx, cy, cw, 22);
        rrect(cx, cy, cw, 22, 7, alpha(FMT_COL[g_favfilt], hv ? 0.40f : 0.28f)); text(cx + 10, cy + 5, 11, FMT_COL[g_favfilt], fl);
        text(cx + cw + 10, cy + 5, 11, FAINT, "Filter");
        if (on) { g_favfilt = 0; list_scroll = 0; if (!use_tap) click = 0; return; }
    }
    fav_build_vis(); sc = sc > 0 ? sc : 0;
    int first = (int)floorf(sc); float yoff = (sc - (float)first) * rh;
    flush(); gfx_set_clip(x, ry - 2, w, ybot - (ry - 2));                    /* the rows scroll pixel by pixel and are cut at the edges of the list */
    for (int r = 0; r < vis_rows + 2 && first + r < fav_nvis; r++) {
        int k = fav_vis[first + r]; float yy = ry + r * rh - yoff; if (k < 0) continue; if (yy >= ybot) break;
        int isc = cur >= 0 && cur < npl && fav_find_entry(cur) == k, hv = !g_mobile && hit(x + 8, yy, w - 16, rh);
        if (isc) rrect(x + 8, yy, w - 16, rh - 2, 8, alpha(VC[0], 0.16f)); else if (hv) rrect(x + 8, yy, w - 16, rh - 2, 8, alpha(EDGE, 0.25f));
        float tx; char dn[64];
        if (g_fav[k].dev[0] && fav_dev_name(g_fav[k].dev, dn, sizeof dn)) {       /* a MIDI favorite with its own output: its name (SC88 ...) instead of the badge "MIDI" */
            fit_text(dn, 74, 10.5f); float tw = text_width(dn, 10.5f), bw2 = tw + 14 > FMT_BADGE_W ? tw + 14 : FMT_BADGE_W;      /* as wide as the name needs (SC155 ...) */
            rrect(x + 18, yy + 6, bw2, 17, 4, alpha(FMT_COL[FMT_MIDI], isc ? 0.32f : 0.20f));
            text(x + 18 + (bw2 - tw) / 2, yy + 8.5f, 10.5f, FMT_COL[FMT_MIDI], dn);
            tx = x + 18 + bw2 + 7.0f;
        } else tx = x + 18 + draw_fmt_badge_f(x + 18, yy + 6, fav_fmt(&g_fav[k]), isc);      /* the file format in its own colour, as in the other tabs */
        float chw = 0;
        char lab[128]; snprintf(lab, sizeof lab, "%s", g_fav[k].title); marquee_fit(lab, x + w - 44 - chw - tx, 14, isc ? 0 : 1, 100000 + k, isc || hv);
        text(tx, yy + 5, 14, isc ? TXT : DIM, lab);
        float xx = x + w - 38; int xhv = hit(xx, yy + 2, 26, rh - 6);
        if (hv || g_mobile) { if (xhv) rrect(xx, yy + 3, 26, rh - 8, 6, alpha(WARN, 0.22f)); text(xx + 7, yy + 5, 15, xhv ? WARN : alpha(WARN, 0.55f), "\xd7"); }
        int onx = use_tap ? (tap && mx >= xx && mx < xx + 26 && my >= yy && my < yy + rh) : clicked(xx, yy, 26, rh);
        int onrow = use_tap ? (tap && mx >= x + 8 && mx < x + w - 8 && my >= yy && my < yy + rh) : clicked(x + 8, yy, w - 16, rh);
        if (rclick && rclickx >= x + 8 && rclickx < x + w - 8 && rclicky >= yy && rclicky < yy + rh) {      /* right click / long press: the menu of the favorite (Share, Remove favorite) */
            ctx_favk = k; ctx_idx = -1; rclick = 0;
            ctx_x = (float)rclickx; ctx_y = (float)rclicky;
            if (ctx_x + CTX_W > view_w - 4) ctx_x = view_w - 4 - CTX_W;
            if (ctx_y + 4 * CTX_ROW + 2 > view_h - 4) ctx_y = view_h - 4 - (4 * CTX_ROW + 2);
            break;
        }
        float bwid = tx - (x + 18) - 7.0f;                                      /* the badge: a click filters the list by its file format */
        int onbadge = fav_fmt(&g_fav[k]) > 0 && (use_tap ? (tap && mx >= x + 18 && mx < x + 18 + bwid && my >= yy && my < yy + rh) : clicked(x + 18, yy, bwid, rh));
        if (onbadge && my >= ry - 2 && my < ybot && !g_favfilt) { g_favfilt = fav_fmt(&g_fav[k]); list_scroll = 0; if (!use_tap) click = 0; break; }
        if (my < ry - 2 || my >= ybot) onx = onrow = 0;                 /* (a row cut at the edge: only its visible part) */
        if (onx) { fav_remove_k(k); if (!use_tap) click = 0; break; }
        if (onrow) { fav_play_k(k); if (!use_tap) click = 0; }
    }
    flush(); gfx_set_clip(0, 0, 0, 0);
}


/* Spulen innerhalb des Songs: neu oeffnen und lautlos bis zur Ziel-Order vorrechnen (Kern bleibt unberuehrt). */
static void seek_order(int target) {
    if (cur < 0 || !g_song) return;
    if (target < 0) target = 0;
    if (target >= song_norders(g_song)) { next_prev(1); return; }
    if (song_is_midi(g_song)) {                                      /* MIDI: no re-opening, the player jumps (replaying program / controllers up to there) */
        double sec = 0;
        if (g_dev) SDL_LockAudioDevice(g_dev);
        if (song_midi_seek_order(g_song, target, &sec)) { g_frames = (unsigned long long)(sec * g_rate); g_resync = 1; g_lastord = g_lastrow = -1; ov_reset = 1; view_reset = 1; }
        if (g_dev) SDL_UnlockAudioDevice(g_dev);
        return;
    }
    char err[128] = "";
    Song *s = song_open_sub(pl[cur].path, g_rate, g_open_sub, err, sizeof err);
    if (!s) return;
    static int16_t tmp[128 * 2];
    long long cap = (long long)g_rate * 3600; unsigned long long adv = 0;
    song_set_fast(s, 1);
    for (SongPos p; ; ) {
        song_pos(s, &p);
        if (p.order >= target) break;
        int got = song_render(s, tmp, 128);
        cap -= 128; adv += (unsigned)got;
        if (!got || cap < 0) { song_close(s); return; }   /* Songende/Schleife: Abbruch, alter Song laeuft weiter */
    }
    song_set_fast(s, 0);
    memset(g_scope, 0, sizeof g_scope);
    song_scope_enable(s, g_scope, SCOPE_LEN);
    if (g_dev) SDL_LockAudioDevice(g_dev);
    Song *old = g_song;
    g_song = s;
    g_rendered = 0; g_lastord = g_lastrow = -1; g_resync = 1;
    g_frames = adv;                                   /* elapsed time = what was skipped over */
    g_ended = 0; g_paused = 0;
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    song_close(old);
    ov_reset = 1; view_reset = 1; pat_ch0 = pat_ch0;
}
/* MIDI output: the SoundFont or real MIDI hardware (ALSA, Linux); NGPLAYER_MIDI_OUT = a part of the device name or client:port, else the first hardware port */
static void midi_toggle_output(void) {
    if (!NG_HWMIDI) { snprintf(toast_txt, sizeof toast_txt, "MIDI hardware output: not available here"); toast_t = 2.0f; return; }
    int want_on = !midi_hardware_on(), on;
    if (g_dev) SDL_LockAudioDevice(g_dev);
    on = midi_set_hardware(want_on, midi_dev());
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    g_midi_hw = on;
    g_hw_user_off = !want_on;
    if (want_on && !on) snprintf(toast_txt, sizeof toast_txt, "No MIDI hardware found");
    else snprintf(toast_txt, sizeof toast_txt, "MIDI output: %s", midi_output_name());
    toast_t = 2.5f;
}
/* ---- the Setup window (key M): the MIDI output - the SoundFont (software) or one of the MIDI ports of the system (hardware interface, other synth), chosen with a click ---- */
#ifndef __EMSCRIPTEN__
static void settings_save(void);
#endif
#define MS_MAX 16
static int ms_changed;                            /* the MIDI output was chosen in the Setup window: ngplayer.conf is brought up to date when settings are saved */
static int ms_open, ms_n, ms_sel;                 /* ms_sel: the line the keyboard stands on (0 = SoundFont, i = port i - 1) */
static MidiOutPort ms_port[MS_MAX];
static Uint32 ms_t;
/* own names for the ports (F2 in the Setup window): midi_labels.txt next to settings.ini, "key<TAB>name" per line. The key (MidiOutPort.key) stays the same when the interface is plugged in again. */
#define ML_MAX 32
static struct { char key[96]; char name[48]; } ml_tab[ML_MAX]; static int ml_n, ml_loaded;
static int ms_edit = -1; static char ms_buf[48];            /* the line that is being renamed (a port index) and the text so far */
#ifndef __EMSCRIPTEN__
static int settings_path(char *out, size_t n, int mkdir_p);
#endif
static int ml_path(char *out, size_t n) {
#ifndef __EMSCRIPTEN__
    char p[1000]; if (!settings_path(p, sizeof p, 1)) return 0;
    char *sl = strrchr(p, '/'); if (!sl) return 0; *sl = 0; snprintf(out, n, "%s/midi_labels.txt", p); return 1;
#else
    (void)out; (void)n; return 0;
#endif
}
static void ml_load(void) {
    if (ml_loaded) return; ml_loaded = 1; ml_n = 0;
    char path[1100]; FILE *f; if (!ml_path(path, sizeof path) || !(f = fopen(path, "r"))) return;
    char line[200];
    while (ml_n < ML_MAX && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0; char *t = strchr(line, '\t'); if (!t || t == line || !t[1]) continue;
        *t = 0; snprintf(ml_tab[ml_n].key, sizeof ml_tab[ml_n].key, "%s", line); snprintf(ml_tab[ml_n].name, sizeof ml_tab[ml_n].name, "%s", t + 1); ml_n++;
    }
    fclose(f);
}
static const char *ml_get(const char *key) { ml_load(); for (int i = 0; i < ml_n; i++) if (!strcmp(ml_tab[i].key, key)) return ml_tab[i].name; return NULL; }
static void ml_set(const char *key, const char *name) {          /* an empty name removes the label */
    ml_load(); int at = -1; for (int i = 0; i < ml_n; i++) if (!strcmp(ml_tab[i].key, key)) at = i;
    if (!name[0]) { if (at >= 0) { ml_tab[at] = ml_tab[--ml_n]; } }
    else { if (at < 0 && ml_n < ML_MAX) at = ml_n++; if (at >= 0) { snprintf(ml_tab[at].key, sizeof ml_tab[at].key, "%s", key); snprintf(ml_tab[at].name, sizeof ml_tab[at].name, "%s", name); } }
    char path[1100]; FILE *f; if (!ml_path(path, sizeof path) || !(f = fopen(path, "w"))) return;
    for (int i = 0; i < ml_n; i++) fprintf(f, "%s\t%s\n", ml_tab[i].key, ml_tab[i].name);
    fclose(f);
}
static void ms_edit_begin(int port) { if (port < 0 || port >= ms_n) return; ms_edit = port; const char *c = ml_get(ms_port[port].key); snprintf(ms_buf, sizeof ms_buf, "%s", c ? c : ""); SDL_StartTextInput(); }
static int ms_ctx = -1; static float ms_ctx_x, ms_ctx_y;        /* the right-click menu ("Rename") of a port line */
static void ms_edit_end(int save) {
    if (ms_edit >= 0 && ms_edit < ms_n && save) { char t[48]; snprintf(t, sizeof t, "%s", ms_buf); int a = 0; while (t[a] == ' ') a++; int b = (int)strlen(t); while (b > a && t[b - 1] == ' ') b--; t[b] = 0; ml_set(ms_port[ms_edit].key, t + a); }
    ms_edit = -1; SDL_StopTextInput();
}
static void ms_edit_text(const char *t) { size_t l = strlen(ms_buf); if (ms_edit < 0 || !t) return; while (*t && l + 1 < sizeof ms_buf) { if ((unsigned char)*t >= 32 && *t != 127 && !(l && (*t & 0xC0) == 0x80 && 0)) ms_buf[l++] = *t; t++; } ms_buf[l] = 0; }
#ifdef _WIN32
/* Windows: the first call into the MIDI drivers can take seconds (winmm loads every installed MIDI driver, Windows MIDI Services starts), so the ports are listed in a thread:
 * the Setup window opens at once and shows "searching" until the list is there. The list is also started at program start, so it is usually ready by then. */
static MidiOutPort ms_tmp[MS_MAX]; static SDL_atomic_t ms_busy_a, ms_done_a; static volatile int ms_tmp_n; static int ms_first;
#define ms_busy SDL_AtomicGet(&ms_busy_a)
static int ms_thread(void *a) { (void)a; ms_tmp_n = midi_output_ports(ms_tmp, MS_MAX); SDL_MemoryBarrierRelease(); SDL_AtomicSet(&ms_done_a, 1); SDL_AtomicSet(&ms_busy_a, 0); return 0; }
static void ms_refresh(void) {
    ms_t = SDL_GetTicks();
    if (!NG_HWMIDI) { ms_n = 0; return; }
    if (SDL_AtomicCAS(&ms_busy_a, 0, 1)) { SDL_Thread *th = SDL_CreateThread(ms_thread, "midiports", NULL); if (th) SDL_DetachThread(th); else SDL_AtomicSet(&ms_busy_a, 0); }
}
static void ms_poll(void) {                                                         /* takes over a finished list */
    if (!SDL_AtomicGet(&ms_done_a)) return;
    SDL_AtomicSet(&ms_done_a, 0); SDL_MemoryBarrierAcquire();
    int old = ms_n; memcpy(ms_port, ms_tmp, sizeof ms_port); ms_n = ms_tmp_n;
    if (ms_first) { ms_first = 0; ms_sel = 0; if (midi_hardware_on()) for (int i = 0; i < ms_n; i++) if (!strcmp(midi_output_id(), ms_port[i].id)) ms_sel = i + 1; }
    else if (ms_n != old && ms_sel > ms_n) ms_sel = ms_n;
}
#else
static void ms_refresh(void) { ms_n = NG_HWMIDI ? midi_output_ports(ms_port, MS_MAX) : 0; ms_t = SDL_GetTicks(); }
#endif
#ifdef NG_HWMIDI_WIN
static int ms_sw_vis(void) { return !(midi_hardware_on() && !strncmp(midi_output_id(), "m2:", 3)); }      /* the switch is for the classic (WinMM) ports; Windows MIDI Services sends time-stamped anyway */
#endif
static void ms_geom(float *x, float *y, float *w, float *h, float *rowh) {
    *w = view_w - 24 < 600 ? view_w - 24 : 600; *rowh = 46;
    *h = 128 + (float)(1 + (ms_n ? ms_n : 1)) * *rowh + 34;
#ifdef NG_HWMIDI_WIN
    if (ms_sw_vis()) *h += 60;                                                      /* the timing switch */
#endif
#ifdef _WIN32
    *h += 28 + 3 * 40 + 8;                                                          /* the surround choice */
#endif
    if (*h > view_h - 24) *h = view_h - 24;
    *x = (view_w - *w) / 2; *y = (view_h - *h) / 2;
}
#ifdef _WIN32
static float ms_surr_y(void) {                    /* top of the surround section */
    float x, y, w, h, rh; ms_geom(&x, &y, &w, &h, &rh); float sw = 0;
#ifdef NG_HWMIDI_WIN
    if (ms_sw_vis()) sw = 60;
#endif
    return y + 112 + (float)(1 + (ms_n ? ms_n : 1)) * rh + 10 + sw;
}
#endif
static void midi_setup_show(int on) {
    if (on && !NG_HWMIDI) { snprintf(toast_txt, sizeof toast_txt, "MIDI hardware output: not available here"); toast_t = 2.0f; return; }
#ifdef _WIN32
    ms_open = on; if (on) { ms_first = 1; ms_sel = 0; ms_poll(); ms_refresh(); }
#else
    ms_open = on; if (on) { ms_refresh(); ms_sel = 0; if (midi_hardware_on()) for (int i = 0; i < ms_n; i++) if (!strcmp(midi_output_id(), ms_port[i].id)) ms_sel = i + 1; }
#endif
}
/* the button that opens the Setup window: three sliders (and its name when there is room), like the one of ngSid; shown where the MIDI output can be chosen */
static void draw_setup_button(float gx, float cy, int label) {
    if (!NG_HWMIDI) return;
    const float gs = 34; const float tw = label ? 62.0f : 0.0f;
    int gh = hit(gx, cy - gs / 2, gs + tw, gs);
    if (label) text(gx + gs + 8, cy - 7, 12, ms_open ? VC[2] : (gh ? TXT : DIM), "SETUP");
    rrect(gx, cy - gs / 2, gs, gs, 10, alpha(ms_open ? VC[2] : (gh ? VC[0] : EDGE), ms_open ? 0.28f : (gh ? 0.30f : 0.35f)));
    col gc = gh || ms_open ? TXT : DIM;
    for (int k = 0; k < 3; k++) { float yy = cy - 8 + (float)k * 8; rect(gx + 8, yy, gs - 16, 2, gc); rrect(gx + 10 + (float)((k * 7 + 3) % 12), yy - 3, 6, 8, 3, gc); }
    if (clicked(gx, cy - gs / 2, gs + tw, gs)) { midi_setup_show(!ms_open); click = 0; }
}
static void midi_apply(int row) {                 /* row 0 = SoundFont, row i = port i - 1 */
    if (!NG_HWMIDI) return;
    if (g_dev) SDL_LockAudioDevice(g_dev);
    midi_set_hardware(0, NULL);
    int on = 0;
    if (row > 0 && row <= ms_n) on = midi_set_hardware(1, ms_port[row - 1].id);
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    g_midi_hw = on; g_hw_user_off = !on;
    if (row > 0 && row <= ms_n && !on) snprintf(toast_txt, sizeof toast_txt, "Could not open %s", ms_port[row - 1].client);
    else if (on) { snprintf(g_set_dev, sizeof g_set_dev, "%s", ms_port[row - 1].key); snprintf(toast_txt, sizeof toast_txt, "MIDI output: %s", midi_output_name()); }
    else snprintf(toast_txt, sizeof toast_txt, "MIDI output: SoundFont");
    toast_t = 2.5f; ms_refresh(); ms_sel = row; ms_changed = 1;
#ifndef __EMSCRIPTEN__
    settings_save();
#endif
}
static int fav_over; static char fav_base[96]; static int fav_base_hw;       /* a favorite's own output is in use: the output of the Setup window to come back to */
static const char *fav_dev_name(const char *dev, char *out, size_t n) {      /* the name of an output: "SoundFont", the own label, or the port name */
    if (!dev || !*dev) return NULL;
    if (!strcmp(dev, "sf")) { snprintf(out, n, "SoundFont"); return out; }
    const char *l = ml_get(dev); if (l) { snprintf(out, n, "%s", l); return out; }
    for (int i = 0; i < ms_n; i++) if (!strcmp(ms_port[i].key, dev)) { snprintf(out, n, "%s", ms_port[i].client); return out; }
    const char *a = strchr(dev, '|'); if (a) { const char *b = strchr(a + 1, '|'); snprintf(out, n, "%.*s", (int)(b ? b - a - 1 : strlen(a + 1)), a + 1); } else snprintf(out, n, "%s", dev);
    return out;
}
static void fav_apply_dev(int k) {
#ifndef __EMSCRIPTEN__
    if (!NG_HWMIDI || k < 0 || k >= g_nfav || g_fav[k].id > 0) return;
    const char *dev = g_fav[k].dev;
    if (!dev[0] && !fav_over) return;
    if (!fav_over) { fav_over = 1; fav_base_hw = g_midi_hw; snprintf(fav_base, sizeof fav_base, "%s", g_set_dev); }
    const char *want = dev[0] ? dev : (fav_base_hw ? fav_base : "sf");       /* "" = the first port */
    if (!dev[0]) fav_over = 0;
    int on = 0;
    if (g_dev) SDL_LockAudioDevice(g_dev);
    midi_set_hardware(0, NULL);
    if (strcmp(want, "sf")) {
        MidiOutPort p[MS_MAX]; int n = midi_output_ports(p, MS_MAX);
        if (!*want) on = midi_set_hardware(1, NULL);
        else for (int i = 0; i < n; i++) if (!strcmp(p[i].key, want)) { on = midi_set_hardware(1, p[i].id); break; }
    }
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    g_midi_hw = on;
    if (!on && strcmp(want, "sf")) { snprintf(toast_txt, sizeof toast_txt, "MIDI device not found: SoundFont"); toast_t = 2.5f; }
#else
    (void)k;
#endif
}
static int fav_ctx_acts(int k, int *act) {         /* the menu of a favorite: 0 Share, 3 Rename, 2 Play on (a MIDI file), 1 Remove */
    int n = 0; act[n++] = 0; act[n++] = 3;
    if (NG_HWMIDI && k >= 0 && k < g_nfav && g_fav[k].id == 0 && fav_fmt(&g_fav[k]) == FMT_MIDI) act[n++] = 2;
    act[n++] = 1; return n;
}
static int fdev_k = -1; static float fdev_x, fdev_y;          /* the "Play on" menu of a favorite: its index (-1 = closed) and place */
#define FDEV_W 280.0f
static int fr_edit = -1, fr_pos; static char fr_buf[96];       /* renaming a favorite: its index, the cursor (a byte position) and the text so far */
static void fr_begin(int k) { if (k < 0 || k >= g_nfav) return; fr_edit = k; snprintf(fr_buf, sizeof fr_buf, "%s", g_fav[k].title); fr_pos = (int)strlen(fr_buf); SDL_StartTextInput(); }
static void fr_end(int save) {
    if (fr_edit >= 0 && fr_edit < g_nfav && save) {
        char t[96]; snprintf(t, sizeof t, "%s", fr_buf); int a = 0; while (t[a] == ' ') a++; int b = (int)strlen(t); while (b > a && t[b - 1] == ' ') b--; t[b] = 0;
        if (t[a]) { snprintf(g_fav[fr_edit].title, sizeof g_fav[fr_edit].title, "%s", t + a); fav_save(); snprintf(toast_txt, sizeof toast_txt, "Renamed"); toast_t = 1.8f; }
    }
    fr_edit = -1; SDL_StopTextInput();
}
static void fr_insert(const char *t) {                          /* text at the cursor (control characters are dropped, the buffer stays within its size) */
    if (fr_edit < 0 || !t) return;
    size_t l = strlen(fr_buf); char add[96]; size_t n = 0;
    for (; *t && n + 1 < sizeof add; t++) if ((unsigned char)*t >= 32 && *t != 127) add[n++] = *t;
    add[n] = 0; if (l + n + 1 > sizeof fr_buf) { n = sizeof fr_buf - 1 - l; while (n && (add[n] & 0xC0) == 0x80) n--; add[n] = 0; }
    if (!n) return;
    memmove(fr_buf + fr_pos + n, fr_buf + fr_pos, l - (size_t)fr_pos + 1); memcpy(fr_buf + fr_pos, add, n); fr_pos += (int)n;
}
static void fr_text(const char *t) { fr_insert(t); }
static void fr_key(const SDL_KeyboardEvent *k) {
    int l = (int)strlen(fr_buf);
    switch (k->keysym.sym) {
    case SDLK_RETURN: case SDLK_KP_ENTER: fr_end(1); break;
    case SDLK_ESCAPE: fr_end(0); break;
    case SDLK_LEFT: if (fr_pos > 0) { fr_pos--; while (fr_pos > 0 && (fr_buf[fr_pos] & 0xC0) == 0x80) fr_pos--; } break;
    case SDLK_RIGHT: if (fr_pos < l) { fr_pos++; while (fr_pos < l && (fr_buf[fr_pos] & 0xC0) == 0x80) fr_pos++; } break;
    case SDLK_HOME: fr_pos = 0; break;
    case SDLK_END: fr_pos = l; break;
    case SDLK_BACKSPACE: if (fr_pos > 0) { int e = fr_pos; fr_pos--; while (fr_pos > 0 && (fr_buf[fr_pos] & 0xC0) == 0x80) fr_pos--; memmove(fr_buf + fr_pos, fr_buf + e, (size_t)(l - e + 1)); } break;
    case SDLK_DELETE: if (fr_pos < l) { int e = fr_pos + 1; while (e < l && (fr_buf[e] & 0xC0) == 0x80) e++; memmove(fr_buf + fr_pos, fr_buf + e, (size_t)(l - e + 1)); } break;
    case SDLK_v: if (k->keysym.mod & KMOD_CTRL) { char *c = SDL_GetClipboardText(); if (c) { for (char *q = c; *q; q++) if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' '; fr_insert(c); SDL_free(c); } } break;
    case SDLK_a: if (k->keysym.mod & KMOD_CTRL) fr_buf[0] = 0, fr_pos = 0; break;                      /* Ctrl+A: clears the name (there is no selection) */
    default: break;
    }
}
static void fr_box(float *x, float *y, float *w, float *h) { *w = view_w - 40 < 460 ? view_w - 40 : 460; *h = 112; *x = (view_w - *w) / 2; *y = (view_h - *h) / 2 - 30; }
#ifdef NG_HWMIDI_WIN
static void midi_stream_toggle(void) {            /* Windows: plain midiOut <-> time-stamped midiStream; the open port is opened again */
    midi_hw_stream_set(!midi_hw_stream_get());
    if (midi_hardware_on()) { int row = 0; for (int i = 0; i < ms_n; i++) if (!strcmp(midi_output_id(), ms_port[i].id)) row = i + 1; if (row) midi_apply(row); }
    snprintf(toast_txt, sizeof toast_txt, "Precise timing: %s", midi_hw_stream_get() ? "on" : "off"); toast_t = 2.0f;
#ifndef __EMSCRIPTEN__
    settings_save();
#endif
}
static float ms_sw_y(void) { float x, y, w, h, rh; ms_geom(&x, &y, &w, &h, &rh); return y + 112 + (float)(1 + (ms_n ? ms_n : 1)) * rh + 10; }
#endif
static int ms_row_at(float cx, float cy) {        /* the line under a point, -1 = none */
    float x, y, w, h, rh; ms_geom(&x, &y, &w, &h, &rh);
    float ry = y + 112;
    int rows = 1 + (ms_n ? ms_n : 0);
    for (int i = 0; i < rows; i++) { float yy = ry + (float)i * rh + (i > 0 ? 0 : 0); if (cx >= x + 16 && cx < x + w - 16 && cy >= yy && cy < yy + rh - 6) return i; }
    return -1;
}
static void midi_setup_click(float cx, float cy) {  /* a click or tap while the window is open: a line chooses, outside closes */
    float x, y, w, h, rh; ms_geom(&x, &y, &w, &h, &rh);
    if (ms_edit >= 0) { ms_edit_end(1); return; }
    if (ms_ctx >= 0) { int r = ms_ctx; ms_ctx = -1; if (cx >= ms_ctx_x && cx < ms_ctx_x + 130 && cy >= ms_ctx_y && cy < ms_ctx_y + 36) { ms_sel = r + 1; ms_edit_begin(r); } return; }
    if (cx < x || cx >= x + w || cy < y || cy >= y + h) { ms_open = 0; return; }
    if (cx >= x + w - 52 && cx < x + w - 14 && cy >= y + 14 && cy < y + 50) { ms_open = 0; return; }       /* the x */
#ifdef NG_HWMIDI_WIN
    if (ms_sw_vis() && cy >= ms_sw_y() && cy < ms_sw_y() + 40 && cx >= x + 16 && cx < x + w - 16) { midi_stream_toggle(); return; }
#endif
#ifdef _WIN32
    { float sy = ms_surr_y() + 28; for (int k = 0; k < 3; k++) if (cy >= sy + (float)k * 40 && cy < sy + (float)k * 40 + 36 && cx >= x + 16 && cx < x + w - 16) { win_surr_set(k); ms_sel = 1 + ms_n + k; return; } }
#endif
    int r = ms_row_at(cx, cy); if (r >= 0) midi_apply(r);
}
static void midi_setup_rclick(float cx, float cy) {  /* right click / long press on a port line: the menu with "Rename" */
    if (ms_edit >= 0) return;
    int r = ms_row_at(cx, cy);
    if (r >= 1 && r <= ms_n) { ms_ctx = r - 1; ms_ctx_x = cx; ms_ctx_y = cy; ms_sel = r; } else ms_ctx = -1;
}
static void midi_setup_key(const SDL_KeyboardEvent *k) {
    int rows = 1 + ms_n;
#ifdef _WIN32
    rows += 3;                                                                       /* + the three surround lines */
#endif
    if (ms_ctx >= 0) { ms_ctx = -1; if (k->keysym.sym == SDLK_ESCAPE) return; }
    if (ms_edit >= 0) {                                                              /* renaming a port */
        switch (k->keysym.sym) {
        case SDLK_RETURN: case SDLK_KP_ENTER: ms_edit_end(1); break;
        case SDLK_ESCAPE: ms_edit_end(0); break;
        case SDLK_BACKSPACE: { size_t l = strlen(ms_buf); while (l && (ms_buf[l - 1] & 0xC0) == 0x80) l--; if (l) ms_buf[l - 1] = 0; break; }
        default: break;
        }
        return;
    }
    switch (k->keysym.sym) {
    case SDLK_F2: if (ms_sel >= 1 && ms_sel <= ms_n) ms_edit_begin(ms_sel - 1); break;
    case SDLK_ESCAPE: case SDLK_m: ms_open = 0; break;
    case SDLK_UP: if (ms_sel > 0) ms_sel--; break;
    case SDLK_DOWN: if (ms_sel + 1 < rows) ms_sel++; break;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
#ifdef _WIN32
        if (ms_sel >= 1 + ms_n) { win_surr_set(ms_sel - 1 - ms_n); break; }
#endif
        midi_apply(ms_sel); break;
    case SDLK_r: ms_refresh(); break;
#ifdef NG_HWMIDI_WIN
    case SDLK_s: if (ms_sw_vis()) midi_stream_toggle(); break;
#endif
    default: break;
    }
}
static void draw_midi_setup(void) {
    if (!ms_open) return;
#ifdef _WIN32
    ms_poll();
    if (SDL_GetTicks() - ms_t > 1500) ms_refresh();                                   /* an interface that is plugged in or pulled out shows up */
#else
    if (SDL_GetTicks() - ms_t > 1500) { int old = ms_n; ms_refresh(); if (ms_n != old && ms_sel > ms_n) ms_sel = ms_n; }       /* an interface that is plugged in or pulled out shows up */
#endif
    float x, y, w, h, rh; ms_geom(&x, &y, &w, &h, &rh);
    rect(0, 0, view_w, view_h, C(0, 0, 0, 0.60f));
    card(x, y, w, h, 0);
    text(x + 24, y + 22, 22, TXT, "SETUP");
    float xx = x + w - 52, xy = y + 16; int xh = hit(xx, xy, 32, 32);
    rrect(xx, xy, 32, 32, 9, alpha(xh ? VC[0] : EDGE, xh ? 0.30f : 0.35f));
    text(xx + 11, xy + 6, 18, xh ? TXT : DIM, "x");
    text(x + 24, y + 74, 12, DIM, "MIDI OUTPUT");
    rect(x + 24, y + 94, w - 48, 1, alpha(EDGE, 0.5f));
    const int hw_on = midi_hardware_on(); const char *cur_id = midi_output_id();
    float ry = y + 112;
    for (int i = 0; i < 1 + (ms_n ? ms_n : 0); i++) {
        float yy = ry + (float)i * rh;
        int sel = i == 0 ? !hw_on : (hw_on && !strcmp(cur_id, ms_port[i - 1].id));
        int hv = hit(x + 16, yy, w - 32, rh - 6) || ms_sel == i;
        rrect(x + 16, yy, w - 32, rh - 6, 9, alpha(sel ? OKC : (hv ? VC[0] : EDGE), sel ? 0.20f : (hv ? 0.22f : 0.0f)));
        rrect(x + 30, yy + (rh - 6) / 2 - 8, 16, 16, 8, alpha(sel ? OKC : FAINT, sel ? 1.0f : 0.5f));
        if (sel) rrect(x + 34, yy + (rh - 6) / 2 - 4, 8, 8, 4, BG1);
        char lb[200]; const char *own = i > 0 ? ml_get(ms_port[i - 1].key) : NULL;
        if (i > 0 && ms_edit == i - 1) snprintf(lb, sizeof lb, "name: %s_", ms_buf);
        else if (own) snprintf(lb, sizeof lb, "%s  (%s)", own, ms_port[i - 1].label);
        else snprintf(lb, sizeof lb, "%s", i == 0 ? "SoundFont (software synth)" : ms_port[i - 1].label);
        fit_text(lb, w - 48 - 40 - 90, 16);
        text(x + 60, yy + (rh - 6) / 2 - 9, 16, sel ? TXT : DIM, lb);
        const char *tag = i == 0 ? "built in" : ms_port[i - 1].hw ? "MIDI port" : "program";       /* a kernel port is a MIDI interface (what hangs on it - a synth, a keyboard, a Roland - is not known); a user-space client is a program such as FluidSynth */
        text(x + w - 32 - text_width(tag, 12) - 6, yy + (rh - 6) / 2 - 7, 12, sel ? OKC : FAINT, tag);
    }
#ifdef _WIN32
    if (!ms_n && ms_busy) text(x + 60, ry + rh + 4, 13, DIM, "searching for MIDI interfaces ...");
    else
#endif
    if (!ms_n) text(x + 60, ry + rh + 4, 13, WARN, "no MIDI output port found - plug the interface in");
#ifdef NG_HWMIDI_WIN
    if (ms_sw_vis()) {
        float sy = ms_sw_y(); int on = midi_hw_stream_get(), hv = hit(x + 16, sy, w - 32, 40);
        rrect(x + 16, sy, w - 32, 40, 9, alpha(hv ? VC[0] : EDGE, hv ? 0.22f : 0.0f));
        float tx = x + 30, ty = sy + 10;                                                          /* the switch */
        rrect(tx, ty, 40, 20, 10, alpha(on ? OKC : FAINT, on ? 0.9f : 0.4f));
        rrect(on ? tx + 22 : tx + 2, ty + 2, 16, 16, 8, BG1);
        text(x + 84, sy + 12, 15, on ? TXT : DIM, "Precise timing (classic MIDI ports)");
    }
#endif
#ifdef _WIN32
    {   /* surround: the voices of a module on their own speakers */
        float sy = ms_surr_y();
        text(x + 24, sy, 12, DIM, "SURROUND SOUND");
        rect(x + 24, sy + 20, w - 48, 1, alpha(EDGE, 0.5f));
        static const char *const nm[3] = { "Automatic", "Stereo", "Surround (7.1)" };
        static const char *const ds[3] = { "", "", "headphones: Windows Sonic / Dolby Atmos" };
        int cur = g_wsurr < 0 ? 0 : g_wsurr == 0 ? 1 : 2;
        for (int k = 0; k < 3; k++) {
            float yy = sy + 28 + (float)k * 40; int sel = k == cur, hv = hit(x + 16, yy, w - 32, 36) || ms_sel == 1 + ms_n + k;
            rrect(x + 16, yy, w - 32, 36, 9, alpha(sel ? OKC : (hv ? VC[0] : EDGE), sel ? 0.20f : (hv ? 0.22f : 0.0f)));
            rrect(x + 30, yy + 10, 16, 16, 8, alpha(sel ? OKC : FAINT, sel ? 1.0f : 0.5f));
            if (sel) rrect(x + 34, yy + 14, 8, 8, 4, BG1);
            text(x + 60, yy + 9, 16, sel ? TXT : DIM, nm[k]);
            char tg[64]; snprintf(tg, sizeof tg, "%s", k == 0 ? (g_wout > 2 ? "this device: surround" : "this device: stereo") : ds[k]);
            if (w >= 520 && tg[0]) text(x + w - 32 - text_width(tg, 12) - 6, yy + 11, 12, sel ? OKC : FAINT, tg);
        }
    }
#endif
    if (ms_ctx >= 0) {
        float cx0 = ms_ctx_x, cy0 = ms_ctx_y; if (cx0 + 130 > view_w - 4) cx0 = view_w - 134; if (cy0 + 36 > view_h - 4) cy0 = view_h - 40; ms_ctx_x = cx0; ms_ctx_y = cy0;
        int hv = hit(cx0, cy0, 130, 36);
        rrect(cx0 - 1, cy0 - 1, 132, 38, 10, alpha(EDGE, 0.9f)); rrect(cx0, cy0, 130, 36, 9, BG1);
        if (hv) rrect(cx0 + 3, cy0 + 3, 124, 30, 7, alpha(VC[0], 0.28f));
        text(cx0 + 16, cy0 + 9, 16, hv ? TXT : DIM, "Rename");
    }
    float fy = y + h - 30;
    if (g_conf_midi || g_conf_dev[0]) text(x + 24, fy - 18, 12, WARN, "your choice is also written to ngplayer.conf (midi_output / midi_device)");
    text(x + 24, fy, 12, FAINT, w < 520 ? "tap a line  \xb7  tap outside to close" : ms_edit >= 0 ? "type a name  \xb7  Enter keeps it (empty = the original name)  \xb7  Esc cancels" : "Click a line  \xb7  Up / Down + Enter  \xb7  F2 names a port  \xb7  R rescans  \xb7  M or Esc closes");
}
/* MIDI: seek by seconds (Left / Right: 10 s, the last bar of a file goes on to the next one) */
static void seek_midi_by(double d) {
    if (!g_song || !song_is_midi(g_song)) return;
    double sec = 0; int r;
    if (g_dev) SDL_LockAudioDevice(g_dev);
    r = song_midi_seek_by(g_song, d, &sec);
    if (r == 1) { g_frames = (unsigned long long)(sec * g_rate); g_resync = 1; g_lastord = g_lastrow = -1; ov_reset = 1; view_reset = 1; }
    if (g_dev) SDL_UnlockAudioDevice(g_dev);
    if (r == 2) next_prev(1);
}


/* ---------------------------------------------------------------- Dice: random module from The Mod Archive
 * A little 3D die at the bottom of the playlist. A click rolls it (it tumbles while the module is fetched) and it settles on a face. */
static void ma_random(void);
static int ma_busy(void);
static int ma_loading(void);

/* ---- Random mode (RND): at the end of the Mod Archive list "next" (button, key, lock screen) and the end of a song draw a new random
 * module instead of wrapping around to the first entry. Remembered between runs. ---- */
static int g_rand;
static int g_rpt;                          /* repeat (RPT): 0 off, 1 the whole list starts again after its last song, 2 the current song plays endlessly */
static Uint32 rand_fail_t;                 /* a draw that failed: wait a few seconds before the next try (the song end would retry every frame) */
/* ---- Prefetch: in random mode the next module is loaded while the last song of the Mod Archive list is still playing, so that it can start
 * the moment the song ends (or the user presses "next") without a gap. It uses the same download as everything else (dl_*), marked dl_prefetch,
 * and waits in pf_* until it is wanted. ---- */
static int dl_prefetch;                    /* the running download is a prefetch: its result is only kept, not played */
static int pf_ready, pf_id; static char pf_path[1100];
static Uint32 pf_fail_t;                   /* a prefetch that failed: wait before the next try */
static int dl_defer_id;                    /* a module the user asked for while a prefetch was running: loaded when that is done */
static void ma_poll(void);
static int ma_take_prefetch(void);         /* start the prefetched module; 0 = there is none */
static int ma_prefetch_running(void);
static void ma_prefetch_adopt(void);       /* the running prefetch becomes the real draw (dice, wait for it) */
static int last_of_group(int i) {
    for (int j = i + 1; j < npl; j++) if ((pl[j].ma_id > 0) == (pl[i].ma_id > 0)) return 0;
    return 1;
}
static void next_user(int d) {              /* next / previous as the user asks for it */
    if (!(d > 0 && g_rand) && fav_step(d)) return;                                   /* FAV tab: the next / previous favorite (in random mode the dice decide as before) */
    if (d > 0 && g_rand && cur >= 0 && cur < npl && pl[cur].ma_id > 0 && last_of_group(cur)) {
        if (ma_take_prefetch()) return;                                              /* loaded in advance: no gap */
        if (ma_prefetch_running()) { ma_prefetch_adopt(); return; }                  /* still on its way: wait for it, with the dice */
        if (ma_busy()) { if (ma_loading()) { snprintf(toast_txt, sizeof toast_txt, "Still loading ..."); toast_t = 1.5f; } }
        else if (!rand_fail_t || SDL_GetTicks() - rand_fail_t > 5000) { snprintf(toast_txt, sizeof toast_txt, "Drawing a random module ..."); toast_t = 2.5f; ma_random(); }
        return;
    }
    next_prev(d);
}
static Uint32 tv_dn_t; static int tv_dn_armed, tv_dn_warn;        /* Apple TV: Select is held (remove after 1 s) */
static void tv_dice(void) {                 /* Apple TV, Select: always draw a new random module (also when the last draw failed or nothing is loaded yet) */
    if (ma_take_prefetch()) return;                                                  /* loaded in advance: no gap */
    if (ma_prefetch_running()) { ma_prefetch_adopt(); return; }
    if (ma_busy()) { if (ma_loading()) { snprintf(toast_txt, sizeof toast_txt, "Still loading ..."); toast_t = 1.5f; } return; }
    rand_fail_t = 0; snprintf(toast_txt, sizeof toast_txt, "Drawing a random module ..."); toast_t = 2.5f; ma_random();
}
#if defined(__APPLE__) && TARGET_OS_IPHONE
static void t3d_toast(const char *t) { snprintf(toast_txt, sizeof toast_txt, "%s", t); toast_t = 2.2f; }
int ios_spatial_active(void); void ios_spatial_start(int n, int rate); void ios_spatial_stop(void);
static int g_sp7;                      /* XM: 0 = 5 voices, 1 = 7 (with the ceiling); changed with four fingers */
static void spatial_cycle(void) {      /* the Surround button: on / off (MOD: 4 voices FL FR RL RR; XM: 5 voices FL C FR RL RR, or 7 with ceiling L R) */
    const char *f = g_song ? song_format(g_song) : ""; int ism = !strcmp(f, "MOD"), isx = 0; { static const char *const ok[] = { "XM", "DBM", "MDL", "IT", "OKT", "DTM", "S3M", "STM", "669", "ULT", "PTM", "MTM", "FAR", "PSM", "AMF", "DSM", "MED", "SFX" }; for (unsigned k = 0; k < sizeof ok / sizeof *ok; k++) if (!strcmp(f, ok[k])) isx = 1; }
    if (ios_spatial_active()) { ios_spatial_stop(); t3d_toast("Surround: off"); return; }
    if (!ism && !isx) { t3d_toast("Surround: for tracker modules (MOD, XM, S3M, IT ...)"); return; }
    int want = ism ? 4 : g_sp7 ? 7 : 5;
    ios_spatial_start(want, g_rate);
    if (ios_spatial_active()) t3d_toast(want == 4 ? "Surround: 4 voices (FL FR RL RR)" : want == 5 ? "Surround: 5 voices (FL C FR RL RR)" : "Surround: 7 voices (+ ceiling L R)"); else t3d_toast("Surround: the audio engine did not start");
}
#endif
#if defined(__APPLE__) && TARGET_OS_TV
/* ---- Apple TV: favorites and the context menu (Select held) ---------------------------------------------------------------------------------------------------
 * Favorites are Mod Archive modules: "id<TAB>title" per line in favorites.txt next to settings.ini. The left list shows either the loaded modules or the favorites.
 * Select held (0.5 s) opens the menu: add / remove favorite, show favorites / the loaded modules, remove from the list, cancel. Up / Down choose, Select acts, Menu closes. */
static int settings_path(char *out, size_t n, int mkdir_p);
static void ma_start_id(int id);
static int tv_fav_mode, tv_fav_sel;                       /* 1 = the left list shows the favorites; the selected row there */
static int tv_ctx_open, tv_ctx_sel, tv_ctx_n, tv_ctx_it[12]; static Uint32 tv_ctx_t;
enum { TVC_FAVADD = 1, TVC_FAVDEL, TVC_SHOWFAV, TVC_SHOWLIST, TVC_REMOVE, TVC_CANCEL, TVC_ATMOS };
static void tv_toast(const char *t) { snprintf(toast_txt, sizeof toast_txt, "%s", t); toast_t = 1.8f; }
static void tv_fav_play(void) {                                     /* Select (short) in the favorites list: load the selected one (a module that is loaded already just plays) */
    if (tv_fav_sel < 0 || tv_fav_sel >= g_nfav) return;
    int id = g_fav[tv_fav_sel].id;
    for (int i = 0; i < npl; i++) if (pl[i].ma_id == id) { play_index(i); return; }
    if (ma_busy()) { tv_toast("Still loading ..."); return; }
    tv_toast("Loading the favorite ..."); ma_start_id(id);
}
int ios_atmos_active(void); int ios_atmos_start(int mod, int rate); void ios_atmos_stop(void); int ios_atmos_max_channels(void);
extern volatile int xxm_stem_n;
static void tv_toast(const char *t);
static void tv_ctx_show(void) {                                      /* build the menu for the module / favorite in focus */
    tv_ctx_n = 0; int curid = !tv_fav_mode && cur >= 0 && cur < npl ? pl[cur].ma_id : 0;
    if (!tv_fav_mode && curid > 0) tv_ctx_it[tv_ctx_n++] = fav_find(curid) >= 0 ? TVC_FAVDEL : TVC_FAVADD;
    if (tv_fav_mode && g_nfav > 0) tv_ctx_it[tv_ctx_n++] = TVC_FAVDEL;
    tv_ctx_it[tv_ctx_n++] = tv_fav_mode ? TVC_SHOWLIST : TVC_SHOWFAV;
    if (!tv_fav_mode && cur >= 0) tv_ctx_it[tv_ctx_n++] = TVC_REMOVE;
    if (ios_atmos_active() || ios_atmos_max_channels() >= 6) tv_ctx_it[tv_ctx_n++] = TVC_ATMOS;           /* stereo <-> surround (only when the Apple TV is set up for more than stereo) */
    tv_ctx_it[tv_ctx_n++] = TVC_CANCEL;
    tv_ctx_open = 1; tv_ctx_sel = 0; tv_ctx_t = SDL_GetTicks();
}
static const char *tv_surr_fmt_ok(void) { const char *f = g_song ? song_format(g_song) : ""; static const char *const ok[] = { "MOD", "XM", "DBM", "MDL", "IT", "OKT", "DTM", "S3M", "STM", "669", "ULT", "PTM", "MTM", "FAR", "PSM", "AMF", "DSM", "MED", "SFX" }; for (unsigned k = 0; k < sizeof ok / sizeof *ok; k++) if (!strcmp(f, ok[k])) return f; return NULL; }
static void tv_surr_try(int user) {   /* starts the surround output when the module has voices to place and the Apple TV gives more than stereo (user = 1: say why not) */
    const char *f = tv_surr_fmt_ok();
    if (!f) { if (user) tv_toast("Surround: for tracker modules (MOD, XM, S3M, IT ...)"); return; }
    if (ios_atmos_max_channels() < 6) { if (user) tv_toast("Surround: the Apple TV audio format is stereo (see Settings, Video and Audio)"); return; }
    int n = ios_atmos_start(!strcmp(f, "MOD"), g_rate);
    if (n) { char b[64]; snprintf(b, sizeof b, "Surround on: %d positions", n); tv_toast(b); }
    else if (user) tv_toast("Surround: no multichannel output");
}
static void tv_ctx_act(void) {
    int a = tv_ctx_it[tv_ctx_sel]; tv_ctx_open = 0; tv_ctx_t = SDL_GetTicks();
    switch (a) {
    case TVC_FAVADD: if (cur >= 0 && pl[cur].ma_id > 0 && fav_find(pl[cur].ma_id) < 0 && g_nfav < FAV_MAX) {
            g_fav[g_nfav].id = pl[cur].ma_id; snprintf(g_fav[g_nfav].title, sizeof g_fav[g_nfav].title, "%s", pl[cur].label); g_nfav++; fav_save(); tv_toast("Added to favorites"); } break;
    case TVC_FAVDEL: {
        int k = tv_fav_mode ? tv_fav_sel : (cur >= 0 ? fav_find(pl[cur].ma_id) : -1);
        if (k >= 0 && k < g_nfav) { memmove(g_fav + k, g_fav + k + 1, sizeof(fav_t) * (size_t)(g_nfav - k - 1)); g_nfav--; if (tv_fav_sel >= g_nfav) tv_fav_sel = g_nfav - 1; if (tv_fav_sel < 0) tv_fav_sel = 0; fav_save(); tv_toast("Removed from favorites"); } } break;
    case TVC_SHOWFAV: tv_fav_mode = 1; if (tv_fav_sel >= g_nfav) tv_fav_sel = 0; break;
    case TVC_SHOWLIST: tv_fav_mode = 0; break;
    case TVC_REMOVE: if (cur >= 0) { pl_remove(cur); tv_toast("Removed from the list"); } break;
    case TVC_ATMOS: {      /* the voices of the module on the speakers (Atmos bed: 11 positions incl. the height channels; MOD: 4 voices): on / off; on is the default when the Apple TV is set up for more than stereo */
        if (ios_atmos_active()) { ios_atmos_stop(); g_surr_off = 1; settings_save(); tv_toast("Stereo"); break; }
        g_surr_off = 0; settings_save(); tv_surr_try(1);
        break; }
    default: break;
    }
}
#endif
static void song_end_advance(void) {        /* song ended -> next entry (a new random one at the end of the list in random mode) */
    if (!g_ended || cur < 0 || cur >= npl) return;
    if (g_rpt == 2) { play_index_sub(cur, g_open_sub); return; }                      /* RPT 1: the same song again */
    if (!g_rand && g_pltab == 2 && g_nfav > 0 && fav_find_entry(cur) >= 0) {        /* FAV tab: the favorites play through (RPT: again from the first one), then it stops */
        fav_build_vis(); if (fav_pos(fav_find_entry(cur)) + 1 < fav_nvis || g_rpt == 1) fav_step(1);
        return;
    }
    if (g_rpt == 1) { next_prev(1); return; }                                       /* RPT: the next song, after the last one the first (also with a single song) */
    if (g_rand) { if (npl > 1 || (npl == 1 && pl[cur].ma_id > 0)) next_user(1); return; }
    if (!last_of_group(cur)) next_prev(1);                                          /* no repeat: the list plays through and stops after its last song */
}
static float dice_big, dice_home_x, dice_home_y, dice_home_s;   /* dice_big: 0..1, how far the dice has flown out (see draw_dice_big); home = where the small one sits (VR flight) */
static int dice_roll, dice_stop_req;         /* rolling / the module has arrived, stop as soon as the roll was long enough */
static float dice_t, dice_since, dice_hop, dice_w[3], dice_Rm[3][3] = { {1, 0, 0}, {0, 1, 0}, {0, 0, 1} };   /* orientation + angular velocity */

static void dice_start(void) {
    dice_roll = 1; dice_stop_req = 0; dice_since = 0;
    dice_w[0] = 7.5f; dice_w[1] = -9.5f; dice_w[2] = 5.5f;
}
static void m3_mul(float r[3][3], const float a[3][3], const float b[3][3]) {
    float t[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
    memcpy(r, t, sizeof t);
}
static void m3_rot(float m[3][3], int axis, float a) {
    float c = cosf(a), s = sinf(a);
    memset(m, 0, 9 * sizeof(float));
    int i = (axis + 1) % 3, j = (axis + 2) % 3;
    m[axis][axis] = 1; m[i][i] = c; m[i][j] = -s; m[j][i] = s; m[j][j] = c;
}
static void m3_axis(float m[3][3], const float ax[3], float a) {   /* rotation by a around the unit vector ax (Rodrigues) */
    float c = cosf(a), s = sinf(a), t = 1 - c, x = ax[0], y = ax[1], z = ax[2];
    float r[3][3] = { { t * x * x + c, t * x * y - s * z, t * x * z + s * y }, { t * x * y + s * z, t * y * y + c, t * y * z - s * x },
                      { t * x * z - s * y, t * y * z + s * x, t * z * z + c } };
    memcpy(m, r, sizeof r);
}
static void dice_view(float V[3][3]) {                     /* the slightly wobbling view tilt */
    float V1[3][3], V2[3][3];
    m3_rot(V1, 0, 0.45f + 0.05f * sinf(dice_t * 0.9f)); m3_rot(V2, 1, -0.55f + 0.10f * sinf(dice_t * 1.1f));
    m3_mul(V, V1, V2);
}

/* ---- the die: an icosahedron (D20), flat shaded facets with a number on each face ---- */
typedef struct { float v[12][3]; int tri[20][3]; float n[20][3], u[20][3], w[20][3]; int num[20]; } d20_t;
static d20_t D20; static int d20_ready;
static void d20_init(void) {
    const float ph = 1.6180340f, nl = 1.0f / sqrtf(1 + ph * ph);
    static const signed char B[12][3] = { {0, 1, 1}, {0, 1, -1}, {0, -1, 1}, {0, -1, -1}, {1, 1, 0}, {1, -1, 0}, {-1, 1, 0}, {-1, -1, 0}, {1, 0, 1}, {-1, 0, 1}, {1, 0, -1}, {-1, 0, -1} };
    for (int i = 0; i < 12; i++) {           /* (0,±1,±φ) (±1,±φ,0) (±φ,0,±1) : the table cycles which coordinate carries φ */
        float a = (float)B[i][0], b = (float)B[i][1], c = (float)B[i][2], x, y, z;
        if (i < 4) { x = 0; y = b; z = c * ph; } else if (i < 8) { x = a; y = b * ph; z = 0; } else { x = a * ph; y = 0; z = c; }
        D20.v[i][0] = x * nl; D20.v[i][1] = y * nl; D20.v[i][2] = z * nl;
    }
    int nf = 0;
    float edge2 = 4.0f * nl * nl;
    for (int a = 0; a < 12; a++) for (int b = a + 1; b < 12; b++) for (int c = b + 1; c < 12; c++) {
        int p[3] = { a, b, c }; int ok = 1;
        for (int e = 0; e < 3; e++) {
            const float *P = D20.v[p[e]], *Q = D20.v[p[(e + 1) % 3]];
            float dd = (P[0] - Q[0]) * (P[0] - Q[0]) + (P[1] - Q[1]) * (P[1] - Q[1]) + (P[2] - Q[2]) * (P[2] - Q[2]);
            if (fabsf(dd - edge2) > 0.02f) ok = 0;
        }
        if (!ok || nf >= 20) continue;
        D20.tri[nf][0] = a; D20.tri[nf][1] = b; D20.tri[nf][2] = c; nf++;
    }
    for (int f = 0; f < 20; f++) {
        float g[3] = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) for (int e = 0; e < 3; e++) g[e] += D20.v[D20.tri[f][k]][e] / 3.0f;
        float l = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        for (int e = 0; e < 3; e++) D20.n[f][e] = g[e] / l;
        const float *P = D20.v[D20.tri[f][0]];                    /* u: from the centre of the face to its first corner, v = n x u (so u x v = n) */
        float u[3] = { P[0] - g[0], P[1] - g[1], P[2] - g[2] }, ul = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (int e = 0; e < 3; e++) D20.u[f][e] = u[e] / ul;
        const float *n = D20.n[f], *uu = D20.u[f];
        D20.w[f][0] = n[1] * uu[2] - n[2] * uu[1]; D20.w[f][1] = n[2] * uu[0] - n[0] * uu[2]; D20.w[f][2] = n[0] * uu[1] - n[1] * uu[0];
    }
    for (int f = 0; f < 20; f++) D20.num[f] = 0;                  /* numbers 1..20, opposite faces add up to 21 */
    int k = 1;
    for (int f = 0; f < 20; f++) {
        if (D20.num[f]) continue;
        int o = -1; float best = 2;
        for (int g = 0; g < 20; g++) { float d = D20.n[f][0] * D20.n[g][0] + D20.n[f][1] * D20.n[g][1] + D20.n[f][2] * D20.n[g][2]; if (d < best) { best = d; o = g; } }
        D20.num[f] = k; D20.num[o] = 21 - k; k++;
    }
    d20_ready = 1;
}
/* digits as strokes on a 2 x 4 grid (y up): x y pairs, -1 starts the next stroke, -2 ends the glyph */
static const signed char DG[10][30] = {
    { 0, 0, 2, 0, 2, 4, 0, 4, 0, 0, -2 },
    { 0, 3, 1, 4, 1, 0, -2 },
    { 0, 4, 2, 4, 2, 2, 0, 2, 0, 0, 2, 0, -2 },
    { 0, 4, 2, 4, 2, 0, 0, 0, -1, 0, 2, 2, 2, -2 },
    { 0, 4, 0, 2, 2, 2, -1, 2, 4, 2, 0, -2 },
    { 2, 4, 0, 4, 0, 2, 2, 2, 2, 0, 0, 0, -2 },
    { 2, 4, 0, 4, 0, 0, 2, 0, 2, 2, 0, 2, -2 },
    { 0, 4, 2, 4, 1, 0, -2 },
    { 0, 0, 2, 0, 2, 4, 0, 4, 0, 0, -1, 0, 2, 2, 2, -2 },
    { 2, 2, 0, 2, 0, 4, 2, 4, 2, 0, 0, 0, -2 } };
/* a number written in the plane of a face: centre c, axes u (right) and v (up), height h (in model units) */
static void d20_number(int num, const float P[3], const float U[3], const float W[3], float h, float sx, float cx, float py, float lw, col c, float depth) {
    int dg[2], nd = 0;
    if (num >= 10) dg[nd++] = num / 10;
    dg[nd++] = num % 10;
    float gw = h * 0.5f, gap = h * 0.22f, tot = nd * gw + (nd - 1) * gap, x0 = -tot * 0.5f;
    for (int d = 0; d < nd; d++, x0 += gw + gap) {
        const signed char *g = DG[dg[d]];
        float xy[16]; int np = 0;
        for (int i = 0;; i += 2) {
            if (g[i] < 0) {
                if (np > 1) polyline(xy, np, lw, 2.2f, c);
                np = 0;
                if (g[i] == -2) break;
                i -= 1; continue;
            }
            float a = x0 + g[i] * 0.5f * gw, b = (g[i + 1] * 0.25f - 0.5f) * h;
            float X = P[0] + a * U[0] + b * W[0], Y = P[1] + a * U[1] + b * W[1], Z = P[2] + a * U[2] + b * W[2];
            float pz = 1.0f / (1.0f - 0.10f * Z);
            xy[np * 2] = cx + X * sx * pz; xy[np * 2 + 1] = py - Y * sx * pz; np++;
        }
    }
    (void)depth;
}
static unsigned g_fid, dice_fid = ~0u;      /* frame counter: the dice state advances once per frame, however often it is drawn */
static void dice_step(void) {
    if (dice_fid == g_fid) return;
    dice_fid = g_fid;
    if (!d20_ready) d20_init();
    float dt = (float)g_dt > 0.1f ? 0.1f : (float)g_dt;
    dice_t += dt;
    float wl = sqrtf(dice_w[0] * dice_w[0] + dice_w[1] * dice_w[1] + dice_w[2] * dice_w[2]);
    if (dice_roll) {
        dice_since += dt;
        if (dice_stop_req && dice_since > 1.1f) dice_roll = 0;
    } else {
        float damp = expf(-dt * 3.5f);
        for (int k = 0; k < 3; k++) dice_w[k] *= damp;
        wl *= damp;
    }
    if (wl > 1e-4f) {                                       /* tumble */
        float ax[3] = { dice_w[0] / wl, dice_w[1] / wl, dice_w[2] / wl }, dR[3][3];
        m3_axis(dR, ax, wl * dt); m3_mul(dice_Rm, dR, dice_Rm);
    }
    if (!dice_roll && wl < 3.0f) {                          /* come to rest with the best facing face turned to the viewer */
        float V[3][3], tg[3], bn[3] = { 0, 0, 1 }, best = -2;
        dice_view(V);
        for (int k = 0; k < 3; k++) tg[k] = V[2][k];                      /* V^T * (0,0,1) = third row of V */
        for (int f = 0; f < 20; f++) {
            float c[3], d;
            for (int k = 0; k < 3; k++) c[k] = dice_Rm[k][0] * D20.n[f][0] + dice_Rm[k][1] * D20.n[f][1] + dice_Rm[k][2] * D20.n[f][2];
            d = c[0] * tg[0] + c[1] * tg[1] + c[2] * tg[2];
            if (d > best) { best = d; bn[0] = c[0]; bn[1] = c[1]; bn[2] = c[2]; }
        }
        float ax[3] = { bn[1] * tg[2] - bn[2] * tg[1], bn[2] * tg[0] - bn[0] * tg[2], bn[0] * tg[1] - bn[1] * tg[0] };
        float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (al > 1e-5f) {
            float ang = atan2f(al, best), k = dt * 9 > 1 ? 1 : dt * 9, dR[3][3];
            for (int e = 0; e < 3; e++) ax[e] /= al;
            m3_axis(dR, ax, ang * k); m3_mul(dice_Rm, dR, dice_Rm);
        }
    }
    {   /* keep the matrix orthonormal */
        float *r0 = dice_Rm[0], *r1 = dice_Rm[1], *r2 = dice_Rm[2];
        float l = sqrtf(r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2]); for (int k = 0; k < 3; k++) r0[k] /= l;
        float d = r0[0] * r1[0] + r0[1] * r1[1] + r0[2] * r1[2]; for (int k = 0; k < 3; k++) r1[k] -= d * r0[k];
        l = sqrtf(r1[0] * r1[0] + r1[1] * r1[1] + r1[2] * r1[2]); for (int k = 0; k < 3; k++) r1[k] /= l;
        r2[0] = r0[1] * r1[2] - r0[2] * r1[1]; r2[1] = r0[2] * r1[0] - r0[0] * r1[2]; r2[2] = r0[0] * r1[1] - r0[1] * r1[0];
    }
    dice_hop += ((dice_roll ? 1.0f : 0.0f) - dice_hop) * (dt * 8 > 1 ? 1 : dt * 8);
}
/* The shadow of the die on the floor, computed from the geometry: the 12 corners of the icosahedron are projected along the light onto a floor
 * plane, the shadow is the convex hull of the projected corners (the shadow of a convex body). It is drawn as a few stacked, growing copies for a
 * soft edge; the higher the die hops, the larger, fainter and softer the shadow becomes. Light direction as in the shading of the faces. */
static void dice_shadow(float cx, float cy, float sc, float hopw, const float Rm[3][3], const float V[3][3]) {
    const float lx = -0.40f, ly = 0.70f, lz = 0.59f, yf = -1.02f;
    float Lw[3] = { V[0][0] * lx + V[1][0] * ly + V[2][0] * lz, V[0][1] * lx + V[1][1] * ly + V[2][1] * lz, V[0][2] * lx + V[1][2] * ly + V[2][2] * lz };   /* light in the world of the die */
    if (Lw[1] < 0.30f) Lw[1] = 0.30f;
    float P[12][2];
    for (int i = 0; i < 12; i++) {
        float p[3], q[3], S[3];
        for (int k = 0; k < 3; k++) p[k] = Rm[k][0] * D20.v[i][0] + Rm[k][1] * D20.v[i][1] + Rm[k][2] * D20.v[i][2];
        p[1] += hopw;
        float t = (p[1] - yf) / Lw[1];
        for (int k = 0; k < 3; k++) q[k] = p[k] - t * Lw[k];
        q[1] = yf;
        for (int k = 0; k < 3; k++) S[k] = V[k][0] * q[0] + V[k][1] * q[1] + V[k][2] * q[2];
        float pz = 1.0f / (1.0f - 0.10f * S[2]);
        P[i][0] = cx + S[0] * sc * pz; P[i][1] = cy - S[1] * sc * pz;
    }
    int idx[12], n = 0;                                          /* convex hull (monotone chain) */
    for (int i = 0; i < 12; i++) idx[i] = i;
    for (int i = 1; i < 12; i++) { int v = idx[i], j = i - 1; while (j >= 0 && (P[idx[j]][0] > P[v][0] || (P[idx[j]][0] == P[v][0] && P[idx[j]][1] > P[v][1]))) { idx[j + 1] = idx[j]; j--; } idx[j + 1] = v; }
    int H[24];
    for (int i = 0; i < 12; i++) { while (n >= 2) { float *a = P[H[n - 2]], *b = P[H[n - 1]], *c = P[idx[i]]; if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) <= 0) n--; else break; } H[n++] = idx[i]; }
    for (int i = 10, lo = n + 1; i >= 0; i--) { while (n >= lo) { float *a = P[H[n - 2]], *b = P[H[n - 1]], *c = P[idx[i]]; if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) <= 0) n--; else break; } H[n++] = idx[i]; }
    n--;
    if (n < 3) return;
    float gx = 0, gy = 0;
    for (int i = 0; i < n; i++) { gx += P[H[i]][0]; gy += P[H[i]][1]; }
    gx /= n; gy /= n;
    float hf = hopw / 0.7f; hf = hf < 0 ? 0 : hf > 1 ? 1 : hf;      /* 0 = on the floor, 1 = at the top of the hop */
    const int L = 7;
    float total = 0.40f * (1.0f - 0.55f * hf), grow = 0.10f + 0.30f * hf;
    for (int l = 0; l < L; l++) {
        float u = (float)l / (L - 1), k = 1.0f + grow * (1.0f - u);
        col c = C(0, 0, 0, total * 1.5f / L);
        for (int i = 0; i < n; i++) {
            float *a = P[H[i]], *b = P[H[(i + 1) % n]];
            tri(gx, gy, gx + (a[0] - gx) * k, gy + (a[1] - gy) * k, gx + (b[0] - gx) * k, gy + (b[1] - gy) * k, c);
        }
    }
    blob(gx, gy, sc * 0.45f, C(0, 0, 0, 0.22f * (1.0f - 0.8f * hf)));   /* contact darkening under the middle */
}
static void dice_render(float cx, float cy, float s, int interactive) {
    dice_step();
    if (interactive) {
        if (xr_active() && dice_big > 0.03f) return;                  /* VR: it flies through the room, the small one is away */
        dice_home_x = cx; dice_home_y = cy; dice_home_s = s;
    }
    int hv = interactive ? hit(cx - s * 1.6f, cy - s * 1.8f, s * 3.2f, s * 3.6f) : 0;
    float sc0 = s * 1.32f * (hv && !dice_roll ? 1.14f : 1.0f);
    float hop = dice_roll ? fabsf(sinf(dice_since * 9.0f)) * s * 0.9f * dice_hop : 0;

    float V[3][3], M[3][3];
    dice_view(V); m3_mul(M, V, dice_Rm);

    float py = cy - hop;
    dice_shadow(cx, cy, sc0, hop / sc0, dice_Rm, V);
    float PX[12][3];
    for (int i = 0; i < 12; i++) for (int k = 0; k < 3; k++) PX[i][k] = M[k][0] * D20.v[i][0] + M[k][1] * D20.v[i][1] + M[k][2] * D20.v[i][2];
    const float lx = -0.40f, ly = 0.70f, lz = 0.59f;
    float hx = lx, hy = ly, hz = lz + 1.0f, hl = sqrtf(hx * hx + hy * hy + hz * hz); hx /= hl; hy /= hl; hz /= hl;   /* highlight half vector */
    struct { float x[3], y[3]; float sh; int v; } fc[20];
    col gold = mix(VC[0], C(1.0f, 0.86f, 0.55f, 1), 0.70f);
    for (int f = 0; f < 20; f++) {
        float n[3], u[3], w[3];
        for (int k = 0; k < 3; k++) {
            n[k] = M[k][0] * D20.n[f][0] + M[k][1] * D20.n[f][1] + M[k][2] * D20.n[f][2];
            u[k] = M[k][0] * D20.u[f][0] + M[k][1] * D20.u[f][1] + M[k][2] * D20.u[f][2];
            w[k] = M[k][0] * D20.w[f][0] + M[k][1] * D20.w[f][1] + M[k][2] * D20.w[f][2];
        }
        fc[f].v = n[2] > 0.02f;
        if (!fc[f].v) continue;
        float dl = n[0] * lx + n[1] * ly + n[2] * lz, nh = n[0] * hx + n[1] * hy + n[2] * hz;
        float sh = 0.28f + 0.72f * (dl > 0 ? dl : 0), spec = nh > 0 ? powf(nh, 26.0f) : 0;
        fc[f].sh = sh;
        for (int c = 0; c < 3; c++) {
            float pz = 1.0f / (1.0f - 0.10f * PX[D20.tri[f][c]][2]);
            fc[f].x[c] = cx + PX[D20.tri[f][c]][0] * sc0 * pz; fc[f].y[c] = py - PX[D20.tri[f][c]][1] * sc0 * pz;
        }
        col body = mix(C(0.05f, 0.06f, 0.15f, 0.98f), mix(C(0.22f, 0.20f, 0.52f, 0.98f), VC[0], 0.25f), sh);
        body = mix(body, C(1, 1, 1, 0.98f), spec * 0.55f);
        tri(fc[f].x[0], fc[f].y[0], fc[f].x[1], fc[f].y[1], fc[f].x[2], fc[f].y[2], body);
        float gx = (fc[f].x[0] + fc[f].x[1] + fc[f].x[2]) / 3, gy = (fc[f].y[0] + fc[f].y[1] + fc[f].y[2]) / 3, q = 0.80f, ix[3], iy[3];
        for (int c = 0; c < 3; c++) { ix[c] = gx + (fc[f].x[c] - gx) * q; iy[c] = gy + (fc[f].y[c] - gy) * q; }   /* inset facet: a gem-like bevel */
        col inner = mix(body, mix(C(0.45f, 0.50f, 0.95f, 0.98f), VC[0], 0.3f), 0.20f + 0.20f * sh);
        tri(ix[0], iy[0], ix[1], iy[1], ix[2], iy[2], inner);
    }
    set_additive(1);                                          /* glow, number engraving and edges */
    blob(cx, py, s * 1.7f, alpha(VC[0], 0.10f + 0.16f * dice_hop + (hv ? 0.10f : 0.0f)));
    for (int f = 0; f < 20; f++) {
        if (!fc[f].v) continue;
        float n[3], u[3], w[3], P[3];
        for (int k = 0; k < 3; k++) {
            n[k] = M[k][0] * D20.n[f][0] + M[k][1] * D20.n[f][1] + M[k][2] * D20.n[f][2];
            u[k] = M[k][0] * D20.u[f][0] + M[k][1] * D20.u[f][1] + M[k][2] * D20.u[f][2];
            w[k] = M[k][0] * D20.w[f][0] + M[k][1] * D20.w[f][1] + M[k][2] * D20.w[f][2];
            P[k] = n[k] * 0.795f;                                       /* centre of the face (inradius of the unit icosahedron) */
        }
        float xy[8] = { fc[f].x[0], fc[f].y[0], fc[f].x[1], fc[f].y[1], fc[f].x[2], fc[f].y[2], fc[f].x[0], fc[f].y[0] };
        polyline(xy, 4, 0.9f, 3.0f, alpha(mix(VC[0], C(1, 1, 1, 1), 0.35f), 0.25f + 0.55f * fc[f].sh));
        float vis = n[2] > 0.15f ? 1.0f : (n[2] - 0.02f) / 0.13f;
        if (sc0 > 30) d20_number(D20.num[f], P, u, w, 0.30f, sc0, cx, py, 0.5f + 0.012f * sc0, alpha(gold, (0.45f + 0.55f * fc[f].sh) * vis), 0);
    }
    set_additive(0);
    if (interactive && !ma_busy() && clicked(cx - s * 1.6f, cy - s * 1.8f, s * 3.2f, s * 3.6f)) { ma_random(); click = 0; }
}
static void draw_dice(float cx, float cy, float s) { dice_render(cx, cy, s, 1); }

/* While a random module is being fetched the dice dances over the whole screen, big: it flies a loop that covers the screen, tumbling and
 * hopping, on a dimmed screen. It grows in when the roll starts and shrinks away when the module has arrived (it settles on a face). */
static void draw_dice_big(float W, float H) {
    float dt = (float)g_dt > 0.1f ? 0.1f : (float)g_dt;
    dice_big += ((dice_roll ? 1.0f : 0.0f) - dice_big) * (dt * 5 > 1 ? 1 : dt * 5);
    if (xr_active()) {                                    /* VR: the dice flies through the room as a real 3D object (see xr.c) */
        static int meshed;
        if (!meshed) { if (!d20_ready) d20_init(); xr_dice_mesh(D20.v, D20.tri); meshed = 1; }
        if (dice_big < 0.02f) { xr_dice(0, 0, 0, 0, 0, 0, dice_Rm, (const float[3]){ 0, 0, 0 }); return; }
        dice_step();
        float V[3][3], M[3][3], hopv = dice_roll ? fabsf(sinf(dice_since * 9.0f)) * dice_hop : 0;
        dice_view(V); m3_mul(M, V, dice_Rm);
        float acc[3] = { VC[0].r, VC[0].g, VC[0].b };
        xr_dice(dice_big, dice_home_x / W, dice_home_y / H, dice_home_s * 1.32f / W, dice_t, hopv, M, acc);
        return;
    }
    if (dice_big < 0.02f) return;
    dice_step();
    float m = W < H ? W : H, s = 0.15f * m * dice_big, t = dice_t;
    rect(0, 0, W, H, C(0.02f, 0.03f, 0.07f, 0.55f * dice_big));
    float ax = W * 0.5f - s * 1.9f, ay = H * 0.5f - s * 2.2f;
    if (ax < 0) ax = 0;
    if (ay < 0) ay = 0;
    float cx = W * 0.5f + ax * sinf(0.95f * t + 0.5f * sinf(0.37f * t)), cy = H * 0.5f + ay * sinf(1.35f * t + 1.0f);
    dice_render(cx, cy, s, 0);
}

#ifdef __EMSCRIPTEN__
EM_JS(int, web_rand_get, (void), { try { return localStorage.getItem('ngp.random') === '1' ? 1 : 0; } catch (e) { return 0; } });
EM_JS(void, web_rand_set, (int v), { try { localStorage.setItem('ngp.random', v ? '1' : '0'); } catch (e) {} });
EM_JS(int, web_view_get, (void), { try { var v = parseInt(localStorage.getItem('ngp.view') || '0', 10); return v >= 0 && v <= 4 ? v : 0; } catch (e) { return 0; } });
EM_JS(void, web_view_set, (int v), { try { localStorage.setItem('ngp.view', String(v)); } catch (e) {} });
EM_JS(int, web_rpt_get, (void), { try { var v = parseInt(localStorage.getItem('ngp.repeat') || '0', 10); return v === 1 || v === 2 ? v : 0; } catch (e) { return 0; } });
EM_JS(void, web_rpt_set, (int v), { try { localStorage.setItem('ngp.repeat', String(v)); } catch (e) {} });
#endif
static void rand_toggle(void) {                       /* RND chip, CarPlay shuffle button */
    g_rand = !g_rand;
    if (g_rand) g_rpt = 0;                                  /* random and repeat exclude each other */
#ifdef __EMSCRIPTEN__
    web_rand_set(g_rand); web_rpt_set(g_rpt);
#endif
    snprintf(toast_txt, sizeof toast_txt, g_rand ? "Random mode on" : "Random mode off"); toast_t = 1.8f;
}
static void rpt_cycle(void) {                           /* RPT chip, CarPlay repeat button: off -> whole list -> this song -> off */
    g_rpt = (g_rpt + 1) % 3;
    if (g_rpt) g_rand = 0;
#ifdef __EMSCRIPTEN__
    web_rpt_set(g_rpt); web_rand_set(g_rand);
#endif
    snprintf(toast_txt, sizeof toast_txt, g_rpt == 1 ? "Repeat: whole list" : g_rpt == 2 ? "Repeat: this song" : "Repeat off"); toast_t = 1.8f;
}
/* RND chip next to the dice: switches the random mode (see next_user) */
static void draw_rand_chip(float x, float y, float w) {
    const float h = 22;
    int hv = hit(x, y, w, h);
    rrect(x, y, w, h, 7, CARD);                                  /* opaque underneath: the chip lies over the text of the view (Info) and stays readable */
    rrect(x, y, w, h, 7, alpha(g_rand ? VC[0] : (hv ? VC[2] : EDGE), g_rand ? 0.32f : 0.30f));
    text(x + (w - text_width("RND", 11)) / 2, y + 5.5f, 11, g_rand ? TXT : DIM, "RND");
    if (clicked(x, y, w, h)) { rand_toggle(); click = 0; }
}
/* RPT chip left of RND: one click repeats the whole list (after the last song the first one follows), the next click repeats the current song
 * (a small 1 on the chip), the third switches it off. Switching it on switches RND off. */
static void draw_rpt_chip(float x, float y, float w) {
    const float h = 22;
    int hv = hit(x, y, w, h);
    rrect(x, y, w, h, 7, CARD);                                  /* opaque underneath: the chip lies over the text of the view (Info) and stays readable */
    rrect(x, y, w, h, 7, alpha(g_rpt ? VC[0] : (hv ? VC[2] : EDGE), g_rpt ? 0.32f : 0.30f));
    text(x + (w - text_width("RPT", 11)) / 2, y + 5.5f, 11, g_rpt ? TXT : DIM, "RPT");
    if (g_rpt == 2) { rrect(x + w - 9, y - 5, 14, 14, 7, VC[0]); text(x + w - 9 + (14 - text_width("1", 10)) / 2, y - 5 + 1.5f, 10, C(0.02f, 0.05f, 0.1f, 1), "1"); }
    if (clicked(x, y, w, h)) { rpt_cycle(); click = 0; }
}

/* ---------------------------------------------------------------- The-Mod-Archive-Dialog (Download per ID oder Link) */
static int ma_open, ma_eat;
static char ma_buf[256]; static int ma_len;
static char ma_msg[160]; static int ma_msg_err;
static volatile int dl_state;              /* 0 leer, 1 laedt, 2 fertig, 3 Fehler */
static int dl_id, dl_rc, dl_random; static char dl_path[1100]; static SDL_Thread *dl_thr;   /* dl_random: the dice asked for it, dl_id 0 = ID not known yet */
static int ma_loading(void) { return dl_state == 1; }
static int ma_busy(void) { return dl_state != 0 && !dl_prefetch; }   /* a prefetch in the background does not block the user (it is taken over or deferred) */   /* running, or finished and not yet taken over by ma_poll (a new draw must not discard that result) */
static int dl_want = -1;                 /* entry that asked for its file (restored list), played when the download is done */
#ifdef __EMSCRIPTEN__
static void ma_need_download(int idx) {
    if (dl_state == 1) { snprintf(toast_txt, sizeof toast_txt, "Another download is running"); toast_t = 2.0f; return; }
    dl_id = pl[idx].ma_id; dl_want = idx; dl_random = 0; dl_state = 1;
    snprintf(toast_txt, sizeof toast_txt, "Loading #%d ...", dl_id); toast_t = 4.0f;
    EM_ASM({ if (window.ngMaFetch) window.ngMaFetch($0); }, dl_id);
}
#endif

static int dl_fail_kind;                    /* why the last random draw failed: 1 no ID (the server did not answer), 2 the module could not be saved, 3 the download failed */
static int dl_fail_rc;
static int dl_thread(void *p) {
    if (!dl_id) {                                          /* random module: ask The Mod Archive for an ID first; a draw that fails is repeated with a new ID (up to 3 times, not after 40 s) */
        Uint32 t0 = SDL_GetTicks();
        for (int tries = 0; tries < 3 && SDL_GetTicks() - t0 < 40000 && !net_cancel; tries++) {
            int id = ma_random_id();
            if (!id) { dl_fail_kind = 1; fprintf(stderr, "ngplayer: random draw %d: no ID (%u ms)\n", tries + 1, SDL_GetTicks() - t0); net_log("random draw try %d: no ID (%u ms)", tries + 1, SDL_GetTicks() - t0); continue; }
            int rc = ma_download(id, dl_path, sizeof dl_path);
            if (!rc) { net_log("random draw try %d: #%d ok (%u ms)", tries + 1, id, SDL_GetTicks() - t0); dl_id = id; dl_rc = 0; dl_state = 2; return 0; }
            dl_fail_kind = rc == -1 ? 2 : 3; dl_fail_rc = rc;
            fprintf(stderr, "ngplayer: random draw %d: #%d failed (code %d, %u ms)\n", tries + 1, id, rc, SDL_GetTicks() - t0);
            net_log("random draw try %d: #%d failed, code %d (%u ms)", tries + 1, id, rc, SDL_GetTicks() - t0);
        }
        net_log("random draw: given up after %u ms%s", SDL_GetTicks() - t0, net_cancel ? " (cancelled)" : "");
        dl_rc = 28; dl_state = 3; return 0;
    }
    dl_rc = ma_download(dl_id, dl_path, sizeof dl_path);
    dl_state = dl_rc ? 3 : 2;
    return 0;
}
static void ma_show(int on) {
    ma_open = on; ma_eat = on; ma_msg[0] = 0; ma_msg_err = 0;
    if (on) SDL_StartTextInput(); else SDL_StopTextInput();
}
static void ma_start_id(int id) {
#ifdef __EMSCRIPTEN__
    /* Web: der Download laeuft ueber die Webseite (fetch auf ma.php), Ergebnis kommt per ng_web_ma_done() zurueck */
    dl_id = id; dl_state = 1;
    snprintf(ma_msg, sizeof ma_msg, "Downloading module #%d ...", id); ma_msg_err = 0;
    EM_ASM({ if (window.ngMaFetch) window.ngMaFetch($0); }, id);
    return;
#endif
    if (!net_have_curl()) { snprintf(ma_msg, sizeof ma_msg, "curl not found - please install it."); ma_msg_err = 1; return; }
    dl_id = id; dl_state = 1;
    snprintf(ma_msg, sizeof ma_msg, "Downloading module #%d ...", id); ma_msg_err = 0;
    net_cancel = 0; dl_thr = SDL_CreateThread(dl_thread, "download", NULL);
}
static void ma_start(void) {
    if (dl_state != 0 && !(dl_state == 1 && dl_prefetch)) return;
    int id = ma_parse_id(ma_buf);
    if (!id) { snprintf(ma_msg, sizeof ma_msg, "No module ID found. Expected: a number or a modarchive link."); ma_msg_err = 1; return; }
    if (dl_state != 0) { dl_defer_id = id; snprintf(ma_msg, sizeof ma_msg, "Waiting for the preloaded module, then module #%d ...", id); ma_msg_err = 0; return; }   /* the prefetch is on its way: this one follows */
    ma_start_id(id);
}
static void ma_random_go(int prefetch) {
    if (dl_state != 0) return;
#ifdef __EMSCRIPTEN__
    dl_id = 0; dl_random = !prefetch; dl_prefetch = prefetch; dl_state = 1; if (!prefetch) dice_start();
    EM_ASM({ if (window.ngMaRandom) window.ngMaRandom(); });          /* the page asks ma.php for an ID, then fetches the module */
    return;
#endif
    if (!net_have_curl()) { if (!prefetch) { snprintf(toast_txt, sizeof toast_txt, "curl not found - please install it"); toast_t = 3.0f; } return; }
    dl_id = 0; dl_random = !prefetch; dl_prefetch = prefetch; dl_state = 1; if (!prefetch) dice_start();
    net_log("random draw started%s (playlist %d, current %d, song ended %d)", prefetch ? " in advance" : "", npl, cur, g_ended);
    net_cancel = 0; dl_thr = SDL_CreateThread(dl_thread, "download", NULL);
}
static void ma_random(void) {
    if (ma_prefetch_running()) { ma_prefetch_adopt(); return; }
    if (ma_take_prefetch()) return;                                    /* the dice also takes the module that is ready */
    ma_random_go(0);
}
static int ma_prefetch_running(void) { return dl_state == 1 && dl_prefetch; }
static void ma_prefetch_adopt(void) { dl_prefetch = 0; dl_random = 1; dice_start(); snprintf(toast_txt, sizeof toast_txt, "Drawing a random module ..."); toast_t = 2.5f; }
static int ma_take_prefetch(void) {
    if (!pf_ready || dl_state != 0) return 0;
    pf_ready = 0; dl_id = pf_id; dl_rc = 0; dl_want = -1; dl_random = 0; dl_prefetch = 0;
    snprintf(dl_path, sizeof dl_path, "%s", pf_path); dl_state = 2;
    net_log("prefetched module #%d starts", dl_id);
    ma_poll();                                                         /* the same take-over as after a download */
    return 1;
}
/* once per call of ma_poll: start the prefetch when the last song of the Mod Archive list has been playing for a moment in random mode */
static void ma_prefetch_tick(void) {
    if (!g_rand || g_rpt || !g_song || cur < 0 || cur >= npl || pl[cur].ma_id <= 0 || !last_of_group(cur)) return;
    if (dl_state != 0 || pf_ready || g_ended || g_paused) return;
    if ((double)g_frames / g_rate < 2.0) return;
    if (pf_fail_t && SDL_GetTicks() - pf_fail_t < 20000) return;
    if (rand_fail_t && SDL_GetTicks() - rand_fail_t < 5000) return;
    ma_random_go(1);
}
static void ma_poll(void) {
#ifdef __EMSCRIPTEN__
    {   /* safety net: the page should always answer (it has its own time limits); if it never does, do not stay "loading" for ever */
        static Uint32 busy_since;
        if (dl_state != 1) busy_since = 0;
        else if (!busy_since) busy_since = SDL_GetTicks() | 1;
        else if (SDL_GetTicks() - busy_since > 75000) { dl_rc = 28; dl_state = 3; busy_since = 0; }
    }
#else
    {   /* Linux: the same safety net; a download that has not finished after 60 s is cancelled (kills the curl process, the thread then returns) */
        static Uint32 busy_since;
        if (dl_state != 1) busy_since = 0;
        else if (!busy_since) busy_since = SDL_GetTicks() | 1;
        else if (SDL_GetTicks() - busy_since > 60000 && !net_cancel) { fprintf(stderr, "ngplayer: download took more than 60 s, cancelled\n"); net_log("download took more than 60 s, cancelled"); net_cancel = 1; }
        else if (SDL_GetTicks() - busy_since > 75000) { fprintf(stderr, "ngplayer: download thread does not answer, given up\n"); net_log("download thread does not answer after 75 s, given up"); if (dl_thr) SDL_DetachThread(dl_thr); dl_thr = NULL; dl_rc = 28; dl_state = 3; busy_since = 0; }
    }
#endif
    if ((dl_state == 2 || dl_state == 3) && dl_prefetch) {      /* a prefetch is done: keep the module, do not play it */
        if (dl_thr) SDL_WaitThread(dl_thr, NULL);
        dl_thr = NULL; dl_prefetch = 0;
        if (dl_state == 2) { pf_ready = 1; pf_id = dl_id; snprintf(pf_path, sizeof pf_path, "%s", dl_path); net_log("prefetch: module #%d is ready", dl_id); }
        else { pf_fail_t = SDL_GetTicks() | 1; net_log("prefetch failed, code %d", dl_rc); }
        dl_state = 0; dl_id = 0;
#ifdef __EMSCRIPTEN__
        if (cur >= 0 && cur < npl) EM_ASM({ try { history.replaceState(null, '', $0 ? '#' + $0 : location.pathname + location.search); } catch (e) {} }, pl[cur].ma_id);   /* the page has put the ID of the loaded module into the address; it belongs to the playing one */
#endif
        if (dl_defer_id) { int id = dl_defer_id; dl_defer_id = 0; ma_start_id(id); }
        return;
    }
    if (dl_state == 2 || dl_state == 3) {
        if (dl_thr) SDL_WaitThread(dl_thr, NULL);
        dl_thr = NULL;
        if (dl_random) {
            dice_stop_req = 1;                                     /* the dice settles */
            if (dl_state == 3) { if (dl_fail_kind == 2) snprintf(toast_txt, sizeof toast_txt, "Cannot save the module on this device"); else if (dl_fail_kind == 3) snprintf(toast_txt, sizeof toast_txt, "Download failed (code %d)", dl_fail_rc); else snprintf(toast_txt, sizeof toast_txt, "Mod Archive did not answer"); toast_t = 3.0f; rand_fail_t = SDL_GetTicks(); }
            dl_random = 0;
        }
        if (dl_state == 2) {
            int j = -1;                                            /* the module is already in the list (restored entry, or loaded before): reuse it */
            if (dl_want >= 0 && dl_want < npl && pl[dl_want].ma_id == dl_id) j = dl_want;
            else for (int i = 0; i < npl; i++) if (pl[i].ma_id == dl_id) { j = i; break; }
            if (j >= 0) { free(pl[j].path); pl[j].path = strdup(dl_path); pl[j].fmt = -1; }
            else {
                add_file(dl_path);
                pl[npl - 1].ma_id = dl_id;
                snprintf(pl[npl - 1].label, sizeof pl[npl - 1].label, "ModArchive #%d", dl_id);
                j = npl - 1;
            }
            play_index(j); list_follow = 1;
            net_log("module #%d (%s) %s", dl_id, pl[j].path, g_song ? "playing" : g_error);
            if (g_song) { const char *tt = song_title(g_song); if (tt && tt[0]) snprintf(pl[j].label, sizeof pl[j].label, "%s", tt); }   /* Titel des Lieds statt der ID anzeigen */
            ma_buf[0] = 0; ma_len = 0; ma_show(0);
#ifdef __EMSCRIPTEN__
            ma_sync_web(1);
#endif
        } else {
            if (dl_want >= 0) { snprintf(toast_txt, sizeof toast_txt, "Mod Archive did not answer"); toast_t = 3.0f; }
            net_log("download #%d failed, code %d", dl_id, dl_rc);
            const char *m = dl_rc == 100 ? "Server returned no module file (does the ID exist?)." : dl_rc == 22 ? "Module not found (server error)." : (dl_rc == 6 || dl_rc == 7 || dl_rc == 28) ? "Cannot reach the server." : "Download failed.";
            snprintf(ma_msg, sizeof ma_msg, "%s (Code %d)", m, dl_rc); ma_msg_err = 1;
        }
        dl_want = -1;
        dl_state = 0;
    }
    ma_prefetch_tick();
}
static void ma_key(const SDL_KeyboardEvent *k) {
    switch (k->keysym.sym) {
    case SDLK_ESCAPE: ma_show(0); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: ma_start(); break;
    case SDLK_BACKSPACE: if (ma_len > 0) ma_buf[--ma_len] = 0; break;
    case SDLK_r: if (k->keysym.mod & KMOD_CTRL) { ma_show(0); ma_random(); } break;
    case SDLK_v:
#ifndef __EMSCRIPTEN__   /* Web: Einfuegen laeuft ueber das paste-Ereignis der Seite (ng_web_paste) */
        if (k->keysym.mod & KMOD_CTRL) {
            char *c = SDL_GetClipboardText();
            if (c) { for (char *p = c; *p && ma_len < (int)sizeof ma_buf - 1; p++) if (*p >= ' ') ma_buf[ma_len++] = *p; ma_buf[ma_len] = 0; SDL_free(c); }
        }
#endif
        break;
    default: break;
    }
}
static void ma_text(const char *t) {
    if (ma_eat) { ma_eat = 0; if (t[0] == 'o' || t[0] == 'O') return; }
    for (; *t && ma_len < (int)sizeof ma_buf - 1; t++) if ((unsigned char)*t >= ' ') ma_buf[ma_len++] = *t;
    ma_buf[ma_len] = 0;
}
static void draw_ma_dialog(double t) {
    if (!ma_open) return;
    rect(0, 0, view_w, view_h, C(0, 0, 0, 0.60f));
    float w = view_w - 24 < 640 ? view_w - 24 : 640, h = 168, x = (view_w - w) / 2, y = (view_h - h) / 2 - 20;      /* a narrow screen (phone): the dialog is as wide as the screen minus a margin */
    card(x, y, w, h, 0);
    text(x + 24, y + 18, 12, DIM, "THE MOD ARCHIVE");
    text(x + 24, y + 38, 14, TXT, "Paste a module ID or link");
    float bx = x + 24, by = y + 70, bw = w - 48, bh = 36;
    rrect(bx, by, bw, bh, 8, alpha(EDGE, 0.5f));
    rrect(bx + 1, by + 1, bw - 2, bh - 2, 7, BG1);
    const char *s = ma_buf;
    while (*s && text_width(s, 15) > bw - 36) s++;
    text(bx + 12, by + 9, 15, TXT, s);
    if (dl_state != 1 && ((int)(t * 2) & 1)) rect(bx + 12 + text_width(s, 15) + 2, by + 8, 2, 20, VC[0]);
    if (ma_msg[0]) text(x + 24, y + 120, 13, ma_msg_err ? WARN : VC[0], ma_msg);
    else text(x + 24, y + 120, 12, FAINT, w < 560 ? "Enter downloads  \xb7  tap outside to close" : "Enter downloads  \xb7  Ctrl+V paste  \xb7  Ctrl+R random  \xb7  Esc close");
}

/* the second line of the title card: the tracker the module was made with (the same text as on the Info page), or its format when that is not known */
static void header_sub(char *out, size_t n) {
    static const Song *cache_song; static int cache_cur = -2, cache_ch = -1; static char cache[sizeof ((SongInfo *)0)->tracker], cache_title[48];
    if (!g_song) { out[0] = 0; return; }
    if (cache_song != g_song || cache_cur != cur || cache_ch != song_channels(g_song) || strncmp(cache_title, song_title(g_song), sizeof cache_title - 1)) {     /* a new song may reuse the address of the old one */
        SongInfo si; song_info(g_song, &si);
        snprintf(cache, sizeof cache, "%s", si.tracker[0] ? si.tracker : si.format);
        cache_song = g_song; cache_cur = cur; cache_ch = song_channels(g_song); snprintf(cache_title, sizeof cache_title, "%s", song_title(g_song));
    }
    snprintf(out, n, "%s", cache);
}
static void draw_ui_portrait(float W, float H);
static void draw_seek_row(float bx, float ty, float bw);
/* ---- Swipe actions of a list row on touch devices, like Mail: swipe left = Share (Mod Archive entries) and Remove (a long swipe removes).
 * The row slides, the buttons are revealed behind it; a tap on a button runs it, a tap elsewhere closes the row again. ---- */
#define SW_W 76.0f
static int sw_drag, sw_nl = 1, sw_axis;                  /* a finger moves the row / its number of left buttons / the direction of the current touch: 0 undecided, 1 horizontal, 2 vertical */
static float sw_base, sw_rw = 272, sw_px0, sw_apy0;
static void share_link(int idx);
static void share_id(int id);
static void share_path(const char *path);
static void sw_close(void) { sw_tgt = 0; sw_drag = 0; if (sw_off == 0) sw_idx = -1; }
static void sw_step(void) {                              /* once per frame: the row slides to where it settles */
    if (sw_idx < 0 || sw_drag) return;
    float k = (float)g_dt * 18; if (k > 1) k = 1;
    sw_off += (sw_tgt - sw_off) * k;
    if (fabsf(sw_tgt - sw_off) < 0.5f) { sw_off = sw_tgt; if (sw_tgt == 0) sw_idx = -1; }
}
static void sw_drag_row(int i, float rw, int nl) {       /* the finger moves the row i horizontally */
    if (!sw_drag) { sw_drag = 1; if (sw_idx != i) { sw_idx = i; sw_off = 0; } sw_base = sw_off; }
    sw_rw = rw; sw_nl = nl;
    float o = sw_base + (mx - sw_px0);
    if (o < -rw) o = -rw;
    if (o > 0) o = 0;                                    /* only to the left: Share / Remove */
    sw_off = sw_tgt = o;
}
static void sw_release(void) {                           /* the finger is lifted after a horizontal move: run, settle open or close */
    if (!sw_drag || sw_idx < 0) { sw_drag = 0; return; }
    sw_drag = 0;
    int i = sw_idx;
    if (sw_off < 0) {
        float R = -sw_off;
        if (R > 0.62f * sw_rw) { sw_idx = -1; sw_off = sw_tgt = 0; pl_remove(i); return; }          /* a long swipe: remove */
        sw_tgt = R > 0.45f * sw_nl * SW_W ? -(float)sw_nl * SW_W : 0;
    } else sw_tgt = 0;
}
/* the buttons that the shift of row i reveals: x and width of each, and what it does (0 Share, 3 Remove) */
static int sw_buttons(int i, float rx, float rw, float *bx, float *bw, int *act) {
    float o = i == sw_idx ? sw_off : 0; int n = 0;
    if (o < -0.5f) {
        float R = -o, right = rx + rw;
        if (pl[i].ma_id) {
            float sh = R <= 2 * SW_W ? R / 2 : SW_W, rm = R - sh;
            bx[n] = right - R; bw[n] = sh; act[n++] = 0;
            bx[n] = right - rm; bw[n] = rm; act[n++] = 3;
        } else { bx[n] = right - R; bw[n] = R; act[n++] = 3; }
    }
    return n;
}
static void sw_draw(int i, float rx, float rw, float yy, float bh) {      /* behind the row: the revealed buttons */
    if (i != sw_idx) return;
    float bx[2], bw[2]; int act[2], n = sw_buttons(i, rx, rw, bx, bw, act);
    static const char *const nm[4] = { "Share", "", "Info", "Remove" };
    for (int k = 0; k < n; k++) {
        col c = act[k] == 3 ? WARN : (act[k] == 0 ? VC[2] : VC[0]);
        rrect(bx[k], yy, bw[k], bh, 8, alpha(c, 0.80f));
        float tw = text_width(nm[act[k]], 13);
        if (bw[k] >= tw + 12) text(bx[k] + (bw[k] - tw) / 2, yy + (bh - 13) / 2 - 1, 13, C(0.02f, 0.05f, 0.1f, 1), nm[act[k]]);
    }
}
/* a tap on row i while a row is open: runs the button that was hit, or just closes; 1 = the tap is used up */
static int sw_tap(int i, float rx, float rw) {
    if (sw_idx < 0 || sw_tgt == 0) return 0;
    if (i == sw_idx) {
        float bx[2], bw[2]; int act[2], n = sw_buttons(i, rx, rw, bx, bw, act);
        for (int k = 0; k < n; k++) if (mx >= bx[k] && mx < bx[k] + bw[k]) {
            int a = act[k]; sw_close();
            if (a == 0) share_link(i); else if (a == 3) pl_remove(i);
            return 1;
        }
    }
    sw_close();
    return 1;
}
static void draw_duo_bar(float W, float H) {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    const float M = 10, BH = 64;
    float by = H - M - BH, cy = by + BH / 2, r = 20, fold = W / 2;
    card_r(M, by, W - 2 * M, BH, 28.0f);                                        /* the corners follow the rounded corners of the Duo display */
    /* left half: previous, play / pause, next, the order slider (nothing over the fold) */
    float bxs[3] = { M + 12, M + 62, M + 112 };
    for (int i = 0; i < 3; i++) {
        float x = bxs[i];
        int hv = hit(x, cy - r, 2 * r, 2 * r);
        rrect(x, cy - r, 2 * r, 2 * r, r, alpha(hv ? VC[0] : EDGE, hv ? 0.30f : 0.35f));
        col ic = hv ? TXT : DIM;
        float ccx = x + r, ccy = cy;
        if (i == 0) { tri(ccx + 6, ccy - 8, ccx + 6, ccy + 8, ccx - 6, ccy, ic); rect(ccx - 9, ccy - 8, 3, 16, ic); }
        else if (i == 1) {
            if (g_paused || g_ended) tri(ccx - 6, ccy - 9, ccx - 6, ccy + 9, ccx + 9, ccy, ic);
            else { rect(ccx - 7, ccy - 8, 5, 16, ic); rect(ccx + 2, ccy - 8, 5, 16, ic); }
        } else { tri(ccx - 6, ccy - 8, ccx - 6, ccy + 8, ccx + 6, ccy, ic); rect(ccx + 6, ccy - 8, 3, 16, ic); }
        if (clicked(x, cy - r, 2 * r, 2 * r)) {
            if (i == 0) next_user(-1);
            else if (i == 2) next_user(1);
            else if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); }
            else g_paused = !g_paused;
            click = 0;
        }
    }
    /* the order slider fills the left half up to the fold; right of the fold seven things are spread evenly: LIST, the dice, RPT, RND, AirPlay, open, import (no volume slider on iOS: the device has its buttons) */
    float ri = W - M - 16, start = fold + 16;
    const float wl = 58, wd = 26, wc = 38, wa = 36, wb = 28;
    int chips = 1, nit = 7;
    float gap = (ri - start - (wl + wd + 2 * wc + wa + 2 * wb)) / (float)(nit - 1);
    if (gap < 8) { chips = 0; nit = 5; gap = (ri - start - (wl + wd + wa + 2 * wb)) / (float)(nit - 1); }        /* a narrow bar: no RPT / RND here */
    if (g_song && song_norders(g_song) > 1) draw_seek_row(M + 164, cy - 36.0f / 2 + 3, (fold - 8) - (M + 164));      /* 36 = SEEK_ROW */
    float px = start;
    float lx = px; px += wl + gap;
    int hv = hit(lx, cy - 16, wl, 32);
    rrect(lx, cy - 16, wl, 32, 9, alpha(g_plopen ? VC[2] : (hv ? VC[0] : EDGE), g_plopen ? 0.28f : 0.35f));
    text(lx + (wl - text_width("LIST", 12)) / 2, cy - 8, 12, g_plopen ? VC[2] : TXT, "LIST");
    if (clicked(lx, cy - 16, wl, 32)) { g_plopen = !g_plopen; if (g_plopen) list_follow = 1; click = 0; }
    draw_dice(px + wd / 2, cy, 13.0f); px += wd + gap;
    if (chips) { draw_rpt_chip(px, cy - 11, wc); px += wc + gap; draw_rand_chip(px, cy - 11, wc); px += wc + gap; }
    float air_cx = px + wa / 2; px += wa + gap;
    float fold_cx = px + wb / 2; px += wb + gap;
    float hash_cx = px + wb / 2;
    draw_import_btn(hash_cx, cy, 14, 1);
    draw_import_btn(fold_cx, cy, 14, 0);
    draw_apple_corner(air_cx, cy, 18);
#else
    (void)W; (void)H;
#endif
}
static void draw_ui_duo(float W, float H) {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    const float M = 10, BAR = 64;
    float pw = W / 2, Hc = H - BAR - M;                 /* the two pages touch (the fold lies between them); the wide bar below them */
    g_ox = 0;
    draw_ui_portrait(pw, Hc);                           /* left page: everything but the pattern, the bar and the buttons (the visualisation shows scopes, orb or voxel) */
    float ox = pw, mx0 = mx;
    int cl0 = clickx, rcl0 = rclickx;
    g_ox = ox; mx -= ox; clickx -= (int)ox; rclickx -= (int)ox;     /* the right page works in its own coordinates */
    card_r(0, M, pw - M, Hc - 2 * M, 30.0f);            /* the pattern card starts at the page edge: the distance to the left cards is the normal 10; the top right corner follows the display */
    draw_pattern(0, M, pw - M, Hc - 2 * M);               /* the whole card: time and Wi-Fi lie over its top right corner, so the number bar and the rows start below them (draw_pattern) */
    g_ox = 0; mx = mx0; clickx = cl0; rclickx = rcl0;
    draw_duo_bar(W, H);
#else
    draw_ui_portrait(W, H);
#endif
}
static Uint64 g_draw_t0; static float g_draw_ms;                          /* CPU time of the frame (building the picture), shown by draw_fps */
static float g_tvi_l, g_tvi_t, g_tvi_r, g_tvi_b; static int tv_inset_px[4];     /* Apple TV: the free margin around the cards (view units / pixels); the background fills the whole screen */
#if defined(__APPLE__) && TARGET_OS_TV
/* Apple TV: locked frame rate by an adaptive render size (same method as in ngSid). The picture is rendered at the native size of the screen (4K when the Apple TV is set to 4K),
 * at the middle step or at 1920 wide, whichever the GPU keeps at the refresh rate of the screen: the GPU time of the frames is averaged over a second; more than 80 percent of a
 * frame budget steps down at once, less than 70 percent (predicted for the next step from the pixel count) four seconds in a row steps up. Starts at the lowest step. */
static float tv_fps, tv_slowest, tv_cpu, tv_gpu; static int tv_w, tv_h, tv_hz;       /* the last second, for the counter */
static void tv_adapt(SDL_Window *wn, int fw, int fh) {
    static Uint64 last; static double acc, worst, cpu, gpu; static int n, good, lvl = -1, nlv, fixed, refresh; static float lv[3];
    if (lvl < 0) {
        int nw = 0, nh = 0; gfx_native_size(wn, &nw, &nh);
        float lo = nw > 1920 ? 1920.0f / (float)nw : 1.0f;
        lv[0] = lo; nlv = 1; if (lo < 1.0f) { lv[1] = (lo + 1.0f) / 2; lv[2] = 1.0f; nlv = 3; }
        lvl = 0; gfx_set_render_scale(lv[0]); refresh = gfx_refresh_hz(wn);
        const char *fx = getenv("NGPLAYER_TEST_SCALE");                  /* test aid: a fixed render scale (1 = native), no adaptation */
        if (fx) { fixed = 1; gfx_set_render_scale((float)atof(fx)); }
    }
    (void)fh;
    Uint64 t = SDL_GetPerformanceCounter();
    if (last) {
        double dt = (double)(t - last) / (double)SDL_GetPerformanceFrequency();
        acc += dt; n++; cpu += g_draw_ms; gpu += gfx_last_gpu_ms(); if (dt > worst) worst = dt;
        if (acc >= 1.0) {
            double g = gpu / n; tv_fps = (float)(n / acc); tv_slowest = (float)(worst * 1000.0); tv_cpu = (float)(cpu / n); tv_gpu = (float)g; tv_w = fw; tv_h = fh;
            refresh = gfx_refresh_hz(wn); tv_hz = refresh;                              /* the screen can be switched while the app runs (50 / 60 Hz) */
            const double budget = 1000.0 / (double)(refresh > 0 ? refresh : 60);
            if (fixed) { /* no adaptation */ }
            else if (g > 0.80 * budget && lvl > 0) { lvl--; gfx_set_render_scale(lv[lvl]); good = 0; }
            else if (lvl + 1 < nlv && tv_fps > (float)refresh - 1.5f && g * (double)(lv[lvl + 1] / lv[lvl]) * (double)(lv[lvl + 1] / lv[lvl]) < 0.70 * budget) { if (++good >= 4) { lvl++; gfx_set_render_scale(lv[lvl]); good = 0; } }
            else good = 0;
            acc = 0; n = 0; worst = 0; cpu = 0; gpu = 0;
        }
    }
    last = t;
}
/* the counter: compiled in only for TestFlight test builds (NG_FPS_COUNTER); an App Store build has none at all */
static void draw_fps(float W, float H) {
    static int on = -1;
    if (on < 0) {
        on = 0;
#ifdef NG_FPS_COUNTER
        on = getenv("NGPLAYER_TEST_FPS") != NULL || ios_is_testflight();
#endif
    }
    if (!on || tv_w <= 0) return;
    char txt[96];
    snprintf(txt, sizeof txt, "%.0f/%d fps  slowest %.0f ms  cpu %.1f  gpu %.1f  %dx%d", tv_fps, tv_hz, tv_slowest, tv_cpu, tv_gpu, tv_w, tv_h);
    text_right(W - 12, H - 13, 10, alpha(DIM, 0.85f), txt);          /* in the free margin below the cards */
}
#endif
#if defined(__APPLE__) && TARGET_OS_TV
/* Apple TV: the loaded modules on the left, the current one marked (Up / Down move through them, hold Select to remove the marked one) */
static float tv_list_scroll;
static void draw_playlist_tv(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    text(x + 18, y + 16, 15, TXT, tv_fav_mode ? "FAVORITES" : "PLAYLIST");
    char cnt[16]; snprintf(cnt, sizeof cnt, "%d", tv_fav_mode ? g_nfav : npl); text_right(x + w - 18, y + 16, 15, DIM, cnt);
    float ry = y + 52, rh = 34, area = h - 52 - 12;
    if (tv_fav_mode) {                                                        /* the favorites: Select loads the marked one */
        if (g_nfav <= 0) { text(x + 18, ry + 6, 14, DIM, "No favorites yet"); text(x + 18, ry + 30, 12, FAINT, "Hold Select on a module: Add to favorites"); return; }
        int vis = (int)(area / rh); if (vis < 1) vis = 1; rh = area / (float)vis;
        static float fs; float maxs = g_nfav > vis ? (float)(g_nfav - vis) : 0;
        if ((float)tv_fav_sel < fs) fs = (float)tv_fav_sel; if ((float)tv_fav_sel > fs + (float)vis - 1) fs = (float)(tv_fav_sel - vis + 1);
        if (fs > maxs) fs = maxs; if (fs < 0) fs = 0;
        for (int n = 0, i0 = (int)fs; n < vis && i0 + n < g_nfav; n++) {
            int i = i0 + n; float yy = ry + (float)n * rh;
            if (i == tv_fav_sel) { rrect(x + 8, yy, w - 16, rh - 2, 8, alpha(VC[0], 0.30f)); rect(x + 8, yy + 4, 3, rh - 10, VC[0]); }
            char lb[128]; snprintf(lb, sizeof lb, "%s", g_fav[i].title); fit_text(lb, w - 52, 15);
            text(x + 22, yy + (rh - 15) / 2 - 2, 15, i == tv_fav_sel ? TXT : DIM, lb);
        }
        return;
    }
    if (npl <= 0) { text(x + 18, ry + 6, 14, DIM, "Select draws a module"); text(x + 18, ry + 30, 12, FAINT, "Hold Select for the menu"); return; }
    int vis = (int)(area / rh); if (vis < 1) vis = 1;
    rh = area / (float)vis;
    float maxs = npl > vis ? (float)(npl - vis) : 0;
    if (cur >= 0) { if ((float)cur < tv_list_scroll) tv_list_scroll = (float)cur; if ((float)cur > tv_list_scroll + (float)vis - 1) tv_list_scroll = (float)(cur - vis + 1); }
    if (tv_list_scroll > maxs) tv_list_scroll = maxs; if (tv_list_scroll < 0) tv_list_scroll = 0;
    int i0 = (int)tv_list_scroll;
    for (int n = 0; n < vis && i0 + n < npl; n++) {
        int i = i0 + n; float yy = ry + (float)n * rh;
        if (i == cur) { rrect(x + 8, yy, w - 16, rh - 2, 8, alpha(VC[0], 0.30f)); rect(x + 8, yy + 4, 3, rh - 10, VC[0]); }
        char lb[128]; snprintf(lb, sizeof lb, "%s", pl[i].label); fit_text(lb, w - 52, 15);
        text(x + 22, yy + (rh - 15) / 2 - 2, 15, i == cur ? TXT : DIM, lb);
        if (fav_find_entry(i) >= 0) text_right(x + w - 20, yy + (rh - 15) / 2 - 2, 15, WARN, "*");     /* a favorite */
    }
    if (npl > vis) {   /* scrollbar */
        float th = area * (float)vis / (float)npl; if (th < 24) th = 24;
        float ty = ry + (area - th) * (maxs > 0 ? tv_list_scroll / maxs : 0);
        rrect(x + w - 8, ty, 3, th, 1.5f, alpha(DIM, 0.5f));
    }
}

static void tv_ctx_draw(float W, float H) {                                  /* the menu (Select held): a panel in the middle, the chosen row marked */
    if (!tv_ctx_open) return;
    static const char *const nm[8] = { "", "Add to favorites", "Remove from favorites", "Show favorites", "Show the loaded modules", "Remove from the list", "Cancel", "" };
    float rh = 54, pw = 560, ph = 24 + (float)tv_ctx_n * rh + 24, px = (W - pw) / 2, py = (H - ph) / 2;
    rect(0, 0, W, H, alpha(BG0, 0.55f));
    rrect(px - 1, py - 1, pw + 2, ph + 2, 15, alpha(EDGE, 0.9f)); rrect(px, py, pw, ph, 14, CARDHI);
    for (int j = 0; j < tv_ctx_n; j++) {
        float yy = py + 24 + (float)j * rh;
        if (j == tv_ctx_sel) rrect(px + 10, yy, pw - 20, rh - 6, 9, alpha(VC[0], 0.30f));
        text(px + 34, yy + (rh - 6 - 22) / 2, 22, tv_ctx_it[j] == TVC_REMOVE ? (j == tv_ctx_sel ? WARN : alpha(WARN, 0.8f)) : (j == tv_ctx_sel ? TXT : DIM), tv_ctx_it[j] == TVC_ATMOS ? (ios_atmos_active() ? "Switch to stereo" : "Switch to surround") : nm[tv_ctx_it[j]]);
    }
}
#endif
static void draw_ui(double t) {
    (void)t;
    float W = view_w, H = view_h;
    rect_grad(0, 0, W, H, BG1, BG0);
    float act = (g_song && !g_paused && !g_ended) ? 1.0f : 0.0f;
    glow_l += (act * (0.3f + vu[0]) - glow_l) * 0.12f;
    glow_r += (act * (0.3f + vu[1]) - glow_r) * 0.12f;
    if (!g_mobile) {                       /* grosse Leuchtflecken kosten viel Fuellrate: auf dem Handy weglassen */
        set_additive(1);
        blob(W * 0.25f, -30, 380, alpha(VC[0], 0.06f + 0.05f * glow_l));
        blob(W * 0.60f, -60, 420, alpha(VC[1], 0.05f + 0.05f * glow_r));
        blob(W * 0.92f, H * 0.9f, 380, alpha(VC[2], 0.04f + 0.03f * (glow_l + glow_r)));
        set_additive(0);
    }

    if (g_duo) { draw_ui_duo(W, H); return; }
#if defined(__APPLE__) && TARGET_OS_TV
    {   /* Apple TV: the background fills the whole screen, the cards keep the small free margin (g_tvi_*) */
        float vw0 = view_w, vh0 = view_h, aw = W - g_tvi_l - g_tvi_r, ah = H - g_tvi_t - g_tvi_b, lw = floorf(aw * 0.30f), M = 10;
        g_ox = g_tvi_l; g_oy = g_tvi_t; view_w = lw; view_h = ah;
        draw_playlist_tv(M, M, lw - M, ah - 2 * M);                             /* left: the loaded modules, same height as the cards on the right */
        g_ox = g_tvi_l + lw; view_w = aw - lw; view_h = ah + M;
        draw_ui_portrait(aw - lw, ah + M);                                      /* right: the player (the phone layout keeps one margin above the end of its height, so the bottom edges line up with the list) */
        g_ox = 0; g_oy = 0; view_w = vw0; view_h = vh0;
        tv_ctx_draw(W, H);
        draw_fps(W, H);
        return;
    }
#endif
    if (g_portrait) { draw_ui_portrait(W, H); return; }
    const float M = 16, SB = 288, BOT = 64;
    /* ---------------- Playlist */
    {
        float x = M, y = M, w = SB, h = H - 2 * M;
        card(x, y, w, h, 0);
        text(x + 18, y + 14, 13, TXT, "PLAYLIST");
        char cnt[32]; snprintf(cnt, sizeof cnt, "%d", npl);
        text_right(x + w - 18, y + 14, 13, DIM, cnt);
#if NG_TOUCHOS
        draw_import_btn(x + w - 62, y + 21, 12, 1);       /* iPad: open files, Mod Archive ID, in the head of the list */
        draw_import_btn(x + w - 92, y + 21, 12, 0);
#endif
        pl_build_vis();
        if (npl || g_nfav) pl_tabs(x, y + 40, w, 0, 0);
        float fb = g_pltab == 2 && g_nfav > 0 && g_favfilt ? 30.0f : 0.0f;       /* the chip of the file format filter above the favorites */
        float ry = y + (npl || g_nfav ? 76 : 44) + fb, rh = 28, area = h - (npl || g_nfav ? 76 : 44) - 66 - fb;
        int tapA = 0;
        if (g_mobile) {                      /* touch: the same swipe and drag as in the phone list; a tap is the lifted finger */
            static int apd, amoved; static float apy0, als0;
            if (mouse_down && mx >= x && mx < x + w && my >= ry - 4 && my < y + h || apd && mouse_down) {
                if (!apd) { apd = 1; apy0 = my; sw_px0 = mx; als0 = list_scroll; amoved = 0; sw_axis = 0; ls_press(); }
                if (sw_axis == 0) { float ddx = mx - sw_px0, ddy = my - apy0; if (fabsf(ddx) > 8 && fabsf(ddx) > fabsf(ddy)) sw_axis = 1; else if (fabsf(ddy) > 8) { sw_axis = 2; apy0 = my; als0 = list_scroll; } }      /* (no jump by the slop) */
                if (sw_axis) amoved = 1;
                if (sw_axis == 2 && sw_idx >= 0) sw_close();
            } else if (apd) { apd = 0; if (sw_axis == 1) sw_release(); else if (!amoved && !ls_stopper && !lp_swallow) tapA = 1; lp_swallow = 0; sw_axis = 0; }
            sw_apy0 = apy0;
            int vr = (int)(area / rh); ls_physics(apd, apd && sw_axis == 2, als0 + (apy0 - my) / rh, rh, vr, nvis > vr ? nvis - vr : 0);
        }
        int vis_rows = (int)(area / rh), maxscroll = nvis > vis_rows ? nvis - vis_rows : 0;
        if (list_follow && cvis >= 0) {
            if (cvis < list_scroll) list_scroll = (float)cvis;
            if (cvis >= list_scroll + vis_rows) list_scroll = (float)(cvis - vis_rows + 1);
            list_follow = 0;
        } else if (list_follow) list_follow = 0;
        if (!g_mobile || (!mouse_down && ls_vel == 0 && !ls_wheel_active())) {                    /* (touch: the rubber band lets it past the ends for a moment) */
            if (list_scroll > maxscroll) list_scroll = (float)maxscroll;
            if (list_scroll < 0) list_scroll = 0;
        }
        int first = (int)floorf(list_scroll);
        float yoff = (list_scroll - (float)first) * rh, ybot = y + h - 62;
        sw_step();
        if (g_pltab == 2) fav_rows(x, ry, w, rh, list_scroll, vis_rows, ybot, g_mobile, tapA);
        if (g_pltab != 2) { flush(); gfx_set_clip(x, ry - 2, w, ybot - (ry - 2)); }
        if (my < ry - 2 || my >= ybot) tapA = 0;
        for (int r = 0; g_pltab != 2 && r < vis_rows + 2 && first + r < nvis; r++) {
            if (first + r < 0) continue;
            int i = pl_vis[first + r];
            float yy = ry + r * rh - yoff;
            if (yy >= ybot) break;
            int isc = i == cur, hv = !g_mobile && hit(x + 8, yy, w - 16, rh);
            float ox = 0;
            if (g_mobile) {
                if (sw_axis == 1 && sw_px0 >= x + 8 && sw_px0 < x + w - 8 && sw_apy0 >= yy && sw_apy0 < yy + rh) sw_drag_row(i, w - 16, pl[i].ma_id ? 2 : 1);
                sw_draw(i, x + 8, w - 16, yy, rh - 2);
                ox = i == sw_idx ? sw_off : 0;
            }
            float ol = ox < 0 ? ox : 0, orr = ox > 0 ? ox : 0;      /* swiped left: the row gets shorter, swiped right: it slides */
            if (isc) {
                rrect(x + 8 + orr, yy, w - 16 + ol, rh - 2, 8, alpha(VC[0], 0.16f));
                rrect(x + 8 + orr, yy + 5, 3, rh - 12, 1.5f, VC[0]);
            } else if (hv) rrect(x + 8, yy, w - 16, rh - 2, 8, alpha(EDGE, 0.25f));
            char lab[160], tg[24]; list_label(lab, sizeof lab, tg, sizeof tg, &pl[i]);
            float tx = x + 20 + orr;
            tx += draw_fmt_badge(tx, yy + 6, &pl[i], isc);      /* file format in its own colour */
            float tgw = tg[0] ? text_width(tg, 14) : 0;
            /* the title gets all the room: the #ID is flush right, and while the pointer is over a desktop row the x takes the place of the ID (touch: swipe the row instead) */
            marquee_fit(lab, w - 36 + ol - (tg[0] ? 10 : 0) - (tx - (x + 20 + orr)) - tgw, 14, isc ? 0 : 1, i, isc || hv);
            text(tx, yy + 5, 14, isc ? TXT : DIM, lab);
            if (tg[0] && !hv) text_right(x + w - 16 + ox, yy + 5, 14, VC[1], tg);      /* #ID */
            int xhv = hit(x + w - 38, yy + 2, 26, rh - 6);
            if (!g_mobile) {
                if (hv) {               /* the buttons sit on their own background (the title may reach under them) */
                    rrect(x + w - 46, yy + 1, 36, rh - 4, 8, CARD); rrect(x + w - 46, yy + 1, 36, rh - 4, 8, isc ? alpha(VC[0], 0.16f) : alpha(EDGE, 0.25f));
                    if (xhv) rrect(x + w - 38, yy + 3, 26, rh - 8, 6, alpha(WARN, 0.22f));
                    text(x + w - 31, yy + 5, 15, xhv ? WARN : alpha(WARN, 0.55f), "\xd7");
                }
                if (hv && xhv && click && clickx >= x + w - 38 && clickx < x + w - 12 && clicky >= yy && clicky < yy + rh) { pl_remove(i); click = 0; break; }
            }
            if (rclick && rclickx >= x + 8 && rclickx < x + w - 8 && rclicky >= yy && rclicky < yy + rh) {
                ctx_idx = i; rclick = 0;
                ctx_x = (float)rclickx; ctx_y = (float)rclicky;
                if (ctx_x + CTX_W > view_w - 4) ctx_x = view_w - 4 - CTX_W;
                if (ctx_y + CTX_H(i) > view_h - 4) ctx_y = view_h - 4 - CTX_H(i);
            }
            if (g_mobile) {
                if (tapA && mx >= x + 8 && mx < x + w - 8 && my >= yy && my < yy + rh) { if (sw_tap(i, x + 8, w - 16)) tapA = 0; else { play_index(i); tapA = 0; } }
            } else if (clicked(x + 8, yy, w - 16, rh)) { play_index(i); click = 0; }
        }
        flush(); gfx_set_clip(0, 0, 0, 0);
        draw_rpt_chip(x + 18, y + h - 44, 38);                       /* RPT and RND flush left, the bigger dice on the right */
        draw_rand_chip(x + 18 + 38 + 6, y + h - 44, 38);
        draw_dice(x + w - 50, y + h - 38, 18.0f);
        if (npl && !nvis && g_pltab != 2) text(x + 18, ry + 6, 13, FAINT, g_pltab ? "Nothing loaded from The Mod Archive yet." : "No local files.");
        if (!npl && !(g_pltab == 2 && g_nfav > 0)) {        /* (not behind the favorites) */
            text(x + 18, y + 60, 14, DIM, "No files.");
            {   /* word-wrapped format list: the sidebar can be narrow */
                const char *fl = "MOD, S3M, STM, PTM, ULT, 669, MTM, MED, PSM, FAR, MDL, XM, IT, DMF or TFMX";
                float ly = y + 84, maxw = w - 36;
                char ln[160]; int ll = 0; const char *p = fl;
                while (*p) {
                    const char *e = p; while (*e && *e != ' ') e++;
                    int wl = (int)(e - p);
                    char t[160]; int tl = ll;
                    memcpy(t, ln, (size_t)tl); if (tl && tl + 1 + wl < 158) t[tl++] = ' ';
                    if (tl + wl < 159) memcpy(t + tl, p, (size_t)wl);
                    t[tl + wl < 159 ? tl + wl : 159] = 0;
                    if (ll && text_width(t, 13) > maxw) { ln[ll] = 0; text(x + 18, ly, 13, FAINT, ln); ly += 18; ll = 0; if (wl < 158) { memcpy(ln, p, (size_t)wl); ll = wl; } }
                    else { memcpy(ln, t, (size_t)strlen(t)); ll = (int)strlen(t); }
                    p = *e ? e + 1 : e;
                }
                if (ll) { ln[ll] = 0; text(x + 18, ly, 13, FAINT, ln); ly += 18; }
                text(x + 18, ly + 2, 13, FAINT, "drop them on the window.");
            }
        }
    }

    float ax = M + SB + M, aw = W - ax - M;

    /* ---------------- Kopf */
    float hy = M, hh = 94, bw = 270, haw = aw - bw - M;
    card(ax, hy, haw, hh, 0);
    card(ax + haw + M, hy, bw, hh, 0);
    logo_waves(ax + haw + M, hy, bw, hh);
    draw_logo(ax + haw + M + 18, hy + 19, 56);
    text(ax + haw + M + 88, hy + 22, 28, TXT, "ngPlayer");
    text(ax + haw + M + 89, hy + 56, 12, DIM, TAGLINE);
    {   /* the internal version, small at the bottom right of the logo box: only in builds from the repository (v2.8.0-12-g699e5af, -dirty); a release shows just the seal */
        static int dev = -1; if (dev < 0) dev = strstr(NGPLAYER_VERSION, "-g") || strstr(NGPLAYER_VERSION, "dirty") || !strcmp(NGPLAYER_VERSION, "dev");
        if (dev) text_right(ax + haw + M + bw - 12, hy + hh - 20, 10, alpha(FAINT, 0.9f), NGPLAYER_VERSION);
    }
#ifdef __APPLE__
    draw_apple_corner(ax + haw + M + bw - 24, hy + 26, 20);
#else
    draw_seal(ax + haw + M + bw - 12, hy + 14, 24, SEAL_TEXT);
#endif
    {
        char title[160], sub[200];
        if (g_song) {
            const char *tt = real_title(song_title(g_song));
            snprintf(title, sizeof title, "%s", tt[0] ? tt : cur_name(""));
            header_sub(sub, sizeof sub);
        } else {
            snprintf(title, sizeof title, "ngPlayer");
            snprintf(sub, sizeof sub, TAGLINE);
        }
        float chh = hh - 14, chw = chips_width(chh);      /* Soundchip-Grafik zwischen Titel und Zeit */
        float tmax = haw - 200 - (chw > 0 ? chw + 20 : 0) - (g_song ? 30 : 0);
        float tsize = 22;
        while (tsize > 15 && text_width(title, tsize) > tmax) tsize -= 1;
        fit_text(title, tmax, tsize);
        text(ax + 22, hy + 10, tsize, TXT, title);
        fit_text(sub, tmax, 14);
        if (!g_error[0]) text(ax + 22, hy + 14 + tsize + 2, 14, DIM, sub);
        float bend = ax + 22;                              /* right end of the badges, for centring the card */
        if (g_song) {
            float cx = ax + 22, cy = hy + hh - 30;
            char b[48];
            cx += chip(cx, cy, song_format(g_song), VC[0], 1);
            snprintf(b, sizeof b, "%d CHANNELS", song_channels(g_song));
            cx += chip(cx, cy, b, VC[2], 1);
            snprintf(b, sizeof b, song_is_midi(g_song) ? "%d BARS" : "%d ORDERS", song_norders(g_song));
            cx += chip(cx, cy, b, DIM, 0);
            if (song_is_midi(g_song)) { int known; const char *st = song_midi_standard(g_song, &known); cx += chip(cx, cy, st, !strcmp(st, "MT-32") ? WARN : VC[1], known); }        /* what the file was written for (the MT-32 in orange: the SoundFont plays it as General MIDI) */
            int pf = song_paula_filter(g_song);
            if (pf >= 0) cx += chip(cx, cy, "PAULA-FILTER", pf ? VC[1] : DIM, pf);
            if (song_subsongs(g_song) > 1) { char sb[24]; snprintf(sb, sizeof sb, "SONG %d/%d", song_subsong(g_song) + 1, song_subsongs(g_song)); cx += chip(cx, cy, sb, VC[2], 1); }
            bend = cx;
        }
        if (g_error[0]) text(ax + 22, hy + 14 + tsize + 2, 13, WARN, g_error);
        char tb[32];
        mmss(tb, sizeof tb, (double)g_frames / g_rate);
        text_right(ax + haw - 22, hy + 10, 34, TXT, tb);
        float rw = text_width(tb, 34);                     /* width of the right column (time, order), for centring the card */
        if (g_song) {
            int o = g_view_valid ? g_view.order : -1;
            if (o >= 0) {
                char ob[48]; snprintf(ob, sizeof ob, song_is_midi(g_song) ? "BAR %d / %d" : "ORDER %d / %d", o + 1, song_norders(g_song));
                text_right(ax + haw - 22, hy + 48, 14, VC[0], ob);
                if (text_width(ob, 14) > rw) rw = text_width(ob, 14);
            }
            if (g_paused) text_right(ax + haw - 22, hy + 66, 12, VC[2], "PAUSE");
            else if (g_ended) text_right(ax + haw - 22, hy + 66, 12, DIM, "ENDE");
        }
        if (chw > 0) {                                     /* the sound card sits in the middle between the title / badges and the time */
            float tl = ax + 22 + fmaxf(text_width(title, tsize), text_width(sub, 14)), tr = ax + haw - 22 - rw;
            if (bend > tl) tl = bend;
            float x0 = 0.5f * (tl + tr) - chw / 2;
            if (x0 < tl + 8) x0 = tl + 8;
            { static const float lift[11] = { 0.0f, 0.05f, 0.03f, 0.08f, 0.07f, 0.0f, 0.0f, 0.0f, 0.05f, 0.0f, 0.0f }; draw_chips(x0, hy + 7 - lift[chip_kind()] * chh, chh); }   /* the card model sits low in its texture: lifted so it stays inside the box with room above */
        }
    }

    /* ---------------- Mitte (Platzhalter: Oszilloskop) und Spektrum/Pegel */
    float by = H - M - BOT, sh = 124, sy = by - M - sh;
    float cy0 = hy + hh + M;
    float oh = g_song ? overview_height(song_channels(g_song) > 64 ? 64 : song_channels(g_song)) : 60.0f;
    float avail = sy - M - cy0;
    int nosp = 0;
    if (g_song && ((song_channels(g_song) > 8 && avail - oh - M < 190) || (song_channels(g_song) > 32 && !NG_TV && !(g_mobile && W >= H * 1.7f)))) {      /* (not on a phone held sideways: touch and a wide screen) */      /* many voices and the height runs out (more than 32: always): drop spectrum and level, the room goes to channels + pattern */
        nosp = 1; sh = 0; sy = by; avail = sy - M - cy0;
    }
    if (avail - oh - M < 190) oh = avail - M - 190;
    if (!view_ok(g_vmode)) g_vmode = 0;                      /* the mixer tab of a MIDI file: another file has none */
    view_update();
    overview_update((float)g_dt);
    draw_overview(ax, cy0, aw, oh);
    if (g_vmode == 1) draw_orb(ax, cy0 + oh + M, aw, avail - oh - M);
    else if (g_vmode == 3) draw_scopes(ax, cy0 + oh + M, aw, avail - oh - M);
    else if (g_vmode == 2) draw_voxel(ax, cy0 + oh + M, aw, avail - oh - M);
    else if (g_vmode == 4) draw_info_tv(ax, cy0 + oh + M, aw, avail - oh - M);
    else if (g_vmode == 5) draw_mixer(ax, cy0 + oh + M, aw, avail - oh - M);
    else draw_pattern(ax, cy0 + oh + M, aw, avail - oh - M);
    if (g_song) g_decimal = (!strcmp(song_format(g_song), "S3M") || !strcmp(song_format(g_song), "STM") || !strcmp(song_format(g_song), "PTM") || !strcmp(song_format(g_song), "ULT") || !strcmp(song_format(g_song), "669") || !strcmp(song_format(g_song), "MED") || !strcmp(song_format(g_song), "PSM") || !strcmp(song_format(g_song), "IT") || !strcmp(song_format(g_song), "AMD") || !strcmp(song_format(g_song), "RAD"));
    float vuw = 300, spw = aw - vuw - M;
    if (!nosp) { draw_spectrum(ax, sy, spw, sh); draw_level(ax + spw + M, sy, vuw, sh); }

    /* ---------------- Transport */
    {
        float bx = ax, bw = aw;
#if defined(__APPLE__) && TARGET_OS_OSX
        bw = aw - 56;                                                 /* the Mac: room right of the bar for the AirPlay symbol (the native button over the window, macos_glue.m) */
        { g_ap_x = bx + bw + 28; g_ap_y = by + BOT / 2; g_ap_r = 16; g_ap_seen = 1; }
#endif
        card(bx, by, bw, BOT, 0);
        float cy = by + BOT / 2, r = 20;
        float bxs[3] = { bx + 22, bx + 74, bx + 126 };
        for (int i = 0; i < 3; i++) {
            float x = bxs[i];
            int hv = hit(x, cy - r, 2 * r, 2 * r);
            rrect(x, cy - r, 2 * r, 2 * r, r, alpha(hv ? VC[0] : EDGE, hv ? 0.30f : 0.35f));
            col ic = hv ? TXT : DIM;
            float ccx = x + r, ccy = cy;
            if (i == 0) { tri(ccx + 6, ccy - 8, ccx + 6, ccy + 8, ccx - 6, ccy, ic); rect(ccx - 9, ccy - 8, 3, 16, ic); }
            else if (i == 1) {
                if (g_paused || g_ended) tri(ccx - 6, ccy - 9, ccx - 6, ccy + 9, ccx + 9, ccy, ic);
                else { rect(ccx - 7, ccy - 8, 5, 16, ic); rect(ccx + 2, ccy - 8, 5, 16, ic); }
            } else { tri(ccx - 6, ccy - 8, ccx - 6, ccy + 8, ccx + 6, ccy, ic); rect(ccx + 6, ccy - 8, 3, 16, ic); }
            if (clicked(x, cy - r, 2 * r, 2 * r)) {
                if (i == 0) next_user(-1);
                else if (i == 2) next_user(1);
                else if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); }
                else g_paused = !g_paused;
                click = 0;
            }
        }
#if defined(__APPLE__) && TARGET_OS_IPHONE && !TARGET_OS_TV
        draw_surround_btn(bx + bw - 34, cy, 17);                  /* sideways: the Surround button at the right end of the bar (no volume slider on iOS) */
#endif
        float vx = bx + bw - 250, vw = 200;
        const float sgx = vx - 44 - 16 - 96;              /* the Setup button (Linux): left of the VOL label */
        float hmax = ((NG_HWMIDI ? sgx - 12 : vx - 56)) - (bx + 190);        /* free room for the hints, left of the VOL label (and the Setup button) */
        {
            char l1[160] = "Space pause  \xb7  Left/Right seek  \xb7  Ctrl+Left/Right subsong  \xb7  Up/Down track  \xb7  Shift+arrows channels", l2[160];
            if (g_song && song_is_midi(g_song)) {
#if NG_HWMIDI
                snprintf(l1, sizeof l1, "Space pause  \xb7  Left/Right \xb1" "10 s  \xb7  Up/Down track  \xb7  M MIDI setup  \xb7  H %s", midi_hardware_on() ? "SoundFont" : "hardware");
#else
                snprintf(l1, sizeof l1, "Space pause  \xb7  Left/Right \xb1" "10 s  \xb7  Up/Down track");        /* no MIDI hardware output here (web) */
#endif
            }
#ifdef __EMSCRIPTEN__
            snprintf(l2, sizeof l2, "O Mod Archive  \xb7  V view  \xb7  R restart  \xb7  F fullscreen  \xb7  F5/F6 A/V sync %.0f ms", g_lag_ms);
#else
            snprintf(l2, sizeof l2, "O Mod Archive  \xb7  V view  \xb7  R restart  \xb7  F fullscreen  \xb7  F5/F6 A/V sync %.0f ms  \xb7  Esc quit", g_lag_ms);
#endif
            fit_text(l1, hmax, 12); fit_text(l2, hmax, 12);
            text(bx + 190, cy - 20, 12, FAINT, l1);
            text(bx + 190, cy + 2, 12, FAINT, l2);
        }
#if !NG_TOUCHOS                /* no volume slider on iOS: the device has its buttons */
        draw_setup_button(sgx, cy, 1);
        text(vx - 44, cy - 8, 12, DIM, "VOL");
        rrect(vx, cy - 3, vw, 6, 3, alpha(FAINT, 0.35f));
        rrect(vx, cy - 3, 6 + (vw - 6) * g_vol, 6, 3, VC[0]);
        float kx = vx + 3 + (vw - 6) * g_vol;
        rrect(kx - 8, cy - 8, 16, 16, 8, TXT);
        if (!mouse_down) vol_drag = 0;
        else if (hit(vx - 10, cy - 14, vw + 20, 28) || (click && clicked(vx - 10, cy - 14, vw + 20, 28))) vol_drag = 1;
        if (vol_drag) {                                   /* once on the slider, the finger stays on it, also far above or below, until it is lifted */
            g_vol = (mx - vx - 3) / (vw - 6);
            if (g_vol < 0) g_vol = 0;
            if (g_vol > 1) g_vol = 1;
        }
#endif
    }
}


/* ================================================================== Hochformat (Handy)
 * Virtuelle Breite 440: Kopf, Kanaluebersicht, Pattern/Orb, Spektrum + Pegel, Transport mit LIST-Knopf.
 * Die Playlist erscheint als Overlay (Tippen waehlt, Ziehen scrollt). */
static void draw_playlist_overlay(float x, float y, float w, float h) {
    static int pd, moved, was_open;
    static float py0, ls0;
    const float rh = 34;
    if (!was_open) { list_follow = 1; }
    was_open = 1;
    card(x, y, w, h, 0);
    text(x + 16, y + 14, 13, TXT, "PLAYLIST");
    char cnt[32]; snprintf(cnt, sizeof cnt, "%d", npl);
    text(x + 16 + text_width("PLAYLIST", 13) + 12, y + 14, 13, DIM, cnt);
    int tap = 0;
    if (mouse_down) {
        if (!pd) { pd = 1; py0 = my; sw_px0 = mx; ls0 = list_scroll; moved = 0; sw_axis = 0; ls_press(); }
        if (sw_axis == 0) { float ddx = mx - sw_px0, ddy = my - py0; if (fabsf(ddx) > 8 && fabsf(ddx) > fabsf(ddy)) sw_axis = 1; else if (fabsf(ddy) > 8) { sw_axis = 2; py0 = my; ls0 = list_scroll; } }      /* (no jump by the slop) */
        if (sw_axis) moved = 1;
        if (sw_axis == 2 && sw_idx >= 0) sw_close();
    } else if (pd) { pd = 0; if (sw_axis == 1) sw_release(); else if (!moved && !ls_stopper && !lp_swallow) tap = 1; lp_swallow = 0; sw_axis = 0; }
    const float wh = w - g_sa_r;                                  /* the closed Duo: CLOSE and the tabs stay left of the status column (clock, Wi-Fi), the rows below it use the whole width */
    float cbx = x + wh - 92, cby = y + 8;
    int hvc = hit(cbx, cby, 78, 28);
    rrect(cbx, cby, 78, 28, 8, alpha(hvc ? VC[0] : EDGE, 0.35f));
    text(cbx + (78 - text_width("CLOSE", 12)) / 2, cby + 7, 12, TXT, "CLOSE");
    if (tap && mx >= cbx && mx < cbx + 78 && my >= cby && my < cby + 28) { g_plopen = 0; was_open = 0; return; }
    pl_build_vis();
    if (npl || g_nfav) pl_tabs(x, y + 46, wh, 1, tap);
    float fb = g_pltab == 2 && g_nfav > 0 && g_favfilt ? 30.0f : 0.0f;           /* the chip of the file format filter above the favorites */
    float ry = y + (npl || g_nfav ? 80 : 48) + fb, area = h - (npl || g_nfav ? 80 : 48) - 8 - fb;
    int vis_rows = (int)(area / rh), maxscroll = nvis > vis_rows ? nvis - vis_rows : 0;
    ls_physics(pd, pd && sw_axis == 2, ls0 + (py0 - my) / rh, rh, vis_rows, maxscroll);
    if (list_follow && cvis >= 0) {
        if (cvis < list_scroll) list_scroll = (float)cvis;
        if (cvis >= list_scroll + vis_rows) list_scroll = (float)(cvis - vis_rows + 1);
        list_follow = 0;
    } else if (list_follow) list_follow = 0;
    if (!pd && ls_vel == 0 && !ls_wheel_active()) {                                               /* (the rubber band lets it past the ends for a moment) */
        if (list_scroll > maxscroll) list_scroll = (float)maxscroll;
        if (list_scroll < 0) list_scroll = 0;
    }
    int first = (int)floorf(list_scroll);
    float yoff = (list_scroll - (float)first) * rh, ybot = y + h - 4;
    sw_step();
    if (g_pltab == 2) fav_rows(x, ry, w, rh, list_scroll, vis_rows, ybot, 1, tap);
    if (g_pltab != 2) { flush(); gfx_set_clip(x, ry - 2, w, ybot - (ry - 2)); }
    if (my < ry - 2 || my >= ybot) tap = 0;
    for (int r = 0; g_pltab != 2 && r < vis_rows + 2 && first + r < nvis; r++) {
        if (first + r < 0) continue;
        int i = pl_vis[first + r];
        float yy = ry + r * rh - yoff;
        if (yy >= ybot) break;
        int isc = i == cur;
        float rx = x + 8, rw = w - 16;
        if (pd && sw_axis == 1 && sw_px0 >= rx && sw_px0 < rx + rw && py0 >= yy && py0 < yy + rh) sw_drag_row(i, rw, pl[i].ma_id ? 2 : 1);
        sw_draw(i, rx, rw, yy, rh - 3);
        float ox = i == sw_idx ? sw_off : 0, ol = ox < 0 ? ox : 0, orr = ox > 0 ? ox : 0;      /* swiped left: the row gets shorter, swiped right: it slides */
        if (isc) {
            rrect(rx + orr, yy, rw + ol, rh - 3, 8, alpha(VC[0], 0.16f));
            rrect(rx + orr, yy + 6, 3, rh - 15, 1.5f, VC[0]);
        }
        char lab[160], tg[24]; list_label(lab, sizeof lab, tg, sizeof tg, &pl[i]);
        float tx = x + 20 + orr;
        tx += draw_fmt_badge(tx, yy + 8, &pl[i], isc);          /* file format in its own colour */
        float tgw = tg[0] ? text_width(tg, 14) : 0;
        marquee_fit(lab, w - 40 + ol - (tx - (x + 20 + orr)) - tgw, 14, 0, i, isc);
        text(tx, yy + 8, 14, isc ? TXT : DIM, lab);
        if (tg[0]) text_right(x + w - 20 + ox, yy + 8, 14, VC[1], tg);      /* #ID flush right */
        if (rclick && !moved && rclickx >= x + 8 && rclickx < x + w - 8 && rclicky >= yy && rclicky < yy + rh) {       /* long press: Share/Info (Mod Archive) and Remove (every entry); not while dragging */
            ctx_idx = i; rclick = 0;
            ctx_x = (float)rclickx; ctx_y = (float)rclicky;
            if (ctx_x + CTX_W > view_w - 4) ctx_x = view_w - 4 - CTX_W;
            if (ctx_y + CTX_H(i) > view_h - 4) ctx_y = view_h - 4 - CTX_H(i);
        }
        if (tap && !moved && mx >= rx && mx < rx + rw && my >= yy && my < yy + rh) {
            if (sw_tap(i, rx, rw)) { tap = 0; continue; }
            flush(); gfx_set_clip(0, 0, 0, 0);
            play_index(i); g_plopen = 0; was_open = 0; return;
        }
    }
    flush(); gfx_set_clip(0, 0, 0, 0);
    if (!npl && !(g_pltab == 2 && g_nfav > 0)) text(x + 16, y + 64, 14, DIM, "No files.");
    else if (!nvis && g_pltab != 2) text(x + 16, ry + 6, 13, FAINT, g_pltab ? "Nothing loaded from The Mod Archive yet." : "No local files.");
}

/* ---- Order slider (phone layout): drag the knob to choose an order, the jump happens when the finger lifts (seek_order re-renders the
 * song up to the target, too slow to do on every move); the small buttons at both ends step one order back / forward. ---- */
#define SEEK_ROW 36.0f
static int seek_drag; static int seek_target; static float seek_f;
static void draw_seek_row(float bx, float ty, float bw) {
    int n = song_norders(g_song), curo = g_view_valid ? g_view.order : song_order(g_song);
    if (curo < 0) curo = 0;
    if (curo > n - 1) curo = n - 1;
    float cy = ty + SEEK_ROW / 2 - 3, bwid = 30, x0 = bx + 12 + bwid + 10, x1 = bx + bw - 12 - bwid - 10, tw = x1 - x0;
    for (int i = 0; i < 2; i++) {               /* step buttons: ‹ and › */
        float x = i ? bx + bw - 12 - bwid : bx + 12;
        int hv = hit(x - 4, cy - 17, bwid + 8, 34);
        rrect(x, cy - 13, bwid, 26, 8, alpha(hv ? VC[0] : EDGE, hv ? 0.30f : 0.35f));
        if (i == 0) { tri(x + 18, cy - 6, x + 18, cy + 6, x + 10, cy, hv ? TXT : DIM); }
        else { tri(x + 12, cy - 6, x + 12, cy + 6, x + 20, cy, hv ? TXT : DIM); }
        if (clicked(x - 4, cy - 17, bwid + 8, 34)) { seek_order(curo + (i ? 1 : -1)); click = 0; }
    }
    int over = hit(x0 - 14, cy - 20, tw + 28, 40);
    if (!seek_drag && click && clicked(x0 - 14, cy - 20, tw + 28, 40)) { seek_drag = 1; click = 0; }
    if (seek_drag) {
        if (mouse_down) {
            float f = (mx - x0) / tw; if (f < 0) f = 0; if (f > 1) f = 1;
            seek_f = f; seek_target = (int)(f * (float)n); if (seek_target > n - 1) seek_target = n - 1;
        } else { seek_drag = 0; if (seek_target != curo) seek_order(seek_target); }
    }
    int shown = seek_drag ? seek_target : curo;
    float rf = (g_view_valid && g_view.nrows > 0) ? g_pos / (float)g_view.nrows : 0; if (rf < 0) rf = 0; if (rf > 1) rf = 1;      /* the row in the order: the bar moves smoothly, not order by order */
    float f = seek_drag ? seek_f : (n > 0 ? ((float)curo + rf) / (float)n : 0); if (f > 1) f = 1;
    float kx = x0 + tw * f;
    rrect(x0, cy - 3, tw, 6, 3, alpha(FAINT, 0.35f));
    rrect(x0, cy - 3, 6 + (tw - 6) * f, 6, 3, VC[1]);
    rrect(kx - 10, cy - 10, 20, 20, 10, (seek_drag || over) ? TXT : DIM);
    if (seek_drag) {                            /* the order under the finger, above the knob */
        char lb[24]; snprintf(lb, sizeof lb, "ORD %d", shown + 1);
        float lw = text_width(lb, 12) + 16, lx = kx - lw / 2;
        if (lx < bx + 6) lx = bx + 6;
        if (lx + lw > bx + bw - 6) lx = bx + bw - 6 - lw;
        rrect(lx, cy - 40, lw, 22, 7, alpha(CARDHI, 0.96f));
        text(lx + 8, cy - 36, 12, VC[1], lb);
    }
}

static void draw_ui_portrait(float W, float H) {
    const float M = 10, BOT = (g_duo || NG_TV) ? 0.0f : 64.0f;          /* iPhone Duo opened: the transport bar is the wide one over both pages (draw_duo_bar) */
    const float awf = W - 2 * M - (g_sa_r > 0 ? 8.0f : 0.0f);          /* the width of all the cards; the closed Duo keeps 8 more at the right, clear of the rounded corner of the display */
    float aw = W - g_sa_r - 2 * M;                                         /* the content of the top cards (header, channels) stays left of the status column of the closed Duo; the cards themselves have the full width */
    g_ov_fullw = awf;
    /* ---------------- Kopf */
    float hy = M, hh = 92;
    card_r(M, hy, g_sa_r > 0 ? awf : aw, hh, (g_duo || g_sa_r > 0) ? 30.0f : 14.0f);          /* the Duo (open and closed): the corner follows the rounded corner of the display; closed: the card is as wide as the others, the status column lies over its right end */
    {
        char title[160], sub[200];
        if (g_song) {
            const char *tt = real_title(song_title(g_song));
            snprintf(title, sizeof title, "%s", tt[0] ? tt : cur_name(""));
            header_sub(sub, sizeof sub);
        } else {
            snprintf(title, sizeof title, "ngPlayer");
            snprintf(sub, sizeof sub, TAGLINE);
        }
        float tmax = aw - 32 - 96 - (g_song ? 30 : 0);
        float kcard = fminf(fmaxf(aw / 410.0f, 1.0f), 1.6f);               /* the sound card grows with the width (see below): the room kept for it grows with it (Apple TV: a title of medium length ran under the model) */
        float tsize = 19;
        char t2[160] = "";                                                         /* the second line of a long title (portrait layout: phones, narrow windows) */
        if (text_width(title, 19) > tmax - 70 * kcard) {                      /* a long title leaves no room for the sound card next to the time: two lines, a little smaller and narrower */
            float wmax = tmax - 80 * kcard, ts2 = 16, best = 1e9f;
            int n = (int)strlen(title), cut = -1;
            for (int i = 1; i < n; i++) if (title[i] == ' ') {                  /* the break after which the longer line is the shortest (balanced lines), both lines fit */
                char tmp[160]; memcpy(tmp, title, (size_t)i); tmp[i] = 0;
                float w1 = text_width(tmp, ts2); if (w1 > wmax) break;
                const char *r = title + i; while (*r == ' ') r++;
                float w2 = text_width(r, ts2), w = w1 > w2 ? w1 : w2;
                if (w2 <= wmax && w < best) { best = w; cut = i; }
            }
            if (cut < 0)                                                           /* the rest does not fit anywhere: break where the first line is full (the second is shortened) */
                for (int i = 1; i < n; i++) if (title[i] == ' ') { char tmp[160]; memcpy(tmp, title, (size_t)i); tmp[i] = 0; if (text_width(tmp, ts2) <= wmax) cut = i; else break; }
            if (cut > 0) {
                const char *r = title + cut; while (*r == ' ') r++;
                snprintf(t2, sizeof t2, "%s", r); title[cut] = 0; fit_text(t2, wmax, ts2); tsize = ts2;
            }                                                                      /* no space to break at: one line as before */
        }
        float tw1, tw2 = 0, tline2 = hy + 8 + tsize + 2, ysub = hy + 14 + tsize;
        if (t2[0]) {
            fit_text(title, tmax, tsize);
            text(M + 16, hy + 8, tsize, TXT, title); text(M + 16, tline2, tsize, TXT, t2);
            tw1 = text_width(title, tsize); tw2 = text_width(t2, tsize);
            ysub = tline2 + tsize + 4;
        } else {
            while (tsize > 14 && text_width(title, tsize) > tmax) tsize -= 1;
            fit_text(title, tmax, tsize);
            text(M + 16, hy + 10, tsize, TXT, title);
            tw1 = text_width(title, tsize);
        }
        fit_text(sub, tmax, 13);
        if (g_error[0]) text(M + 16, ysub, 12, WARN, g_error);
        else text(M + 16, ysub, 13, DIM, sub);
        char tb[32];
        mmss(tb, sizeof tb, (double)g_frames / g_rate);
        text_right(M + aw - 16, hy + 10, 28, TXT, tb);
        if (g_song) {
            int o = g_view_valid ? g_view.order : -1;
            if (o >= 0) { char ob[48]; snprintf(ob, sizeof ob, "%d / %d", o + 1, song_norders(g_song)); text_right(M + aw - 16, hy + 44, 13, VC[0], ob); }
            if (g_paused) text_right(M + aw - 16, hy + 62, 12, VC[2], "PAUSE");
            else if (g_ended) text_right(M + aw - 16, hy + 62, 12, DIM, "ENDE");
            float cx = M + 16, cy = hy + hh - 28;
            char b[48];
            cx += chip(cx, cy, song_format(g_song), VC[0], 1);
            snprintf(b, sizeof b, "%d CH", song_channels(g_song));
            cx += chip(cx, cy, b, VC[2], 1);
            if (song_subsongs(g_song) > 1) { snprintf(b, sizeof b, "SONG %d/%d", song_subsong(g_song) + 1, song_subsongs(g_song)); cx += chip(cx, cy, b, VC[2], 1); }
            {   /* the sound card (the turning 3D model), lower right of the title card between the badges and the time column */
                float k = fminf(fmaxf(aw / 410.0f, 1.0f), 1.6f), unit = chips_width(1.0f);              /* both cards get about the same width: the wide Ultrasound is made lower */
                float chh = fminf(54 * k, hh - 14);                                                    /* never higher than the title card allows, however wide the window is */
                if (unit > 0 && unit * chh > 96 * k) chh = 96 * k / unit;
                float chw = chips_width(chh), rightE = M + aw - 60, x0 = rightE - chw;                  /* narrow: may cover part of the time while it turns */
                float tl = M + 16 + fmaxf(fmaxf(tw1, tw2), text_width(sub, 13)), tr = M + aw - 16 - text_width(tb, 28);
                if (cx > tl) tl = cx;
                if (tr - tl >= 40) { x0 = 0.5f * (tl + tr) - chw / 2; if (x0 < tl + 4) x0 = tl + 4; }   /* centred between the title and the time; on a phone it may reach into the time, not into the title */
                else if (x0 < cx + 6) x0 = cx + 6;                                          /* a very long title: lower right, may cover part of the time */
                if (chw > 0 && x0 + chw <= M + aw - 6) { static const float lift[11] = { 0.0f, 0.05f, 0.03f, 0.08f, 0.07f, 0.0f, 0.0f, 0.0f, 0.05f, 0.0f, 0.0f };               /* the same lift per model as in the landscape header */
                    draw_chips(x0, chip_kind() == 0 ? hy + hh / 2 - chh / 2 : hy + (hh - chh) / 2 - lift[chip_kind()] * chh, chh); }   /* centred in the title card at every width */
            }
        }
    }
    /* ---------------- Mitte */
    int nosp = g_song && (song_channels(g_song) > 8 || (H < 760 && !g_duo && !NG_TV));      /* many voices: drop spectrum/level, the room goes to channels + pattern */
    int has_seek = g_song && song_norders(g_song) > 1 && !g_duo && !NG_TV;   /* order slider row above the buttons */
    float botH = BOT + (has_seek ? SEEK_ROW : 0);
    float by = H - M - botH, sh = nosp ? 0 : 96, sy = nosp ? by : by - M - sh, cy0 = hy + hh + M;
    float oh = g_song ? overview_height(song_channels(g_song) > 64 ? 64 : song_channels(g_song)) : 60.0f;
    if (g_song && nosp && song_channels(g_song) >= 36) {   /* 36 voices or more: only the channels are shown, so spectrum and level may stay when the whole list still fits above them */
        float sy2 = by - M - 96.0f;
        if (oh <= sy2 - M - cy0) { nosp = 0; sh = 96; sy = sy2; }
    }
    float avail = sy - M - cy0;
    if (g_song && !nosp && avail - oh - M < 150) { nosp = 1; sh = 0; sy = by; avail = sy - M - cy0; }      /* a short screen (iPad upright): the room is not enough for channels + visualisation + spectrum: the spectrum and level go first (as with many voices), not the visualisation */
    int novis = 0;                                    /* many voices and the height runs out: only the channels, no visualisation, the whole room goes to the list */
    if ((g_song && song_channels(g_song) >= 36 && !NG_TV) || avail - oh - M < 150) { novis = 1; oh = avail; }       /* 36 voices or more: always only the channels */
    if (oh < 40) oh = 40;
#if NG_TOUCHOS
    if (oh < 146 && !g_duo) oh = 146;                 /* room for the AirPlay button and the three buttons below it (open, import, surround) */
#endif
    view_update();
    overview_update((float)g_dt);
    if (g_song) g_decimal = (!strcmp(song_format(g_song), "S3M") || !strcmp(song_format(g_song), "STM") || !strcmp(song_format(g_song), "PTM") || !strcmp(song_format(g_song), "ULT") || !strcmp(song_format(g_song), "669") || !strcmp(song_format(g_song), "MED") || !strcmp(song_format(g_song), "PSM") || !strcmp(song_format(g_song), "IT") || !strcmp(song_format(g_song), "AMD") || !strcmp(song_format(g_song), "RAD"));
    if (g_plopen) {
        draw_playlist_overlay(M, cy0, awf, sy + sh - cy0);  /* the transport bar below (LIST) still gets its click; the whole width (the header row keeps clear of the status column itself) */
    } else {
        draw_overview(M, cy0, aw, oh);
#if defined(__APPLE__) || defined(__ANDROID__)
        if (!g_duo && !NG_TV) {                               /* (the Duo has them in the wide bar) */
        draw_apple_corner(M + aw - 24, cy0 + 24, 18);
#if TARGET_OS_IPHONE || defined(__ANDROID__)
        draw_import_btn(M + aw - 24, cy0 + 60, 14, 0);       /* below the AirPlay button: open files, Mod Archive ID */
        draw_import_btn(M + aw - 24, cy0 + 94, 14, 1);
#if defined(__APPLE__) && !TARGET_OS_TV
        draw_surround_btn(M + aw - 24, cy0 + 128, 14);
#endif
#endif
        }
#else
        draw_seal(M + aw - 12, cy0 + 6, 21, SEAL_TEXT);              /* portrait: on the top-right corner of the channels card */
#endif
        aw = awf;                                                         /* everything below runs over the full width */
        if (!novis) {
            if (!view_ok(g_vmode)) g_vmode = 0;
            if (g_duo && g_vmode == 0) g_vmode = 3;                       /* the pattern is on the right page */
            if (g_vmode == 1) draw_orb(M, cy0 + oh + M, aw, avail - oh - M);
            else if (g_vmode == 3) draw_scopes(M, cy0 + oh + M, aw, avail - oh - M);
            else if (g_vmode == 2) draw_voxel(M, cy0 + oh + M, aw, avail - oh - M);
            else if (g_vmode == 4) draw_info_tv(M, cy0 + oh + M, aw, avail - oh - M);
            else if (g_vmode == 5) draw_mixer(M, cy0 + oh + M, aw, avail - oh - M);
            else draw_pattern(M, cy0 + oh + M, aw, avail - oh - M);
        }
        float chy = novis ? cy0 + oh - 34 : cy0 + oh + M + (avail - oh - M) - 34;   /* without the visualisation the chips sit in the lower right corner of the channels card */
#if !NG_TOUCHOS           /* iOS has them in the bar (they were hidden with the list open) */
        if (!NG_TV) { draw_rand_chip(M + aw - 56, chy, 44);
        draw_rpt_chip(M + aw - 106, chy, 44); }       /* RND (and RPT left of it) in the lower right corner of the pattern / orb card */
#endif
        float vuw = 130, spw = aw - vuw - M;
        if (!nosp) { draw_spectrum(M, sy, spw, sh); draw_level(M + spw + M, sy, vuw, sh); }
    }
    aw = awf;                                                              /* the bar runs over the whole width, too */
    /* ---------------- Transport */
    if (!g_duo && !NG_TV) {
        float bx = M, bw = aw;
#if defined(__APPLE__) && TARGET_OS_OSX
        bw = aw - 56;                                                 /* the Mac: room right of the bar for the AirPlay symbol (the native button over the window, macos_glue.m) */
        { g_ap_x = bx + bw + 28; g_ap_y = by + botH - BOT / 2; g_ap_r = 16; g_ap_seen = 1; }
#endif
        card_r(bx, by, bw, botH, g_sa_r > 0 ? 32.0f : 14.0f);        /* closed Duo: the bottom corners follow the display */
        float cy = by + botH - BOT / 2, r = 20;
        if (has_seek) draw_seek_row(bx, by + 6, bw);
        float bxs[3] = { bx + 12, bx + 62, bx + 112 };
        for (int i = 0; i < 3; i++) {
            float x = bxs[i];
            int hv = hit(x, cy - r, 2 * r, 2 * r);
            rrect(x, cy - r, 2 * r, 2 * r, r, alpha(hv ? VC[0] : EDGE, hv ? 0.30f : 0.35f));
            col ic = hv ? TXT : DIM;
            float ccx = x + r, ccy = cy;
            if (i == 0) { tri(ccx + 6, ccy - 8, ccx + 6, ccy + 8, ccx - 6, ccy, ic); rect(ccx - 9, ccy - 8, 3, 16, ic); }
            else if (i == 1) {
                if (g_paused || g_ended) tri(ccx - 6, ccy - 9, ccx - 6, ccy + 9, ccx + 9, ccy, ic);
                else { rect(ccx - 7, ccy - 8, 5, 16, ic); rect(ccx + 2, ccy - 8, 5, 16, ic); }
            } else { tri(ccx - 6, ccy - 8, ccx - 6, ccy + 8, ccx + 6, ccy, ic); rect(ccx + 6, ccy - 8, 3, 16, ic); }
            if (clicked(x, cy - r, 2 * r, 2 * r)) {
                if (i == 0) next_user(-1);
                else if (i == 2) next_user(1);
                else if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); }
                else g_paused = !g_paused;
                click = 0;
            }
        }
        {   /* Playlist-Overlay ein/aus */
            float lx = bx + 166, lw = 58;
            int hv = hit(lx, cy - 16, lw, 32);
            rrect(lx, cy - 16, lw, 32, 9, alpha(g_plopen ? VC[2] : (hv ? VC[0] : EDGE), g_plopen ? 0.28f : 0.35f));
            text(lx + (lw - text_width("LIST", 12)) / 2, cy - 8, 12, g_plopen ? VC[2] : TXT, "LIST");
            if (clicked(lx, cy - 16, lw, 32)) { g_plopen = !g_plopen; click = 0; }
        }
        draw_dice(bx + 266, cy, 13.0f);           /* random dice (portrait: right of LIST), big enough for a finger */
#if NG_TOUCHOS
        draw_rpt_chip(bx + 296, cy - 11, 38); draw_rand_chip(bx + 340, cy - 11, 38);       /* RPT and RND in the bar (the room of the volume slider): reachable with the list open, too */
#endif
#if !NG_TOUCHOS                /* no volume slider on iOS: the device has its buttons */
        if (NG_HWMIDI) draw_setup_button(bx + 296, cy, 0);
        float vx = bx + (NG_HWMIDI ? 346 : 306), vw = bw - (NG_HWMIDI ? 346 : 306) - 22;
        rrect(vx, cy - 3, vw, 6, 3, alpha(FAINT, 0.35f));
        rrect(vx, cy - 3, 6 + (vw - 6) * g_vol, 6, 3, VC[0]);
        float kx = vx + 3 + (vw - 6) * g_vol;
        rrect(kx - 9, cy - 9, 18, 18, 9, TXT);
        if (!mouse_down) vol_drag = 0;
        else if (hit(vx - 12, cy - 18, vw + 24, 36) || (click && clicked(vx - 12, cy - 18, vw + 24, 36))) vol_drag = 1;
        if (vol_drag) {                                   /* once on the slider, the finger stays on it, also far above or below, until it is lifted */
            g_vol = (mx - vx - 3) / (vw - 6);
            if (g_vol < 0) g_vol = 0;
            if (g_vol > 1) g_vol = 1;
        }
#endif
    }
}

/* ================================================================== Start */
static void save_screenshot(const char *file, int w, int h) {
    uint8_t *px = (uint8_t *)malloc((size_t)w * (size_t)h * 4), *fl = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    gfx_read_pixels(w, h, px);
    for (int y = 0; y < h; y++) memcpy(fl + (size_t)y * (size_t)w * 4, px + (size_t)(h - 1 - y) * (size_t)w * 4, (size_t)w * 4);
    SDL_Surface *sf = SDL_CreateRGBSurfaceFrom(fl, w, h, 32, w * 4, 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000);
    if (sf) { SDL_SaveBMP(sf, file); SDL_FreeSurface(sf); }
    free(px); free(fl);
}

/* ---------------------------------------------------------------- Hauptschleife (als Funktion, damit sie auch im Browser laeuft) */
static SDL_Window *win;
static const char *shot;
static int shot_frames, vsync_ok, running, frame, fullscreen;
static Uint64 t0, tlast;
static double freq;

#ifndef __EMSCRIPTEN__
/* Einstellungen: $XDG_CONFIG_HOME/ngplayer/settings.ini (sonst ~/.config/ngplayer/settings.ini), Zeilen "key=value" */
static int g_win_w = 1280, g_win_h = 860, g_win_x = SDL_WINDOWPOS_CENTERED, g_win_y = SDL_WINDOWPOS_CENTERED;
static int settings_path(char *out, size_t n, int mkdir_p) {
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char dir[900];
    if (x && *x) snprintf(dir, sizeof dir, "%s/ngplayer", x);
    else if (h && *h) snprintf(dir, sizeof dir, "%s/.config/ngplayer", h);
    else return 0;
    if (mkdir_p) {
        char par[900]; snprintf(par, sizeof par, "%s", dir);
        char *sl = strrchr(par, '/'); if (sl) { *sl = 0; mkdir(par, 0755); }
        mkdir(dir, 0755);
    }
    snprintf(out, n, "%s/settings.ini", dir);
    return 1;
}
static void settings_load(void) {
    char path[1000]; FILE *f;
    if (!settings_path(path, sizeof path, 0) || !(f = fopen(path, "r"))) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, "window_w=%d", &v) == 1 && v >= 360 && v <= 16384) g_win_w = v;
        else if (sscanf(line, "window_h=%d", &v) == 1 && v >= 480 && v <= 16384) g_win_h = v;
        else if (sscanf(line, "orb=%d", &v) == 1) g_vmode = v != 0;                  /* older settings files */
        else if (sscanf(line, "view=%d", &v) == 1 && v >= 0 && v < NVIEW) g_vmode = v;
        else if (sscanf(line, "midi_hw=%d", &v) == 1) g_midi_hw = v != 0;
        else if (sscanf(line, "surround_off=%d", &v) == 1) g_surr_off = v != 0;
#ifdef _WIN32
        else if (sscanf(line, "surround_win=%d", &v) == 1 && (v == 0 || v == 1)) g_wsurr = v;
#endif
#ifdef NG_HWMIDI_WIN
        else if (sscanf(line, "midi_stream=%d", &v) == 1) midi_hw_stream_set(v);
#endif
        else if (!strncmp(line, "midi_dev=", 9)) { snprintf(g_set_dev, sizeof g_set_dev, "%s", line + 9); g_set_dev[strcspn(g_set_dev, "\r\n")] = 0; }
        else if (sscanf(line, "random=%d", &v) == 1) g_rand = v != 0;
        else if (sscanf(line, "repeat=%d", &v) == 1) { g_rpt = v == 1 || v == 2 ? v : 0; if (g_rpt) g_rand = 0; }
        else if (sscanf(line, "window_x=%d", &v) == 1) g_win_x = v;
        else if (sscanf(line, "window_y=%d", &v) == 1) g_win_y = v;
    }
    fclose(f);
    if (g_win_x != SDL_WINDOWPOS_CENTERED || g_win_y != SDL_WINDOWPOS_CENTERED) {   /* only use the position if it is still on a screen (monitor unplugged?) */
        int ok = 0;
        for (int d = 0; d < SDL_GetNumVideoDisplays() && !ok; d++) {
            SDL_Rect r;
            if (!SDL_GetDisplayBounds(d, &r) && g_win_x + 100 >= r.x && g_win_x + 100 < r.x + r.w && g_win_y + 20 >= r.y && g_win_y + 20 < r.y + r.h) ok = 1;
        }
        if (!ok) g_win_x = g_win_y = SDL_WINDOWPOS_CENTERED;
    }
}
/* ngplayer.conf next to settings.ini: the user's own settings ("key = value", # comments); the player only reads it */
static void conf_load(void) {
    char path[1000], line[300]; FILE *f;
    if (!settings_path(path, sizeof path, 0)) return;
    char *sl = strrchr(path, '/'); if (!sl) return;
    snprintf(sl + 1, sizeof path - (size_t)(sl + 1 - path), "ngplayer.conf");
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        char *k = line; while (*k == ' ' || *k == '\t') k++;
        if (*k == '#' || *k == ';') continue;
        char *eq = strchr(k, '='); if (!eq) continue;
        char *ke = eq; while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) ke--; *ke = 0;
        char *v = eq + 1; while (*v == ' ' || *v == '\t') v++;
        char *ve = v + strlen(v); while (ve > v && (ve[-1] == '\n' || ve[-1] == '\r' || ve[-1] == ' ' || ve[-1] == '\t')) ve--; *ve = 0;
        if (!strcasecmp(k, "midi_output")) g_conf_midi = !strcasecmp(v, "hardware") ? 1 : !strcasecmp(v, "soundfont") ? 2 : 0;
        else if (!strcasecmp(k, "midi_device")) snprintf(g_conf_dev, sizeof g_conf_dev, "%s", v);
    }
    fclose(f);
}
/* Mod Archive list: one "id<TAB>title" per line in modarchive.list next to settings.ini. Entries are restored from the download cache; ones whose file is gone are dropped. */
static int ma_list_path(char *out, size_t n, int mk) {
    char p[1000];
    if (!settings_path(p, sizeof p, mk)) return 0;
    char *sl = strrchr(p, '/'); if (!sl) return 0;
    snprintf(sl + 1, sizeof p - (size_t)(sl + 1 - p), "modarchive.list");
    snprintf(out, n, "%s", p);
    return 1;
}
static void ma_list_load(void) {
    char path[1000], dir[900], line[256]; FILE *f;
    if (!ma_list_path(path, sizeof path, 0) || !(f = fopen(path, "r")) || net_cache_dir(dir, sizeof dir)) { if (f) fclose(f); return; }
    while (fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t'), *nl = strpbrk(line, "\r\n");
        int id = atoi(line);
        if (nl) *nl = 0;
        if (id <= 0) continue;
        char fp[1100]; struct stat sb;
        snprintf(fp, sizeof fp, "%s/modarchive/%d.mod", dir, id);
        if (stat(fp, &sb) || sb.st_size <= 0) continue;
        add_file(fp);
        pl[npl - 1].ma_id = id;
        snprintf(pl[npl - 1].label, sizeof pl[npl - 1].label, "%s", tab && tab[1] ? tab + 1 : "ModArchive");
    }
    fclose(f);
}
static void ma_list_save(void) {
    char path[1000]; FILE *f;
    if (!ma_list_path(path, sizeof path, 1) || !(f = fopen(path, "w"))) return;
    for (int i = 0; i < npl; i++) {
        if (pl[i].ma_id <= 0) continue;
        char t[128]; snprintf(t, sizeof t, "%s", pl[i].label);
        for (char *c = t; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
        fprintf(f, "%d\t%s\n", pl[i].ma_id, t);
    }
    fclose(f);
}
/* ngplayer.conf: when the MIDI output was chosen in the Setup window and the file exists, its midi_output / midi_device lines follow (everything else stays as it is) */
static void conf_write_midi(void) {
    char path[1000]; FILE *f;
    if (!ms_changed || !settings_path(path, sizeof path, 0)) return;
    char *sl = strrchr(path, '/'); if (!sl) return;
    snprintf(sl + 1, sizeof path - (size_t)(sl + 1 - path), "ngplayer.conf");
    if (!(f = fopen(path, "r"))) return;                                   /* no file: the user does not use one, settings.ini is enough */
    static char buf[16384]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
    static char out[16384 + 300]; out[0] = 0; int did_o = 0, did_d = 0;
    const char *want_o = g_midi_hw ? "hardware" : "soundfont";
    for (char *ln = buf; *ln; ) {
        char *nl = strchr(ln, '\n'); size_t len = nl ? (size_t)(nl - ln) + 1 : strlen(ln);
        char one[512]; snprintf(one, sizeof one, "%.*s", (int)(len < sizeof one - 1 ? len : sizeof one - 1), ln);
        const char *k = one; while (*k == ' ' || *k == '\t') k++;
        if (!strncasecmp(k, "midi_output", 11) && (k[11] == ' ' || k[11] == '=' || k[11] == '\t')) { char t[80]; snprintf(t, sizeof t, "midi_output = %s\n", want_o); strcat(out, t); did_o = 1; }
        else if (!strncasecmp(k, "midi_device", 11) && (k[11] == ' ' || k[11] == '=' || k[11] == '\t')) {
            if (g_midi_hw && g_set_dev[0]) { char t[160]; snprintf(t, sizeof t, "midi_device = %s\n", g_set_dev); strcat(out, t); } else strcat(out, one);
            did_d = 1;
        } else strcat(out, one);
        ln += len;
    }
    size_t ol = strlen(out); if (ol && out[ol - 1] != '\n') strcat(out, "\n");
    if (!did_o) { char t[80]; snprintf(t, sizeof t, "midi_output = %s\n", want_o); strcat(out, t); }
    if (!did_d && g_midi_hw && g_set_dev[0]) { char t[160]; snprintf(t, sizeof t, "midi_device = %s\n", g_set_dev); strcat(out, t); }
    if ((f = fopen(path, "w"))) { fputs(out, f); fclose(f); }
    g_conf_midi = g_midi_hw ? 1 : 2; if (g_midi_hw && g_set_dev[0]) snprintf(g_conf_dev, sizeof g_conf_dev, "%s", g_set_dev);
    ms_changed = 0;
}
static void settings_save(void) {
    char path[1000]; FILE *f;
    if (!settings_path(path, sizeof path, 1) || !(f = fopen(path, "w"))) return;
    /* Groesse nur merken, wenn das Fenster normal ist (nicht Vollbild/maximiert) */
    if (!(SDL_GetWindowFlags(win) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_MAXIMIZED)))
        {
        int px, py;
        SDL_GetWindowSize(win, &g_win_w, &g_win_h);
        SDL_GetWindowPosition(win, &px, &py);
        if ((px || py) && (px & 0xFFFF0000) != 0x2FFF0000 && (px & 0xFFFF0000) != 0x1FFF0000) { g_win_x = px; g_win_y = py; }      /* Wayland has no window position (SDL returns 0,0 or the "centered" flag): then keep the old value */
    }
    fprintf(f, "window_w=%d\nwindow_h=%d\nwindow_x=%d\nwindow_y=%d\nview=%d\nrandom=%d\nrepeat=%d\nmidi_hw=%d\n", g_win_w, g_win_h, g_win_x, g_win_y, g_vmode, g_rand ? 1 : 0, g_rpt, g_midi_hw);
    if (g_set_dev[0]) fprintf(f, "midi_dev=%s\n", g_set_dev);
    if (g_surr_off) fprintf(f, "surround_off=1\n");
#ifdef _WIN32
    if (g_wsurr >= 0) fprintf(f, "surround_win=%d\n", g_wsurr);
#endif
#ifdef NG_HWMIDI_WIN
    fprintf(f, "midi_stream=%d\n", midi_hw_stream_get() ? 1 : 0);
#endif
    fclose(f);
    conf_write_midi();
}
#endif
static void view_persist(void) {
#ifdef __EMSCRIPTEN__
    web_view_set(g_vmode);
#elif NG_TOUCHOS
    settings_save();                                     /* the app is never ended cleanly on iOS: write it when the view changes */
#endif
}

#ifdef __EMSCRIPTEN__
/* Wird von der Webseite (Drag & Drop / Dateiauswahl) aufgerufen, nachdem die Datei ins virtuelle Dateisystem geschrieben wurde. */
/* Canvas-Groesse in Pixeln (Hochformat auf dem Handy, siehe ngweb/shell.html) */
EMSCRIPTEN_KEEPALIVE void ng_web_size(int w, int h) { if (win && w > 0 && h > 0) SDL_SetWindowSize(win, w, h); }

EMSCRIPTEN_KEEPALIVE void ng_web_add(const char *path) {
    int was = npl;
    add_path(path, 0);
    if (npl > was && (cur < 0 || !g_song)) play_index(was);
}

/* Ergebnis des Mod-Archive-Downloads (rc 0 = ok, Datei liegt unter path im virtuellen Dateisystem) */
EMSCRIPTEN_KEEPALIVE void ng_web_ma_done(int id, int rc, const char *path) {
    dl_id = id; dl_rc = rc;
    if (path) snprintf(dl_path, sizeof dl_path, "%s", path);
    dl_state = rc ? 3 : 2;
}

/* Modul-ID aus Eingabe (Zahl oder Link) fuer das HTML-Eingabefeld der Webseite; 0 = nicht erkannt */
EMSCRIPTEN_KEEPALIVE int ng_web_parse_id(const char *t) { return ma_parse_id(t); }

/* Text aus der Zwischenablage (paste-Ereignis) */
EMSCRIPTEN_KEEPALIVE void ng_web_paste(const char *t) {
    if (!ma_open || !t) return;
    ma_eat = 0;
    ma_text(t);
}

/* Mod Archive list in the browser: one "id<TAB>FORMAT<TAB>title" per line in localStorage (the files themselves are not kept, they are fetched
 * again when an entry is played). Saved whenever the list or a title changes: a browser tab has no reliable "quit", especially on iOS. */
EM_JS_DEPS(ngp_ma_deps, "$stringToUTF8");
EM_JS(void, web_ma_store, (const char *txt), {
    try { var s = UTF8ToString(txt); if (s) localStorage.setItem('ngp.malist', s); else localStorage.removeItem('ngp.malist'); } catch (e) {}
});
EM_JS(void, web_ma_fetch_saved, (char *buf, int cap), {
    var s = '';
    try { s = localStorage.getItem('ngp.malist') || ''; } catch (e) {}
    stringToUTF8(s, buf, cap);
});
#define MA_LIST_CAP 65536
static char ma_last[MA_LIST_CAP];
static void ma_list_text(char *out, size_t cap) {
    size_t n = 0; out[0] = 0;
    for (int i = 0; i < npl; i++) {
        if (pl[i].ma_id <= 0) continue;
        char t[128]; snprintf(t, sizeof t, "%s", pl[i].label);
        for (char *c = t; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
        int f = entry_fmt(&pl[i]); if (f < 0 || f >= FMT_COUNT) f = 0;
        int w = snprintf(out + n, cap - n, "%d\t%s\t%s\n", pl[i].ma_id, FMT_NAME[f], t);
        if (w < 0 || (size_t)w >= cap - n) break;
        n += (size_t)w;
    }
}
static void ma_sync_web(int force) {
    static int tick;
    if (!force && ++tick < 45) return;       /* the main loop checks every 45 frames as a safety net, changes are saved at once (force) */
    tick = 0;
    static char txt[MA_LIST_CAP];
    ma_list_text(txt, sizeof txt);
    if (strcmp(txt, ma_last)) { memcpy(ma_last, txt, sizeof ma_last); web_ma_store(txt); }
}
static void ma_list_load_web(void) {
    static char buf[MA_LIST_CAP];
    web_ma_fetch_saved(buf, sizeof buf);
    for (char *line = buf; *line; ) {
        char *nl = strchr(line, '\n'); if (nl) *nl = 0;
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        int id = atoi(line), dup = 0;
        if (id > 0 && t2) {
            for (int i = 0; i < npl; i++) if (pl[i].ma_id == id) dup = 1;
            if (!dup) {
                *t1 = 0; *t2 = 0;
                char p[64]; snprintf(p, sizeof p, "/tmp/ma/%d.mod", id);     /* where the page stores the download */
                add_file(p);
                entry *e = &pl[npl - 1]; e->ma_id = id;
                snprintf(e->label, sizeof e->label, "%s", t2[1] ? t2 + 1 : "ModArchive");
                e->fmt = 0;
                for (int f = 1; f < FMT_COUNT; f++) if (!strcmp(FMT_NAME[f], t1 + 1)) e->fmt = f;      /* badge without the file; set to -1 again when it arrives */
            }
        }
        if (!nl) break;
        line = nl + 1;
    }
    ma_list_text(ma_last, sizeof ma_last);
    if (pl_count_tab(1) > 0 && pl_count_tab(0) == 0) g_pltab = 1;      /* only Mod Archive entries: show that tab */
}

/* Lock screen / control centre (iOS, Android, desktop media keys): Media Session with title, play/pause and next/previous.
 * iOS only lists a page as "now playing" while an HTMLMediaElement is playing, and SDL plays through Web Audio, so a silent looping
 * <audio> element runs alongside (started at the first touch, as the browser requires a gesture). */
EM_JS(void, web_media_setup, (void), {
    if (!('mediaSession' in navigator)) return;
    var ms = navigator.mediaSession;
    var cmd = function (c) { return function () { Module._ng_web_media(c); }; };
    /* iOS shows +-10 s skip buttons instead of next/previous when it has dropped the handlers (it seems to reset them when the media
     * element starts playing), so they are registered again at every start and state change, and the seek actions are cleared. */
    Module.ngMediaHandlers = function () {
        try {
            ms.setActionHandler('play', cmd(0));
            ms.setActionHandler('pause', cmd(1));
            ms.setActionHandler('nexttrack', cmd(2));
            ms.setActionHandler('previoustrack', cmd(3));
            ms.setActionHandler('seekbackward', null);
            ms.setActionHandler('seekforward', null);
            ms.setActionHandler('seekto', null);
        } catch (e) {}
    };
    Module.ngMediaHandlers();
    var n = 8000, b = new ArrayBuffer(44 + n * 2), v = new DataView(b);
    var str = function (o, t) { for (var i = 0; i < t.length; i++) v.setUint8(o + i, t.charCodeAt(i)); };
    str(0, 'RIFF'); v.setUint32(4, 36 + n * 2, true); str(8, 'WAVE'); str(12, 'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true);
    v.setUint16(22, 1, true); v.setUint32(24, 8000, true); v.setUint32(28, 16000, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
    str(36, 'data'); v.setUint32(40, n * 2, true);
    var a = new Audio(URL.createObjectURL(new Blob([b], { type: 'audio/wav' })));
    a.loop = true;
    Module.ngMediaEl = a;
    /* Heartbeat for the locked screen: the browser stops requestAnimationFrame and throttles timers, but the media element keeps playing and
     * keeps firing timeupdate (a few times per second). Each one lets the app finish a download, move on at the end of a song and refresh the
     * lock screen (ng_web_media 4). */
    /* The position of the lock screen / CarPlay is read from this element's currentTime. iOS sometimes sets it back (to 0) on its own, e.g. after an
     * interruption by a navigation announcement. Every timeupdate: when the element is playing the song's silent track and its time is more than
     * 1.5 s away from the song position (extrapolated from the last position push), it is put back at once. */
    a.addEventListener('timeupdate', function () {
        Module._ng_web_media(4);
        if (Module.ngTl && Module.ngPosT !== undefined && Module.ngPosRate > 0 && !a.paused && !a.seeking) {
            var exp = Module.ngPosBase + (performance.now() - Module.ngPosT) / 1000;
            if (exp < Module.ngTl + 2 && Math.abs(a.currentTime - exp) > 1.5) a.currentTime = exp;
        }
    });
    /* the silent track ended while the song still plays (an interruption, a late measurement): back to the song position and go on */
    a.addEventListener('ended', function () {
        if (Module.ngTl && Module.ngMediaWant && Module.ngPosT !== undefined) {
            var exp = Module.ngPosBase + (Module.ngPosRate > 0 ? (performance.now() - Module.ngPosT) / 1000 : 0);
            if (exp < Module.ngTl) { a.currentTime = exp; var q = a.play(); if (q && q.catch) q.catch(function () {}); }
        }
    });
    Module.ngLoopUrl = a.src;
    /* when the page goes to the background (screen lock) put the element where the song is now */
    var park = function () {
        if (!Module.ngTl || Module.ngPosT === undefined) return;
        var now = Module.ngPosBase + (Module.ngPosRate > 0 ? (performance.now() - Module.ngPosT) / 1000 : 0);
        if (Math.abs(a.currentTime - now) > 0.5) a.currentTime = now;
    };
    document.addEventListener('visibilitychange', function () { if (document.visibilityState === 'hidden') park(); });
    window.addEventListener('pagehide', park);
    a.addEventListener('play', Module.ngMediaHandlers);
    a.addEventListener('playing', Module.ngMediaHandlers);
    Module.ngMediaWant = false;
    /* The first tap primes the element (browsers allow later programmatic play() on an element a gesture has played); it is paused again
     * at once if nothing is playing yet, so the lock screen does not show an idle player. */
    var kick = function () {
        if (!Module.ngPrimed) {
            Module.ngPrimed = true;
            var p = a.play();
            if (p && p.then) p.then(function () { if (!Module.ngMediaWant) a.pause(); }).catch(function () { Module.ngPrimed = false; });
        } else if (Module.ngMediaWant && a.paused) { var q = a.play(); if (q && q.catch) q.catch(function () {}); }
    };
    window.addEventListener('touchend', kick, true);
    window.addEventListener('click', kick, true);
});
EM_JS(void, web_media_update, (const char *title, const char *artist, const char *album, int kind, int gen, int playing), {
    if (!('mediaSession' in navigator)) return;
    var ms = navigator.mediaSession;
    /* artwork: the cover drawn for this song (see web_media_set_cover) as soon as it is there; until then, and without WebGL, a cover per sound
     * card (/covers/card-1..5.png, opaque 600 x 600: the card, its name and "ngPlayer"), and the site icon (/icon-512.png) when there is no song.
     * All of them are opaque squares: iOS rounds the artwork itself and paints transparent areas white. */
    Module.ngCoverWant = gen;
    var art = (Module.ngCoverGen === gen && Module.ngCoverUrl) ? [{ src: Module.ngCoverUrl, sizes: '600x600', type: 'image/jpeg' }]
            : kind > 0 ? [{ src: '/covers/card-' + kind + '.png', sizes: '600x600', type: 'image/png' }] : [{ src: '/icon-512.png', sizes: '512x512', type: 'image/png' }];
    try { ms.metadata = new MediaMetadata({ title: UTF8ToString(title), artist: UTF8ToString(artist) || 'ngPlayer', album: UTF8ToString(album) || 'ngplayer.org', artwork: art }); } catch (e) {}
    ms.playbackState = playing ? 'playing' : 'paused';
    Module.ngMediaWant = !!playing;
    var a = Module.ngMediaEl;
    if (a) { if (playing) { var p = a.play(); if (p && p.then) p.then(Module.ngMediaHandlers).catch(function () {}); } else a.pause(); }
    if (Module.ngMediaHandlers) Module.ngMediaHandlers();
});
/* The artist of a Mod Archive module (ma.php?info=<id>, from the XML API; the key stays on the server). Asked once per ID; the answer goes to ng_web_ma_info. */
EM_JS(void, web_ma_info, (int id), {
    Module.ngMaInfo = Module.ngMaInfo || {};
    if (Module.ngMaInfo[id] !== undefined) return;
    Module.ngMaInfo[id] = '';
    try {
        fetch((window.NGWEB_MA_URL || 'ma.php') + '?info=' + id).then(function (r) { return r.status === 200 ? r.json() : null; }).then(function (j) {
            var a = j && j.artist ? String(j.artist) : '';
            Module.ccall('ng_web_ma_info', null, ['number', 'string'], [id, a]);
        }).catch(function () {});
    } catch (e) {}
});
/* The cover drawn for the current song: RGBA pixels from the GL read-back (bottom row first) -> opaque JPEG data URL -> artwork of the metadata,
 * but only when the song is still the one it was drawn for. A data URL, not a blob URL: it is just an image address for the system. */
EM_JS(void, web_media_set_cover, (const unsigned char *px, int w, int h, int gen), {
    try {
        if (Module.ngCoverWant !== gen) return;
        var c = document.createElement('canvas'); c.width = w; c.height = h;
        var ctx = c.getContext('2d'), id = ctx.createImageData(w, h), src = HEAPU8.subarray(px, px + w * h * 4), row = w * 4;
        for (var y = 0; y < h; y++) id.data.set(src.subarray((h - 1 - y) * row, (h - y) * row), y * row);
        for (var i = 3; i < id.data.length; i += 4) id.data[i] = 255;
        ctx.putImageData(id, 0, 0);
        var url = c.toDataURL('image/jpeg', 0.88);
        Module.ngCoverUrl = url; Module.ngCoverGen = gen;
        var ms = navigator.mediaSession, m = ms && ms.metadata;
        if (m) ms.metadata = new MediaMetadata({ title: m.title, artist: m.artist, album: m.album, artwork: [{ src: url, sizes: w + 'x' + h, type: 'image/jpeg' }] });
    } catch (e) {}
});
/* Lock screen progress: iOS only knows the 1 s of the silent loop and lets the bar swing back and forth unless it is told the real length
 * and position. The length of a module is not known up front, so a second instance of the song is rendered silently up to its end in
 * small slices (timer driven, so it also runs while the screen is locked and the main loop stands still). */
EM_JS(int, web_media_position, (double dur, double pos, double rate, int allow), {
    var ms = ('mediaSession' in navigator) ? navigator.mediaSession : null;
    if (ms && ms.setPositionState) {
        try {
            var d = dur > 0 ? dur : Infinity;
            ms.setPositionState({ duration: d, position: Math.max(0, Math.min(pos, d)), playbackRate: rate });
        } catch (e) {}
    }
    /* iOS reads the lock screen position from the silent media element when the screen locks, not from setPositionState. So the element
     * carries the real timeline: a silent track as long as the song (8 kHz, 8 bit), its currentTime kept at the song position. Songs of
     * unknown length (or over 15 min) keep the 1 s loop. */
    var a = Module.ngMediaEl;
    if (!a) return 0;
    Module.ngPosBase = pos; Module.ngPosT = performance.now(); Module.ngPosRate = rate;
    /* a swap of the element's source (a new track for this song, or back to the loop) only when allow is set: that is at the start of a song, while the app holds
     * the sound back. Returns 1 when a swap was started; the app then waits for ng_web_hold_release, called when the element is playing again. */
    var release = function () { try { Module._ng_web_hold_release(); } catch (e) {} };
    if (dur === 0) {                                   /* length of the new song is still being measured: no source swap now (each swap of the element can make iOS drop a moment of the Web Audio output) */
        if (Module.ngTl && Math.abs(a.currentTime - pos) > 1.0) a.currentTime = pos;
        return 0;
    }
    if (dur > 0 && dur < 900) {
        if (!Module.ngTl || Math.abs(Module.ngTl - dur) > 0.5) {
            if (!allow) return 0;                   /* in the middle of a song: no swap (the position state still carries the real length) */
            var secs = Math.ceil(dur) + 3, n = 8000 * secs;
            var buf = new ArrayBuffer(44 + n), v = new DataView(buf), u = new Uint8Array(buf);
            var str = function (o, t) { for (var i = 0; i < t.length; i++) v.setUint8(o + i, t.charCodeAt(i)); };
            str(0, 'RIFF'); v.setUint32(4, 36 + n, true); str(8, 'WAVE'); str(12, 'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true);
            v.setUint16(22, 1, true); v.setUint32(24, 8000, true); v.setUint32(28, 8000, true); v.setUint16(32, 1, true); v.setUint16(34, 8, true);
            str(36, 'data'); v.setUint32(40, n, true);
            u.fill(128, 44);
            var url = URL.createObjectURL(new Blob([buf], { type: 'audio/wav' }));
            if (Module.ngTlUrl) URL.revokeObjectURL(Module.ngTlUrl);
            Module.ngTlUrl = url; Module.ngTl = dur;
            a.loop = false;
            var onmeta = function () {
                a.removeEventListener('loadedmetadata', onmeta);
                a.currentTime = Module.ngPosBase + (Module.ngPosRate > 0 ? (performance.now() - Module.ngPosT) / 1000 : 0);
                if (Module.ngMediaWant) { var p = a.play(); if (p && p.then) p.then(release, release); else release(); } else release();
            };
            a.addEventListener('loadedmetadata', onmeta);
            a.src = url;
            return 1;
        } else if (Math.abs(a.currentTime - pos) > 1.0) a.currentTime = pos;
    } else if (Module.ngTl) {                       /* length unknown again (next song): back to the 1 s loop */
        if (!allow) return 0;
        Module.ngTl = 0; a.loop = true; a.src = Module.ngLoopUrl;
        if (Module.ngMediaWant) { var q = a.play(); if (q && q.then) q.then(release, release); else release(); } else release();
        return 1;
    }
    return 0;
});
static Song *g_probe; static unsigned long long g_probe_frames; static int g_probe_gen;
static double g_len_s;                      /* > 0: length in seconds, 0: still being measured, -1: not available (reported as endless) */
static double ps_pos, ps_rate = -1, ps_len = -2; static Uint32 ps_t;
static int media_push_position(int allow) {
    double pos = (double)g_frames / g_rate, rate = (g_song && !g_paused && !g_ended) ? 1.0 : 0.0;
    int swap = web_media_position(g_len_s > 0 ? g_len_s : (g_len_s == 0 ? 0 : -1), pos, rate, allow);   /* 0: the length is being measured - keep the silent track, only unknown (-1) goes back to the 1 s loop */
    ps_pos = pos; ps_rate = rate; ps_len = g_len_s; ps_t = SDL_GetTicks();
    return swap;
}
/* renders the probe instance for at most ms milliseconds; 1 = it reached the end (the length is set and the probe closed) */
static int probe_run(double ms) {
    static int16_t buf[2048 * 2];
    Uint64 t0 = SDL_GetPerformanceCounter(), fq = SDL_GetPerformanceFrequency();
    for (;;) {
        int got = song_render(g_probe, buf, 2048);
        if (got > 0) g_probe_frames += (unsigned)got;
        if (got <= 0 || g_probe_frames > (unsigned long long)g_rate * 3600) {
            g_len_s = got <= 0 ? (double)g_probe_frames / g_rate : -1;
            song_close(g_probe); g_probe = NULL;
            return 1;
        }
        if ((SDL_GetPerformanceCounter() - t0) * 1000.0 / fq >= ms) return 0;
    }
}
static void probe_tick(void *arg) {
    if ((int)(intptr_t)arg != g_probe_gen || !g_probe) return;        /* another song started meanwhile */
    if (probe_run(2)) { media_push_position(0); return; }             /* 2 ms per slice: the audio callback shares this thread; no source swap in the middle of the song */
    emscripten_async_call(probe_tick, arg, 8);
}
EMSCRIPTEN_KEEPALIVE void ng_web_hold_release(void) { g_hold = 0; }   /* the lock screen element is playing again: the song may sound */
/* A new song starts (the sound is held, see g_hold): measure its length for up to 150 ms right here. The lock screen element gets its track for the song, or goes
 * back to the 1 s loop when the length is not known by then, now, before the first note; the rest of the measuring goes on in small slices and only tells the position
 * state (a swap in the middle of the song would make iOS drop the sound). The sound is released when the element plays again, at the latest after 700 ms. */
static void probe_start(int idx) {
    g_probe_gen++;
    if (g_probe) { song_close(g_probe); g_probe = NULL; }
    g_len_s = 0; g_probe_frames = 0;
    int measuring = 0;
    if (idx < 0 || idx >= npl || !g_song) g_len_s = -1;
    else {
        const char *f = song_format(g_song);
        /* only the replayers that keep all state in their own instance; the others report an endless song */
        if (!strcmp(f, "TFMX") || !strcmp(f, "DMF") || !strcmp(f, "AHX")) g_len_s = -1;
        else {
            char err[64] = "";
            g_probe = song_open_sub(pl[idx].path, g_rate, g_open_sub, err, sizeof err);
            if (!g_probe) g_len_s = -1;
            else if (!probe_run(150)) measuring = 1;
        }
    }
    {   /* g_len_s: > 0 known, 0 still measuring (the element goes back to the loop for now), -1 unknown */
        double keep = g_len_s; if (measuring) g_len_s = -1;
        int swapping = media_push_position(1);
        if (measuring) g_len_s = keep;
        if (!swapping) g_hold = 0;                    /* nothing to wait for */
    }
    if (measuring) emscripten_async_call(probe_tick, (void *)(intptr_t)g_probe_gen, 30);
}
/* Pushes the title and the playing state to the Media Session when one of them changed. Also called right after a lock screen command:
 * with the screen locked the browser stops requestAnimationFrame (the main loop), only the audio keeps running, so the loop alone would
 * leave the old title on the lock screen. */
#endif
/* Test tool (NGPLAYER_TEST_COVERFRAMES="kind,n,dir"): the sound card turning once around, n pictures of 600 x 600 (the card on the dark glow, no text, like the bundled card-<kind>.png) as BMP files
 * dir/card-<kind>-<i>.bmp, for the CarPlay cover (the app changes the cover from picture to picture; there is no GPU for it in the background). */
static void cover_frames_dump(int dw, int dh, int kind, int n, const char *dir) {
    if (kind < 1 || kind > C3_N || n < 1) return;
    static gfx_tex *ft; static unsigned char fb[600 * 600 * 4];
    if (!ft) ft = gfx_tex_create(600, 600, GFX_RGBA8, NULL, GFX_TARGET);
    c3_setup(kind - 1);
    for (int i = 0; i < n; i++) {
        c3_render(kind - 1, 6.2831853f * (float)i / (float)n, c3gl[kind - 1].color2, dw, dh);
        if (!gfx_target_begin(ft, BG0.r, BG0.g, BG0.b, 1)) return;
        gfx_set_params(600, 600, 1.0f); gfx_set_texture(fonttex);
        set_additive(0);
        col acc = C(0.20f, 0.45f, 0.90f, 1);
        rect_grad(0, 0, 600, 600, mix(BG0, acc, 0.32f), BG0);
        set_additive(1); blob(300, 150, 150, alpha(acc, 0.50f)); set_additive(0);
        float asp = c3_swing_aspect(kind - 1), chh = fminf(270.0f, 560.0f / asp), cw = chh * asp;       /* the top half of the cover (300 px): the card; the lower half holds the information of the Info page */
        tex_quad(c3_texture_swing(kind - 1), (600 - cw) / 2, 150 - chh / 2, cw, chh, C(1, 1, 1, 1));
        flush();
        gfx_read_pixels(600, 600, fb);
        gfx_target_end(ft);
        char path[600]; snprintf(path, sizeof path, "%s/card-%d-%02d.bmp", dir, kind, i);
        FILE *f = fopen(path, "wb"); if (!f) return;
        unsigned hdr[14] = {0}; unsigned short mg = 0x4d42; unsigned sz = 54 + 600 * 600 * 3;
        fwrite(&mg, 2, 1, f); hdr[0] = sz; hdr[2] = 54; hdr[3] = 40; hdr[4] = 600; hdr[5] = 600; ((unsigned short *)&hdr[6])[0] = 1; ((unsigned short *)&hdr[6])[1] = 24; hdr[10] = 600 * 600 * 3;
        fwrite(hdr, 4, 13, f);
        for (int y = 0; y < 600; y++) for (int x = 0; x < 600; x++) { const unsigned char *q = fb + ((size_t)y * 600 + x) * 4; unsigned char o[3] = { q[2], q[1], q[0] }; fwrite(o, 1, 3, f); }
        fclose(f);
    }
}
#if defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
/* ---- The cover of the current song (Media Session: lock screen, CarPlay): drawn off screen with the player's own 2D renderer, 600 x 600:
 * a background gradient and glow in an accent colour taken from the title, the sound card of the song (the same picture as in the header,
 * front on), the title in at most two big lines and "ngPlayer". Only a few big things: the cover is small in a car. */
/* Artists of Mod Archive modules (from web_ma_info): a small ring of (ID, name); an empty name means "none known". */
static struct { int id; char name[64]; } ma_art[32]; static int ma_art_n;
#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE void ng_web_ma_info(int id, const char *artist) {
    int k = ma_art_n++ & 31;
    ma_art[k].id = id; snprintf(ma_art[k].name, sizeof ma_art[k].name, "%s", artist ? artist : "");
}
static const char *ma_artist_of(int id) {            /* NULL = not answered yet */
    for (int i = 0; i < 32; i++) if (ma_art[i].id == id) return ma_art[i].name;
    return NULL;
}
#elif defined(__APPLE__) && TARGET_OS_IPHONE
/* iOS: the artist of a Mod Archive module from ma.php?info=<id> (JSON, the key stays on the server): one small request per ID in a short-lived thread. */
static int ma_info_asked[256], ma_info_asked_n;
static int ma_info_thread(void *p) {
    int id = (int)(intptr_t)p; char dir[900], path[1000], url[160], b[2048], name[64] = "";
    if (net_cache_dir(dir, sizeof dir)) return 0;
    snprintf(path, sizeof path, "%s/info-%d.json", dir, id);
    snprintf(url, sizeof url, "https://ngplayer.org/player/ma.php?info=%d", id);
    if (!net_get(url, path, 15)) {
        FILE *f = fopen(path, "rb"); size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0; if (f) fclose(f); b[n] = 0; unlink(path);
        const char *q = strstr(b, "\"artist\":\"");
        if (q) {   /* the JSON string up to the closing quote: \" \\ \/ and \uXXXX are decoded */
            q += 10; int o = 0;
            while (*q && *q != '"' && o < (int)sizeof name - 5) {
                if (*q == '\\' && q[1] == 'u' && q[2] && q[3] && q[4] && q[5]) {
                    unsigned u = (unsigned)strtoul((char[]){ q[2], q[3], q[4], q[5], 0 }, NULL, 16); q += 6;
                    if (u < 0x80) name[o++] = (char)u;
                    else if (u < 0x800) { name[o++] = (char)(0xC0 | (u >> 6)); name[o++] = (char)(0x80 | (u & 0x3F)); }
                    else { name[o++] = (char)(0xE0 | (u >> 12)); name[o++] = (char)(0x80 | ((u >> 6) & 0x3F)); name[o++] = (char)(0x80 | (u & 0x3F)); }
                } else if (*q == '\\' && q[1]) { name[o++] = q[1]; q += 2; }
                else name[o++] = *q++;
            }
            name[o] = 0;
        }
    }
    net_log("artist of #%d: '%s'", id, name);
    int k = __sync_fetch_and_add(&ma_art_n, 1) & 31;      /* an empty name: no artist known */
    ma_art[k].id = id; snprintf(ma_art[k].name, sizeof ma_art[k].name, "%s", name);
    return 0;
}
static const char *ma_artist_of(int id) {            /* NULL = not answered yet */
    for (int i = 0; i < 32; i++) if (ma_art[i].id == id) return ma_art[i].name;
    return NULL;
}
static void ma_info_ask(int id) {                     /* once per ID */
    for (int i = 0; i < ma_info_asked_n && i < 256; i++) if (ma_info_asked[i] == id) return;
    ma_info_asked[ma_info_asked_n++ & 255] = id;
    SDL_Thread *t = SDL_CreateThread(ma_info_thread, "mainfo", (void *)(intptr_t)id); if (t) SDL_DetachThread(t);
}
#endif
static char g_cover_by[64];                          /* the artist shown on the cover ("by ...") */

#define COVER_PX 600
static gfx_tex *cv_tex;
static unsigned char cv_buf[COVER_PX * COVER_PX * 4];
static int cover_pending, g_cover_gen;
static col hue_col(float h) {                         /* hue 0..1 at full saturation, brightness 0.95 */
    float r = fabsf(h * 6 - 3) - 1, g = 2 - fabsf(h * 6 - 2), b = 2 - fabsf(h * 6 - 4);
    r = r < 0 ? 0 : r > 1 ? 1 : r; g = g < 0 ? 0 : g > 1 ? 1 : g; b = b < 0 ? 0 : b > 1 ? 1 : b;
    return C(0.25f + 0.70f * r, 0.25f + 0.70f * g, 0.25f + 0.70f * b, 1);
}
static col cover_title(char *title, size_t cap) {      /* the title on the cover and the colour that belongs to it (from the title) */
    const char *tt = song_title(g_song);
    snprintf(title, cap, "%s", tt[0] ? tt : (cur >= 0 && cur < npl ? pl[cur].label : "ngPlayer"));
    unsigned hs = 2166136261u; for (const char *q = title; *q; q++) hs = (hs ^ (unsigned char)*q) * 16777619u;
    return hue_col((float)(hs % 360) / 360.0f);
}
#if !defined(__EMSCRIPTEN__)
static void cover_fallback(void) {                    /* in the background: no GPU, so the bundled picture of the sound card is the cover (or, without one, a cover drawn on the CPU) until the app is open again and cover_render draws the real one */
    if (!g_song) return;
    char title[160]; col acc = cover_title(title, sizeof title);
    char rows[900]; { SongInfo si; song_info(g_song, &si); int n = 0, maid = (cur >= 0 && cur < npl) ? pl[cur].ma_id : 0;      /* the rows of the Info page: "LABEL<TAB>value" per line, the extra lines with an empty label */
        n += snprintf(rows + n, sizeof rows - n, "TRACKER\t%s\nFORMAT\t%s\nVOICES\t%d %s\nBEST PLAYED ON\t%s\n", si.tracker, si.format, si.voices, si.voice_unit, best_played_on(chip_kind()));
        if (maid > 0) n += snprintf(rows + n, sizeof rows - n, "MOD ARCHIVE\t#%d\n", maid);
        for (int i = 0; i < si.nextra && i < 3 && n < (int)sizeof rows - 100; i++) n += snprintf(rows + n, sizeof rows - n, "\t%s\n", si.extra[i]); }
    if (ios_media_set_cover_card(chip_kind(), title, g_cover_by, acc.r, acc.g, acc.b, rows, (cur >= 0 && cur < npl) ? FMT_NAME[entry_fmt(&pl[cur])] : "")) return;     /* the picture of the sound card (bundled with the app) with the title and the artist written on it */
    ios_media_set_cover_text(title, g_cover_by, acc.r, acc.g, acc.b, BG0.r, BG0.g, BG0.b);
}
#endif
static void cover_render(int dw, int dh) {
    if (!g_song) return;
    int kind = chip_kind();
    char title[160];
    col acc = cover_title(title, sizeof title);
    if (kind > 0) { c3_setup(kind - 1); c3_render(kind - 1, 0.0f, c3gl[kind - 1].color2, dw, dh); }       /* the card, front on, into the picture the Info page uses too */
    if (!cv_tex) cv_tex = gfx_tex_create(COVER_PX, COVER_PX, GFX_RGBA8, NULL, GFX_TARGET);
    if (!gfx_target_begin(cv_tex, BG0.r, BG0.g, BG0.b, 1)) return;
    gfx_set_params(COVER_PX, COVER_PX, 1.0f); gfx_set_texture(fonttex);
    set_additive(0);
    rect_grad(0, 0, COVER_PX, COVER_PX, mix(BG0, acc, 0.32f), BG0);
    const float fs = 40, maxw = 322, tx0 = 34;      /* the card on top; below it the text on the left (up to 3 lines of title, the artist) and the format picture on the right */
    char tl[3][160] = { "", "", "" }; int nl = 0;
    {   /* the title wrapped at maxw: words, at most 3 lines, the last one cut with "..." */
        const char *p = title;
        while (*p && nl < 3) {
            while (*p == ' ') p++;
            if (!*p) break;
            char cur_l[160] = ""; int n = 0, lastsp = -1, len = (int)strlen(p);
            for (int k = 1; k <= len && k < 159; k++) {
                memcpy(cur_l, p, (size_t)k); cur_l[k] = 0;
                if (text_width(cur_l, fs) > maxw) break;
                n = k; if (p[k] == ' ' || p[k] == 0) lastsp = k;
            }
            if (n == 0) n = 1;
            int cut = (n == len) ? n : (lastsp > 0 ? lastsp : n);
            memcpy(tl[nl], p, (size_t)cut); tl[nl][cut] = 0; p += cut; nl++;
        }
        if (*p) { while (*p == ' ') p++; if (*p) { char tmp[200]; snprintf(tmp, sizeof tmp, "%s%s", tl[nl - 1], p); snprintf(tl[nl - 1], sizeof tl[0], "%s", tmp); fit_text(tl[nl - 1], maxw, fs); } }
    }
    char byl[80] = ""; if (g_cover_by[0]) { snprintf(byl, sizeof byl, "%s", g_cover_by); fit_text(byl, maxw, 28); }
    const float cyc = 190.0f;
    set_additive(1); blob(300, cyc, 150, alpha(acc, 0.50f)); set_additive(0);
    if (kind > 0) {
        float cw = 500, chh = cw / c3_swing_aspect(kind - 1);
        if (chh > 230) { chh = 230; cw = chh * c3_swing_aspect(kind - 1); }
        tex_quad(c3_texture_swing(kind - 1), (COVER_PX - cw) / 2, cyc - chh / 2, cw, chh, C(1, 1, 1, 1));
    }
    float ty = 346;
    for (int k = 0; k < nl; k++) text(tx0, ty + (float)k * 48, fs, TXT, tl[k]);
    if (byl[0]) text(tx0, ty + (float)nl * 48 + 6, 28, DIM, byl);
    rect(tx0, 530, 90, 4, alpha(acc, 0.9f));
    text(tx0, 544, 26, acc, "ngPlayer");
    flush();
    gfx_read_pixels(COVER_PX, COVER_PX, cv_buf);
    gfx_target_end(cv_tex);
#ifdef __EMSCRIPTEN__
    web_media_set_cover(cv_buf, COVER_PX, COVER_PX, g_cover_gen);
#else
    ios_media_set_cover_icon((cur >= 0 && cur < npl) ? FMT_NAME[entry_fmt(&pl[cur])] : "");
    ios_media_set_cover(cv_buf, COVER_PX, COVER_PX);
#endif
}

#endif
#ifdef __EMSCRIPTEN__
static void media_sync(void) {
    static char mt[160], ma[96], mb[96]; static int mp = -1;
    if (g_hold && SDL_GetTicks() - g_hold_t > 700) g_hold = 0;      /* the element never answered: do not keep the song silent */
    const char *t = (cur >= 0 && cur < npl) ? pl[cur].label : "ngPlayer";
    int now = g_song && !g_paused && !g_ended;
    char artist[96] = "", album[96] = "";          /* the tracker the module was made with, and format and number of channels (CarPlay and the lock screen show these) */
    char by[64] = "";
    if (g_song) {
        header_sub(artist, sizeof artist); snprintf(album, sizeof album, "%s \xc2\xb7 %d channels", song_format(g_song), song_channels(g_song));
        int mid = (cur >= 0 && cur < npl) ? pl[cur].ma_id : 0;
        if (mid > 0) {                                  /* a Mod Archive song: its artist (once the answer is there) instead of the tracker */
            static int asked = -1; if (mid != asked) { asked = mid; web_ma_info(mid); }
            const char *a = ma_artist_of(mid);
            if (a && a[0]) { snprintf(artist, sizeof artist, "%s", a); snprintf(by, sizeof by, "%s", a); }
        }
    }
    snprintf(g_cover_by, sizeof g_cover_by, "%s", by);
    int kind = g_song ? chip_kind() : 0; static int mk = -1;
    int newsong = strcmp(t, mt) || strcmp(artist, ma) || strcmp(album, mb) || kind != mk;
    int changed = now != mp || newsong;
    if (newsong) { g_cover_gen++; cover_pending = kind > 0; }                    /* a new song: its own cover is drawn in the next frame */
    if (changed) { mp = now; mk = kind; snprintf(mt, sizeof mt, "%s", t); snprintf(ma, sizeof ma, "%s", artist); snprintf(mb, sizeof mb, "%s", album); web_media_update(mt, ma, mb, kind, g_cover_gen, now); }
    {   /* progress: push on every change, when the length became known, after a jump (seek) and every 15 s */
        double pos = (double)g_frames / g_rate, rate = now ? 1.0 : 0.0;
        Uint32 tn = SDL_GetTicks();
        double expect = ps_pos + (ps_rate > 0 ? (double)(tn - ps_t) / 1000.0 : 0.0);
        int jump = fabs(pos - expect) > 1.5;
        if (changed || g_len_s != ps_len || rate != ps_rate || jump || tn - ps_t > 15000) media_push_position(0);
    }
}
/* Commands from the lock screen: 0 play, 1 pause, 2 next, 3 previous; 4 = heartbeat from the silent audio element */
EMSCRIPTEN_KEEPALIVE void ng_web_media(int cmd) {
    if (cmd == 0) { if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); } else g_paused = 0; }
    else if (cmd == 1) g_paused = 1;
    else if (cmd == 2) next_user(1);
    else if (cmd == 3) next_user(-1);
    else if (cmd == 4) { ma_poll(); if (!shot) song_end_advance(); }      /* heartbeat, see web_media_setup */
    media_sync();
}
/* Timer that runs even while the screen is locked (iOS stops requestAnimationFrame, so iter() does not run): finishes a download (a new
 * random module), moves on when a song has ended and keeps the lock screen in sync. */
static void bg_tick(void *arg) {
    (void)arg;
    ma_poll();
    if (!shot) song_end_advance();
    media_sync();
    emscripten_async_call(bg_tick, NULL, 400);
}
#endif

#ifdef __EMSCRIPTEN__
/* Browsers (iOS Safari above all) only allow window.open and clipboard writes inside the handler of a user gesture. The menu click is
 * processed here in the main loop, after the event, so such a call is blocked. Instead the action is queued in the page and runs at the
 * next touchend/click of the same tap (kind 0: open the URL in a new tab, 1: copy the text); if that gesture was already over, it is
 * tried after 450 ms anyway (works on desktop browsers). */
static void web_on_gesture(int kind, const char *arg) {
    EM_ASM({
        var kind = $0;
        var arg = UTF8ToString($1);
        if (!Module.ngGq) {
            Module.ngGq = [];
            var run = function () { var q = Module.ngGq; var n = performance.now(); Module.ngGq = []; q.forEach(function (it) { if (n - it.t < 2500) it.f(); }); };
            window.addEventListener('touchend', run, true);
            window.addEventListener('click', run, true);
        }
        var copy = function (t) {
            var fb = function () {
                var a = document.createElement('textarea');
                a.value = t; a.style.position = 'fixed'; a.style.opacity = '0';
                document.body.appendChild(a); a.focus(); a.select();
                try { document.execCommand('copy'); } catch (e) {}
                document.body.removeChild(a);
            };
            if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(t).catch(fb); else fb();
        };
        var f = kind == 0 ? function () { window.open(arg, '_blank'); } : function () { copy(arg); };
        var item = {}; item.t = performance.now(); item.f = f;
        Module.ngGq.push(item);
        setTimeout(function () { var i = Module.ngGq.indexOf(item); if (i >= 0) { Module.ngGq.splice(i, 1); f(); } }, 450);
    }, kind, arg);
}
#endif

/* ---- Share: right click on a Mod Archive entry -> menu "Share" copies https://ngplayer.org/player/#<ID> to the clipboard ---- */
static void share_link(int idx) { if (pl[idx].ma_id > 0) share_id(pl[idx].ma_id); else share_path(pl[idx].path); }
static void share_path(const char *path) {        /* a file: its full path goes to the clipboard */
#ifndef __EMSCRIPTEN__
    char ab[PATH_MAX]; if (!path || !*path) return;
    SDL_SetClipboardText(realpath(path, ab) ? ab : path);
    snprintf(toast_txt, sizeof toast_txt, "Path copied"); toast_t = 2.0f;
#else
    (void)path;
#endif
}
static void share_id(int id) {
    char url[96]; snprintf(url, sizeof url, "https://ngplayer.org/player/#%d", id);
#ifdef __EMSCRIPTEN__
    web_on_gesture(1, url);
#else
    SDL_SetClipboardText(url);
#endif
    snprintf(toast_txt, sizeof toast_txt, "Link copied"); toast_t = 2.0f;
}
/* Info: open the module page on The Mod Archive in the browser */
static void info_open(int idx) {
    char url[128]; snprintf(url, sizeof url, "https://modarchive.org/index.php?request=view_by_moduleid&query=%d", pl[idx].ma_id);
#ifdef __EMSCRIPTEN__
    web_on_gesture(0, url);
#else
    SDL_OpenURL(url);
#endif
}

/* ---- the Info page, one of the views: the sound card (swinging) on the left, title, tracker, format, voices and the technical details of the file on the right ---- */
static const char *best_played_on(int kind) {            /* the hardware the module sounds best on: the sound card shown on the left (chip_kind_of) */
    static const char *const best[11] = { "COMMODORE AMIGA", "GRAVIS ULTRASOUND (FORTE GF1)", "GRAVIS ULTRASOUND PnP (AMD INTERWAVE)", "TERRATEC EWS 64", "ADLIB GOLD 1000", "COMMODORE AMIGA", "ROLAND SOUND CANVAS", "ROLAND MT-32", "SOUND BLASTER AWE32", "ROLAND SC-88", "YAMAHA MU80" };
    return best[kind >= 0 && kind < 11 ? kind : 1];
}
static void draw_info_tv(float x, float y, float w, float h) {
    card(x, y, w, h, 0);
    view_switch(x, y, w);
    static const Song *isong; static int icur = -2; static SongInfo isi; static char ilabel[128]; static int ikind;
    if (!g_song) { text(x + 24, y + h / 2 - 8, 16, DIM, "no module"); return; }
    if (isong != g_song || icur != cur) {
        isong = g_song; icur = cur; song_info(g_song, &isi);
        snprintf(ilabel, sizeof ilabel, "%s", real_title(isi.title)[0] ? real_title(isi.title) : cur_name(""));
    }
    ikind = chip_kind();                                                    /* (every frame: the output can change what the file is meant for) */
    { const char *tc = getenv("NGPLAYER_TEST_CHIP"); if (tc) ikind = atoi(tc); }          /* test hook: another card kind (0 = Paula strip, 1 .. 5 the 3D cards) */
    /* the room: the sound card (swinging) takes the left part at the largest size that fits, the text column the rest, centred in the height */
    const float top = 40;
    const int narrow = w < 520;                                               /* upright phone: the card on top (a band of 30 percent), the table below it at the full width */
    float boxw = narrow ? w - 24 : fminf(w * 0.46f, w - 400.0f), boxh = narrow ? fminf(h * 0.36f, 180.0f) : h - top - 16;           /* the cards differ in width (a flat strip, wide expansion cards, a compact computer): the column is as wide as the text on the right allows */
    if (!narrow && boxw < w * 0.34f) boxw = w * 0.34f;                        /* (all sizes here are view units: this card is about 757 wide on the Apple TV) */
    int maid = cur >= 0 && cur < npl ? pl[cur].ma_id : 0;                            /* a Mod Archive module: its ID is a row of the table too (to find it again) */
    int nrow = 4 + (maid > 0);
    if (narrow) { float need1 = 40.0f + 12 + nrow * 30.0f + 4 + 12 + (isi.nextra > 0 ? isi.nextra : 0) * 25.0f; float mx = h - top - 12 - 0.62f * need1; if (boxh > mx) boxh = mx; if (boxh < 60) boxh = 60; }      /* the model gets what the table does not need (never so much that its rows run out of the card) */
    float chh = fminf(boxh / 1.12f, 400.0f), cw = chips_width_k(ikind, chh);
    if (cw > boxw - 24) { chh *= (boxw - 24) / cw; cw = boxw - 24; }
    /* every card is centred by what is visible: where the drawn picture sits inside its box differs by kind (measured: the vertical centre of the picture as a fraction of the height, from the top of the box) */
    static const float vcen[11] = { 0.50f, 0.625f, 0.615f, 0.618f, 0.608f, 0.628f, 0.636f, 0.625f, 0.628f, 0.628f, 0.628f };
    float vc = ikind >= 0 && ikind < 11 ? vcen[ikind] : 0.56f;
    chip_swing = 1; draw_chip_k(ikind, x + (boxw - cw) / 2 + 8, y + top + boxh / 2 - vc * chh, chh, 0.0f); chip_swing = 0;
    float rx = narrow ? x + 18 : x + boxw + 12, rw = narrow ? w - 36 : w - boxw - 12 - 28;
    float k = fminf(h / 330.0f, 1.45f); if (k < 0.8f) k = 0.8f;
    if (narrow) { k = (h - top - boxh - 12) / (40.0f + 12 + nrow * 30.0f + 4 + 12 + (isi.nextra > 0 ? isi.nextra : 0) * 25.0f); if (k > 1.2f) k = 1.2f; if (k < 0.6f) k = 0.6f; }
    float need = 40 * k + 12 * k + nrow * 30 * k + 4 * k + 12 * k + (isi.nextra > 0 ? isi.nextra : 0) * 25 * k;
    float ty = narrow ? y + top + boxh + 6 : y + top + (boxh - need) / 2; if (ty < y + top) ty = y + top;
    char title[128]; snprintf(title, sizeof title, "%s", ilabel); fit_text(title, rw, 26 * k);
    text(rx, ty, 26 * k, TXT, title);
    ty += 40 * k; rect(rx, ty, rw, 1, alpha(EDGE, 0.5f)); ty += 12 * k;
    char vb[64]; snprintf(vb, sizeof vb, "%d %s", isi.voices, isi.voice_unit);
    char mb[32]; snprintf(mb, sizeof mb, "#%d", maid);
    const char *lab[5] = { "TRACKER", "FORMAT", "VOICES", "BEST PLAYED ON", "MOD ARCHIVE" }, *val[5] = { isi.tracker, isi.format, vb, best_played_on(ikind), mb };
    float vcol = 112 * k;                                                              /* the value column: right of the longest label */
    for (int i = 0; i < nrow; i++) { float lw = text_width(lab[i], 12 * k) + 16 * k; if (lw > vcol) vcol = lw; }
    for (int i = 0; i < nrow; i++) {
        text(rx, ty + 3 * k, 12 * k, FAINT, lab[i]);
        char v[96]; snprintf(v, sizeof v, "%s", val[i]);
        if (i == 3 && !strncmp(v, "GRAVIS ULTRASOUND", 17) && text_width(v, 16 * k) > rw - vcol) { char t[96]; snprintf(t, sizeof t, "GUS%s", v + 17); snprintf(v, sizeof v, "%s", t); }      /* too long for the column: GUS instead of GRAVIS ULTRASOUND */
        fit_text(v, rw - vcol, 16 * k);
        if (i == 4 && !NG_TV) {                                                      /* the Mod Archive ID is a link to the module page (the Apple TV has no pointer) */
            float vx = rx + vcol, vs = 16 * k, tw = text_width(v, vs);
            int hv = hit(vx - 4, ty - 3, tw + 8, vs + 8);
            text(vx, ty, vs, hv ? TXT : VC[0], v);
            rect(vx, ty + vs + 2, tw, 1, alpha(hv ? TXT : VC[0], 0.7f));
            if (clicked(vx - 4, ty - 3, tw + 8, vs + 8)) { info_open(cur); click = 0; }
        }
        else text(rx + vcol, ty, 16 * k, TXT, v);
        ty += 30 * k;
    }
    ty += 4 * k; rect(rx, ty, rw, 1, alpha(EDGE, 0.5f)); ty += 12 * k;
    for (int i = 0; i < isi.nextra && ty < y + h - 22 * k; i++) {
        char v[96]; snprintf(v, sizeof v, "%s", isi.extra[i]); fit_text(v, rw, 15 * k);
        text(rx, ty, 15 * k, i == 0 ? VC[0] : DIM, v); ty += 25 * k;
    }
}

static void draw_ctx_menu(void) {
    if (ctx_favk >= 0 && ctx_favk < g_nfav) {                              /* the menu of a favorite */
        static const char *const fi[4] = { "Share", "Remove favorite", "Play on...", "Rename" };
        int act[4], n = fav_ctx_acts(ctx_favk, act);
        rrect(ctx_x - 1, ctx_y - 1, CTX_W + 2, n * CTX_ROW + 4, 9, alpha(EDGE, 0.9f));
        rrect(ctx_x, ctx_y, CTX_W, n * CTX_ROW + 2, 8, CARDHI);
        for (int j = 0; j < n; j++) {
            float iy = ctx_y + 1 + j * CTX_ROW;
            int hv = mx >= ctx_x && mx < ctx_x + CTX_W && my >= iy && my < iy + CTX_ROW;
            if (hv) rrect(ctx_x + 3, iy + 2, CTX_W - 6, CTX_ROW - 4, 6, alpha(VC[0], 0.22f));
            text(ctx_x + 14, iy + 7, 14, act[j] == 1 ? (hv ? WARN : alpha(WARN, 0.75f)) : (hv ? TXT : DIM), fi[act[j]]);
        }
    }
    if (fdev_k >= 0 && fdev_k < g_nfav) {                                  /* "Play on": Default, SoundFont, every MIDI output; the chosen one is marked */
        int nr = 2 + ms_n; float hgt = nr * CTX_ROW + 2;
        rrect(fdev_x - 1, fdev_y - 1, FDEV_W + 2, hgt + 2, 9, alpha(EDGE, 0.9f));
        rrect(fdev_x, fdev_y, FDEV_W, hgt, 8, CARDHI);
        for (int j = 0; j < nr; j++) {
            float iy = fdev_y + 1 + j * CTX_ROW;
            int hv = mx >= fdev_x && mx < fdev_x + FDEV_W && my >= iy && my < iy + CTX_ROW;
            const char *key = j == 0 ? "" : j == 1 ? "sf" : ms_port[j - 2].key;
            char nm[80], lb[100];
            if (j == 0) snprintf(nm, sizeof nm, "Default (Setup)"); else if (j == 1) snprintf(nm, sizeof nm, "SoundFont"); else { const char *l = ml_get(key); snprintf(nm, sizeof nm, "%s", l ? l : ms_port[j - 2].client); }
            snprintf(lb, sizeof lb, "%s%s", !strcmp(g_fav[fdev_k].dev, key) ? "\xb7 " : "", nm); fit_text(lb, FDEV_W - 28, 14);
            if (hv) rrect(fdev_x + 3, iy + 2, FDEV_W - 6, CTX_ROW - 4, 6, alpha(VC[0], 0.22f));
            text(fdev_x + 14, iy + 7, 14, hv ? TXT : DIM, lb);
        }
    }
    if (ctx_idx >= 0 && ctx_idx < npl) {
        const char *item[5] = { "Share", "", "Info", "Remove", fav_find_entry(ctx_idx) >= 0 ? "Remove favorite" : "Add favorite" };
        int act[5], n = ctx_acts(ctx_idx, act);
        rrect(ctx_x - 1, ctx_y - 1, CTX_W + 2, CTX_H(ctx_idx) + 2, 9, alpha(EDGE, 0.9f));
        rrect(ctx_x, ctx_y, CTX_W, CTX_H(ctx_idx), 8, CARDHI);
        for (int j = 0; j < n; j++) {
            float iy = ctx_y + 1 + j * CTX_ROW;
            int hv = mx >= ctx_x && mx < ctx_x + CTX_W && my >= iy && my < iy + CTX_ROW;
            if (hv) rrect(ctx_x + 3, iy + 2, CTX_W - 6, CTX_ROW - 4, 6, alpha(VC[0], 0.22f));
            text(ctx_x + 14, iy + 7, 14, act[j] == 3 ? (hv ? WARN : alpha(WARN, 0.75f)) : (hv ? TXT : DIM), item[act[j]]);
        }
    }
    if (fr_edit >= 0) {                                                    /* renaming a favorite */
        float bx, by, bw, bh; fr_box(&bx, &by, &bw, &bh);
        rect(0, 0, view_w, view_h, alpha(BG0, 0.55f));
        rrect(bx - 1, by - 1, bw + 2, bh + 2, 13, alpha(EDGE, 0.9f)); rrect(bx, by, bw, bh, 12, CARDHI);
        text(bx + 20, by + 14, 13, DIM, "RENAME FAVORITE");
        rrect(bx + 16, by + 40, bw - 32, 32, 8, alpha(BG0, 0.8f));
        {   /* the text with the cursor at its place; a name longer than the field scrolls so that the cursor stays in view */
            float fw = bw - 56; char pre[96]; snprintf(pre, sizeof pre, "%.*s", fr_pos, fr_buf);
            float cx = text_width(pre, 15), off = cx > fw - 6 ? cx - (fw - 6) : 0;
            flush(); gfx_set_clip(bx + 20, by + 40, bw - 40, 32);
            text(bx + 28 - off, by + 47, 15, TXT, fr_buf);
            if ((int)(SDL_GetTicks() / 450) & 1) rect(bx + 28 + cx - off, by + 46, 2, 18, VC[0]);
            flush(); gfx_set_clip(0, 0, 0, 0);
        }
        text(bx + 20, by + 84, 11, FAINT, bw < 400 ? "Enter saves  \xb7  Esc cancels" : "Arrows / Home / End / Delete move and edit  \xb7  Enter saves  \xb7  Esc cancels");
    }
    if (toast_t > 0) {
        toast_t -= (float)g_dt;
        float w = text_width(toast_txt, 14) + 32, x = (view_w - w) / 2, y = view_h - 70;
        rrect(x, y, w, 32, 10, alpha(CARDHI, 0.96f));
        text(x + 16, y + 8, 14, OKC, toast_txt);
    }
}

#ifndef __EMSCRIPTEN__
/* ---- One player instance: a second start (a double click in the file manager, "open with") hands its files to the running player and exits.
 * The two talk over a Unix socket in the user's runtime directory: lines "OPEN <absolute path>" (add and play) and "RAISE" (bring the window forward). ---- */
#ifndef _WIN32
static int ipc_fd = -1; static char ipc_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
#endif
static void ipc_log(const char *what, const char *arg) {
    const char *lp = getenv("NGPLAYER_IPC_LOG"); if (!lp) return;           /* test hook: a log of what the socket received */
    FILE *f = fopen(lp, "a"); if (f) { fprintf(f, "%s %s\n", what, arg ? arg : ""); fclose(f); }
}
#ifndef _WIN32
static void ipc_sockpath(void) {
    const char *r = getenv("XDG_RUNTIME_DIR"), *o = getenv("NGPLAYER_SOCKET");     /* NGPLAYER_SOCKET: another socket path (tests, several players) */
    if (o && *o) snprintf(ipc_path, sizeof ipc_path, "%s", o);
    else if (r && *r) snprintf(ipc_path, sizeof ipc_path, "%s/ngplayer.sock", r); else snprintf(ipc_path, sizeof ipc_path, "/tmp/ngplayer-%u.sock", (unsigned)getuid());
}
static int ipc_connect(void) {
    ipc_sockpath();
    int fd = socket(AF_UNIX, SOCK_STREAM, 0); if (fd < 0) return -1;
    struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; snprintf(a.sun_path, sizeof a.sun_path, "%s", ipc_path);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return -1; }
    return fd;
}
#endif
/* hand over: every argument that is a path (made absolute), or just RAISE; returns 1 when a running player took it */
static int url_ma_id(const char *u);
static int g_link_id;                                  /* a Mod Archive ID from a link (ngplayer://192184, https://ngplayer.org/player/#192184) that waits for the main loop */
static int ipc_forward(int npaths, char **paths) {
#ifndef _WIN32
    int fd = ipc_connect(); if (fd < 0) return 0;
#endif
    char msg[8192]; size_t n = 0;
    for (int i = 0; i < npaths && n + PATH_MAX + 8 < sizeof msg; i++) {
        { int lid = url_ma_id(paths[i]); if (lid > 0) { n += (size_t)snprintf(msg + n, sizeof msg - n, "MA %d\n", lid); continue; } }      /* a link: the running player loads that module */
        char rp[PATH_MAX]; if (!realpath(paths[i], rp)) continue;
        n += (size_t)snprintf(msg + n, sizeof msg - n, "OPEN %s\n", rp);
    }
    if (!n) n = (size_t)snprintf(msg, sizeof msg, "RAISE\n");
#ifdef _WIN32
    return win_ipc_send(msg, n);                                          /* Windows: a named pipe instead of the Unix socket */
#else
    int ok = write(fd, msg, n) == (ssize_t)n; close(fd);
    return ok;
#endif
}
#ifdef _WIN32
static void ipc_listen(void) { win_ipc_listen(); }
static void ipc_close(void) { win_ipc_close(); }
#else
static void ipc_listen(void) {
    ipc_sockpath();
    unlink(ipc_path);                                                       /* a stale socket of a player that did not exit cleanly */
    int fd = socket(AF_UNIX, SOCK_STREAM, 0); if (fd < 0) return;
    struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; snprintf(a.sun_path, sizeof a.sun_path, "%s", ipc_path);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8)) { close(fd); return; }
    chmod(ipc_path, 0600);
    int fl = fcntl(fd, F_GETFL); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    ipc_fd = fd;
}
static void ipc_close(void) { if (ipc_fd >= 0) { close(ipc_fd); ipc_fd = -1; unlink(ipc_path); } }
#endif
/* a file or folder from outside: play it (an entry that is in the list already is just played) */
static void open_external(const char *path, int play) {       /* play = 0: only add it to the list (the 2nd, 3rd ... file of one hand-over) */
    char rp[PATH_MAX]; if (!realpath(path, rp)) return;
    struct stat st; if (stat(rp, &st)) return;
    if (S_ISREG(st.st_mode)) {
        for (int i = 0; i < npl; i++) {
            char ep[PATH_MAX];
            if (!pl[i].ma_id && pl[i].path && realpath(pl[i].path, ep) && !strcmp(ep, rp)) { if (play) play_index(i); return; }
        }
    }
    int was = npl;
    add_path(rp, 0);
    if (play && npl > was) play_index(was);
}
static void ipc_poll(void) {
#ifndef _WIN32
    if (ipc_fd < 0) return;
#endif
    for (int k = 0; k < 4; k++) {
#ifdef _WIN32
        char buf[8192]; if (win_ipc_read(buf, sizeof buf) <= 0) return;
#else
        int c = accept(ipc_fd, NULL, NULL); if (c < 0) return;
        char buf[8192]; size_t n = 0; struct pollfd p = { c, POLLIN, 0 };
        while (n < sizeof buf - 1 && poll(&p, 1, 100) > 0) { ssize_t r = read(c, buf + n, sizeof buf - 1 - n); if (r <= 0) break; n += (size_t)r; }
        close(c); buf[n] = 0;
#endif
        int first = 1;
        for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
            if (!strncmp(line, "OPEN ", 5) && line[5]) { ipc_log("OPEN", line + 5); open_external(line + 5, first); first = 0; if (cur >= 0 && cur < npl) ipc_log("PLAYING", pl[cur].label); }
            else if (!strncmp(line, "MA ", 3)) { int id = atoi(line + 3); ipc_log("MA", line + 3); if (id > 0) g_link_id = id; }
            else if (!strcmp(line, "RAISE")) ipc_log("RAISE", NULL);
        }
        if (win) { SDL_RestoreWindow(win); SDL_RaiseWindow(win); }
    }
}
#endif
static int g_launch_bg;                                    /* iOS: the app was started in the background: no song starts by itself until it comes to the foreground or gets a play command */
#if defined(__APPLE__) && TARGET_OS_IPHONE
/* iOS: the lock screen / CarPlay. Title, artist (the tracker) and position go to Now Playing when something changed (and every 15 s); the remote commands
 * (0 play, 1 pause, 2 next, 3 previous) are picked up here. While the app is in the background nothing is drawn (iOS does not allow OpenGL there), the
 * audio, the song change and this sync go on. */
static volatile int g_bg;
/* called by SDL on the main thread the moment iOS says so (before the event queue): from WILLENTERBACKGROUND on no OpenGL call may follow */
static int ios_bg_watch(void *ud, SDL_Event *e) {
    (void)ud;
    if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) g_bg = 1;
    else if (e->type == SDL_APP_DIDENTERFOREGROUND) g_bg = 0;
    return 0;
}
/* The length of the song for the lock screen: a second instance of the song is rendered to its end in small slices (2 ms per frame, with the audio device locked, so
 * that it never runs at the same time as the audio callback). Same rule as in the web build: only the replayers that keep all their state in their own instance. */
static Song *g_probe; static unsigned long long g_probe_frames;
static double g_len_s;                      /* > 0: length in seconds, 0: still being measured, -1: not available */
static int probe_run(double ms) {
    static int16_t buf[2048 * 2];
    Uint64 t0 = SDL_GetPerformanceCounter(), fq = SDL_GetPerformanceFrequency();
    for (;;) {
        if (g_dev) SDL_LockAudioDevice(g_dev);
        int got = song_render(g_probe, buf, 2048);
        if (g_dev) SDL_UnlockAudioDevice(g_dev);
        if (got > 0) g_probe_frames += (unsigned)got;
        if (got <= 0 || g_probe_frames > (unsigned long long)g_rate * 3600) {
            g_len_s = got <= 0 ? (double)g_probe_frames / g_rate : -1;
            song_close(g_probe); g_probe = NULL;
            return 1;
        }
        if ((SDL_GetPerformanceCounter() - t0) * 1000.0 / fq >= ms) return 0;
    }
}
static void probe_start(int idx) {
    if (g_probe) { song_close(g_probe); g_probe = NULL; }
    g_len_s = 0; g_probe_frames = 0;
    if (idx < 0 || idx >= npl || !g_song) { g_len_s = -1; return; }
    const char *f = song_format(g_song);
    if (!strcmp(f, "TFMX") || !strcmp(f, "DMF") || !strcmp(f, "AHX")) { g_len_s = -1; return; }
    char err[64] = "";
    g_probe = song_open_sub(pl[idx].path, g_rate, g_open_sub, err, sizeof err);
    if (!g_probe) g_len_s = -1;
}
/* The audio output after a change of the route (CarPlay cable out, Bluetooth in ...) or an interruption (call, Siri): the output of SDL does not come back by itself, the
 * sound stayed away until the app was closed. It is opened again (the song goes on where it is); if the route fell back to the built-in speaker the player pauses first
 * (headphones / car gone: do not start to play loudly from the phone). A watchdog does the same when a song should be playing but the audio callback stands still. */
static void audio_recover(void) {
    ios_audio_longform();
    if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
    SDL_AudioSpec want, have; SDL_zero(want); SDL_zero(have);
    want.freq = g_rate; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = AUDIO_SAMPLES; want.callback = audio_cb;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    ios_audio_longform();
    if (g_dev) SDL_PauseAudioDevice(g_dev, 0);
    net_log("audio output opened again (%s)", g_dev ? "ok" : SDL_GetError());
}
static void audio_watch(void) {
    static Uint32 recover_at, last_t, last_try; static unsigned last_seq;
    Uint32 tn = SDL_GetTicks();
    int ev = ios_audio_event_poll();
    if (ev && tn - last_try < 1500) ev = 0;                                 /* the notifications that our own reopening causes */
    if (ev) { if (ev & 2) g_paused = 1; recover_at = tn + 400; }          /* a moment for the new route to settle */
    if (recover_at && !g_paused && (int)(tn - recover_at) >= 0) { recover_at = 0; audio_recover(); last_try = tn; last_t = tn; }   /* paused: do not reopen the output (that takes the audio session from the app that plays now); done when playing again */
    int should = g_song && !g_paused && !g_ended;
    if (!should || g_cb_seq != last_seq) { last_seq = g_cb_seq; last_t = tn; return; }
    if (tn - last_t > 2000 && tn - last_try > 5000) { last_try = tn; last_t = tn; net_log("audio callback stands still, reopening the output"); audio_recover(); }
}
#endif
#if NG_TOUCHOS
/* The titles of the kept Mod Archive modules (the entries of the list read from Documents/Music/modarchive at the start are only called "ModArchive #id"): a worker thread opens one
 * module after the other and reads its title; the main loop puts the titles into the labels. The thread works on its own copy of the paths and IDs. */
#define TQN 256
static struct { int id; char t[128]; } tq[TQN];
static volatile int tq_n;
static struct { int id; char *path; } tw[TQN]; static int tw_n;
static int titles_thread(void *p) {
    (void)p;
    for (int i = 0; i < tw_n; i++) {
        char err[64] = ""; Song *s = song_open(tw[i].path, g_rate, err, sizeof err);
        if (!s) continue;
        const char *t = song_title(s);
        net_log("title of #%d: '%s'", tw[i].id, t ? t : "");
        if (t && t[0] && tq_n < TQN) { tq[tq_n].id = tw[i].id; snprintf(tq[tq_n].t, sizeof tq[tq_n].t, "%s", t); __sync_synchronize(); tq_n++; }
        song_close(s);
    }
    return 0;
}
static void ma_titles_start(void) {
    for (int i = 0; i < npl && tw_n < TQN; i++)
        if (pl[i].ma_id > 0 && pl[i].path && !strncmp(pl[i].label, "ModArchive #", 12)) { tw[tw_n].id = pl[i].ma_id; tw[tw_n].path = strdup(pl[i].path); tw_n++; }
    if (tw_n) { SDL_Thread *t = SDL_CreateThread(titles_thread, "titles", NULL); if (t) SDL_DetachThread(t); }
}
static void ma_titles_apply(void) {
    static int done;
    for (; done < tq_n; done++)
        for (int i = 0; i < npl; i++)
            if (pl[i].ma_id == tq[done].id && !strncmp(pl[i].label, "ModArchive #", 12)) snprintf(pl[i].label, sizeof pl[i].label, "%s", tq[done].t);
}
#endif
#ifdef __ANDROID__
/* The media notification (Java: NgService): title, artist, state; its buttons (and the headset) come back as commands. */
static void android_media_sync(void) {
    ma_titles_apply();
    int c; while ((c = android_media_poll()) >= 0) {
        if (c == 0) { if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); } else g_paused = 0; }
        else if (c == 1) g_paused = 1;
        else if (c == 2) next_user(1);
        else if (c == 3) next_user(-1);
    }
    static char mt[160], ma[96], mb[96]; static int mp = -1; static Uint32 mt0;
    const char *t = (cur >= 0 && cur < npl) ? pl[cur].label : "ngPlayer";
    int now = g_song && !g_paused && !g_ended;
    char artist[96] = "", album[96] = "";
    if (g_song) { header_sub(artist, sizeof artist); snprintf(album, sizeof album, "%s \xc2\xb7 %d channels", song_format(g_song), song_channels(g_song)); }
    Uint32 tn = SDL_GetTicks();
    int newsong = strcmp(t, mt) || strcmp(artist, ma) || strcmp(album, mb);
    if (now != mp || newsong || tn - mt0 > 15000) {
        mp = now; mt0 = tn; snprintf(mt, sizeof mt, "%s", t); snprintf(ma, sizeof ma, "%s", artist); snprintf(mb, sizeof mb, "%s", album);
        android_media_update(mt, ma, mb, now, (double)g_frames / g_rate, 0);
    }
}
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
/* the first song after a start in the background: the first entry of the list, or a random module */
static void ios_start_idle(void) {
    if (g_song || ma_busy()) return;
    if (npl && !(pl[0].ma_id > 0 && access(pl[0].path, R_OK))) play_index(0); else if (!npl) ma_random();
}
static void ios_media_sync(void) {
    ma_titles_apply();
    audio_watch();
    if (g_launch_bg && ios_app_active()) { g_launch_bg = 0; ios_start_idle(); }        /* the user opened the app: now it may start */
    ios_media_modes(g_rand, g_rpt);                              /* the state of the CarPlay shuffle / repeat buttons */
    int c; while ((c = ios_media_poll()) >= 0) {
        if (c == 0) { if (g_launch_bg && !g_song) { g_launch_bg = 0; ios_start_idle(); } if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); } else g_paused = 0; if (!g_dev || SDL_GetAudioDeviceStatus(g_dev) != SDL_AUDIO_PLAYING) audio_recover(); }
        else if (c == 1) g_paused = 1;
        else if (c == 2) next_user(1);
        else if (c == 3) next_user(-1);
        else if (c == 4) tv_dice();                              /* CarPlay: "Random module" */
        else if (c == 5) rand_toggle();                          /* CarPlay: shuffle button (= RND) */
        else if (c == 6) rpt_cycle();                            /* CarPlay: repeat button (= RPT) */
        else if (c >= 1000) { if (c - 1000 < npl) play_index(c - 1000); }          /* CarPlay: a song of the list (1000 + its number) */
    }
    { static int lc = -2, ln = -1, was; int up = ios_carplay_connected();      /* the first CarPlay screen: a window of the list (two songs before the playing one, then the following), sent when it or the playing song changes */
      if (up && (!was || lc != cur || ln != npl)) { lc = cur; ln = npl; int st = cur > 2 ? cur - 2 : 0, n = npl - st; if (n > 100) n = 100; if (n < 0) n = 0; const char *lab[100], *tag[100]; unsigned rgb[100]; for (int i = 0; i < n; i++) { lab[i] = pl[st + i].label; int f = entry_fmt(&pl[st + i]); if (f > 0 && f < FMT_COUNT) { tag[i] = FMT_NAME[f]; rgb[i] = ((unsigned)(FMT_COL[f].r * 255.0f + 0.5f) << 16) | ((unsigned)(FMT_COL[f].g * 255.0f + 0.5f) << 8) | (unsigned)(FMT_COL[f].b * 255.0f + 0.5f); } else { tag[i] = ""; rgb[i] = 0; } } ios_media_set_list(st, n, lab, tag, rgb, cur); }
      was = up; }
    { static int cc; if (!cc && g_song && getenv("NGPLAYER_TEST_COVERCARD")) { cc = 1; cover_fallback(); } }         /* test hook: the cover of the background (the information screen with the card) also in the foreground */
    if (g_probe) probe_run(2);                                  /* a few ms of the length measurement per frame */
    static char mt[160], ma[96], mb[96]; static int mp = -1; static Uint32 mt0; static double mlen = -2;
    if (g_song && cur >= 0 && cur < npl && pl[cur].ma_id > 0) {      /* a Mod Archive song: the list shows its title, not "ModArchive #id" (also after a restart) */
        const char *tt = song_title(g_song); if (tt && tt[0] && strcmp(pl[cur].label, tt)) snprintf(pl[cur].label, sizeof pl[cur].label, "%s", tt);
    }
    const char *t = (cur >= 0 && cur < npl) ? pl[cur].label : "ngPlayer";
    int now = g_song && !g_paused && !g_ended;
    char artist[96] = "", album[96] = "";
    char by[64] = "";
    if (g_song) {
        header_sub(artist, sizeof artist); snprintf(album, sizeof album, "%s \xc2\xb7 %d channels", song_format(g_song), song_channels(g_song));
        int mid = (cur >= 0 && cur < npl) ? pl[cur].ma_id : 0;
        if (mid > 0) {                                  /* a Mod Archive song: its artist (once the answer is there) instead of the tracker */
            ma_info_ask(mid);
            const char *ar = ma_artist_of(mid);
            if (ar && ar[0]) { snprintf(artist, sizeof artist, "%s", ar); snprintf(by, sizeof by, "%s", ar); }
        }
    }
    snprintf(g_cover_by, sizeof g_cover_by, "%s", by);
    Uint32 tn = SDL_GetTicks();
    int newsong = strcmp(t, mt) || strcmp(artist, ma) || strcmp(album, mb);
    int cp = ios_carplay_connected(); static int cp_was;
    if (newsong) { ios_media_set_cover(NULL, 0, 0); g_cover_gen++; cover_pending = g_song != NULL && !cp; if (g_song && (g_bg || cp)) cover_fallback(); }      /* the cover of the previous song goes, the new one is drawn in the next frame (in the background: a cover from the CPU first, cover_pending stays) */
    else if (cp != cp_was && g_song) { if (cp) { cover_pending = 0; cover_fallback(); } else cover_pending = 1; }      /* CarPlay connected / gone while a song plays: the information screen (the stop motion) now, or the picture of the GPU again */
    cp_was = cp;
    if (now != mp || newsong || g_len_s != mlen || tn - mt0 > 15000) {
        mlen = g_len_s; mp = now; mt0 = tn; snprintf(mt, sizeof mt, "%s", t); snprintf(ma, sizeof ma, "%s", artist); snprintf(mb, sizeof mb, "%s", album);
        ios_media_update(mt, ma, mb, now, (double)g_frames / g_rate, g_len_s > 0 ? g_len_s : 0);
    }
}
#endif
#if defined(__APPLE__) && TARGET_OS_OSX
/* The Mac app: the media keys and the Now Playing display of the system (title, tracker, position); no cover and no length yet */
static void mac_media_sync(void) {
    int c; while ((c = mac_media_poll()) >= 0) {
        if (c == 0) { if (g_ended) { if (cur >= 0) play_index_sub(cur, g_open_sub); } else g_paused = 0; }
        else if (c == 1) g_paused = 1;
        else if (c == 2) next_user(1);
        else if (c == 3) next_user(-1);
    }
    static char mt[160], ma[96], mb[96]; static int mp = -1; static Uint32 mt0;
    const char *t = (cur >= 0 && cur < npl) ? pl[cur].label : "ngPlayer";
    int now = g_song && !g_paused && !g_ended;
    char artist[96] = "", album[96] = "";
    if (g_song) { header_sub(artist, sizeof artist); snprintf(album, sizeof album, "%s \xc2\xb7 %d channels", song_format(g_song), song_channels(g_song)); }
    Uint32 tn = SDL_GetTicks();
    int newsong = strcmp(t, mt) || strcmp(artist, ma) || strcmp(album, mb);
    if (now != mp || newsong || tn - mt0 > 15000) {
        mp = now; mt0 = tn; snprintf(mt, sizeof mt, "%s", t); snprintf(ma, sizeof ma, "%s", artist); snprintf(mb, sizeof mb, "%s", album);
        mac_media_update(mt, ma, mb, now, (double)g_frames / g_rate, 0);
    }
}
#endif
#ifndef __EMSCRIPTEN__
/* The Mod Archive ID in a link: .../player/#160140 (also #ma=160140 / #id=160140), .../m/160140 or ngplayer://160140. 0 = not a link of ours. */
__attribute__((unused)) static int url_ma_id(const char *u) {
    if (!u || (strncmp(u, "ngplayer:", 9) && !(!strncmp(u, "http", 4) && strstr(u, "://ngplayer.org/")))) return 0;       /* only the links of our own site and scheme */
    const char *h = strchr(u, '#');
    if (h) { h++; if (!strncmp(h, "ma=", 3) || !strncmp(h, "id=", 3)) h += 3; char *e; long v = strtol(h, &e, 10); if (e != h && v > 0 && v < 100000000 && (*e == 0 || *e == '&' || *e == '/')) return (int)v; }
    const char *m = strstr(u, "/m/"); if (m) { long v = strtol(m + 3, NULL, 10); if (v > 0 && v < 100000000) return (int)v; }
    if (!strncmp(u, "ngplayer://", 11)) { long v = strtol(u + 11, NULL, 10); if (v > 0 && v < 100000000) return (int)v; }
    return 0;
}
/* a link of ours (the web player's "Open in ngPlayer" button, a browser, the command line): the module of its ID plays (one that is in the list already just plays) */
static void open_ma_link(int id) {
    for (int i = 0; i < npl; i++) if (pl[i].ma_id == id) { play_index(i); return; }
    snprintf(ma_buf, sizeof ma_buf, "%d", id); ma_len = (int)strlen(ma_buf); ma_start();
}
#endif
static void iter(void) {
#ifndef __EMSCRIPTEN__
    if (g_link_id) { int id = g_link_id; g_link_id = 0; open_ma_link(id); }
#endif
    { static int once; if (!once) { once = 1; if (getenv("NGPLAYER_TEST_MATAB")) g_pltab = 1; if (getenv("NGPLAYER_TEST_FAVTAB")) { g_pltab = 2; if (!g_nfav) { static const char *tn[4] = { "Unknown World", "UnreaL ][ / PM", "Willy Beamish", "Space Debris" }; static const int ti[4] = { 192184, 160140, 148025, 49031 }; for (int k = 0; k < 4; k++) { g_fav[k].id = ti[k]; snprintf(g_fav[k].title, 96, "%s", tn[k]); } g_nfav = 4; } } } }
#if defined(__APPLE__) && TARGET_OS_TV
    {   /* The Menu button: while the context menu is open the app gets it (as Escape: it closes the menu); otherwise the system takes it (the Apple TV home screen). The system takes
         * the button over completely while the controller UI events are on, so they follow the menu. Not switched within 0.6 s of the last menu action (a press on its way). */
        int pass = !tv_ctx_open;
        if (SDL_GetTicks() - tv_ctx_t > 600) { SDL_SetHint(SDL_HINT_APPLE_TV_CONTROLLER_UI_EVENTS, pass ? "1" : "0"); }
        SDL_SetHint("NG_TV_MENU_TO_SYSTEM", pass ? "1" : "0");
        { static Uint32 sa_t; static int sa_tries; static const void *sa_song; if (g_song != sa_song) { sa_song = g_song; sa_tries = 0; }
          if (SDL_GetTicks() - sa_t > 2000) { sa_t = SDL_GetTicks(); if (!g_surr_off && g_song && !g_paused && !ios_atmos_active() && !tv_ctx_open && sa_tries < 3) { sa_tries++; tv_surr_try(0); } } }      /* the Apple TV is set up for more than stereo: the surround output starts by itself (the menu switches it off for good) */
        if (getenv("NGPLAYER_TEST_TVCTX")) { static int o; if (!o && SDL_GetTicks() > 3000) { o = 1; if (getenv("NGPLAYER_TEST_TVFAV")) { tv_fav_mode = 1; if (!g_nfav) { g_fav[0].id = 192184; snprintf(g_fav[0].title, 96, "Unknown World"); g_fav[1].id = 160140; snprintf(g_fav[1].title, 96, "UnreaL ][ / PM"); g_nfav = 2; } } tv_ctx_show(); } }      /* test hook: the menu (and the favorites list) */
    }
#endif      /* test hook: the Mod Archive tab of the list */
#ifdef _WIN32
    win_surr_sync();
#endif
#ifndef __EMSCRIPTEN__
    ipc_poll();
#endif
        SDL_Event e;
        click = 0; rclick = 0;
        {   /* test hook: NGPLAYER_TEST_WHEEL=down|up: a trackpad scroll of 30 frames (from frame 20), then it logs the list position */
            static int tw = -1, twf; if (tw < 0) { const char *tv = getenv("NGPLAYER_TEST_WHEEL"); tw = !tv ? 0 : (!strcmp(tv, "up") ? 2 : 1); }
            if (tw) { twf++; if (twf >= 20 && twf < 50) { SDL_Event we; SDL_zero(we); we.type = SDL_MOUSEWHEEL; we.wheel.y = tw == 1 ? -1 : 1; we.wheel.preciseY = tw == 1 ? -0.8f : 0.8f; SDL_PushEvent(&we); }
                if (twf >= 18 && twf < 220 && twf % 5 == 0) fprintf(stderr, "frame %d list_scroll %.2f vel %.2f max %.0f npl %d nvis %d mobile %d plopen %d\n", twf, list_scroll, ls_vel, ls_mx, npl, nvis, g_mobile, g_plopen); }
        }
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = 0; break;
#ifdef __ANDROID__
            case SDL_APP_WILLENTERBACKGROUND: case SDL_APP_DIDENTERBACKGROUND: g_bg = 1; break;
            case SDL_APP_DIDENTERFOREGROUND: g_bg = 0; break;
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
            case SDL_APP_WILLENTERBACKGROUND: case SDL_APP_DIDENTERBACKGROUND: g_bg = 1; break;
            case SDL_APP_DIDENTERFOREGROUND: g_bg = 0; ios_audio_longform(); break;
#if !TARGET_OS_TV
            case SDL_FINGERDOWN:        /* 3D test: the Surround button is on the card (on / off); four fingers = XM 5 / 7 voices */
                if (SDL_GetNumTouchFingers(e.tfinger.touchId) == 4) { g_sp7 = !g_sp7; if (ios_spatial_active() && xxm_stem_n != 4) { ios_spatial_stop(); spatial_cycle(); } else t3d_toast(g_sp7 ? "Surround (XM): 7 voices with ceiling" : "Surround (XM): 5 voices"); }
                break;
#endif
#endif
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_RIGHT) { rclick = 1; rclickx = (int)e.button.x; rclicky = (int)e.button.y; }
                if (e.button.button == SDL_BUTTON_LEFT) {
                    click = 1; clickx = (int)e.button.x; clicky = (int)e.button.y; click_ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
                    lp_on = g_portrait; lp_fired = 0; lp_swallow = 0; lp_x = clickx; lp_y = clicky; lp_t = SDL_GetTicks();
                }
                break;
            case SDL_MOUSEBUTTONUP: if (e.button.button == SDL_BUTTON_LEFT) lp_on = 0; break;
            case SDL_MOUSEWHEEL:
                if (mx < 16 + 288 + 16) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
                    float wy = e.wheel.preciseY;
#else
                    float wy = (float)e.wheel.y;
#endif
                    if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) wy = -wy;
                    if (g_mobile) ls_wheel(-wy * 3); else list_scroll -= (e.wheel.y ? (float)e.wheel.y : wy) * 3;      /* (VR: the pushed event may arrive with y 0 and only preciseY) */
                }
                else if (e.wheel.x) pat_ch0 -= e.wheel.x;
                else if (SDL_GetModState() & KMOD_SHIFT) pat_ch0 -= e.wheel.y;
                break;
            case SDL_DROPFILE: {
#if defined(__APPLE__) && TARGET_OS_IPHONE
                {   /* iOS: a link that opened the app (Universal Link https://ngplayer.org/player/#160140, or ngplayer://160140): the Mod Archive module of the link */
                    int lid = url_ma_id(e.drop.file);
                    if (lid) { snprintf(ma_buf, sizeof ma_buf, "%d", lid); ma_len = (int)strlen(ma_buf); SDL_free(e.drop.file); ma_start(); break; }
                }
#endif
                int was = npl;
                add_path(e.drop.file, 0);
                SDL_free(e.drop.file);
                if (npl > was) { if (cur < 0 || !g_song) play_index(was); }
                break;
            }
            case SDL_TEXTINPUT: if (fr_edit >= 0) fr_text(e.text.text); else if (ma_open) ma_text(e.text.text); else if (ms_open && ms_edit >= 0) ms_edit_text(e.text.text); break;
#if defined(__APPLE__) && TARGET_OS_TV
            case SDL_KEYUP: if ((e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) && tv_dn_armed) { tv_dn_armed = 0; if (tv_ctx_open) break; if (tv_fav_mode) tv_fav_play(); else tv_dice(); } break;     /* a short Select: the dice */
#endif
            case SDL_KEYDOWN:
                if (fr_edit >= 0) { fr_key(&e.key); break; }
                if (ma_open) { ma_key(&e.key); break; }
                if (ms_open) { midi_setup_key(&e.key); break; }
#if defined(__APPLE__) && TARGET_OS_TV
                if (tv_ctx_open) {                                            /* the menu is open: Up / Down choose, Select acts, Menu closes */
                    switch (e.key.keysym.sym) {
                    case SDLK_UP: if (tv_ctx_sel > 0) tv_ctx_sel--; break;
                    case SDLK_DOWN: if (tv_ctx_sel + 1 < tv_ctx_n) tv_ctx_sel++; break;
                    case SDLK_RETURN: case SDLK_KP_ENTER: if (!e.key.repeat && SDL_GetTicks() - tv_ctx_t > 350) tv_ctx_act(); break;
                    case SDLK_ESCAPE: tv_ctx_open = 0; tv_ctx_t = SDL_GetTicks(); break;
                    default: break;
                    }
                    break;
                }
                {   /* Siri Remote: Left/Right = the views (the Info page is one of them), Select = a new random module, Down / Up = the loaded modules */
                    int done = 1;
                    switch (e.key.keysym.sym) {
                    case SDLK_LEFT: case SDLK_RIGHT: view_step(e.key.keysym.sym == SDLK_RIGHT ? 1 : -1); break;
                    case SDLK_RETURN: case SDLK_KP_ENTER: if (!e.key.repeat) { tv_dn_t = SDL_GetTicks(); tv_dn_armed = 1; tv_dn_warn = 0; } break;   /* Select acts on release: short = a new random module, long (1 s) = remove the marked one */
                    case SDLK_DOWN: if (tv_fav_mode) { if (tv_fav_sel + 1 < g_nfav) tv_fav_sel++; } else next_prev(1); break;     /* Down / Up: through the modules that are already loaded (after the last the first), in the favorites list through the favorites */
                    case SDLK_UP: if (tv_fav_mode) { if (tv_fav_sel > 0) tv_fav_sel--; } else next_prev(-1); break;
                    default: done = 0; break;
                    }
                    if (done) break;
                }
#endif
                switch (e.key.keysym.sym) {
                case SDLK_o: ma_show(1); break;
                case SDLK_s: fav_toggle_entry(cur); break;     /* the song that plays: favorite on / off */
                case SDLK_m: midi_setup_show(1); break;                                 /* the Setup window: MIDI output */
                case SDLK_h: midi_toggle_output(); break;                              /* MIDI files: the SoundFont or the MIDI hardware */
                case SDLK_v: view_step(1); break;
#if !(defined(__APPLE__) && TARGET_OS_TV)
                case SDLK_ESCAPE: running = 0; break;                                  /* (the Apple TV: the Menu button goes to the system, see NG_TV_MENU_TO_SYSTEM) */
#endif
                case SDLK_i: g_vmode = 4; view_persist(); break;                 /* the Info view */
                case SDLK_SPACE: g_paused = !g_paused; break;
                case SDLK_LEFT: if (e.key.keysym.mod & KMOD_SHIFT) pat_ch0--; else if ((e.key.keysym.mod & KMOD_CTRL) && g_song && song_subsongs(g_song) > 1) { if (song_subsong(g_song) > 0) play_index_sub(cur, song_subsong(g_song) - 1); } else if (g_song && song_is_midi(g_song)) seek_midi_by(-10.0); else seek_order((g_view_valid ? g_view.order : song_order(g_song)) - 1); break;     /* Left/Right: seek in the song; Ctrl+Left/Right: the previous / next subsong */
                case SDLK_RIGHT: if (e.key.keysym.mod & KMOD_SHIFT) pat_ch0++; else if ((e.key.keysym.mod & KMOD_CTRL) && g_song && song_subsongs(g_song) > 1) { if (song_subsong(g_song) + 1 < song_subsongs(g_song)) play_index_sub(cur, song_subsong(g_song) + 1); } else if (g_song && song_is_midi(g_song)) seek_midi_by(10.0); else seek_order((g_view_valid ? g_view.order : song_order(g_song)) + 1); break;
                case SDLK_UP: next_user(-1); break;
                case SDLK_DOWN: next_user(1); break;
                case SDLK_r: if (cur >= 0) play_index_sub(cur, g_open_sub); break;
                case SDLK_F5: g_lag_ms -= 5; if (g_lag_ms < 0) g_lag_ms = 0; break;
                case SDLK_F6: g_lag_ms += 5; if (g_lag_ms > 300) g_lag_ms = 300; break;
                case SDLK_PLUS: case SDLK_KP_PLUS: case SDLK_EQUALS: g_vol += 0.05f; if (g_vol > 1) g_vol = 1; break;
                case SDLK_MINUS: case SDLK_KP_MINUS: g_vol -= 0.05f; if (g_vol < 0) g_vol = 0; break;
                case SDLK_p: if (g_song) song_toggle_paula_filter(g_song); break;
                case SDLK_f: case SDLK_F11:
                    fullscreen = !fullscreen;
                    SDL_SetWindowFullscreen(win, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    break;
                default: break;
                }
                break;
            default: break;
            }
        }
#ifdef __EMSCRIPTEN__
        media_sync();       /* keep the lock screen in sync: title of the current entry and playing / paused */
        ma_sync_web(0);     /* save the Mod Archive list when it changed */
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
        {   /* A/V sync: the latency of the route (and of the two audio buffers of SDL) holds the picture back; looked at twice a second, changes glide in */
            static Uint32 lt; Uint32 tn = SDL_GetTicks();
            if (tn - lt > 500) {
                lt = tn;
                float L = ios_output_latency_ms() + 2.0f * AUDIO_SAMPLES * 1000.0f / (float)g_rate;
                if (L < 20) L = 20; if (L > 5000) L = 5000;
                g_lag_ms += (L - g_lag_ms) * (g_lag_ms == 46.0f ? 1.0f : 0.5f);
            }
        }
        {   /* iOS: nothing to play (no bundled songs, no files yet): draw a random module of The Mod Archive right at the start, once, so that there is a song */
            static int first_shuffle;
            if (!first_shuffle && !g_bg && !g_launch_bg && npl == 0 && !g_song && !ma_busy() && SDL_GetTicks() > 800) { first_shuffle = 1; ma_random(); }
            else if (!first_shuffle && npl > 0) first_shuffle = 1;
        }
#if defined(__APPLE__) && TARGET_OS_TV
        if (tv_dn_armed) {
            Uint32 held = SDL_GetTicks() - tv_dn_t;
            if (held >= 500) { tv_dn_armed = 0; tv_ctx_show(); }                  /* Select held: the menu (the release that follows is ignored) */
        }
#endif
        ios_media_sync();
        if (g_bg) { ma_poll(); if (!shot) song_end_advance(); SDL_Delay(100); return; }      /* in the background: no drawing, the sound goes on; ma_poll takes over a finished download (no GPU needed), else the next random module never starts */
#endif
#ifdef __ANDROID__
        android_media_sync();
        if (g_bg) { ma_poll(); if (!shot) song_end_advance(); SDL_Delay(100); return; }      /* in the background: no drawing, the sound goes on */
#endif
#if defined(__APPLE__) && TARGET_OS_OSX
        mac_media_sync();
#endif
        int ww, wh, dw, dh;
        SDL_GetWindowSize(win, &ww, &wh);
        gfx_drawable_size(win, &dw, &dh);
        int fdw = dw, fdh = dh, vpx = 0, vpy = 0;      /* the whole framebuffer; dw/dh become the part the UI is laid out in */
        int dc_r = 0, dc_b = 0;                          /* iPhone Duo closed: the right inset (status column) and the part of the bottom inset the layout may use */
#if NG_TOUCHOS
#ifndef __ANDROID__
        g_duo = ios_hinge_status(win) >= 2 && ww > wh;               /* iPhone Duo opened: the hinge is open and the picture is wide; it uses the whole window (time and Wi-Fi lie over it) */
#endif
        {   /* iOS: keep the UI out of the notch / Dynamic Island, the home bar and the rounded corners (insets in points, from ios_glue.m: SDL2 has no safe-area API) */
            float il, it, ir, ib;
            if (!g_duo && ww > 0 && wh > 0 && !ios_safe_insets(win, &il, &it, &ir, &ib)) {
#if TARGET_OS_TV
                {   /* Apple TV: the system asks for 90 points at the sides and 60 above and below; modern televisions show every pixel, so only a small part is kept free */
                    if (il > 30) il = 30; if (ir > 30) ir = 30; if (it > 20) it = 20; if (ib > 20) ib = 20;
                }
#endif
                float kx = (float)fdw / ww, ky = (float)fdh / wh;
                int l = (int)(il * kx), t = (int)(it * ky), r = (int)(ir * kx), b = (int)(ib * ky);
#if TARGET_OS_TV
                tv_inset_px[0] = l; tv_inset_px[1] = t; tv_inset_px[2] = r; tv_inset_px[3] = b;      /* the picture (background) keeps the whole screen, only the cards keep this distance */
#else
                if (l + r < fdw / 3 && t + b < fdh / 3) { vpx = l; vpy = b; dw = fdw - l - r; dh = fdh - t - b; }      /* GL counts from below, so the bottom inset is the y offset */
                if (dw > 0 && r - l > (int)(40 * kx) && b > 0) { dc_r = r; dc_b = b - (int)(0.2f * (float)b); }       /* a side status column (the closed Duo): the layout is made for the rest, then widened over it */
#endif
            }
        }
#endif
        /* Hochformat (Seitenverhaeltnis < 0,8) oder zu klein fuer das Querformat: schmales, gestapeltes Layout (virtuell 440 breit) */
        g_portrait = dw * 10 < dh * 12 || dw < 640 || dh < 430;      /* aspect < 1.2: tablets upright, phones */
        if (getenv("NGPLAYER_TEST_MOBILE")) g_portrait = 1;          /* test hook: force the phone layout */
#if defined(__APPLE__) && TARGET_OS_IPHONE
        if (g_duo) g_portrait = 1;                                   /* the phone layout is the left page */
#endif
        if (g_duo) {                                                   /* two phone pages side by side, 2 x 440 and the fold between them */
            view_scale = (float)dw / 920.0f;
            if ((float)dh / 640.0f < view_scale) view_scale = (float)dh / 640.0f;
        }
        else if (g_portrait) {                                              /* virtual width 440, but at least 640 high (tablets are wider than phones) */
            view_scale = (float)dw / 440.0f;
            if ((float)dh / 640.0f < view_scale) view_scale = (float)dh / 640.0f;
        }
        else {
            view_scale = (float)dw / 1280.0f;
            if ((float)dh / 860.0f < view_scale) view_scale = (float)dh / 860.0f;
            if (view_scale < 0.5f) view_scale = 0.5f;
        }
        g_sa_r = 0;
#if defined(__APPLE__) && TARGET_OS_IPHONE
        if (dc_r > 0 && g_portrait && !g_duo) {        /* the closed Duo: the scale stays as it is, the picture runs over the status column and down to the home bar; the top cards keep clear of the column */
            dw += dc_r; dh += dc_b; vpy -= dc_b;
            g_sa_r = (float)dc_r / view_scale;
        }
#endif
        view_w = (float)dw / view_scale;
        view_h = (float)dh / view_scale;
#if defined(__APPLE__) && TARGET_OS_TV
        g_tvi_l = (float)tv_inset_px[0] / view_scale; g_tvi_t = (float)tv_inset_px[1] / view_scale; g_tvi_r = (float)tv_inset_px[2] / view_scale; g_tvi_b = (float)tv_inset_px[3] / view_scale;
#endif
        int mxi, myi;
        Uint32 mb = SDL_GetMouseState(&mxi, &myi);
        { int xpx, xpy, xpd; if (xr_pointer(ww, wh, &xpx, &xpy, &xpd)) { mxi = xpx; myi = xpy; mb = xpd ? SDL_BUTTON(SDL_BUTTON_LEFT) : 0; } }      /* VR: the controller ray */
        mouse_down = (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;
        float k = ww ? (float)fdw / (float)ww / view_scale : 1;
        mx = ((float)mxi - (float)vpx / ((float)fdw / (ww ? ww : 1))) * k; my = ((float)myi - (float)(fdh - dh - vpy) / ((float)fdh / (wh ? wh : 1))) * k;
        { static int tm = -1; static float tx, ty; if (tm < 0) { const char *e = getenv("NGPLAYER_TEST_MOUSE"); tm = e && sscanf(e, "%f,%f", &tx, &ty) == 2; } if (tm) { mx = tx; my = ty; } }      /* test hook: the pointer at a fixed place (view units), for screenshots */
        {   /* test hook: a scripted drag "x0,y0,x1,y1" (press at frame 10, move until frame 20, hold; NGPLAYER_TEST_DRAGUP=1 lifts the finger at frame 22) */
            static int init, tf; static float d[4]; static int on;
            if (!init) { init = 1; const char *e = getenv("NGPLAYER_TEST_DRAG"); on = e && sscanf(e, "%f,%f,%f,%f", &d[0], &d[1], &d[2], &d[3]) == 4; }
            if (on) {
                tf++;
                float f = tf < 10 ? 0 : (tf > 20 ? 1 : (tf - 10) / 10.0f);
                mx = d[0] + (d[2] - d[0]) * f; my = d[1] + (d[3] - d[1]) * f;
                mouse_down = tf >= 10 && !(tf >= 22 && getenv("NGPLAYER_TEST_DRAGUP"));
            }
        }
        if (lp_on && !mouse_down) lp_on = 0;
        if (lp_on && !lp_fired && SDL_GetTicks() - lp_t >= 500) {      /* held still for half a second: open the menu like a right click */
            lp_fired = 1; lp_on = 0; lp_swallow = 1;
            /* Use the current pointer position (mx, my), like the taps in the list do: the coordinates of the touch-down event are not reliable
             * on iOS (the menu then belonged to the wrong entry, always the first one). Converted back to event units because the scaling below
             * turns rclickx/rclicky into view units again. */
            rclick = 1; rclickx = k > 0 ? (int)(mx / k) : lp_x; rclicky = k > 0 ? (int)(my / k) : lp_y;
        }
#if NG_TOUCHOS
        /* iOS: the event coordinates know nothing of the safe area (and are not reliable for touches): the tap is where the pointer is now (mx, my, already in view units) */
        if (click) { clickx = (int)mx; clicky = (int)my; }
        if (rclick) { rclickx = (int)mx; rclicky = (int)my; }
#else
        if (click) { clickx = (int)(clickx * k); clicky = (int)(clicky * k); }
        if (rclick) { rclickx = (int)(rclickx * k); rclicky = (int)(rclicky * k); }
#endif
        if (fr_edit >= 0 && click) {                         /* renaming: a click outside of the box keeps the name typed so far */
            float cmx = g_mobile ? mx : (float)clickx, cmy = g_mobile ? my : (float)clicky, bx, by, bw, bh; fr_box(&bx, &by, &bw, &bh);
            if (cmx < bx || cmx >= bx + bw || cmy < by || cmy >= by + bh) fr_end(1);
            else if (cmy >= by + 40 && cmy < by + 72) {                              /* a click in the field: the cursor goes there */
                float fw = bw - 56, off = 0; char pre[96]; snprintf(pre, sizeof pre, "%.*s", fr_pos, fr_buf); float c0 = text_width(pre, 15); if (c0 > fw - 6) off = c0 - (fw - 6);
                float want = cmx - (bx + 28) + off; int pos = 0, l = (int)strlen(fr_buf);
                for (int i = 0; i <= l; i = (i < l ? i + 1 : l + 1)) { if (i < l && (fr_buf[i] & 0xC0) == 0x80) continue; snprintf(pre, sizeof pre, "%.*s", i, fr_buf); if (text_width(pre, 15) <= want + 4) pos = i; }
                fr_pos = pos;
            }
            click = 0; lp_swallow = 1;
        }
        if (fdev_k >= 0 && click) {                          /* the "Play on" menu: a line chooses the output of the favorite; any click closes it */
            float cmx = g_mobile ? mx : (float)clickx, cmy = g_mobile ? my : (float)clicky;
            int nr = 2 + ms_n;
            if (fdev_k < g_nfav && cmx >= fdev_x && cmx < fdev_x + FDEV_W && cmy >= fdev_y && cmy < fdev_y + nr * CTX_ROW + 2) {
                int jj = (int)((cmy - fdev_y - 1) / CTX_ROW);
                if (jj >= 0 && jj < nr) {
                    snprintf(g_fav[fdev_k].dev, sizeof g_fav[fdev_k].dev, "%s", jj == 0 ? "" : jj == 1 ? "sf" : ms_port[jj - 2].key);
                    fav_save();
                    char dn[64]; snprintf(toast_txt, sizeof toast_txt, "Plays on: %s", fav_dev_name(g_fav[fdev_k].dev, dn, sizeof dn) ? dn : "Default (Setup)"); toast_t = 2.2f;
                    if (cur >= 0 && fav_find_entry(cur) == fdev_k) fav_apply_dev(fdev_k);       /* the song of this favorite is playing: the output changes now */
                }
            }
            fdev_k = -1; click = 0; lp_swallow = 1;
        }
        if (rclick && fdev_k >= 0) fdev_k = -1;
        if (ctx_favk >= 0 && click) {                        /* the menu of a favorite: Share copies the link, Play on opens the output list, Remove favorite takes it out; any click closes it */
            float cmx = g_mobile ? mx : (float)clickx, cmy = g_mobile ? my : (float)clicky;
            int act[4], na = ctx_favk < g_nfav ? fav_ctx_acts(ctx_favk, act) : 0;
            if (ctx_favk < g_nfav && cmx >= ctx_x && cmx < ctx_x + CTX_W && cmy >= ctx_y && cmy < ctx_y + na * CTX_ROW + 2) {
                int jj = (int)((cmy - ctx_y - 1) / CTX_ROW), j = jj >= 0 && jj < na ? act[jj] : -1;
                if (j == 0) { if (g_fav[ctx_favk].id > 0) share_id(g_fav[ctx_favk].id); else share_path(g_fav[ctx_favk].path); }
                else if (j == 1) fav_remove_k(ctx_favk);
                else if (j == 3) fr_begin(ctx_favk);
                else if (j == 2) { ms_refresh(); fdev_k = ctx_favk; fdev_x = ctx_x; fdev_y = ctx_y; if (fdev_x + FDEV_W > view_w - 4) fdev_x = view_w - 4 - FDEV_W; float hh = (2 + ms_n) * CTX_ROW + 2; if (fdev_y + hh > view_h - 4) fdev_y = view_h - 4 - hh; }
            }
            ctx_favk = -1; click = 0; lp_swallow = 1;
        }
        if (rclick && ctx_favk >= 0) ctx_favk = -1;
        if (ctx_idx >= 0 && click) {                         /* click on the open menu: copy the link; any click closes it */
            float cmx = g_mobile ? mx : (float)clickx, cmy = g_mobile ? my : (float)clicky;     /* touch: current pointer (the event coordinates are not reliable on iOS) */
            if (cmx >= ctx_x && cmx < ctx_x + CTX_W && cmy >= ctx_y && cmy < ctx_y + CTX_H(ctx_idx) && ctx_idx < npl) {
                int act[5], na = ctx_acts(ctx_idx, act), jj = (int)((cmy - ctx_y - 1) / CTX_ROW);
                int j = jj >= 0 && jj < na ? act[jj] : -1;                                 /* 0 Share, 3 Remove, 4 favorite */
                if (j == 0) share_link(ctx_idx); else if (j == 4) fav_toggle_entry(ctx_idx); else if (j == 3) pl_remove(ctx_idx);
            }
            ctx_idx = -1; click = 0; lp_swallow = 1;
        }
        if (rclick && ctx_idx >= 0) ctx_idx = -1;
        if (ms_open && rclick) { midi_setup_rclick(g_mobile ? mx : (float)rclickx, g_mobile ? my : (float)rclicky); rclick = 0; }
        if (ms_open && click) { midi_setup_click(g_mobile ? mx : (float)clickx, g_mobile ? my : (float)clicky); click = 0; lp_swallow = 1; }      /* the Setup window takes the click (before the UI below can use it) */
        if (ma_open && click) {                              /* the Mod Archive dialog: a click or tap outside of it closes it (a phone has no Esc key) */
            float cmx = g_mobile ? mx : (float)clickx, cmy = g_mobile ? my : (float)clicky;
            float dw = view_w - 24 < 640 ? view_w - 24 : 640, dh = 168, dx = (view_w - dw) / 2, dy = (view_h - dh) / 2 - 20;
            if (cmx < dx || cmx >= dx + dw || cmy < dy || cmy >= dy + dh) ma_show(0);
            click = 0; lp_swallow = 1;
        }

        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - tlast) / freq;
        tlast = now;
        if (dt > 0.1) dt = 0.1;
        { static int fx = -1; if (fx < 0) fx = getenv("NGPLAYER_TEST_FIXDT") != NULL; if (fx) dt = 1.0 / 60; }      /* test hook: fixed time step, so that screenshots repeat exactly */
        g_dt = dt;
        g_fid++;
        analyse((float)dt);

        /* Songende -> naechster Titel */
        if (!shot) song_end_advance();

        module_lcd_update();                                                         /* the title in the display of the MT-32 module */
        module_bars_update();                                                        /* the bars in the display of the Sound Canvas module */
        if (g_song && chip_kind() > 0) card3d_frame(chip_kind() - 1, dw, dh);       /* the 3D sound card renders into its own texture before the 2D pass */
        if (g_vmode == 4 && g_song && (getenv("NGPLAYER_TEST_CHIP") ? atoi(getenv("NGPLAYER_TEST_CHIP")) : chip_kind()) > 0) card3d_frame_swing((getenv("NGPLAYER_TEST_CHIP") ? atoi(getenv("NGPLAYER_TEST_CHIP")) : chip_kind()) - 1, dw, dh);      /* Apple TV: the Info page swings the card on its own */
#if defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
        if (cover_pending && g_song) { cover_pending = 0; cover_render(dw, dh); }      /* the cover of the new song, drawn off screen (after the card of the song was rendered) */
#endif
        gfx_frame_begin(fdw, fdh, vpx, vpy, dw, dh, BG0.r, BG0.g, BG0.b);
        g_draw_t0 = SDL_GetPerformanceCounter();                       /* after the wait for the display: what follows is the time this program needs for the frame */
        gfx_set_params(view_w, view_h, view_scale);
        gfx_set_texture(fonttex);
        xr_scene_begin(view_w, view_h);
        ma_poll();
        draw_ui((double)(now - t0) / freq);
        chip_top_flush();
        draw_ma_dialog((double)(now - t0) / freq);
        { static int th = -1; if (th < 0) th = getenv("NGPLAYER_TEST_MIDISETUP") != NULL; if (th == 1) { th = 2; midi_setup_show(1); { const char *r = getenv("NGPLAYER_TEST_MIDISETUP"); if (r && (atoi(r) > 0 || !strcmp(r, "sf")) && ms_open) midi_apply(atoi(r)); } } }      /* test hook: the Setup window open from the start; a number chooses that line (1 = the first port), "sf" the SoundFont */
        draw_midi_setup();
        draw_dice_big(view_w, view_h);
        draw_ctx_menu();
        set_additive(0);
        flush();
        { const char *cf = getenv("NGPLAYER_TEST_COVERFRAMES"); static int cfd; if (cf && !cfd && frame >= 5) { cfd = 1; int k, n; char d[400]; if (sscanf(cf, "%d,%d,%399s", &k, &n, d) == 3) cover_frames_dump(dw, dh, k, n, d); running = 0; } }      /* test tool, see cover_frames_dump */
        if (shot && ++frame >= shot_frames) { save_screenshot(shot, dw, dh); running = 0; }
#if defined(__APPLE__) && (TARGET_OS_IPHONE || TARGET_OS_OSX)
#if TARGET_OS_OSX
#define ios_airplay_place mac_airplay_place
#endif
        {   /* the AirPlay button: view units -> points (the safe area offset vpx / vpy is in pixels, GL counts the bottom inset as y) */
            int show = g_ap_seen && !ma_open && ww > 0 && wh > 0;
            if (show) ios_airplay_place(win, (((float)vpx + g_ap_x * view_scale) * ww / fdw), ((((float)(fdh - dh - vpy)) + g_ap_y * view_scale) * wh / fdh), 2 * g_ap_r * view_scale * ww / fdw, 1);
            else ios_airplay_place(win, 0, 0, 0, 0);
            g_ap_seen = 0;
        }
#endif
        g_draw_ms = (float)((double)(SDL_GetPerformanceCounter() - g_draw_t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
#if defined(__APPLE__) && TARGET_OS_TV
        tv_adapt(win, fdw, fdh);
#endif
        gfx_frame_end(win);
#ifndef __EMSCRIPTEN__
        double spent = (double)(SDL_GetPerformanceCounter() - now) / freq;
#if defined(__APPLE__) && TARGET_OS_TV
        {   /* Apple TV: the display paces; a sleep to the end of the period would push the frames against its beat, so only to 85 percent of it */
            double period = 1.0 / (double)(tv_hz > 0 ? tv_hz : 60);
            if (spent < period * 0.85) SDL_Delay((Uint32)((period * 0.85 - spent) * 1000));
        }
#else
        /* never faster than the monitor's rate, whether or not the driver really waits for the display (some Windows drivers return from the swap at once: hundreds of frames a second, an idle laptop at 50 percent GPU) */
        if (!xr_active()) {      /* (VR: xrWaitFrame paces, at the headset's rate: 72, 90, 120 ...) */
            static double cap_period = 1.0 / 60.0; static int cap_n;
            if ((cap_n++ % 120) == 0) { SDL_DisplayMode dm; int di = SDL_GetWindowDisplayIndex(win); if (di >= 0 && SDL_GetCurrentDisplayMode(di, &dm) == 0 && dm.refresh_rate >= 30 && dm.refresh_rate <= 360) cap_period = 1.0 / (double)dm.refresh_rate; else cap_period = 1.0 / 60.0; }      /* the monitor's rate (165 Hz ...) */
            if (spent < cap_period * 0.94) SDL_Delay((Uint32)((cap_period * 0.99 - spent) * 1000));
        }
#endif
#endif
    }


static int g_vr;
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--version")) { printf("ngPlayer %s\n", NGPLAYER_VERSION); return 0; }
#ifdef __ANDROID__
    {   /* Android has no HOME: settings, favorites and the list go to the internal storage of the app, the music folder is the app's folder on the shared storage (HOME/Music) */
        const char *in = SDL_AndroidGetInternalStoragePath(), *ex = SDL_AndroidGetExternalStoragePath(); char b[1100];
        if (in) {
            setenv("HOME", ex ? ex : in, 1);
            snprintf(b, sizeof b, "%s/config", in); mkdir(b, 0755); setenv("XDG_CONFIG_HOME", b, 1);
            snprintf(b, sizeof b, "%s/cache", in); mkdir(b, 0755); setenv("XDG_CACHE_HOME", b, 1);
        }
        if (ex) { snprintf(b, sizeof b, "%s/Music", ex); mkdir(b, 0755); }
    }
#endif
    shot = NULL;
    shot_frames = 90;
#ifdef _WIN32
    win_env_init();                                   /* HOME, XDG_CONFIG_HOME, XDG_CACHE_HOME from the Windows user folders */
#endif
#ifndef __EMSCRIPTEN__
    {   /* a running player takes the files and this start ends here (not with --screenshot / --new-instance) */
        int newinst = 0, np = 0; char *paths[256];
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--screenshot") || !strcmp(argv[i], "--frames") || !strcmp(argv[i], "--rate")) { if (!strcmp(argv[i], "--screenshot")) newinst = 1; i++; }
            else if (!strcmp(argv[i], "--new-instance")) newinst = 1;
            else if (argv[i][0] != '-' && np < 256) paths[np++] = argv[i];
        }
        if (!newinst && !getenv("NGPLAYER_NEW_INSTANCE") && ipc_forward(np, paths)) return 0;
    }
#endif
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) shot_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rate") && i + 1 < argc) g_rate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--vr")) g_vr = 1;                              /* VR mode on the Steam Frame (build with NG_XR) */
        else if (!strcmp(argv[i], "--new-instance")) { }                        /* handled above: do not look for a running player */
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf("usage: %s [--new-instance] [--rate N] [--screenshot out.bmp [--frames N]] [datei|ordner|ngplayer://ID ...]\n", argv[0]);
            return 0;
        }
#ifndef __EMSCRIPTEN__
        else if (url_ma_id(argv[i]) > 0) g_link_id = url_ma_id(argv[i]);        /* a link (ngplayer://192184, https://ngplayer.org/player/#192184): that module */
#endif
        else add_path(argv[i], 0);
    }
#ifdef __ANDROID__
    {   /* Android: the music folder of the app (Android/data/<app>/files/Music, visible over USB) holds the picked files and the kept Mod Archive downloads */
        char dp[1100], ma[1200]; const char *h = getenv("HOME");
        if (h && *h) {
            snprintf(dp, sizeof dp, "%s/Music", h); snprintf(ma, sizeof ma, "%s/modarchive", dp); mkdir(ma, 0755);
            setenv("NGPLAYER_MA_DIR", ma, 1);
            if (!npl) add_path(dp, 0);
            ma_titles_start();
        }
    }
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
    {   /* iOS: the downloads of the Mod Archive are kept in Documents/Music/modarchive until the user removes them; log and temporary files go to Library/Caches */
        char dp[1024], ma[1100]; const char *h = getenv("HOME");
        if (!ios_music_dir(dp, sizeof dp)) {
            snprintf(ma, sizeof ma, "%s/modarchive", dp); setenv("NGPLAYER_MA_DIR", ma, 1);
            if (!npl) add_path(dp, 0);                                          /* the music folder of the app (with the kept downloads) */
            ma_titles_start();                                                   /* their titles are read in the background */
        }
        if (h && *h) { snprintf(ma, sizeof ma, "%s/Library/Caches", h); setenv("XDG_CACHE_HOME", ma, 1);
#if TARGET_OS_TV
            setenv("XDG_CONFIG_HOME", ma, 1);           /* Apple TV: an app may only write to Library/Caches (and tmp): settings and the list live there too */
#else
            {   /* iPhone / iPad: the top folder of the container is not writable, so ~/.config/ngplayer (settings, favorites, the list) was lost at every restart; Library/Application Support is kept. An old folder that was written after all moves over once. */
                char as[1100], nw[1200], od[1200]; snprintf(as, sizeof as, "%s/Library/Application Support", h);
                mkdir(as, 0755); setenv("XDG_CONFIG_HOME", as, 1);
                snprintf(nw, sizeof nw, "%s/ngplayer", as); snprintf(od, sizeof od, "%s/.config/ngplayer", h);
                struct stat st; if (stat(nw, &st) != 0 && stat(od, &st) == 0) rename(od, nw);
            }
#endif
        }
    }
#endif
    int arg_files = npl;
    if (!npl) {   /* ohne Argumente: Musikordner des Benutzers, aber NUR ohne Favoriten (mit Favoriten spielen diese, die Liste bleibt leer) */
        const char *home = getenv("HOME");
#ifndef __EMSCRIPTEN__
        fav_load();
#endif
        if (home) {                      /* the list is filled with the music folder; with favorites they still play first (see below) */
            static const char *const dirs[] = { "Musik", "Music" };
            for (int k = 0; k < 2 && !npl; k++) {
                char dp[1024];
                snprintf(dp, sizeof dp, "%s/%s", home, dirs[k]);
                add_path(dp, 0);
            }
        }
    }
#ifdef __EMSCRIPTEN__
    /* Tastatur nur vom Canvas, damit HTML-Eingabefelder der Seite (Mod-Archive-Dialog) normal funktionieren */
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");         /* Android: the app goes on when it is not in front (the foreground service keeps it alive), the sound too */
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "0");   /* without this SDL still pauses the audio device when the activity pauses (home button, screen off): no sound in the background */
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");          /* iOS: audio session "playback" (keeps playing with the screen locked, with the background mode "audio") */
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1");        /* the home indicator fades out */
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
#if defined(__APPLE__) && TARGET_OS_IPHONE
    ios_media_setup();
    SDL_AddEventWatch(ios_bg_watch, NULL);
#endif
#if defined(__APPLE__) && TARGET_OS_OSX
    mac_setup();
#endif
    gfx_window_attrs();
#ifndef __EMSCRIPTEN__
    if (!shot) { settings_load(); ma_list_load(); }
#ifdef _WIN32
    ms_refresh();                                                   /* the MIDI ports are listed in a thread from the start: the first call into the drivers can take seconds */
    if (win_out_want() != g_wout) win_audio_open();               /* the saved choice (key U) differs from what was opened before the settings were read */
#endif
    fav_load();
    if (!shot) conf_load();
    if (g_conf_midi) g_midi_hw = g_conf_midi == 1;                 /* ngplayer.conf before settings.ini */
    if ((g_midi_hw || getenv("NGPLAYER_MIDI_HW")) && !midi_set_hardware(1, midi_dev())) {
        g_midi_hw = 0;
        if (NG_HWMIDI && g_conf_midi == 1) { snprintf(toast_txt, sizeof toast_txt, "MIDI hardware not found: SoundFont"); toast_t = 3.0f; }
    }           /* the last session played MIDI files on hardware: connect again (not found: the SoundFont) */
#if NG_TOUCHOS
    g_vol = 1.0f;                                                  /* iOS: no slider, the volume is the device's (the buttons, the control centre) */
#endif
#if defined(__APPLE__) && TARGET_OS_TV
    g_rand = 1; g_rpt = 0;                                     /* Apple TV: random mode only */
#endif
#define WIN_X0 g_win_x
#define WIN_Y0 g_win_y
#define WIN_W0 g_win_w
#define WIN_H0 g_win_h
#else
#define WIN_X0 SDL_WINDOWPOS_CENTERED
#define WIN_Y0 SDL_WINDOWPOS_CENTERED
#define WIN_W0 1280
#define WIN_H0 860
#endif
    win = SDL_CreateWindow("ngPlayer", WIN_X0, WIN_Y0, WIN_W0, WIN_H0,
                                       gfx_window_flags() | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) { fprintf(stderr, "Fenster: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowMinimumSize(win, 360, 480);
    { const char *ts = getenv("NGPLAYER_TEST_SIZE"); int tw, th; if (ts && sscanf(ts, "%dx%d", &tw, &th) == 2) SDL_SetWindowSize(win, tw, th); }   /* test hook: fixed window size for screenshots */      /* schmal erlaubt: dann greift das Hochformat-Layout */
    { SDL_Surface *ic = make_icon(64); if (ic) { SDL_SetWindowIcon(win, ic); SDL_FreeSurface(ic); } }
#ifdef __EMSCRIPTEN__
    EM_ASM({ if (window.ngFit) window.ngFit(); });
#endif
    { const char *tm = getenv("NGPLAYER_TEST_MA"); if (tm) { snprintf(ma_buf, sizeof ma_buf, "%s", tm); ma_len = (int)strlen(ma_buf); ma_show(1); ma_start(); } }

    vb = (vtx *)malloc(sizeof(vtx) * MAXV);
    if (gfx_init(win, MAXV)) return 1;
    vsync_ok = gfx_vsync();
#ifdef NG_XR
    if (g_vr) {      /* the window is the source of the picture: fixed 16:9, then an OpenXR session on its context */
        int vw, vh; SDL_SetWindowResizable(win, SDL_FALSE); SDL_SetWindowSize(win, 1600, 900); SDL_PumpEvents(); gfx_drawable_size(win, &vw, &vh);
        if (xr_init(vw, vh) == 0) { SDL_GL_SetSwapInterval(0); vsync_ok = 1; } else fprintf(stderr, "VR mode not available, normal window\n");
    }
#endif
    for (int i = 0; i < 256; i++) glyph_idx[i] = -1;
    for (int i = 0; i < FONT_GLYPH_COUNT; i++) if (font_glyphs[i].code < 256) glyph_idx[font_glyphs[i].code] = i;
    fonttex = gfx_tex_create(FONT_ATLAS_W, FONT_ATLAS_H, GFX_R8, font_atlas, GFX_MIPS);
    gfx_set_texture(fonttex);

#ifdef __EMSCRIPTEN__
    g_mobile = EM_ASM_INT({ return (window.matchMedia && window.matchMedia('(pointer: coarse)').matches) ? 1 : 0; });
    web_media_setup();
    g_vmode = web_view_get(); g_rand = web_rand_get(); g_rpt = web_rpt_get(); if (g_rpt) g_rand = 0;
    emscripten_async_call(bg_tick, NULL, 400);
#endif
#if NG_TOUCHOS
    g_mobile = 1;                                              /* iOS: the touch layout */
#endif
    if (getenv("NGPLAYER_TEST_MOBILE")) g_mobile = 1;        /* test hook: touch layout on the desktop */
    if (getenv("NGPLAYER_TEST_PLOPEN")) g_plopen = 1;        /* test hook: playlist overlay open (phone layout) */
    if (getenv("NGPLAYER_TEST_VOL")) g_vol = (float)atof(getenv("NGPLAYER_TEST_VOL"));        /* test hook: the volume (0 .. 1), for the knobs of the modules */
    if (getenv("NGPLAYER_TEST_ORB")) g_vmode = 1;                  /* test hook: orb view */
    if (getenv("NGPLAYER_TEST_SCOPES")) g_vmode = 3;               /* test hook: scopes view */
    if (getenv("NGPLAYER_TEST_PATTERN")) g_vmode = 0;              /* test hook: pattern view */
    if (getenv("NGPLAYER_TEST_VOXEL")) g_vmode = 2;               /* test hook: voxel flight view */
    if (getenv("NGPLAYER_TEST_INFO")) g_vmode = 4;        /* test hook: the Info page */
    if (getenv("NGPLAYER_TEST_MIXER")) g_vmode = 5;       /* test hook: the MIDI mixer */
    if (getenv("NGPLAYER_TEST_DICE")) { dice_start(); if (getenv("NGPLAYER_TEST_DICE")[0] == '2') dice_stop_req = 1; }        /* test hook: the big dancing dice, as while a random module is fetched */
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = g_rate; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = AUDIO_SAMPLES; want.callback = audio_cb;
#ifdef _WIN32
    win_audio_open(); have.freq = g_rate;
#else
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
    ios_audio_longform();                                      /* after SDL has set its audio session: long-form playback, so that AirPlay 2 targets (HomePod) are offered */
#endif
    if (!g_dev) fprintf(stderr, "Audio: %s (weiter ohne Ton)\n", SDL_GetError());
#ifdef _WIN32
    else { }
#else
    else { g_rate = have.freq; SDL_PauseAudioDevice(g_dev, 0); }
#endif

#ifdef __EMSCRIPTEN__
    ma_list_load_web();                 /* Mod Archive list of the last visit (entries without file: fetched when played) */
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
    g_launch_bg = ios_launched_in_background();
#endif
#ifndef __EMSCRIPTEN__
    if (g_nfav > 0 && !g_launch_bg && !arg_files && (!shot || getenv("NGPLAYER_TEST_FAVPLAY"))) { g_pltab = 2; fav_play_k(0); }     /* started without files: the favorites play (the first one), the scanned music folder is in the list */
    else
#endif
    if (npl && !g_launch_bg && !(pl[0].ma_id > 0 && access(pl[0].path, R_OK))) play_index(0);
#ifndef __EMSCRIPTEN__
    else if (!npl && g_nfav > 0 && !g_launch_bg && (!shot || getenv("NGPLAYER_TEST_FAVPLAY"))) { g_pltab = 2; fav_play_k(0); }     /* no files and favorites: the favorites play (the first one), the list of files stays empty */
#endif

    running = 1;
#if defined(__APPLE__) && TARGET_OS_TV
    SDL_SetHint(SDL_HINT_APPLE_TV_CONTROLLER_UI_EVENTS, "1");      /* without it the root view controller does not hand the Menu press to the system (the app stays where it is) */
#endif
#ifndef __EMSCRIPTEN__
    if (!shot && !getenv("NGPLAYER_NEW_INSTANCE")) ipc_listen();
#endif
    t0 = SDL_GetPerformanceCounter(); tlast = t0;
    freq = (double)SDL_GetPerformanceFrequency();
#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(iter, 0, 1);
#else
    while (running) iter();
#endif
#ifndef __EMSCRIPTEN__
    if (!shot) { settings_save(); ma_list_save(); }
#endif
#ifndef __EMSCRIPTEN__
    ipc_close();
#endif
    if (g_dev) SDL_CloseAudioDevice(g_dev);
    unload();
    gfx_shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
