#include "../../../include/druid.h"
#include "../../external/stb_image.h"

// hash helpers defined in resourcemanager.c
extern u32 djb2Hash(const void *str, u32 capacity);
extern b8  equals(const void *a, const void *b);

// Cache failed texture loads to avoid repeated error spam from materials
static HashMap s_failedTextures = {0};
static b8 s_failedTexturesInitialized = false;

// Levels in a full mip chain down to 1x1: what glGenerateMipmap made for a mutable texture.
// Immutable storage (glTextureStorage2D) needs the count up front.
static i32 mipLevelCount(i32 width, i32 height)
{
	i32 size = (width > height) ? width : height;
	i32 levels = 1;
	while (size > 1)
	{
		size /= 2;
		levels++;
	}
	return levels;
}

u32 initTexture(const c8* fileName)
{
	if (!fileName) 
	{
		ERROR("initTexture: fileName is NULL");
		return 0;
	}

	// Initialize failed texture cache on first use
	if (!s_failedTexturesInitialized)
	{
		createMap(&s_failedTextures, 256, sizeof(c8) * 512, sizeof(u8), djb2Hash, equals);
		s_failedTexturesInitialized = true;
	}

	u32 textureHandler = 0;	
	i32 width, height, numComponents;
	u8 * imageData = stbi_load(fileName, &width, &height, &numComponents, 4); //load the image and store the data

	if (imageData == NULL)
	{
		// Check if we've already logged this failure
		u8 alreadyFailed = 0;
		if (!findInMap(&s_failedTextures, fileName, &alreadyFailed))
		{
			// First time seeing this failure — log it
			WARN("STB ERROR %s", stbi_failure_reason());
			WARN("texture load failed %s", fileName);
			
			// Mark as failed so we don't log it again
			u8 marker = 1;
			insertMap(&s_failedTextures, fileName, &marker);
		}
		return 0;
	}
	
	glCreateTextures(GL_TEXTURE_2D, 1, &textureHandler);

	glTextureParameteri(textureHandler, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTextureParameteri(textureHandler, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTextureParameteri(textureHandler, GL_TEXTURE_MAG_FILTER, GL_LINEAR); // texture is larger on screen
	glTextureParameteri(textureHandler, GL_TEXTURE_MIN_FILTER, GL_LINEAR); // texture is smaller on screen

	// GL_RGBA8 is what the driver picked for the old unsized GL_RGBA.
	glTextureStorage2D(textureHandler, mipLevelCount(width, height), GL_RGBA8, width, height);
	glTextureSubImage2D(textureHandler, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, imageData);
	glGenerateTextureMipmap(textureHandler);

	stbi_image_free(imageData);

	return textureHandler;
}

u32 createCubeMapTexture(const c8** faces,u32 count)
{
	u32 textureHandler = 0;
	glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &textureHandler);
	i32 faceWidth = 0, faceHeight = 0;   // of face 0; immutable storage makes every face this size
  	i32 width, height, nChannels;
    for (u32 i = 0; i < count; i++)
	{
        u8 * data = stbi_load(faces[i], &width, &height, &nChannels, 0);
        if (!data)
		{
			ERROR("Cubemap face %u failed to load: %s", i, faces[i]);
			ERROR("STB reason: %s", stbi_failure_reason());
    		glDeleteTextures(1, &textureHandler);
    		return 0;
        }

		GLenum format = (nChannels == 4) ? GL_RGBA : GL_RGB;
		if (i == 0)
		{
			// Sized versions of the old unsized GL_RGBA / GL_RGB.
			GLenum internalFormat = (nChannels == 4) ? GL_RGBA8 : GL_RGB8;
			faceWidth  = width;
			faceHeight = height;
			glTextureStorage2D(textureHandler, mipLevelCount(width, height), internalFormat, width, height);
		}
		if (width != faceWidth || height != faceHeight)
		{
			// The old per-face glTexImage2D accepted this and gave an incomplete (black) cube map.
			ERROR("Cubemap face %u (%s) is %dx%d, face 0 is %dx%d; all faces must be the same size",
			      i, faces[i], width, height, faceWidth, faceHeight);
			stbi_image_free(data);
			glDeleteTextures(1, &textureHandler);
			return 0;
		}
		// A cube map's faces are the layers of its storage, in GL_TEXTURE_CUBE_MAP_POSITIVE_X + i order.
		glTextureSubImage3D(textureHandler, 0, 0, 0, (GLint)i, width, height, 1, format, GL_UNSIGNED_BYTE, data);
		stbi_image_free(data);
    }
	//setup filter and wrap mode
	// Use trilinear filtering (mipmaps) for smoother transitions between LODs
	glTextureParameteri(textureHandler, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTextureParameteri(textureHandler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTextureParameteri(textureHandler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTextureParameteri(textureHandler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTextureParameteri(textureHandler, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

	// Generate mipmaps for the cubemap. This helps with filtering and reduces
	// visible seams/artifacts when sampling with varying roughness or LOD.
	glGenerateTextureMipmap(textureHandler);

	return textureHandler;
}

void freeTexture(u32 texture)
{
	//free the texture from memory
	glDeleteTextures(1, &texture);
}

void textureSystemReset(void)
{
    if (s_failedTexturesInitialized)
    {
        destroyMap(&s_failedTextures);
        s_failedTexturesInitialized = false;
    }
}

void bindTexture(u32 texture,u32 unit, GLenum type)
{
	assert(unit >= 0 && unit <= 31);
	// glBindTextureUnit takes the target from the texture itself. 'type' stays in the
	// signature for existing callers. It does not change GL_ACTIVE_TEXTURE, and texture 0
	// unbinds every target on the unit, not only 'type'.
	(void)type;
	glBindTextureUnit(unit, texture);
	profileCountTextureBind();
}
