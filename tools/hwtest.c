/* hwtest: checks the hardware mixer interface of the MOD / S3M / XM engines (xplay_hw_*): a mixer built only from the voices the interface reports
 * (linear interpolation, voice positions advanced by the interface) is compared with xplay_render. usage: hwtest file [seconds]. GPL-3.0-or-later */
#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
extern void ngp_it_tables_init(void);
static XSong load(uint8_t *b, long n, int *r){
    XSong s; memset(&s, 0, sizeof s);
    *r = dsm_probe(b, n) ? xdsm_load(&s, b, n) : far_probe(b, n) ? xfar_load(&s, b, n) : psm_probe(b, n) ? xpsm_load(&s, b, n) : med_probe(b, n) ? xmed_load(&s, b, n) : mtm_probe(b, n) ? xmtm_load(&s, b, n) : s669_probe(b, n) ? xs669_load(&s, b, n) : ult_probe(b, n) ? xult_load(&s, b, n) : ptm_probe(b, n) ? xptm_load(&s, b, n) : stm_probe(b, n) ? xstm_load(&s, b, n) : (n > 0x30 && !memcmp(b + 0x2C, "SCRM", 4)) ? xs3m_load(&s, b, n) : (n > 80 && !memcmp(b, "Extended Module: ", 17)) ? xxm_load(&s, b, n) : xmod_load(&s, b, n);
    return s;
}
static double rd(const XHwVoice *v, double pos){
    const XSmp *m = v->smp; uint32_t i0 = (uint32_t)pos; double fr = pos - i0; uint32_t i1 = i0 + 1;
    if (i0 >= v->len) return 0;
    if (v->loop && i1 >= v->le) i1 = v->ls + (i1 - v->le);
    if (i1 >= v->len) i1 = i0;
    double a, b;
    if (m->is16) { const int16_t *d = (const int16_t *)m->data; a = d[i0] / 32768.0; b = d[i1] / 32768.0; } else { a = m->data[i0] / 128.0; b = m->data[i1] / 128.0; }
    return a + (b - a) * fr;
}
int main(int argc, char **argv){
    if (argc < 2) { fprintf(stderr, "usage: %s file [seconds]\n", argv[0]); return 2; }
    int sec = argc > 2 ? atoi(argv[2]) : 30, rate = 44100;
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) return 1; fclose(f);
    int r; XSong s1 = load(b, n, &r); if (r) { fprintf(stderr, "load failed %d\n", r); return 1; }
    XSong s2 = load(b, n, &r);
    ngp_it_tables_init();
    size_t cap = (size_t)rate * sec;
    XPlayer *p1 = xplay_new(&s1, rate), *p2 = xplay_new(&s2, rate);
    int16_t *ref = malloc(cap * 4); size_t tr = 0;
    while (tr < cap) { int k = xplay_render(p1, ref + tr * 2, 4096 < (int)(cap - tr) ? 4096 : (int)(cap - tr)); if (k <= 0) break; tr += k; }
    float *hw = calloc(cap * 2, sizeof(float)); size_t th = 0; long ticks = 0, drift = 0;
    int first = 1, t0 = xplay_hw_tempo(p2);
    while (th < cap && xplay_hw_tick(p2)) {
        int tl = (int)(rate * 2.5 / ((first && s2.pt_tuning == 2) ? t0 : xplay_hw_tempo(p2))); first = 0;   /* MOD: the first tick runs at the start tempo, like xplay_render */ if (tl < 1) tl = 1; if (th + tl > cap) tl = (int)(cap - th);
        XHwVoice v[64]; for (int i = 0; i < s2.nch && i < 64; i++) xplay_hw_get(p2, i, &v[i]);
        for (int i = 0; i < s2.nch && i < 64; i++) if (v[i].smp && v[i].active) {
            double pos = v[i].pos;
            for (int k = 0; k < tl; k++) {
                if (v[i].loop && v[i].le > v[i].ls) { while (pos >= v[i].le) pos -= (v[i].le - v[i].ls); }
                else if (pos >= v[i].len) break;
                double x = rd(&v[i], pos); hw[(th + k) * 2] += (float)(x * v[i].gl * 32767.0); hw[(th + k) * 2 + 1] += (float)(x * v[i].gr * 32767.0); pos += v[i].step;
            }
        }
        xplay_hw_advance(p2, tl); th += tl; ticks++;
    }
    size_t m = tr < th ? tr : th; double se = 0, sr = 0, sh = 0, cross = 0;
    for (size_t i = 0; i < m * 2; i++) { double a = ref[i], c = hw[i] > 32767 ? 32767 : hw[i] < -32768 ? -32768 : hw[i]; se += (a - c) * (a - c); sr += a * a; sh += c * c; cross += a * c; }
    (void)drift;
    printf("%s: %ld ticks, ref %.1f s, hw %.1f s, rms ref %.0f hw %.0f, error %.1f %%, correlation %.4f\n", argv[1], ticks, (double)tr / rate, (double)th / rate, sqrt(sr / (m * 2)), sqrt(sh / (m * 2)), 100.0 * sqrt(se / (sr + 1e-9)), cross / sqrt(sr * sh + 1e-9));
    return 0;
}
