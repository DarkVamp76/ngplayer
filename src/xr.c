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
#include "xr.h"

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

static PFN_xrPollEvent xrPollEventF;
static PFN_xrBeginSession xrBeginSessionF;
static PFN_xrEndSession xrEndSessionF;
static PFN_xrWaitFrame xrWaitFrameF;
static PFN_xrBeginFrame xrBeginFrameF;
static PFN_xrEndFrame xrEndFrameF;
static PFN_xrAcquireSwapchainImage xrAcquireF;
static PFN_xrWaitSwapchainImage xrWaitF;
static PFN_xrReleaseSwapchainImage xrReleaseF;

#define XL(name) do { if (XR_FAILED(xrGIPA(inst, #name, (PFN_xrVoidFunction *)&name##F))) { fprintf(stderr, "xr: %s missing\n", #name); return -1; } } while (0)
#define XC(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) { fprintf(stderr, "xr: %s failed (%d)\n", #call, (int)r_); return -1; } } while (0)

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
    const char *exts[] = { XR_MNDX_EGL_ENABLE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME };
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "ngPlayer"); ici.applicationInfo.applicationVersion = 1;
    strcpy(ici.applicationInfo.engineName, "ngplayer"); ici.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ici.enabledExtensionCount = 2; ici.enabledExtensionNames = exts;
    XC(xrCreateInstanceF(&ici, &inst));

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

    panel_h = panel_w * (float)h / (float)w;
    active = 1; t_fps = SDL_GetPerformanceCounter();
    fprintf(stderr, "xr: VR mode on, panel %dx%d, %u swapchain images\n", w, h, n);
    return 0;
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
                if (XR_SUCCEEDED(xrBeginSessionF(ses, &bgi))) running = 1;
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
    XrCompositionLayerQuad ql = { XR_TYPE_COMPOSITION_LAYER_QUAD };
    const XrCompositionLayerBaseHeader *layers[1]; uint32_t nl = 0;
    if (fs.shouldRender && fbw == sw && fbh == sh) {
        uint32_t ix;
        if (XR_SUCCEEDED(xrAcquireF(swap, NULL, &ix))) {
            XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; xrWaitF(swap, &wi);
            /* a copy keeps the bits as they are (the player's picture is already sRGB coded, like the sRGB texels) */
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindTexture(GL_TEXTURE_2D, img[ix].image);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, sw, sh);
            glBindTexture(GL_TEXTURE_2D, 0);
            glFlush();
            xrReleaseF(swap, NULL);
            ql.space = space; ql.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            ql.subImage.swapchain = swap; ql.subImage.imageRect.extent.width = sw; ql.subImage.imageRect.extent.height = sh;
            ql.pose.orientation.w = 1; ql.pose.position.z = panel_z; ql.pose.position.y = panel_y;
            ql.size.width = panel_w; ql.size.height = panel_h;
            layers[nl++] = (const XrCompositionLayerBaseHeader *)&ql;
        }
    }
    XrFrameEndInfo fe = { XR_TYPE_FRAME_END_INFO }; fe.displayTime = fs.predictedDisplayTime; fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fe.layerCount = nl; fe.layers = nl ? layers : NULL;
    xrEndFrameF(ses, &fe);
    frames++;
    double t = (double)SDL_GetPerformanceCounter(), f = (double)SDL_GetPerformanceFrequency();
    if ((t - t_fps) / f >= 5) { fprintf(stderr, "xr: %.1f frames/s\n", frames / ((t - t_fps) / f)); frames = 0; t_fps = t; }
}
#endif
