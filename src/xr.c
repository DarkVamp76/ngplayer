/* VR mode for the Steam Frame (Linux ARM64, OpenGL ES): "ngplayer --vr".
 * The player draws as always into its window; before the swap the picture of the window is copied into the swapchain of an
 * OpenXR session and shown as a flat panel in front of the user. OpenXR runs through SteamVR's loader (dlopen) on the EGL
 * context of the player (XR_MNDX_egl_enable). Built only with -DNG_XR (make aarch64). Any failure leaves the normal 2D player. */
#ifdef NG_XR
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_USE_PLATFORM_EGL
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "xr.h"
#include "gfx.h"

#define LOADER "/opt/steamvr/bin/linuxarm64/libopenxr_loader.so"

static PFN_xrGetInstanceProcAddr xrGIPA;
static XrInstance inst;
static XrSession ses;
static XrSpace space;
static XrSwapchain swap;
static XrSwapchainImageOpenGLESKHR *img;
static int sw, sh, running, active, state;
static double t_try;
static float panel_w = 2.4f, panel_h = 1.35f, panel_z = -1.8f, panel_y = 0.0f;
static unsigned frames;
static double t_fps;

/* panel pose in the LOCAL space: position, yaw (upright always); size = panel_w x panel_h metres */
static float pan_x = 0, pan_yaw = 0;
static XrActionSet aset; static XrAction a_trig, a_grip, a_stick, a_click, a_aim, a_alt; static XrSpace aim_sp[2]; static XrPath hand_p[2];
static int act_ok, ptr_hand = 1, ptr_on, ptr_x, ptr_y, ptr_down, grab_h = -1;
static float grab_off[3], grab_rel, scroll_acc; static int trig_prev[2], click_prev[2];
static double t_prev; static int ww_cache, wh_cache;
/* ---- the 3D overlay: a projection layer (own stereo rendering, transparent around the objects) above the panel ---- */
#define DPX 768
#define LW 256
#define LH 144
static XrSwapchain dsw[2], lsw; static XrSwapchainImageOpenGLESKHR *dsi[2], *lsi; static int ofb_ok; static GLuint ofbo, odepth;
static PFN_xrLocateViews xrLocateViewsF;
static float d_k, d_u, d_v, d_home, d_t, d_hop, d_M[3][3], d_acc[3] = { 0.3f, 0.6f, 1 }; static float d_mesh[60 * 9]; static int d_mesh_ok;
/* the channel bars: boxes growing out of the panel (list filled by main.c each frame) */
#define BPX 1024
#define MAXBAR 96
typedef struct { float x, y, w, h, lvl, rgb[3], pk; } xbar_t;
static xbar_t bars[MAXBAR]; static int nbars; static float sc_vw = 920, sc_vh = 520;
static XrSwapchain bsw[2]; static XrSwapchainImageOpenGLESKHR *bsi[2]; static GLuint b_prog, b_vao, b_vbo, b_depth; static GLint bu_vp, bu_org, bu_rs, bu_rn, bu_L, bu_eye, bu_col;
/* the orb: the player's geodesic mesh (faces, edges, nodes), moved by the 64 band levels, as a real 3D object in front of the panel */
#define OPX 1280
static int orb_on, orb_mesh_ok; static float orb_cx, orb_cy, orb_R, orb_spin, orb_t, orb_beat, orb_bs[64], orb_col[9]; static int orb_n[3];
static GLuint orb_vao[3], orb_vbo[3], orb_prog; static XrSwapchain osw[2]; static XrSwapchainImageOpenGLESKHR *osi[2];
static GLint ouo_vp, ouo_oc, ouo_ax, ouo_ay, ouo_az, ouo_eye, ouo_anim, ouo_R, ouo_bs, ouo_c0, ouo_c1, ouo_c2, ouo_mode, ouo_mpu, ouo_pxm;
void xr_orb(float cx, float cy, float R, float spin, float t, float beat, const float *bs, const float *col) {
    orb_on = 1; orb_cx = cx; orb_cy = cy; orb_R = R; orb_spin = spin; orb_t = t; orb_beat = beat; memcpy(orb_bs, bs, sizeof orb_bs); memcpy(orb_col, col, sizeof orb_col);
}
/* the sound cards (header: slot 0, Info page: slot 1): the player's own meshes, drawn per eye like the other objects */
#define CPX 1280
typedef struct { int on; void *board, *front, *ftex, *back, *btex; float cx, cy, qw, ang, tilt, fit; } xcard_t;
static xcard_t cards[2];
static XrSwapchain csw[2][2]; static XrSwapchainImageOpenGLESKHR *csi[2][2]; static GLuint c_msfbo, c_resfbo, c_msc, c_msd, c_resc;
void xr_card(int slot, void *board, void *front, void *ftex, void *back, void *btex, float cx, float cy, float qw, float ang, float tilt, float fit) {
    xcard_t *c = &cards[slot & 1]; c->on = 1; c->board = board; c->front = front; c->ftex = ftex; c->back = back; c->btex = btex; c->cx = cx; c->cy = cy; c->qw = qw; c->ang = ang; c->tilt = tilt; c->fit = fit;
}
/* the voxel field: cubes standing on a floor that runs from the lower edge of the view out into the room */
#define VPX 1536
static int vox_on; static float vox_x, vox_y, vox_w, vox_h, vox_lv[64], vox_col[15];
static XrSwapchain vsw[2]; static XrSwapchainImageOpenGLESKHR *vsi[2]; static GLuint v_prog, v_vao, v_vbo, v_depth; static GLint vu_vp, vu_org, vu_ax, vu_ay, vu_az, vu_lv, vu_L, vu_eye, vu_c0, vu_c1, vu_c2, vu_fog, vu_bg, vu_ns;
void xr_scene_begin(float vw, float vh) { nbars = 0; vox_on = 0; orb_on = 0; cards[0].on = cards[1].on = 0; sc_vw = vw; sc_vh = vh; }
void xr_voxel(float x, float y, float w, float h, const float lv[64], const float cols[15]) { vox_on = 1; vox_x = x; vox_y = y; vox_w = w; vox_h = h; memcpy(vox_lv, lv, sizeof vox_lv); memcpy(vox_col, cols, sizeof vox_col); }
void xr_bar(float x, float y, float w, float h, float lvl, const float rgb[3], float pk) {
    if (nbars >= MAXBAR) return; xbar_t *b = &bars[nbars++]; b->x = x; b->y = y; b->w = w; b->h = h; b->lvl = lvl; memcpy(b->rgb, rgb, sizeof b->rgb); b->pk = pk;
}
static GLuint o_prog, o_vao, o_vbo, l_prog, l_vao, l_vbo; static GLint ou_vp, ou_r, ou_pos, ou_rad, ou_eye, ou_L, ou_acc, ou_edge, lu_acc, lu_lp, lu_gain, lu_half;
void xr_dice(float k, float u, float v, float home_r, float t, float hop, const float M[3][3], const float acc[3]) {
    d_k = k; d_u = u; d_v = v; d_home = home_r; d_t = t; d_hop = hop; memcpy(d_M, M, sizeof d_M); memcpy(d_acc, acc, sizeof d_acc);
}
void xr_dice_mesh(const float v[12][3], const int tri[20][3]) {     /* flat shaded icosahedron: position, normal, barycentric corner per vertex */
    for (int f = 0; f < 20; f++) {
        const float *A = v[tri[f][0]], *B = v[tri[f][1]], *C = v[tri[f][2]];
        float e1[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] }, e2[3] = { C[0] - A[0], C[1] - A[1], C[2] - A[2] };
        float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        float c[3] = { A[0] + B[0] + C[0], A[1] + B[1] + C[1], A[2] + B[2] + C[2] };
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] < 0) for (int i = 0; i < 3; i++) n[i] = -n[i];     /* outward */
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); for (int i = 0; i < 3; i++) n[i] /= l;
        const float *P[3] = { A, B, C };
        for (int k = 0; k < 3; k++) { float *o = d_mesh + (f * 3 + k) * 9; for (int i = 0; i < 3; i++) { o[i] = P[k][i]; o[3 + i] = n[i]; o[6 + i] = (i == k); } }
    }
    d_mesh_ok = 1;
}

static PFN_xrStringToPath xrStringToPathF; static PFN_xrCreateActionSet xrCreateActionSetF; static PFN_xrCreateAction xrCreateActionF;
static PFN_xrSuggestInteractionProfileBindings xrSuggestF; static PFN_xrAttachSessionActionSets xrAttachSessionActionSetsF; static PFN_xrCreateActionSpace xrCreateActionSpaceF;
static PFN_xrSyncActions xrSyncActionsF; static PFN_xrGetActionStateFloat xrGetActionStateFloatF; static PFN_xrGetActionStateVector2f xrGetActionStateVector2fF;
static PFN_xrGetActionStateBoolean xrGetActionStateBooleanF; static PFN_xrLocateSpace xrLocateSpaceF;

static PFN_xrPollEvent xrPollEventF;
static PFN_xrBeginSession xrBeginSessionF;
static int hz_ext;
static void set_refresh(XrSession ses, XrInstance inst, PFN_xrGetInstanceProcAddr gipa) {      /* the highest rate up to NGPLAYER_VR_HZ (default 90) */
    if (!hz_ext) return;
    PFN_xrEnumerateDisplayRefreshRatesFB en = 0; PFN_xrRequestDisplayRefreshRateFB rq = 0;
    gipa(inst, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction *)&en); gipa(inst, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction *)&rq);
    if (!en || !rq) return;
    uint32_t n = 0; float r[16]; if (XR_FAILED(en(ses, 0, &n, 0)) || n == 0 || n > 16 || XR_FAILED(en(ses, n, &n, r))) return;
    const char *e = getenv("NGPLAYER_VR_HZ"); float want = e ? (float)atof(e) : 90.0f, best = 0;
    for (uint32_t i = 0; i < n; i++) { fprintf(stderr, "xr: display rate %.0f Hz available\n", r[i]); if (r[i] <= want + 0.5f && r[i] > best) best = r[i]; }
    if (best > 0) fprintf(stderr, "xr: request %.0f Hz -> %d\n", best, (int)rq(ses, best));
}
static PFN_xrEndSession xrEndSessionF;
static PFN_xrWaitFrame xrWaitFrameF;
static PFN_xrBeginFrame xrBeginFrameF;
static PFN_xrEndFrame xrEndFrameF;
static PFN_xrAcquireSwapchainImage xrAcquireF;
static PFN_xrWaitSwapchainImage xrWaitF;
static PFN_xrReleaseSwapchainImage xrReleaseF;

#define XL(name) do { if (XR_FAILED(xrGIPA(inst, #name, (PFN_xrVoidFunction *)&name##F))) { fprintf(stderr, "xr: %s missing\n", #name); return -1; } } while (0)
#define XC(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) { fprintf(stderr, "xr: %s failed (%d)\n", #call, (int)r_); return -1; } } while (0)

static int xro_init(XrSystemId sys, int64_t fmt, XrSwapchainCreateInfo sc);
int xr_active(void) { return active; }

int xr_init(int w, int h) {
    void *lib = dlopen(LOADER, RTLD_NOW);
    if (!lib) { fprintf(stderr, "xr: cannot load %s: %s\n", LOADER, dlerror()); return -1; }
    xrGIPA = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
    if (!xrGIPA) return -1;
    if (!getenv("XR_RUNTIME_JSON")) setenv("XR_RUNTIME_JSON", "/opt/steamvr/steamxr_linuxarm64.json", 0);

    EGLDisplay dpy = eglGetCurrentDisplay();
    EGLContext ctx = eglGetCurrentContext();
    if (dpy == EGL_NO_DISPLAY || ctx == EGL_NO_CONTEXT) { fprintf(stderr, "xr: no current EGL context\n"); return -1; }
    EGLint cid = 0; eglQueryContext(dpy, ctx, EGL_CONFIG_ID, &cid);
    EGLint ca[] = { EGL_CONFIG_ID, cid, EGL_NONE }; EGLConfig cfg; EGLint ncfg = 0;
    if (!eglChooseConfig(dpy, ca, &cfg, 1, &ncfg) || ncfg < 1) { fprintf(stderr, "xr: EGL config %d not found\n", cid); return -1; }

    PFN_xrCreateInstance xrCreateInstanceF = 0; xrGIPA(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&xrCreateInstanceF);
    const char *exts[] = { XR_MNDX_EGL_ENABLE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME };
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "ngPlayer"); ici.applicationInfo.applicationVersion = 1;
    strcpy(ici.applicationInfo.engineName, "ngplayer"); ici.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ici.enabledExtensionCount = 3; ici.enabledExtensionNames = exts;
    if (XR_SUCCEEDED(xrCreateInstanceF(&ici, &inst))) hz_ext = 1;
    else { ici.enabledExtensionCount = 2; XC(xrCreateInstanceF(&ici, &inst)); }      /* (no refresh rate extension: the runtime's own rate) */

    PFN_xrGetSystem xrGetSystemF; PFN_xrGetOpenGLESGraphicsRequirementsKHR reqF; PFN_xrCreateSession xrCreateSessionF;
    PFN_xrCreateReferenceSpace xrCreateReferenceSpaceF; PFN_xrEnumerateSwapchainFormats xrEnumFormatsF;
    PFN_xrCreateSwapchain xrCreateSwapchainF; PFN_xrEnumerateSwapchainImages xrEnumImagesF;
    XL(xrGetSystem); XL(xrCreateSession); XL(xrCreateReferenceSpace); XL(xrCreateSwapchain);
    if (XR_FAILED(xrGIPA(inst, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&reqF))) return -1;
    if (XR_FAILED(xrGIPA(inst, "xrEnumerateSwapchainFormats", (PFN_xrVoidFunction *)&xrEnumFormatsF))) return -1;
    if (XR_FAILED(xrGIPA(inst, "xrEnumerateSwapchainImages", (PFN_xrVoidFunction *)&xrEnumImagesF))) return -1;
    XL(xrPollEvent); XL(xrBeginSession); XL(xrEndSession); XL(xrWaitFrame); XL(xrBeginFrame); XL(xrEndFrame);
    if (XR_FAILED(xrGIPA(inst, "xrAcquireSwapchainImage", (PFN_xrVoidFunction *)&xrAcquireF))) return -1;
    if (XR_FAILED(xrGIPA(inst, "xrWaitSwapchainImage", (PFN_xrVoidFunction *)&xrWaitF))) return -1;
    if (XR_FAILED(xrGIPA(inst, "xrReleaseSwapchainImage", (PFN_xrVoidFunction *)&xrReleaseF))) return -1;

    XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO }; sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys; XC(xrGetSystemF(inst, &sgi, &sys));
    XrGraphicsRequirementsOpenGLESKHR req = { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR }; XC(reqF(inst, sys, &req));
    XrGraphicsBindingEGLMNDX gb = { XR_TYPE_GRAPHICS_BINDING_EGL_MNDX };
    gb.getProcAddress = eglGetProcAddress; gb.display = dpy; gb.config = cfg; gb.context = ctx;
    XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO }; sci.next = &gb; sci.systemId = sys;
    XC(xrCreateSessionF(inst, &sci, &ses));
    XrReferenceSpaceCreateInfo rsi = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rsi.poseInReferenceSpace.orientation.w = 1;
    XC(xrCreateReferenceSpaceF(ses, &rsi, &space));

    uint32_t nf = 0; xrEnumFormatsF(ses, 0, &nf, NULL);
    int64_t fm[32]; if (nf > 32) nf = 32; xrEnumFormatsF(ses, nf, &nf, fm);
    int64_t fmt = 0; for (uint32_t i = 0; i < nf; i++) if (fm[i] == GL_SRGB8_ALPHA8) fmt = fm[i];
    if (!fmt) { fprintf(stderr, "xr: no sRGB swapchain format\n"); return -1; }
    sw = w; sh = h;
    XrSwapchainCreateInfo sc = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sc.format = fmt; sc.sampleCount = 1; sc.width = w; sc.height = h; sc.faceCount = 1; sc.arraySize = 1; sc.mipCount = 1;
    XC(xrCreateSwapchainF(ses, &sc, &swap));
    uint32_t n = 0; xrEnumImagesF(swap, 0, &n, NULL);
    img = (XrSwapchainImageOpenGLESKHR *)calloc(n, sizeof *img);
    for (uint32_t i = 0; i < n; i++) img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    XC(xrEnumImagesF(swap, n, &n, (XrSwapchainImageBaseHeader *)img));

    /* controllers: aim pose, trigger, grip, thumbstick (+ click) for both hands */
    XL(xrStringToPath); XL(xrCreateActionSet); XL(xrCreateAction); XL(xrAttachSessionActionSets); XL(xrCreateActionSpace);
    XL(xrSyncActions); XL(xrGetActionStateFloat); XL(xrGetActionStateVector2f); XL(xrGetActionStateBoolean); XL(xrLocateSpace);
    if (XR_FAILED(xrGIPA(inst, "xrSuggestInteractionProfileBindings", (PFN_xrVoidFunction *)&xrSuggestF))) return -1;
    xrStringToPathF(inst, "/user/hand/left", &hand_p[0]); xrStringToPathF(inst, "/user/hand/right", &hand_p[1]);
    XrActionSetCreateInfo asi = { XR_TYPE_ACTION_SET_CREATE_INFO }; strcpy(asi.actionSetName, "ngplayer"); strcpy(asi.localizedActionSetName, "ngPlayer");
    XC(xrCreateActionSetF(inst, &asi, &aset));
    struct { XrAction *a; const char *n; XrActionType t; } defs[] = {
        { &a_trig, "trigger", XR_ACTION_TYPE_FLOAT_INPUT }, { &a_grip, "grip", XR_ACTION_TYPE_FLOAT_INPUT },
        { &a_stick, "stick", XR_ACTION_TYPE_VECTOR2F_INPUT }, { &a_click, "stickclick", XR_ACTION_TYPE_BOOLEAN_INPUT },
        { &a_aim, "aim", XR_ACTION_TYPE_POSE_INPUT }, { &a_alt, "alt", XR_ACTION_TYPE_BOOLEAN_INPUT } };
    for (int i = 0; i < 6; i++) {
        XrActionCreateInfo ai = { XR_TYPE_ACTION_CREATE_INFO }; ai.actionType = defs[i].t; strcpy(ai.actionName, defs[i].n); strcpy(ai.localizedActionName, defs[i].n);
        ai.countSubactionPaths = 2; ai.subactionPaths = hand_p; XC(xrCreateActionF(aset, &ai, defs[i].a));
    }
    {
        static const char *profiles[] = { "/interaction_profiles/oculus/touch_controller", "/interaction_profiles/valve/frame_controller", "/interaction_profiles/khr/simple_controller" };
        static const char *sides[] = { "/user/hand/left", "/user/hand/right" };
        for (int pi = 0; pi < 3; pi++) {
            XrActionSuggestedBinding b[20]; int nb = 0; char path[20][96];
            for (int hd = 0; hd < 2; hd++) {
                const char *sd = sides[hd]; XrAction acts[6]; const char *ins[6]; int na = 0;
                if (pi < 2) {
                    acts[na] = a_trig; ins[na++] = "/input/trigger/value"; acts[na] = a_grip; ins[na++] = "/input/squeeze/value";
                    acts[na] = a_stick; ins[na++] = "/input/thumbstick"; acts[na] = a_click; ins[na++] = "/input/thumbstick/click";
                } else { acts[na] = a_trig; ins[na++] = "/input/select/click"; acts[na] = a_grip; ins[na++] = "/input/menu/click"; }
                acts[na] = a_aim; ins[na++] = "/input/aim/pose";
                if (pi < 2) {                                                    /* the face buttons also give the right click (menu): A / B right hand, X / Y left hand */
                    const char *fb[2] = { hd ? "/input/a/click" : "/input/x/click", hd ? "/input/b/click" : "/input/y/click" };
                    for (int k = 0; k < 2; k++) { snprintf(path[nb], sizeof path[nb], "%s%s", sd, fb[k]); b[nb].action = a_alt; xrStringToPathF(inst, path[nb], &b[nb].binding); nb++; }
                }
                for (int k = 0; k < na; k++) { snprintf(path[nb], sizeof path[nb], "%s%s", sd, ins[k]); b[nb].action = acts[k]; xrStringToPathF(inst, path[nb], &b[nb].binding); nb++; }
            }
            XrPath prof; xrStringToPathF(inst, profiles[pi], &prof);
            XrInteractionProfileSuggestedBinding sb = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING }; sb.interactionProfile = prof; sb.countSuggestedBindings = nb; sb.suggestedBindings = b;
            XrResult r = xrSuggestF(inst, &sb); fprintf(stderr, "xr: bindings %s: %d\n", profiles[pi], (int)r);
        }
    }
    for (int hd = 0; hd < 2; hd++) {
        XrActionSpaceCreateInfo si = { XR_TYPE_ACTION_SPACE_CREATE_INFO }; si.action = a_aim; si.subactionPath = hand_p[hd]; si.poseInActionSpace.orientation.w = 1;
        XC(xrCreateActionSpaceF(ses, &si, &aim_sp[hd]));
    }
    XrSessionActionSetsAttachInfo ati = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO }; ati.countActionSets = 1; ati.actionSets = &aset;
    if (XR_SUCCEEDED(xrAttachSessionActionSetsF(ses, &ati))) act_ok = 1; else fprintf(stderr, "xr: attach action sets failed\n");

    if (xro_init(sys, fmt, sc) != 0) fprintf(stderr, "xr: 3D overlay not available\n");
    panel_h = panel_w * (float)h / (float)w;
    active = 1; t_fps = SDL_GetPerformanceCounter();
    fprintf(stderr, "xr: VR mode on, panel %dx%d, %u swapchain images\n", w, h, n);
    return 0;
}


static void qrot(const XrQuaternionf *q, float vx, float vy, float vz, float *o) {      /* rotate a vector by a quaternion */
    float tx = 2 * (q->y * vz - q->z * vy), ty = 2 * (q->z * vx - q->x * vz), tz = 2 * (q->x * vy - q->y * vx);
    o[0] = vx + q->w * tx + (q->y * tz - q->z * ty); o[1] = vy + q->w * ty + (q->z * tx - q->x * tz); o[2] = vz + q->w * tz + (q->x * ty - q->y * tx);
}

static void push_button(int down) {
    SDL_Event e; SDL_zero(e); e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP; e.button.button = SDL_BUTTON_LEFT;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED; e.button.clicks = 1; e.button.x = ptr_x; e.button.y = ptr_y; SDL_PushEvent(&e);
}
static void push_rbutton(int down) {
    SDL_Event e; SDL_zero(e); e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP; e.button.button = SDL_BUTTON_RIGHT;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED; e.button.clicks = 1; e.button.x = ptr_x; e.button.y = ptr_y; SDL_PushEvent(&e);
}

/* controllers: pointer ray on the panel, trigger = click, stick click / face buttons = right click, RIGHT stick Y = scroll, grip held = grab and move the panel, and then stick X = size */
static void controllers(XrTime when, double dt) {
    if (!act_ok) return;
    XrActiveActionSet as = { aset, XR_NULL_PATH }; XrActionsSyncInfo si = { XR_TYPE_ACTIONS_SYNC_INFO }; si.countActiveActionSets = 1; si.activeActionSets = &as;
    if (XR_FAILED(xrSyncActionsF(ses, &si))) return;
    float pos[2][3], dir[2][3], yaw[2]; int ok[2], trig[2], clk[2]; float grip[2], stx[2], sty[2];
    for (int h = 0; h < 2; h++) {
        XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO }; gi.subactionPath = hand_p[h];
        XrActionStateFloat f = { XR_TYPE_ACTION_STATE_FLOAT }; XrActionStateVector2f v = { XR_TYPE_ACTION_STATE_VECTOR2F }; XrActionStateBoolean b = { XR_TYPE_ACTION_STATE_BOOLEAN };
        gi.action = a_trig; xrGetActionStateFloatF(ses, &gi, &f); trig[h] = f.isActive && f.currentState > 0.6f;
        gi.action = a_grip; xrGetActionStateFloatF(ses, &gi, &f); grip[h] = f.isActive ? f.currentState : 0;
        gi.action = a_stick; xrGetActionStateVector2fF(ses, &gi, &v); stx[h] = v.isActive ? v.currentState.x : 0; sty[h] = v.isActive ? v.currentState.y : 0;
        gi.action = a_click; xrGetActionStateBooleanF(ses, &gi, &b); clk[h] = b.isActive && b.currentState;
        gi.action = a_alt; xrGetActionStateBooleanF(ses, &gi, &b); if (b.isActive && b.currentState) clk[h] = 1;
        XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
        ok[h] = XR_SUCCEEDED(xrLocateSpaceF(aim_sp[h], space, when, &loc)) && (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
        if (ok[h]) {
            pos[h][0] = loc.pose.position.x; pos[h][1] = loc.pose.position.y; pos[h][2] = loc.pose.position.z;
            qrot(&loc.pose.orientation, 0, 0, -1, dir[h]); yaw[h] = atan2f(-dir[h][0], -dir[h][2]);
        }
        if (trig[h] && !trig_prev[h]) ptr_hand = h;
    }
    if (!ok[ptr_hand] && ok[1 - ptr_hand]) ptr_hand = 1 - ptr_hand;
    int h = ptr_hand;

    /* grab: the panel keeps its place relative to the controller while the grip is held (yaw only, the panel stays upright) */
    int gh = grip[h] > 0.6f ? h : (grip[1 - h] > 0.6f ? 1 - h : -1);
    if (gh >= 0 && !ok[gh]) gh = -1;
    if (gh >= 0 && grab_h < 0) {
        float c = cosf(-yaw[gh]), sn = sinf(-yaw[gh]), dx = pan_x - pos[gh][0], dy = panel_y - pos[gh][1], dz = panel_z - pos[gh][2];
        grab_off[0] = dx * c + dz * sn; grab_off[1] = dy; grab_off[2] = -dx * sn + dz * c; grab_rel = pan_yaw - yaw[gh];
    }
    grab_h = gh;
    if (gh >= 0) {
        float c = cosf(yaw[gh]), sn = sinf(yaw[gh]);
        pan_x = pos[gh][0] + grab_off[0] * c + grab_off[2] * sn; panel_y = pos[gh][1] + grab_off[1]; panel_z = pos[gh][2] - grab_off[0] * sn + grab_off[2] * c;
        pan_yaw = yaw[gh] + grab_rel;
    }
    /* size: only while the grip is held (the same button that moves the panel): stick X of either hand (right = bigger) */
    float szx = fabsf(stx[0]) > fabsf(stx[1]) ? stx[0] : stx[1];
    if (gh >= 0 && fabsf(szx) > 0.2f) { panel_w *= expf(szx * (float)dt * 0.9f); if (panel_w < 0.6f) panel_w = 0.6f; if (panel_w > 9.0f) panel_w = 9.0f; panel_h = panel_w * (float)sh / (float)sw; }

    /* ray against the panel plane */
    ptr_on = 0;
    if (ok[h]) {
        float ca = cosf(pan_yaw), sa = sinf(pan_yaw), n[3] = { sa, 0, ca }, rt[3] = { ca, 0, -sa };
        float den = dir[h][0] * n[0] + dir[h][2] * n[2];
        if (fabsf(den) > 1e-4f) {
            float t = ((pan_x - pos[h][0]) * n[0] + (panel_z - pos[h][2]) * n[2]) / den;
            if (t > 0) {
                float px = pos[h][0] + t * dir[h][0] - pan_x, py = pos[h][1] + t * dir[h][1] - panel_y, pz = pos[h][2] + t * dir[h][2] - panel_z;
                float u = (px * rt[0] + pz * rt[2]) / panel_w + 0.5f, v = 0.5f - py / panel_h;
                if (u >= 0 && u < 1 && v >= 0 && v < 1 && ww_cache > 0) { ptr_on = 1; ptr_x = (int)(u * ww_cache); ptr_y = (int)(v * wh_cache); }
            }
        }
    }
    int down = trig[h] && ptr_on && gh < 0;
    if (down != ptr_down) { if (ptr_on || !down) push_button(down); ptr_down = down; }
    if (ptr_on && gh < 0) {
        int rc = clk[h]; if (rc != click_prev[h]) { push_rbutton(rc); fprintf(stderr, "xr: right click %s\n", rc ? "down" : "up"); }
        if (fabsf(sty[1]) > 0.25f) { scroll_acc += sty[1] * (float)dt * 14.0f; int tk = (int)scroll_acc; if (tk) {
            scroll_acc -= tk; SDL_Event e; SDL_zero(e); e.type = SDL_MOUSEWHEEL; e.wheel.y = tk; e.wheel.preciseY = (float)tk; SDL_PushEvent(&e); } }
    }
    for (int i = 0; i < 2; i++) { trig_prev[i] = trig[i]; click_prev[i] = clk[i]; }
}

/* main.c asks for the pointer (window coordinates) instead of the mouse; 0 = no controller on the panel */
int xr_pointer(int ww, int wh, int *x, int *y, int *down) {
    ww_cache = ww; wh_cache = wh;
    if (!active || !ptr_on) return 0;
    *x = ptr_x; *y = ptr_y; *down = ptr_down; return 1;
}

/* a small cursor ring into the picture (back buffer) at the pointer */
static void draw_cursor(int fbw, int fbh) {
    if (!ptr_on || ww_cache <= 0) return;
    int cx = (int)((float)ptr_x * fbw / ww_cache), cy = fbh - (int)((float)ptr_y * fbh / wh_cache);
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST); GLint box[4]; glGetIntegerv(GL_SCISSOR_BOX, box); GLfloat cc[4]; glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glEnable(GL_SCISSOR_TEST);
    int r[3] = { 11, 8, 3 }; float col[3][3] = { { 0, 0, 0 }, { 1, 1, 1 }, { 1, 0.15f, 0.1f } };
    if (!ptr_down) { col[2][0] = 0; col[2][1] = 0; col[2][2] = 0; }
    for (int i = 0; i < 3; i++) { glScissor(cx - r[i], cy - r[i], r[i] * 2, r[i] * 2); glClearColor(col[i][0], col[i][1], col[i][2], 1); glClear(GL_COLOR_BUFFER_BIT); }
    if (!ptr_down) { glScissor(cx - 3, cy - 3, 6, 6); glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT); }
    if (!sc) glDisable(GL_SCISSOR_TEST); glScissor(box[0], box[1], box[2], box[3]); glClearColor(cc[0], cc[1], cc[2], cc[3]);
}

static const char *O_VS = "#version 300 es\nlayout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in vec3 b;\n"
 "uniform mat4 vp; uniform mat3 R; uniform vec3 pos; uniform float rad; out vec3 wn, wp, vb;\n"
 "void main(){ wn = R * n; vb = b; wp = pos + R * p * rad; gl_Position = vp * vec4(wp, 1.0); }\n";
static const char *O_FS = "#version 300 es\nprecision highp float; in vec3 wn, wp, vb; out vec4 o;\n"
 "uniform vec3 L, eye, acc, edge;\n"
 "void main(){ vec3 N = normalize(wn); float dl = dot(N, L); float sh = 0.28 + 0.72 * max(dl, 0.0);\n"
 "  vec3 V = normalize(eye - wp); vec3 H = normalize(L + V); float spec = pow(max(dot(N, H), 0.0), 26.0);\n"
 "  vec3 body = mix(vec3(0.05, 0.06, 0.15), mix(vec3(0.22, 0.20, 0.52), acc, 0.25), sh); body = mix(body, vec3(1.0), spec * 0.55);\n"
 "  float mb = min(vb.x, min(vb.y, vb.z));\n"
 "  vec3 inner = mix(body, mix(vec3(0.45, 0.50, 0.95), acc, 0.3), 0.20 + 0.20 * sh);\n"
 "  vec3 c = mix(body, inner, smoothstep(0.055, 0.080, mb));\n"
 "  c += edge * (1.0 - smoothstep(0.0, 0.030, mb)) * (0.25 + 0.55 * sh) * 1.6;\n"
 "  o = vec4(pow(c, vec3(2.2)), 1.0); }\n";
/* the light of the die on the panel: drawn over the whole panel picture, additive (premultiplied with alpha 0) */
static const char *LP_VS = "#version 300 es\nlayout(location=0) in vec2 q; uniform vec2 half_; out vec2 vl; void main(){ vl = q * half_; gl_Position = vec4(q, 0.0, 1.0); }\n";
static const char *LP_FS = "#version 300 es\nprecision highp float; in vec2 vl; out vec4 o; uniform vec3 acc; uniform vec3 lp; uniform float gain;\n"     /* lp = light over the panel: x, y in metres from its centre, z = distance */
 "void main(){ vec2 q = vl - lp.xy; float d = lp.z; float sg = 0.10 + 0.28 * d; float e = exp(-dot(q, q) / (2.0 * sg * sg));\n"       /* a small round patch: wider with distance, fainter with distance */
 "  float al = clamp(0.40 * e / (1.0 + 2.0 * d * d) * gain, 0.0, 0.6); vec3 c = mix(acc, vec3(1.0), 0.35); o = vec4(pow(c, vec3(2.2)) * al, al); }\n";

static const char *B_VS = "#version 300 es\nlayout(location=0) in vec3 p; layout(location=1) in vec3 n; uniform mat4 vp; uniform vec3 org; uniform mat3 RS; uniform mat3 RN; out vec3 wn, wp;\n"
 "void main(){ wn = RN * n; wp = org + RS * p; gl_Position = vp * vec4(wp, 1.0); }\n";
static const char *B_FS = "#version 300 es\nprecision highp float; in vec3 wn, wp; out vec4 o; uniform vec3 L, eye, col;\n"
 "void main(){ vec3 N = normalize(wn); float dl = max(dot(N, L), 0.0); vec3 V = normalize(eye - wp); vec3 H = normalize(L + V); float spec = pow(max(dot(N, H), 0.0), 30.0);\n"
 "  vec3 c = col * (0.42 + 0.62 * dl) + vec3(spec * 0.35); o = vec4(pow(min(c, vec3(1.0)), vec3(2.2)), 1.0); }\n";
static const char *V_VS = "#version 300 es\nlayout(location=0) in vec3 p; layout(location=1) in vec3 n; uniform mat4 vp; uniform vec3 org, ax, ay, az; uniform float lv[64]; uniform int ns; uniform vec3 c0, c1, c2, fogc, bg0;\n"
 "out vec3 wn, wp, vcol;\n"
 "void main(){ int id = gl_InstanceID; int k = id % 20; int b = (id / 20) % 64; int r = id / (20 * 64);\n"
 "  int cnt = int(lv[b] * 20.0 + 0.5); if (k >= cnt) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); vcol = vec3(0.0); wn = vec3(0.0); wp = vec3(0.0); return; }\n"
 "  float lx = float(b) + 0.08 + p.x * 0.84, ly = float(k) + 0.05 + p.y * 0.90, lz = float(ns - 1 - r) + p.z * 0.84;\n"
 "  wp = org + ax * lx + ay * ly + az * lz; wn = n.x * ax + n.y * ay + n.z * az; gl_Position = vp * vec4(wp, 1.0);\n"
 "  float u = float(b) / 63.0; vec3 lo = u < 0.5 ? mix(c0, c1, u * 2.0) : mix(c1, c2, (u - 0.5) * 2.0);\n"
 "  float fg = float(r) / float(ns); fg = fg * fg * 0.75; vec3 col;\n"
 "  if (n.y > 0.5) col = mix(lo, vec3(1.0), 0.35); else if (n.z > 0.5) col = mix(lo, vec3(1.0), 0.10); else col = mix(lo, bg0, 0.45);\n"
 "  vcol = mix(col, fogc, fg); }\n";
static const char *V_FS = "#version 300 es\nprecision highp float; in vec3 wn, wp, vcol; out vec4 o; uniform vec3 L, eye;\n"
 "void main(){ vec3 N = normalize(wn); float dl = max(dot(N, L), 0.0); vec3 V = normalize(eye - wp); vec3 H = normalize(L + V); float spec = pow(max(dot(N, H), 0.0), 34.0);\n"
 "  vec3 c = vcol * (0.50 + 0.55 * dl) + vec3(spec * 0.30); o = vec4(pow(min(c, vec3(1.0)), vec3(2.2)), 1.0); }\n";
static const char *OR_VS = "#version 300 es\nlayout(location=0) in vec3 ua; layout(location=1) in vec3 ub; layout(location=2) in vec3 uc; layout(location=3) in vec2 mi;\n"
 "uniform mat4 vp; uniform vec3 oc, ax, ay, az, eye; uniform vec4 anim; uniform float R_, mpu, pxm; uniform float bs[64]; uniform vec3 c0, c1, c2; uniform int umode;\n"
 "out vec4 vcol; out float vt; out vec4 vpt;\n"
 "vec3 ramp(float e){ return e < 0.5 ? mix(c0, c1, e * 2.0) : mix(c1, c2, (e - 0.5) * 2.0); }\n"
 "void node(vec3 u, out float e, out float d, out vec3 w){\n"
 " float lat = abs(u.y); float bf = lat * 63.0; int b0 = int(bf); if (b0 > 62) b0 = 62; float fr = bf - float(b0); float lon = atan(u.z, u.x);\n"
 " e = (bs[b0] * (1.0 - fr) + bs[b0 + 1] * fr) * (0.65 + 0.35 * sin(lon * 3.0 + anim.y * 1.3 + lat * 5.0)); e = min(e, 1.0);\n"
 " float rad = R_ * (1.0 + 0.06 * anim.z + 0.36 * e); vec3 p = u * rad;\n"
 " float ca = cos(anim.x), sa = sin(anim.x), ct = cos(0.42), st = sin(0.42);\n"
 " float rx = p.x * ca + p.z * sa, rz = -p.x * sa + p.z * ca; float ry = p.y * ct - rz * st, rz2 = p.y * st + rz * ct;\n"
 " vec3 loc = vec3(rx, -ry, -rz2) * mpu; w = oc + ax * loc.x + ay * loc.y + az * loc.z;\n"
 " d = clamp(0.5 - 0.5 * rz2 / (1.5 * R_), 0.0, 1.0); }\n"
 "void main(){\n"
 " float ea, da, eb, db, ec, dc; vec3 wa, wb, wc; node(ua, ea, da, wa); vec3 pos; vt = 0.0; vpt = vec4(0.0);\n"
 " if (umode == 0) { node(ub, eb, db, wb); node(uc, ec, dc, wc); pos = mi.x < 0.5 ? wa : (mi.x < 1.5 ? wb : wc);\n"
 "  float e = (ea + eb + ec) / 3.0, d = (da + db + dc) / 3.0; float al = (0.012 + 0.30 * e * e) * (0.25 + 0.75 * d); vcol = vec4(mix(ramp(e), vec3(1.0), 0.25), al < 0.01 ? 0.0 : al * 1.5);\n"
 " } else if (umode == 1) { node(ub, eb, db, wb); float e = 0.5 * (ea + eb), d = 0.5 * (da + db); vec3 dir = normalize(wb - wa + vec3(1e-6)); vec3 sd = normalize(cross(dir, eye - wa));\n"
 "  float w = (0.55 + 0.5 * d) * 1.6 * mpu; pos = wa + sd * mi.x * w; vt = mi.x; vcol = vec4(mix(ramp(e), vec3(1.0), 0.45), (0.10 + 0.50 * d) * (0.55 + 0.9 * e));\n"
 " } else { pos = wa; float e = ea, d = da; float rr = 0.9 + 1.5 * d + 1.6 * e; float sg = 3.0 + 5.0 * e; float ag = e > 0.12 ? 0.30 * e * (0.3 + 0.7 * d) : 0.0;\n"
 "  float ext = max(rr + 1.0, 3.2 * sg * (ag > 0.0 ? 1.0 : 0.0)); gl_PointSize = min(2.0 * ext * mpu * pxm * 1.3, 120.0);\n"
 "  vcol = vec4(mix(ramp(e), vec3(1.0), 0.55), 1.0); vpt = vec4(rr, sg, 0.25 + 0.70 * d, ag); vt = ext; }\n"
 " gl_Position = vp * vec4(pos, 1.0); }\n";
static const char *OR_FS = "#version 300 es\nprecision highp float; precision highp int; in vec4 vcol; in float vt; in vec4 vpt; out vec4 o; uniform int umode;\n"
 "void main(){ float a; if (umode == 2) { vec2 q = (gl_PointCoord - vec2(0.5)) * 2.0 * vt; float dd = length(q); a = clamp(0.5 - (dd - vpt.x), 0.0, 1.0) * vpt.z + vpt.w * exp(-dd * dd / (2.0 * vpt.y * vpt.y)); }\n"
 " else if (umode == 1) a = vcol.a * exp(-vt * vt * 3.0); else a = vcol.a;\n"
 " a = clamp(a, 0.0, 1.0); o = vec4(pow(vcol.rgb, vec3(2.2)) * a, a); }\n";
static GLuint mkprog(const char *vs, const char *fs) {
    GLuint p = glCreateProgram(), sh[2]; const char *src[2] = { vs, fs };
    for (int i = 0; i < 2; i++) { sh[i] = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(sh[i], 1, &src[i], NULL); glCompileShader(sh[i]);
        GLint ok = 0; glGetShaderiv(sh[i], GL_COMPILE_STATUS, &ok); if (!ok) { char l[512]; glGetShaderInfoLog(sh[i], 512, NULL, l); fprintf(stderr, "xr: shader: %s\n", l); return 0; }
        glAttachShader(p, sh[i]); }
    glLinkProgram(p); GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { char l[512]; glGetProgramInfoLog(p, 512, NULL, l); fprintf(stderr, "xr: program link failed: %s\n", l); return 0; }
    return p;
}

static int mkswap(XrSwapchainCreateInfo sc, int w, int h, XrSwapchain *sw, XrSwapchainImageOpenGLESKHR **im) {
    PFN_xrEnumerateSwapchainImages en; PFN_xrCreateSwapchain cr;
    xrGIPA(inst, "xrEnumerateSwapchainImages", (PFN_xrVoidFunction *)&en); xrGIPA(inst, "xrCreateSwapchain", (PFN_xrVoidFunction *)&cr);
    sc.width = w; sc.height = h; if (XR_FAILED(cr(ses, &sc, sw))) return -1;
    uint32_t n = 0; en(*sw, 0, &n, NULL);
    *im = (XrSwapchainImageOpenGLESKHR *)calloc(n, sizeof **im); for (uint32_t i = 0; i < n; i++) (*im)[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    return XR_FAILED(en(*sw, n, &n, (XrSwapchainImageBaseHeader *)*im)) ? -1 : 0;
}

/* The 3D dice and its light are quad layers above the panel (SteamVR puts projection layers below quads): the die is drawn once per eye, from that eye, into a
 * picture that stands as a quad at the die facing that eye: so each eye sees its own, correct view (stereo) and the die is in front of the panel. */
static int xro_init(XrSystemId sys, int64_t fmt, XrSwapchainCreateInfo sc) {
    (void)sys; sc.format = fmt;
    if (XR_FAILED(xrGIPA(inst, "xrLocateViews", (PFN_xrVoidFunction *)&xrLocateViewsF))) return -1;
    if (mkswap(sc, DPX, DPX, &dsw[0], &dsi[0]) || mkswap(sc, DPX, DPX, &dsw[1], &dsi[1]) || mkswap(sc, LW, LH, &lsw, &lsi)) return -1;
    glGenFramebuffers(1, &ofbo); glGenRenderbuffers(1, &odepth);
    glBindRenderbuffer(GL_RENDERBUFFER, odepth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, DPX, DPX); glBindRenderbuffer(GL_RENDERBUFFER, 0);
    o_prog = mkprog(O_VS, O_FS); l_prog = mkprog(LP_VS, LP_FS);
    if (!o_prog || !l_prog) return -1;
    ou_vp = glGetUniformLocation(o_prog, "vp"); ou_r = glGetUniformLocation(o_prog, "R"); ou_pos = glGetUniformLocation(o_prog, "pos"); ou_rad = glGetUniformLocation(o_prog, "rad");
    ou_eye = glGetUniformLocation(o_prog, "eye"); ou_L = glGetUniformLocation(o_prog, "L"); ou_acc = glGetUniformLocation(o_prog, "acc"); ou_edge = glGetUniformLocation(o_prog, "edge");
    lu_acc = glGetUniformLocation(l_prog, "acc"); lu_lp = glGetUniformLocation(l_prog, "lp"); lu_gain = glGetUniformLocation(l_prog, "gain"); lu_half = glGetUniformLocation(l_prog, "half_");
    glGenVertexArrays(1, &o_vao); glGenBuffers(1, &o_vbo); glGenVertexArrays(1, &l_vao); glGenBuffers(1, &l_vbo);
    for (int sl = 0; sl < 2; sl++) for (int e = 0; e < 2; e++) if (mkswap(sc, CPX, CPX, &csw[sl][e], &csi[sl][e])) return -1;
    {   /* 4x multisampled target for the cards, resolved and copied into the swapchain (the card shader writes sRGB coded values, like the 2D pictures: a copy keeps them) */
        glGenFramebuffers(1, &c_msfbo); glGenFramebuffers(1, &c_resfbo); glGenRenderbuffers(1, &c_msc); glGenRenderbuffers(1, &c_msd); glGenRenderbuffers(1, &c_resc);
        glBindRenderbuffer(GL_RENDERBUFFER, c_msc); glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, CPX, CPX);
        glBindRenderbuffer(GL_RENDERBUFFER, c_msd); glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH_COMPONENT24, CPX, CPX);
        glBindRenderbuffer(GL_RENDERBUFFER, c_resc); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, CPX, CPX); glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, c_msfbo); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, c_msc); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, c_msd);
        glBindFramebuffer(GL_FRAMEBUFFER, c_resfbo); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, c_resc);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (mkswap(sc, OPX, OPX, &osw[0], &osi[0]) || mkswap(sc, OPX, OPX, &osw[1], &osi[1])) return -1;
    orb_prog = mkprog(OR_VS, OR_FS); if (!orb_prog) return -1;
    ouo_vp = glGetUniformLocation(orb_prog, "vp"); ouo_oc = glGetUniformLocation(orb_prog, "oc"); ouo_ax = glGetUniformLocation(orb_prog, "ax"); ouo_ay = glGetUniformLocation(orb_prog, "ay"); ouo_az = glGetUniformLocation(orb_prog, "az");
    ouo_eye = glGetUniformLocation(orb_prog, "eye"); ouo_anim = glGetUniformLocation(orb_prog, "anim"); ouo_R = glGetUniformLocation(orb_prog, "R_"); ouo_bs = glGetUniformLocation(orb_prog, "bs");
    ouo_c0 = glGetUniformLocation(orb_prog, "c0"); ouo_c1 = glGetUniformLocation(orb_prog, "c1"); ouo_c2 = glGetUniformLocation(orb_prog, "c2"); ouo_mode = glGetUniformLocation(orb_prog, "umode");
    ouo_mpu = glGetUniformLocation(orb_prog, "mpu"); ouo_pxm = glGetUniformLocation(orb_prog, "pxm");
    if (mkswap(sc, VPX, VPX, &vsw[0], &vsi[0]) || mkswap(sc, VPX, VPX, &vsw[1], &vsi[1])) return -1;
    glGenRenderbuffers(1, &v_depth); glBindRenderbuffer(GL_RENDERBUFFER, v_depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, VPX, VPX); glBindRenderbuffer(GL_RENDERBUFFER, 0);
    v_prog = mkprog(V_VS, V_FS); if (!v_prog) return -1;
    vu_vp = glGetUniformLocation(v_prog, "vp"); vu_org = glGetUniformLocation(v_prog, "org"); vu_ax = glGetUniformLocation(v_prog, "ax"); vu_ay = glGetUniformLocation(v_prog, "ay"); vu_az = glGetUniformLocation(v_prog, "az");
    vu_lv = glGetUniformLocation(v_prog, "lv"); vu_L = glGetUniformLocation(v_prog, "L"); vu_eye = glGetUniformLocation(v_prog, "eye"); vu_ns = glGetUniformLocation(v_prog, "ns");
    vu_c0 = glGetUniformLocation(v_prog, "c0"); vu_c1 = glGetUniformLocation(v_prog, "c1"); vu_c2 = glGetUniformLocation(v_prog, "c2"); vu_fog = glGetUniformLocation(v_prog, "fogc"); vu_bg = glGetUniformLocation(v_prog, "bg0");
    glGenVertexArrays(1, &v_vao); glGenBuffers(1, &v_vbo);
    if (mkswap(sc, BPX, BPX, &bsw[0], &bsi[0]) || mkswap(sc, BPX, BPX, &bsw[1], &bsi[1])) return -1;
    glGenRenderbuffers(1, &b_depth); glBindRenderbuffer(GL_RENDERBUFFER, b_depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, BPX, BPX); glBindRenderbuffer(GL_RENDERBUFFER, 0);
    b_prog = mkprog(B_VS, B_FS); if (!b_prog) return -1;
    bu_vp = glGetUniformLocation(b_prog, "vp"); bu_org = glGetUniformLocation(b_prog, "org"); bu_rs = glGetUniformLocation(b_prog, "RS"); bu_rn = glGetUniformLocation(b_prog, "RN");
    bu_L = glGetUniformLocation(b_prog, "L"); bu_eye = glGetUniformLocation(b_prog, "eye"); bu_col = glGetUniformLocation(b_prog, "col");
    glGenVertexArrays(1, &b_vao); glGenBuffers(1, &b_vbo);
    ofb_ok = 1; fprintf(stderr, "xr: 3D dice ready (%d px per eye)\n", DPX);
    return 0;
}

static void mmul4(float *r, const float *a, const float *b) { for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) { float s = 0; for (int k = 0; k < 4; k++) s += a[k * 4 + rr] * b[c * 4 + k]; r[c * 4 + rr] = s; } }
static void v3norm(float *v) { float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l < 1e-9f) l = 1; v[0] /= l; v[1] /= l; v[2] /= l; }
static void v3cross(float *o, const float *a, const float *b) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
static XrQuaternionf mat_to_quat(const float r[3], const float u[3], const float b[3]) {      /* rotation with the columns r, u, b */
    float m00 = r[0], m10 = r[1], m20 = r[2], m01 = u[0], m11 = u[1], m21 = u[2], m02 = b[0], m12 = b[1], m22 = b[2], tr = m00 + m11 + m22; XrQuaternionf q;
    if (tr > 0) { float sq = sqrtf(tr + 1) * 2; q.w = 0.25f * sq; q.x = (m21 - m12) / sq; q.y = (m02 - m20) / sq; q.z = (m10 - m01) / sq; }
    else if (m00 > m11 && m00 > m22) { float sq = sqrtf(1 + m00 - m11 - m22) * 2; q.w = (m21 - m12) / sq; q.x = 0.25f * sq; q.y = (m01 + m10) / sq; q.z = (m02 + m20) / sq; }
    else if (m11 > m22) { float sq = sqrtf(1 + m11 - m00 - m22) * 2; q.w = (m02 - m20) / sq; q.x = (m01 + m10) / sq; q.y = 0.25f * sq; q.z = (m12 + m21) / sq; }
    else { float sq = sqrtf(1 + m22 - m00 - m11) * 2; q.w = (m10 - m01) / sq; q.x = (m02 + m20) / sq; q.y = (m12 + m21) / sq; q.z = 0.25f * sq; }
    return q;
}

/* the flying dice: from its place on the panel in a loop through the room in front of it (towards the viewer) and back; k grows it out and shrinks it away */
static void dice_world(float *pos, float *rad, const float *head) {
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), k = d_k, t = d_t;
    float Rg[3] = { ca, 0, -sa }, N[3] = { sa, 0, ca };
    float hx = head[0] - pan_x, hy = head[1] - panel_y, hz = head[2] - panel_z, hl = sqrtf(hx * hx + hy * hy + hz * hz); if (hl < 1e-3f) hl = 1;
    float T[3] = { 0.5f * N[0] + 0.5f * hx / hl, 0.5f * N[1] + 0.5f * hy / hl, 0.5f * N[2] + 0.5f * hz / hl }; v3norm(T);
    float hxp = (d_u - 0.5f) * panel_w, hyp = (0.5f - d_v) * panel_h + d_hop * 0.06f;
    float ox = 0.5f * panel_w * 0.8f * sinf(0.95f * t + 0.5f * sinf(0.37f * t)), oy = 0.42f * sinf(1.35f * t + 1.0f) + 0.05f, oz = 0.95f + 0.35f * sinf(0.8f * t);
    float home[3] = { pan_x + Rg[0] * hxp + N[0] * 0.03f, panel_y + hyp, panel_z + Rg[2] * hxp + N[2] * 0.03f };
    float far3[3] = { pan_x + Rg[0] * ox + T[0] * oz, panel_y + oy + T[1] * oz, panel_z + Rg[2] * ox + T[2] * oz };
    for (int i = 0; i < 3; i++) pos[i] = home[i] + (far3[i] - home[i]) * k;
    *rad = (d_home * panel_w) * (1 - k) + 0.16f * k;
}

/* fills q[0] = light on the panel, q[1] / q[2] = the die for the left / right eye; returns 1 when all three are ready */
static int xro_draw(XrTime when, XrCompositionLayerQuad *q) {
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = when; li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE }; XrView vw[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } }; uint32_t nv = 0;
    if (XR_FAILED(xrLocateViewsF(ses, &li, &vs, 2, &nv, vw)) || nv != 2) return 0;
    float head[3] = { (vw[0].pose.position.x + vw[1].pose.position.x) / 2, (vw[0].pose.position.y + vw[1].pose.position.y) / 2, (vw[0].pose.position.z + vw[1].pose.position.z) / 2 };
    float pos[3], rad; dice_world(pos, &rad, head);
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, N[3] = { sa, 0, ca };
    float Rw[9];      /* panel space -> world (yaw) times the die's own rotation M: column-major for the shader */
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
        float Y[3][3] = { { ca, 0, sa }, { 0, 1, 0 }, { -sa, 0, ca } }, a = 0; for (int k = 0; k < 3; k++) a += Y[i][k] * d_M[k][j]; Rw[j * 3 + i] = a;
    }
    float Lp[3] = { -0.40f, 0.70f, 0.59f }, L[3] = { Lp[0] * ca + Lp[2] * sa, Lp[1], -Lp[0] * sa + Lp[2] * ca };

    GLint sv_fb, sv_prog, sv_vao, sv_vp[4], sv_buf, sv_sbr, sv_dbr, sv_sba, sv_dba; GLboolean sv_blend = glIsEnabled(GL_BLEND), sv_dt = glIsEnabled(GL_DEPTH_TEST), sv_cull = glIsEnabled(GL_CULL_FACE), sv_sc = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean sv_dm; glGetBooleanv(GL_DEPTH_WRITEMASK, &sv_dm);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv_fb); glGetIntegerv(GL_CURRENT_PROGRAM, &sv_prog); glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv_vao); glGetIntegerv(GL_VIEWPORT, sv_vp);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv_buf); glGetIntegerv(GL_BLEND_SRC_RGB, &sv_sbr); glGetIntegerv(GL_BLEND_DST_RGB, &sv_dbr); glGetIntegerv(GL_BLEND_SRC_ALPHA, &sv_sba); glGetIntegerv(GL_BLEND_DST_ALPHA, &sv_dba);
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION;
    int ok = 1; uint32_t ix;
    glBindFramebuffer(GL_FRAMEBUFFER, ofbo); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);

    /* 1. the light on the panel (a quad on the panel, a little in front of it) */
    if (XR_FAILED(xrAcquireF(lsw, NULL, &ix))) ok = 0;
    else {
        xrWaitF(lsw, &wi);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lsi[ix].image, 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
        glDisable(GL_DEPTH_TEST); glViewport(0, 0, LW, LH); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        float rx = pos[0] - pan_x, ry = pos[1] - panel_y, rz = pos[2] - panel_z, lpd = rx * N[0] + rz * N[2];
        if (lpd > 0.0f) {
            static const float qv[8] = { -1, -1, 1, -1, 1, 1, -1, 1 }; static const float qq[12] = { -1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1 }; (void)qv;
            glUseProgram(l_prog); glBindVertexArray(l_vao); glBindBuffer(GL_ARRAY_BUFFER, l_vbo); glBufferData(GL_ARRAY_BUFFER, sizeof qq, qq, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);
            glUniform2f(lu_half, panel_w / 2, panel_h / 2); glUniform3fv(lu_acc, 1, d_acc); glUniform3f(lu_lp, rx * Rg[0] + rz * Rg[2], ry, lpd);
            float gain = d_k * 3.0f; if (gain > 1) gain = 1; glUniform1f(lu_gain, gain);
            glDrawArrays(GL_TRIANGLES, 0, 6); glDisableVertexAttribArray(0);
        }
        glFlush(); xrReleaseF(lsw, NULL);
        q[0] = (XrCompositionLayerQuad){ XR_TYPE_COMPOSITION_LAYER_QUAD }; q[0].layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT; q[0].space = space; q[0].eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        q[0].subImage.swapchain = lsw; q[0].subImage.imageRect.extent.width = LW; q[0].subImage.imageRect.extent.height = LH;
        q[0].pose.orientation.y = sinf(pan_yaw / 2); q[0].pose.orientation.w = cosf(pan_yaw / 2);
        q[0].pose.position.x = pan_x + N[0] * 0.004f; q[0].pose.position.y = panel_y; q[0].pose.position.z = panel_z + N[2] * 0.004f; q[0].size.width = panel_w; q[0].size.height = panel_h;
    }
    /* 2. the die, once per eye */
    for (int e = 0; e < 2 && ok; e++) {
        const XrVector3f *ep = &vw[e].pose.position; float f[3] = { pos[0] - ep->x, pos[1] - ep->y, pos[2] - ep->z }, dist = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (dist < 0.08f) { ok = 0; break; }
        v3norm(f); float up0[3] = { 0, 1, 0 }, r[3], u[3], b[3] = { -f[0], -f[1], -f[2] };
        v3cross(r, f, up0); if (r[0] * r[0] + r[1] * r[1] + r[2] * r[2] < 1e-6f) { r[0] = 1; r[1] = 0; r[2] = 0; } v3norm(r); v3cross(u, r, f);
        float S = 2.7f * rad, hf = (S / 2) / dist, nr = 0.05f, fr = 30.0f;
        float V[16] = { r[0], u[0], b[0], 0, r[1], u[1], b[1], 0, r[2], u[2], b[2], 0, 0, 0, 0, 1 };
        V[12] = -(r[0] * ep->x + r[1] * ep->y + r[2] * ep->z); V[13] = -(u[0] * ep->x + u[1] * ep->y + u[2] * ep->z); V[14] = -(b[0] * ep->x + b[1] * ep->y + b[2] * ep->z);
        float P[16] = { 0 }; P[0] = 1 / hf; P[5] = 1 / hf; P[10] = -(fr + nr) / (fr - nr); P[11] = -1; P[14] = -2 * fr * nr / (fr - nr);
        float vp[16]; mmul4(vp, P, V);
        if (XR_FAILED(xrAcquireF(dsw[e], NULL, &ix))) { ok = 0; break; }
        xrWaitF(dsw[e], &wi);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dsi[e][ix].image, 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, odepth);
        glViewport(0, 0, DPX, DPX); glDepthMask(GL_TRUE); glClearColor(0, 0, 0, 0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
        glUseProgram(o_prog); glBindVertexArray(o_vao); glBindBuffer(GL_ARRAY_BUFFER, o_vbo); glBufferData(GL_ARRAY_BUFFER, sizeof d_mesh, d_mesh, GL_DYNAMIC_DRAW);
        for (int a = 0; a < 3; a++) { glEnableVertexAttribArray(a); glVertexAttribPointer(a, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void *)(uintptr_t)(a * 3 * sizeof(float))); }
        glUniformMatrix4fv(ou_vp, 1, GL_FALSE, vp); glUniformMatrix3fv(ou_r, 1, GL_FALSE, Rw); glUniform3fv(ou_pos, 1, pos); glUniform1f(ou_rad, rad);
        glUniform3f(ou_eye, ep->x, ep->y, ep->z); glUniform3fv(ou_L, 1, L); glUniform3fv(ou_acc, 1, d_acc);
        float gold[3] = { d_acc[0] * 0.65f + 0.35f, d_acc[1] * 0.65f + 0.35f, d_acc[2] * 0.65f + 0.35f }; glUniform3fv(ou_edge, 1, gold);
        glDrawArrays(GL_TRIANGLES, 0, 60);
        for (int a = 0; a < 3; a++) glDisableVertexAttribArray(a);
        glFlush(); xrReleaseF(dsw[e], NULL);
        XrCompositionLayerQuad *Q = &q[1 + e]; *Q = (XrCompositionLayerQuad){ XR_TYPE_COMPOSITION_LAYER_QUAD };
        Q->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT; Q->space = space; Q->eyeVisibility = e ? XR_EYE_VISIBILITY_RIGHT : XR_EYE_VISIBILITY_LEFT;
        Q->subImage.swapchain = dsw[e]; Q->subImage.imageRect.extent.width = DPX; Q->subImage.imageRect.extent.height = DPX;
        Q->pose.orientation = mat_to_quat(r, u, b); Q->pose.position.x = pos[0]; Q->pose.position.y = pos[1]; Q->pose.position.z = pos[2]; Q->size.width = S; Q->size.height = S;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, sv_fb); glUseProgram(sv_prog); glBindVertexArray(sv_vao); glBindBuffer(GL_ARRAY_BUFFER, sv_buf); glViewport(sv_vp[0], sv_vp[1], sv_vp[2], sv_vp[3]);
    if (sv_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glBlendFuncSeparate(sv_sbr, sv_dbr, sv_sba, sv_dba);
    if (sv_dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (sv_cull) glEnable(GL_CULL_FACE); if (sv_sc) glEnable(GL_SCISSOR_TEST); glDepthMask(sv_dm);
    return ok;
}


/* An object quad standing parallel to the panel, a little in front of it (so no angle makes it sink behind the panel, which a quad turned to the eye can):
 * the object is drawn from the eye with the off-axis frustum through that rectangle. bx = x0 x1 y0 y1 z0 z1 of the object in panel space (z towards the viewer),
 * zq = depth of the quad plane. Out: view-projection, quad centre (panel x, y), quad size; returns 0 when the eye is not in front of the object. */
static int par_setup(const XrVector3f *ep, const float *bx, float zq, float *vp, float *qc, float *qs) {
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, N[3] = { sa, 0, ca };
    float ex0 = ep->x - pan_x, ey0 = ep->y - panel_y, ez0 = ep->z - panel_z;
    float ex = ex0 * Rg[0] + ez0 * Rg[2], ey = ey0, ez = ex0 * N[0] + ez0 * N[2];
    if (ez - bx[5] < 0.05f || ez - zq < 0.05f) return 0;
    float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
    for (int i = 0; i < 8; i++) {
        float cx = bx[i & 1], cy = bx[2 + ((i >> 1) & 1)], cz = bx[4 + ((i >> 2) & 1)], sp = (ez - zq) / (ez - cz), px = ex + (cx - ex) * sp, py = ey + (cy - ey) * sp;
        if (px < mnx) mnx = px; if (px > mxx) mxx = px; if (py < mny) mny = py; if (py > mxy) mxy = py;
    }
    float mgx = 0.02f * (mxx - mnx), mgy = 0.02f * (mxy - mny); mnx -= mgx; mxx += mgx; mny -= mgy; mxy += mgy;
    float dE = ez - zq, nr = 0.05f, fr = 30.0f, l = (mnx - ex) * nr / dE, r = (mxx - ex) * nr / dE, b = (mny - ey) * nr / dE, t = (mxy - ey) * nr / dE;
    float V[16] = { Rg[0], 0, N[0], 0, Rg[1], 1, N[1], 0, Rg[2], 0, N[2], 0, 0, 0, 0, 1 };
    V[12] = -(Rg[0] * ep->x + Rg[1] * ep->y + Rg[2] * ep->z); V[13] = -ep->y; V[14] = -(N[0] * ep->x + N[1] * ep->y + N[2] * ep->z);
    float P[16] = { 0 }; P[0] = 2 * nr / (r - l); P[5] = 2 * nr / (t - b); P[8] = (r + l) / (r - l); P[9] = (t + b) / (t - b); P[10] = -(fr + nr) / (fr - nr); P[11] = -1; P[14] = -2 * fr * nr / (fr - nr);
    mmul4(vp, P, V);
    qc[0] = (mnx + mxx) / 2; qc[1] = (mny + mxy) / 2; qs[0] = mxx - mnx; qs[1] = mxy - mny;
    return 1;
}
static void par_quad(XrCompositionLayerQuad *Q, XrSwapchain sw, int px, int e, const float *qc, const float *qs, float zq) {
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw);
    *Q = (XrCompositionLayerQuad){ XR_TYPE_COMPOSITION_LAYER_QUAD };
    Q->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT; Q->space = space; Q->eyeVisibility = e ? XR_EYE_VISIBILITY_RIGHT : XR_EYE_VISIBILITY_LEFT;
    Q->subImage.swapchain = sw; Q->subImage.imageRect.extent.width = px; Q->subImage.imageRect.extent.height = px;
    Q->pose.orientation.y = sinf(pan_yaw / 2); Q->pose.orientation.w = cosf(pan_yaw / 2);
    Q->pose.position.x = pan_x + ca * qc[0] + sa * zq; Q->pose.position.y = panel_y + qc[1]; Q->pose.position.z = panel_z - sa * qc[0] + ca * zq;
    Q->size.width = qs[0]; Q->size.height = qs[1];
}

/* the channel bars: one quad per eye around all bars, drawn from that eye (like the die); returns 1 when both are ready */
static int xro_bars(XrTime when, XrCompositionLayerQuad *q) {
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = when; li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE }; XrView vw[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } }; uint32_t nv = 0;
    if (XR_FAILED(xrLocateViewsF(ses, &li, &vs, 2, &nv, vw)) || nv != 2) return 0;
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, Up[3] = { 0, 1, 0 }, N[3] = { sa, 0, ca };
    float mpu = panel_w / sc_vw, mpv = panel_h / sc_vh, maxd = 0.07f;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < nbars; i++) {
        float lx0 = (bars[i].x / sc_vw - 0.5f) * panel_w, lx1 = lx0 + bars[i].w * mpu, ly1 = (0.5f - bars[i].y / sc_vh) * panel_h, ly0 = ly1 - bars[i].h * mpv;
        if (lx0 < x0) x0 = lx0; if (lx1 > x1) x1 = lx1; if (ly0 < y0) y0 = ly0; if (ly1 > y1) y1 = ly1;
    }
    float cl[3] = { (x0 + x1) / 2, (y0 + y1) / 2, maxd / 2 };
    float C[3] = { pan_x + Rg[0] * cl[0] + N[0] * cl[2], panel_y + cl[1], panel_z + Rg[2] * cl[0] + N[2] * cl[2] };
    float rad = 0.5f * sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + maxd * maxd) * 1.04f;
    float Lp[3] = { -0.40f, 0.70f, 0.59f }, L[3] = { Lp[0] * ca + Lp[2] * sa, Lp[1], -Lp[0] * sa + Lp[2] * ca };
    float RN[9] = { Rg[0], Rg[1], Rg[2], Up[0], Up[1], Up[2], N[0], N[1], N[2] };      /* columns: panel right, up, normal */
    enum { SEGS = 24, NV = SEGS * 12 };
    static float cube[NV * 6]; static int cube_ok;       /* a rod along +x: x 0..1, round cross-section (y, z) of radius 1, flat end caps */
    if (!cube_ok) {
        int n = 0;
        for (int i = 0; i < SEGS; i++) {
            float a0 = 6.2831853f * i / SEGS, a1 = 6.2831853f * (i + 1) / SEGS, c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
            float sv[6][5] = { { 0, c0, s0, c0, s0 }, { 1, c0, s0, c0, s0 }, { 1, c1, s1, c1, s1 }, { 0, c0, s0, c0, s0 }, { 1, c1, s1, c1, s1 }, { 0, c1, s1, c1, s1 } };
            for (int k = 0; k < 6; k++) { float *o = cube + n * 6; o[0] = sv[k][0]; o[1] = sv[k][1]; o[2] = sv[k][2]; o[3] = 0; o[4] = sv[k][3]; o[5] = sv[k][4]; n++; }
            for (int cap = 0; cap < 2; cap++) {
                float x = (float)cap, nx = cap ? 1.0f : -1.0f; float cv[3][5] = { { x, 0, 0 }, { x, c0, s0 }, { x, c1, s1 } };
                if (cap) { float t0 = cv[1][1], t1 = cv[1][2]; cv[1][1] = cv[2][1]; cv[1][2] = cv[2][2]; cv[2][1] = t0; cv[2][2] = t1; }
                for (int k = 0; k < 3; k++) { float *o = cube + n * 6; o[0] = cv[k][0]; o[1] = cv[k][1]; o[2] = cv[k][2]; o[3] = nx; o[4] = 0; o[5] = 0; n++; }
            }
        }
        cube_ok = 1;
    }
    GLint sv_fb, sv_prog, sv_vao, sv_vp[4], sv_buf; GLboolean sv_blend = glIsEnabled(GL_BLEND), sv_dt = glIsEnabled(GL_DEPTH_TEST), sv_cull = glIsEnabled(GL_CULL_FACE), sv_sc = glIsEnabled(GL_SCISSOR_TEST), sv_dm;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &sv_dm);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv_fb); glGetIntegerv(GL_CURRENT_PROGRAM, &sv_prog); glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv_vao); glGetIntegerv(GL_VIEWPORT, sv_vp); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv_buf);
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; int ok = 1; uint32_t ix;
    glBindFramebuffer(GL_FRAMEBUFFER, ofbo); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    for (int e = 0; e < 2 && ok; e++) {
        const XrVector3f *ep = &vw[e].pose.position; float bx[6] = { x0, x1, y0, y1, 0.0f, 0.08f }, vp[16], qc[2], qs[2];
        if (!par_setup(ep, bx, 0.012f, vp, qc, qs)) { ok = 0; break; }
        if (XR_FAILED(xrAcquireF(bsw[e], NULL, &ix))) { ok = 0; break; }
        xrWaitF(bsw[e], &wi);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bsi[e][ix].image, 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, b_depth);
        glViewport(0, 0, BPX, BPX); glDepthMask(GL_TRUE); glClearColor(0, 0, 0, 0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
        glUseProgram(b_prog); glBindVertexArray(b_vao); glBindBuffer(GL_ARRAY_BUFFER, b_vbo); glBufferData(GL_ARRAY_BUFFER, sizeof cube, cube, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)0);
        glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)(3 * sizeof(float)));
        glUniformMatrix4fv(bu_vp, 1, GL_FALSE, vp); glUniformMatrix3fv(bu_rn, 1, GL_FALSE, RN); glUniform3fv(bu_L, 1, L); glUniform3f(bu_eye, ep->x, ep->y, ep->z);
        for (int i = 0; i < nbars; i++) {
            const xbar_t *bb = &bars[i]; float len = bb->w * bb->lvl * mpu;
            float lx = (bb->x / sc_vw - 0.5f) * panel_w, ly = (0.5f - (bb->y + bb->h) / sc_vh) * panel_h, hh = bb->h * mpv;
            for (int pass = 0; pass < 2; pass++) {
                float sx, ox = lx, lv = bb->lvl, cr = bb->rgb[0], cg = bb->rgb[1], cb = bb->rgb[2];
                if (pass == 0) { if (len < 0.003f) continue; sx = len; }
                else { if (bb->pk < 0.03f) continue; sx = 2.5f * mpu; ox = lx + bb->w * bb->pk * mpu - sx / 2; lv = bb->pk; cr = cr * 0.5f + 0.5f; cg = cg * 0.5f + 0.5f; cb = cb * 0.5f + 0.5f; }
                float rr = hh * 0.5f * 1.1f, zc = 0.002f + rr + 0.045f * lv;          /* the rod floats forward with its level */
                float RS[9] = { Rg[0] * sx, Rg[1] * sx, Rg[2] * sx, Up[0] * rr, Up[1] * rr, Up[2] * rr, N[0] * rr, N[1] * rr, N[2] * rr };
                float org[3] = { pan_x + Rg[0] * ox + N[0] * zc, panel_y + ly + hh * 0.5f + N[1] * zc, panel_z + Rg[2] * ox + N[2] * zc };
                glUniformMatrix3fv(bu_rs, 1, GL_FALSE, RS); glUniform3fv(bu_org, 1, org); glUniform3f(bu_col, cr, cg, cb);
                glDrawArrays(GL_TRIANGLES, 0, NV);
            }
        }
        glDisableVertexAttribArray(0); glDisableVertexAttribArray(1);
        glFlush(); xrReleaseF(bsw[e], NULL);
        par_quad(&q[e], bsw[e], BPX, e, qc, qs, 0.012f);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, sv_fb); glUseProgram(sv_prog); glBindVertexArray(sv_vao); glBindBuffer(GL_ARRAY_BUFFER, sv_buf); glViewport(sv_vp[0], sv_vp[1], sv_vp[2], sv_vp[3]);
    if (sv_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (sv_dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (sv_cull) glEnable(GL_CULL_FACE); if (sv_sc) glEnable(GL_SCISSOR_TEST); glDepthMask(sv_dm);
    return ok;
}


/* the voxel field: instanced cubes (the player's own colour logic), one quad per eye around the field */
static int xro_voxel(XrTime when, XrCompositionLayerQuad *q) {
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = when; li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE }; XrView vw[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } }; uint32_t nv = 0;
    if (XR_FAILED(xrLocateViewsF(ses, &li, &vs, 2, &nv, vw)) || nv != 2) return 0;
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, Up[3] = { 0, 1, 0 }, N[3] = { sa, 0, ca };
    const int NS = 10, KM = 20;
    float mpu = panel_w / sc_vw, Wm = vox_w * mpu * 0.92f, e = Wm / 64.0f;
    float lx0 = ((vox_x + vox_w * 0.04f) / sc_vw - 0.5f) * panel_w, ly0 = (0.5f - (vox_y + vox_h) / sc_vh) * panel_h + 0.06f * vox_h * (panel_h / sc_vh), lz0 = 0.02f;     /* the front-left-bottom corner of the field is at depth NS*e */
    float org[3] = { pan_x + Rg[0] * lx0 + N[0] * lz0, panel_y + ly0, panel_z + Rg[2] * lx0 + N[2] * lz0 };
    float ax[3] = { Rg[0] * e, Rg[1] * e, Rg[2] * e }, ay[3] = { 0, e, 0 }, az[3] = { N[0] * e, N[1] * e, N[2] * e };
    float cl[3] = { Wm / 2, KM * e / 2, NS * e / 2 };
    float C[3] = { org[0] + Rg[0] * cl[0] + N[0] * cl[2], org[1] + cl[1], org[2] + Rg[2] * cl[0] + N[2] * cl[2] };
    float rad = 0.5f * sqrtf(Wm * Wm + (KM * e) * (KM * e) + (NS * e) * (NS * e)) * 1.04f;
    float Lp[3] = { -0.40f, 0.70f, 0.59f }, L[3] = { Lp[0] * ca + Lp[2] * sa, Lp[1], -Lp[0] * sa + Lp[2] * ca };
    static float cube[36 * 6]; static int cube_ok;
    if (!cube_ok) {
        static const float fn[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } }; int n = 0;
        for (int f = 0; f < 6; f++) {
            const float *nn = fn[f]; int a0 = nn[0] != 0 ? 0 : (nn[1] != 0 ? 1 : 2), a1 = (a0 + 1) % 3, a2 = (a0 + 2) % 3; float sg = nn[a0];
            float cc[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }; int ix[6] = { 0, 1, 2, 0, 2, 3 };
            for (int i = 0; i < 6; i++) { float *o = cube + n * 6; o[a0] = sg > 0 ? 1.0f : 0.0f; o[a1] = cc[ix[i]][0]; o[a2] = cc[ix[i]][1]; o[3] = nn[0]; o[4] = nn[1]; o[5] = nn[2]; n++; }
        }
        cube_ok = 1;
    }
    GLint sv_fb, sv_prog, sv_vao, sv_vp[4], sv_buf; GLboolean sv_blend = glIsEnabled(GL_BLEND), sv_dt = glIsEnabled(GL_DEPTH_TEST), sv_cull = glIsEnabled(GL_CULL_FACE), sv_sc = glIsEnabled(GL_SCISSOR_TEST), sv_dm;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &sv_dm);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv_fb); glGetIntegerv(GL_CURRENT_PROGRAM, &sv_prog); glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv_vao); glGetIntegerv(GL_VIEWPORT, sv_vp); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv_buf);
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; int ok = 1; uint32_t ix;
    glBindFramebuffer(GL_FRAMEBUFFER, ofbo); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    for (int ey = 0; ey < 2 && ok; ey++) {
        const XrVector3f *ep = &vw[ey].pose.position; float bx[6] = { lx0, lx0 + Wm, ly0, ly0 + KM * e, lz0, lz0 + NS * e }, vp[16], qc[2], qs[2];
        if (!par_setup(ep, bx, 0.012f, vp, qc, qs)) { ok = 0; break; }
        if (XR_FAILED(xrAcquireF(vsw[ey], NULL, &ix))) { ok = 0; break; }
        xrWaitF(vsw[ey], &wi);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vsi[ey][ix].image, 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, v_depth);
        glViewport(0, 0, VPX, VPX); glDepthMask(GL_TRUE); glClearColor(0, 0, 0, 0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
        glUseProgram(v_prog); glBindVertexArray(v_vao); glBindBuffer(GL_ARRAY_BUFFER, v_vbo); glBufferData(GL_ARRAY_BUFFER, sizeof cube, cube, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)0);
        glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void *)(3 * sizeof(float)));
        glUniformMatrix4fv(vu_vp, 1, GL_FALSE, vp); glUniform3fv(vu_org, 1, org); glUniform3fv(vu_ax, 1, ax); glUniform3fv(vu_ay, 1, ay); glUniform3fv(vu_az, 1, az);
        glUniform1fv(vu_lv, 64, vox_lv); glUniform1i(vu_ns, NS); glUniform3fv(vu_L, 1, L); glUniform3f(vu_eye, ep->x, ep->y, ep->z);
        glUniform3fv(vu_c0, 1, vox_col); glUniform3fv(vu_c1, 1, vox_col + 3); glUniform3fv(vu_c2, 1, vox_col + 6); glUniform3fv(vu_fog, 1, vox_col + 9); glUniform3fv(vu_bg, 1, vox_col + 12);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 36, NS * 64 * 20);
        glDisableVertexAttribArray(0); glDisableVertexAttribArray(1);
        glFlush(); xrReleaseF(vsw[ey], NULL);
        par_quad(&q[ey], vsw[ey], VPX, ey, qc, qs, 0.012f);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, sv_fb); glUseProgram(sv_prog); glBindVertexArray(sv_vao); glBindBuffer(GL_ARRAY_BUFFER, sv_buf); glViewport(sv_vp[0], sv_vp[1], sv_vp[2], sv_vp[3]);
    if (sv_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (sv_dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (sv_cull) glEnable(GL_CULL_FACE); if (sv_sc) glEnable(GL_SCISSOR_TEST); glDepthMask(sv_dm);
    return ok;
}


/* one sound card: the model of the player (mesh + shader of the header card) at its place on the panel, standing out in front of it; q[0] / q[1] = left / right eye */
static int xro_card(XrTime when, int slot, XrCompositionLayerQuad *q) {
    const xcard_t *cd = &cards[slot];
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = when; li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE }; XrView vw[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } }; uint32_t nv = 0;
    if (XR_FAILED(xrLocateViewsF(ses, &li, &vs, 2, &nv, vw)) || nv != 2) return 0;
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, Up[3] = { 0, 1, 0 }, N[3] = { sa, 0, ca };
    float mpu = panel_w / sc_vw, enl = slot ? 0.84f : 1.2f;
    float lx = (cd->cx / sc_vw - 0.5f) * panel_w, ly = (0.5f - cd->cy / sc_vh) * panel_h, lz = slot ? 0.11f : 0.05f;
    float C[3] = { pan_x + Rg[0] * lx + N[0] * lz, panel_y + ly, panel_z + Rg[2] * lx + N[2] * lz };
    float sm = cd->qw * mpu * cd->fit * 0.5f * enl, rad = 0.70f * cd->qw * mpu * enl;          /* metres per model unit; bounding sphere */
    /* model -> panel (the turn and tilt of the 2D version), then panel -> world */
    float ang = cd->ang, tilt = cd->tilt, cA = cosf(ang), sA = sinf(ang), cT = cosf(tilt), sT = sinf(tilt);
    float Rc[3][3] = { { cA, sT * sA, -cT * sA }, { 0, cT, sT }, { sA, -sT * cA, cT * cA } };     /* columns of the model rotation */
    float Mw[16] = { 0 };
    for (int i = 0; i < 3; i++) { float *col = Mw + i * 4; for (int k = 0; k < 3; k++) col[k] = sm * (Rg[k] * Rc[i][0] + Up[k] * Rc[i][1] + N[k] * Rc[i][2]); }
    Mw[12] = C[0]; Mw[13] = C[1]; Mw[14] = C[2]; Mw[15] = 1;
    GLint sv_fb, sv_prog, sv_vao, sv_vp[4], sv_buf, sv_rfb, sv_dfb; GLboolean sv_blend = glIsEnabled(GL_BLEND), sv_dt = glIsEnabled(GL_DEPTH_TEST), sv_cull = glIsEnabled(GL_CULL_FACE), sv_sc = glIsEnabled(GL_SCISSOR_TEST), sv_dm;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &sv_dm);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv_fb); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &sv_rfb); glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &sv_dfb);
    glGetIntegerv(GL_CURRENT_PROGRAM, &sv_prog); glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv_vao); glGetIntegerv(GL_VIEWPORT, sv_vp); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv_buf);
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; int ok = 1; uint32_t ix;
    glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    for (int e = 0; e < 2 && ok; e++) {
        const XrVector3f *ep = &vw[e].pose.position; float f[3] = { C[0] - ep->x, C[1] - ep->y, C[2] - ep->z }, dist = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        v3norm(f); float up0[3] = { 0, 1, 0 }, r[3], u[3], b[3] = { -f[0], -f[1], -f[2] };
        v3cross(r, f, up0); if (r[0] * r[0] + r[1] * r[1] + r[2] * r[2] < 1e-6f) { r[0] = 1; r[1] = 0; r[2] = 0; } v3norm(r); v3cross(u, r, f);
        float sqd = dist * dist - rad * rad; if (sqd < 0.04f) { ok = 0; break; }
        float hf = rad / sqrtf(sqd), S = 2 * dist * hf, nr = 0.05f, fr = 30.0f;
        if (hf > 1.6f) { ok = 0; break; }
        float V[16] = { r[0], u[0], b[0], 0, r[1], u[1], b[1], 0, r[2], u[2], b[2], 0, 0, 0, 0, 1 };
        V[12] = -(r[0] * ep->x + r[1] * ep->y + r[2] * ep->z); V[13] = -(u[0] * ep->x + u[1] * ep->y + u[2] * ep->z); V[14] = -(b[0] * ep->x + b[1] * ep->y + b[2] * ep->z);
        float P[16] = { 0 }; P[0] = 1 / hf; P[5] = 1 / hf; P[10] = -(fr + nr) / (fr - nr); P[11] = -1; P[14] = -2 * fr * nr / (fr - nr);
        float mv[16], mvp[16]; mmul4(mv, V, Mw); mmul4(mvp, P, mv);
        if (XR_FAILED(xrAcquireF(csw[slot][e], NULL, &ix))) { ok = 0; break; }
        xrWaitF(csw[slot][e], &wi);
        glBindFramebuffer(GL_FRAMEBUFFER, c_msfbo); glViewport(0, 0, CPX, CPX); glDepthMask(GL_TRUE); glClearColor(0, 0, 0, 0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gfx_card_draw(mvp, mv, (gfx_mesh *)cd->board, (gfx_mesh *)cd->front, (gfx_tex *)cd->ftex, (gfx_mesh *)cd->back, (gfx_tex *)cd->btex);
        glDisable(GL_DEPTH_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, c_msfbo); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, c_resfbo);
        glBlitFramebuffer(0, 0, CPX, CPX, 0, 0, CPX, CPX, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, c_resfbo);
        glBindTexture(GL_TEXTURE_2D, csi[slot][e][ix].image); glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, CPX, CPX); glBindTexture(GL_TEXTURE_2D, 0);
        glFlush(); xrReleaseF(csw[slot][e], NULL);
        XrCompositionLayerQuad *Q = &q[e]; *Q = (XrCompositionLayerQuad){ XR_TYPE_COMPOSITION_LAYER_QUAD };
        Q->layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT; Q->space = space; Q->eyeVisibility = e ? XR_EYE_VISIBILITY_RIGHT : XR_EYE_VISIBILITY_LEFT;
        Q->subImage.swapchain = csw[slot][e]; Q->subImage.imageRect.extent.width = CPX; Q->subImage.imageRect.extent.height = CPX;
        Q->pose.orientation = mat_to_quat(r, u, b); Q->pose.position.x = C[0]; Q->pose.position.y = C[1]; Q->pose.position.z = C[2]; Q->size.width = S; Q->size.height = S;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sv_rfb); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sv_dfb); glBindFramebuffer(GL_FRAMEBUFFER, sv_fb);
    glUseProgram(sv_prog); glBindVertexArray(sv_vao); glBindBuffer(GL_ARRAY_BUFFER, sv_buf); glViewport(sv_vp[0], sv_vp[1], sv_vp[2], sv_vp[3]);
    if (sv_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (sv_dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (sv_cull) glEnable(GL_CULL_FACE); if (sv_sc) glEnable(GL_SCISSOR_TEST); glDepthMask(sv_dm);
    return ok;
}


/* the mesh of the orb (once): 3 vertex sets of 11 floats (own node, the other nodes of the face / edge, small value) */
void xr_orb_mesh(const float *v[3], const int n[3]) {
    if (!active) return;
    glGenVertexArrays(3, orb_vao); glGenBuffers(3, orb_vbo);
    for (int p = 0; p < 3; p++) {
        orb_n[p] = n[p]; glBindVertexArray(orb_vao[p]); glBindBuffer(GL_ARRAY_BUFFER, orb_vbo[p]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(11 * sizeof(float) * (size_t)n[p]), v[p], GL_STATIC_DRAW);
        for (int l = 0; l < 4; l++) { glEnableVertexAttribArray((GLuint)l); glVertexAttribPointer((GLuint)l, l < 3 ? 3 : 2, GL_FLOAT, GL_FALSE, 11 * sizeof(float), (const void *)(sizeof(float) * (l < 3 ? 3 * l : 9))); }
    }
    glBindVertexArray(0); orb_mesh_ok = 1;
}
static int xro_orb(XrTime when, XrCompositionLayerQuad *q) {
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO }; li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = when; li.space = space;
    XrViewState vs = { XR_TYPE_VIEW_STATE }; XrView vw[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } }; uint32_t nv = 0;
    if (XR_FAILED(xrLocateViewsF(ses, &li, &vs, 2, &nv, vw)) || nv != 2) return 0;
    float ca = cosf(pan_yaw), sa = sinf(pan_yaw), Rg[3] = { ca, 0, -sa }, Up[3] = { 0, 1, 0 }, N[3] = { sa, 0, ca };
    float mpu = panel_w / sc_vw * 0.845f, hr = 1.5f * orb_R * mpu;                  /* the orb is shown at 84.5 % of the 2D size: it stands in the room */
    float lx = (orb_cx / sc_vw - 0.5f) * panel_w, ly = (0.5f - orb_cy / sc_vh) * panel_h, lz = hr + 0.03f;
    float oc[3] = { pan_x + Rg[0] * lx + N[0] * lz, panel_y + ly, panel_z + Rg[2] * lx + N[2] * lz };
    GLint sv_fb, sv_prog, sv_vao, sv_vp[4], sv_buf; GLboolean sv_blend = glIsEnabled(GL_BLEND), sv_dt = glIsEnabled(GL_DEPTH_TEST), sv_cull = glIsEnabled(GL_CULL_FACE), sv_sc = glIsEnabled(GL_SCISSOR_TEST), sv_dm;
    GLint sv_sbr, sv_dbr, sv_sba, sv_dba; glGetBooleanv(GL_DEPTH_WRITEMASK, &sv_dm);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &sv_fb); glGetIntegerv(GL_CURRENT_PROGRAM, &sv_prog); glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv_vao); glGetIntegerv(GL_VIEWPORT, sv_vp); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &sv_buf);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sv_sbr); glGetIntegerv(GL_BLEND_DST_RGB, &sv_dbr); glGetIntegerv(GL_BLEND_SRC_ALPHA, &sv_sba); glGetIntegerv(GL_BLEND_DST_ALPHA, &sv_dba);
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; int ok = 1; uint32_t ix;
    glBindFramebuffer(GL_FRAMEBUFFER, ofbo); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST);
    for (int e = 0; e < 2 && ok; e++) {
        const XrVector3f *ep = &vw[e].pose.position; float bx[6] = { lx - hr, lx + hr, ly - hr, ly + hr, lz - hr, lz + hr }, vp[16], qc[2], qs[2];
        if (!par_setup(ep, bx, 0.012f, vp, qc, qs)) { ok = 0; break; }
        if (XR_FAILED(xrAcquireF(osw[e], NULL, &ix))) { ok = 0; break; }
        xrWaitF(osw[e], &wi);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, osi[e][ix].image, 0); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
        glViewport(0, 0, OPX, OPX); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND); glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
        glUseProgram(orb_prog);
        glUniformMatrix4fv(ouo_vp, 1, GL_FALSE, vp); glUniform3fv(ouo_oc, 1, oc); glUniform3fv(ouo_ax, 1, Rg); glUniform3fv(ouo_ay, 1, Up); glUniform3fv(ouo_az, 1, N);
        glUniform3f(ouo_eye, ep->x, ep->y, ep->z); glUniform4f(ouo_anim, orb_spin, orb_t, orb_beat, 0); glUniform1f(ouo_R, orb_R); glUniform1fv(ouo_bs, 64, orb_bs);
        glUniform3fv(ouo_c0, 1, orb_col); glUniform3fv(ouo_c1, 1, orb_col + 3); glUniform3fv(ouo_c2, 1, orb_col + 6); glUniform1f(ouo_mpu, mpu); glUniform1f(ouo_pxm, OPX / qs[0]);
        for (int p = 0; p < 3; p++) { glUniform1i(ouo_mode, p); glBindVertexArray(orb_vao[p]); glDrawArrays(p == 2 ? GL_POINTS : GL_TRIANGLES, 0, orb_n[p]); }
        glFlush(); xrReleaseF(osw[e], NULL);
        par_quad(&q[e], osw[e], OPX, e, qc, qs, 0.012f);
    }
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, sv_fb); glUseProgram(sv_prog); glBindVertexArray(sv_vao); glBindBuffer(GL_ARRAY_BUFFER, sv_buf); glViewport(sv_vp[0], sv_vp[1], sv_vp[2], sv_vp[3]);
    if (sv_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glBlendFuncSeparate(sv_sbr, sv_dbr, sv_sba, sv_dba);
    if (sv_dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (sv_cull) glEnable(GL_CULL_FACE); if (sv_sc) glEnable(GL_SCISSOR_TEST); glDepthMask(sv_dm);
    return ok;
}

/* called once per frame before the swap: the window's picture goes to the headset */
void xr_present(int fbw, int fbh) {
    XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
    while (xrPollEventF(inst, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            XrEventDataSessionStateChanged *e = (XrEventDataSessionStateChanged *)&ev;
            fprintf(stderr, "xr: session state %d\n", (int)e->state); state = (int)e->state;
            if (e->state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bgi = { XR_TYPE_SESSION_BEGIN_INFO }; bgi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (XR_SUCCEEDED(xrBeginSessionF(ses, &bgi))) { running = 1; set_refresh(ses, inst, xrGIPA); }
            } else if (e->state == XR_SESSION_STATE_STOPPING) { xrEndSessionF(ses); running = 0; }
            else if (e->state == XR_SESSION_STATE_EXITING || e->state == XR_SESSION_STATE_LOSS_PENDING) { running = 0; active = 0; }
        }
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
    }
    if (!running) { SDL_Delay(16); return; }          /* headset in standby: the player goes on slowly, the sound too */

    if (state < XR_SESSION_STATE_VISIBLE) {      /* not shown yet (headset in standby): the runtime slows xrWaitFrame down, so only try every 250 ms and keep the player fast */
        double tn = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
        if (tn - t_try < 0.25) { SDL_Delay(8); return; }
        t_try = tn;
    }
    XrFrameState fs = { XR_TYPE_FRAME_STATE };
    if (XR_FAILED(xrWaitFrameF(ses, NULL, &fs)) || XR_FAILED(xrBeginFrameF(ses, NULL))) return;
    { double tn2 = (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); double dt = t_prev > 0 ? tn2 - t_prev : 0.014; t_prev = tn2; if (dt > 0.1) dt = 0.1;
      if (state >= XR_SESSION_STATE_FOCUSED) controllers(fs.predictedDisplayTime, dt); }
    XrCompositionLayerQuad ql = { XR_TYPE_COMPOSITION_LAYER_QUAD };
    const XrCompositionLayerBaseHeader *layers[20]; uint32_t nl = 0;
    if (fs.shouldRender && fbw == sw && fbh == sh) {
        uint32_t ix;
        if (XR_SUCCEEDED(xrAcquireF(swap, NULL, &ix))) {
            XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; xrWaitF(swap, &wi);
            /* a copy keeps the bits as they are (the player's picture is already sRGB coded, like the sRGB texels) */
            draw_cursor(fbw, fbh);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, img[ix].image);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, sw, sh);
            glBindTexture(GL_TEXTURE_2D, 0);
            glFlush();
            xrReleaseF(swap, NULL);
            ql.space = space; ql.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            ql.subImage.swapchain = swap; ql.subImage.imageRect.extent.width = sw; ql.subImage.imageRect.extent.height = sh;
            ql.pose.orientation.y = sinf(pan_yaw / 2); ql.pose.orientation.w = cosf(pan_yaw / 2); ql.pose.position.x = pan_x; ql.pose.position.z = panel_z; ql.pose.position.y = panel_y;
            ql.size.width = panel_w; ql.size.height = panel_h;
            layers[nl++] = (const XrCompositionLayerBaseHeader *)&ql;
        }
    }

    XrCompositionLayerQuad dq[3];
    if (fs.shouldRender && d_k > 0.02f && d_mesh_ok && ofb_ok && xro_draw(fs.predictedDisplayTime, dq)) for (int i = 0; i < 3; i++) layers[nl++] = (const XrCompositionLayerBaseHeader *)&dq[i];
    XrCompositionLayerQuad bq[2];
    if (fs.shouldRender && nbars > 0 && ofb_ok && xro_bars(fs.predictedDisplayTime, bq)) for (int i = 0; i < 2; i++) layers[nl++] = (const XrCompositionLayerBaseHeader *)&bq[i];
    XrCompositionLayerQuad vq[2]; static XrCompositionLayerQuad cql[2][2];
    if (fs.shouldRender && vox_on && ofb_ok && xro_voxel(fs.predictedDisplayTime, vq)) for (int i = 0; i < 2; i++) layers[nl++] = (const XrCompositionLayerBaseHeader *)&vq[i];
    for (int sl = 0; sl < 2; sl++) {
        XrCompositionLayerQuad cq[2];
        if (fs.shouldRender && cards[sl].on && ofb_ok && xro_card(fs.predictedDisplayTime, sl, cq)) for (int i = 0; i < 2; i++) { cql[sl][i] = cq[i]; layers[nl++] = (const XrCompositionLayerBaseHeader *)&cql[sl][i]; }
    }
    XrCompositionLayerQuad oq[2];
    if (fs.shouldRender && orb_on && orb_mesh_ok && ofb_ok && xro_orb(fs.predictedDisplayTime, oq)) for (int i = 0; i < 2; i++) layers[nl++] = (const XrCompositionLayerBaseHeader *)&oq[i];
    XrFrameEndInfo fe = { XR_TYPE_FRAME_END_INFO }; fe.displayTime = fs.predictedDisplayTime; fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fe.layerCount = nl; fe.layers = nl ? layers : NULL;
    xrEndFrameF(ses, &fe);
    frames++;
    double t = (double)SDL_GetPerformanceCounter(), f = (double)SDL_GetPerformanceFrequency();
    if ((t - t_fps) / f >= 5) { fprintf(stderr, "xr: %.1f frames/s\n", frames / ((t - t_fps) / f)); frames = 0; t_fps = t; }
}
#endif
