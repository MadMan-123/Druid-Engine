#include "../../include/druid.h"

#ifdef _WIN32
#include <windows.h>
// windows.h (wingdi.h) defines ERROR as 0, which would turn ERROR(...) into a call of 0.
#undef ERROR
#define ERROR(message, ...) logOutput(LOG_ERROR, message, ##__VA_ARGS__)
#endif

//=====================================================================================================================
// Profiler - RDTSC scope timing, GPU timer queries, state change + geometry counters

static ProfileFrame g_profFrame;
static ProfileFrame g_prevFrame;

// per-frame counters (externally incremented by drawMesh, etc.)
u32 g_drawCalls  = 0;
u32 g_triangles  = 0;
u32 g_vertices   = 0;

// state change counters (reset each frame)
static u32 g_shaderBinds     = 0;
static u32 g_textureBinds    = 0;
static u32 g_vaoBinds        = 0;
static u32 g_bufferBinds     = 0;
static u32 g_uniformUploads  = 0;
static u32 g_fboBinds        = 0;
static u32 g_bufferUploadsCount = 0;
static u64 g_bufferUploadBytes  = 0;

// memory tracking
static u64 g_heapAllocBytes = 0;
static u32 g_heapAllocCount = 0;
static u64 g_heapFreeCount  = 0;
static u64 g_heapLiveBytes  = 0;

// RDTSC → microseconds calibration
static f64 g_cyclesPerUs = 0.0;
static u64 g_frameStartCycles = 0;


//=====================================================================================================================
// GPU timing
//
// One GL_TIME_ELAPSED query for the whole frame (gpuFrameTime_us), one GL_PRIMITIVES_GENERATED
// query, and a timestamp at every GPU pass boundary (gpuPassTime_us).
//
// Why timestamps for the passes and not one GL_TIME_ELAPSED query per pass: GL_TIME_ELAPSED
// queries cannot nest and only one can be active, and the whole-frame query is active for the
// entire frame. glQueryCounter(GL_TIMESTAMP) has no such limit, so the frame keeps its
// GL_TIME_ELAPSED query as before and each pass boundary drops one timestamp. The time between
// two timestamps belongs to the pass that was active after the first one.
//
// Why a ring of frames and not a double buffer: the driver lets the CPU run several frames
// ahead of the GPU, so the results of frame N are often not ready at the start of frame N+1 or
// N+2. Looking at one slot per frame (the old double buffer) then never finds a finished query,
// and gpuFrameTime_us stayed 0. With a ring, every frame first collects all slots whose
// GL_QUERY_RESULT_AVAILABLE is set, oldest first, and keeps the newest. Nothing ever waits on
// the GPU. A slot still unfinished when the ring comes round to it is dropped (counted).
#define GPU_RING_SLOTS        6       // frames of GPU lag the timers can ride out
#define GPU_EVENTS_PER_FRAME  128     // pass boundaries per frame; a pass that runs 8 times uses 16
#define GPU_PASS_STACK_MAX    8
#define GPU_PASS_NONE         0xFF

typedef struct
{
    u32 queries[GPU_EVENTS_PER_FRAME];
    u8  passAfter[GPU_EVENTS_PER_FRAME];   // GpuPass, or GPU_PASS_NONE when no pass is active
    u32 count;
} GpuEventSet;

typedef struct
{
    u32         frameQuery;    // GL_TIME_ELAPSED
    u32         primQuery;     // GL_PRIMITIVES_GENERATED
    GpuEventSet events;
} GpuFrameSlot;

typedef struct
{
    GpuPass pass;
    u32     repeat;    // extra Begin calls for the same pass, waiting for their End
    b8      timed;     // false when begun outside a frame: only the debug group was made
} GpuPassFrame;

static GpuFrameSlot g_ring[GPU_RING_SLOTS];
static u32          g_ringNext    = 0;        // slot this frame writes
static u32          g_ringPending = 0;        // finished frames whose results are not read yet
static b8           g_ringReady   = false;
static u32          g_ringDropped = 0;        // frames given up on because the GPU was too far behind

static b8           g_gpuFrameActive = false; // between profileBeginFrame and profileEndFrame
static u32          g_gpuEventOverflow = 0;   // boundaries dropped this frame

static GpuPassFrame g_passStack[GPU_PASS_STACK_MAX];
static u32          g_passDepth    = 0;
static u32          g_passTooDeep  = 0;       // Begin calls past the stack limit, waiting for their End

static const c8 *const g_gpuPassNames[GPU_PASS_COUNT] =
{
    "Geometry", "Lighting", "Skybox", "Post-processing", "Gizmos", "UI", "Other"
};

// More draw counters
static u32 g_instancedDraws   = 0;
static u32 g_indirectDraws    = 0;
static u32 g_indirectCommands = 0;

const c8 *profileGpuPassName(GpuPass pass)
{
    if ((u32)pass >= GPU_PASS_COUNT) return "?";
    return g_gpuPassNames[pass];
}

// Drops one timestamp. The time from here to the next timestamp counts for passAfter.
static void gpuEventRecord(u32 passAfter)
{
    GpuEventSet *set = &g_ring[g_ringNext].events;
    if (set->count >= GPU_EVENTS_PER_FRAME)
    {
        g_gpuEventOverflow++;
        return;
    }
    glQueryCounter(set->queries[set->count], GL_TIMESTAMP);
    set->passAfter[set->count] = (u8)passAfter;
    set->count++;
}

// Adds up the pass times of a finished frame.
static void gpuReadPassTimes(const GpuEventSet *set)
{
    if (set->count < 2) return;

    f64 sumNs[GPU_PASS_COUNT] = {0};
    GLuint64 startNs = 0;
    glGetQueryObjectui64v(set->queries[0], GL_QUERY_RESULT, &startNs);
    for (u32 i = 1; i < set->count; i++)
    {
        GLuint64 endNs = 0;
        glGetQueryObjectui64v(set->queries[i], GL_QUERY_RESULT, &endNs);
        u32 pass = set->passAfter[i - 1];
        if (pass < GPU_PASS_COUNT && endNs >= startNs)
            sumNs[pass] += (f64)(endNs - startNs);
        startNs = endNs;
    }

    f64 sumUs = 0.0;
    for (u32 p = 0; p < GPU_PASS_COUNT; p++)
    {
        g_profFrame.gpuPassTime_us[p] = sumNs[p] / 1000.0;
        sumUs += g_profFrame.gpuPassTime_us[p];
    }
    g_profFrame.gpuPassSum_us = sumUs;
}

// Reads a slot whose frame query is available. Every other query in the slot was issued before
// that one ended, so it is ready too, but the primitives query is checked anyway.
static void gpuReadSlot(const GpuFrameSlot *slot)
{
    GLuint64 frameNs = 0;
    glGetQueryObjectui64v(slot->frameQuery, GL_QUERY_RESULT, &frameNs);
    g_profFrame.gpuFrameTime_us = (f64)frameNs / 1000.0;

    GLint primReady = 0;
    glGetQueryObjectiv(slot->primQuery, GL_QUERY_RESULT_AVAILABLE, &primReady);
    if (primReady)
    {
        GLuint64 prims = 0;
        glGetQueryObjectui64v(slot->primQuery, GL_QUERY_RESULT, &prims);
        g_profFrame.primitivesGenerated = prims;
    }

    gpuReadPassTimes(&slot->events);
}

static void gpuRingBegin(void)
{
    if (!g_ringReady)
    {
        for (u32 i = 0; i < GPU_RING_SLOTS; i++)
        {
            // glCreateQueries fixes each query's target at creation; these match their use below.
            glCreateQueries(GL_TIME_ELAPSED, 1, &g_ring[i].frameQuery);
            glCreateQueries(GL_PRIMITIVES_GENERATED, 1, &g_ring[i].primQuery);
            glCreateQueries(GL_TIMESTAMP, GPU_EVENTS_PER_FRAME, g_ring[i].events.queries);
        }
        g_ringReady = true;
    }

    // Collect every finished frame, oldest first. The first unfinished one ends the search:
    // frames finish in order.
    while (g_ringPending > 0)
    {
        u32 oldest = (g_ringNext + GPU_RING_SLOTS - g_ringPending) % GPU_RING_SLOTS;
        GLint available = 0;
        glGetQueryObjectiv(g_ring[oldest].frameQuery, GL_QUERY_RESULT_AVAILABLE, &available);
        if (!available) break;
        gpuReadSlot(&g_ring[oldest]);
        g_ringPending--;
    }

    // Every slot still waiting: this frame is about to reuse the oldest one. Give it up.
    if (g_ringPending == GPU_RING_SLOTS)
    {
        g_ringPending--;
        g_ringDropped++;
        static b8 s_reported = false;
        if (!s_reported)
            WARN("GPU timers: the GPU is more than %d frames behind the CPU; some frames get no GPU time",
                 GPU_RING_SLOTS);
        s_reported = true;
    }

    GpuFrameSlot *slot = &g_ring[g_ringNext];
    slot->events.count = 0;
    g_gpuEventOverflow = 0;
    g_gpuFrameActive = true;

    glBeginQuery(GL_TIME_ELAPSED, slot->frameQuery);
    glBeginQuery(GL_PRIMITIVES_GENERATED, slot->primQuery);
    gpuEventRecord(GPU_PASS_NONE);
}

static void gpuRingEnd(void)
{
    // A pass left open would run into the next frame and the debug groups would never
    // balance. Close it here and say so.
    if (g_passDepth > 0 || g_passTooDeep > 0)
    {
        WARN("profileEndFrame: %u GPU pass(es) still open (outermost: %s); closing them. "
             "Every profileGpuPassBegin needs a profileGpuPassEnd.",
             g_passDepth + g_passTooDeep, profileGpuPassName(g_passStack[0].pass));
        while (g_passDepth > 0)
        {
            g_passDepth--;
            gpuPopGroup();
        }
        g_passTooDeep = 0;
    }

    gpuEventRecord(GPU_PASS_NONE);
    if (g_gpuEventOverflow > 0)
        WARN("GPU pass timers: %u pass boundaries dropped this frame (limit %d); pass times are off",
             g_gpuEventOverflow, GPU_EVENTS_PER_FRAME);

    glEndQuery(GL_TIME_ELAPSED);
    glEndQuery(GL_PRIMITIVES_GENERATED);

    g_gpuFrameActive = false;
    g_ringNext = (g_ringNext + 1) % GPU_RING_SLOTS;
    g_ringPending++;
}

void profileGpuPassBegin(GpuPass pass)
{
    if ((u32)pass >= GPU_PASS_COUNT)
    {
        ERROR("profileGpuPassBegin: bad pass %d", (int)pass);
        return;
    }

    // Same pass as the innermost one: just count, so a function that is a pass by itself
    // (rendererDrawRenderables) can run inside that pass without a second group or clock.
    if (g_passDepth > 0 && g_passStack[g_passDepth - 1].pass == pass)
    {
        g_passStack[g_passDepth - 1].repeat++;
        return;
    }
    if (g_passDepth >= GPU_PASS_STACK_MAX)
    {
        ERROR("profileGpuPassBegin: passes nested more than %d deep; %s is not timed",
              GPU_PASS_STACK_MAX, profileGpuPassName(pass));
        g_passTooDeep++;
        return;
    }

    gpuPushGroup(g_gpuPassNames[pass]);
    GpuPassFrame *entry = &g_passStack[g_passDepth++];
    entry->pass   = pass;
    entry->repeat = 0;
    entry->timed  = g_gpuFrameActive;
    if (entry->timed) gpuEventRecord((u32)pass);
}

void profileGpuPassEnd(void)
{
    if (g_passTooDeep > 0)
    {
        g_passTooDeep--;
        return;
    }
    if (g_passDepth == 0)
    {
        static b8 s_reported = false;
        if (!s_reported)
            ERROR("profileGpuPassEnd called with no pass open");
        s_reported = true;
        return;
    }

    GpuPassFrame *top = &g_passStack[g_passDepth - 1];
    if (top->repeat > 0)
    {
        top->repeat--;
        return;
    }

    b8 wasTimed = top->timed;
    g_passDepth--;
    gpuPopGroup();

    // The outer pass takes over again from here.
    if (wasTimed && g_gpuFrameActive)
    {
        u32 outer = GPU_PASS_NONE;
        if (g_passDepth > 0 && g_passStack[g_passDepth - 1].timed)
            outer = (u32)g_passStack[g_passDepth - 1].pass;
        gpuEventRecord(outer);
    }
}

//=====================================================================================================================
// Render target list

#define MAX_RENDER_TARGETS 32

typedef struct
{
    GpuTargetKind  kind;
    u32            glName;
    GpuRenderTarget info;
} RenderTargetEntry;

static RenderTargetEntry g_targets[MAX_RENDER_TARGETS];
static u32               g_targetCount = 0;
static GpuRenderTarget   g_targetView[MAX_RENDER_TARGETS];   // what profileRenderTargetList hands out

typedef struct { GLenum format; const c8 *name; u32 bytesPerPixel; } FormatInfo;

// Bytes per pixel as the formats are normally stored. Depth formats are 4: D24 is padded to
// 32 bits by every desktop driver.
static const FormatInfo g_formats[] =
{
    { GL_R8,                 "R8",       1 },
    { GL_RG8,                "RG8",      2 },
    { GL_RGB8,               "RGB8",     3 },
    { GL_RGBA8,              "RGBA8",    4 },
    { GL_R16F,               "R16F",     2 },
    { GL_RG16F,              "RG16F",    4 },
    { GL_RGBA16F,            "RGBA16F",  8 },
    { GL_R32F,               "R32F",     4 },
    { GL_RGBA32F,            "RGBA32F",  16 },
    { GL_DEPTH_COMPONENT16,  "D16",      2 },
    { GL_DEPTH_COMPONENT24,  "D24",      4 },
    { GL_DEPTH_COMPONENT32F, "D32F",     4 },
    { GL_DEPTH24_STENCIL8,   "D24S8",    4 },
};

static void describeFormat(GLenum format, c8 *outName, u32 outSize, u32 *outBytesPerPixel)
{
    u32 count = (u32)(sizeof(g_formats) / sizeof(g_formats[0]));
    for (u32 i = 0; i < count; i++)
    {
        if (g_formats[i].format != format) continue;
        snprintf(outName, outSize, "%s", g_formats[i].name);
        *outBytesPerPixel = g_formats[i].bytesPerPixel;
        return;
    }
    // Unknown: show the number, and assume 4 so the total is in the right region.
    snprintf(outName, outSize, "0x%X", (unsigned)format);
    *outBytesPerPixel = 4;
}

static i32 findTarget(GpuTargetKind kind, u32 glName)
{
    for (u32 i = 0; i < g_targetCount; i++)
    {
        if (g_targets[i].kind == kind && g_targets[i].glName == glName) return (i32)i;
    }
    return -1;
}

void profileRenderTargetSet(GpuTargetKind kind, u32 glName, const c8 *name,
                            u32 width, u32 height, GLenum internalFormat)
{
    if (glName == 0 || !name) return;

    i32 index = findTarget(kind, glName);
    if (index < 0)
    {
        if (g_targetCount >= MAX_RENDER_TARGETS)
        {
            static b8 s_reported = false;
            if (!s_reported)
                WARN("profileRenderTargetSet: more than %d render targets; \"%s\" is not listed",
                     MAX_RENDER_TARGETS, name);
            s_reported = true;
            return;
        }
        index = (i32)g_targetCount++;
        g_targets[index].kind   = kind;
        g_targets[index].glName = glName;
    }

    GpuRenderTarget *info = &g_targets[index].info;
    u32 bytesPerPixel = 4;
    snprintf(info->name, sizeof(info->name), "%s", name);
    describeFormat(internalFormat, info->format, sizeof(info->format), &bytesPerPixel);
    info->width  = width;
    info->height = height;
    info->bytes  = (u64)width * height * bytesPerPixel;
}

void profileRenderTargetRemove(GpuTargetKind kind, u32 glName)
{
    i32 index = findTarget(kind, glName);
    if (index < 0) return;
    for (u32 i = (u32)index + 1; i < g_targetCount; i++)
        g_targets[i - 1] = g_targets[i];
    g_targetCount--;
}

static b8 targetStillExists(const RenderTargetEntry *e)
{
    if (e->kind == GPU_TARGET_TEXTURE) return glIsTexture(e->glName) == GL_TRUE;
    return glIsRenderbuffer(e->glName) == GL_TRUE;
}

u32 profileRenderTargetList(const GpuRenderTarget **out)
{
    // Safety net for targets freed with a plain glDelete* (the editor's preview buffers).
    // A name freed and then reused by something else would still show; the engine's own
    // destroy functions call profileRenderTargetRemove, so that only affects outside code.
    u32 i = 0;
    while (i < g_targetCount)
    {
        if (targetStillExists(&g_targets[i])) { i++; continue; }
        profileRenderTargetRemove(g_targets[i].kind, g_targets[i].glName);
    }

    for (u32 t = 0; t < g_targetCount; t++)
        g_targetView[t] = g_targets[t].info;
    if (out) *out = g_targetView;
    return g_targetCount;
}

void profileCalibrate(void)
{
    f64 freq = (f64)SDL_GetPerformanceFrequency();
    u64 qpcStart = SDL_GetPerformanceCounter();
    u64 tscStart = profileRDTSC_();
    SDL_Delay(50);
    u64 qpcEnd = SDL_GetPerformanceCounter();
    u64 tscEnd = profileRDTSC_();

    f64 elapsedUs = (f64)(qpcEnd - qpcStart) / freq * 1e6;
    if (elapsedUs > 0.0)
        g_cyclesPerUs = (f64)(tscEnd - tscStart) / elapsedUs;

    INFO("Profiler calibrated: %.1f cycles/us (%.0f MHz effective TSC)",
         g_cyclesPerUs, g_cyclesPerUs);
}

void profileBeginFrame(void)
{
    // snapshot last frame's counters into the frame struct
    g_profFrame.drawCalls   = g_drawCalls;
    g_profFrame.triangles   = g_triangles;
    g_profFrame.vertices    = g_vertices;

    // state change counters
    g_profFrame.shaderBinds      = g_shaderBinds;
    g_profFrame.textureBinds     = g_textureBinds;
    g_profFrame.vaoBinds         = g_vaoBinds;
    g_profFrame.bufferBinds      = g_bufferBinds;
    g_profFrame.uniformUploads   = g_uniformUploads;
    g_profFrame.fboBinds         = g_fboBinds;
    g_profFrame.bufferUploadsCount = g_bufferUploadsCount;
    g_profFrame.bufferUploadBytes  = g_bufferUploadBytes;
    g_profFrame.instancedDraws     = g_instancedDraws;
    g_profFrame.indirectDraws      = g_indirectDraws;
    g_profFrame.indirectCommands   = g_indirectCommands;

    // memory tracking
    g_profFrame.heapAllocBytes = g_heapAllocBytes;
    g_profFrame.heapAllocCount = g_heapAllocCount;
    g_profFrame.heapFreeCount  = g_heapFreeCount;
    g_profFrame.heapLiveBytes  = g_heapLiveBytes;

    // publish completed frame to external readers
    g_prevFrame = g_profFrame;

    // reset per-frame counters
    g_drawCalls         = 0;
    g_triangles         = 0;
    g_vertices          = 0;
    g_shaderBinds       = 0;
    g_textureBinds      = 0;
    g_vaoBinds          = 0;
    g_bufferBinds       = 0;
    g_uniformUploads    = 0;
    g_fboBinds          = 0;
    g_bufferUploadsCount = 0;
    g_bufferUploadBytes  = 0;
    g_instancedDraws    = 0;
    g_indirectDraws     = 0;
    g_indirectCommands  = 0;
    g_heapAllocBytes    = 0;
    g_heapAllocCount    = 0;
    g_heapFreeCount     = 0;
    g_profFrame.count       = 0;
    g_profFrame.entityCount = 0;

    g_frameStartCycles = profileRDTSC_();

    gpuDebugDrainMessages();

    gpuRingBegin();
}

void profileEndFrame(void)
{
    gpuRingEnd();

    u64 endCycles = profileRDTSC_();
    g_profFrame.frameCycles = endCycles - g_frameStartCycles;
    if (g_cyclesPerUs > 0.0)
        g_profFrame.frameTime_us = (f64)g_profFrame.frameCycles / g_cyclesPerUs;
}

void profileRecordEntry(const c8 *name, u64 cycles, f64 elapsed_us)
{
    if (g_profFrame.count >= PROFILE_MAX_ENTRIES) return;
    u32 i = g_profFrame.count++;
    g_profFrame.entries[i].name       = name;
    g_profFrame.entries[i].cycles     = cycles;
    g_profFrame.entries[i].elapsed_us = elapsed_us;
}

const ProfileFrame *profileGetCurrentFrame(void)
{
    return &g_prevFrame;
}

void profileScopeEnd_(ProfileScope_ *s)
{
    u64 cycles = profileRDTSC_() - s->startCycles;
    f64 us = (g_cyclesPerUs > 0.0) ? (f64)cycles / g_cyclesPerUs : 0.0;
    profileRecordEntry(s->name, cycles, us);
}

// geometry counters
void profileAddTriangles(u32 count) { g_triangles += count; }
void profileAddVertices(u32 count)  { g_vertices  += count; }
void profileAddEntities(u32 count)  { g_profFrame.entityCount += count; }

// GL state change counters
void profileCountShaderBind(void)    { g_shaderBinds++; }
void profileCountTextureBind(void)   { g_textureBinds++; }
void profileCountVAOBind(void)       { g_vaoBinds++; }
void profileCountBufferBind(void)    { g_bufferBinds++; }
void profileCountUniformUpload(void) { g_uniformUploads++; }
void profileCountFBOBind(void)       { g_fboBinds++; }
void profileCountBufferUpload(u64 bytes) { g_bufferUploadsCount++; g_bufferUploadBytes += bytes; }
void profileCountInstancedDraw(void)     { g_instancedDraws++; }
void profileCountIndirectDraw(u32 commands, u32 triangles)
{
    g_indirectDraws++;
    g_indirectCommands += commands;
    g_drawCalls++;
    g_triangles += triangles;
}

// memory tracking
void profileCountAlloc(u64 bytes)    { g_heapAllocBytes += bytes; g_heapAllocCount++; g_heapLiveBytes += bytes; }
void profileCountFree(u64 bytes)     { g_heapFreeCount++; if (g_heapLiveBytes >= bytes) g_heapLiveBytes -= bytes; else g_heapLiveBytes = 0; }

//=====================================================================================================================
// Cache topology detection + estimation

static CacheInfo g_cacheInfo = {0};
static b8        g_cacheDetected = false;

void profileDetectCaches(CacheInfo *out)
{
    // Defaults (conservative, modern desktop)
    out->l1dSize  = 32 * 1024;       // 32 KB
    out->l2Size   = 256 * 1024;      // 256 KB
    out->l3Size   = 8 * 1024 * 1024; // 8 MB
    out->lineSize = 64;

#ifdef _WIN32
    DWORD bufSize = 0;
    GetLogicalProcessorInformation(NULL, &bufSize);
    if (bufSize > 0)
    {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION *buf =
            (SYSTEM_LOGICAL_PROCESSOR_INFORMATION *)malloc(bufSize);
        if (buf && GetLogicalProcessorInformation(buf, &bufSize))
        {
            DWORD count = bufSize / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
            for (DWORD i = 0; i < count; i++)
            {
                if (buf[i].Relationship == RelationCache)
                {
                    CACHE_DESCRIPTOR *c = &buf[i].Cache;
                    if (c->LineSize > 0) out->lineSize = c->LineSize;
                    switch (c->Level)
                    {
                        case 1:
                            if (c->Type == CacheData || c->Type == CacheUnified)
                                out->l1dSize = c->Size;
                            break;
                        case 2: out->l2Size = c->Size; break;
                        case 3: out->l3Size = c->Size; break;
                    }
                }
            }
        }
        free(buf);
    }
#endif

    g_cacheInfo = *out;
    g_cacheDetected = true;
    INFO("Cache topology: L1d=%uKB  L2=%uKB  L3=%uMB  line=%uB",
         out->l1dSize / 1024, out->l2Size / 1024,
         out->l3Size / (1024 * 1024), out->lineSize);
}

const CacheInfo *profileGetCacheInfo(void)
{
    return &g_cacheInfo;
}

void profileEstimateCache(u32 entityCount, u32 bytesPerEntity,
                          u32 usefulBytesPerEntity, u32 numArrays)
{
    if (!g_cacheDetected) return;
    if (entityCount == 0 || bytesPerEntity == 0) return;

    u32 lineSize = g_cacheInfo.lineSize > 0 ? g_cacheInfo.lineSize : 64;

    // Total bytes fetched from memory (includes padding/cold data)
    u64 totalFetched = (u64)entityCount * bytesPerEntity;
    // Bytes actually used by the hot loop
    u64 totalUseful  = (u64)entityCount * usefulBytesPerEntity;

    // Cache lines touched depends on layout:
    //   AoS (numArrays==1): each entity strides bytesPerEntity, so lines = totalFetched / lineSize
    //   SoA (numArrays>1):  each array is contiguous f32s, lines = numArrays * ceil(entityCount * fieldSize / lineSize)
    u64 linesAccessed;
    if (numArrays <= 1)
    {
        // AoS: sequential stride through interleaved struct
        linesAccessed = (totalFetched + lineSize - 1) / lineSize;
    }
    else
    {
        // SoA: each field array is contiguous. Assume f32 (4 bytes) per field per entity.
        // numArrays = number of separate arrays touched by the hot loop.
        u64 bytesPerArray = (u64)entityCount * 4; // f32 per entity per field
        u64 linesPerArray = (bytesPerArray + lineSize - 1) / lineSize;
        linesAccessed = linesPerArray * numArrays;
    }

    u64 fetchedBytes = linesAccessed * lineSize;
    // clamp useful to fetched
    if (totalUseful > fetchedBytes) totalUseful = fetchedBytes;
    u64 wastedBytes  = fetchedBytes - totalUseful;
    f64 utilisation  = (fetchedBytes > 0) ? (f64)totalUseful / (f64)fetchedBytes * 100.0 : 0.0;

    // Estimate cache misses based on working set vs cache level sizes
    // Working set = total unique bytes that need to be in cache simultaneously
    u64 workingSet = (numArrays <= 1) ? totalFetched : ((u64)entityCount * 4 * numArrays);

    u64 l1Size = g_cacheInfo.l1dSize;
    u64 l2Size = g_cacheInfo.l2Size;
    u64 l3Size = g_cacheInfo.l3Size;

    // If working set fits in a cache level, all accesses hit that level.
    // If it overflows, the excess lines miss to the next level.
    u64 l1Misses = (workingSet > l1Size) ? (workingSet - l1Size) / lineSize : 0;
    u64 l2Misses = (workingSet > l1Size + l2Size) ? (workingSet - l1Size - l2Size) / lineSize : 0;
    u64 l3Misses = (workingSet > l1Size + l2Size + l3Size) ?
                   (workingSet - l1Size - l2Size - l3Size) / lineSize : 0;

    // Write to current frame
    g_profFrame.cacheWorkingSetBytes = workingSet;
    g_profFrame.cacheLinesAccessed   = linesAccessed;
    g_profFrame.cacheUsefulBytes     = totalUseful;
    g_profFrame.cacheWastedBytes     = wastedBytes;
    g_profFrame.cacheUtilisation     = utilisation;
    g_profFrame.estL1Misses          = l1Misses;
    g_profFrame.estL2Misses          = l2Misses;
    g_profFrame.estL3Misses          = l3Misses;
}
