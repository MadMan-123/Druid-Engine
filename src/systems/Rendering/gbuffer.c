
#include "../../../include/druid.h"

// One G-buffer image: immutable storage of one level, nearest filtering (it is read one texel
// per pixel). Colour targets also clamp at the edges; the depth texture keeps the default wrap.
static u32 createGBufferTexture(GLenum internalFormat, u32 width, u32 height, b8 clampToEdge)
{
    u32 tex = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    glTextureStorage2D(tex, 1, internalFormat, (GLsizei)width, (GLsizei)height);
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (clampToEdge)
    {
        glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return tex;
}

// There is no resize: a new size is a new G-buffer (rendererEnableDeferred and the editor's
// Game panel release the old one and create another), which immutable storage needs anyway.
GBuffer createGBuffer(u32 width, u32 height)
{
    GBuffer gb;
    glCreateFramebuffers(1, &gb.fbo);

    // RT0: Position (RGB) + Metallic (A)
    gb.positionTex = createGBufferTexture(GL_RGBA16F, width, height, true);
    glNamedFramebufferTexture(gb.fbo, GL_COLOR_ATTACHMENT0, gb.positionTex, 0);

    // RT1: Normal (RGB) + Roughness (A)
    gb.normalTex = createGBufferTexture(GL_RGBA16F, width, height, true);
    glNamedFramebufferTexture(gb.fbo, GL_COLOR_ATTACHMENT1, gb.normalTex, 0);

    // RT2: Albedo (RGB) + Transparency (A)
    gb.albedoSpecTex = createGBufferTexture(GL_RGBA8, width, height, true);
    glNamedFramebufferTexture(gb.fbo, GL_COLOR_ATTACHMENT2, gb.albedoSpecTex, 0);

    // Depth + stencil texture. The stencil byte is the overdraw counter of the Overdraw debug
    // view (see rendererBeginDeferredPass). It costs no extra memory: D24 is stored in 32 bits
    // anyway, and D24S8 uses the spare byte. It also matches the viewport framebuffers' depth
    // format, which the depth blit in rendererLightingPass needs.
    gb.depthTex = createGBufferTexture(GL_DEPTH24_STENCIL8, width, height, false);
    glNamedFramebufferTexture(gb.fbo, GL_DEPTH_STENCIL_ATTACHMENT, gb.depthTex, 0);

    // Tell OpenGL which color attachments we'll use
    GLenum attachments[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
    glNamedFramebufferDrawBuffers(gb.fbo, 3, attachments);

    if (glCheckNamedFramebufferStatus(gb.fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        ERROR("GBuffer framebuffer not complete!");
    }

    gb.width  = width;
    gb.height = height;

    // Names for GPU captures and the render target list.
    gpuLabelf(GL_FRAMEBUFFER, gb.fbo,           "GBuffer %u FBO", gb.fbo);
    gpuLabelf(GL_TEXTURE, gb.positionTex,       "GBuffer %u position+metallic", gb.fbo);
    gpuLabelf(GL_TEXTURE, gb.normalTex,         "GBuffer %u normal+roughness", gb.fbo);
    gpuLabelf(GL_TEXTURE, gb.albedoSpecTex,     "GBuffer %u albedo+emissive", gb.fbo);
    gpuLabelf(GL_TEXTURE, gb.depthTex,          "GBuffer %u depth+stencil", gb.fbo);

    c8 name[48];
    snprintf(name, sizeof(name), "GBuffer %u position+metallic", gb.fbo);
    profileRenderTargetSet(GPU_TARGET_TEXTURE, gb.positionTex, name, width, height, GL_RGBA16F);
    snprintf(name, sizeof(name), "GBuffer %u normal+roughness", gb.fbo);
    profileRenderTargetSet(GPU_TARGET_TEXTURE, gb.normalTex, name, width, height, GL_RGBA16F);
    snprintf(name, sizeof(name), "GBuffer %u albedo+emissive", gb.fbo);
    profileRenderTargetSet(GPU_TARGET_TEXTURE, gb.albedoSpecTex, name, width, height, GL_RGBA8);
    snprintf(name, sizeof(name), "GBuffer %u depth+stencil", gb.fbo);
    profileRenderTargetSet(GPU_TARGET_TEXTURE, gb.depthTex, name, width, height, GL_DEPTH24_STENCIL8);

    return gb;
}

void destroyGBuffer(GBuffer *gb)
{
    if (!gb) return;
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, gb->positionTex);
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, gb->normalTex);
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, gb->albedoSpecTex);
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, gb->depthTex);
    glDeleteFramebuffers(1, &gb->fbo);
    glDeleteTextures(1, &gb->positionTex);
    glDeleteTextures(1, &gb->normalTex);
    glDeleteTextures(1, &gb->albedoSpecTex);
    glDeleteTextures(1, &gb->depthTex);
}
