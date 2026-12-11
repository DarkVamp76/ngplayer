/* SPDX-License-Identifier: GPL-3.0-or-later */
/* MIDI output to real hardware (a Roland MT-32, a Sound Canvas, any synth on a MIDI interface) through the ALSA sequencer (Linux), WinMM (Windows) or CoreMIDI (macOS): NG_HWMIDI. */
#pragma once
#include <stddef.h>

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(NG_NO_HWMIDI)
#define NG_HWMIDI 1
#define NG_HWMIDI_ALSA 1                                 /* Linux: the ALSA sequencer (its queue keeps the time) */
#elif defined(_WIN32) && !defined(NG_NO_HWMIDI)
#define NG_HWMIDI 1
#define NG_HWMIDI_WIN 1                                  /* Windows: WinMM (midiOut), the time is kept by a thread of our own */
#elif defined(__APPLE__) && !defined(NG_NO_HWMIDI)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#define NG_HWMIDI 1
#define NG_HWMIDI_MAC 1                                  /* macOS: CoreMIDI, the time is kept by a thread of our own */
#else
#define NG_HWMIDI 0
#endif
#else
#define NG_HWMIDI 0
#endif
typedef struct MidiHw MidiHw;

typedef struct { char id[16]; char client[64]; char label[112]; int hw; char key[96]; } MidiPort;   /* id "client:port", client name, key = a name that stays the same when the interface is plugged in again (Linux: the USB port + the names), "client - port" for the list, hw: a kernel (real hardware) port */
#ifdef NG_HWMIDI_WIN
void    midi_hw_stream_set(int on);                     /* Windows: send through a time-stamped midiStream (takes effect when the port is opened) */
int     midi_hw_stream_get(void);
#endif
int     midi_hw_list(MidiPort *out, int max);              /* every port that can take MIDI output (not ourselves, not the loop-back); returns how many */
void    midi_hw_id(const MidiHw *h, char *out, size_t cap);  /* "client:port" of the port in use */
MidiHw *midi_hw_open(const char *want);                 /* want: NULL / "" = the first hardware port, else a part of the client or port name ("UM-ONE") or "client:port" (24:0); NULL if none */
void    midi_hw_close(MidiHw *h);
const char *midi_hw_name(const MidiHw *h);              /* the client name of the port that is in use */
double  midi_hw_time(const MidiHw *h);                  /* the time of the output queue in seconds (a real-time clock) */
void    midi_hw_send(MidiHw *h, const unsigned char *msg, int len, double at);      /* one MIDI message (or a whole SysEx F0 .. F7) at the queue time `at`; at < 0: at once */
int     midi_hw_activity(const MidiHw *h, double window);   /* 1 when a message was sent within the last `window` seconds (time stamp of the queue) */
void    midi_hw_drop(MidiHw *h);                        /* forget everything that is scheduled but not sent yet */
void    midi_hw_panic(MidiHw *h);                       /* all sound off + all notes off + reset controllers on the 16 channels, at once */
