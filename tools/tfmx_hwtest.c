/* tfmx_hwtest: checks the hardware mixer interface of the TFMX engine (tfp_hw_*): a mixer built only from the voices the interface reports
 * (linear interpolation, positions advanced by the interface) is compared with tfp_render (Paula low-pass off).
 * usage: tfmx_hwtest song sample [subsong] [seconds] [box]. GPL-3.0-or-later */
#include "tfmx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static uint8_t *slurp(const char *fn, size_t *n){
    FILE *f = fopen(fn, "rb"); if (!f) { perror(fn); return NULL; }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) { fclose(f); return NULL; } fclose(f); return b;
}
static double at(const XHwVoice *v, long q){     /* sample value at integer position q, looped */
    long n = v->le - v->ls; if (q >= (long)v->le) q = v->ls + (q - v->ls) % n; if (q >= (long)v->len) q = v->len - 1; return v->smp->data[q];
}
static int box;      /* 1: average over two output intervals when the step is above 1, like the reference; 0: plain linear interpolation (what a card does) */
static double rd(const XHwVoice *v, double pos){
    const XSmp *m = v->smp;
    if (box && v->step > 1.0) { double win = 2.0 * v->step, e = pos + win, a = 0; for (long q = (long)pos; (double)q < e; q++) { double lo = q > pos ? q : pos, hi = q + 1 < e ? q + 1 : e; a += at(v, q) * (hi - lo); } return a / win / 128.0; } uint32_t i0 = (uint32_t)pos; double fr = pos - i0; uint32_t i1 = i0 + 1;
    if (i0 >= v->len) return 0;
    if (i1 >= v->le) i1 = v->ls + (i1 - v->le);
    if (i1 >= v->len) i1 = i0;
    return (m->data[i0] + (m->data[i1] - m->data[i0]) * fr) / 128.0;
}
int main(int argc, char **argv){
    if (argc < 3) { fprintf(stderr, "usage: %s song sample [subsong] [seconds]\n", argv[0]); return 2; }
    box = argc > 5;
    int sub = argc > 3 ? atoi(argv[3]) : 0, sec = argc > 4 ? atoi(argv[4]) : 30, rate = 44100, err;
    size_t nm, ns; uint8_t *m = slurp(argv[1], &nm), *s = slurp(argv[2], &ns); if (!m || !s) return 1;
    TfmxSong *song = tfmx_load(m, nm, s, ns, &err); if (!song) { fprintf(stderr, "load failed %d\n", err); return 1; }
    TfmxPlayer *p1 = tfp_new(song, sub, rate), *p2 = tfp_new(song, sub, rate);
    tfp_set_lowpass(p1, 0);
    size_t cap = (size_t)rate * sec;
    int16_t *ref = malloc(cap * 4); size_t tr = 0;
    while (tr < cap) { int k = tfp_render(p1, ref + tr * 2, 4096 < (int)(cap - tr) ? 4096 : (int)(cap - tr)); if (k <= 0) break; tr += k; }
    float *hw = calloc(cap * 2, sizeof(float)); size_t th = 0; long ticks = 0; double acc = 0;
    int nv = tfp_voices(p2);
    while (th < cap && tfp_hw_tick(p2)) {
        acc += rate / tfp_hw_tick_hz(p2); int tl = (int)acc; acc -= tl; if (th + tl > cap) tl = (int)(cap - th);
        XHwVoice v[8]; for (int i = 0; i < nv; i++) tfp_hw_get(p2, i, &v[i]);
        for (int i = 0; i < nv; i++) if (v[i].smp && v[i].active) {
            double pos = v[i].pos;
            for (int k = 0; k < tl; k++) {
                if (pos >= v[i].le) { uint32_t a, b; double over = pos - v[i].le; tfp_hw_loop(p2, i, &a, &b); v[i].ls = a; v[i].le = b; pos = a + over; }
                while (pos >= v[i].le) pos -= (v[i].le - v[i].ls);
                double x = rd(&v[i], pos); hw[(th + k) * 2] += (float)(x * v[i].gl * 32767.0); hw[(th + k) * 2 + 1] += (float)(x * v[i].gr * 32767.0); pos += v[i].step;
            }
        }
        tfp_hw_advance(p2, tl); th += tl; ticks++;
    }
    size_t mm = tr < th ? tr : th; double se = 0, sr = 0, sh = 0, cross = 0;
    for (size_t i = 0; i < mm * 2; i++) { double a = ref[i], c = hw[i] > 32767 ? 32767 : hw[i] < -32768 ? -32768 : hw[i]; se += (a - c) * (a - c); sr += a * a; sh += c * c; cross += a * c; }
    printf("%s: %ld ticks, %d voices, ref %.1f s, hw %.1f s, rms ref %.0f hw %.0f, error %.1f %%, correlation %.4f\n", argv[1], ticks, nv, (double)tr / rate, (double)th / rate, sqrt(sr / (mm * 2)), sqrt(sh / (mm * 2)), 100.0 * sqrt(se / (sr + 1e-9)), cross / sqrt(sr * sh + 1e-9));
    return 0;
}
