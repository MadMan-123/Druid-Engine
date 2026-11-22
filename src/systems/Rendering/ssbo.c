#include "../../../include/druid.h"

u32 createSSBO(u32 size, const void *data, GLenum usage)
{
    GLuint buf = 0;
    glCreateBuffers(1, &buf);
    glNamedBufferData(buf, size, data, usage);
    return (u32)buf;
}

void updateSSBO(u32 ssbo, u32 offset, u32 size, const void *data)
{
    if (ssbo == 0) return;
    glNamedBufferSubData(ssbo, offset, size, data);
}

void bindSSBOBase(u32 ssbo, u32 bindingPoint)
{
    if (ssbo == 0) return;
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, bindingPoint, ssbo);
}

void destroySSBO(u32 ssbo)
{
    if (ssbo == 0) return;
    glDeleteBuffers(1, &ssbo);
}
