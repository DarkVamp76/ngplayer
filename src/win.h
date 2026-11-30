/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Windows: the few things the POSIX code does differently (src/win.c). windows.h stays out of the other files,
 * its macros would collide with names there. */
#ifndef NG_WIN_H
#define NG_WIN_H
#ifdef _WIN32
#include <stddef.h>
#include <stdlib.h>
#include <direct.h>
#include <io.h>

#ifndef PATH_MAX
#define PATH_MAX 260
#endif
/* POSIX names used by the player */
#define realpath(p, r) win_realpath((p), (r))
#define mkdir(p, m) _mkdir(p)
#define localtime_r(t, tm) (localtime_s((tm), (t)) ? NULL : (tm))

char *win_realpath(const char *p, char *r);              /* _fullpath with '/' (r holds PATH_MAX) */
void win_env_init(void);                                  /* HOME, XDG_CONFIG_HOME, XDG_CACHE_HOME from the Windows user folders (with '/') */
int win_exe_dir(char *out, size_t cap);                   /* folder of ngplayer.exe, '/' separated; 0 = ok */
int win_http_get(const char *url, const char *dest, int timeout_s, const char *agent, volatile int *cancel);   /* WinINet download: 0 ok, 22 HTTP error, -1 other */
int win_rename(const char *from, const char *to);         /* rename that replaces an existing target (as POSIX rename) */
/* one player instance: a named pipe per user */
int win_ipc_send(const char *msg, size_t n);              /* 1 when a running player took it */
int win_ipc_listen(void);                                 /* 0 = listening */
int win_ipc_read(char *buf, size_t cap);                  /* a message of a second start (0-terminated), 0 = none */
void win_ipc_close(void);
#endif
#endif
