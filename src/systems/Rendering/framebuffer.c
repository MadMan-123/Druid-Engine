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

// Makes fb->texture at fb's size and format and attaches it as colour 0.
// fb->internalFormat must be a sized format (GL_RGBA8, ...): immutable storage takes no other.
static void createColorTexture(Framebuffer *fb)
{
    glCreateTextures(GL_TEXTURE_2D, 1, &fb->texture);
    glTextureStorage2D(fb->texture, 1, fb->internalFormat, (GLsizei)fb->width, (GLsizei)fb->height);
    glTextureParameteri(fb->texture, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(fb->texture, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glNamedFramebufferTexture(fb->fbo, GL_COLOR_ATTACHMENT0, fb->texture, 0);
}

static void checkFramebufferComplete(const Framebuffer *fb, const c8 *caller)
{
    GLenum status = glCheckNamedFramebufferStatus(fb->fbo, GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        ERROR("%s: incomplete framebuffer 0x%X (%s, %ux%u)", caller, status, fb->name, fb->width, fb->height);
}

Framebuffer createFramebuffer(u32 width, u32 height, GLenum internalFormat, b8 hasDepth)
{
    Framebuffer fb = {0};
    fb.width = width;
    fb.height = height;
    fb.internalFormat = internalFormat;
    fb.hasDepth = hasDepth;

    glCreateFramebuffers(1, &fb.fbo);
    snprintf(fb.name, sizeof(fb.name), "Framebuffer %u", fb.fbo);   // until framebufferSetName

    createColorTexture(&fb);

    if (hasDepth)
    {
        glCreateRenderbuffers(1, &fb.rbo);
        glNamedRenderbufferStorage(fb.rbo, GL_DEPTH24_STENCIL8, (GLsizei)width, (GLsizei)height);
        glNamedFramebufferRenderbuffer(fb.fbo, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, fb.rbo);
    }

    checkFramebufferComplete(&fb, "createFramebuffer");
    describeFramebuffer(&fb);
    return fb;
}

void resizeFramebuffer(Framebuffer *fb, u32 width, u32 height)
{
    if (!fb)  return;
    if (fb->width == width && fb->height == height) return;
    fb->width = width; fb->height = height;

    // The colour texture has immutable storage, so a new size needs a new texture (and maybe
    // a new GL name). The old name leaves the render target list first; describeFramebuffer
    // lists and labels the new one. Code that shows the picture (ImGui::Image) reads
    // fb->texture every frame, after this has run.
    // The depth entry leaves too, so describeFramebuffer adds colour and depth back as a pair
    // (at the end of the list; the list is in the order entries were added).
    profileRenderTargetRemove(GPU_TARGET_TEXTURE, fb->texture);
    profileRenderTargetRemove(GPU_TARGET_RENDERBUFFER, fb->rbo);
    glDeleteTextures(1, &fb->texture);
    createColorTexture(fb);   // attaching it releases the old texture's last reference

    // A renderbuffer can be given new storage in place: same name, same attachment.
    if (fb->hasDepth && fb->rbo != 0)
        glNamedRenderbufferStorage(fb->rbo, GL_DEPTH24_STENCIL8, (GLsizei)width, (GLsizei)height);

    checkFramebufferComplete(fb, "resizeFramebuffer");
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
