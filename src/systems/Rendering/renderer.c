#include "../../../include/druid.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <omp.h>

// Forward declarations for static helpers
static void frustumExtract(const Mat4 *vp, Frustum *out);
static b8   frustumTestSphere(const Frustum *f, f32 cx, f32 cy, f32 cz, f32 r);

Renderer *renderer = NULL;

//=====================================================================================================================
// Debug views

static const c8 *const g_debugViewNames[DEBUG_VIEW_COUNT] =
{
    "Lit", "Albedo", "Normals", "Depth", "Roughness/Metallic", "Light count", "Overdraw"
};

const c8 *debugViewName(u32 view)
{
    if (view >= DEBUG_VIEW_COUNT) return "?";
    return g_debugViewNames[view];
}

static b8 equalsIgnoreCase(const c8 *a, const c8 *b)
{
    while (*a && *b)
    {
        if (tolower((u8)*a) != tolower((u8)*b)) return false;
        a++;
        b++;
    }
    return *a == *b;
}

// Accepts the number, or the whole name with case ignored ("light count", "Overdraw").
b8 debugViewFromName(const c8 *text, u32 *outView)
{
    if (!text || !outView) return false;

    // A plain number.
    c8 *end = NULL;
    long number = strtol(text, &end, 10);
    if (end != text && *end == '\0')
    {
        if (number < 0 || number >= DEBUG_VIEW_COUNT) return false;
        *outView = (u32)number;
        return true;
    }

    for (u32 v = 0; v < DEBUG_VIEW_COUNT; v++)
    {
        if (equalsIgnoreCase(text, g_debugViewNames[v]))
        {
            *outView = v;
            return true;
        }
    }
    return false;
}

// Blue, cyan, green, yellow, red. The same five stops as heatColour in deferred_lighting.frag.
Vec3 debugHeatColour(f32 t)
{
    static const Vec3 stops[5] =
    {
        {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}
    };
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    f32 scaled = t * 4.0f;
    u32 low = (u32)scaled;
    if (low > 3) low = 3;
    f32 mixAmount = scaled - (f32)low;

    Vec3 a = stops[low];
    Vec3 b = stops[low + 1];
    Vec3 out = { a.x + (b.x - a.x) * mixAmount, a.y + (b.y - a.y) * mixAmount, a.z + (b.z - a.z) * mixAmount };
    return out;
}

Renderer *createRenderer(Display *display, f32 fov, f32 nearClip, f32 farClip,
                         u32 maxCameras, u32 maxIBuffers, u32 maxGBuffers)
{
    if (!display)
    {
        ERROR("createRenderer: NULL display");
        return NULL;
    }
    if (maxCameras == 0)  maxCameras  = 8;
    if (maxIBuffers == 0) maxIBuffers = 8;
    if (maxGBuffers == 0) maxGBuffers = 4;

    Renderer *r = (Renderer *)dalloc(sizeof(Renderer), MEM_TAG_RENDERER);
    if (!r)
    {
        ERROR("createRenderer: malloc failed");
        return NULL;
    }
    memset(r, 0, sizeof(Renderer));

    r->display = display;

    // create buffers
    if (!bufferCreate(&r->cameras, sizeof(Camera), maxCameras) ||
        !bufferCreate(&r->instanceBuffers, sizeof(InstanceBuffer), maxIBuffers) ||
        !bufferCreate(&r->gBuffers, sizeof(GBuffer), maxGBuffers))
    {
        ERROR("createRenderer: buffer creation failed");
        bufferDestroy(&r->cameras);
        bufferDestroy(&r->instanceBuffers);
        bufferDestroy(&r->gBuffers);
        dfree(r, sizeof(Renderer), MEM_TAG_RENDERER);
        return NULL;
    }

    // core UBO shared by all shaders
    r->coreUBO = createCoreShaderUBO();

    // A game with no editor can still pick a debug view: DRUID_DEBUG_VIEW=albedo (or 1).
    r->debugView = DEBUG_VIEW_LIT;
    const c8 *viewEnv = getenv("DRUID_DEBUG_VIEW");
    if (viewEnv)
    {
        if (debugViewFromName(viewEnv, &r->debugView))
            INFO("Debug view from DRUID_DEBUG_VIEW: %s", debugViewName(r->debugView));
        else
            WARN("DRUID_DEBUG_VIEW=\"%s\" is not a debug view (0-%d or a name such as albedo); using Lit",
                 viewEnv, DEBUG_VIEW_COUNT - 1);
    }

    r->time = 0.0f;
    r->defaultShader = 0;

    // model-matrix SSBO (binding point 2) — capacity matches the default instance buffer
    r->modelSSBO = modelSSBOCreate(RENDERER_MAX_INSTANCE);
    if (!r->modelSSBO)
    {
        WARN("createRenderer: modelSSBOCreate failed — per-draw SSBO disabled");
    }

    // indirect rendering buffer (bindles multiple glDrawElementsIndirect commands)
    r->indirectBuffer = indirectBufferCreate(256);  // max 256 unique draw batches
    if (!r->indirectBuffer)
    {
        WARN("createRenderer: indirectBufferCreate failed — indirect rendering disabled");
    }

    r->activeGBuffer = (u32)-1;
    r->useDeferredRendering = false;
    r->envMapTex = 0;

    r->activeCamera = (u32)-1; // no default camera — caller must acquire one
    r->defaultIBuffer = (u32)-1;
    r->lightSSBO = 0;
    r->lightCount = 0;

    // acquire a default instance buffer
    // Try full capacity first; if GPU can't allocate 128MB persistent-mapped SSBO,
    // fall back to 256K (16MB), then 64K (4MB).
    {
        static const u32 trySizes[] = { RENDERER_MAX_INSTANCE, 262144, 65536 };
        u32 ibSlot = (u32)-1;
        for (u32 t = 0; t < 3 && ibSlot == (u32)-1; t++)
        {
            ibSlot = rendererAcquireInstanceBuffer(r, trySizes[t]);
            if (ibSlot != (u32)-1)
            {
                InstanceBuffer *ib = (InstanceBuffer *)bufferGet(&r->instanceBuffers, ibSlot);
                if (!ib || !ib->ready)
                {
                    WARN("createRenderer: instance buffer %uK NOT ready — retrying smaller", trySizes[t] / 1024);
                    rendererReleaseInstanceBuffer(r, ibSlot);
                    ibSlot = (u32)-1;
                }
                else
                {
                    INFO("createRenderer: instance buffer slot %u ready, capacity %u (%uMB SSBO)",
                         ibSlot, ib->capacity, (u32)(ib->capacity * sizeof(Mat4) * 2 / (1024 * 1024)));
                }
            }
        }
        if (ibSlot == (u32)-1)
            WARN("createRenderer: ALL instance buffer sizes failed — instanced rendering disabled");
        r->defaultIBuffer = ibSlot;
    }

    // Enable deferred rendering by default
    u32 gbW = (u32)display->screenWidth;
    u32 gbH = (u32)display->screenHeight;
    if (gbW > 0 && gbH > 0)
    {
        rendererEnableDeferred(r, gbW, gbH);
    }

    renderer = r;

    INFO("Renderer created (%gx%g, cams=%u, ibufs=%u, gbufs=%u, deferred=%s, indirect=%s)",
         display->screenWidth, display->screenHeight,
         maxCameras, maxIBuffers, maxGBuffers,
         r->useDeferredRendering ? "on" : "off",
         r->indirectBuffer ? "on" : "off");
    return r;
}

static u32 s_lastBoundVAO = 0;

void rendererBeginFrame(Renderer *r, f32 dt)
{
    if (!r) return;
    s_lastBoundVAO = 0;

    r->time += dt;

    // push active camera + timing into the core UBO so every shader sees them
    // Also extract frustum planes ONCE per frame (cached in Renderer)
    r->hasFrustum = false;
    u32 ci = r->activeCamera;
    Camera *cam = (Camera *)bufferGet(&r->cameras, ci);
    if (cam && bufferIsOccupied(&r->cameras, ci))
    {
        Mat4 view = getView(cam, false);
        updateCoreShaderUBO(r->time, &cam->pos, &view, &cam->projection);

        Mat4 vp = getViewProjection(cam);
        frustumExtract(&vp, &r->frustum);
        r->hasFrustum = true;
    }

    // Advance all double-buffered instance SSBOs: rotate write index, wait on fence
    for (u32 i = 0; i < r->instanceBuffers.capacity; i++)
    {
        if (bufferIsOccupied(&r->instanceBuffers, i))
        {
            InstanceBuffer *buf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, i);
            instanceBufferAdvance(buf);
        }
    }

    // reset model SSBO write cursor and bind it to slot 2 for this frame
    if (r->modelSSBO)
    {
        modelSSBOBeginFrame(r->modelSSBO);
        modelSSBOBind(r->modelSSBO, 2);
    }

    // reset indirect buffer for this frame
    if (r->indirectBuffer)
    {
        indirectBufferReset(r->indirectBuffer);
    }

    // keep light SSBO bound at slot 3 for all shaders
    if (r->lightSSBO)
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, r->lightSSBO);
}

void rendererFlushInstances(Renderer *r, u32 ibufferIndex, u32 shaderProgram)
{
    if (!r) return;
    if (!bufferIsOccupied(&r->instanceBuffers, ibufferIndex)) return;

    InstanceBuffer *buf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, ibufferIndex);
    if (!buf || !buf->ready || buf->count == 0) return;

    // bind the current write buffer's SSBO to binding point 1
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, buf->buffer[buf->writeIdx]);
    glUseProgram(shaderProgram);
}

void destroyRenderer(Renderer *r)
{
    if (!r) return;

    // destroy GPU resources held by occupied instance buffers
    for (u32 i = 0; i < r->instanceBuffers.capacity; i++)
    {
        if (bufferIsOccupied(&r->instanceBuffers, i))
        {
            InstanceBuffer *buf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, i);
            instanceBufferDestroy(buf);
        }
    }

    // destroy GPU resources held by occupied GBuffers
    for (u32 i = 0; i < r->gBuffers.capacity; i++)
    {
        if (bufferIsOccupied(&r->gBuffers, i))
        {
            GBuffer *gb = (GBuffer *)bufferGet(&r->gBuffers, i);
            destroyGBuffer(gb);
        }
    }

    r->activeGBuffer = (u32)-1;

    // free the buffers themselves
    bufferDestroy(&r->cameras);
    bufferDestroy(&r->instanceBuffers);
    bufferDestroy(&r->gBuffers);

    if (r->coreUBO)
        freeUBO(r->coreUBO);

    if (r->modelSSBO)
        modelSSBODestroy(r->modelSSBO);

    if (r->indirectBuffer)
        indirectBufferDestroy(r->indirectBuffer);

    if (r->lightSSBO)
        glDeleteBuffers(1, &r->lightSSBO);

    if (renderer == r)
        renderer = NULL;

    dfree(r, sizeof(Renderer), MEM_TAG_RENDERER);
    INFO("Renderer destroyed");
}

//=====================================================================================================================
// Convenience acquire / release wrappers

u32 rendererAcquireCamera(Renderer *r, Vec3 pos, f32 fov, f32 aspect,
                          f32 nearClip, f32 farClip)
{
    if (!r) return (u32)-1;

    u32 i = bufferAcquire(&r->cameras);
    if (i == (u32)-1) return i;

    Camera *cam = (Camera *)bufferGet(&r->cameras, i);
    initCamera(cam, pos, fov, aspect, nearClip, farClip);

    DEBUG("Renderer: acquired camera slot %u", i);
    return i;
}

void rendererReleaseCamera(Renderer *r, u32 index)
{
    if (!r || !bufferIsOccupied(&r->cameras, index)) return;

    bufferRelease(&r->cameras, index);

    // if we just released the active camera, fall back to slot 0
    if (r->activeCamera == index)
        r->activeCamera = 0;

    DEBUG("Renderer: released camera slot %u", index);
}

u32 rendererAcquireInstanceBuffer(Renderer *r, u32 capacity)
{
    if (!r) return (u32)-1;

    u32 i = bufferAcquire(&r->instanceBuffers);
    if (i == (u32)-1) return i;

    InstanceBuffer *buf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, i);
    instanceBufferCreate(buf, capacity);

    DEBUG("Renderer: acquired instance buffer slot %u (cap %u)", i, capacity);
    return i;
}

void rendererReleaseInstanceBuffer(Renderer *r, u32 index)
{
    if (!r || !bufferIsOccupied(&r->instanceBuffers, index)) return;

    InstanceBuffer *buf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, index);
    instanceBufferDestroy(buf);
    bufferRelease(&r->instanceBuffers, index);

    DEBUG("Renderer: released instance buffer slot %u", index);
}

u32 rendererAcquireGBuffer(Renderer *r, u32 width, u32 height)
{
    if (!r) return (u32)-1;

    u32 i = bufferAcquire(&r->gBuffers);
    if (i == (u32)-1) return i;

    GBuffer *gb = (GBuffer *)bufferGet(&r->gBuffers, i);
    *gb = createGBuffer(width, height);

    DEBUG("Renderer: acquired GBuffer slot %u (%ux%u)", i, width, height);
    return i;
}

void rendererReleaseGBuffer(Renderer *r, u32 index)
{
    if (!r || !bufferIsOccupied(&r->gBuffers, index)) return;

    GBuffer *gb = (GBuffer *)bufferGet(&r->gBuffers, index);
    destroyGBuffer(gb);

    bufferRelease(&r->gBuffers, index);

    DEBUG("Renderer: released GBuffer slot %u", index);
}

//=====================================================================================================================
// Deferred rendering pipeline

DAPI b8 rendererEnableDeferred(Renderer *r, u32 width, u32 height)
{
    if (!r) return false;

    // Release old GBuffer if one exists
    if (r->activeGBuffer != (u32)-1) {
        rendererReleaseGBuffer(r, r->activeGBuffer);
    }

    u32 slot = rendererAcquireGBuffer(r, width, height);
    if (slot == (u32)-1) {
        ERROR("rendererEnableDeferred: failed to acquire GBuffer");
        return false;
    }

    r->activeGBuffer = slot;
    r->useDeferredRendering = true;
    INFO("Deferred rendering enabled (%ux%u)", width, height);
    return true;
}

DAPI void rendererDisableDeferred(Renderer *r)
{
    if (!r) return;

    if (r->activeGBuffer != (u32)-1) {
        rendererReleaseGBuffer(r, r->activeGBuffer);
        r->activeGBuffer = (u32)-1;
    }
    r->useDeferredRendering = false;
    INFO("Deferred rendering disabled");
}

// True between rendererBeginDeferredPass and rendererEndDeferredPass when the Overdraw view
// changed the GL state, so the End call knows to undo it.
static b8 s_overdrawStateOn = false;
// Begin calls that opened the Geometry GPU pass and are waiting for their End. End closes only
// those: Begin returns early without a G-buffer, and End must not then pop someone else's pass.
static u32 s_geometryPassOpen = 0;

DAPI void rendererBeginDeferredPass(Renderer *r)
{
    if (!r || r->activeGBuffer == (u32)-1) return;

    GBuffer *gb = (GBuffer *)bufferGet(&r->gBuffers, r->activeGBuffer);
    if (!gb) return;

    profileGpuPassBegin(GPU_PASS_GEOMETRY);
    s_geometryPassOpen++;

    glBindFramebuffer(GL_FRAMEBUFFER, gb->fbo);

    GLenum attachments[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
    glDrawBuffers(3, attachments);

    glStencilMask(0xFF);          // the clear below must reach the stencil byte
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    // Overdraw view: every fragment that is rasterised on a pixel adds one to that pixel's
    // stencil byte, hidden behind something nearer or not (the stencil op for "depth test
    // failed" counts too). Depth test and depth writes stay on, so the G-buffer depth the
    // later passes use is still right. A stencil counter instead of additive blending because
    // it needs no help from the fragment shader: the G-buffer shader, a project's own shader
    // or a plugin's custom draw all count the same way. It counts rasterised fragments, so it
    // is the cost with no early-Z help; a front-to-back draw order shades fewer than it shows.
    // GL_INCR stops at 255, which is far above the colour ramp's top.
    if (r->debugView == DEBUG_VIEW_OVERDRAW)
    {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_INCR, GL_INCR);   // stencil fail, depth fail, depth pass
        s_overdrawStateOn = true;
    }
}

DAPI void rendererEndDeferredPass(Renderer *r)
{
    if (!r) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (s_overdrawStateOn)
    {
        glDisable(GL_STENCIL_TEST);
        s_overdrawStateOn = false;
    }
    if (s_geometryPassOpen > 0)
    {
        s_geometryPassOpen--;
        profileGpuPassEnd();
    }
}

// Stand-in textures for the lighting pass, so no sampler is ever left on an empty unit.

// 1x1 black cube map, used when the renderer has no environment map.
static u32 defaultBlackCubeMap(void)
{
    static u32 handle = 0;
    if (handle != 0) return handle;

    const u8 blackPixel[4] = {0, 0, 0, 255};
    glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &handle);
    glTextureStorage2D(handle, 1, GL_RGBA8, 1, 1);
    for (GLint face = 0; face < 6; face++)
        glTextureSubImage3D(handle, 0, 0, 0, face, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, blackPixel);
    glTextureParameteri(handle, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(handle, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gpuLabel(GL_TEXTURE, handle, "Default black cube map");
    return handle;
}

// 1x1 unsigned-integer texture holding 0, for the lighting shader's stencil sampler
// (a usampler2D) whenever the overdraw view is not on.
static u32 defaultStencilTexture(void)
{
    static u32 handle = 0;
    if (handle != 0) return handle;

    const u8 zero = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &handle);
    glTextureStorage2D(handle, 1, GL_R8UI, 1, 1);
    glTextureSubImage2D(handle, 0, 0, 0, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE, &zero);
    glTextureParameteri(handle, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(handle, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gpuLabel(GL_TEXTURE, handle, "Default stencil stand-in texture");
    return handle;
}

DAPI void rendererLightingPass(Renderer *r, u32 lightingShader)
{
    if (!r || r->activeGBuffer == (u32)-1 || lightingShader == 0) return;

    GBuffer *gb = (GBuffer *)bufferGet(&r->gBuffers, r->activeGBuffer);
    if (!gb) return;

    profileGpuPassBegin(GPU_PASS_LIGHTING);

    glUseProgram(lightingShader);
    profileCountShaderBind();

    // Cache uniform locations — only query GL when shader changes
    static u32 s_cachedLightShader = 0;
    static i32 s_locGPos = -1, s_locGNorm = -1, s_locGAlbedo = -1, s_locEnvMap = -1, s_locDebugView = -1;
    if (lightingShader != s_cachedLightShader)
    {
        s_cachedLightShader = lightingShader;
        s_locGPos    = glGetUniformLocation(lightingShader, "gPosition");
        s_locGNorm   = glGetUniformLocation(lightingShader, "gNormal");
        s_locGAlbedo = glGetUniformLocation(lightingShader, "gAlbedoSpec");
        s_locEnvMap  = glGetUniformLocation(lightingShader, "envMap");
        s_locDebugView = glGetUniformLocation(lightingShader, "u_debugView");
    }

    // Debug view. A lighting shader without u_debugView (an old copy in a project's res/engine)
    // cannot show it: say so once instead of silently drawing the lit frame.
    if (r->debugView != DEBUG_VIEW_LIT)
    {
        static b8 s_reportedNoDebugUniform = false;
        if (s_locDebugView == -1 && !s_reportedNoDebugUniform)
        {
            WARN("rendererLightingPass: the lighting shader has no u_debugView; debug view %s is not shown. "
                 "Update the project's res/engine/deferred_lighting.frag.", debugViewName(r->debugView));
            s_reportedNoDebugUniform = true;
        }
        if (s_locDebugView != -1) glUniform1i(s_locDebugView, (GLint)r->debugView);
    }

    // Bind GBuffer textures to sequential texture units
    glBindTextureUnit(0, gb->positionTex);
    glUniform1i(s_locGPos, 0);

    glBindTextureUnit(1, gb->normalTex);
    glUniform1i(s_locGNorm, 1);

    glBindTextureUnit(2, gb->albedoSpecTex);
    glUniform1i(s_locGAlbedo, 2);

    // Bind environment cubemap for IBL reflections (unit 3). With no environment map a
    // black cube map is bound: it samples black like an empty unit did, without the
    // driver's "texture object (0)" message on every frame.
    u32 envMapTex = r->envMapTex;
    if (envMapTex == 0) envMapTex = defaultBlackCubeMap();
    glBindTextureUnit(3, envMapTex);
    glUniform1i(s_locEnvMap, 3);
    for (u32 t = 0; t < 4; t++) profileCountTextureBind();   // the four binds above

    // Overdraw view: the stencil byte of the G-buffer depth texture is read as a texture
    // (unit 4, fixed by layout(binding = 4) in the shader). Texture mode is restored below.
    // Every other view does not read it, but the sampler is still in the shader, so the
    // unit gets a 1x1 stand-in instead of nothing (same driver message otherwise).
    b8 readStencil = (r->debugView == DEBUG_VIEW_OVERDRAW);
    if (readStencil)
    {
        glTextureParameteri(gb->depthTex, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_STENCIL_INDEX);
        glBindTextureUnit(4, gb->depthTex);
        profileCountTextureBind();
    }
    else
    {
        glBindTextureUnit(4, defaultStencilTexture());
    }

    // Ensure light SSBO is bound for the lighting shader
    if (r->lightSSBO)
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, r->lightSSBO);

    // Disable depth writes so the fullscreen quad doesn't pollute the depth buffer
    glDisable(GL_DEPTH_TEST);

    // Render full-screen quad
    static u32 quadVAO = 0, quadVBO = 0;
    if (quadVAO == 0) {
        f32 quadVertices[] = {
            // positions   // texCoords
            -1.0f,  1.0f,  0.0f, 1.0f,
            -1.0f, -1.0f,  0.0f, 0.0f,
             1.0f, -1.0f,  1.0f, 0.0f,

            -1.0f,  1.0f,  0.0f, 1.0f,
             1.0f, -1.0f,  1.0f, 0.0f,
             1.0f,  1.0f,  1.0f, 1.0f,
        };
        glCreateBuffers(1, &quadVBO);
        glNamedBufferData(quadVBO, sizeof(quadVertices), quadVertices, GL_STATIC_DRAW);
        const GLuint QUAD_BINDING = 0;
        glCreateVertexArrays(1, &quadVAO);
        glVertexArrayVertexBuffer(quadVAO, QUAD_BINDING, quadVBO, 0, 4 * sizeof(f32));
        glEnableVertexArrayAttrib(quadVAO, 0);
        glVertexArrayAttribFormat(quadVAO, 0, 2, GL_FLOAT, GL_FALSE, 0);
        glVertexArrayAttribBinding(quadVAO, 0, QUAD_BINDING);
        glEnableVertexArrayAttrib(quadVAO, 1);
        glVertexArrayAttribFormat(quadVAO, 1, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(f32));
        glVertexArrayAttribBinding(quadVAO, 1, QUAD_BINDING);
        gpuLabel(GL_VERTEX_ARRAY, quadVAO, "Full-screen quad VAO");
        gpuLabel(GL_BUFFER, quadVBO, "Full-screen quad VBO");
    }

    glBindVertexArray(quadVAO);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    g_drawCalls++;
    g_triangles += 2;
    g_vertices  += 6;

    // Put the depth texture back to reading depth, and leave the lighting shader with the
    // lit view: the editor's preview renderer uses the same program and does not set u_debugView.
    if (readStencil)
    {
        glTextureParameteri(gb->depthTex, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
        glBindTextureUnit(4, defaultStencilTexture());
    }
    if (r->debugView != DEBUG_VIEW_LIT && s_locDebugView != -1)
        glUniform1i(s_locDebugView, DEBUG_VIEW_LIT);

    glEnable(GL_DEPTH_TEST);

    // Blit GBuffer depth into the current framebuffer so subsequent forward
    // passes (skybox, gizmos) have correct depth information. By name: no binding changes.
    // Callers bind their target with GL_FRAMEBUFFER first (read and draw), so the read
    // binding is left as the old code left it.
    {
        GLint drawFBO = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFBO);
        glBlitNamedFramebuffer(gb->fbo, (GLuint)drawFBO,
                               0, 0, (GLint)gb->width, (GLint)gb->height,
                               0, 0, (GLint)gb->width, (GLint)gb->height,
                               GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    }

    // GL_ACTIVE_TEXTURE is no longer reset to unit 0 here: nothing in the engine changes it
    // now (glBindTextureUnit), and draws that sample unit 0 bind it themselves.
    profileGpuPassEnd();
}



//=====================================================================================================================
// Frustum culling helpers (Gribb-Hartmann method, column-major VP matrix)
// vp.m[col][row] — extract planes so that dot(plane, worldPos) >= 0 is inside
static void frustumExtract(const Mat4 *vp, Frustum *out)
{
    // Column-major: vp->m[col][row]
    // Left:   clip.x + clip.w >= 0   →  row0 + row3
    // Right:  clip.w - clip.x >= 0   →  row3 - row0
    // Bottom: clip.y + clip.w >= 0
    // Top:    clip.w - clip.y >= 0
    // Near:   clip.z + clip.w >= 0
    // Far:    clip.w - clip.z >= 0
    for (u32 c = 0; c < 3; c++)
    {
        u32 base = c * 2;
        // + side
        out->p[base  ].a = vp->m[0][c] + vp->m[0][3];
        out->p[base  ].b = vp->m[1][c] + vp->m[1][3];
        out->p[base  ].c = vp->m[2][c] + vp->m[2][3];
        out->p[base  ].d = vp->m[3][c] + vp->m[3][3];
        // - side
        out->p[base+1].a = vp->m[0][3] - vp->m[0][c];
        out->p[base+1].b = vp->m[1][3] - vp->m[1][c];
        out->p[base+1].c = vp->m[2][3] - vp->m[2][c];
        out->p[base+1].d = vp->m[3][3] - vp->m[3][c];
    }
    // Normalize planes so the distance formula works for sphere testing
    for (u32 i = 0; i < 6; i++)
    {
        f32 len = sqrtf(out->p[i].a*out->p[i].a + out->p[i].b*out->p[i].b + out->p[i].c*out->p[i].c);
        if (len > 1e-6f) { f32 inv = 1.0f/len; out->p[i].a*=inv; out->p[i].b*=inv; out->p[i].c*=inv; out->p[i].d*=inv; }
    }
}

// Returns false when the sphere is entirely outside at least one plane → cull it
static b8 frustumTestSphere(const Frustum *f, f32 cx, f32 cy, f32 cz, f32 r)
{
    for (u32 i = 0; i < 6; i++)
        if (f->p[i].a*cx + f->p[i].b*cy + f->p[i].c*cz + f->p[i].d < -r)
            return false;
    return true;
}

// Instanced draw for one mesh — handles buffered and standalone meshes
static void drawMeshInstanced(Mesh *mesh, u32 instanceCount)
{
    if (!mesh || mesh->vao == 0 || mesh->drawCount == 0 || instanceCount == 0) return;
    if (mesh->vao != s_lastBoundVAO) { glBindVertexArray(mesh->vao); s_lastBoundVAO = mesh->vao; profileCountVAOBind(); }
    if (mesh->buffered)
        glDrawElementsInstancedBaseVertex(GL_TRIANGLES, (GLsizei)mesh->drawCount,
            GL_UNSIGNED_INT, (void*)(uintptr_t)((u64)mesh->firstIndex * sizeof(u32)),
            (GLsizei)instanceCount, (GLint)mesh->baseVertex);
    else
    {
        if (mesh->ebo) glDrawElementsInstanced(GL_TRIANGLES, (GLsizei)mesh->drawCount, GL_UNSIGNED_INT, 0, (GLsizei)instanceCount);
        else           glDrawArraysInstanced(GL_TRIANGLES, 0, (GLsizei)mesh->drawCount, (GLsizei)instanceCount);
    }
    g_drawCalls++;
    profileCountInstancedDraw();
    g_triangles += (mesh->drawCount / 3) * instanceCount;
    g_vertices  += mesh->drawCount * instanceCount;
}

//=====================================================================================================================
// Direct instanced mesh submission
// rendererSubmitInstance — queue one entity; rendererFlushInstancedModels — batch draw all queued

// Per-model submission queue — lives in static storage, reset each flush
#define SUBMIT_MAX_GROUPS  256
#define SUBMIT_MAX_TOTAL   131072   // must be <= RENDERER_MAX_INSTANCE

typedef struct { u32 modelID; u32 base; u32 count; } SubmitGroup;
static SubmitGroup s_submitGroups[SUBMIT_MAX_GROUPS];
static u32         s_submitGroupCount = 0;
static u32         s_submitTotal = 0;

// Flat submission list — (modelID, Mat4) pairs, appended in any order.
// Flush groups them by modelID in a single pass using the group count/base table.
typedef struct { u32 modelID; Mat4 mat; } SubmitEntry;
static SubmitEntry s_submitList[SUBMIT_MAX_TOTAL];

void rendererSubmitInstance(Renderer *r, u32 modelID, const Transform *t)
{
    if (!r || !t || modelID == (u32)-1 || s_submitTotal >= SUBMIT_MAX_TOTAL) return;
    if (!resources || modelID >= resources->modelUsed) return;

    s_submitList[s_submitTotal].modelID = modelID;
    s_submitList[s_submitTotal].mat     = getModel(t);
    s_submitTotal++;

    // Track count per group (base is assigned at flush)
    u32 g = s_submitGroupCount;
    for (u32 k = 0; k < s_submitGroupCount; k++)
        if (s_submitGroups[k].modelID == modelID) { g = k; break; }
    if (g == s_submitGroupCount)
    {
        if (s_submitGroupCount >= SUBMIT_MAX_GROUPS) { s_submitTotal--; return; }
        s_submitGroups[g].modelID = modelID;
        s_submitGroups[g].count   = 0;
        s_submitGroups[g].base    = 0; // assigned at flush
        s_submitGroupCount++;
    }
    s_submitGroups[g].count++;
}

void rendererFlushInstancedModels(Renderer *r)
{
    if (!r || s_submitGroupCount == 0 || s_submitTotal == 0) return;

    u32 shader = r->defaultShader;
    if (shader == 0) { s_submitGroupCount = 0; s_submitTotal = 0; return; }

    // Get default instance buffer
    u32 ibSlot = r->defaultIBuffer;
    if (ibSlot == (u32)-1 || !bufferIsOccupied(&r->instanceBuffers, ibSlot)) { s_submitGroupCount = 0; s_submitTotal = 0; return; }
    InstanceBuffer *ibuf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, ibSlot);
    if (!ibuf || !ibuf->ready) { s_submitGroupCount = 0; s_submitTotal = 0; return; }

    // Cache the uniform location per shader to avoid per-frame driver queries
    static u32 s_cachedFlushShader = 0;
    static i32 s_flushModelBaseLoc = -1;
    if (shader != s_cachedFlushShader)
    {
        s_cachedFlushShader = shader;
        s_flushModelBaseLoc = glGetUniformLocation(shader, "u_modelBaseIndex");
    }
    i32 modelBaseLoc = s_flushModelBaseLoc;
    if (modelBaseLoc == -1 || ibuf->count + s_submitTotal > ibuf->capacity)
    {
        s_submitGroupCount = 0; s_submitTotal = 0;
        return;
    }

    // Assign SSBO base offsets per group, then scatter transforms into contiguous slots
    u32 ssboBase = ibuf->count;
    u32 running = 0;
    for (u32 g = 0; g < s_submitGroupCount; g++)
    {
        s_submitGroups[g].base = ssboBase + running;
        running += s_submitGroups[g].count;
        s_submitGroups[g].count = 0; // reuse as write cursor below
    }
    // Write each submitted entry into its group's contiguous slot
    for (u32 i = 0; i < s_submitTotal; i++)
    {
        u32 mid = s_submitList[i].modelID;
        for (u32 g = 0; g < s_submitGroupCount; g++)
        {
            if (s_submitGroups[g].modelID == mid)
            {
                ibuf->data[s_submitGroups[g].base + s_submitGroups[g].count] = s_submitList[i].mat;
                s_submitGroups[g].count++;
                break;
            }
        }
    }
    // Flush the written range so the GPU sees the new data (explicit flush mode)
    instanceBufferFlushRange(ibuf, ssboBase, s_submitTotal);

    // Also flush model SSBO if active
    if (r->modelSSBO)
    {
        modelSSBOEndFrame(r->modelSSBO);
    }

    ibuf->count += s_submitTotal;

    glUseProgram(shader);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, ibuf->buffer[ibuf->writeIdx]);
    MaterialUniforms matUniforms = getMaterialUniforms(shader);

    //=====================================================================================================================
    // INDIRECT RENDERING PATH — build indirect command buffer instead of per-model loops
    if (r->indirectBuffer)
    {
        indirectBufferReset(r->indirectBuffer);
        
        // Build indirect command for each mesh in each model group
        for (u32 g = 0; g < s_submitGroupCount; g++)
        {
            u32 mid = s_submitGroups[g].modelID;
            u32 instanceCount = s_submitGroups[g].count;
            if (instanceCount == 0 || mid >= resources->modelUsed) continue;

            Model *model = &resources->modelBuffer[mid];
            u32 modelSSBOBase = s_submitGroups[g].base;

            // Add one indirect command per mesh in this model
            for (u32 m = 0; m < model->meshCount; m++)
            {
                u32 mi = model->meshIndices[m];
                if (mi >= resources->meshUsed) continue;

                Mesh *mesh = &resources->meshBuffer[mi];
                if (!mesh || mesh->vao == 0) continue;

                // Add command: one draw call for this mesh with all instances using shared model matrices
                indirectBufferAddCommand(r->indirectBuffer, mid,
                                        mesh->firstIndex,      // firstIndex in global IBO
                                        mesh->drawCount,       // index count per instance
                                        mesh->baseVertex,      // baseVertex in global VBO
                                        modelSSBOBase);        // gl_BaseInstance offset

                // Update material for this mesh (deferred until dispatch if needed)
                u32 matIdx = model->materialIndices[m];
                Material *meshMaterial = (matIdx < resources->materialUsed) ? &resources->materialBuffer[matIdx] : NULL;
                updateMaterial(meshMaterial, &matUniforms);
            }
        }

        // Upload and dispatch all commands in one GPU call
        indirectBufferUpload(r->indirectBuffer);
        indirectBufferDispatch(r->indirectBuffer, shader);
    }
    else
    {
        // FALLBACK PATH — original per-model loop (if indirect buffer unavailable)
        for (u32 g = 0; g < s_submitGroupCount; g++)
        {
            u32 mid = s_submitGroups[g].modelID;
            u32 cnt = s_submitGroups[g].count;
            if (cnt == 0 || mid >= resources->modelUsed) continue;

            Model *model = &resources->modelBuffer[mid];
            glUniform1i(modelBaseLoc, (i32)(ssboBase + s_submitGroups[g].base));
            for (u32 m = 0; m < model->meshCount; m++)
            {
                u32 mi = model->meshIndices[m];
                if (mi >= resources->meshUsed) continue;
                Mesh *mesh = &resources->meshBuffer[mi];
                if (!mesh || mesh->vao == 0) continue;
                u32 matIdx = model->materialIndices[m];
                Material *meshMaterial = (matIdx < resources->materialUsed) ? &resources->materialBuffer[matIdx] : NULL;
                updateMaterial(meshMaterial, &matUniforms);
                drawMeshInstanced(mesh, cnt);
            }
        }

        // Fence after draw so next frame's advance() knows when GPU is done reading
        if (ibuf->fences[ibuf->writeIdx])
            glDeleteSync((GLsync)ibuf->fences[ibuf->writeIdx]);
        ibuf->fences[ibuf->writeIdx] = (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

        glUniform1i(modelBaseLoc, -1);
    }

    s_submitGroupCount = 0;
    s_submitTotal = 0;
}

//=====================================================================================================================
// Renderable store draw
//
// Draws the renderable store (renderables.c) with its own simple path instead of
// rendererSubmitInstance / rendererFlushInstancedModels, whose known bugs (last-wins
// material on the indirect path, double-added base, missing fence) are listed in
// docs/docs/critique/renderer.md.

#define RENDER_MAX_DRAW_GROUPS 256   // distinct (model, material) pairs drawn per frame

typedef struct
{
    u32 modelID;
    u32 materialID;   // RENDER_MATERIAL_FROM_MODEL, or one material for every mesh
    u32 count;        // visible renderables in this group
    u32 base;         // first instance-buffer slot of this group
    u32 cursor;       // next instance-buffer slot to write
} RenderDrawGroup;

// Renderables skipped this frame, by reason.
typedef struct
{
    u32 badModel;         // model id not loaded
    u32 staleTransform;   // the transform it points at was destroyed
    u32 groupOverflow;    // more than RENDER_MAX_DRAW_GROUPS (model, material) pairs
} RenderSkipCounts;

static RenderSkipCounts s_lastRenderSkips;

// WARN when the skip counts change: the frame a problem starts, and again when it
// grows or shrinks. Never silent, and a steady problem does not print every frame.
static void reportRenderableSkips(RenderSkipCounts skips)
{
    b8 changed = skips.badModel       != s_lastRenderSkips.badModel
              || skips.staleTransform != s_lastRenderSkips.staleTransform
              || skips.groupOverflow  != s_lastRenderSkips.groupOverflow;
    s_lastRenderSkips = skips;
    if (!changed) return;
    if (skips.badModel == 0 && skips.staleTransform == 0 && skips.groupOverflow == 0) return;

    WARN("rendererDrawRenderables: not drawn: %u with an unloaded model, %u with a destroyed "
         "transform, %u over the %u (model, material) group limit",
         skips.badModel, skips.staleTransform, skips.groupOverflow, RENDER_MAX_DRAW_GROUPS);
}

static Transform transformAtSlot(u32 t)
{
    Transform out;
    out.pos   = (Vec3){transforms->posX[t], transforms->posY[t], transforms->posZ[t]};
    out.rot   = transforms->rotation[t];
    out.scale = transforms->scale[t];
    return out;
}

// Sphere test: largest scale axis times the model's bounding radius (radius 1 when
// the model has none).
static b8 renderableInFrustum(const Frustum *frustum, const Model *model, u32 t)
{
    Vec3 s = transforms->scale[t];
    f32 radius = fabsf(s.x);
    if (fabsf(s.y) > radius) radius = fabsf(s.y);
    if (fabsf(s.z) > radius) radius = fabsf(s.z);
    if (model->boundingRadius > 0.0f) radius *= model->boundingRadius;
    return frustumTestSphere(frustum, transforms->posX[t], transforms->posY[t], transforms->posZ[t], radius);
}

// Group index for (model, material), adding a new group if needed. -1 when full.
static i32 findOrAddDrawGroup(RenderDrawGroup *groups, u32 *groupCount, u32 modelID, u32 materialID)
{
    // ponytail: linear scan per renderable, O(visible x groups). Add a model id ->
    // group lookup table if many distinct models show up.
    for (u32 g = 0; g < *groupCount; g++)
    {
        if (groups[g].modelID == modelID && groups[g].materialID == materialID)
            return (i32)g;
    }
    if (*groupCount >= RENDER_MAX_DRAW_GROUPS) return -1;

    u32 g = (*groupCount)++;
    groups[g].modelID    = modelID;
    groups[g].materialID = materialID;
    groups[g].count      = 0;
    groups[g].base       = 0;
    groups[g].cursor     = 0;
    return (i32)g;
}

// Draw every mesh of the model with its own material (or the override).
// instanceCount 0 means one plain draw using the 'model' uniform.
static void drawRenderableModel(const Model *model, u32 materialID, MaterialUniforms *unis,
                                u32 instanceCount)
{
    for (u32 m = 0; m < model->meshCount; m++)
    {
        u32 meshIndex = model->meshIndices[m];
        if (meshIndex >= resources->meshUsed) continue;
        Mesh *mesh = &resources->meshBuffer[meshIndex];
        if (mesh->vao == 0) continue;

        u32 matIdx = model->materialIndices[m];
        if (materialID != RENDER_MATERIAL_FROM_MODEL) matIdx = materialID;
        // No material: NULL draws plain white instead of reusing the last one bound.
        Material *material = (matIdx < resources->materialUsed) ? &resources->materialBuffer[matIdx] : NULL;
        updateMaterial(material, unis);

        if (instanceCount > 0) drawMeshInstanced(mesh, instanceCount);
        else                   drawMesh(mesh);
    }
}

// One instanced draw per mesh per group. Each group's matrices sit in one run of
// the instance buffer, after whatever was written earlier this frame.
static void drawRenderablesInstanced(InstanceBuffer *ibuf, i32 modelBaseLoc, MaterialUniforms *unis,
                                     RenderDrawGroup *groups, u32 groupCount,
                                     const u32 *visibleSlots, const u16 *visibleGroup, u32 visibleCount)
{
    u32 next = ibuf->count;
    for (u32 g = 0; g < groupCount; g++)
    {
        groups[g].base   = next;
        groups[g].cursor = next;
        next += groups[g].count;
    }

    for (u32 v = 0; v < visibleCount; v++)
    {
        RenderDrawGroup *group = &groups[visibleGroup[v]];
        u32 t = transformIndex(renderables->transform[visibleSlots[v]]);
        Transform tr = transformAtSlot(t);
        ibuf->data[group->cursor++] = getModel(&tr);
    }
    instanceBufferFlushRange(ibuf, ibuf->count, visibleCount);
    ibuf->count += visibleCount;

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, ibuf->buffer[ibuf->writeIdx]);
    for (u32 g = 0; g < groupCount; g++)
    {
        const Model *model = &resources->modelBuffer[groups[g].modelID];
        glUniform1i(modelBaseLoc, (i32)groups[g].base);
        drawRenderableModel(model, groups[g].materialID, unis, groups[g].count);
    }
    glUniform1i(modelBaseLoc, -1);

    // Next frame's instanceBufferAdvance waits on this before overwriting the buffer.
    if (ibuf->fences[ibuf->writeIdx])
        glDeleteSync((GLsync)ibuf->fences[ibuf->writeIdx]);
    ibuf->fences[ibuf->writeIdx] = (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

// One draw per renderable. Used when the shader has no u_modelBaseIndex or the
// instance buffer is missing or full. Correct, just more draw calls.
static void drawRenderablesOneByOne(u32 shader, i32 modelBaseLoc, MaterialUniforms *unis,
                                    const u32 *visibleSlots, u32 visibleCount)
{
    if (modelBaseLoc != -1) glUniform1i(modelBaseLoc, -1);
    for (u32 v = 0; v < visibleCount; v++)
    {
        u32 slot = visibleSlots[v];
        Transform tr = transformAtSlot(transformIndex(renderables->transform[slot]));
        updateShaderModel(shader, tr);
        drawRenderableModel(&resources->modelBuffer[renderables->modelID[slot]],
                            renderables->materialID[slot], unis, 0);
    }
    s_lastBoundVAO = 0;     // drawMesh bound VAOs behind the cache's back
}

static void drawRenderablesBody(Renderer *r)
{
    if (!r || !resources)
    {
        ERROR("rendererDrawRenderables: NULL renderer or no resource manager");
        return;
    }
    if (!renderables || renderables->liveCount == 0) return;   // nothing to draw

    u32 shader = r->defaultShader;
    if (shader == 0)
    {
        static b8 s_reportedNoShader = false;
        if (!s_reportedNoShader)
            ERROR("rendererDrawRenderables: renderer has no default shader; renderables are not drawn");
        s_reportedNoShader = true;
        return;
    }

    RenderableStore *rs = renderables;
    u32 *visibleSlots = (u32 *)frameAlloc(sizeof(u32) * rs->liveCount);
    u16 *visibleGroup = (u16 *)frameAlloc(sizeof(u16) * rs->liveCount);
    if (!visibleSlots || !visibleGroup) return;    // frameAlloc logged the ERROR

    // Pass 1: pick what to draw and group it by (model, material).
    RenderDrawGroup  groups[RENDER_MAX_DRAW_GROUPS];
    u32              groupCount   = 0;
    u32              visibleCount = 0;
    RenderSkipCounts skips        = {0, 0, 0};
    for (u32 slot = 0; slot < rs->highWater; slot++)
    {
        if (!rs->alive[slot] || !rs->visible[slot]) continue;

        u32 modelID = rs->modelID[slot];
        if (modelID >= resources->modelUsed) { skips.badModel++; continue; }
        TransformID transform = rs->transform[slot];
        if (!transformIsValid(transform)) { skips.staleTransform++; continue; }

        const Model *model = &resources->modelBuffer[modelID];
        if (r->hasFrustum && !renderableInFrustum(&r->frustum, model, transformIndex(transform)))
            continue;

        i32 g = findOrAddDrawGroup(groups, &groupCount, modelID, rs->materialID[slot]);
        if (g < 0) { skips.groupOverflow++; continue; }

        groups[g].count++;
        visibleSlots[visibleCount] = slot;
        visibleGroup[visibleCount] = (u16)g;
        visibleCount++;
    }
    reportRenderableSkips(skips);
    if (visibleCount == 0) return;

    // Pass 2: draw.
    glUseProgram(shader);
    profileCountShaderBind();
    MaterialUniforms unis = getMaterialUniforms(shader);
    s_lastBoundVAO = 0;     // earlier drawMesh calls may have bound a VAO the cache does not know about

    i32 modelBaseLoc = glGetUniformLocation(shader, "u_modelBaseIndex");
    InstanceBuffer *ibuf = NULL;
    if (r->defaultIBuffer != (u32)-1 && bufferIsOccupied(&r->instanceBuffers, r->defaultIBuffer))
        ibuf = (InstanceBuffer *)bufferGet(&r->instanceBuffers, r->defaultIBuffer);

    b8 canInstance = ibuf && ibuf->ready && modelBaseLoc != -1
                  && ibuf->count + visibleCount <= ibuf->capacity;
    if (canInstance)
        drawRenderablesInstanced(ibuf, modelBaseLoc, &unis, groups, groupCount,
                                 visibleSlots, visibleGroup, visibleCount);
    else
        drawRenderablesOneByOne(shader, modelBaseLoc, &unis, visibleSlots, visibleCount);
}

// The renderable draw is a pass by itself. Inside rendererBeginDeferredPass it is part of
// that Geometry pass (a repeated Begin of the same pass only counts); in forward mode it is the
// whole Geometry pass.
void rendererDrawRenderables(Renderer *r)
{
    profileGpuPassBegin(GPU_PASS_GEOMETRY);
    drawRenderablesBody(r);
    profileGpuPassEnd();
}

void rendererSetActiveCamera(Renderer *r, u32 index)
{
    if (!r || !bufferIsOccupied(&r->cameras, index))
    {
        WARN("rendererSetActiveCamera: slot %u is not occupied", index);
        return;
    }
    r->activeCamera = index;
}

Camera *rendererGetCamera(Renderer *r, u32 index)
{
    if (!r || !bufferIsOccupied(&r->cameras, index)) return NULL;
    return (Camera *)bufferGet(&r->cameras, index);
}

u32 rendererGetActiveCamera(Renderer *r)
{
    if (!r) return (u32)-1;
    return r->activeCamera;
}

// Points every shader at this camera: uploads its view, projection and position to
// the core UBO and re-extracts the culling frustum. For a frame that draws the scene
// from more than one camera (the editor's Viewport and Game panels): call it after
// rendererBeginFrame, once before each picture. rendererBeginFrame itself does the
// same for the active camera only.
void rendererUseCamera(Renderer *r, const Camera *cam)
{
    if (!r || !cam)
    {
        ERROR("rendererUseCamera: NULL renderer or camera");
        return;
    }
    Mat4 view = getView(cam, false);
    updateCoreShaderUBO(r->time, &cam->pos, &view, &cam->projection);

    Mat4 vp = getViewProjection(cam);
    frustumExtract(&vp, &r->frustum);
    r->hasFrustum = true;
}

// ---- Lights SSBO (binding point 3) ----

typedef struct
{
    u32 count;
    u32 _pad[3];
    GPULight lights[MAX_LIGHTS];
} LightSSBOData;

void rendererUploadLights(Renderer *r, const GPULight *lights, u32 count)
{
    if (!r) return;
    if (count > MAX_LIGHTS) count = MAX_LIGHTS;

    // A scene with no lights gets one default "sun". Without it every face is
    // the same flat colour, so a box standing on a floor cannot be seen at all.
    // Add any light to the scene and this one is no longer used.
    // ponytail: a scene cannot ask for zero lights. Add a flag if a game needs true darkness.
    GPULight defaultSun;
    if (count == 0)
    {
        memset(&defaultSun, 0, sizeof(defaultSun));
        defaultSun.type      = LIGHT_TYPE_DIRECTIONAL;
        defaultSun.dirX      = -0.4f;   // from above, front and a little to the side,
        defaultSun.dirY      = -1.0f;   // so top, front and side faces get different brightness
        defaultSun.dirZ      = -0.6f;
        defaultSun.colorR    = 1.0f;
        defaultSun.colorG    = 0.97f;
        defaultSun.colorB    = 0.92f;
        defaultSun.intensity = 2.0f;
        lights = &defaultSun;
        count  = 1;
    }

    if (r->lightSSBO == 0)
    {
        glCreateBuffers(1, &r->lightSSBO);
        glNamedBufferData(r->lightSSBO, sizeof(LightSSBOData), NULL, GL_DYNAMIC_DRAW);
        gpuLabel(GL_BUFFER, r->lightSSBO, "Light SSBO");
    }

    LightSSBOData *data = (LightSSBOData *)frameAlloc(sizeof(LightSSBOData));
    if (!data) return;
    memset(data, 0, sizeof(LightSSBOData));
    data->count = count;
    if (count > 0)
        memcpy(data->lights, lights, sizeof(GPULight) * count);

    glNamedBufferSubData(r->lightSSBO, 0, sizeof(u32) * 4 + sizeof(GPULight) * count, data);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, r->lightSSBO);

    r->lightCount = count;
}

u32 rendererGetLightSSBO(Renderer *r)
{
    if (!r) return 0;
    return r->lightSSBO;
}
