#include "../../../include/druid.h"

// Names the GL objects (for GPU captures) and puts the images in the render target list.
// Called on create, on resize (the size changed) and from framebufferSetName (the name changed).
static void describeFramebuffer(const Framebuffer *fb)
{
    c8 text[48];

    gpuLabelf(GL_FRAMEBUFFER, fb->fbo, "%s FBO", fb->name);

    snprintf(text, sizeof(text), "%s color", fb->name);
    gpuLabel(GL_TEXTURE, fb->texture, text);
    profileRenderTargetSet(GPU_TARGET_TEXTURE, fb->texture, text, fb->width, fb->height, fb->internalFormat);

    if (fb->hasDepth && fb->rbo != 0)
    {
        snprintf(text, sizeof(text), "%s depth", fb->name);
        gpuLabel(GL_RENDERBUFFER, fb->rbo, text);
        profileRenderTargetSet(GPU_TARGET_RENDERBUFFER, fb->rbo, text, fb->width, fb->height, GL_DEPTH24_STENCIL8);
    }
}

void framebufferSetName(Framebuffer *fb, const c8 *name)
{
    if (!fb || fb->fbo == 0 || !name) return;
    snprintf(fb->name, sizeof(fb->name), "%s", name);
    describeFramebuffer(fb);
}

Framebuffer createFramebuffer(u32 width, u32 height, GLenum internalFormat, b8 hasDepth)
{
    Framebuffer fb = {0};
    fb.width = width;
    fb.height = height;
    fb.internalFormat = internalFormat;
    fb.hasDepth = hasDepth;

    glGenFramebuffers(1, &fb.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fb.fbo);

    glGenTextures(1, &fb.texture);
    glBindTexture(GL_TEXTURE_2D, fb.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fb.texture, 0);

    if (hasDepth)
    {
        glGenRenderbuffers(1, &fb.rbo);
        glBindRenderbuffer(GL_RENDERBUFFER, fb.rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, fb.rbo);
    }

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        ERROR("createFramebuffer: incomplete framebuffer 0x%X", status);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    snprintf(fb.name, sizeof(fb.name), "Framebuffer %u", fb.fbo);   // until framebufferSetName
    describeFramebuffer(&fb);
    return fb;
}

void resizeFramebuffer(Framebuffer *fb, u32 width, u32 height)
{
    if (!fb)  return;
    if (fb->width == width && fb->height == height) return;
    fb->width = width; fb->height = height;

    // resize texture
    glBindTexture(GL_TEXTURE_2D, fb->texture);
    glTexImage2D(GL_TEXTURE_2D, 0, fb->internalFormat, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    if (fb->hasDepth && fb->rbo != 0)
    {
        glBindRenderbuffer(GL_RENDERBUFFER, fb->rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    describeFramebuffer(fb);   // the list shows the new size
}

void bindFramebuffer(Framebuffer *fb)
{
    if (!fb) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fb->fbo);
    glViewport(0,0, fb->width, fb->height);
    profileCountFBOBind();
}

void unbindFramebuffer(void)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    profileCountFBOBind();
}

void destroyFramebuffer(Framebuffer *fb)
{
    if (!fb) return;
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, fb->texture);
    profileRenderTargetRemove(GPU_TARGET_RENDERBUFFER, fb->rbo);
    if (fb->texture) glDeleteTextures(1, &fb->texture);
    if (fb->rbo) glDeleteRenderbuffers(1, &fb->rbo);
    if (fb->fbo) glDeleteFramebuffers(1, &fb->fbo);
    fb->fbo = fb->texture = fb->rbo = 0;
}
