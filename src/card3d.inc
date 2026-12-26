/* Rotating 3D sound card (Gravis Ultrasound GF1 / Ultrasound PnP with AMD InterWave, Terratec EWS64, AdLib Gold) in the header, rendered on the GPU (gfx.h):
 * the baked model (card3d_data.h, made from the real 3D models by tools/bake_card3d.py) lives in vertex/index buffers, is drawn with a small
 * shader (flat shading from screen space derivatives, the photo of the board as texture) and a depth buffer into an off-screen texture, which
 * the 2D renderer then shows like any picture. GPL-3.0-or-later */
#include <math.h>
#include "card3d_data.h"
#include "a500_data.h"      /* the Amiga 500 replaces the drawn Paula chip */
#if NG_MIDI
#include "module_data.h"    /* the MIDI sound module: the card of the MIDI files (no MIDI in the iOS / tvOS apps, so no data there) */
#include "module_mt_data.h" /* the black one: for files written for the MT-32 */
#include "module_sc88_data.h" /* the single-height one with the two part front (kind 9) */
#include "module_mu80_data.h" /* the Yamaha style tone generator (kind 10) */
#endif
#include "awe32_data.h"       /* the Sound Blaster AWE32: the card (kind 8) of FM in the formats that can also hold samples */
#define C3_N 10                /* index = chip kind - 1; in the builds without MIDI the two module slots stay empty */

typedef struct { const int16_t *v; const uint8_t *vc, *pal; const uint16_t *idx; int nv, nt; const int16_t *tv; const uint16_t *tuv, *tidx; int ntt, ntv; const uint16_t *tex; int tw, th; float aspect; const int16_t *bv; const uint16_t *buv, *bidx; int nbv, nbt; const uint8_t *bpal, *bpix; int bw, bh; float tilt, fit; } C3Model;   /* tilt and fit: 0 = the defaults of the sound cards (0.17 rad, 0.95) */
static const C3Model C3M[C3_N] = {
    { c3_GF1_v, c3_GF1_vc, c3_GF1_pal, c3_GF1_i, C3_GF1_NV, C3_GF1_NT, c3_GF1_tv, c3_GF1_tuv, c3_GF1_ti, C3_GF1_NTT, C3_GF1_NTV, c3_GF1_tex, C3_GF1_TW, C3_GF1_TH, C3_GF1_ASPECT, c3_GF1_bv, c3_GF1_buv, c3_GF1_bi, C3_GF1_NBV, C3_GF1_NBT, c3_GF1_bpal, c3_GF1_bpix, C3_GF1_BW, C3_GF1_BH },
    { c3_IW_v, c3_IW_vc, c3_IW_pal, c3_IW_i, C3_IW_NV, C3_IW_NT, c3_IW_tv, c3_IW_tuv, c3_IW_ti, C3_IW_NTT, C3_IW_NTV, c3_IW_tex, C3_IW_TW, C3_IW_TH, C3_IW_ASPECT, c3_IW_bv, c3_IW_buv, c3_IW_bi, C3_IW_NBV, C3_IW_NBT, c3_IW_bpal, c3_IW_bpix, C3_IW_BW, C3_IW_BH },
    { c3_EWS_v, c3_EWS_vc, c3_EWS_pal, c3_EWS_i, C3_EWS_NV, C3_EWS_NT, c3_EWS_tv, c3_EWS_tuv, c3_EWS_ti, C3_EWS_NTT, C3_EWS_NTV, c3_EWS_tex, C3_EWS_TW, C3_EWS_TH, C3_EWS_ASPECT, c3_EWS_bv, c3_EWS_buv, c3_EWS_bi, C3_EWS_NBV, C3_EWS_NBT, c3_EWS_bpal, c3_EWS_bpix, C3_EWS_BW, C3_EWS_BH },
    { c3_GOLD_v, c3_GOLD_vc, c3_GOLD_pal, c3_GOLD_i, C3_GOLD_NV, C3_GOLD_NT, c3_GOLD_tv, c3_GOLD_tuv, c3_GOLD_ti, C3_GOLD_NTT, C3_GOLD_NTV, c3_GOLD_tex, C3_GOLD_TW, C3_GOLD_TH, C3_GOLD_ASPECT, c3_GOLD_bv, c3_GOLD_buv, c3_GOLD_bi, C3_GOLD_NBV, C3_GOLD_NBT, c3_GOLD_bpal, c3_GOLD_bpix, C3_GOLD_BW, C3_GOLD_BH },
    /* Amiga 500: lies flat, so it is seen from above at 0.50 rad and turns about its vertical axis; the box aspect (1.75 after C3_BOX) holds the diagonal of the turning case, fit leaves room for the perspective */
    { c3_A500_v, c3_A500_vc, c3_A500_pal, c3_A500_i, C3_A500_NV, C3_A500_NT, c3_A500_tv, c3_A500_tuv, c3_A500_ti, C3_A500_NTT, C3_A500_NTV, c3_A500_tex, C3_A500_TW, C3_A500_TH, 2.19f, c3_A500_bv, c3_A500_buv, c3_A500_bi, C3_A500_NBV, C3_A500_NBT, c3_A500_bpal, c3_A500_bpix, C3_A500_BW, C3_A500_BH, 0.50f, 0.72f },
#if NG_MIDI
    /* the MIDI sound module: a rack module lying flat, seen from above like the Amiga */
    { c3_MODULE_v, c3_MODULE_vc, c3_MODULE_pal, c3_MODULE_i, C3_MODULE_NV, C3_MODULE_NT, c3_MODULE_tv, c3_MODULE_tuv, c3_MODULE_ti, C3_MODULE_NTT, C3_MODULE_NTV, c3_MODULE_tex, C3_MODULE_TW, C3_MODULE_TH, 2.2f, c3_MODULE_bv, c3_MODULE_buv, c3_MODULE_bi, C3_MODULE_NBV, C3_MODULE_NBT, c3_MODULE_bpal, c3_MODULE_bpix, C3_MODULE_BW, C3_MODULE_BH, 0.50f, 0.50f },
    /* the MT-32 style module: wider and flatter (305 x 45 x 247) */
    { c3_MODULEMT_v, c3_MODULEMT_vc, c3_MODULEMT_pal, c3_MODULEMT_i, C3_MODULEMT_NV, C3_MODULEMT_NT, c3_MODULEMT_tv, c3_MODULEMT_tuv, c3_MODULEMT_ti, C3_MODULEMT_NTT, C3_MODULEMT_NTV, c3_MODULEMT_tex, C3_MODULEMT_TW, C3_MODULEMT_TH, 2.6f, c3_MODULEMT_bv, c3_MODULEMT_buv, c3_MODULEMT_bi, C3_MODULEMT_NBV, C3_MODULEMT_NBT, c3_MODULEMT_bpal, c3_MODULEMT_bpix, C3_MODULEMT_BW, C3_MODULEMT_BH, 0.50f, 0.62f },
    /* the single-height module with the two part front (kind 9): seen from above like the other one */
    [8] = { c3_MODULESC88_v, c3_MODULESC88_vc, c3_MODULESC88_pal, c3_MODULESC88_i, C3_MODULESC88_NV, C3_MODULESC88_NT, c3_MODULESC88_tv, c3_MODULESC88_tuv, c3_MODULESC88_ti, C3_MODULESC88_NTT, C3_MODULESC88_NTV, c3_MODULESC88_tex, C3_MODULESC88_TW, C3_MODULESC88_TH, 2.0f, c3_MODULESC88_bv, c3_MODULESC88_buv, c3_MODULESC88_bi, C3_MODULESC88_NBV, C3_MODULESC88_NBT, c3_MODULESC88_bpal, c3_MODULESC88_bpix, C3_MODULESC88_BW, C3_MODULESC88_BH, 0.50f, 0.44f },
    /* the Yamaha style tone generator (kind 10): single height, seen from above like the others; rear picture in the lower half of the texture */
    [9] = { c3_MODULEMU80_v, c3_MODULEMU80_vc, c3_MODULEMU80_pal, c3_MODULEMU80_i, C3_MODULEMU80_NV, C3_MODULEMU80_NT, c3_MODULEMU80_tv, c3_MODULEMU80_tuv, c3_MODULEMU80_ti, C3_MODULEMU80_NTT, C3_MODULEMU80_NTV, c3_MODULEMU80_tex, C3_MODULEMU80_TW, C3_MODULEMU80_TH, 1.8f, c3_MODULEMU80_bv, c3_MODULEMU80_buv, c3_MODULEMU80_bi, C3_MODULEMU80_NBV, C3_MODULEMU80_NBT, c3_MODULEMU80_bpal, c3_MODULEMU80_bpix, C3_MODULEMU80_BW, C3_MODULEMU80_BH, 0.50f, 0.44f },
#endif
    [7] = { c3_AWE_v, c3_AWE_vc, c3_AWE_pal, c3_AWE_i, C3_AWE_NV, C3_AWE_NT, c3_AWE_tv, c3_AWE_tuv, c3_AWE_ti, C3_AWE_NTT, C3_AWE_NTV, c3_AWE_tex, C3_AWE_TW, C3_AWE_TH, C3_AWE_ASPECT, c3_AWE_bv, c3_AWE_buv, c3_AWE_bi, C3_AWE_NBV, C3_AWE_NBT, c3_AWE_bpal, c3_AWE_bpix, C3_AWE_BW, C3_AWE_BH },
};
#define MT_LCD_X0 0.1344f                                  /* the display of the MT-32 module in its front picture (fractions of the picture, see tools/make_module_panel_mt.py) */
#define MT_LCD_X1 0.4063f
#define MT_LCD_Y0 0.3771f
#define MT_LCD_Y1 0.6441f
#define C3_BOX 0.80f                                        /* box aspect = model aspect * this: head room for the edge-on view */
#define C3_OVER 1.4f                                       /* the header card is rendered into a picture this much larger than its box (the card keeps its size): it never meets the edge of the picture and may reach over the border of the header */
static float c3_box_aspect(int mi) { return C3M[mi].aspect * C3_BOX; }

static int c3_is_module(int mi) { return mi == 5 || mi == 6 || mi == 8 || mi == 9; }     /* the module slots: their front is a render target and their knob turns */
static float c3_info_stretch(int mi) { return c3_is_module(mi) ? 1.12f : 1.0f; }        /* the picture of the Info page is 12 percent higher than the box: room below the wide modules */
static float c3_swing_aspect(int mi) { return c3_box_aspect(mi) / c3_info_stretch(mi); }
typedef struct { float x, y, z, u, v; unsigned char r, g, b, a; } C3V;
typedef struct { gfx_mesh *mesh[3]; gfx_tex *tex, *btex, *color, *color2, *lcd; int ready, w, h, w2, h2; C3V *kv; int nkv, nmark, mark[8]; float kcx, kcy, korig[8][2], kbase, kang; } C3Gl;   /* the second target (…2) is the picture of the Specs window: the card swings there instead of turning */
static C3Gl c3gl[C3_N];
static float c3_ang;
static int c3_first = 1;

static float c3_yoff;                                   /* clip-space shift of the picture (the Info page moves the wide modules up: more room below) */
static void c3_matrices(float ang, float tilt, float fit, float aspect, float *mvp, float *mv) {
    const float D = 7.0f, zn = 2.5f, zf = 12.0f;
    float ca = cosf(ang), sa = sinf(ang), ct = cosf(tilt), st = sinf(tilt);
    /* model -> view (column major): rotate about the vertical axis, tilt about the horizontal axis, move away from the camera */
    float M[16] = { ca, st * sa, -ct * sa, 0,   0, ct, st, 0,   sa, -st * ca, ct * ca, 0,   0, 0, -D, 1 };
    for (int i = 0; i < 16; i++) mv[i] = M[i];
    float fx = fit * D, fy = -fit * D * aspect;           /* fy negative: the picture is upside down in the texture */
    float P[16] = { fx, 0, 0, 0,  0, fy, 0, 0,  0, c3_yoff, -(zf + zn) / (zf - zn), -1,  0, 0, -2 * zf * zn / (zf - zn), 0 };
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) { float s = 0; for (int k = 0; k < 4; k++) s += P[k * 4 + r] * M[c * 4 + k]; mvp[c * 4 + r] = s; }
}

static void c3_setup(int mi) {
    C3Gl *g = &c3gl[mi]; const C3Model *m = &C3M[mi];
    if (g->ready) return;
    const float Q = 1.0f / 20000.0f;
    typedef C3V V3;
    int counts[3] = { m->nv, m->ntv, m->nbv }, tcnt[3] = { m->nt, m->ntt, m->nbt };
    for (int p = 0; p < 3; p++) {
        int n = counts[p];
        V3 *vb3 = (V3 *)malloc(sizeof(V3) * (size_t)n);
        for (int i = 0; i < n; i++) {
            const int16_t *s = p == 2 ? m->bv : (p ? m->tv : m->v);
            V3 *o = &vb3[i];
            o->x = s[3 * i] * Q; o->y = s[3 * i + 1] * Q; o->z = s[3 * i + 2] * Q + (p == 1 ? 0.0002f : 0.0f);   /* the front texture sits a hair above the board (the back quad is baked a hair below) */
            { const uint16_t *uv = p == 2 ? m->buv : m->tuv; o->u = p ? uv[2 * i] / 65535.0f : 0; o->v = p ? uv[2 * i + 1] / 65535.0f : 0; if (p == 1 && c3_is_module(mi) && gfx_target_v_flipped()) o->v = 1.0f - o->v; }       /* the MT-32 module: its front is a render target (title in the display), which is stored the other way up */
            if (p) { o->r = o->g = o->b = 255; } else { const uint8_t *pl = m->pal + 3 * m->vc[i]; o->r = pl[0]; o->g = pl[1]; o->b = pl[2]; }
            o->a = 255;
        }
        g->mesh[p] = gfx_mesh_create(vb3, n, p == 2 ? m->bidx : (p ? m->tidx : m->idx), 3 * tcnt[p]);
        if (p == 0 && c3_is_module(mi)) {                                   /* the knob of the module: its pointer (colour 6 of the palette) turns with the volume, the rest of the mesh stays */
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f; g->nmark = 0;
            for (int i = 0; i < n; i++) {
                if (m->vc[i] == 5) { if (vb3[i].x < x0) x0 = vb3[i].x; if (vb3[i].x > x1) x1 = vb3[i].x; if (vb3[i].y < y0) y0 = vb3[i].y; if (vb3[i].y > y1) y1 = vb3[i].y; }
                else if (m->vc[i] == 6 && g->nmark < 8) { g->mark[g->nmark] = i; g->korig[g->nmark][0] = vb3[i].x; g->korig[g->nmark][1] = vb3[i].y; g->nmark++; }
            }
            if (g->nmark > 0 && x1 > x0) {
                g->kcx = (x0 + x1) / 2; g->kcy = (y0 + y1) / 2; float mx = 0, my = 0;
                for (int k = 0; k < g->nmark; k++) { mx += g->korig[k][0]; my += g->korig[k][1]; }
                g->kbase = atan2f(mx / g->nmark - g->kcx, my / g->nmark - g->kcy); g->kang = g->kbase;
                g->kv = vb3; g->nkv = n; vb3 = NULL;
            }
        }
        free(vb3);
    }
    g->tex = gfx_tex_create(m->tw, m->th, GFX_RGB565, m->tex, GFX_MIPS);                 /* the photo of the board */
    {                                                                /* the back of the board: 4 bit indexed picture, made from the model's parts by the bake tool */
        uint16_t *px = (uint16_t *)malloc(sizeof(uint16_t) * (size_t)m->bw * (size_t)m->bh);
        for (int i = 0; i < m->bw * m->bh; i++) {
            int idx = (i & 1) ? (m->bpix[i >> 1] & 15) : (m->bpix[i >> 1] >> 4);
            const uint8_t *pl = m->bpal + 3 * idx;
            px[i] = (uint16_t)(((pl[0] >> 3) << 11) | ((pl[1] >> 2) << 5) | (pl[2] >> 3));
        }
        g->btex = gfx_tex_create(m->bw, m->bh, GFX_RGB565, px, GFX_MIPS);
        free(px);
    }
    g->w = getenv("NGPLAYER_CARD_W") ? atoi(getenv("NGPLAYER_CARD_W")) : (g_mobile && !NG_TV ? 512 : 1024);        /* the start size; c3_fit() makes it larger when the card is shown large */ g->h = (int)(g->w / c3_box_aspect(mi) + 0.5f);       /* off-screen target: the thin ridges of the cases (vents, floppy slot) only look calm when the picture is made large and shrunk through the mip maps (512 / 320 flickered when turning on a big screen or in the Specs window) */
    g->color = gfx_tex_create(g->w, g->h, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET | GFX_DEPTH | GFX_MSAA);     /* target 0: the turning card of the header */
    g->w2 = g->w; g->h2 = (int)(g->w2 / c3_swing_aspect(mi) + 0.5f);                                                       /* the swinging card has its own size: it grows alone, the header card is never touched */
    g->color2 = gfx_tex_create(g->w2, g->h2, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET | GFX_DEPTH | GFX_MSAA);    /* target 1: the swinging card of the Specs window */
    g->ready = 1;
}
/* The off-screen picture has to be larger than the card looks on the screen (it is shrunk through the mip maps, which is the anti-aliasing): about twice the size it is shown at, between 1024 and 2048
 * (phones 512 .. 1024). It only grows. c3_px[0] / [1]: the width in pixels the turning / the swinging card was last drawn at (set by draw_chip_k). */
static float c3_px[2];
static void c3_fit(int mi, float px, int swing) {
    C3Gl *g = &c3gl[mi];
    int lo = (g_mobile && !NG_TV) ? 512 : 1024, hi = (g_mobile && !NG_TV) ? 1024 : 2048, want = lo;
    while (want < hi && (float)want < px * 2.0f) want *= 2;
    if (getenv("NGPLAYER_CARD_W")) return;                                  /* test hook: a fixed size */
    if (swing) {                                                            /* only the swinging card is made again; it is drawn at once (card3d_frame_swing), so no empty picture is ever shown */
        if (want <= g->w2) return;
        gfx_tex_free(g->color2);
        g->w2 = want; g->h2 = (int)(g->w2 / c3_swing_aspect(mi) + 0.5f);
        g->color2 = gfx_tex_create(g->w2, g->h2, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET | GFX_DEPTH | GFX_MSAA);
    } else {
        if (want <= g->w) return;
        gfx_tex_free(g->color);
        g->w = want; g->h = (int)(g->w / c3_box_aspect(mi) + 0.5f);
        g->color = gfx_tex_create(g->w, g->h, GFX_RGBA8, NULL, GFX_MIPS | GFX_TARGET | GFX_DEPTH | GFX_MSAA);
    }
}
/* the volume knob of the two modules: the pointer turns with the volume slider from 7:30 (silent) to 4:30 o'clock (full) */
static float c3_knob_want(void) { return (-135.0f + 270.0f * (g_vol < 0 ? 0 : g_vol > 1 ? 1 : g_vol)) * 0.017453293f; }
static int c3_knob_dirty(int mi) { return c3_is_module(mi) && c3gl[mi].kv && fabsf(c3gl[mi].kang - c3_knob_want()) > 0.004f; }
static void c3_knob(int mi) {
    C3Gl *g = &c3gl[mi]; if (!c3_knob_dirty(mi)) return;
    float a = c3_knob_want(), d = a - g->kbase, cs = cosf(d), sn = sinf(d);
    for (int k = 0; k < g->nmark; k++) {
        float x = g->korig[k][0] - g->kcx, y = g->korig[k][1] - g->kcy;
        g->kv[g->mark[k]].x = g->kcx + x * cs + y * sn; g->kv[g->mark[k]].y = g->kcy - x * sn + y * cs;
    }
    gfx_mesh_update_verts(g->mesh[0], g->kv, g->nkv); g->kang = a;
}
/* the cards of the MIDI modules are shown larger on the Info page (the picture there is far bigger than the model needs); per module, set by eye on a render */
static float c3_info_zoom(int mi) { return mi == 9 ? 1.6f : mi == 8 ? 1.76f : mi == 5 ? 1.19f : mi == 6 ? 1.25f : 1.0f; }
/* draws the card at the angle ang into the given target */
static void c3_render(int mi, float ang, gfx_tex *target, int fw, int fh) {
    C3Gl *g = &c3gl[mi]; const C3Model *m = &C3M[mi];
    c3_knob(mi);
    float mvp[16], mv[16];
    c3_yoff = (target == g->color2 && c3_is_module(mi)) ? (c3_info_stretch(mi) - 1.0f) / c3_info_stretch(mi) : 0.0f;
    c3_matrices(ang, m->tilt > 0 ? m->tilt : 0.17f, (m->fit > 0 ? m->fit : 0.95f) / (target == g->color ? C3_OVER : 1.0f) * (target == g->color2 ? c3_info_zoom(mi) : 1.0f), target == g->color2 ? (float)g->w2 / (float)g->h2 : (float)g->w / (float)g->h, mvp, mv);      /* (the single-height module on the Info page: larger, it is wide and flat) */
    gfx_card_render(target, mvp, mv, g->mesh[0], g->mesh[1], g->lcd ? g->lcd : g->tex, g->mesh[2], g->btex);       /* the MT-32 module: the front with the title in its display (module_lcd_update) */
}
/* once per frame, before the 2D pass: advance the turn and draw the card into its texture (only while a card is shown) */
static void card3d_frame(int mi, int fw, int fh) {
    c3_setup(mi); c3_fit(mi, c3_px[0], 0);
    static int last_mi = -1;
    const char *fix = getenv("NGPLAYER_TEST_CARDANG");
    if (fix) c3_ang = (float)atof(fix) * 0.017453293f;
    else if (!g_paused) c3_ang += (float)g_dt * 0.55f;
    else if (!c3_first && last_mi == mi && !c3_knob_dirty(mi)) return;          /* paused: keep the last picture (unless the knob moves) */
    c3_first = 0; last_mi = mi;
    c3_render(mi, c3_ang, c3gl[mi].color, fw, fh);
}
/* the card of the Specs window: it does not turn but swings to and fro and shows only its front */
static float c3_swing_t;
#define C3_SWING_AMP 0.50f          /* radians to each side (about 29 degrees) */
static void card3d_frame_swing(int mi, int fw, int fh) {
    c3_setup(mi); c3_fit(mi, c3_px[1], 1);
    const char *fix = getenv("NGPLAYER_TEST_SWING");                             /* test: a fixed phase in degrees of the swing */
    if (fix) c3_swing_t = (float)atof(fix) * 0.017453293f / 1.1f; else c3_swing_t += (float)g_dt;
    c3_render(mi, C3_SWING_AMP * sinf(c3_swing_t * 1.1f), c3gl[mi].color2, fw, fh);
}
static gfx_tex *c3_texture_swing(int mi) { return c3gl[mi].color2; }
static gfx_tex *c3_texture(int mi) { return c3gl[mi].color; }
