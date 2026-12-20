/* xrpanel_gl - like xrpanel, but without Vulkan: OpenGL ES 3 draws straight into the OpenXR swapchain
 * (XR_MNDX_egl_enable + XR_KHR_opengl_es_enable), a shader paints the animated test picture.
 * usage: xrpanel_gl [seconds]   (default 60); XR_RUNTIME_JSON=/opt/steamvr/steamxr_linuxarm64.json over ssh */
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_USE_PLATFORM_EGL
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define LOADER "/opt/steamvr/bin/linuxarm64/libopenxr_loader.so"
#define PW 1024
#define PH 576

static PFN_xrGetInstanceProcAddr xrGIPA;
static XrInstance inst;
#define XR_CHECK(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) { char s_[XR_MAX_RESULT_STRING_SIZE] = "?"; if (inst) { PFN_xrResultToString f_ = 0; xrGIPA(inst, "xrResultToString", (PFN_xrVoidFunction *)&f_); if (f_) f_(inst, r_, s_); } \
    fprintf(stderr, "FAILED %s:%d %s -> %d %s\n", __FILE__, __LINE__, #call, (int)r_, s_); exit(1); } } while (0)
#define XRFN(name) PFN_##name name = 0; XR_CHECK(xrGIPA(inst, #name, (PFN_xrVoidFunction *)&name))

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static const char *VS = "#version 300 es\nvoid main(){ vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n";
static const char *FS = "#version 300 es\nprecision highp float;\nuniform vec2 res; uniform float bar; out vec4 o;\n"
    "void main(){ vec2 uv = gl_FragCoord.xy / res; vec3 c = vec3(uv.x, uv.y, 0.47);\n"
    "  if (abs(gl_FragCoord.x - bar) < 6.0) c = vec3(1.0);\n"
    "  if (gl_FragCoord.x < 6.0 || gl_FragCoord.y < 6.0 || gl_FragCoord.x > res.x - 6.0 || gl_FragCoord.y > res.y - 6.0) c = vec3(0.0, 1.0, 1.0);\n"
    "  o = vec4(c, 1.0); }\n";

static GLuint shader(GLenum t, const char *s) {
    GLuint h = glCreateShader(t); glShaderSource(h, 1, &s, NULL); glCompileShader(h);
    GLint ok = 0; glGetShaderiv(h, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[512]; glGetShaderInfoLog(h, 512, NULL, l); fprintf(stderr, "shader: %s\n", l); exit(1); }
    return h;
}

int main(int argc, char **argv) {
    double secs = argc > 1 ? atof(argv[1]) : 60;

    /* EGL + GLES context without a surface */
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint maj, min;
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &maj, &min)) { fprintf(stderr, "eglInitialize failed (0x%x)\n", eglGetError()); return 1; }
    printf("EGL %d.%d, vendor %s\nextensions: %s\n", maj, min, eglQueryString(dpy, EGL_VENDOR), eglQueryString(dpy, EGL_EXTENSIONS));
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = { EGL_SURFACE_TYPE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLConfig cfg; EGLint ncfg = 0;
    if (!eglChooseConfig(dpy, ca, &cfg, 1, &ncfg) || ncfg < 1) { fprintf(stderr, "no EGL config\n"); return 1; }
    EGLint xa[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, xa);
    if (ctx == EGL_NO_CONTEXT) { fprintf(stderr, "eglCreateContext failed (0x%x)\n", eglGetError()); return 1; }
    if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { fprintf(stderr, "eglMakeCurrent (surfaceless) failed (0x%x)\n", eglGetError()); return 1; }
    printf("GL: %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

    void *lib = dlopen(LOADER, RTLD_NOW);
    if (!lib) { fprintf(stderr, "cannot load %s: %s\n", LOADER, dlerror()); return 1; }
    xrGIPA = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
    PFN_xrCreateInstance xrCreateInstanceF = 0; xrGIPA(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&xrCreateInstanceF);

    const char *exts[] = { XR_MNDX_EGL_ENABLE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME };
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "xrpanel_gl"); ici.applicationInfo.applicationVersion = 1;
    strcpy(ici.applicationInfo.engineName, "ngplayer"); ici.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ici.enabledExtensionCount = 2; ici.enabledExtensionNames = exts;
    XR_CHECK(xrCreateInstanceF(&ici, &inst));
    XRFN(xrGetSystem); XRFN(xrGetOpenGLESGraphicsRequirementsKHR); XRFN(xrCreateSession); XRFN(xrDestroySession);
    XRFN(xrCreateReferenceSpace); XRFN(xrEnumerateSwapchainFormats); XRFN(xrCreateSwapchain); XRFN(xrEnumerateSwapchainImages);
    XRFN(xrPollEvent); XRFN(xrBeginSession); XRFN(xrEndSession); XRFN(xrWaitFrame); XRFN(xrBeginFrame); XRFN(xrEndFrame);
    XRFN(xrAcquireSwapchainImage); XRFN(xrWaitSwapchainImage); XRFN(xrReleaseSwapchainImage); XRFN(xrDestroyInstance);

    XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO }; sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys; XR_CHECK(xrGetSystem(inst, &sgi, &sys));
    XrGraphicsRequirementsOpenGLESKHR req = { XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR };
    XR_CHECK(xrGetOpenGLESGraphicsRequirementsKHR(inst, sys, &req));
    printf("GLES %u.%u - %u.%u\n", XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
           XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));

    XrGraphicsBindingEGLMNDX gb = { XR_TYPE_GRAPHICS_BINDING_EGL_MNDX };
    gb.getProcAddress = eglGetProcAddress; gb.display = dpy; gb.config = cfg; gb.context = ctx;
    XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO }; sci.next = &gb; sci.systemId = sys;
    XrSession ses; XR_CHECK(xrCreateSession(inst, &sci, &ses));
    printf("session created with the EGL binding\n");

    XrReferenceSpaceCreateInfo rsi = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rsi.poseInReferenceSpace.orientation.w = 1;
    XrSpace space; XR_CHECK(xrCreateReferenceSpace(ses, &rsi, &space));

    uint32_t nf = 0; xrEnumerateSwapchainFormats(ses, 0, &nf, NULL);
    int64_t *fm = calloc(nf, sizeof *fm); xrEnumerateSwapchainFormats(ses, nf, &nf, fm);
    int64_t fmt = 0; printf("swapchain formats:");
    for (uint32_t i = 0; i < nf; i++) { printf(" 0x%x", (int)fm[i]); if (fm[i] == GL_SRGB8_ALPHA8) fmt = fm[i]; }
    if (!fmt) for (uint32_t i = 0; i < nf; i++) if (fm[i] == GL_RGBA8) fmt = fm[i];
    printf("\nchosen: 0x%x\n", (int)fmt);
    if (!fmt) { fprintf(stderr, "no RGBA8 swapchain format\n"); return 1; }
    XrSwapchainCreateInfo sc = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sc.format = fmt; sc.sampleCount = 1; sc.width = PW; sc.height = PH; sc.faceCount = 1; sc.arraySize = 1; sc.mipCount = 1;
    XrSwapchain swap; XR_CHECK(xrCreateSwapchain(ses, &sc, &swap));
    uint32_t nimg = 0; xrEnumerateSwapchainImages(swap, 0, &nimg, NULL);
    XrSwapchainImageOpenGLESKHR *img = calloc(nimg, sizeof *img);
    for (uint32_t i = 0; i < nimg; i++) img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    XR_CHECK(xrEnumerateSwapchainImages(swap, nimg, &nimg, (XrSwapchainImageBaseHeader *)img));
    printf("swapchain: %ux%u, %u images\n", PW, PH, nimg);

    GLuint prog = glCreateProgram(); glAttachShader(prog, shader(GL_VERTEX_SHADER, VS)); glAttachShader(prog, shader(GL_FRAGMENT_SHADER, FS));
    glLinkProgram(prog); GLuint vao, fbo; glGenVertexArrays(1, &vao); glGenFramebuffers(1, &fbo);
    GLint u_res = glGetUniformLocation(prog, "res"), u_bar = glGetUniformLocation(prog, "bar");

    int running = 0, quit = 0; unsigned frame = 0; double t0 = now(), tlast = t0; unsigned fcount = 0;
    while (!quit && now() - t0 < secs) {
        XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
        while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                XrEventDataSessionStateChanged *e = (XrEventDataSessionStateChanged *)&ev;
                printf("session state %d\n", (int)e->state);
                if (e->state == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo bgi = { XR_TYPE_SESSION_BEGIN_INFO }; bgi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XR_CHECK(xrBeginSession(ses, &bgi)); running = 1;
                } else if (e->state == XR_SESSION_STATE_STOPPING) { xrEndSession(ses); running = 0; }
                else if (e->state == XR_SESSION_STATE_EXITING || e->state == XR_SESSION_STATE_LOSS_PENDING) quit = 1;
            }
            ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        }
        if (!running) { usleep(10000); continue; }

        XrFrameState fs = { XR_TYPE_FRAME_STATE }; XR_CHECK(xrWaitFrame(ses, NULL, &fs));
        XR_CHECK(xrBeginFrame(ses, NULL));
        XrCompositionLayerQuad ql = { XR_TYPE_COMPOSITION_LAYER_QUAD };
        const XrCompositionLayerBaseHeader *layers[1]; uint32_t nl = 0;
        if (fs.shouldRender) {
            uint32_t ix; XR_CHECK(xrAcquireSwapchainImage(swap, NULL, &ix));
            XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; XR_CHECK(xrWaitSwapchainImage(swap, &wi));
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, img[ix].image, 0);
            glViewport(0, 0, PW, PH);
            glUseProgram(prog); glUniform2f(u_res, PW, PH); glUniform1f(u_bar, (float)((frame * 8) % PW));
            glBindVertexArray(vao); glDrawArrays(GL_TRIANGLES, 0, 3);
            glFlush();
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            XR_CHECK(xrReleaseSwapchainImage(swap, NULL));
            ql.space = space; ql.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            ql.subImage.swapchain = swap; ql.subImage.imageRect.extent.width = PW; ql.subImage.imageRect.extent.height = PH;
            ql.pose.orientation.w = 1; ql.pose.position.z = -1.5f;
            ql.size.width = 1.6f; ql.size.height = 0.9f;
            layers[nl++] = (const XrCompositionLayerBaseHeader *)&ql;
            frame++; fcount++;
        }
        XrFrameEndInfo fe = { XR_TYPE_FRAME_END_INFO }; fe.displayTime = fs.predictedDisplayTime; fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        fe.layerCount = nl; fe.layers = nl ? layers : NULL;
        XR_CHECK(xrEndFrame(ses, &fe));
        double t = now(); if (t - tlast >= 2) { printf("%.1f fps (%u frames)\n", fcount / (t - tlast), frame); fflush(stdout); tlast = t; fcount = 0; }
    }
    printf("done, %u frames\n", frame);
    xrDestroySession(ses); xrDestroyInstance(inst);
    return 0;
}
