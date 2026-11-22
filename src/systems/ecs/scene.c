#include "../../../include/druid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

SceneRuntime *sceneRuntime = NULL;
SceneManager *sceneManager = NULL;

static SceneTransitionFn g_onBeforeUnload = NULL;
static SceneTransitionFn g_onAfterLoad    = NULL;
static void             *g_callbackData   = NULL;

static b8 strEqIgnoreCase(const c8 *a, const c8 *b)
{
    if (!a || !b) return false;
    u32 i = 0;
    while (a[i] || b[i])
    {
        if (tolower((u8)a[i]) != tolower((u8)b[i]))
            return false;
        i++;
    }
    return true;
}

static i32 findFieldIndex(StructLayout *layout, const c8 *name)
{
    if (!layout || !name) return -1;
    for (u32 i = 0; i < layout->count; i++)
    {
        if (layout->fields[i].name && strEqIgnoreCase(layout->fields[i].name, name))
            return (i32)i;
    }
    return -1;
}

DAPI u64 archetypeHashFromName(const c8 *name)
{
    // 64-bit FNV-1a over lowercase ASCII for stable, case-insensitive IDs.
    // Saved in scene files, so the constants and the lower-casing must never change.
    if (!name || name[0] == '\0') return 0ull;
    u64 hash = 1469598103934665603ull;
    while (*name)
    {
        c8 c = *name++;
        if (c >= 'A' && c <= 'Z') c = (c8)(c + 32);
        hash ^= (u8)c;
        hash *= 1099511628211ull;
    }
    return hash;
}

DAPI SceneRuntime *sceneRuntimeGetData(void)
{
    return sceneRuntime;
}

DAPI void sceneRuntimeSetCallbacks(SceneTransitionFn onBeforeUnload,
                                   SceneTransitionFn onAfterLoad,
                                   void *userData)
{
    g_onBeforeUnload = onBeforeUnload;
    g_onAfterLoad    = onAfterLoad;
    g_callbackData   = userData;
}

//=====================================================================================================================
// SceneRuntime helpers

// Case-insensitive field lookup within archetype 0 of a SceneData.
// Returns the raw field pointer or NULL if not found.
static void *findField(SceneData *sd, const c8 *name)
{
    if (!sd || sd->archetypeCount == 0 || !sd->archetypes) return NULL;
    Archetype *arch = &sd->archetypes[0];
    void **fields = getArchetypeFields(arch, 0);
    if (!fields || !arch->layout) return NULL;

    i32 idx = findFieldIndex(arch->layout, name);
    if (idx >= 0)
        return fields[idx];

    return NULL;
}

DAPI u32 sceneRemapModelIDs(SceneData *data)
{
    if (!data || !resources || !data->modelRefs || data->modelRefCount == 0)
        return 0;
    if (data->archetypeCount == 0 || !data->archetypes)
        return 0;

    Archetype *arch = &data->archetypes[0];
    if (!arch->layout || arch->activeChunkCount == 0)
        return 0;

    i32 modelIdx = findFieldIndex(arch->layout, "modelID");
    if (modelIdx < 0)
        return 0;

    u32 remapped = 0;
    u32 cursor = 0;
    for (u32 ch = 0; ch < arch->activeChunkCount && cursor < data->modelRefCount; ch++)
    {
        u32 count = arch->arena[ch].count;
        u32 *modelIDs = (u32 *)arch->arena[ch].fields[modelIdx];
        if (!modelIDs)
        {
            cursor += count;
            continue;
        }

        for (u32 e = 0; e < count && cursor < data->modelRefCount; e++, cursor++)
        {
            const c8 *modelName = data->modelRefs[cursor];
            if (!modelName || modelName[0] == '\0')
                continue;

            u32 mapped = 0;
            if (findInMap(&resources->modelIDs, modelName, &mapped)
                && mapped < resources->modelUsed)
            {
                if (modelIDs[e] != mapped)
                {
                    modelIDs[e] = mapped;
                    remapped++;
                }
            }
        }
    }

    return remapped;
}

// Upper bound on texture names a scene file may hold. The engine's material buffer holds 8192
// materials (MATERIAL_COUNT in application.c), so no real scene comes near this; it stops a
// corrupt count from asking for gigabytes.
#define SCENE_MAX_TEX_NAMES (65536u * SCENE_MATERIAL_TEX_SLOTS)

// Handle of a loaded texture name. False when the name is not loaded.
static b8 textureHandleFromName(const c8 *name, u32 *outHandle)
{
    if (!resources || !resources->textureIDs.pairs || resources->textureIDs.capacity == 0)
        return false;

    u32 index = 0;
    if (!findInMap(&resources->textureIDs, name, &index) || index >= resources->textureUsed)
        return false;

    // A name registered without a GL texture counts as missing, so a saved name never
    // resolves to "no texture" and then gets dropped by the next save.
    u32 handle = resources->textureHandles[index];
    if (handle == 0)
        return false;

    *outHandle = handle;
    return true;
}

// Name of a loaded texture handle (same job as texHandleToName, which is static in material.c).
// False for 0 or a handle that belongs to no loaded texture.
static b8 textureNameFromHandle(u32 handle, c8 outName[MAX_NAME_SIZE])
{
    if (!resources || !resources->textureIDs.pairs || handle == 0)
        return false;

    for (u32 i = 0; i < resources->textureIDs.capacity; i++)
    {
        Pair *pair = &resources->textureIDs.pairs[i];
        if (!pair->occupied)
            continue;

        u32 index = *(u32 *)pair->value;
        if (index < resources->textureUsed && resources->textureHandles[index] == handle)
        {
            strncpy(outName, (const c8 *)pair->key, MAX_NAME_SIZE - 1);
            outName[MAX_NAME_SIZE - 1] = '\0';
            return true;
        }
    }
    return false;
}

// True when a slot before refIndex names the same texture, so each missing name is warned once.
// ponytail: O(slots^2) over missing names only; fine for scene-sized tables, use a set if
// scenes ever carry thousands of materials with missing textures.
static b8 texNameAppearsEarlier(const SceneTexRef *refs, u32 refIndex)
{
    for (u32 i = 0; i < refIndex; i++)
    {
        if (strcmp(refs[i].name, refs[refIndex].name) == 0)
            return true;
    }
    return false;
}

DAPI u32 sceneResolveMaterialTextures(SceneData *data)
{
    if (!data || !data->materials || !data->texRefs)
        return 0;

    u32 materialsWithNames = data->texRefCount / SCENE_MATERIAL_TEX_SLOTS;
    if (materialsWithNames > data->materialCount)
        materialsWithNames = data->materialCount;

    u32 changed = 0;
    for (u32 m = 0; m < materialsWithNames; m++)
    {
        Material *mat = &data->materials[m];
        u32 *slots[SCENE_MATERIAL_TEX_SLOTS] = { &mat->albedoTex, &mat->normalTex,
                                                 &mat->metallicTex, &mat->roughnessTex };
        for (u32 s = 0; s < SCENE_MATERIAL_TEX_SLOTS; s++)
        {
            u32 refIndex = m * SCENE_MATERIAL_TEX_SLOTS + s;
            SceneTexRef *ref = &data->texRefs[refIndex];

            if (ref->name[0] != '\0')
            {
                u32 handle = 0;
                if (textureHandleFromName(ref->name, &handle))
                {
                    if (*slots[s] != handle)
                    {
                        *slots[s] = handle;
                        changed++;
                    }
                }
                else if (!texNameAppearsEarlier(data->texRefs, refIndex))
                {
                    WARN("Scene texture '%s' is not loaded; material slots naming it keep their old handle",
                         ref->name);
                }
            }

            // saveScene compares against this to tell an untouched slot from an edited one.
            ref->loadedHandle = *slots[s];
        }
    }
    return changed;
}

// Find and load the startup scene: checks startup_scene.txt, then scans scenes/.
static b8 loadStartupSceneData(const c8 *projectDir, SceneData *out)
{
    // Try startup_scene.txt first
    c8 cfgPath[512];
    snprintf(cfgPath, sizeof(cfgPath), "%s/startup_scene.txt", projectDir);
    FILE *cfg = fopen(cfgPath, "rb");
    if (cfg)
    {
        c8 name[256] = {0};
        size_t r = fread(name, 1, sizeof(name) - 1, cfg);
        fclose(cfg);
        name[r] = '\0';
        for (size_t i = 0; name[i]; i++)
            if (name[i] == '\r' || name[i] == '\n') { name[i] = '\0'; break; }

        if (name[0])
        {
            c8 path[512];
            snprintf(path, sizeof(path), "%s/scenes/%s", projectDir, name);
            *out = loadScene(path);
            if (out->archetypeCount > 0 && out->archetypes)
                return true;
        }
    }

    // Fall back to scanning the scenes/ directory
    c8 scenesDir[512];
    snprintf(scenesDir, sizeof(scenesDir), "%s/scenes", projectDir);
    u32 fileCount = 0;
    c8 **files = listFilesInDirectory(scenesDir, &fileCount);
    if (files)
    {
        for (u32 i = 0; i < fileCount; i++)
        {
            u32 len = (u32)strlen(files[i]);
            if (len > 5 && strcmp(files[i] + len - 5, ".drsc") == 0)
            {
                *out = loadScene(files[i]);
                for (u32 j = 0; j < fileCount; j++) free(files[j]);
                free(files);
                if (out->archetypeCount > 0 && out->archetypes)
                    return true;
            }
        }
        for (u32 i = 0; i < fileCount; i++) free(files[i]);
        free(files);
    }

    // Last resort: try a default name
    c8 path[512];
    snprintf(path, sizeof(path), "%s/scenes/scene.drsc", projectDir);
    *out = loadScene(path);
    return (out->archetypeCount > 0 && out->archetypes);
}

b8 sceneRuntimeInit(const c8 *projectDir)
{
    if (!projectDir) return false;

    if (!sceneRuntime)
    {
        sceneRuntime = (SceneRuntime *)dalloc(sizeof(SceneRuntime), MEM_TAG_SCENE);
        if (sceneRuntime) memset(sceneRuntime, 0, sizeof(SceneRuntime));
    }
    if (!sceneRuntime) return false;

    if (!loadStartupSceneData(projectDir, &sceneRuntime->data))
    {
        ERROR("sceneRuntimeInit: no scene found in '%s'", projectDir);
        return false;
    }

    sceneRemapModelIDs(&sceneRuntime->data);

    // Extract entity count from archetype 0
    Archetype *arch = &sceneRuntime->data.archetypes[0];
    sceneRuntime->entityCount = archetypeEntityCount(arch);

    // Extract named field pointers
    sceneRuntime->positions        = (Vec3 *)findField(&sceneRuntime->data, "position");
    sceneRuntime->rotations        = (Vec4 *)findField(&sceneRuntime->data, "rotation");
    sceneRuntime->scales           = (Vec3 *)findField(&sceneRuntime->data, "scale");
    sceneRuntime->isActive         = (b8   *)findField(&sceneRuntime->data, "isActive");
    sceneRuntime->modelIDs         = (u32  *)findField(&sceneRuntime->data, "modelID");
    sceneRuntime->shaderHandles    = (u32  *)findField(&sceneRuntime->data, "shaderHandle");
    sceneRuntime->materialIDs      = (u32  *)findField(&sceneRuntime->data, "materialID");
    sceneRuntime->sceneCameraFlags = (b8   *)findField(&sceneRuntime->data, "isSceneCamera");
    sceneRuntime->archetypeIDs     = (u32  *)findField(&sceneRuntime->data, "archetypeID");
    sceneRuntime->ecsSlotIDs       = (u32  *)findField(&sceneRuntime->data, "ecsSlotID");
    sceneRuntime->archetypeHashes  = (u64  *)findField(&sceneRuntime->data, "archetypeHash");

    // Apply scene materials only if ResourceManager has none yet.
    // Editor pre-populates materials (including .drmt presets) before calling runtimeCreate,
    // so skip the overwrite when materials are already present.
    if (sceneRuntime->data.materialCount > 0 && sceneRuntime->data.materials && resources
        && resources->materialUsed == 0)
    {
        u32 count = sceneRuntime->data.materialCount;
        if (count > resources->materialCount) count = resources->materialCount;
        memcpy(resources->materialBuffer, sceneRuntime->data.materials,
               sizeof(Material) * count);
        resources->materialUsed = count;
    }

    // Apply the designated scene-camera entity to the active renderer camera
    if (renderer && sceneRuntime->sceneCameraFlags
        && sceneRuntime->positions && sceneRuntime->rotations && sceneRuntime->isActive)
    {
        Camera *cam = (Camera *)bufferGet(&renderer->cameras, renderer->activeCamera);
        if (cam)
        {
            for (u32 i = 0; i < sceneRuntime->entityCount; i++)
            {
                if (sceneRuntime->isActive[i] && sceneRuntime->sceneCameraFlags[i])
                {
                    cam->pos         = sceneRuntime->positions[i];
                    cam->orientation = sceneRuntime->rotations[i];
                    break;
                }
            }
        }
    }

    sceneRuntime->loaded = true;
    INFO("SceneRuntime ready: %u entities", sceneRuntime->entityCount);
    return true;
}

b8 sceneRuntimeLoad(const c8 *filePath)
{
    if (!filePath || !sceneRuntime)
    {
        ERROR("sceneRuntimeLoad: NULL argument or sceneRuntime not initialized");
        return false;
    }

    // Invoke pre-unload callback before tearing down the old scene
    if (g_onBeforeUnload)
        g_onBeforeUnload(g_callbackData);

    // Collect persistent archetypes before destroying the old scene
    u32 persistCount = 0;
    Archetype *persistArchetypes = NULL;
    c8 persistNames[MAX_SCENE_ARCHETYPES][MAX_SCENE_NAME];
    memset(persistNames, 0, sizeof(persistNames));

    if (sceneRuntime->data.archetypes)
    {
        // Count persistent archetypes
        for (u32 i = 0; i < sceneRuntime->data.archetypeCount; i++)
        {
            if (FLAG_CHECK(sceneRuntime->data.archetypes[i].flags, ARCH_PERSISTENT))
                persistCount++;
        }

        // Stash persistent archetypes into a side array
        if (persistCount > 0)
        {
            persistArchetypes = (Archetype *)dalloc(sizeof(Archetype) * persistCount, MEM_TAG_SCENE);
            u32 p = 0;
            for (u32 i = 0; i < sceneRuntime->data.archetypeCount; i++)
            {
                if (FLAG_CHECK(sceneRuntime->data.archetypes[i].flags, ARCH_PERSISTENT))
                {
                    persistArchetypes[p] = sceneRuntime->data.archetypes[i];
                    strncpy(persistNames[p], sceneRuntime->data.archetypeNames[i],
                            MAX_SCENE_NAME - 1);
                    p++;
                }
            }
        }

        // Destroy only non-persistent archetypes
        for (u32 i = 0; i < sceneRuntime->data.archetypeCount; i++)
        {
            if (!FLAG_CHECK(sceneRuntime->data.archetypes[i].flags, ARCH_PERSISTENT))
                destroyArchetype(&sceneRuntime->data.archetypes[i]);
        }
        dfree(sceneRuntime->data.archetypes,
              sizeof(Archetype) * sceneRuntime->data.archetypeCount, MEM_TAG_SCENE);
        sceneRuntime->data.archetypes    = NULL;
        sceneRuntime->data.archetypeCount = 0;
    }
    if (sceneRuntime->data.materials)
    {
        dfree(sceneRuntime->data.materials,
              sizeof(Material) * sceneRuntime->data.materialCount, MEM_TAG_SCENE);
        sceneRuntime->data.materials    = NULL;
        sceneRuntime->data.materialCount = 0;
    }
    if (sceneRuntime->data.modelRefs)
    {
        dfree(sceneRuntime->data.modelRefs,
              sizeof(c8[MAX_NAME_SIZE]) * sceneRuntime->data.modelRefCount, MEM_TAG_SCENE);
        sceneRuntime->data.modelRefs = NULL;
        sceneRuntime->data.modelRefCount = 0;
    }
    if (sceneRuntime->data.texRefs)
    {
        dfree(sceneRuntime->data.texRefs,
              sizeof(SceneTexRef) * sceneRuntime->data.texRefCount, MEM_TAG_SCENE);
        sceneRuntime->data.texRefs = NULL;
        sceneRuntime->data.texRefCount = 0;
    }

    // Load new scene
    sceneRuntime->data = loadScene(filePath);
    if (!sceneRuntime->data.archetypes || sceneRuntime->data.archetypeCount == 0)
    {
        ERROR("sceneRuntimeLoad: failed to load scene '%s'", filePath);
        // Restore persistent archetypes even on failure
        if (persistArchetypes)
        {
            sceneRuntime->data.archetypes = persistArchetypes;
            sceneRuntime->data.archetypeCount = persistCount;
            for (u32 p = 0; p < persistCount; p++)
                strncpy(sceneRuntime->data.archetypeNames[p], persistNames[p],
                        MAX_SCENE_NAME - 1);
        }
        sceneRuntime->loaded = false;
        return false;
    }

    sceneRemapModelIDs(&sceneRuntime->data);

    // Merge persistent archetypes back into the new scene's archetype array
    if (persistCount > 0 && persistArchetypes)
    {
        u32 newTotal = sceneRuntime->data.archetypeCount + persistCount;
        Archetype *merged = (Archetype *)dalloc(sizeof(Archetype) * newTotal, MEM_TAG_SCENE);
        if (merged)
        {
            // Copy new scene archetypes first
            memcpy(merged, sceneRuntime->data.archetypes,
                   sizeof(Archetype) * sceneRuntime->data.archetypeCount);

            // Append persistent archetypes
            for (u32 p = 0; p < persistCount; p++)
            {
                merged[sceneRuntime->data.archetypeCount + p] = persistArchetypes[p];
                strncpy(sceneRuntime->data.archetypeNames[sceneRuntime->data.archetypeCount + p],
                        persistNames[p], MAX_SCENE_NAME - 1);
            }

            dfree(sceneRuntime->data.archetypes,
                  sizeof(Archetype) * sceneRuntime->data.archetypeCount, MEM_TAG_SCENE);
            sceneRuntime->data.archetypes = merged;
            sceneRuntime->data.archetypeCount = newTotal;
        }
        dfree(persistArchetypes, sizeof(Archetype) * persistCount, MEM_TAG_SCENE);
        persistArchetypes = NULL;
    }

    // Re-extract field pointers
    Archetype *arch = &sceneRuntime->data.archetypes[0];
    sceneRuntime->entityCount      = archetypeEntityCount(arch);
    sceneRuntime->positions        = (Vec3 *)findField(&sceneRuntime->data, "position");
    sceneRuntime->rotations        = (Vec4 *)findField(&sceneRuntime->data, "rotation");
    sceneRuntime->scales           = (Vec3 *)findField(&sceneRuntime->data, "scale");
    sceneRuntime->isActive         = (b8   *)findField(&sceneRuntime->data, "isActive");
    sceneRuntime->modelIDs         = (u32  *)findField(&sceneRuntime->data, "modelID");
    sceneRuntime->shaderHandles    = (u32  *)findField(&sceneRuntime->data, "shaderHandle");
    sceneRuntime->materialIDs      = (u32  *)findField(&sceneRuntime->data, "materialID");
    sceneRuntime->sceneCameraFlags = (b8   *)findField(&sceneRuntime->data, "isSceneCamera");
    sceneRuntime->archetypeIDs     = (u32  *)findField(&sceneRuntime->data, "archetypeID");
    sceneRuntime->ecsSlotIDs       = (u32  *)findField(&sceneRuntime->data, "ecsSlotID");
    sceneRuntime->archetypeHashes  = (u64  *)findField(&sceneRuntime->data, "archetypeHash");

    // Apply materials to ResourceManager
    if (sceneRuntime->data.materialCount > 0 && sceneRuntime->data.materials && resources)
    {
        u32 count = sceneRuntime->data.materialCount;
        if (count > resources->materialCount) count = resources->materialCount;
        memcpy(resources->materialBuffer, sceneRuntime->data.materials,
               sizeof(Material) * count);
        resources->materialUsed = count;
    }

    sceneRuntime->loaded = true;

    // Invoke post-load callback after the new scene is fully ready
    if (g_onAfterLoad)
        g_onAfterLoad(g_callbackData);

    INFO("sceneRuntimeLoad: '%s' (%u entities)", filePath, sceneRuntime->entityCount);
    return true;
}

void sceneRuntimeDestroy(void)
{
    if (!sceneRuntime) return;

    if (sceneRuntime->data.archetypes)
    {
        for (u32 i = 0; i < sceneRuntime->data.archetypeCount; i++)
            destroyArchetype(&sceneRuntime->data.archetypes[i]);
        dfree(sceneRuntime->data.archetypes,
              sizeof(Archetype) * sceneRuntime->data.archetypeCount, MEM_TAG_SCENE);
    }
    if (sceneRuntime->data.materials)
        dfree(sceneRuntime->data.materials,
              sizeof(Material) * sceneRuntime->data.materialCount, MEM_TAG_SCENE);
    if (sceneRuntime->data.modelRefs)
        dfree(sceneRuntime->data.modelRefs,
              sizeof(c8[MAX_NAME_SIZE]) * sceneRuntime->data.modelRefCount, MEM_TAG_SCENE);
    if (sceneRuntime->data.texRefs)
        dfree(sceneRuntime->data.texRefs,
              sizeof(SceneTexRef) * sceneRuntime->data.texRefCount, MEM_TAG_SCENE);

    dfree(sceneRuntime, sizeof(SceneRuntime), MEM_TAG_SCENE);
    sceneRuntime = NULL;
}

//=====================================================================================================================

SceneData bakeScene(Scene *scene)
{
    SceneData sd = {0};
    if (!scene)
        return sd;

    EntityManager *em = &scene->manager;
    sd.archetypeCount = em->archetypeCount;
    sd.archetypes = em->archetypes; 

    for (u32 i = 0; i < em->archetypeCount && i < MAX_SCENE_ARCHETYPES; i++)
    {
        if (em->archetypes[i].layout && em->archetypes[i].layout->name)
        {
            strncpy(sd.archetypeNames[i],
                    em->archetypes[i].layout->name,
                    MAX_SCENE_NAME - 1);
        }
    }
    return sd;
}

// Layout:
//   SceneFileHeader
//   for each archetype:
//     archetypeName  [MAX_SCENE_NAME bytes]
//     fieldCount     (u32)
//     FieldFileHeader * fieldCount
//     capacity       (u32)
//     flags          (u8, v4+)
//     entityCount    (u32)
//     raw SOA data   (fieldCount blocks, each entityCount * fieldSize bytes)
//                    v7: a "fieldValues" field holds each entity's archetype data values
//                    (SCENE_FIELD_VALUES_SIZE bytes, format in druid.h); loadScene checks them
//   materialCount    (u32)
//   Material * materialCount   raw structs; their GL texture handles only mean something in
//                              the process that saved them
//   modelRefCount    (u32, v5+)
//   modelRef [MAX_NAME_SIZE bytes] * modelRefCount      (v5+) archetype-0 model file names
//   texNameCount     (u32, v6+) materialCount * SCENE_MATERIAL_TEX_SLOTS
//   texName  [MAX_NAME_SIZE bytes] * texNameCount       (v6+) per material: albedo, normal,
//                              metallic, roughness; "" = no texture. Loaders re-resolve the
//                              material handles from these names.

// The texture name saveScene writes for one material slot. First matching rule wins:
//  1. The slot still holds the handle it had right after the scene loaded and resolved its
//     names: write the name the file gave it, unchanged. This keeps a texture that is not
//     loaded right now (empty table, missing file), even when its old handle happens to equal
//     some other texture's handle.
//  2. The handle belongs to a loaded texture: write that texture's name (someone picked it).
//  3. The handle is nonzero but belongs to no loaded texture: keep the file's name rather
//     than write an empty one.
//  4. Otherwise write "" (no texture). A slot the file named only gets here when its handle
//     went from nonzero to 0 after load, i.e. an edit or preset cleared it, so a texture
//     assignment is never dropped unless someone removed it.
static void texNameForSave(const SceneData *data, u32 refIndex, u32 handle, c8 outName[MAX_NAME_SIZE])
{
    memset(outName, 0, MAX_NAME_SIZE);

    const SceneTexRef *ref = NULL;
    if (data->texRefs && refIndex < data->texRefCount)
        ref = &data->texRefs[refIndex];

    if (ref && handle == ref->loadedHandle)
    {
        strncpy(outName, ref->name, MAX_NAME_SIZE);
        outName[MAX_NAME_SIZE - 1] = '\0';
        return;
    }
    if (textureNameFromHandle(handle, outName))
        return;
    if (ref && handle != 0)
    {
        strncpy(outName, ref->name, MAX_NAME_SIZE);
        outName[MAX_NAME_SIZE - 1] = '\0';
    }
}

b8 saveScene(const c8 *filePath, SceneData *data)
{
    if (!filePath || !data)
    {
        ERROR("saveScene: NULL path or data");
        return false;
    }

    // loadScene refuses more than SCENE_MAX_TEX_NAMES texture names, so refuse to write that
    // many here, before fopen truncates the old file.
    if ((u64)data->materialCount * SCENE_MATERIAL_TEX_SLOTS > SCENE_MAX_TEX_NAMES)
    {
        ERROR("saveScene: %u materials is more than a scene file can hold (max %u)",
              data->materialCount, SCENE_MAX_TEX_NAMES / SCENE_MATERIAL_TEX_SLOTS);
        return false;
    }

    // Build optional model-name refs for archetype 0 so modelID can be remapped
    // on load when resource index ordering differs.
    u32 modelRefCount = 0;
    c8 (*modelRefs)[MAX_NAME_SIZE] = NULL;
    if (data->archetypeCount > 0 && data->archetypes && resources)
    {
        Archetype *arch0 = &data->archetypes[0];
        if (arch0->layout && arch0->activeChunkCount > 0)
        {
            i32 modelField = findFieldIndex(arch0->layout, "modelID");
            if (modelField >= 0)
            {
                modelRefCount = archetypeEntityCount(arch0);
                if (modelRefCount > 0)
                {
                    u64 modelRefsSize = (u64)modelRefCount * sizeof(*modelRefs);
                    modelRefs = (c8 (*)[MAX_NAME_SIZE])dalloc(modelRefsSize, MEM_TAG_SCENE);
                    if (modelRefs) memset(modelRefs, 0, modelRefsSize);
                    // No buffer: write no refs, not a count with no data behind it (which
                    // would also shift the v6 texture-name block out of place).
                    else modelRefCount = 0;
                }

                u32 cursor = 0;
                for (u32 ch = 0; ch < arch0->activeChunkCount && cursor < modelRefCount; ch++)
                {
                    u32 count = arch0->arena[ch].count;
                    u32 *ids = (u32 *)arch0->arena[ch].fields[modelField];
                    if (!ids)
                    {
                        cursor += count;
                        continue;
                    }

                    for (u32 e = 0; e < count && cursor < modelRefCount; e++, cursor++)
                    {
                        u32 mid = ids[e];
                        if (mid == (u32)-1 || mid >= resources->modelUsed)
                            continue;

                        const c8 *src = resources->modelBuffer[mid].name;
                        if (!src || src[0] == '\0')
                            continue;

                        const c8 *slash = strrchr(src, '/');
                        if (!slash) slash = strrchr(src, '\\');
                        const c8 *base = slash ? slash + 1 : src;

                        strncpy(modelRefs[cursor], base, MAX_NAME_SIZE - 1);
                        modelRefs[cursor][MAX_NAME_SIZE - 1] = '\0';
                    }
                }
            }
        }
    }

    FILE *f = fopen(filePath, "wb");
    if (!f)
    {
        ERROR("saveScene: cannot open %s for writing", filePath);
        return false;
    }

    SceneFileHeader hdr = {0};
    hdr.magic = SCENE_MAGIC;
    hdr.version = SCENE_VERSION;
    hdr.archetypeCount = data->archetypeCount;
    fwrite(&hdr, sizeof(SceneFileHeader), 1, f);

    for (u32 a = 0; a < data->archetypeCount; a++)
    {
        Archetype *arch = &data->archetypes[a];
        StructLayout *lay = arch->layout;

        // archetype name (fixed-size block)
        fwrite(data->archetypeNames[a], MAX_SCENE_NAME, 1, f);

        // field layout so the file is self-describing
        fwrite(&lay->count, sizeof(u32), 1, f);
        for (u32 fi = 0; fi < lay->count; fi++)
        {
            FieldFileHeader fh = {0};
            strncpy(fh.name, lay->fields[fi].name, MAX_FIELD_NAME - 1);
            fh.size = lay->fields[fi].size;
            fwrite(&fh, sizeof(FieldFileHeader), 1, f);
        }

        // entity capacity (so loader doesn't shrink the arena)
        fwrite(&arch->capacity, sizeof(u32), 1, f);

        // archetype flags (v4+): ARCH_SINGLE, ARCH_PERSISTENT, ARCH_BUFFERED, ARCH_PHYSICS_BODY
        fwrite(&arch->flags, sizeof(u8), 1, f);

        // total live entity count across all chunks
        // Count the rows that are about to be written below, chunk by chunk.
        // The archetype's cached count is NOT used: the editor changes chunk
        // counts directly, so the cache can be stale, and a header that says 2
        // while 3 rows follow makes the loader read every column shifted.
        u32 liveCount = 0;
        for (u32 ch = 0; ch < arch->activeChunkCount; ch++)
            liveCount += arch->arena[ch].count;
        if (liveCount != archetypeEntityCount(arch))
            WARN("saveScene: '%s' cached entity count was %u but its chunks hold %u rows; saving %u",
                 lay->name, archetypeEntityCount(arch), liveCount, liveCount);
        fwrite(&liveCount, sizeof(u32), 1, f);

        // raw SOA data — linearize all chunks into a flat stream per field
        for (u32 fi = 0; fi < lay->count; fi++)
        {
            u32 fieldSize = lay->fields[fi].size;
            for (u32 ch = 0; ch < arch->activeChunkCount; ch++)
            {
                u32 chunkCount = arch->arena[ch].count;
                u32 bytes = fieldSize * chunkCount;
                if (bytes > 0)
                {
                    fwrite(arch->arena[ch].fields[fi], bytes, 1, f);
                }
            }
        }
    }

    // -- material block --
    fwrite(&data->materialCount, sizeof(u32), 1, f);
    if (data->materialCount > 0 && data->materials)
    {
        fwrite(data->materials, sizeof(Material), data->materialCount, f);
    }

    // v5+: optional model-name references for archetype-0 entities
    fwrite(&modelRefCount, sizeof(u32), 1, f);
    if (modelRefCount > 0 && modelRefs)
    {
        fwrite(modelRefs, sizeof(*modelRefs), modelRefCount, f);
    }

    if (modelRefs)
        dfree(modelRefs, sizeof(*modelRefs) * modelRefCount, MEM_TAG_SCENE);

    // v6+: a texture name for every slot of every material, so a process whose GL handles
    // differ can re-resolve the raw handles in the material block above.
    u32 texNameCount = 0;
    if (data->materialCount > 0 && data->materials)
        texNameCount = data->materialCount * SCENE_MATERIAL_TEX_SLOTS;
    fwrite(&texNameCount, sizeof(u32), 1, f);
    for (u32 m = 0; m < data->materialCount && texNameCount > 0; m++)
    {
        const Material *mat = &data->materials[m];
        u32 handles[SCENE_MATERIAL_TEX_SLOTS] = { mat->albedoTex, mat->normalTex,
                                                 mat->metallicTex, mat->roughnessTex };
        for (u32 s = 0; s < SCENE_MATERIAL_TEX_SLOTS; s++)
        {
            c8 texName[MAX_NAME_SIZE];
            texNameForSave(data, m * SCENE_MATERIAL_TEX_SLOTS + s, handles[s], texName);
            fwrite(texName, MAX_NAME_SIZE, 1, f);
        }
    }

    // A failed write (disk full, drive gone) must not be reported as a saved scene.
    b8 writeFailed = ferror(f) != 0;
    if (fclose(f) != 0)
        writeFailed = true;
    if (writeFailed)
    {
        ERROR("saveScene: writing %s failed; the file on disk is incomplete", filePath);
        return false;
    }

    INFO("Saved scene to %s (%u archetypes, %u materials)",
         filePath, data->archetypeCount, data->materialCount);
    return true;
}

// Reads the v6 texture-name block into out->texRefs. The block must name exactly
// SCENE_MATERIAL_TEX_SLOTS textures for each loaded material. On any problem it logs an ERROR,
// frees what it allocated and leaves out->texRefs NULL, so the materials keep the handles stored
// in the file rather than being half re-resolved.
static void readSceneTexRefs(FILE *f, const c8 *filePath, SceneData *out)
{
    u32 nameCount = 0;
    if (fread(&nameCount, sizeof(u32), 1, f) != 1)
    {
        ERROR("loadScene: %s ends before its texture-name count; material textures keep their saved handles",
              filePath);
        return;
    }

    u64 expected = 0;
    if (out->materials)
        expected = (u64)out->materialCount * SCENE_MATERIAL_TEX_SLOTS;
    if ((u64)nameCount != expected || nameCount > SCENE_MAX_TEX_NAMES)
    {
        ERROR("loadScene: %s has %u texture names, expected %llu (%u materials x %u slots, max %u); "
              "material textures keep their saved handles",
              filePath, nameCount, (unsigned long long)expected, out->materialCount,
              SCENE_MATERIAL_TEX_SLOTS, SCENE_MAX_TEX_NAMES);
        return;
    }
    if (nameCount == 0)
        return;

    SceneTexRef *refs = (SceneTexRef *)dalloc(sizeof(SceneTexRef) * nameCount, MEM_TAG_SCENE);
    if (!refs)
    {
        ERROR("loadScene: no memory for %u texture names from %s; material textures keep their saved handles",
              nameCount, filePath);
        return;
    }
    memset(refs, 0, sizeof(SceneTexRef) * nameCount);

    for (u32 i = 0; i < nameCount; i++)
    {
        if (fread(refs[i].name, MAX_NAME_SIZE, 1, f) != 1)
        {
            ERROR("loadScene: %s is cut short inside its texture names (%u of %u read); "
                  "material textures keep their saved handles",
                  filePath, i, nameCount);
            dfree(refs, sizeof(SceneTexRef) * nameCount, MEM_TAG_SCENE);
            return;
        }
        refs[i].name[MAX_NAME_SIZE - 1] = '\0'; // a corrupt name must not run past its buffer
    }

    out->texRefs = refs;
    out->texRefCount = nameCount;
}

// Upper bound on fields per archetype in a scene file. The scene entity has about 40; it stops
// a corrupt count from asking for a huge layout.
#define SCENE_MAX_FIELDS 256

// The entity's name for a log line: its "name" field if the archetype has one, else its index.
static void sceneEntityLabel(Archetype *arch, u32 chunk, u32 row, u32 index, c8 *out, u32 outSize)
{
    snprintf(out, outSize, "#%u", index);
    i32 nameField = findFieldIndex(arch->layout, "name");
    if (nameField < 0 || arch->layout->fields[nameField].size != MAX_NAME_SIZE) return;
    const c8 *name = (const c8 *)arch->arena[chunk].fields[nameField] + (u64)MAX_NAME_SIZE * row;
    if (name[0] != '\0') snprintf(out, outSize, "%.*s", (int)(outSize - 1), name);
}

// v7: the scene file is external input, so every entity's "fieldValues" block is checked here.
// A corrupt block is zeroed (the entity loses its values, nothing else) with an ERROR naming
// the entity; a field of the wrong size is reported and left for its users to skip.
static void checkSceneFieldValues(Archetype *arch, const c8 *filePath)
{
    i32 field = findFieldIndex(arch->layout, SCENE_FIELD_VALUES_NAME);
    if (field < 0) return;   // a scene from before v7: no values
    if (arch->layout->fields[field].size != SCENE_FIELD_VALUES_SIZE)
    {
        ERROR("loadScene: %s: field '%s' is %u bytes, expected %u; entity values are not used",
              filePath, SCENE_FIELD_VALUES_NAME, arch->layout->fields[field].size, SCENE_FIELD_VALUES_SIZE);
        return;
    }

    u32 index = 0;
    u32 rejected = 0;
    for (u32 ch = 0; ch < arch->activeChunkCount; ch++)
    {
        u8 *blocks = (u8 *)arch->arena[ch].fields[field];
        for (u32 row = 0; row < arch->arena[ch].count; row++, index++)
        {
            u8 *block = blocks + (u64)SCENE_FIELD_VALUES_SIZE * row;
            FieldValueList list;
            c8 why[128];
            if (fieldValuesParse(block, &list, why, sizeof(why))) continue;

            c8 label[64];
            sceneEntityLabel(arch, ch, row, index, label, sizeof(label));
            ERROR("loadScene: %s: entity '%s' has corrupt data values (%s); they were dropped",
                  filePath, label, why);
            memset(block, 0, SCENE_FIELD_VALUES_SIZE);
            rejected++;
        }
    }
    if (rejected > 0)
        ERROR("loadScene: %s: %u entities lost their data values (see above)", filePath, rejected);
}

SceneData loadScene(const c8 *filePath)
{
    SceneData out = {0};
    if (!filePath)
    {
        ERROR("loadScene: NULL path");
        return out;
    }

    FILE *f = fopen(filePath, "rb");
    if (!f)
    {
        ERROR("loadScene: cannot open %s", filePath);
        return out;
    }

    SceneFileHeader hdr = {0};
    if (fread(&hdr, sizeof(SceneFileHeader), 1, f) != 1)
    {
        ERROR("loadScene: failed to read header");
        fclose(f);
        return out;
    }

    if (hdr.magic != SCENE_MAGIC)
    {
        ERROR("loadScene: bad magic – not a Druid scene file");
        fclose(f);
        return out;
    }

    // Accept any version >= 2; the format is self-describing (field names + sizes
    // are stored inline) so older scenes can be loaded and migrated at runtime.
    if (hdr.version < 2 || hdr.version > SCENE_VERSION)
    {
        ERROR("loadScene: unsupported version %u (expected 2–%u)",
              hdr.version, SCENE_VERSION);
        fclose(f);
        return out;
    }
    if (hdr.version < SCENE_VERSION)
        WARN("loadScene: scene version %u < current %u — will migrate on next save",
             hdr.version, SCENE_VERSION);

    // archetypeNames has MAX_SCENE_ARCHETYPES slots; a bigger count would write past it.
    if (hdr.archetypeCount == 0 || hdr.archetypeCount > MAX_SCENE_ARCHETYPES)
    {
        ERROR("loadScene: %s has %u archetypes (must be 1 to %u)", filePath, hdr.archetypeCount,
              MAX_SCENE_ARCHETYPES);
        fclose(f);
        return out;
    }

    out.archetypeCount = hdr.archetypeCount;
    out.archetypes =
        (Archetype *)dalloc(sizeof(Archetype) * hdr.archetypeCount, MEM_TAG_SCENE);
    if (!out.archetypes)
    {
        ERROR("loadScene: allocation failed");
        fclose(f);
        return out;
    }
    memset(out.archetypes, 0, sizeof(Archetype) * hdr.archetypeCount);

    for (u32 a = 0; a < hdr.archetypeCount; a++)
    {
        //archetype name 
        fread(out.archetypeNames[a], MAX_SCENE_NAME, 1, f);
        out.archetypeNames[a][MAX_SCENE_NAME - 1] = '\0';   // strlen below must stop inside the buffer

        // field layout
        u32 fieldCount = 0;
        if (fread(&fieldCount, sizeof(u32), 1, f) != 1 || fieldCount == 0 || fieldCount > SCENE_MAX_FIELDS)
        {
            ERROR("loadScene: %s: archetype %u has a field count of %u (must be 1 to %u) or the file "
                  "ends there; the scene was not loaded past it", filePath, a, fieldCount, SCENE_MAX_FIELDS);
            fclose(f);
            out.archetypeCount = a;
            return out;
        }

        FieldInfo *fields =
            (FieldInfo *)dalloc(sizeof(FieldInfo) * fieldCount, MEM_TAG_SCENE);

        for (u32 fi = 0; fi < fieldCount; fi++)
        {
            FieldFileHeader fh = {0};
            if (fread(&fh, sizeof(FieldFileHeader), 1, f) != 1)
                ERROR("loadScene: %s ends inside the field list of archetype %u", filePath, a);
            fh.name[MAX_FIELD_NAME - 1] = '\0';   // a corrupt name must not run past its buffer

            // duplicate name string so it persists
            u32 len = (u32)strlen(fh.name);
            c8 *nameCopy = (c8 *)dalloc(len + 1, MEM_TAG_SCENE);
            memcpy(nameCopy, fh.name, len + 1);

            fields[fi].name = nameCopy;
            fields[fi].size = fh.size;
            fields[fi].temperature = FIELD_TEMP_COLD;
        }

        // build a StructLayout from what we just read
        StructLayout *layout =
            (StructLayout *)dalloc(sizeof(StructLayout), MEM_TAG_SCENE);

        u32 nameLen = (u32)strlen(out.archetypeNames[a]);
        c8 *layoutName = (c8 *)dalloc(nameLen + 1, MEM_TAG_SCENE);
        memcpy(layoutName, out.archetypeNames[a], nameLen + 1);

        layout->name = layoutName;
        layout->fields = fields;
        layout->count = fieldCount;

        // capacity (saved so we don't shrink the arena)
        u32 capacity = 0;
        fread(&capacity, sizeof(u32), 1, f);
        if (capacity == 0)
            capacity = 128; // fallback default

        // archetype flags (v4+)
        u8 archFlags = 0;
        if (hdr.version >= 4)
            fread(&archFlags, sizeof(u8), 1, f);

        // live entity count
        u32 liveCount = 0;
        fread(&liveCount, sizeof(u32), 1, f);

        // ensure capacity is at least as large as the live count,
        // and always at least 128 so there is room for new entities.
        if (capacity < 128)
            capacity = 128;
        if (capacity < liveCount)
            capacity = liveCount;

        // One chunk for all of it: the editor takes arena[0].count as the scene's entity count
        // and indexes every field as one flat array, so a scene split over chunks would load
        // short. Chunk views are contiguous per field anyway, so this costs nothing. The
        // capacity is rounded up to the SIMD width createArchetype rounds the chunk down to.
        capacity = ((capacity + CHUNK_SIMD_ALIGN - 1) / CHUNK_SIMD_ALIGN) * CHUNK_SIMD_ALIGN;
        u64 wholeSceneBytes = (u64)getEntitySize(layout) * capacity;
        if (wholeSceneBytes > CHUNK_DEFAULT_SIZE && wholeSceneBytes <= 0xFFFFFFFFull)
            out.archetypes[a].chunkSizeBytes = (u32)wholeSceneBytes;

        if (!createArchetype(layout, capacity, &out.archetypes[a]))
        {
            ERROR("loadScene: failed to create archetype '%s'",
                  out.archetypeNames[a]);
            fclose(f);
            // Reset archetypeCount to only successfully loaded archetypes
            out.archetypeCount = a;
            return out;
        }
        out.archetypes[a].flags = archFlags;

        // read SOA data — distribute into chunks
        {
            Archetype *loadArch = &out.archetypes[a];
            u32 remaining = liveCount;
            u32 chunkIdx = 0;

            while (remaining > 0 && chunkIdx < loadArch->arenaCount)
            {
                u32 toRead = remaining;
                if (toRead > loadArch->chunkCapacity)
                    toRead = loadArch->chunkCapacity;

                loadArch->arena[chunkIdx].count = toRead;

                for (u32 fi = 0; fi < fieldCount; fi++)
                {
                    u32 bytes = fields[fi].size * toRead;
                    if (bytes > 0 && fread(loadArch->arena[chunkIdx].fields[fi], bytes, 1, f) != 1)
                    {
                        ERROR("loadScene: %s is cut short inside the data of field '%s' of '%s'; "
                              "entities keep zeros or partial values there", filePath,
                              fields[fi].name, out.archetypeNames[a]);
                    }
                }

                remaining -= toRead;
                chunkIdx++;
            }
            loadArch->activeChunkCount = chunkIdx;
            loadArch->cachedEntityCount = liveCount;  // Update entity count cache
            checkSceneFieldValues(loadArch, filePath);
        }
    }

    // The v6 texture-name block comes after the material and model-ref blocks, so it can only
    // be found when every byte before it was read.
    b8 tailInSync = true;

    u32 matCount = 0;
    if (fread(&matCount, sizeof(u32), 1, f) != 1)
    {
        tailInSync = false;
    }
    else if (matCount > 0)
    {
        out.materialCount = matCount;
        out.materials = (Material *)dalloc(sizeof(Material) * matCount, MEM_TAG_SCENE);
        if (!out.materials || fread(out.materials, sizeof(Material), matCount, f) != matCount)
            tailInSync = false;
    }

    if (hdr.version >= 5)
    {
        u32 modelRefCount = 0;
        if (fread(&modelRefCount, sizeof(u32), 1, f) != 1)
        {
            tailInSync = false;
        }
        else if (modelRefCount > 0)
        {
            out.modelRefs = (c8 (*)[MAX_NAME_SIZE])dalloc(sizeof(*out.modelRefs) * modelRefCount, MEM_TAG_SCENE);
            if (out.modelRefs)
            {
                size_t got = fread(out.modelRefs, sizeof(*out.modelRefs), modelRefCount, f);
                if (got != modelRefCount)
                {
                    dfree(out.modelRefs, sizeof(*out.modelRefs) * modelRefCount, MEM_TAG_SCENE);
                    out.modelRefs = NULL;
                    out.modelRefCount = 0;
                    tailInSync = false;
                }
                else
                {
                    out.modelRefCount = modelRefCount;
                }
            }
            else
            {
                tailInSync = false;
            }
        }
    }

    if (hdr.version >= 6)
    {
        if (tailInSync)
            readSceneTexRefs(f, filePath, &out);
        else
            ERROR("loadScene: cannot reach the texture names in %s (an earlier block is cut short or "
                  "could not be allocated); material textures keep their saved handles", filePath);
    }

    fclose(f);

    // Opportunistic remap when resources are already available.
    sceneRemapModelIDs(&out);
    sceneResolveMaterialTextures(&out);

    INFO("Loaded scene from %s (%u archetypes, %u materials)",
         filePath, out.archetypeCount, out.materialCount);
    return out;
}


SceneManager *createSceneManager(u32 sceneCapacity)
{
    SceneManager *manager = (SceneManager *)dalloc(sizeof(SceneManager), MEM_TAG_SCENE);
    if (!manager)
    {
        ERROR("Failed to allocate memory for SceneManager");
        return NULL;
    }

    // create an arena for scene data
    manager->data = (Arena *)dalloc(sizeof(Arena), MEM_TAG_SCENE);
    if (!manager->data)
    {
        ERROR("Failed to allocate memory for SceneManager arena");
        dfree(manager, sizeof(SceneManager), MEM_TAG_SCENE);
        return NULL;
    }

    // 1024 bytes extra
    const u32 EXTRA_DATA = 1024;

    if (!arenaCreate(manager->data,
                     sizeof(SceneManager) +
                         (sizeof(SceneData) + (EXTRA_DATA) * sceneCapacity +
                          sizeof(Scene))))
    {
        ERROR("Failed to create arena for SceneManager");
        dfree(manager->data, sizeof(Arena), MEM_TAG_SCENE);
        dfree(manager, sizeof(SceneManager), MEM_TAG_SCENE);
        return NULL;
    }
    manager->scenes =
        (SceneData *)aalloc(manager->data, sizeof(SceneData) * sceneCapacity);
    if (!manager->scenes)
    {
        ERROR("Failed to allocate memory for SceneData array");
        dfree(manager, sizeof(SceneManager), MEM_TAG_SCENE);
        return NULL;
    }

    manager->sceneCapacity = sceneCapacity;
    manager->sceneCount = 0;

    // allocate the current scene as an empty scene
    manager->currentScene = (Scene *)aalloc(manager->data, sizeof(Scene));
    if (!manager->currentScene)
    {
        ERROR("Failed to allocate memory for current Scene");
        arenaDestroy(manager->data);
        dfree(manager, sizeof(SceneManager), MEM_TAG_SCENE);
        return NULL;
    }

    return manager;
}

void destroySceneManager(SceneManager *manager)
{
    if (!manager)
        return;

    arenaDestroy(manager->data);
    dfree(manager, sizeof(SceneManager), MEM_TAG_SCENE);
    DEBUG("Destroyed scene manager");
}

u32 addScene(SceneManager *manager, SceneData *sceneData)
{
    if (manager->sceneCount >= manager->sceneCapacity)
    {
        WARN("SceneManager capacity reached, cannot add more scenes");
        return (u32)-1;
    }

    manager->scenes[manager->sceneCount] = *sceneData;
    manager->sceneCount++;
    return manager->sceneCount - 1;
}

void removeScene(SceneManager *manager, u32 sceneIndex)
{
    if (sceneIndex >= manager->sceneCount)
    {
        WARN("Invalid scene index %u for removal", sceneIndex);
        return;
    }

    // shift all scenes down
    for (u32 i = sceneIndex; i < manager->sceneCount - 1; i++)
    {
        manager->scenes[i] = manager->scenes[i + 1];
    }
    manager->sceneCount--;
}

void switchScene(SceneManager *manager, u32 sceneIndex)
{
    if (sceneIndex >= manager->sceneCount)
    {
        WARN("switchScene: invalid index %u", sceneIndex);
        return;
    }

    // Collect persistent archetypes from the current scene
    Scene *cur = manager->currentScene;
    u32 persistCount = 0;
    Archetype *persistArchetypes = NULL;

    for (u32 i = 0; i < cur->manager.archetypeCount; i++)
    {
        if (FLAG_CHECK(cur->manager.archetypes[i].flags, ARCH_PERSISTENT))
            persistCount++;
    }

    if (persistCount > 0)
    {
        persistArchetypes = (Archetype *)dalloc(sizeof(Archetype) * persistCount, MEM_TAG_SCENE);
        u32 p = 0;
        for (u32 i = 0; i < cur->manager.archetypeCount; i++)
        {
            if (FLAG_CHECK(cur->manager.archetypes[i].flags, ARCH_PERSISTENT))
                persistArchetypes[p++] = cur->manager.archetypes[i];
        }
    }

    // Destroy only non-persistent archetypes
    for (u32 i = 0; i < cur->manager.archetypeCount; i++)
    {
        if (!FLAG_CHECK(cur->manager.archetypes[i].flags, ARCH_PERSISTENT))
            destroyArchetype(&cur->manager.archetypes[i]);
    }

    // Apply the stored SceneData as the new live scene
    SceneData *sd = &manager->scenes[sceneIndex];
    cur->manager.archetypeCount = sd->archetypeCount;
    cur->manager.archetypes = sd->archetypes;

    // Append persistent archetypes to the new scene
    if (persistCount > 0 && persistArchetypes)
    {
        // Need to grow the archetype array to hold persistent entries
        u32 newTotal = cur->manager.archetypeCount + persistCount;
        Archetype *merged = (Archetype *)dalloc(sizeof(Archetype) * newTotal, MEM_TAG_SCENE);
        if (merged)
        {
            memcpy(merged, cur->manager.archetypes,
                   sizeof(Archetype) * cur->manager.archetypeCount);
            memcpy(merged + cur->manager.archetypeCount, persistArchetypes,
                   sizeof(Archetype) * persistCount);
            cur->manager.archetypes = merged;
            cur->manager.archetypeCount = newTotal;
        }
        dfree(persistArchetypes, sizeof(Archetype) * persistCount, MEM_TAG_SCENE);
    }

    INFO("Switched to scene %u (%u persistent archetypes carried over)",
         sceneIndex, persistCount);
}
