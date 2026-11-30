/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Windows layer of ngPlayer (see win.h). Built only for Windows. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wininet.h>
#include <stdio.h>
#include <string.h>
#include "win.h"

static void slashes(char *s) { for (; *s; s++) if (*s == '\\') *s = '/'; }

char *win_realpath(const char *p, char *r) {
    if (!_fullpath(r, p, PATH_MAX)) return NULL;
    DWORD a = GetFileAttributesA(r); if (a == INVALID_FILE_ATTRIBUTES) return NULL;     /* as POSIX realpath: the path has to exist */
    slashes(r); return r;
}

static void env_from(const char *name, const char *from, const char *sub) {
    const char *v = getenv(name); if (v && *v) return;
    const char *f = getenv(from); if (!f || !*f) return;
    char b[1024]; snprintf(b, sizeof b, "%s%s", f, sub); slashes(b);
    _putenv_s(name, b);
}
void win_env_init(void) {
    env_from("HOME", "USERPROFILE", "");                   /* Music folder: %USERPROFILE%/Music */
    env_from("XDG_CONFIG_HOME", "APPDATA", "");            /* settings, playlist, favorites: %APPDATA%/ngplayer */
    env_from("XDG_CACHE_HOME", "LOCALAPPDATA", "");        /* Mod Archive downloads, log: %LOCALAPPDATA%/ngplayer */
}

int win_exe_dir(char *out, size_t cap) {
    char b[MAX_PATH * 2]; DWORD n = GetModuleFileNameA(NULL, b, sizeof b);
    if (!n || n >= sizeof b) return -1;
    b[n] = 0; slashes(b);
    char *s = strrchr(b, '/'); if (s) *s = 0;
    snprintf(out, cap, "%s", b);
    return 0;
}

/* HTTP(S) GET into a file with WinINet (no curl.exe needed; proxy settings of the system apply). 0 = ok, 22 = HTTP error (as curl -f), -1 = other */
int win_http_get(const char *url, const char *dest, int timeout_s, const char *agent, volatile int *cancel) {
    HINTERNET in = InternetOpenA(agent, INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!in) return -1;
    DWORD ms = (DWORD)(timeout_s > 0 ? timeout_s : 30) * 1000, cms = 8000;
    InternetSetOptionA(in, INTERNET_OPTION_CONNECT_TIMEOUT, &cms, sizeof cms);
    InternetSetOptionA(in, INTERNET_OPTION_RECEIVE_TIMEOUT, &ms, sizeof ms);
    InternetSetOptionA(in, INTERNET_OPTION_SEND_TIMEOUT, &ms, sizeof ms);
    HINTERNET h = InternetOpenUrlA(in, url, NULL, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI, 0);
    if (!h) { InternetCloseHandle(in); return -1; }
    DWORD st = 0, sl = sizeof st;
    if (HttpQueryInfoA(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &st, &sl, NULL) && st >= 400) { InternetCloseHandle(h); InternetCloseHandle(in); return 22; }
    FILE *f = fopen(dest, "wb");
    if (!f) { InternetCloseHandle(h); InternetCloseHandle(in); return -1; }
    int rc = 0; DWORD t0 = GetTickCount(); char buf[16384]; DWORD n;
    for (;;) {
        if ((cancel && *cancel) || GetTickCount() - t0 > ms) { rc = -1; break; }
        if (!InternetReadFile(h, buf, sizeof buf, &n)) { rc = -1; break; }
        if (!n) break;
        if (fwrite(buf, 1, n, f) != n) { rc = -1; break; }
    }
    fclose(f);
    InternetCloseHandle(h); InternetCloseHandle(in);
    if (rc) remove(dest);
    return rc;
}

int win_rename(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
}

/* ---- one instance: \\.\pipe\ngplayer-<user>; the second start writes its lines and exits */
static HANDLE g_pipe = INVALID_HANDLE_VALUE;
static void pipe_name(char *out, size_t cap) {
    const char *o = getenv("NGPLAYER_SOCKET");             /* tests, several players (as the Unix socket path) */
    if (o && *o) { snprintf(out, cap, "\\\\.\\pipe\\%s", o); return; }
    char user[128] = "user"; DWORD n = sizeof user; GetUserNameA(user, &n);
    snprintf(out, cap, "\\\\.\\pipe\\ngplayer-%s", user);
}
int win_ipc_send(const char *msg, size_t n) {
    char name[256]; pipe_name(name, sizeof name);
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeA(name, 500)) return 0;
        h = CreateFileA(name, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) return 0;
    }
    DWORD w = 0; BOOL ok = WriteFile(h, msg, (DWORD)n, &w, NULL) && w == n;
    FlushFileBuffers(h); CloseHandle(h);
    return ok ? 1 : 0;
}
int win_ipc_listen(void) {
    char name[256]; pipe_name(name, sizeof name);
    g_pipe = CreateNamedPipeA(name, PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
                              1, 0, 8192, 0, NULL);
    return g_pipe == INVALID_HANDLE_VALUE ? -1 : 0;
}
int win_ipc_read(char *buf, size_t cap) {
    if (g_pipe == INVALID_HANDLE_VALUE || cap < 2) return 0;
    if (!ConnectNamedPipe(g_pipe, NULL)) {
        DWORD e = GetLastError();
        if (e == ERROR_PIPE_LISTENING) return 0;          /* nobody there */
        if (e != ERROR_PIPE_CONNECTED && e != ERROR_NO_DATA) return 0;
    }
    size_t n = 0; DWORD t0 = GetTickCount();
    while (n < cap - 1 && GetTickCount() - t0 < 300) {     /* the client writes everything at once and closes */
        DWORD r = 0;
        if (ReadFile(g_pipe, buf + n, (DWORD)(cap - 1 - n), &r, NULL)) { n += r; continue; }
        DWORD e = GetLastError();
        if (e == ERROR_NO_DATA) { Sleep(5); continue; }
        break;                                           /* ERROR_BROKEN_PIPE: the client is done */
    }
    DisconnectNamedPipe(g_pipe);
    buf[n] = 0;
    return (int)n;
}
void win_ipc_close(void) { if (g_pipe != INVALID_HANDLE_VALUE) { CloseHandle(g_pipe); g_pipe = INVALID_HANDLE_VALUE; } }
#endif
