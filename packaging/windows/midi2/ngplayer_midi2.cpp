// ngplayer_midi2.dll: a thin C interface to Windows MIDI Services (the Windows 11 MIDI 2.0 stack), loaded by ngPlayer at run time.
// ngPlayer itself is built with mingw-w64 and cannot use the C++/WinRT SDK; this DLL is built with MSVC (see .github/workflows/midi2-shim.yml).
// Messages go out as UMP with a time stamp on the MidiClock timeline, so the service sends them at that time (jitter is handled below the application).
// MIDI 1.0 bytes in, UMP (MIDI 1.0 channel voice, system, SysEx7) out. Everything returns 0 / NULL when the service is not there: ngPlayer then stays with WinMM.

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Midi2.h>
#include <winrt/Windows.Devices.Midi2.Enumeration.h>

using namespace winrt::Windows::Devices::Midi2;
using namespace winrt::Windows::Devices::Midi2::Enumeration;

extern "C" {

#define NGM2_API __declspec(dllexport)

typedef struct { char id[160]; char name[96]; } ngm2_port;

struct ngm2_conn { MidiSession session{ nullptr }; MidiEndpointConnection conn{ nullptr }; uint8_t group = 0; };

static bool g_ready = false;
static char g_err[256] = "";
NGM2_API int ngm2_error(char *out, int cap) { std::strncpy(out, g_err, (size_t)cap - 1); out[cap - 1] = 0; return (int)std::strlen(out); }

static void utf8(const winrt::hstring &h, char *out, size_t cap);
static bool ensure(void) {
    if (g_ready) return true;
    try {
        winrt::init_apartment();
    } catch (...) {}                                                                   // already initialised by the host: fine
    try {
        if (!MidiApi::EnsureServiceAvailable()) { std::strcpy(g_err, "EnsureServiceAvailable returned false"); return false; }
        g_ready = true;
    } catch (winrt::hresult_error const &e) {
        char t[200]; utf8(e.message(), t, sizeof t); std::snprintf(g_err, sizeof g_err, "0x%08X %s", (unsigned)e.code().value, t); return false;
    } catch (...) { std::strcpy(g_err, "exception"); return false; }
    return g_ready;
}

static void utf8(const winrt::hstring &h, char *out, size_t cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, h.c_str(), (int)h.size(), out, (int)cap - 1, nullptr, nullptr);
    out[n > 0 ? n : 0] = 0;
}

// 1 when Windows MIDI Services can be used on this machine
NGM2_API int ngm2_available(void) { return ensure() ? 1 : 0; }

// the endpoints MIDI can be sent to; returns how many were written
NGM2_API int ngm2_list(ngm2_port *out, int max) {
    if (!ensure()) return 0;
    int n = 0;
    try {
        auto eps = MidiEndpointDeviceInformation::FindAll(MidiEndpointDeviceInformationSortOrder::Name, MidiEndpointDeviceInformationFilters::AllStandardEndpoints);
        for (auto const &e : eps) {
            if (n >= max) break;
            utf8(e.EndpointDeviceId(), out[n].id, sizeof out[n].id);
            utf8(e.Name(), out[n].name, sizeof out[n].name);
            n++;
        }
    } catch (...) {}
    return n;
}

NGM2_API ngm2_conn *ngm2_open(const char *endpoint_id_utf8) {
    if (!ensure() || !endpoint_id_utf8) return nullptr;
    try {
        std::wstring w; int len = MultiByteToWideChar(CP_UTF8, 0, endpoint_id_utf8, -1, nullptr, 0);
        if (len <= 1) return nullptr;
        w.resize((size_t)len - 1); MultiByteToWideChar(CP_UTF8, 0, endpoint_id_utf8, -1, &w[0], len);
        auto c = new ngm2_conn();
        c->session = MidiSession::Create(L"ngPlayer");
        if (!c->session) { delete c; return nullptr; }
        c->conn = c->session.CreateEndpointConnection(winrt::hstring(w));
        if (!c->conn || !c->conn.Open()) { try { c->session.Close(); } catch (...) {} delete c; return nullptr; }
        return c;
    } catch (...) { return nullptr; }
}

NGM2_API void ngm2_close(ngm2_conn *c) {
    if (!c) return;
    try { if (c->session && c->conn) c->session.DisconnectEndpointConnection(c->conn.ConnectionId()); } catch (...) {}
    try { if (c->session) c->session.Close(); } catch (...) {}
    delete c;
}

static uint64_t stamp(double delay) {                                                  // delay in seconds from now (<= 0: at once)
    if (delay <= 0.0) return MidiClock::TimestampConstantSendImmediately();
    uint64_t now = MidiClock::Now();
    return MidiClock::OffsetTimestampByMilliseconds(now, (uint32_t)(delay * 1000.0 + 0.5));   // millisecond steps; finer ones are not needed for MIDI
}

// one MIDI 1.0 message (3 bytes at most) or a whole SysEx F0 .. F7; delay in seconds from now. Returns 1 when it was handed to the service.
NGM2_API int ngm2_send(ngm2_conn *c, const unsigned char *m, int len, double delay) {
    if (!c || !c->conn || !m || len <= 0) return 0;
    thread_local bool apt = false; if (!apt) { apt = true; try { winrt::init_apartment(); } catch (...) {} }      // the scheduler thread of the host: MTA like the rest
    try {
        uint64_t ts = stamp(delay); uint32_t g = (uint32_t)(c->group & 15) << 24;
        uint8_t st = m[0];
        if (st == 0xF0) {                                                              // SysEx7: 6 data bytes per UMP, start / continue / end
            const unsigned char *d = m + 1; int n = len - 1; if (n > 0 && d[n - 1] == 0xF7) n--;
            int pos = 0; bool first = true;
            do {
                int take = n - pos > 6 ? 6 : n - pos; bool last = pos + take >= n;
                uint32_t status = first ? (last ? 0 : 1) : (last ? 3 : 2);
                unsigned char b[6] = { 0, 0, 0, 0, 0, 0 }; if (take > 0) std::memcpy(b, d + pos, (size_t)take);
                uint32_t w0 = (0x3u << 28) | g | (status << 20) | ((uint32_t)take << 16) | ((uint32_t)b[0] << 8) | b[1];
                uint32_t w1 = ((uint32_t)b[2] << 24) | ((uint32_t)b[3] << 16) | ((uint32_t)b[4] << 8) | b[5];
                auto r = c->conn.SendSingleMessageWords(ts, w0, w1);
                if (MidiEndpointConnection::SendMessageFailed(r)) return 0;
                pos += take; first = false;
            } while (pos < n);
            return 1;
        }
        uint32_t d1 = len > 1 ? m[1] : 0, d2 = len > 2 ? m[2] : 0;
        uint32_t type = st >= 0xF0 ? 0x1u : 0x2u;                                      // system common / real time: type 1, channel voice (MIDI 1.0): type 2
        uint32_t w0 = (type << 28) | g | ((uint32_t)st << 16) | (d1 << 8) | d2;
        return MidiEndpointConnection::SendMessageSucceeded(c->conn.SendSingleMessageWords(ts, w0)) ? 1 : 0;
    } catch (...) { return 0; }
}

}
