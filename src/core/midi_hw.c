/* SPDX-License-Identifier: GPL-3.0-or-later */
/* MIDI output through the ALSA sequencer: a port of ngPlayer is connected to a hardware port (or any writable port) and the messages are put on a real-time
 * queue with their time stamps, so that the notes keep their time however the audio blocks of the player come (the queue is the clock). */
#include "midi_hw.h"
#if NG_HWMIDI_ALSA
#define _GNU_SOURCE
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct MidiHw {
    snd_seq_t *seq;
    snd_midi_event_t *enc;
    int port, queue, dcl, dpt;
    char name[64];
    double act[512]; int nact;                                                         /* the queue times of the last messages (for the activity lamp) */
};

static int find_dest(snd_seq_t *seq, const char *want, int *cl, int *pt, char *name, size_t cap) {
    snd_seq_client_info_t *ci; snd_seq_port_info_t *pi;
    snd_seq_client_info_alloca(&ci); snd_seq_port_info_alloca(&pi);
    int self = snd_seq_client_id(seq), wc = -1, wp = -1;
    if (want && sscanf(want, "%d:%d", &wc, &wp) != 2) wc = wp = -1;
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq, ci) >= 0) {
        int c = snd_seq_client_info_get_client(ci);
        const char *cname = snd_seq_client_info_get_name(ci);
        if (c == 0 || c == self || strcasestr(cname, "Midi Through")) continue;      /* System, ourselves and the loop-back */
        int kernel = snd_seq_client_info_get_type(ci) == SND_SEQ_KERNEL_CLIENT;
        snd_seq_port_info_set_client(pi, c); snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(seq, pi) >= 0) {
            unsigned caps = snd_seq_port_info_get_capability(pi);
            if ((caps & (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE)) != (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE)) continue;
            if (caps & SND_SEQ_PORT_CAP_NO_EXPORT) continue;
            int p = snd_seq_port_info_get_port(pi); const char *pname = snd_seq_port_info_get_name(pi);
            if (wc >= 0) { if (c != wc || p != wp) continue; }
            else if (want && *want) { if (!strcasestr(cname, want) && !strcasestr(pname, want)) continue; }
            else if (!kernel) continue;                                              /* without a wish: a hardware port, not a software synth */
            *cl = c; *pt = p; snprintf(name, cap, "%s", cname);
            return 1;
        }
    }
    return 0;
}

int midi_hw_list(MidiPort *out, int max) {
    snd_seq_t *seq; int n = 0;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, SND_SEQ_NONBLOCK) < 0) return 0;
    snd_seq_client_info_t *ci; snd_seq_port_info_t *pi;
    snd_seq_client_info_alloca(&ci); snd_seq_port_info_alloca(&pi);
    int self = snd_seq_client_id(seq);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(seq, ci) >= 0 && n < max) {
        int c = snd_seq_client_info_get_client(ci);
        const char *cname = snd_seq_client_info_get_name(ci);
        if (c == 0 || c == self || strcasestr(cname, "Midi Through") || !strcmp(cname, "ngPlayer")) continue;
        int kernel = snd_seq_client_info_get_type(ci) == SND_SEQ_KERNEL_CLIENT;
        snd_seq_port_info_set_client(pi, c); snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(seq, pi) >= 0 && n < max) {
            unsigned caps = snd_seq_port_info_get_capability(pi);
            if ((caps & (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE)) != (SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE)) continue;
            if (caps & SND_SEQ_PORT_CAP_NO_EXPORT) continue;
            int p = snd_seq_port_info_get_port(pi); const char *pname = snd_seq_port_info_get_name(pi);
            MidiPort *o = &out[n++];
            snprintf(o->id, sizeof o->id, "%d:%d", c, p); snprintf(o->client, sizeof o->client, "%s", cname);
            if (!strcmp(cname, pname)) snprintf(o->label, sizeof o->label, "%s", cname); else snprintf(o->label, sizeof o->label, "%s - %s", cname, pname);
            o->hw = kernel;
            int card = snd_seq_client_info_get_card(ci); char kp[64] = "";
            if (card >= 0) {                                                       /* the place of the card in the system (USB port "3-4.3"): two identical interfaces are told apart, and again after a restart */
                char lnk[64], real[512]; snprintf(lnk, sizeof lnk, "/sys/class/sound/card%d/device", card);
                if (realpath(lnk, real)) { char *sl = strrchr(real, '/'); if (sl) { *sl = 0; sl = strrchr(real, '/'); if (sl) snprintf(kp, sizeof kp, "%s", sl + 1); } }
            }
            snprintf(o->key, sizeof o->key, "%s|%s|%d", kp, cname, p);
        }
    }
    snd_seq_close(seq);
    return n;
}
void midi_hw_id(const MidiHw *h, char *out, size_t cap) { snprintf(out, cap, "%d:%d", h ? h->dcl : 0, h ? h->dpt : 0); }

MidiHw *midi_hw_open(const char *want) {
    snd_seq_t *seq;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, SND_SEQ_NONBLOCK) < 0) return NULL;
    snd_seq_set_client_name(seq, "ngPlayer");
    snd_seq_set_output_buffer_size(seq, 1 << 16);
    { int r = snd_seq_set_client_pool_output(seq, 2000); if (r < 0 && getenv("NGPLAYER_MIDI_LOG")) fprintf(stderr, "  pool size failed: %s\n", snd_strerror(r)); }      /* a SysEx takes a cell for every 12 bytes: the default 500 cells are full after about 20 long messages (the kernel allows 2000 at most) */
    MidiHw *h = (MidiHw *)calloc(1, sizeof *h); h->seq = seq;
    if (!find_dest(seq, want, &h->dcl, &h->dpt, h->name, sizeof h->name)) { snd_seq_close(seq); free(h); return NULL; }
    h->port = snd_seq_create_simple_port(seq, "MIDI out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    h->queue = snd_seq_alloc_queue(seq);
    if (h->port < 0 || h->queue < 0 || snd_seq_connect_to(seq, h->port, h->dcl, h->dpt) < 0 || snd_midi_event_new(8192, &h->enc) < 0) { snd_seq_close(seq); free(h); return NULL; }
    snd_midi_event_no_status(h->enc, 1);
    snd_seq_start_queue(seq, h->queue, NULL); snd_seq_drain_output(seq);
    return h;
}
void midi_hw_close(MidiHw *h) {
    if (!h) return;
    midi_hw_drop(h); midi_hw_panic(h);
    snd_midi_event_free(h->enc); snd_seq_close(h->seq); free(h);
}
const char *midi_hw_name(const MidiHw *h) { return h ? h->name : ""; }
double midi_hw_time(const MidiHw *h) {
    snd_seq_queue_status_t *st; snd_seq_queue_status_alloca(&st);
    if (snd_seq_get_queue_status(h->seq, h->queue, st) < 0) return 0;
    const snd_seq_real_time_t *t = snd_seq_queue_status_get_real_time(st);
    return (double)t->tv_sec + (double)t->tv_nsec * 1e-9;
}
void midi_hw_send(MidiHw *h, const unsigned char *msg, int len, double at) {
    snd_seq_event_t ev;
    static int logging = -1; if (logging < 0) logging = getenv("NGPLAYER_MIDI_LOG") != NULL;       /* NGPLAYER_MIDI_LOG=1: every message that goes out, on stderr (queue time, bytes) */
    if (logging) { fprintf(stderr, "%9.3f %s%3d:", at < 0 ? midi_hw_time(h) : at, at < 0 ? "now " : "    ", len); for (int i = 0; i < len && i < 24; i++) fprintf(stderr, " %02X", msg[i]); if (len > 24) fprintf(stderr, " ..."); fputc('\n', stderr); }
    h->act[h->nact++ & 511] = at < 0 ? midi_hw_time(h) : at;
    snd_midi_event_reset_encode(h->enc);
    for (int i = 0; i < len; ) {
        snd_seq_ev_clear(&ev);
        long n = snd_midi_event_encode(h->enc, msg + i, len - i, &ev);
        if (n <= 0) break;
        i += (int)n;
        if (ev.type == SND_SEQ_EVENT_NONE) continue;
        snd_seq_ev_set_source(&ev, h->port); snd_seq_ev_set_subs(&ev);
        if (at < 0) snd_seq_ev_set_direct(&ev);
        else { snd_seq_real_time_t rt; rt.tv_sec = (unsigned)at; rt.tv_nsec = (unsigned)((at - (double)rt.tv_sec) * 1e9); snd_seq_ev_schedule_real(&ev, h->queue, 0, &rt); }
        int r = snd_seq_event_output(h->seq, &ev);
        if (r < 0 && logging) fprintf(stderr, "  event_output failed: %s\n", snd_strerror(r));
    }
    int r = snd_seq_drain_output(h->seq);
    if (r < 0 && logging) fprintf(stderr, "  drain failed: %s\n", snd_strerror(r));
}
int midi_hw_activity(const MidiHw *h, double window) {        /* 1 when a message went out (its time stamp in the queue) within the last `window` seconds */
    if (!h) return 0;
    double now = midi_hw_time(h); int n = h->nact < 512 ? h->nact : 512;
    for (int i = 0; i < n; i++) { double t = h->act[(h->nact - 1 - i) & 511]; if (t <= now && t > now - window) return 1; }
    return 0;
}
void midi_hw_drop(MidiHw *h) {
    if (!h) return;
    snd_seq_drop_output(h->seq);
    snd_seq_remove_events_t *re; snd_seq_remove_events_alloca(&re);
    snd_seq_remove_events_set_queue(re, h->queue); snd_seq_remove_events_set_condition(re, SND_SEQ_REMOVE_OUTPUT);
    snd_seq_remove_events(h->seq, re);
}
void midi_hw_panic(MidiHw *h) {
    if (!h) return;
    for (int c = 0; c < 16; c++) {
        static const unsigned char ctl[3] = { 120, 123, 121 };                       /* all sound off, all notes off, reset all controllers */
        for (int k = 0; k < 3; k++) { unsigned char m[3] = { (unsigned char)(0xB0 | c), ctl[k], 0 }; midi_hw_send(h, m, 3, -1.0); }
    }
}
#elif NG_HWMIDI
/* ---- Windows (WinMM) and macOS (CoreMIDI): neither has a queue that sends a message at a given time, so a thread of our own does it: the messages wait in a list sorted by their
 * time (seconds of a monotonic clock, the same clock midi_hw_time() returns) and the thread sends each one when its time comes (sleeping, then a short spin for the last half millisecond). ---- */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef NG_HWMIDI_WIN
#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <CoreMIDI/CoreMIDI.h>
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach_time.h>
#endif

typedef struct { double t; unsigned long seq; int len; unsigned char *p; } HwEv;
struct MidiHw {
    char name[64], id[16];
    HwEv *q; int nq, cap; unsigned long seq;             /* the waiting messages, sorted by (t, seq) */
    volatile int quit;
    double act[512]; int nact;
#ifdef NG_HWMIDI_WIN
    HMIDIOUT out; CRITICAL_SECTION lock; HANDLE wake, thr;
    struct { MIDIHDR h; } sx[16];                        /* SysEx buffers in flight (WinMM keeps them until the device has sent them) */
    int m2; void *m2c;                                   /* Windows MIDI Services through ngplayer_midi2.dll (the service sends at the time stamp) */
    int stream; HMIDISTRM strm; double t0; DWORD lasttick; CRITICAL_SECTION slock; MIDIHDR *fl[256];   /* stream mode (NGPLAYER_MIDI_STREAM): midiStreamOut with time-stamped events */
#else
    MIDIClientRef cli; MIDIPortRef port; MIDIEndpointRef dst;
    pthread_mutex_t lock; pthread_cond_t cv; pthread_t thr;
#endif
};

static const char *strcasestr_(const char *a, const char *b) {
    if (!*b) return a;
    for (; *a; a++) { const char *x = a, *y = b; while (*x && *y && ((*x | 32) == (*y | 32))) { x++; y++; } if (!*y) return a; }
    return NULL;
}
static double hw_now(void) {
#ifdef NG_HWMIDI_WIN
    static LARGE_INTEGER f; LARGE_INTEGER c; if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart;
#else
    static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);        /* macOS: the host clock CoreMIDI time stamps use */
    return (double)mach_absolute_time() * (double)tb.numer / (double)tb.denom * 1e-9;
#endif
}
#define HW_LEAD 0.015                                                                /* hand a message to the driver this long before its time: it sends it exactly then (CoreMIDI, WinMM stream) */
#ifndef NG_HWMIDI_WIN
static MIDITimeStamp hw_host_ticks(double t) {                                      /* seconds of hw_now() -> CoreMIDI host time */
    static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb);
    return t <= 0 ? 0 : (MIDITimeStamp)(t * 1e9 * (double)tb.denom / (double)tb.numer);
}
#endif
static void hw_lock(MidiHw *h) {
#ifdef NG_HWMIDI_WIN
    EnterCriticalSection(&h->lock);
#else
    pthread_mutex_lock(&h->lock);
#endif
}
static void hw_unlock(MidiHw *h) {
#ifdef NG_HWMIDI_WIN
    LeaveCriticalSection(&h->lock);
#else
    pthread_mutex_unlock(&h->lock);
#endif
}
static void hw_wake(MidiHw *h) {
#ifdef NG_HWMIDI_WIN
    SetEvent(h->wake);
#else
    pthread_cond_signal(&h->cv);
#endif
}

#ifdef NG_HWMIDI_WIN
static int g_stream;
void midi_hw_stream_set(int on) { g_stream = on != 0; }
int midi_hw_stream_get(void) { return g_stream; }
/* ---- Windows MIDI Services: ngplayer_midi2.dll (built with MSVC, packaging/windows/midi2) is loaded when it is there; the machine may not have the service: then everything stays with WinMM ---- */
typedef struct { char id[160]; char name[96]; } M2Port;
static HMODULE m2dll; static int m2tried, m2ok;
static int (*m2_available)(void); static int (*m2_list)(M2Port *, int); static void *(*m2_open)(const char *); static void (*m2_close)(void *);
static int (*m2_send)(void *, const unsigned char *, int, double); static int (*m2_error)(char *, int);
static M2Port m2tab[32]; static int m2n;
static int m2_load(void) {
    if (m2tried) return m2ok;
    m2tried = 1;
    int log = getenv("NGPLAYER_MIDI_LOG") != NULL;
    m2dll = LoadLibraryA("ngplayer_midi2.dll");
    if (!m2dll) { if (log) fprintf(stderr, "midi2: ngplayer_midi2.dll not found\n"); return 0; }
    m2_available = (int (*)(void))GetProcAddress(m2dll, "ngm2_available"); m2_list = (int (*)(M2Port *, int))GetProcAddress(m2dll, "ngm2_list");
    m2_open = (void *(*)(const char *))GetProcAddress(m2dll, "ngm2_open"); m2_close = (void (*)(void *))GetProcAddress(m2dll, "ngm2_close");
    m2_send = (int (*)(void *, const unsigned char *, int, double))GetProcAddress(m2dll, "ngm2_send"); m2_error = (int (*)(char *, int))GetProcAddress(m2dll, "ngm2_error");
    if (!m2_available || !m2_list || !m2_open || !m2_close || !m2_send) { if (log) fprintf(stderr, "midi2: the DLL is incomplete\n"); return 0; }
    m2ok = m2_available();
    if (log) { char e[256] = ""; if (m2_error) m2_error(e, sizeof e); fprintf(stderr, "midi2: service %s %s\n", m2ok ? "available" : "NOT available", e); }
    return m2ok;
}

/* ---- Windows stream mode: every message is a one-event stream buffer whose delta time is counted from the one before; the stream clock runs at 10000 ticks a second.
 * The clock of the stream is followed through midiStreamPosition, so the two clocks do not drift apart. ---- */
#ifndef MEVT_LONGMSG
#define MEVT_LONGMSG 0x80
#endif
#define ST_RATE 10000.0
static void strm_reap(MidiHw *h, int force) {
    for (int i = 0; i < 256; i++) {
        MIDIHDR *hd = h->fl[i];
        if (hd && ((hd->dwFlags & MHDR_DONE) || force)) { midiOutUnprepareHeader((HMIDIOUT)h->strm, hd, sizeof *hd); free(hd->lpData); free(hd); h->fl[i] = NULL; }
    }
}
static void strm_sync(MidiHw *h) {                                                  /* where is the stream clock now? (after a start / restart) */
    MMTIME mt; memset(&mt, 0, sizeof mt); mt.wType = TIME_TICKS;
    DWORD p = 0; if (midiStreamPosition(h->strm, &mt, sizeof mt) == MMSYSERR_NOERROR && mt.wType == TIME_TICKS) p = mt.u.ticks;
    h->t0 = hw_now() - (double)p / ST_RATE; h->lasttick = p;
}
static int strm_open(MidiHw *h, UINT dev) {
    if (midiStreamOpen(&h->strm, &dev, 1, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) return 0;
    MIDIPROPTIMEDIV td = { sizeof td, (DWORD)ST_RATE }; MIDIPROPTEMPO tp = { sizeof tp, 1000000 };      /* 10000 ticks per quarter at 1 s per quarter */
    if (midiStreamProperty(h->strm, (LPBYTE)&td, MIDIPROP_SET | MIDIPROP_TIMEDIV) != MMSYSERR_NOERROR ||
        midiStreamProperty(h->strm, (LPBYTE)&tp, MIDIPROP_SET | MIDIPROP_TEMPO) != MMSYSERR_NOERROR ||
        midiStreamRestart(h->strm) != MMSYSERR_NOERROR) { midiStreamClose(h->strm); return 0; }
    InitializeCriticalSection(&h->slock); strm_sync(h); return 1;
}
static void strm_out(MidiHw *h, const unsigned char *m, int len, double at) {
    EnterCriticalSection(&h->slock);
    MMTIME mt; memset(&mt, 0, sizeof mt); mt.wType = TIME_TICKS;
    if (midiStreamPosition(h->strm, &mt, sizeof mt) == MMSYSERR_NOERROR && mt.wType == TIME_TICKS) {   /* follow the stream clock */
        double d = (hw_now() - (double)mt.u.ticks / ST_RATE) - h->t0;
        if (fabs(d) < 0.05) h->t0 += d * 0.1; else h->t0 += d;
    }
    double rel = at - h->t0; DWORD tick = rel > 0 ? (DWORD)(rel * ST_RATE) : 0, delta = 0;
    if (tick > h->lasttick) { delta = tick - h->lasttick; h->lasttick = tick; }                           /* late: no delay */
    int shortmsg = len <= 3 && m[0] != 0xF0; DWORD bytes = shortmsg ? 12 : 12 + (((DWORD)len + 3) & ~3u);
    int k = -1;
    for (int tries = 0; tries < 2000 && k < 0; tries++) {
        strm_reap(h, 0);
        for (int i = 0; i < 256; i++) if (!h->fl[i]) { k = i; break; }
        if (k < 0) Sleep(1);
    }
    if (k < 0) { LeaveCriticalSection(&h->slock); return; }
    MIDIHDR *hd = (MIDIHDR *)calloc(1, sizeof *hd); DWORD *w = (DWORD *)calloc(1, bytes);
    if (!hd || !w) { free(hd); free(w); LeaveCriticalSection(&h->slock); return; }
    w[0] = delta; w[1] = 0;
    if (shortmsg) w[2] = m[0] | (len > 1 ? (DWORD)m[1] << 8 : 0) | (len > 2 ? (DWORD)m[2] << 16 : 0);
    else { w[2] = ((DWORD)MEVT_LONGMSG << 24) | (DWORD)len; memcpy(&w[3], m, (size_t)len); }
    hd->lpData = (LPSTR)w; hd->dwBufferLength = hd->dwBytesRecorded = bytes;
    if (midiOutPrepareHeader((HMIDIOUT)h->strm, hd, sizeof *hd) != MMSYSERR_NOERROR) { free(w); free(hd); LeaveCriticalSection(&h->slock); return; }
    if (midiStreamOut(h->strm, hd, sizeof *hd) != MMSYSERR_NOERROR) { midiOutUnprepareHeader((HMIDIOUT)h->strm, hd, sizeof *hd); free(w); free(hd); }
    else h->fl[k] = hd;
    LeaveCriticalSection(&h->slock);
}
#endif

/* ---- the device: one message, now ---- */
static void hw_out(MidiHw *h, const unsigned char *m, int len, double at) {
#ifdef NG_HWMIDI_WIN
    if (h->m2) { double d = at - hw_now(); m2_send(h->m2c, m, len, d > 0 ? d : 0); return; }
    if (h->stream) { strm_out(h, m, len, at); return; }
    if (len <= 3 && m[0] != 0xF0) {
        DWORD v = m[0] | (len > 1 ? (DWORD)m[1] << 8 : 0) | (len > 2 ? (DWORD)m[2] << 16 : 0);
        midiOutShortMsg(h->out, v);
        return;
    }
    int k = -1;                                                                     /* a SysEx message: a free header (the device has finished with it), waiting a moment if all are busy */
    for (int tries = 0; tries < 2000 && k < 0; tries++) {
        for (int i = 0; i < 16; i++) {
            MIDIHDR *hd = &h->sx[i].h;
            if (!hd->lpData) { k = i; break; }
            if (hd->dwFlags & MHDR_DONE) { midiOutUnprepareHeader(h->out, hd, sizeof *hd); free(hd->lpData); memset(hd, 0, sizeof *hd); k = i; break; }
        }
        if (k < 0) Sleep(1);
    }
    if (k < 0) return;
    MIDIHDR *hd = &h->sx[k].h; memset(hd, 0, sizeof *hd);
    hd->lpData = (LPSTR)malloc((size_t)len); if (!hd->lpData) return;
    memcpy(hd->lpData, m, (size_t)len); hd->dwBufferLength = hd->dwBytesRecorded = (DWORD)len;
    if (midiOutPrepareHeader(h->out, hd, sizeof *hd) != MMSYSERR_NOERROR) { free(hd->lpData); memset(hd, 0, sizeof *hd); return; }
    if (midiOutLongMsg(h->out, hd, sizeof *hd) != MMSYSERR_NOERROR) { midiOutUnprepareHeader(h->out, hd, sizeof *hd); free(hd->lpData); memset(hd, 0, sizeof *hd); }
#else
    Byte buf[1024 + 256]; MIDIPacketList *pl = (MIDIPacketList *)buf; void *big = NULL;
    if (len > 1024) { big = malloc((size_t)len + 256); if (!big) return; pl = (MIDIPacketList *)big; }
    MIDIPacket *pk = MIDIPacketListInit(pl);
    pk = MIDIPacketListAdd(pl, big ? (size_t)len + 256 : sizeof buf, pk, at > hw_now() ? hw_host_ticks(at) : 0, (ByteCount)len, m);
    if (pk) MIDISend(h->port, h->dst, pl);
    free(big);
#endif
}

static void *hw_thread(void *arg) {
    MidiHw *h = (MidiHw *)arg;
    for (;;) {
        hw_lock(h);
        for (;;) {
            if (h->nq == 0) break;
            double dt = h->q[0].t - hw_now();
#ifdef NG_HWMIDI_WIN
            if (!h->stream && !h->m2) { if (dt <= 0.0003) break; }
            else { if (dt <= HW_LEAD) break; dt -= HW_LEAD; }
#else
            if (dt <= HW_LEAD) break;                                               /* CoreMIDI schedules it by its time stamp */
            dt -= HW_LEAD;
#endif
            hw_unlock(h);                                                           /* not yet: sleep until just before it, new (earlier) messages wake us */
            if (dt > 0.0015) {
#ifdef NG_HWMIDI_WIN
                WaitForSingleObject(h->wake, (DWORD)((dt - 0.001) * 1000.0 < 1.0 ? 1 : (dt - 0.001) * 1000.0));
#else
                struct timespec ts; double tw = hw_now() + dt - 0.001; ts.tv_sec = (time_t)tw; ts.tv_nsec = (long)((tw - (double)ts.tv_sec) * 1e9);
                pthread_mutex_lock(&h->lock); pthread_cond_timedwait(&h->cv, &h->lock, &ts); pthread_mutex_unlock(&h->lock);
#endif
            }
            hw_lock(h);
            if (h->quit) break;
        }
        if (h->quit && h->nq == 0) { hw_unlock(h); break; }
        if (h->nq == 0) {                                                           /* nothing to do: wait for a message (at most 50 ms, then look at quit again) */
#ifdef NG_HWMIDI_WIN
            hw_unlock(h); WaitForSingleObject(h->wake, 50); continue;
#else
            struct timespec ts; double tw = hw_now() + 0.05; ts.tv_sec = (time_t)tw; ts.tv_nsec = (long)((tw - (double)ts.tv_sec) * 1e9);
            pthread_cond_timedwait(&h->cv, &h->lock, &ts); hw_unlock(h); continue;
#endif
        }
        HwEv e = h->q[0]; memmove(&h->q[0], &h->q[1], (size_t)(h->nq - 1) * sizeof *h->q); h->nq--;
        hw_unlock(h);
        hw_out(h, e.p, e.len, e.t); free(e.p);
    }
    return NULL;
}
#ifdef NG_HWMIDI_WIN
static DWORD WINAPI hw_thread_win(LPVOID a) { hw_thread(a); return 0; }
#endif

/* ---- the ports ---- */
#ifdef NG_HWMIDI_WIN
static int is_gs(const char *n) { return strstr(n, "Microsoft") != NULL; }        /* "Microsoft GS Wavetable Synth" (software), "Microsoft MIDI Mapper" */
int midi_hw_list(MidiPort *out, int max) {
    int n = 0, cnt = (int)midiOutGetNumDevs();
    for (int i = 0; i < cnt && n < max; i++) {
        MIDIOUTCAPSA c; if (midiOutGetDevCapsA((UINT)i, &c, sizeof c) != MMSYSERR_NOERROR) continue;
        if (strstr(c.szPname, "MIDI Mapper")) continue;
        MidiPort *o = &out[n++]; memset(o, 0, sizeof *o);
        snprintf(o->id, sizeof o->id, "%d", i); snprintf(o->client, sizeof o->client, "%s", c.szPname); snprintf(o->label, sizeof o->label, "%s", c.szPname);
        o->hw = !is_gs(c.szPname);
    }
    if (m2_load()) {                                                                /* the same devices again through Windows MIDI Services (own entries, the name says so) */
        m2n = m2_list(m2tab, 32);
        for (int i = 0; i < m2n && n < max; i++) {
            MidiPort *o = &out[n++]; memset(o, 0, sizeof *o);
            snprintf(o->id, sizeof o->id, "m2:%d", i);
            snprintf(o->client, sizeof o->client, "%.40s (MIDI Services)", m2tab[i].name); snprintf(o->label, sizeof o->label, "%s", o->client);
            o->hw = !is_gs(m2tab[i].name);
        }
    }
    return n;
}
#else
static void cf_str(CFStringRef r, char *out, size_t cap) { out[0] = 0; if (r) { CFStringGetCString(r, out, (CFIndex)cap, kCFStringEncodingUTF8); } }
int midi_hw_list(MidiPort *out, int max) {
    int n = 0; ItemCount cnt = MIDIGetNumberOfDestinations();
    for (ItemCount i = 0; i < cnt && n < max; i++) {
        MIDIEndpointRef e = MIDIGetDestination(i); if (!e) continue;
        MidiPort *o = &out[n++]; memset(o, 0, sizeof *o);
        SInt32 uid = 0; MIDIObjectGetIntegerProperty(e, kMIDIPropertyUniqueID, &uid);
        snprintf(o->id, sizeof o->id, "%d", (int)uid);
        CFStringRef nm = NULL; MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &nm); cf_str(nm, o->label, sizeof o->label); if (nm) CFRelease(nm);
        nm = NULL; MIDIObjectGetStringProperty(e, kMIDIPropertyName, &nm); cf_str(nm, o->client, sizeof o->client); if (nm) CFRelease(nm);
        if (!o->label[0]) snprintf(o->label, sizeof o->label, "%s", o->client[0] ? o->client : "MIDI");
        if (!o->client[0]) snprintf(o->client, sizeof o->client, "%s", o->label);
        snprintf(o->key, sizeof o->key, "%d|%.60s|0", (int)uid, o->client);                   /* the CoreMIDI unique ID tells two interfaces with the same name apart; the name is the fallback when the ID is gone */
        MIDIEntityRef ent = 0; o->hw = MIDIEndpointGetEntity(e, &ent) == noErr && ent != 0;         /* an endpoint with an entity belongs to a device; one without is made by a program (IAC bus, a software synth) */
    }
    return n;
}
#endif

MidiHw *midi_hw_open(const char *want) {
    MidiPort ports[32]; int n = midi_hw_list(ports, 32), pick = -1;
    if (want && *want) {                                                           /* an id, else a part of the name */
        for (int i = 0; i < n && pick < 0; i++) if (!strcmp(ports[i].id, want)) pick = i;
        for (int i = 0; i < n && pick < 0; i++) if (strcasestr_(ports[i].client, want) || strcasestr_(ports[i].label, want)) pick = i;
    } else for (int i = 0; i < n && pick < 0; i++) if (ports[i].hw) pick = i;     /* without a wish: a device, not a software synth */
    if (pick < 0) return NULL;
    MidiHw *h = (MidiHw *)calloc(1, sizeof *h); if (!h) return NULL;
    snprintf(h->name, sizeof h->name, "%s", ports[pick].client); snprintf(h->id, sizeof h->id, "%s", ports[pick].id);
#ifdef NG_HWMIDI_WIN
    if (!strncmp(ports[pick].id, "m2:", 3)) {
        int ix = atoi(ports[pick].id + 3); if (ix < 0 || ix >= m2n) { free(h); return NULL; }
        h->m2c = m2_open(m2tab[ix].id); if (!h->m2c) { free(h); return NULL; }
        h->m2 = 1;
    } else
    if (g_stream || getenv("NGPLAYER_MIDI_STREAM")) h->stream = strm_open(h, (UINT)atoi(ports[pick].id));      /* experimental: time-stamped midiStream, else the plain midiOut below */
    if (!h->m2 && !h->stream && midiOutOpen(&h->out, (UINT)atoi(ports[pick].id), 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { free(h); return NULL; }
    InitializeCriticalSection(&h->lock); h->wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    timeBeginPeriod(1);                                                            /* 1 ms timer: the sleeps of the thread are exact enough */
    h->thr = CreateThread(NULL, 0, hw_thread_win, h, 0, NULL);
    SetThreadPriority(h->thr, THREAD_PRIORITY_TIME_CRITICAL);
#else
    SInt32 uid = atoi(ports[pick].id); MIDIObjectRef obj = 0; MIDIObjectType ty;
    if (MIDIObjectFindByUniqueID(uid, &obj, &ty) != noErr || !obj) { free(h); return NULL; }
    h->dst = (MIDIEndpointRef)obj;
    if (MIDIClientCreate(CFSTR("ngPlayer"), NULL, NULL, &h->cli) != noErr || MIDIOutputPortCreate(h->cli, CFSTR("MIDI out"), &h->port) != noErr) { free(h); return NULL; }
    pthread_mutex_init(&h->lock, NULL); pthread_cond_init(&h->cv, NULL);
    pthread_create(&h->thr, NULL, hw_thread, h);
#endif
    return h;
}
void midi_hw_id(const MidiHw *h, char *out, size_t cap) { snprintf(out, cap, "%s", h ? h->id : ""); }
const char *midi_hw_name(const MidiHw *h) { return h ? h->name : ""; }
double midi_hw_time(const MidiHw *h) { (void)h; return hw_now(); }
void midi_hw_send(MidiHw *h, const unsigned char *msg, int len, double at) {
    static int logging = -1; if (logging < 0) logging = getenv("NGPLAYER_MIDI_LOG") != NULL;
    if (!h || len <= 0) return;
    double t = at < 0 ? hw_now() : at;
    if (logging) { fprintf(stderr, "%9.3f %s%3d:", t, at < 0 ? "now " : "    ", len); for (int i = 0; i < len && i < 24; i++) fprintf(stderr, " %02X", msg[i]); if (len > 24) fprintf(stderr, " ..."); fputc('\n', stderr); }
    unsigned char *c = (unsigned char *)malloc((size_t)len); if (!c) return; memcpy(c, msg, (size_t)len);
    hw_lock(h);
    h->act[h->nact++ & 511] = t;
    if (h->nq == h->cap) { int nc = h->cap ? h->cap * 2 : 1024; HwEv *nq = (HwEv *)realloc(h->q, (size_t)nc * sizeof *nq); if (!nq) { hw_unlock(h); free(c); return; } h->q = nq; h->cap = nc; }
    int i = h->nq; while (i > 0 && h->q[i - 1].t > t) i--;                         /* sorted in: most messages arrive in order and go to the end */
    memmove(&h->q[i + 1], &h->q[i], (size_t)(h->nq - i) * sizeof *h->q);
    h->q[i].t = t; h->q[i].seq = h->seq++; h->q[i].len = len; h->q[i].p = c; h->nq++;
    int first = i == 0;
    hw_unlock(h);
    if (first) hw_wake(h);
}
int midi_hw_activity(const MidiHw *h, double window) {
    if (!h) return 0;
    double now = hw_now(); int n = h->nact < 512 ? h->nact : 512;
    for (int i = 0; i < n; i++) { double t = h->act[(h->nact - 1 - i) & 511]; if (t <= now && t > now - window) return 1; }
    return 0;
}
void midi_hw_drop(MidiHw *h) {
    if (!h) return;
    hw_lock(h); for (int i = 0; i < h->nq; i++) free(h->q[i].p); h->nq = 0; hw_unlock(h);
#ifdef NG_HWMIDI_WIN
    if (h->stream) { EnterCriticalSection(&h->slock); midiStreamStop(h->strm); strm_reap(h, 0); midiStreamRestart(h->strm); strm_sync(h); LeaveCriticalSection(&h->slock); }   /* what the stream holds goes too */
#endif
#ifdef NG_HWMIDI_MAC
    MIDIFlushOutput(h->dst);                                                         /* what CoreMIDI already holds goes too */
#endif
}
void midi_hw_panic(MidiHw *h) {
    if (!h) return;
    for (int c = 0; c < 16; c++) {
        static const unsigned char ctl[3] = { 120, 123, 121 };                       /* all sound off, all notes off, reset all controllers */
        for (int k = 0; k < 3; k++) { unsigned char m[3] = { (unsigned char)(0xB0 | c), ctl[k], 0 }; midi_hw_send(h, m, 3, -1.0); }
    }
}
void midi_hw_close(MidiHw *h) {
    if (!h) return;
    midi_hw_drop(h); midi_hw_panic(h);                                               /* the panic is sent by the thread before it ends */
    h->quit = 1; hw_wake(h);
#ifdef NG_HWMIDI_WIN
    WaitForSingleObject(h->thr, 2000); CloseHandle(h->thr); CloseHandle(h->wake);
    if (h->m2) {
        Sleep(60); m2_close(h->m2c); timeEndPeriod(1); DeleteCriticalSection(&h->lock); free(h->q); free(h); return;
    }
    if (h->stream) {
        Sleep(60);                                                                  /* let the stream play the panic */
        midiStreamStop(h->strm);
        for (int w = 0; w < 100; w++) { int open = 0; for (int i = 0; i < 256; i++) if (h->fl[i] && !(h->fl[i]->dwFlags & MHDR_DONE)) open = 1; if (!open) break; Sleep(5); }
        strm_reap(h, 1); midiStreamClose(h->strm); timeEndPeriod(1); DeleteCriticalSection(&h->slock); DeleteCriticalSection(&h->lock); free(h->q); free(h); return;
    }
    for (int i = 0; i < 16; i++) { MIDIHDR *hd = &h->sx[i].h; if (hd->lpData) { for (int w = 0; w < 100 && !(hd->dwFlags & MHDR_DONE); w++) Sleep(5); midiOutUnprepareHeader(h->out, hd, sizeof *hd); free(hd->lpData); } }
    midiOutReset(h->out); midiOutClose(h->out); timeEndPeriod(1); DeleteCriticalSection(&h->lock);
#else
    pthread_join(h->thr, NULL); MIDIPortDispose(h->port); MIDIClientDispose(h->cli); pthread_mutex_destroy(&h->lock); pthread_cond_destroy(&h->cv);
#endif
    free(h->q); free(h);
}
#else
const char *midi_hw_unused_;
#endif
