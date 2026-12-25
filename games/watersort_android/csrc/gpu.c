/*
 * The engine's wgpu shim only links into desktop builds, so compile it here and
 * add the one thing it lacks: a surface made from an ANativeWindow.
 */
#ifdef __ANDROID__
#include <time.h>

/* Blood builds for Android API 28; bionic only has timespec_get from 29. */
#define timespec_get wsa_timespec_get
static int wsa_timespec_get(struct timespec *ts, int base) {
    return clock_gettime(CLOCK_REALTIME, ts) == 0 ? base : 0;
}

#include "../../../engine/pkg/gpu_native/csrc/gpu_native_shim.c"
#include "wsa.h"
#ifdef WSA_TV
#include "bgn_protos.h"
#endif

uint32_t wsa_gpu_attach(uint64_t dev_h, ANativeWindow *window, uint32_t width, uint32_t height) {
    BgnDevice *d = (BgnDevice *)(uintptr_t)dev_h;
    if (!d || !window || width == 0 || height == 0) return 0;

    BgnSurfaceSlot *slot = &d->surfaces[0];
    bgn_release_surface_slot(slot);
    d->active_surface = 0u;

    WGPUSurfaceSourceAndroidNativeWindow source = WGPU_SURFACE_SOURCE_ANDROID_NATIVE_WINDOW_INIT;
    source.window = window;
    WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
    desc.nextInChain = &source.chain;
    slot->surface = wgpuInstanceCreateSurface(d->instance, &desc);
    if (!slot->surface) return 0;

    /* Format codes: 0 = RGBA8, 1 = BGRA8. The shader writes sRGB values itself. */
    uint32_t format = 0u;
    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    if (wgpuSurfaceGetCapabilities(slot->surface, d->adapter, &caps) == WGPUStatus_Success) {
        format = 1u;
        for (size_t i = 0; i < caps.formatCount; ++i) {
            if (caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) format = 0u;
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
    }
    return bgn_configure_surface(dev_h, width, height, format, 1u);
}

void wsa_gpu_detach(uint64_t dev_h) {
    bgn_detach_surface(dev_h, 0u);
}
#endif
