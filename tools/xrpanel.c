/* xrpanel - OpenXR test for the Steam Frame (Linux ARM64): shows an animated test picture as a quad layer
 * 1.5 m in front of you. OpenXR through SteamVR's loader (dlopen), Vulkan only to copy the picture
 * into the swapchain (XR_KHR_vulkan_enable2). No shaders.
 * usage: xrpanel [seconds]   (default 60)
 * needs SteamVR running; set XR_RUNTIME_JSON=/opt/steamvr/steamxr_linuxarm64.json when started over ssh */
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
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
#define VK_CHECK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { fprintf(stderr, "VK FAILED %s:%d %s -> %d\n", __FILE__, __LINE__, #call, (int)r_); exit(1); } } while (0)
#define XRFN(name) PFN_##name name = 0; XR_CHECK(xrGIPA(inst, #name, (PFN_xrVoidFunction *)&name))

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(int argc, char **argv) {
    double secs = argc > 1 ? atof(argv[1]) : 60;
    void *lib = dlopen(LOADER, RTLD_NOW);
    if (!lib) { fprintf(stderr, "cannot load %s: %s\n", LOADER, dlerror()); return 1; }
    xrGIPA = (PFN_xrGetInstanceProcAddr)dlsym(lib, "xrGetInstanceProcAddr");
    PFN_xrEnumerateInstanceExtensionProperties xrEnumExt = 0;
    xrGIPA(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", (PFN_xrVoidFunction *)&xrEnumExt);
    PFN_xrCreateInstance xrCreateInstanceF = 0;
    xrGIPA(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction *)&xrCreateInstanceF);

    /* which extensions does the runtime offer? */
    uint32_t ne = 0; xrEnumExt(NULL, 0, &ne, NULL);
    XrExtensionProperties *ex = calloc(ne, sizeof *ex);
    for (uint32_t i = 0; i < ne; i++) ex[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    xrEnumExt(NULL, ne, &ne, ex);
    int have_vk2 = 0;
    printf("runtime extensions (%u):\n", ne);
    for (uint32_t i = 0; i < ne; i++) { printf("  %s\n", ex[i].extensionName); if (!strcmp(ex[i].extensionName, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) have_vk2 = 1; }
    if (!have_vk2) { fprintf(stderr, "XR_KHR_vulkan_enable2 is not offered\n"); return 1; }

    const char *exts[] = { XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME };
    XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
    strcpy(ici.applicationInfo.applicationName, "xrpanel"); ici.applicationInfo.applicationVersion = 1;
    strcpy(ici.applicationInfo.engineName, "ngplayer"); ici.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ici.enabledExtensionCount = 1; ici.enabledExtensionNames = exts;
    XR_CHECK(xrCreateInstanceF(&ici, &inst));
    XRFN(xrGetSystem); XRFN(xrGetSystemProperties); XRFN(xrGetVulkanGraphicsRequirements2KHR); XRFN(xrCreateVulkanInstanceKHR);
    XRFN(xrGetVulkanGraphicsDevice2KHR); XRFN(xrCreateVulkanDeviceKHR); XRFN(xrCreateSession); XRFN(xrDestroySession);
    XRFN(xrCreateReferenceSpace); XRFN(xrEnumerateSwapchainFormats); XRFN(xrCreateSwapchain); XRFN(xrEnumerateSwapchainImages);
    XRFN(xrPollEvent); XRFN(xrBeginSession); XRFN(xrEndSession); XRFN(xrWaitFrame); XRFN(xrBeginFrame); XRFN(xrEndFrame);
    XRFN(xrAcquireSwapchainImage); XRFN(xrWaitSwapchainImage); XRFN(xrReleaseSwapchainImage); XRFN(xrDestroyInstance);

    XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO }; sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys; XR_CHECK(xrGetSystem(inst, &sgi, &sys));
    XrSystemProperties sp = { XR_TYPE_SYSTEM_PROPERTIES }; XR_CHECK(xrGetSystemProperties(inst, sys, &sp));
    printf("system: %s\n", sp.systemName);

    XrGraphicsRequirementsVulkan2KHR req = { XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR };
    XR_CHECK(xrGetVulkanGraphicsRequirements2KHR(inst, sys, &req));
    printf("vulkan %u.%u - %u.%u\n", XR_VERSION_MAJOR(req.minApiVersionSupported), XR_VERSION_MINOR(req.minApiVersionSupported),
           XR_VERSION_MAJOR(req.maxApiVersionSupported), XR_VERSION_MINOR(req.maxApiVersionSupported));

    VkApplicationInfo vai = { VK_STRUCTURE_TYPE_APPLICATION_INFO }; vai.pApplicationName = "xrpanel"; vai.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo vici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO }; vici.pApplicationInfo = &vai;
    XrVulkanInstanceCreateInfoKHR xvi = { XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR };
    xvi.systemId = sys; xvi.pfnGetInstanceProcAddr = vkGetInstanceProcAddr; xvi.vulkanCreateInfo = &vici;
    VkInstance vki; VkResult vr;
    XR_CHECK(xrCreateVulkanInstanceKHR(inst, &xvi, &vki, &vr)); VK_CHECK(vr);

    XrVulkanGraphicsDeviceGetInfoKHR gdi = { XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR };
    gdi.systemId = sys; gdi.vulkanInstance = vki;
    VkPhysicalDevice pd; XR_CHECK(xrGetVulkanGraphicsDevice2KHR(inst, &gdi, &pd));
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp); printf("gpu: %s\n", pp.deviceName);

    uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, NULL);
    VkQueueFamilyProperties *qf = calloc(nq, sizeof *qf); vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qf);
    uint32_t qfi = 0xffffffff;
    for (uint32_t i = 0; i < nq; i++) if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qfi = i; break; }
    if (qfi == 0xffffffff) { fprintf(stderr, "no graphics queue\n"); return 1; }
    float prio = 1;
    VkDeviceQueueCreateInfo dqi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO }; dqi.queueFamilyIndex = qfi; dqi.queueCount = 1; dqi.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO }; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &dqi;
    XrVulkanDeviceCreateInfoKHR xdi = { XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR };
    xdi.systemId = sys; xdi.pfnGetInstanceProcAddr = vkGetInstanceProcAddr; xdi.vulkanPhysicalDevice = pd; xdi.vulkanCreateInfo = &dci;
    VkDevice dev; XR_CHECK(xrCreateVulkanDeviceKHR(inst, &xdi, &dev, &vr)); VK_CHECK(vr);
    VkQueue q; vkGetDeviceQueue(dev, qfi, 0, &q);

    XrGraphicsBindingVulkan2KHR gb = { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
    gb.instance = vki; gb.physicalDevice = pd; gb.device = dev; gb.queueFamilyIndex = qfi; gb.queueIndex = 0;
    XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO }; sci.next = &gb; sci.systemId = sys;
    XrSession ses; XR_CHECK(xrCreateSession(inst, &sci, &ses));

    XrReferenceSpaceCreateInfo rsi = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rsi.poseInReferenceSpace.orientation.w = 1;
    XrSpace space; XR_CHECK(xrCreateReferenceSpace(ses, &rsi, &space));

    uint32_t nf = 0; xrEnumerateSwapchainFormats(ses, 0, &nf, NULL);
    int64_t *fm = calloc(nf, sizeof *fm); xrEnumerateSwapchainFormats(ses, nf, &nf, fm);
    int64_t fmt = 0; printf("swapchain formats:");
    for (uint32_t i = 0; i < nf; i++) { printf(" %d", (int)fm[i]); if (fm[i] == VK_FORMAT_R8G8B8A8_SRGB) fmt = fm[i]; }
    if (!fmt) for (uint32_t i = 0; i < nf; i++) if (fm[i] == VK_FORMAT_R8G8B8A8_UNORM) fmt = fm[i];
    printf("\nchosen: %d\n", (int)fmt);
    if (!fmt) { fprintf(stderr, "no RGBA8 swapchain format\n"); return 1; }

    XrSwapchainCreateInfo sc = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    sc.format = fmt; sc.sampleCount = 1; sc.width = PW; sc.height = PH; sc.faceCount = 1; sc.arraySize = 1; sc.mipCount = 1;
    XrSwapchain swap; XR_CHECK(xrCreateSwapchain(ses, &sc, &swap));
    uint32_t nimg = 0; xrEnumerateSwapchainImages(swap, 0, &nimg, NULL);
    XrSwapchainImageVulkan2KHR *img = calloc(nimg, sizeof *img);
    for (uint32_t i = 0; i < nimg; i++) img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR;
    XR_CHECK(xrEnumerateSwapchainImages(swap, nimg, &nimg, (XrSwapchainImageBaseHeader *)img));
    printf("swapchain: %ux%u, %u images\n", PW, PH, nimg);

    /* staging buffer (host visible) + command buffer */
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; bi.size = (VkDeviceSize)PW * PH * 4; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buf; VK_CHECK(vkCreateBuffer(dev, &bi, NULL, &buf));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, buf, &mr);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    uint32_t mt = 0xffffffff;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((mr.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) { mt = i; break; }
    if (mt == 0xffffffff) { fprintf(stderr, "no host visible memory\n"); return 1; }
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO }; mai.allocationSize = mr.size; mai.memoryTypeIndex = mt;
    VkDeviceMemory mem; VK_CHECK(vkAllocateMemory(dev, &mai, NULL, &mem)); VK_CHECK(vkBindBufferMemory(dev, buf, mem, 0));
    unsigned char *px; VK_CHECK(vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&px));
    VkCommandPoolCreateInfo cpi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO }; cpi.queueFamilyIndex = qfi; cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool; VK_CHECK(vkCreateCommandPool(dev, &cpi, NULL, &pool));
    VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO }; cai.commandPool = pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = 1;
    VkCommandBuffer cb; VK_CHECK(vkAllocateCommandBuffers(dev, &cai, &cb));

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
            /* the test picture: gradient, a moving white bar, a frame around it */
            int bar = (int)((frame * 8) % PW);
            for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) {
                unsigned char *p = px + ((size_t)y * PW + x) * 4;
                p[0] = (unsigned char)(x * 255 / PW); p[1] = (unsigned char)(y * 255 / PH); p[2] = 120; p[3] = 255;
                if (abs(x - bar) < 6) p[0] = p[1] = p[2] = 255;
                if (x < 6 || y < 6 || x >= PW - 6 || y >= PH - 6) { p[0] = 255; p[1] = 255; p[2] = 0; }
            }
            uint32_t ix; XR_CHECK(xrAcquireSwapchainImage(swap, NULL, &ix));
            XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION; XR_CHECK(xrWaitSwapchainImage(swap, &wi));
            VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkResetCommandBuffer(cb, 0); VK_CHECK(vkBeginCommandBuffer(cb, &cbi));
            VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = img[ix].image;
            b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; b.subresourceRange.levelCount = 1; b.subresourceRange.layerCount = 1;
            b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
            VkBufferImageCopy rg = { 0 }; rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; rg.imageSubresource.layerCount = 1;
            rg.imageExtent.width = PW; rg.imageExtent.height = PH; rg.imageExtent.depth = 1;
            vkCmdCopyBufferToImage(cb, buf, img[ix].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rg);
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &b);
            VK_CHECK(vkEndCommandBuffer(cb));
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
            VK_CHECK(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE)); VK_CHECK(vkQueueWaitIdle(q));
            XR_CHECK(xrReleaseSwapchainImage(swap, NULL));

            ql.space = space; ql.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            ql.subImage.swapchain = swap; ql.subImage.imageRect.extent.width = PW; ql.subImage.imageRect.extent.height = PH;
            ql.pose.orientation.w = 1; ql.pose.position.z = -1.5f; ql.pose.position.y = 0.0f;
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
