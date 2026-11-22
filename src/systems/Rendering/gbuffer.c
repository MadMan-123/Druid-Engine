
#include "../../../include/druid.h"

GBuffer createGBuffer(u32 width, u32 height)
{
    GBuffer gb;
    glGenFramebuffers(1, &gb.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, gb.fbo);

    // RT0: Position (RGB) + Metallic (A)
    glGenTextures(1, &gb.positionTex);
    glBindTexture(GL_TEXTURE_2D, gb.positionTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gb.positionTex, 0);

    // RT1: Normal (RGB) + Roughness (A)
    glGenTextures(1, &gb.normalTex);
    glBindTexture(GL_TEXTURE_2D, gb.normalTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, gb.normalTex, 0);

    // RT2: Albedo (RGB) + Transparency (A)
    glGenTextures(1, &gb.albedoSpecTex);
    glBindTexture(GL_TEXTURE_2D, gb.albedoSpecTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, gb.albedoSpecTex, 0);

    // Depth + stencil texture. The stencil byte is the overdraw counter of the Overdraw debug
    // view (see rendererBeginDeferredPass). It costs no extra memory: D24 is stored in 32 bits
    // anyway, and D24S8 uses the spare byte. It also matches the viewport framebuffers' depth
    // format, which the depth blit in rendererLightingPass needs.
    glGenTextures(1, &gb.depthTex);
    glBindTexture(GL_TEXTURE_2D, gb.depthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, gb.depthTex, 0);

    // Tell OpenGL which color attachments we'll use
    GLenum attachments[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
    glDrawBuffers(3, attachments);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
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

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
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
