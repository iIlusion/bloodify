// WebGPU (wgpu-native, on Vulkan) for `linux.blood`: two pictures take turns, and a third is what the screen shows. The window
// has a device of its own and takes no texture of another, so the third is read back as bytes.
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

#define HEARD (8832 * 4)
#define PARAMS 4096
#define MOST_SIDE 16384u
#define LEVELS 15
#define LET_GO(kind, x) do { if (x) { wgpu##kind##Release(x); (x) = NULL; } } while (0)

// The last picture in another size.
static const char AGAIN[] =
    "@group(0) @binding(0) var picture: texture_2d<f32>;\n"
    "@group(0) @binding(1) var smooth_: sampler;\n"
    "@group(0) @binding(2) var<uniform> size: vec4f;\n"
    "@vertex fn again_vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
    "  return vec4f(vec2f(f32((i << 1u) & 2u), f32(i & 2u)) * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n"
    "@fragment fn again_fs(@builtin(position) pos: vec4f) -> @location(0) vec4f { return textureSampleLevel(picture, smooth_, pos.xy / size.xy, 0.0); }\n";

// ---- the chip, kept from one stage to the next: to ask for it takes a while
typedef struct {
    int refs;
    uint32_t serial, most;
    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUSampler smooth;
    WGPUBindGroupLayout given;
    WGPUPipelineLayout layout;
    WGPURenderPipeline show, half, again;
    bool clock;    // it can tell when its work began and ended
    double period; // nanoseconds in one tick of that
} Chip;

typedef struct {
    Chip *c;
    uint32_t w, h, levels, row;
    WGPURenderPipeline look;
    WGPUBuffer frame, params, heard, count, back, ticks, told;
    WGPUTexture picture[2], out;
    WGPUTextureView see[2], level[2][LEVELS], onto_out;
    WGPUBindGroup from[2], shows[2], halves[2][LEVELS];
    WGPUQuerySet clock;
    int last;
    atomic_int mapped, failed;
} Stage;

typedef struct { bool bad; char text[1024]; } Fault;

static _Thread_local Chip *g_chip;
static atomic_uint g_serial, g_lost;

static WGPUStringView words(const char *s) { return (WGPUStringView){s, strlen(s)}; }
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
void vl_nap(uint32_t us) {
    struct timespec t = {us / 1000000u, (long)(us % 1000000u) * 1000};
    nanosleep(&t, NULL);
}
static uint64_t tell(uint8_t *why, size_t cap, const char *what) {
    int n = snprintf((char *)why, cap, "%s", what);
    return n < 0 || !cap ? 0 : (uint64_t)n < cap ? (uint64_t)n : cap - 1;
}

static void on_adapter(WGPURequestAdapterStatus st, WGPUAdapter a, WGPUStringView m, void *out, void *u) {
    (void)m; (void)u;
    if (st == WGPURequestAdapterStatus_Success) *(WGPUAdapter *)out = a; else if (a) wgpuAdapterRelease(a);
}
static void on_device(WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView m, void *out, void *u) {
    (void)m; (void)u;
    if (st == WGPURequestDeviceStatus_Success) *(WGPUDevice *)out = d; else if (d) wgpuDeviceRelease(d);
}
// The number of the device and not its place: this may come when that is gone.
static void on_lost(WGPUDevice const *d, WGPUDeviceLostReason why, WGPUStringView m, void *serial, void *u) {
    (void)d; (void)m; (void)u;
    if (why != WGPUDeviceLostReason_Destroyed) atomic_store(&g_lost, (uint32_t)(uintptr_t)serial);
}
// Without this one an error would end the program.
static void on_error(WGPUDevice const *d, WGPUErrorType t, WGPUStringView m, void *u1, void *u2) {
    (void)d; (void)u1; (void)u2;
    fprintf(stderr, "visuals: WebGPU error %d: %.*s\n", (int)t, m.data ? (int)m.length : 0, m.data ? m.data : "");
}
static void on_scope(WGPUPopErrorScopeStatus st, WGPUErrorType t, WGPUStringView m, void *out, void *u) {
    (void)u;
    Fault *f = out;
    if ((st == WGPUPopErrorScopeStatus_Success && t == WGPUErrorType_NoError) || f->bad) return;
    f->bad = true;
    snprintf(f->text, sizeof f->text, "%.*s", m.data ? (int)m.length : 0, m.data ? m.data : "");
}
static void watch(Chip *c) {
    wgpuDevicePushErrorScope(c->device, WGPUErrorFilter_Validation);
    wgpuDevicePushErrorScope(c->device, WGPUErrorFilter_OutOfMemory);
}
static bool fine(Chip *c, Fault *f) {
    WGPUPopErrorScopeCallbackInfo i = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
    i.mode = WGPUCallbackMode_AllowSpontaneous;
    i.callback = on_scope;
    i.userdata1 = f;
    wgpuDevicePopErrorScope(c->device, i);
    wgpuDevicePopErrorScope(c->device, i);
    return !f->bad;
}

static WGPURenderPipeline pipeline(Chip *c, WGPUPipelineLayout layout, const char *text, size_t n, const char *vs, const char *fs, WGPUTextureFormat format, Fault *f) {
    watch(c);
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = (WGPUStringView){text, n};
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &source.chain;
    WGPUShaderModule m = wgpuDeviceCreateShaderModule(c->device, &md);
    if (!fine(c, f) || !m) { LET_GO(ShaderModule, m); return NULL; }
    watch(c);
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = format;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = m;
    fragment.entryPoint = words(fs);
    fragment.targetCount = 1;
    fragment.targets = &target;
    WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    d.layout = layout;
    d.vertex.module = m;
    d.vertex.entryPoint = words(vs);
    d.fragment = &fragment;
    WGPURenderPipeline p = wgpuDeviceCreateRenderPipeline(c->device, &d);
    if (!fine(c, f)) LET_GO(RenderPipeline, p);
    wgpuShaderModuleRelease(m);
    return p;
}

static void drop_chip(Chip *c) {
    if (!c || --c->refs > 0) return;
    LET_GO(RenderPipeline, c->show); LET_GO(RenderPipeline, c->half); LET_GO(RenderPipeline, c->again);
    LET_GO(PipelineLayout, c->layout); LET_GO(BindGroupLayout, c->given); LET_GO(Sampler, c->smooth);
    LET_GO(Queue, c->queue); LET_GO(Device, c->device); LET_GO(Adapter, c->adapter); LET_GO(Instance, c->instance);
    free(c);
}
static bool gone(const Chip *c) { return atomic_load(&g_lost) == c->serial; }

static bool set_up_chip(Chip *c, const char *show, size_t n, Fault *f) {
    WGPUInstanceDescriptor id = WGPU_INSTANCE_DESCRIPTOR_INIT;
    if (!(c->instance = wgpuCreateInstance(&id))) return false;
    WGPURequestAdapterOptions ao = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    ao.backendType = WGPUBackendType_Vulkan;
    WGPURequestAdapterCallbackInfo ac = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    ac.mode = WGPUCallbackMode_AllowSpontaneous;
    ac.callback = on_adapter;
    ac.userdata1 = &c->adapter;
    // wgpu-native answers both of these before it returns.
    wgpuInstanceRequestAdapter(c->instance, &ao, ac);
    if (!c->adapter) return false;

    WGPULimits has = WGPU_LIMITS_INIT, want = WGPU_LIMITS_INIT;
    if (wgpuAdapterGetLimits(c->adapter, &has) != WGPUStatus_Success) return false;
    c->most = want.maxTextureDimension2D = has.maxTextureDimension2D < MOST_SIDE ? has.maxTextureDimension2D : MOST_SIDE;
    WGPUFeatureName clock = WGPUFeatureName_TimestampQuery;
    c->clock = wgpuAdapterHasFeature(c->adapter, clock);
    WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT;
    dd.requiredLimits = &want;
    dd.requiredFeatureCount = c->clock ? 1 : 0;
    dd.requiredFeatures = &clock;
    c->serial = atomic_fetch_add(&g_serial, 1) + 1;
    dd.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    dd.deviceLostCallbackInfo.callback = on_lost;
    dd.deviceLostCallbackInfo.userdata1 = (void *)(uintptr_t)c->serial;
    dd.uncapturedErrorCallbackInfo.callback = on_error;
    WGPURequestDeviceCallbackInfo dc = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    dc.mode = WGPUCallbackMode_AllowSpontaneous;
    dc.callback = on_device;
    dc.userdata1 = &c->device;
    wgpuAdapterRequestDevice(c->adapter, &dd, dc);
    if (!c->device || !(c->queue = wgpuDeviceGetQueue(c->device))) return false;
    if (c->clock) c->period = (double)wgpuQueueGetTimestampPeriod(c->queue);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.addressModeU = sd.addressModeV = sd.addressModeW = WGPUAddressMode_ClampToEdge;
    sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
    sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
    c->smooth = wgpuDeviceCreateSampler(c->device, &sd);

    // Said here and not left to WebGPU, so that what a visual is given fits every other one too.
    WGPUBindGroupLayoutEntry e[5];
    for (uint32_t i = 0; i < 5; i++) {
        e[i] = (WGPUBindGroupLayoutEntry)WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e[i].binding = i;
        e[i].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
        if (i < 3) e[i].buffer.type = WGPUBufferBindingType_Uniform;
    }
    e[3].texture.sampleType = WGPUTextureSampleType_Float;
    e[3].texture.viewDimension = WGPUTextureViewDimension_2D;
    e[4].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor bd = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    bd.entryCount = 5;
    bd.entries = e;
    c->given = wgpuDeviceCreateBindGroupLayout(c->device, &bd);
    WGPUPipelineLayoutDescriptor ld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    ld.bindGroupLayoutCount = 1;
    ld.bindGroupLayouts = &c->given;
    c->layout = wgpuDeviceCreatePipelineLayout(c->device, &ld);

    c->show = pipeline(c, NULL, show, n, "show_vs", "show_fs", WGPUTextureFormat_RGBA8Unorm, f);
    if (c->show) c->half = pipeline(c, NULL, show, n, "show_vs", "half_fs", WGPUTextureFormat_RGBA16Float, f);
    if (c->half) c->again = pipeline(c, NULL, AGAIN, sizeof AGAIN - 1, "again_vs", "again_fs", WGPUTextureFormat_RGBA16Float, f);
    return c->again && c->smooth && c->layout;
}
static Chip *take_chip(const char *show, size_t n, Fault *f) {
    if (g_chip && gone(g_chip)) { drop_chip(g_chip); g_chip = NULL; }
    if (!g_chip) {
        Chip *c = calloc(1, sizeof *c);
        if (!c) return NULL;
        c->refs = 1;
        if (!set_up_chip(c, show, n, f)) { drop_chip(c); return NULL; }
        g_chip = c;
    }
    g_chip->refs++;
    return g_chip;
}
// Nobody looks any more: the chip is let go.
void vl_rest(void) { drop_chip(g_chip); g_chip = NULL; }

// ---- pictures as bytes, which go from the visuals' thread to the window's
typedef struct { pthread_mutex_t lock; uint32_t w, h; uint8_t data[]; } Sheet;
uint64_t vl_sheet_new(uint64_t w, uint64_t h) {
    Sheet *s = w && h && w <= MOST_SIDE && h <= MOST_SIDE ? calloc(1, sizeof *s + w * h * 4) : NULL;
    if (s) { pthread_mutex_init(&s->lock, NULL); s->w = (uint32_t)w; s->h = (uint32_t)h; }
    return (uint64_t)(uintptr_t)s;
}
void vl_sheet_free(uint64_t t) {
    Sheet *s = (Sheet *)(uintptr_t)t;
    if (!s) return;
    pthread_mutex_destroy(&s->lock);
    free(s);
}
// Copies it when it is as large as `out`, and answers 1.
int32_t vl_sheet_read(uint64_t t, uint8_t *out, size_t n) {
    Sheet *s = (Sheet *)(uintptr_t)t;
    if (!s || n != (size_t)s->w * s->h * 4) return 0;
    pthread_mutex_lock(&s->lock);
    memcpy(out, s->data, n);
    pthread_mutex_unlock(&s->lock);
    return 1;
}

// ---- a stage
void vl_close(uint64_t h) {
    Stage *s = (Stage *)(uintptr_t)h;
    if (!s) return;
    for (int i = 0; i < 2; i++) {
        LET_GO(BindGroup, s->from[i]); LET_GO(BindGroup, s->shows[i]);
        for (int k = 0; k < LEVELS; k++) { LET_GO(BindGroup, s->halves[i][k]); LET_GO(TextureView, s->level[i][k]); }
        LET_GO(TextureView, s->see[i]);
        LET_GO(Texture, s->picture[i]);
    }
    LET_GO(TextureView, s->onto_out); LET_GO(Texture, s->out);
    LET_GO(Buffer, s->frame); LET_GO(Buffer, s->params); LET_GO(Buffer, s->heard); LET_GO(Buffer, s->count);
    LET_GO(Buffer, s->back); LET_GO(Buffer, s->ticks); LET_GO(Buffer, s->told);
    LET_GO(QuerySet, s->clock); LET_GO(RenderPipeline, s->look);
    // What is let go stays in memory until the device is asked.
    if (s->c && !gone(s->c)) wgpuDevicePoll(s->c->device, false, NULL);
    drop_chip(s->c);
    free(s);
}

static WGPUBuffer buffer(Chip *c, uint64_t size, WGPUBufferUsage usage) {
    WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
    d.size = size;
    d.usage = usage;
    return wgpuDeviceCreateBuffer(c->device, &d);
}
static WGPUBindGroupEntry holds(uint32_t i, WGPUBuffer b, uint64_t size) {
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = i; e.buffer = b; e.size = size;
    return e;
}
static WGPUBindGroupEntry looks_at(uint32_t i, WGPUTextureView v) {
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = i; e.textureView = v;
    return e;
}
static WGPUBindGroupEntry smooth(uint32_t i, Chip *c) {
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = i; e.sampler = c->smooth;
    return e;
}
static WGPUBindGroup group(Chip *c, WGPUBindGroupLayout l, const WGPUBindGroupEntry *e, size_t n) {
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = l; d.entries = e; d.entryCount = n;
    return wgpuDeviceCreateBindGroup(c->device, &d);
}

static bool set_up(Stage *s, Fault *f) {
    Chip *c = s->c;
    if (s->w > c->most || s->h > c->most) { snprintf(f->text, sizeof f->text, "this GPU draws %u pixels a side at most", c->most); return false; }
    for (uint32_t m = s->w > s->h ? s->w : s->h; m; m >>= 1) s->levels++;
    s->row = (s->w * 4 + 255) / 256 * 256;
    watch(c);
    WGPUTextureDescriptor t = WGPU_TEXTURE_DESCRIPTOR_INIT;
    t.size = (WGPUExtent3D){s->w, s->h, 1};
    t.format = WGPUTextureFormat_RGBA16Float;
    t.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment;
    t.mipLevelCount = s->levels;
    // A new texture is all 0, and so is its alpha: a visual's memory starts there.
    for (int i = 0; i < 2; i++) {
        s->picture[i] = wgpuDeviceCreateTexture(c->device, &t);
        s->see[i] = wgpuTextureCreateView(s->picture[i], NULL);
        for (uint32_t k = 0; k < s->levels; k++) {
            WGPUTextureViewDescriptor v = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
            v.baseMipLevel = k;
            v.mipLevelCount = 1;
            s->level[i][k] = wgpuTextureCreateView(s->picture[i], &v);
        }
    }
    t.format = WGPUTextureFormat_RGBA8Unorm;
    t.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
    t.mipLevelCount = 1;
    s->out = wgpuDeviceCreateTexture(c->device, &t);
    s->onto_out = wgpuTextureCreateView(s->out, NULL);

    const WGPUBufferUsage given = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, read = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    s->frame = buffer(c, 32, given);
    s->params = buffer(c, PARAMS, given);
    s->heard = buffer(c, HEARD, given);
    s->count = buffer(c, 16, given);
    s->back = buffer(c, (uint64_t)s->row * s->h, read);
    if (c->clock) {
        WGPUQuerySetDescriptor q = WGPU_QUERY_SET_DESCRIPTOR_INIT;
        q.type = WGPUQueryType_Timestamp;
        q.count = 2;
        s->clock = wgpuDeviceCreateQuerySet(c->device, &q);
        s->ticks = buffer(c, 16, WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc);
        s->told = buffer(c, 16, read);
    }
    WGPUBindGroupLayout shows = wgpuRenderPipelineGetBindGroupLayout(c->show, 0), halves = wgpuRenderPipelineGetBindGroupLayout(c->half, 0);
    for (int i = 0; i < 2; i++) {
        WGPUBindGroupEntry a[5] = {holds(0, s->frame, 32), holds(1, s->params, PARAMS), holds(2, s->heard, HEARD), looks_at(3, s->see[1 - i]), smooth(4, c)};
        s->from[i] = group(c, c->given, a, 5);
        WGPUBindGroupEntry b[3] = {looks_at(0, s->level[i][0]), smooth(1, c), holds(2, s->count, 16)};
        s->shows[i] = group(c, shows, b, 3);
        for (uint32_t k = 0; k + 1 < s->levels; k++) {
            WGPUBindGroupEntry e[2] = {looks_at(0, s->level[i][k]), smooth(1, c)};
            s->halves[i][k] = group(c, halves, e, 2);
        }
    }
    wgpuBindGroupLayoutRelease(shows);
    wgpuBindGroupLayoutRelease(halves);
    return fine(c, f);
}

static Stage *open_on(Chip *c, uint64_t w, uint64_t h, Fault *f) {
    Stage *s = calloc(1, sizeof *s);
    if (!s) { drop_chip(c); return NULL; }
    s->c = c;
    s->w = (uint32_t)w;
    s->h = (uint32_t)h;
    if (set_up(s, f)) return s;
    vl_close((uint64_t)(uintptr_t)s);
    return NULL;
}
// `show`: `visuals.SHOW_WGSL`. 0 and why, when it can not be.
uint64_t vl_open(uint64_t w, uint64_t h, const uint8_t *show, size_t len, uint8_t *why, size_t cap, uint64_t *n) {
    Fault f = {0};
    Chip *c = take_chip((const char *)show, len, &f);
    Stage *s = c ? open_on(c, w, h, &f) : NULL;
    if (!s) *n = tell(why, cap, f.text[0] ? f.text : "no GPU to draw on: the visuals need Vulkan");
    return (uint64_t)(uintptr_t)s;
}

// ---- drawing
// `cut`: x, y, w, h, or NULL for all of it. The clock runs from the first pass of some to the last.
static void draw(Stage *s, WGPUCommandEncoder e, WGPURenderPipeline p, WGPUBindGroup g, WGPUTextureView onto, bool keep, const uint32_t *cut, bool first, bool last) {
    WGPURenderPassColorAttachment a = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    a.view = onto;
    a.loadOp = keep ? WGPULoadOp_Load : WGPULoadOp_Clear;
    a.storeOp = WGPUStoreOp_Store;
    WGPUPassTimestampWrites t = WGPU_PASS_TIMESTAMP_WRITES_INIT;
    t.querySet = s->clock;
    t.beginningOfPassWriteIndex = first ? 0 : WGPU_QUERY_SET_INDEX_UNDEFINED;
    t.endOfPassWriteIndex = last ? 1 : WGPU_QUERY_SET_INDEX_UNDEFINED;
    WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    d.colorAttachmentCount = 1;
    d.colorAttachments = &a;
    if (s->clock && (first || last)) d.timestampWrites = &t;
    WGPURenderPassEncoder r = wgpuCommandEncoderBeginRenderPass(e, &d);
    wgpuRenderPassEncoderSetPipeline(r, p);
    wgpuRenderPassEncoderSetBindGroup(r, 0, g, 0, NULL);
    if (cut) wgpuRenderPassEncoderSetScissorRect(r, cut[0], cut[1], cut[2], cut[3]);
    wgpuRenderPassEncoderDraw(r, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(r);
    wgpuRenderPassEncoderRelease(r);
}
static void on_map(WGPUMapAsyncStatus st, WGPUStringView m, void *stage, void *u) {
    (void)m; (void)u;
    Stage *s = stage;
    if (st != WGPUMapAsyncStatus_Success) atomic_store(&s->failed, 1);
    atomic_fetch_add(&s->mapped, 1);
}
static void ask(Stage *s, WGPUBuffer b, size_t size) {
    WGPUBufferMapCallbackInfo i = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    i.mode = WGPUCallbackMode_AllowSpontaneous;
    i.callback = on_map;
    i.userdata1 = s;
    wgpuBufferMapAsync(b, WGPUMapMode_Read, 0, size, i);
}
static bool answered(Stage *s, int many) {
    double began = now();
    while (atomic_load(&s->mapped) < many) {
        if (gone(s->c) || now() - began > 5) return false;
        wgpuDevicePoll(s->c->device, true, NULL);
    }
    return !atomic_load(&s->failed) && !gone(s->c);
}
// Hands the work over and waits. Answers the seconds the GPU took, below 0 when it is gone. With `pixels`, `back` is mapped then.
static double finish(Stage *s, WGPUCommandEncoder e, bool pixels) {
    if (s->clock) {
        wgpuCommandEncoderResolveQuerySet(e, s->clock, 0, 2, s->ticks, 0);
        wgpuCommandEncoderCopyBufferToBuffer(e, s->ticks, 0, s->told, 0, 16);
    }
    WGPUCommandBuffer b = wgpuCommandEncoderFinish(e, NULL);
    wgpuCommandEncoderRelease(e);
    if (!b || gone(s->c)) { LET_GO(CommandBuffer, b); return -1; }
    double began = now(), took = 0;
    wgpuQueueSubmit(s->c->queue, 1, &b);
    wgpuCommandBufferRelease(b);
    atomic_store(&s->mapped, 0);
    atomic_store(&s->failed, 0);
    int many = 0;
    if (s->clock) { ask(s, s->told, 16); many++; }
    if (pixels) { ask(s, s->back, (size_t)s->row * s->h); many++; }
    if (many) { if (!answered(s, many)) return -1; } else wgpuDevicePoll(s->c->device, true, NULL);
    double waited = now() - began;
    if (s->clock) {
        const uint64_t *t = wgpuBufferGetConstMappedRange(s->told, 0, 16);
        if (t && t[1] > t[0]) took = (double)(t[1] - t[0]) * s->c->period / 1e9;
        wgpuBufferUnmap(s->told);
    } else took = waited;
    // Some drivers, such as the one that draws with the processor, tell of more than there was.
    return took < waited ? took : waited;
}
// Takes another visual; the one before stays when this one has a fault. Answers 1, or 0 and why.
int32_t vl_look(uint64_t h, const uint8_t *text, size_t len, uint8_t *why, size_t cap, uint64_t *n) {
    Stage *s = (Stage *)(uintptr_t)h;
    Fault f = {0};
    WGPURenderPipeline p = pipeline(s->c, s->c->layout, (const char *)text, len, "shader_vs", "vis_fs", WGPUTextureFormat_RGBA16Float, &f);
    if (!p) { *n = tell(why, cap, f.text[0] ? f.text : "WebGPU refuses the shader"); return 0; }
    // One pixel beside the picture: some drivers only compile a shader when it first draws, and that is not to count as drawing.
    WGPUTextureDescriptor t = WGPU_TEXTURE_DESCRIPTOR_INIT;
    t.size = (WGPUExtent3D){1, 1, 1};
    t.format = WGPUTextureFormat_RGBA16Float;
    t.usage = WGPUTextureUsage_RenderAttachment;
    WGPUTexture dot = wgpuDeviceCreateTexture(s->c->device, &t);
    WGPUTextureView onto = wgpuTextureCreateView(dot, NULL);
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(s->c->device, NULL);
    draw(s, e, p, s->from[0], onto, false, NULL, true, true);
    double took = finish(s, e, false);
    wgpuTextureViewRelease(onto);
    wgpuTextureRelease(dot);
    if (took < 0) { LET_GO(RenderPipeline, p); *n = tell(why, cap, "the GPU went away"); return 0; }
    LET_GO(RenderPipeline, s->look);
    s->look = p;
    return 1;
}

static void halve(Stage *s, WGPUCommandEncoder e, int i, bool first) {
    for (uint32_t k = 0; k + 1 < s->levels; k++) draw(s, e, s->c->half, s->halves[i][k], s->level[i][k + 1], false, NULL, first && k == 0, false);
}

// A stage of another size in place of `h`, with its visual, which goes on from its last picture. 0 and why, when it can not
// be: then `h` is still there.
uint64_t vl_resize(uint64_t h, uint64_t w, uint64_t high, uint8_t *why, size_t cap, uint64_t *n) {
    Stage *old = (Stage *)(uintptr_t)h;
    Fault f = {0};
    old->c->refs++;
    Stage *s = open_on(old->c, w, high, &f);
    if (!s) { *n = tell(why, cap, f.text[0] ? f.text : "no room for a picture of that size"); return 0; }
    const float size[4] = {(float)s->w, (float)s->h, 0, 0};
    wgpuQueueWriteBuffer(s->c->queue, s->count, 0, size, sizeof size);
    WGPUBindGroupLayout l = wgpuRenderPipelineGetBindGroupLayout(s->c->again, 0);
    WGPUBindGroupEntry e[3] = {looks_at(0, old->see[old->last]), smooth(1, s->c), holds(2, s->count, 16)};
    WGPUBindGroup g = group(s->c, l, e, 3);
    WGPUCommandEncoder c = wgpuDeviceCreateCommandEncoder(s->c->device, NULL);
    // Both: which of them is looked at first depends on how many there were.
    for (int i = 0; i < 2; i++) { draw(s, c, s->c->again, g, s->level[i][0], false, NULL, i == 0, i == 1); halve(s, c, i, false); }
    double t = finish(s, c, false);
    wgpuBindGroupRelease(g);
    wgpuBindGroupLayoutRelease(l);
    if (t < 0) { *n = tell(why, cap, "the GPU went away"); vl_close((uint64_t)(uintptr_t)s); return 0; }
    s->last = old->last;
    s->look = old->look;
    old->look = NULL;
    vl_close(h);
    return (uint64_t)(uintptr_t)s;
}

// What the next picture is drawn from.
void vl_begin(uint64_t h, const uint8_t *frame, size_t fn, const uint8_t *params, size_t pn, const float *heard, size_t hn) {
    Stage *s = (Stage *)(uintptr_t)h;
    uint8_t all[PARAMS] = {0};
    if (fn < 32 || pn > PARAMS || hn * 4 != HEARD) return;
    memcpy(all, params, pn);
    wgpuQueueWriteBuffer(s->c->queue, s->frame, 0, frame, 32);
    wgpuQueueWriteBuffer(s->c->queue, s->params, 0, all, PARAMS);
    wgpuQueueWriteBuffer(s->c->queue, s->heard, 0, heard, HEARD);
}
// Draws a piece of picture `count` and waits. Answers the seconds the GPU took, below 0 when it is gone.
double vl_piece(uint64_t h, uint64_t count, uint64_t x, uint64_t y, uint64_t w, uint64_t high) {
    Stage *s = (Stage *)(uintptr_t)h;
    if (!s->look || gone(s->c)) return -1;
    const uint32_t cut[4] = {(uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)high};
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(s->c->device, NULL);
    draw(s, e, s->look, s->from[count % 2], s->level[count % 2][0], true, cut, true, true);
    return finish(s, e, false);
}
// Makes picture `count` what the screen would show, and writes it to `sheet` if there is one: red, green, blue, 255.
double vl_show(uint64_t h, uint64_t count, int32_t blurs, uint64_t sheet) {
    Stage *s = (Stage *)(uintptr_t)h;
    if (gone(s->c)) return -1;
    int i = (int)(count % 2);
    const uint32_t n[4] = {(uint32_t)(count % 4096)};
    bool halves = blurs && s->levels > 1;
    wgpuQueueWriteBuffer(s->c->queue, s->count, 0, n, sizeof n);
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(s->c->device, NULL);
    if (halves) halve(s, e, i, true);
    draw(s, e, s->c->show, s->shows[i], s->onto_out, false, NULL, !halves, true);
    WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    from.texture = s->out;
    WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    to.buffer = s->back;
    to.layout.bytesPerRow = s->row;
    to.layout.rowsPerImage = s->h;
    const WGPUExtent3D all = {s->w, s->h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(e, &from, &to, &all);
    Sheet *onto = (Sheet *)(uintptr_t)sheet;
    bool wanted = onto && onto->w == s->w && onto->h == s->h;
    double t = finish(s, e, wanted);
    if (t < 0) return t;
    s->last = i;
    if (!wanted) return t;
    const uint8_t *p = wgpuBufferGetConstMappedRange(s->back, 0, (size_t)s->row * s->h);
    if (p) {
        pthread_mutex_lock(&onto->lock);
        for (uint32_t y = 0; y < s->h; y++) memcpy(onto->data + (size_t)y * s->w * 4, p + (size_t)y * s->row, (size_t)s->w * 4);
        pthread_mutex_unlock(&onto->lock);
    }
    wgpuBufferUnmap(s->back);
    return p ? t : -1;
}
// The picture that `vl_show` made last: rows from the top, blue, green, red, 255.
void vl_pixels(uint64_t h, uint8_t *out, size_t n) {
    Stage *s = (Stage *)(uintptr_t)h;
    if (n != (size_t)s->w * s->h * 4 || gone(s->c)) return;
    atomic_store(&s->mapped, 0);
    atomic_store(&s->failed, 0);
    ask(s, s->back, (size_t)s->row * s->h);
    if (!answered(s, 1)) return;
    const uint8_t *p = wgpuBufferGetConstMappedRange(s->back, 0, (size_t)s->row * s->h);
    for (uint32_t y = 0; p && y < s->h; y++) {
        for (uint32_t x = 0; x < s->w; x++) {
            const uint8_t *a = p + (size_t)y * s->row + (size_t)x * 4;
            uint8_t *b = out + ((size_t)y * s->w + x) * 4;
            b[0] = a[2]; b[1] = a[1]; b[2] = a[0]; b[3] = a[3];
        }
    }
    wgpuBufferUnmap(s->back);
}
