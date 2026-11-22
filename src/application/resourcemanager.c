#include "../../include/druid.h"
#include <string.h>

#include <stdio.h>

#define DR_MP3_IMPLEMENTATION
#include "../../include/dr_mp3.h"

// OpenGL constants (from GL/gl.h)
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370
#define GL_LINEAR 0x2601
#define GL_NEAREST 0x2600
#define GL_MIN_FILTER 0x2801
#define GL_MAG_FILTER 0x2800
#define MAX_NAME_SIZE 256
#define MAX_FILE_SIZE 1024

ResourceManager *resources = NULL;

u32 djb2Hash(const void *inStr, u32 capacity)
{
    const c8 *str = (const c8 *)inStr;
    u32 hash = 5381;
    i32 c;

    while ((c = *str++))
    {
        hash = ((hash << 5) + hash) + c;
    }

    return hash % capacity;
}

b8 equals(const void *a, const void *b)
{
    return strcmp((const c8 *)a, (const c8 *)b) == 0;
}

i32 compare_files_for_loading_priority(const void* a, const void* b) {
    const c8* fileA = *(const c8**)a;
    const c8* fileB = *(const c8**)b;

    const c8* extA = strrchr(fileA, '.');
    const c8* extB = strrchr(fileB, '.');

    if (!extA || extA == fileA) return 1;      // No extension on A, B goes first
    if (!extB || extB == fileB) return -1;     // No extension on B, A goes first

    extA++;
    extB++;

    b8 isTexA = (strcmp(extA, "png") == 0 || strcmp(extA, "jpg") == 0 || strcmp(extA, "bmp") == 0);
    b8 isTexB = (strcmp(extB, "png") == 0 || strcmp(extB, "jpg") == 0 || strcmp(extB, "bmp") == 0);

    if (isTexA && !isTexB) {
        return -1; // A (texture) comes before B
    }
    if (!isTexA && isTexB) {
        return 1; // B (texture) comes before A
    }

    // Use lexical order as a deterministic tie-breaker so model/shader indices
    // stay stable across runs and scene-stored IDs remain valid.
    return strcmp(fileA, fileB);
}

ResourceManager *createResourceManager(u32 materialCount, u32 textureCount,
                                       u32 meshCount, u32 modelCount,
                                       u32 shaderCount, u32 audioCount)
{
    ResourceManager *manager =
        (ResourceManager *)dalloc(sizeof(ResourceManager), MEM_TAG_RENDERER);
    if (manager == NULL)
    {
        ERROR("Resource Manager not allocated correctly");
        return NULL;
    }

    // TODO: create a resourcemanager metadata structure to contain this shit
    //  allocate members
    manager->materialCount = materialCount;
    manager->meshCount = meshCount;
    manager->modelCount = modelCount;
    manager->shaderCount = shaderCount;
    manager->textureCount = textureCount;
    manager->audioCount = audioCount;

    manager->meshUsed = 0;
    manager->materialUsed = 0;
    manager->modelUsed = 0;
    manager->shaderUsed = 0;
    manager->textureUsed = 0;
    manager->audioUsed = 0;
    manager->geoBuffer = NULL;  // created later in initSystems after GL context

    // allocate arrays
    manager->materialBuffer =
        (Material *)dalloc(sizeof(Material) * materialCount, MEM_TAG_MATERIAL);
    manager->meshBuffer = (Mesh *)dalloc(sizeof(Mesh) * meshCount, MEM_TAG_MESH);
    manager->modelBuffer = (Model *)dalloc(sizeof(Model) * modelCount, MEM_TAG_MODEL);
    manager->textureHandles = (u32 *)dalloc(sizeof(u32) * textureCount, MEM_TAG_TEXTURE);
    manager->shaderHandles = (u32 *)dalloc(sizeof(u32) * shaderCount, MEM_TAG_SHADER);
    manager->textureFlags = (u8 *)dalloc(sizeof(u8) * textureCount, MEM_TAG_TEXTURE);
    manager->textureAlphaThresholds = (f32 *)dalloc(sizeof(f32) * textureCount, MEM_TAG_TEXTURE);
    manager->textureWrapModes = (u32 *)dalloc(sizeof(u32) * textureCount, MEM_TAG_TEXTURE);
    manager->textureFilterModes = (u32 *)dalloc(sizeof(u32) * textureCount, MEM_TAG_TEXTURE);
    manager->audioBuffer = (AudioClip *)dalloc(sizeof(AudioClip) * audioCount, MEM_TAG_AUDIO);

    // null check
    assert(manager->materialBuffer != NULL && "material buffers not created");
    assert(manager->meshBuffer != NULL && "mesh buffers not created");
    assert(manager->modelBuffer != NULL && "model buffers not created");
    assert(manager->textureHandles != NULL && "texture handles not created");
    assert(manager->shaderHandles != NULL && "shader handles not created");
    assert(manager->textureFlags != NULL && "texture flags not created");
    assert(manager->textureAlphaThresholds != NULL && "texture alpha thresholds not created");
    assert(manager->textureWrapModes != NULL && "texture wrap modes not created");
    assert(manager->textureFilterModes != NULL && "texture filter modes not created");
    assert(manager->audioBuffer != NULL && "audio buffer not created");

    //    DEBUG("mangeger pointers: %p, %p, %p,
    //    %p",manager->materialBuffer,manager->meshBuffer);

    // create hashmaps
    if (!createMap(&manager->textureIDs, textureCount,
                   sizeof(c8) * MAX_NAME_SIZE, sizeof(u32), djb2Hash, equals))
    {
            FATAL("Texture Hash map failed to create");
    }
    if (!createMap(&manager->shaderIDs, shaderCount,
                   sizeof(c8) * MAX_NAME_SIZE, sizeof(u32), djb2Hash, equals))
    {
            FATAL("Shader Hash map failed to create");
    }
    // create hashmaps
    if (!createMap(&manager->materialIDs, materialCount,
                   sizeof(c8) * MAX_NAME_SIZE, sizeof(u32), djb2Hash, equals))
    {
            FATAL("Material Hash map failed to create");
    }
    if (!createMap(&manager->mesheIDs, meshCount, sizeof(c8) * MAX_NAME_SIZE,
                   sizeof(u32), djb2Hash, equals))
    {
        FATAL("Mesh Hash map failed to create");
    }
    if (!createMap(&manager->modelIDs, modelCount, sizeof(c8) * MAX_NAME_SIZE,
                   sizeof(u32), djb2Hash, equals))
    {
        FATAL("Model Hash map failed to create");
    }
    if (!createMap(&manager->audioIDs, audioCount > 0 ? audioCount : 8,
                   sizeof(c8) * MAX_NAME_SIZE, sizeof(u32), djb2Hash, equals))
    {
        FATAL("Audio Hash map failed to create");
    }

    if(DEBUG_RESOURCES)
    DEBUG("Resource Manager created successfully\n");

    return manager;
}

void cleanUpResourceManager(ResourceManager *manager)
{
    if (!manager) return;
    textureSystemReset();
    if (manager->geoBuffer) geometryBufferDestroy(manager->geoBuffer);
    dfree(manager->materialBuffer, sizeof(Material) * manager->materialCount, MEM_TAG_MATERIAL);
    dfree(manager->meshBuffer, sizeof(Mesh) * manager->meshCount, MEM_TAG_MESH);
    dfree(manager->modelBuffer, sizeof(Model) * manager->modelCount, MEM_TAG_MODEL);
    dfree(manager->textureHandles, sizeof(u32) * manager->textureCount, MEM_TAG_TEXTURE);
    dfree(manager->shaderHandles, sizeof(u32) * manager->shaderCount, MEM_TAG_SHADER);
    dfree(manager->textureFlags, sizeof(u8) * manager->textureCount, MEM_TAG_TEXTURE);
    dfree(manager->textureAlphaThresholds, sizeof(f32) * manager->textureCount, MEM_TAG_TEXTURE);
    dfree(manager->textureWrapModes, sizeof(u32) * manager->textureCount, MEM_TAG_TEXTURE);
    dfree(manager->textureFilterModes, sizeof(u32) * manager->textureCount, MEM_TAG_TEXTURE);
    // free decoded PCM for each audio clip
    for (u32 i = 0; i < manager->audioUsed; i++)
    {
        if (manager->audioBuffer[i].pcm)
            dfree(manager->audioBuffer[i].pcm, manager->audioBuffer[i].byteLen, MEM_TAG_AUDIO);
    }
    dfree(manager->audioBuffer, sizeof(AudioClip) * manager->audioCount, MEM_TAG_AUDIO);
    dfree(manager, sizeof(ResourceManager), MEM_TAG_RENDERER);
}

// True when filePath sits in <resDir>/engine/. Those engine shaders are loaded by path in
// runtime.c; loading them here by bare file name would collide with project shaders that
// share a name (e.g. a project's own Skybox.vert).
static b8 isInEngineResFolder(const c8 *filePath, const c8 *resDir)
{
    u32 dirLen = (u32)strlen(resDir);
    if (strncmp(filePath, resDir, dirLen) != 0)
        return false;

    // listFilesInDirectory can produce "res//engine/..." so skip any extra slashes
    const c8 *rest = filePath + dirLen;
    while (*rest == '/')
        rest++;
    return strncmp(rest, ENGINE_RES_SUBDIR, strlen(ENGINE_RES_SUBDIR)) == 0;
}

DAPI void readResources(ResourceManager *manager, const c8 *filename)
{
    u32 modelExtCount = 3;
    // vert, frag, geom, glsl, comp
    u32 shaderExtCount = 5;
    u32 textureExtCount = 3;
    u32 audioExtCount = 2;

    const c8 *fileExtentions[] = {"fbx",  "obj",  "blend", "vert",
                                    "frag", "geom", "glsl", "comp",
                                    "png",  "jpg",  "bmp",  // textures
                                    "wav",  "mp3"}; // audio

    if (!filename || filename[0] == '\0') filename = "../" RES_FOLDER;

    // Normalise: ensure trailing slash so path joins work correctly
    c8 resDir[512];
    strncpy(resDir, filename, sizeof(resDir) - 2);
    resDir[sizeof(resDir) - 2] = '\0';
    u32 rdLen = (u32)strlen(resDir);
    if (rdLen > 0 && resDir[rdLen - 1] != '/' && resDir[rdLen - 1] != '\\')
    {
        resDir[rdLen]     = '/';
        resDir[rdLen + 1] = '\0';
    }

    if(DEBUG_RESOURCES)
        TRACE("Reading resources from %s\n", resDir);
    // do a recursive search for all files in the given resource directory
    u32 outCount = 0;
    c8 **output = listFilesInDirectory(resDir, &outCount);
    if (output)
        qsort(output, outCount, sizeof(c8 *), compare_files_for_loading_priority);
    if(DEBUG_RESOURCES)
        INFO("Found %d files in directory %s\n", outCount, resDir);

    HashMap shaderNameMap;
    if (!createMap(&shaderNameMap, outCount > 0 ? outCount : 8, sizeof(c8) * MAX_NAME_SIZE,
                   sizeof(u32), djb2Hash, equals))
    {
            FATAL("Model Hash map failed to create");
        return;
    }
    //load default shader which is called "shader.*"
    const c8 *defaultShaderName = "default";

    // Build paths from the provided resource directory
    c8 defVertPath[512], defFragPath[512];
    snprintf(defVertPath, sizeof(defVertPath), "%sshader.vert", resDir);
    snprintf(defFragPath, sizeof(defFragPath), "%sshader.frag", resDir);

    // Load default shader only if not already present
    u32 existingDefault = 0;
    if (!findInMap(&manager->shaderIDs, defaultShaderName, &existingDefault))
    {
        u32 defaultShaderHandle = createGraphicsProgram(defVertPath, defFragPath);
        if (defaultShaderHandle != 0)
        {
            insertMap(&manager->shaderIDs, defaultShaderName, &manager->shaderUsed);
            manager->shaderHandles[manager->shaderUsed] = defaultShaderHandle;
            manager->shaderUsed++;
        }
        else
        {
            WARN("Failed to load default shader from %s", resDir);
        }
    }
    
    if (outCount > 0)
    {
        // first pass populate shaderNameMap for vert/frag pairs
        for (u32 i = 0; i < outCount; i++)
        {
            const c8 *filePath = (const c8 *)output[i];
            c8 copyBuffer[512];
            strcpy(copyBuffer, filePath);

            c8 *fileName = strrchr(copyBuffer, '/');
            if (fileName)
                fileName++;
            else
                fileName = copyBuffer;

            c8 *ext = strrchr(fileName, '.');
            // include .vert, .frag, .geom and .glsl in the first-pass grouping
            if (ext && (strcmp(ext, ".vert") == 0 || strcmp(ext, ".frag") == 0 || strcmp(ext, ".geom") == 0 || strcmp(ext, ".glsl") == 0))
            {
                *ext = '\0'; // Strip extension for shader name grouping
                u32 value = 0;
                if (findInMap(&shaderNameMap, fileName, &value))
                {
                    value++;
                }
                else
                {
                    value = 1;
                }   
                insertMap(&shaderNameMap, fileName, &value);
            }
        }

        // second pass process all resources
        for (u32 i = 0; i < outCount; i++)
        {
            const c8 *filePath = (const c8 *)output[i];
            if (isInEngineResFolder(filePath, resDir))
                continue;
            c8 copyBuffer[512];
            strcpy(copyBuffer, filePath);

            c8 *fileName = strrchr(copyBuffer, '/');
            if (fileName)
                fileName++;
            else
                fileName = copyBuffer;

            c8 *ext = strrchr(fileName, '.');
            if (!ext || ext == fileName)
                continue;
            ext++;

            for (u32 m = 0; m < modelExtCount + shaderExtCount + textureExtCount + audioExtCount; m++)
            {
                if (strcmp(ext, fileExtentions[m]) == 0)
                {
                    if (m < modelExtCount)
                    {
                        loadModelFromAssimp(manager, filePath);
                        break; 
                    }
                    else if (m < modelExtCount + shaderExtCount)
                    {
                        c8 pathNoExt[MAX_NAME_SIZE];
                        strncpy(pathNoExt, filePath, sizeof(pathNoExt) - 1);
                        pathNoExt[sizeof(pathNoExt) - 1] = '\0';
                        c8 *dot = strrchr(pathNoExt, '.');
                        if(dot) *dot = '\0';

                        c8 *shaderNameForUI = strrchr(pathNoExt, '/');
                        if (shaderNameForUI)
                            shaderNameForUI++;
                        else
                            shaderNameForUI = pathNoExt;

                        u32 temp = 0;
                        // if this shader name is already present in the manager, skip it
                        if (findInMap(&manager->shaderIDs, shaderNameForUI, &temp))
                        {
                            continue;
                        }
                        // initial extension flag (used only for early checks)
                        
                        b8 hasGeom = false;
                        u32 shaderHandle = 0;
                        c8 shaderName[MAX_NAME_SIZE];
                        if (strcmp(ext, "comp") == 0)
                        {
                            shaderHandle = createComputeProgram(filePath);
                            snprintf(shaderName, MAX_NAME_SIZE, "compute-shader-%d", manager->shaderUsed);
                        }
                        else if (strcmp(ext, "vert") == 0 || strcmp(ext, "frag") == 0 || strcmp(ext, "geom") == 0 || strcmp(ext, "glsl") == 0 || strcmp(ext, "geom") == 0  )
                        {
                            u32 out = 0;
                            // shaderNameMap keys were stored as filenames (no path), so use shaderNameForUI
                            if (findInMap(&shaderNameMap, shaderNameForUI, &out))
                            {
                                    snprintf(shaderName, MAX_NAME_SIZE, "%s", shaderNameForUI);

                                    c8 vertPath[MAX_NAME_SIZE];
                                    c8 fragPath[MAX_NAME_SIZE];
                                    c8 geomPath[MAX_NAME_SIZE];

                                    snprintf(vertPath, MAX_NAME_SIZE, "%s.vert", pathNoExt);
                                    snprintf(fragPath, MAX_NAME_SIZE, "%s.frag", pathNoExt);
                                    snprintf(geomPath, MAX_NAME_SIZE, "%s.geom", pathNoExt);

                                    // check if a geometry shader file exists for this base name
                                    FILE *f = fopen(geomPath, "r");
                                    if (f) {
                                        hasGeom = true;
                                        fclose(f);
                                    }

                                    if (hasGeom)
                                    {
                                        shaderHandle = createGraphicsProgramWithGeometry(vertPath, geomPath, fragPath);
                                    }
                                    else
                                    {
                                        shaderHandle = createGraphicsProgram(vertPath, fragPath);
                                    }

                            }
                        }

                        if(shaderHandle != 0) 
                        {
                            if(DEBUG_RESOURCES)
                                TRACE("Loaded shader: %s", shaderName);
                            if(hasGeom)
                            {
                                if(DEBUG_RESOURCES)
                                    TRACE("Custom geometry shader added");
                            }
                            insertMap(&manager->shaderIDs, shaderName, &manager->shaderUsed);
                            manager->shaderHandles[manager->shaderUsed] = shaderHandle;
                            manager->shaderUsed++;
                        }
                        break; 
                    }
                    else if (m < modelExtCount + shaderExtCount + textureExtCount)
                    {
                        c8 texName[MAX_NAME_SIZE];
                        snprintf(texName, MAX_NAME_SIZE, "%s", fileName);

                        u32 existingTex = 0;
                        if (findInMap(&manager->textureIDs, texName, &existingTex))
                            break;

                        if (manager->textureUsed >= manager->textureCount)
                        {
                            FATAL("Resource manager is full and cant add texture");
                            continue;
                        }

                        u32 texture = initTexture(filePath);
                        if (texture == 0) {
                            // initTexture() already logged the warning on first failure
                            continue;
                        }
                        manager->textureHandles[manager->textureUsed] = texture;

                        insertMap(&manager->textureIDs, texName, &manager->textureUsed);
                        if(DEBUG_RESOURCES)
                            INFO("Loaded texture: %s", texName);

                        // Initialize default alpha threshold and GL settings
                        if (manager->textureAlphaThresholds)
                            manager->textureAlphaThresholds[manager->textureUsed] = 0.5f;
                        if (manager->textureWrapModes)
                            manager->textureWrapModes[manager->textureUsed] = GL_REPEAT;
                        if (manager->textureFilterModes)
                            manager->textureFilterModes[manager->textureUsed] = GL_LINEAR;

                        manager->textureUsed++;
                        break;
                    }
                    else
                    {
                        // audio (.wav / .mp3)
                        c8 clipName[MAX_NAME_SIZE];
                        snprintf(clipName, MAX_NAME_SIZE, "%s", fileName);

                        u32 existingAudio = 0;
                        if (findInMap(&manager->audioIDs, clipName, &existingAudio))
                            break;

                        if (manager->audioUsed >= manager->audioCount)
                        {
                            WARN("Audio buffer full, cannot load %s", clipName);
                            break;
                        }

                        AudioClip *clip = &manager->audioBuffer[manager->audioUsed];
                        snprintf(clip->name, sizeof(clip->name), "%s", clipName);

                        if (strcmp(ext, "mp3") == 0)
                        {
                            drmp3_config cfg;
                            drmp3_uint64 frameCount = 0;
                            float *decoded = drmp3_open_file_and_read_pcm_frames_f32(
                                filePath, &cfg, &frameCount, NULL);
                            if (!decoded)
                            {
                                WARN("Failed to decode MP3: %s", filePath);
                                break;
                            }
                            u32 byteLen = (u32)(frameCount * cfg.channels * sizeof(float));
                            clip->spec    = (SDL_AudioSpec){ SDL_AUDIO_F32, cfg.channels, cfg.sampleRate };
                            clip->byteLen = byteLen;
                            clip->pcm     = (u8 *)dalloc(byteLen, MEM_TAG_AUDIO);
                            if (!clip->pcm)
                            {
                                WARN("Out of audio memory for %s", clipName);
                                drmp3_free(decoded, NULL);
                                break;
                            }
                            memcpy(clip->pcm, decoded, byteLen);
                            drmp3_free(decoded, NULL);
                        }
                        else
                        {
                            SDL_AudioSpec spec;
                            u8 *wavBuf = NULL;
                            u32 wavLen = 0;
                            if (!SDL_LoadWAV(filePath, &spec, &wavBuf, &wavLen))
                            {
                                WARN("Failed to load WAV: %s — %s", filePath, SDL_GetError());
                                break;
                            }
                            clip->spec    = spec;
                            clip->byteLen = wavLen;
                            clip->pcm     = (u8 *)dalloc(wavLen, MEM_TAG_AUDIO);
                            if (!clip->pcm)
                            {
                                WARN("Out of audio memory for %s", clipName);
                                SDL_free(wavBuf);
                                break;
                            }
                            memcpy(clip->pcm, wavBuf, wavLen);
                            SDL_free(wavBuf);
                        }

                        insertMap(&manager->audioIDs, clipName, &manager->audioUsed);
                        if (DEBUG_RESOURCES)
                            INFO("Loaded audio: %s (%u bytes)", clipName, clip->byteLen);
                        manager->audioUsed++;
                        break;
                    }
                }
            }
        }
    }
    else
    {
        WARN("Failed to list files in directory %s\n", resDir);
    }

    for (u32 i = 0; i < outCount; i++)
    {
        free((c8 *)output[i]);
    }
    free(output);
    destroyMap(&shaderNameMap);
}

//=====================================================================================================================
// Typed resource getters  index-based
//=====================================================================================================================
Mesh *resGetMesh(u32 index)
{
    if (!resources || index >= resources->meshUsed) return NULL;
    return &resources->meshBuffer[index];
}

Model *resGetModel(u32 index)
{
    if (!resources || index >= resources->modelUsed) return NULL;
    return &resources->modelBuffer[index];
}

Material *resGetMaterial(u32 index)
{
    if (!resources || index >= resources->materialUsed) return NULL;
    return &resources->materialBuffer[index];
}

u32 resGetTexture(u32 index)
{
    if (!resources || index >= resources->textureUsed) return 0;
    return resources->textureHandles[index];
}

u32 resGetShader(u32 index)
{
    if (!resources || index >= resources->shaderUsed) return 0;
    return resources->shaderHandles[index];
}

//=====================================================================================================================
// Typed resource getters  name-based
//=====================================================================================================================
Mesh *resGetMeshByName(const c8 *name)
{
    if (!resources || !name) return NULL;
    u32 idx = 0;
    if (!findInMap(&resources->mesheIDs, name, &idx)) return NULL;
    return resGetMesh(idx);
}

Model *resGetModelByName(const c8 *name)
{
    if (!resources || !name) return NULL;
    u32 idx = 0;
    if (!findInMap(&resources->modelIDs, name, &idx)) return NULL;
    return resGetModel(idx);
}

Material *resGetMaterialByName(const c8 *name)
{
    if (!resources || !name) return NULL;
    u32 idx = 0;
    if (!findInMap(&resources->materialIDs, name, &idx)) return NULL;
    return resGetMaterial(idx);
}

u32 resGetTextureByName(const c8 *name)
{
    if (!resources || !name) return 0;
    u32 idx = 0;
    if (!findInMap(&resources->textureIDs, name, &idx)) return 0;
    return resGetTexture(idx);
}

u32 resGetShaderByName(const c8 *name)
{
    if (!resources || !name) return 0;
    u32 idx = 0;
    if (!findInMap(&resources->shaderIDs, name, &idx)) return 0;
    return resGetShader(idx);
}

i32 resFindAudio(const c8 *name)
{
    if (!resources || !name) return -1;
    u32 idx = 0;
    if (!findInMap(&resources->audioIDs, name, &idx)) return -1;
    return (i32)idx;
}

AudioClip *resGetAudio(u32 index)
{
    if (!resources || index >= resources->audioUsed) return NULL;
    return &resources->audioBuffer[index];
}

//=====================================================================================================================
// Texture metadata persistence (alpha cutoff settings)
//=====================================================================================================================

DAPI void saveTextureMetadata(const c8 *filePath)
{
    if (!resources || !filePath) {
        WARN("saveTextureMetadata: early return - resources=%p, filePath=%p", resources, filePath);
        return;
    }
    
    INFO("=== SAVE TEXTURE METADATA START ===");
    INFO("saveTextureMetadata: filePath='%s', textureUsed=%u, textures in memory:", filePath, resources->textureUsed);
    
    // Log current state of first 3 textures
    for (u32 i = 0; i < 3 && i < resources->textureUsed; i++) {
        u32 wrap = resources->textureWrapModes ? resources->textureWrapModes[i] : 0;
        u32 filter = resources->textureFilterModes ? resources->textureFilterModes[i] : 0;
        INFO("  [%u] wrap=%u filter=%u", i, wrap, filter);
    }
    
    FILE *f = fopen(filePath, "wb");
    if (!f)
    {
        WARN("Failed to save texture metadata to '%s'", filePath);
        INFO("=== SAVE TEXTURE METADATA FAILED ===");
        return;
    }
    
    INFO("Successfully opened file for writing: '%s'", filePath);
    
    // Write texture count
    u32 count = resources->textureUsed;
    fwrite(&count, sizeof(u32), 1, f);
    INFO("Saved texture count: %u", count);
    
    // Write each texture's metadata
    for (u32 i = 0; i < resources->textureUsed; i++)
    {
        // Write texture name
        c8 texName[MAX_NAME_SIZE] = "";
        for (u32 j = 0; j < resources->textureIDs.capacity; j++)
        {
            if (resources->textureIDs.pairs[j].occupied)
            {
                u32 idx = *(u32 *)resources->textureIDs.pairs[j].value;
                if (idx == i)
                {
                    strncpy(texName, (const c8 *)resources->textureIDs.pairs[j].key, MAX_NAME_SIZE - 1);
                    break;
                }
            }
        }
        fwrite(texName, MAX_NAME_SIZE, 1, f);
        
        // Write flags, threshold, wrap mode, and filter mode
        u8 flags = resources->textureFlags ? resources->textureFlags[i] : 0;
        f32 threshold = resources->textureAlphaThresholds ? resources->textureAlphaThresholds[i] : 0.5f;
        u32 wrapMode = resources->textureWrapModes ? resources->textureWrapModes[i] : GL_REPEAT;
        u32 filterMode = resources->textureFilterModes ? resources->textureFilterModes[i] : GL_LINEAR;
        
        size_t written = 0;
        written += fwrite(&flags, sizeof(u8), 1, f);
        written += fwrite(&threshold, sizeof(f32), 1, f);
        written += fwrite(&wrapMode, sizeof(u32), 1, f);
        written += fwrite(&filterMode, sizeof(u32), 1, f);
        
        if (written != 4) {
            WARN("Save: texture %u - only %zu of 4 items written!", i, written);
        }
    }
    
    INFO("saveTextureMetadata: wrote %u textures", resources->textureUsed);
    
    fflush(f);
    fclose(f);
    INFO("Saved texture metadata to '%s' (%u textures)", filePath, count);
    INFO("=== SAVE TEXTURE METADATA END ===");
}

DAPI void loadTextureMetadata(const c8 *filePath)
{
    if (!resources || !filePath) return;
    
    INFO("loadTextureMetadata: filePath='%s'", filePath);
    
    FILE *f = fopen(filePath, "rb");
    if (!f)
    {
        INFO("Texture metadata file not found: '%s' (first run?)", filePath);
        return;
    }
    
    INFO("Opened texture metadata file: '%s'", filePath);
    
    // Read texture count
    u32 count = 0;
    if (fread(&count, sizeof(u32), 1, f) != 1)
    {
        WARN("Failed to read texture metadata from '%s'", filePath);
        fclose(f);
        return;
    }
    
    INFO("Read texture count: %u", count);
    u32 appliedCount = 0;
    u32 missingCount = 0;
    
    // Read each texture's metadata
    for (u32 i = 0; i < count && i < resources->textureUsed; i++)
    {
        c8 texName[MAX_NAME_SIZE] = "";
        u8 flags = 0;
        f32 threshold = 0.5f;
        u32 wrapMode = GL_REPEAT;
        u32 filterMode = GL_LINEAR;
        
        if (fread(texName, MAX_NAME_SIZE, 1, f) != 1) break;
        if (fread(&flags, sizeof(u8), 1, f) != 1) break;
        if (fread(&threshold, sizeof(f32), 1, f) != 1) break;
        if (fread(&wrapMode, sizeof(u32), 1, f) != 1) break;
        if (fread(&filterMode, sizeof(u32), 1, f) != 1) break;
        
        // Find texture index by name
        u32 texIdx = 0;
        if (findInMap(&resources->textureIDs, texName, &texIdx) && texIdx < resources->textureUsed)
        {
            appliedCount++;
            if (resources->textureFlags)
                resources->textureFlags[texIdx] = flags;
            if (resources->textureAlphaThresholds)
                resources->textureAlphaThresholds[texIdx] = threshold;
            if (resources->textureWrapModes)
                resources->textureWrapModes[texIdx] = wrapMode;
            if (resources->textureFilterModes)
                resources->textureFilterModes[texIdx] = filterMode;
            
            // Apply GL texture settings
            u32 glHandle = resources->textureHandles[texIdx];
            if (glHandle != 0)
            {
                glBindTexture(GL_TEXTURE_2D, glHandle);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapMode);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapMode);
                glTexParameteri(GL_TEXTURE_2D, GL_MIN_FILTER, filterMode);
                glTexParameteri(GL_TEXTURE_2D, GL_MAG_FILTER, filterMode);
                glBindTexture(GL_TEXTURE_2D, 0);
            }
        }
        else
        {
            missingCount++;
            WARN("Texture not found in map: '%s'", texName);
        }
    }
    
    fclose(f);
    INFO("Loaded texture metadata from '%s' (%u textures)", filePath, count);
}