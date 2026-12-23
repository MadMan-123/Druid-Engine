#include "../../include/druid.h"
#include <string.h>

GameRuntime *runtime = NULL;

// Engine shader files. copyEngineFiles in the editor copies them into <project>/res/engine/.
#define ENGINE_GBUFFER_VERT  "./" ENGINE_RES_FOLDER "gbuffer.vert"
#define ENGINE_GBUFFER_FRAG  "./" ENGINE_RES_FOLDER "gbuffer.frag"
#define ENGINE_LIGHTING_VERT "./" ENGINE_RES_FOLDER "deferred_lighting.vert"
#define ENGINE_LIGHTING_FRAG "./" ENGINE_RES_FOLDER "deferred_lighting.frag"
#define ENGINE_SKYBOX_VERT   "./" ENGINE_RES_FOLDER "Skybox.vert"
#define ENGINE_SKYBOX_FRAG   "./" ENGINE_RES_FOLDER "Skybox.frag"

// Most fields an archetype layout may have for runtimeAddSystem to map it to scene fields.
#define RUNTIME_MAX_SYSTEM_FIELDS 128

// Compile one engine shader pair. A missing file is an ERROR that says how to fix it.
static u32 runtimeLoadEngineShader_(const c8 *vertPath, const c8 *fragPath)
{
    const c8 *paths[2] = {vertPath, fragPath};
    for (u32 i = 0; i < 2; i++)
    {
        if (!fileExists(paths[i]))
        {
            ERROR("runtime: engine shader '%s' is missing. Open the project in the editor and "
                  "run Project > Update Engine Files to copy it into res/engine/.", paths[i]);
            return 0;
        }
    }

    u32 program = createGraphicsProgram(vertPath, fragPath);
    if (program == 0)
        ERROR("runtime: engine shader '%s' + '%s' failed to compile or link", vertPath, fragPath);
    return program;
}

// The shader readResources registered as "default" (res/shader.vert + res/shader.frag).
static u32 runtimeFindForwardShader_(void)
{
    u32 idx = 0;
    if (!resources || !findInMap(&resources->shaderIDs, "default", &idx) || idx >= resources->shaderUsed)
    {
        ERROR("runtime: no 'default' shader loaded. res/shader.vert and res/shader.frag are "
              "missing or failed to compile, so the forward path cannot draw.");
        return 0;
    }
    return resources->shaderHandles[idx];
}

static b8 nameEqualsNoCase(const c8 *a, const c8 *b)
{
    if (!a || !b) return false;
    while (*a && *b)
    {
        c8 ca = (*a >= 'A' && *a <= 'Z') ? (c8)(*a + 32) : *a;
        c8 cb = (*b >= 'A' && *b <= 'Z') ? (c8)(*b + 32) : *b;
        if (ca != cb) return false;
        a++;
        b++;
    }
    return *a == *b;
}

// True when scene entity id is assigned to an archetype the runtime owns. Those entities are
// drawn by the archetype's render, so the plain scene pass must skip them.
static b8 runtimeEntityIsClaimed_(const GameRuntime *rt, u32 id)
{
    if (!sceneRuntime || !sceneRuntime->archetypeHashes) return false;
    u64 hash = sceneRuntime->archetypeHashes[id];
    if (hash == 0ull) return false;
    for (u32 s = 0; s < rt->systemCount; s++)
    {
        if (rt->systems[s].nameHash == hash) return true;
    }
    return false;
}

// Standalone: make a static body for every scene collider no running archetype claims.
// runtimeUpdate calls it when rt->sceneBodiesDirty says the claims or the scene changed.
static void runtimeRebuildSceneBodies_(const GameRuntime *rt)
{
    sceneBodiesDestroy();
    if (!sceneRuntime || !sceneRuntime->loaded) return;
    if (sceneRuntime->data.archetypeCount == 0 || !sceneRuntime->data.archetypes) return;

    Archetype *scnArch = &sceneRuntime->data.archetypes[0];
    u32 count = sceneRuntime->entityCount;
    if (count == 0) return;

    b8 *claimed = (b8 *)dalloc(sizeof(b8) * count, MEM_TAG_GAME);
    if (!claimed)
    {
        ERROR("runtime: out of memory building the scene collider list; the scene has no colliders");
        return;
    }
    for (u32 id = 0; id < count; id++)
        claimed[id] = runtimeEntityIsClaimed_(rt, id);

    sceneBodiesCreate(scnArch, claimed);
    dfree(claimed, sizeof(b8) * count, MEM_TAG_GAME);
}

DAPI RuntimeConfig runtimeDefaultConfig(void)
{
    RuntimeConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.gravity         = (Vec3){0.0f, -9.81f, 0.0f};
    cfg.physicsTimestep = 1.0f / 60.0f;
    cfg.camFov          = 70.0f;
    cfg.camNear         = 0.1f;
    cfg.camFar          = 1000.0f;
    cfg.camStartPos     = (Vec3){0.0f, 2.0f, 8.0f};
    cfg.camAspect       = 16.0f / 9.0f;
    return cfg;
}

static void runtimeLoadSkybox_(GameRuntime *rt)
{
    const c8 *suffixes[6] = {"right.jpg","left.jpg","top.jpg","bottom.jpg","front.jpg","back.jpg"};
    c8 paths[6][MAX_PATH_LENGTH];
    const c8 *faces[6];
    for (u32 i = 0; i < 6; i++)
    {
        snprintf(paths[i], sizeof(paths[i]), "./res/Textures/Skybox/%s", suffixes[i]);
        if (!fileExists(paths[i])) return;
        faces[i] = paths[i];
    }
    rt->skyboxShader = runtimeLoadEngineShader_(ENGINE_SKYBOX_VERT, ENGINE_SKYBOX_FRAG);
    if (rt->skyboxShader == 0) return;  // error already logged; draw without a skybox
    rt->skyboxTex    = createCubeMapTexture(faces, 6);
    rt->skyboxMesh   = createSkyboxMesh();
}

static void runtimeDrawScene_(const GameRuntime *rt)
{
    if (!sceneRuntime || !sceneRuntime->loaded || !renderer || !resources) return;

    u32 shader = renderer->defaultShader;
    if (shader == 0) return;  // runtimeCreate already logged why there is no shader
    glUseProgram(shader);
    profileCountShaderBind();

    for (u32 id = 0; id < sceneRuntime->entityCount; id++)
    {
        if (!sceneRuntime->isActive  || !sceneRuntime->isActive[id])  continue;
        if (!sceneRuntime->modelIDs) continue;
        if (runtimeEntityIsClaimed_(rt, id)) continue;
        u32 modelID = sceneRuntime->modelIDs[id];
        if (modelID >= resources->modelUsed) continue;

        Model    *model = &resources->modelBuffer[modelID];
        Vec3 pos = sceneRuntime->positions ? sceneRuntime->positions[id] : v3Zero;
        Vec4 rot = sceneRuntime->rotations ? sceneRuntime->rotations[id] : quatIdentity();
        Vec3 scl = sceneRuntime->scales    ? sceneRuntime->scales[id]    : v3One;
        Transform t = {pos, rot, scl};
        updateShaderModel(shader, t);

        for (u32 m = 0; m < model->meshCount; m++)
        {
            u32 mi   = model->meshIndices[m];
            if (mi >= resources->meshUsed) continue;
            u32 matI = model->materialIndices[m];
            if (sceneRuntime->materialIDs && sceneRuntime->materialIDs[id] != (u32)-1)
                matI = sceneRuntime->materialIDs[id];
            // No material assigned: NULL draws plain white instead of invisible.
            Material *meshMaterial = (matI < resources->materialUsed) ? &resources->materialBuffer[matI] : NULL;
            MaterialUniforms unis = getMaterialUniforms(shader);
            updateMaterial(meshMaterial, &unis);
            drawMesh(&resources->meshBuffer[mi]);
        }
    }
}

// ---- project.settings ----
// The editor's Settings menu writes this file in the project root: "key = value" lines.
// ProjectSettings and what reads it are described in druid.h. Unknown keys are skipped,
// so an older engine can read a newer file.
#define PROJECT_SETTINGS_FILE     "project.settings"
#define PROJECT_WINDOW_SIDE_MIN   320      // pixels; smaller is a typing mistake
#define PROJECT_WINDOW_SIDE_MAX   16384    // pixels; larger than any GPU target

// Reads a whole number in [lo, hi]. A bad value is a WARN and leaves *out alone.
static void projectSettingInt_(const c8 *key, const c8 *value, i32 lo, i32 hi, i32 *out)
{
    c8 *end = NULL;
    long n = strtol(value, &end, 10);
    if (end == value || *end != '\0' || n < lo || n > hi)
    {
        WARN("project.settings: %s = '%.40s' is not a whole number from %d to %d, ignored", key, value, lo, hi);
        return;
    }
    *out = (i32)n;
}

DAPI ProjectSettings projectSettingsRead(const c8 *projectDir)
{
    ProjectSettings ps;
    memset(&ps, 0, sizeof(ps));
    ps.vsync = true;

    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", projectDir, PROJECT_SETTINGS_FILE);
    FILE *f = fopen(path, "rb");
    if (!f) return ps;
    ps.found = true;

    c8 line[512];
    while (fgets(line, sizeof(line), f))
    {
        c8 *equals = strchr(line, '=');
        if (line[0] == '#' || !equals) continue;

        // Cut the line into a key and a value with the spaces around each removed.
        *equals = '\0';
        c8 *key = line;
        while (*key == ' ' || *key == '\t') key++;
        c8 *keyEnd = equals;
        while (keyEnd > key && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) keyEnd--;
        *keyEnd = '\0';

        c8 *value = equals + 1;
        while (*value == ' ' || *value == '\t') value++;
        c8 *valueEnd = value + strlen(value);
        while (valueEnd > value && (valueEnd[-1] == ' ' || valueEnd[-1] == '\t' ||
                                    valueEnd[-1] == '\r' || valueEnd[-1] == '\n')) valueEnd--;
        *valueEnd = '\0';

        i32 flag = -1;
        if (strcmp(key, "window_width") == 0)
            projectSettingInt_(key, value, PROJECT_WINDOW_SIDE_MIN, PROJECT_WINDOW_SIDE_MAX, &ps.windowWidth);
        else if (strcmp(key, "window_height") == 0)
            projectSettingInt_(key, value, PROJECT_WINDOW_SIDE_MIN, PROJECT_WINDOW_SIDE_MAX, &ps.windowHeight);
        else if (strcmp(key, "fullscreen") == 0)
        {
            projectSettingInt_(key, value, 0, 1, &flag);
            if (flag >= 0) ps.fullscreen = (b8)flag;
        }
        else if (strcmp(key, "vsync") == 0)
        {
            projectSettingInt_(key, value, 0, 1, &flag);
            if (flag >= 0) ps.vsync = (b8)flag;
        }
        else if (strcmp(key, "pipeline") == 0)
        {
            if (strcmp(value, "forward") == 0)       ps.forwardPipeline = true;
            else if (strcmp(value, "deferred") == 0) ps.forwardPipeline = false;
            else WARN("project.settings: pipeline = '%.40s' is not 'deferred' or 'forward', ignored", value);
        }
        else if (strcmp(key, "window_title") == 0)
            snprintf(ps.windowTitle, sizeof(ps.windowTitle), "%s", value);
    }
    fclose(f);
    return ps;
}

DAPI GameRuntime *runtimeCreate(const c8 *projectDir, RuntimeConfig cfg)
{
    if (runtime) return runtime;

    runtime = (GameRuntime *)dalloc(sizeof(GameRuntime), MEM_TAG_GAME);
    if (!runtime) return NULL;
    memset(runtime, 0, sizeof(GameRuntime));

    strncpy(runtime->projectDir, projectDir, MAX_PATH_LENGTH - 1);
    runtime->config       = cfg;
    runtime->standaloneMode = (strcmp(projectDir, ".") == 0);

    // Built-in Box/Plane/Sphere models must exist before the scene loads, because scene load
    // re-resolves each entity's model by name (sceneRemapModelIDs). The editor registers its own.
    if (runtime->standaloneMode)
        resRegisterBuiltinPrimitives(resources);

    // Renderer — created before the scene loads so sceneRuntimeInit can apply the scene camera.
    ProjectSettings projectSettings;
    memset(&projectSettings, 0, sizeof(projectSettings));
    if (runtime->standaloneMode)
    {
        // The window itself was already made from this file (initSystems). Only the pipeline is left.
        projectSettings = projectSettingsRead(projectDir);
        runtime->forwardShader = runtimeFindForwardShader_();
        if (!renderer && display)
        {
            f32 aspect = (cfg.camAspect > 0.0f) ? cfg.camAspect : 16.0f / 9.0f;
            Renderer *r = createRenderer(display, cfg.camFov, cfg.camNear, cfg.camFar, 8, 16, 8);
            if (r)
            {
                r->defaultShader = runtime->forwardShader;
                u32 slot = rendererAcquireCamera(r, cfg.camStartPos, cfg.camFov,
                                                 aspect, cfg.camNear, cfg.camFar);
                rendererSetActiveCamera(r, slot);
            }
            else
            {
                ERROR("runtimeCreate: createRenderer failed — nothing will be drawn");
            }
        }
    }

    // Scene — always load if not already available (editor play mode never pre-loads sceneRuntime)
    if (!sceneRuntime || !sceneRuntime->loaded)
        sceneRuntimeInit(projectDir);

    // Prefabs — scan <projectDir>/prefabs/*.prefab
    if (prefabRegistryCreate())
    {
        c8 prefabDir[MAX_PATH_LENGTH];
        snprintf(prefabDir, sizeof(prefabDir), "%s/prefabs", projectDir);
        prefabLoadDirectory(prefabDir);
    }

    if (runtime->standaloneMode)
    {
        // Physics
        physInit(cfg.gravity, cfg.physicsTimestep);
        runtime->world = physicsWorld;
        if (!physicsWorld)
            ERROR("runtimeCreate: physInit failed — nothing will be simulated");

        // Built before the first physics step, once druidRegisterArchetypes has let every
        // archetype claim its entities; building now would make those entities static too.
        runtime->sceneBodiesDirty = true;

        // Deferred pipeline shaders. Deferred needs both; if either is missing, fall back to
        // the forward "default" shader so the scene still draws instead of a black screen.
        runtime->gbufferShader  = runtimeLoadEngineShader_(ENGINE_GBUFFER_VERT,  ENGINE_GBUFFER_FRAG);
        runtime->lightingShader = runtimeLoadEngineShader_(ENGINE_LIGHTING_VERT, ENGINE_LIGHTING_FRAG);
        if (renderer)
        {
            b8 haveDeferredShaders = runtime->gbufferShader != 0 && runtime->lightingShader != 0;
            if (haveDeferredShaders && !projectSettings.forwardPipeline && !renderer->useDeferredRendering)
                rendererEnableDeferred(renderer, (u32)display->screenWidth, (u32)display->screenHeight);
            if (!haveDeferredShaders)
            {
                ERROR("runtimeCreate: deferred rendering off, using the forward 'default' shader");
                rendererDisableDeferred(renderer);
            }
            else if (projectSettings.forwardPipeline && renderer->useDeferredRendering)
            {
                // project.settings asks for forward. createRenderer turned deferred on.
                rendererDisableDeferred(renderer);
            }
            // The lighting shader reads lightCount from this buffer. Upload an empty list so it
            // reads 0 (unlit albedo) rather than whatever an unbound buffer returns.
            if (renderer->useDeferredRendering)
                rendererUploadLights(renderer, NULL, 0);
        }

        // Skybox (optional — skipped silently if textures absent)
        runtimeLoadSkybox_(runtime);
    }

    // Always track renderer and scene references (editor or standalone)
    runtime->renderer = renderer;
    runtime->scene = sceneRuntime;
    if (renderer)
        runtime->camera = (Camera *)bufferGet(&renderer->cameras, renderer->activeCamera);

    return runtime;
}

//=====================================================================================================================
// Archetype systems (standalone)

// Number of scene entities assigned to the archetype with this name hash.
static u32 runtimeCountSceneEntities_(u64 nameHash)
{
    if (!sceneRuntime || !sceneRuntime->loaded || !sceneRuntime->archetypeHashes) return 0;
    u32 count = 0;
    for (u32 id = 0; id < sceneRuntime->entityCount; id++)
    {
        if (sceneRuntime->archetypeHashes[id] == nameHash) count++;
    }
    return count;
}

// Reserve one entity slot. Buffered archetypes go through the pool so Alive and the free list
// stay correct; others append. Gives the slot's chunk field pointers and its index in the chunk.
static b8 runtimeReserveSlot_(Archetype *arch, void ***outFields, u32 *outLocalIdx, u32 *outPoolIdx)
{
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED))
        return archetypePoolSpawnFields(arch, outPoolIdx, outLocalIdx, outFields);

    u64 handle = 0;
    if (!createEntityInArchetype(arch, &handle)) return false;

    // Unpack ENTITY_PACK: archId << 32 | chunk << 16 | local index
    u32 chunkIdx = (u32)((handle >> 16) & 0xFFFFu);
    u32 localIdx = (u32)(handle & 0xFFFFu);
    *outFields   = getArchetypeFields(arch, chunkIdx);
    *outLocalIdx = localIdx;
    *outPoolIdx  = chunkIdx * arch->chunkCapacity + localIdx;
    return *outFields != NULL;
}

// Give the row its store ids from the scene entity: a transform (Transform field), a
// renderable from its model and material (Render field) and a body from its physics fields
// (Body field). An archetype without a Transform field is data-only and gets none.
// Failures are logged by the attach calls; the row stays without that id.
static void runtimeAttachStoreIds_(Archetype *arch, u32 row, SceneRuntime *scn, u32 id)
{
    if (arch->transformField < 0) return;

    Vec3 pos = scn->positions ? scn->positions[id] : v3Zero;
    Vec4 rot = scn->rotations ? scn->rotations[id] : quatIdentity();
    Vec3 scl = scn->scales    ? scn->scales[id]    : v3One;
    if (transformIDIsInvalid(archetypeAttachTransform(arch, row, pos, rot, scl))) return;

    if (arch->renderField >= 0)
    {
        u32 modelID = scn->modelIDs ? scn->modelIDs[id] : (u32)-1;
        RenderID render = archetypeAttachRenderable(arch, row, modelID);
        if (!renderableIDIsInvalid(render) && scn->materialIDs && scn->materialIDs[id] != (u32)-1)
            renderableSetMaterial(render, scn->materialIDs[id]);
    }

    if (arch->bodyField >= 0)
    {
        BodyDesc desc = sceneEntityBodyDesc(&scn->data.archetypes[0], id, NULL);
        archetypeAttachBody(arch, row, &desc);
    }
}

// Copy every scene entity assigned to this system's archetype into it. Mirrors the editor's
// populateEcsArchetypes: user fields are matched to scene fields by name (any case) and size,
// and the store ids come from the scene entity (runtimeAttachStoreIds_).
static void runtimeFillFromScene_(RuntimeSystem *sys)
{
    SceneRuntime *scn = sceneRuntime;
    if (!scn || !scn->loaded || !scn->archetypeHashes) return;
    if (scn->data.archetypeCount == 0 || !scn->data.archetypes) return;

    Archetype    *scnArch   = &scn->data.archetypes[0];
    StructLayout *scnLayout = scnArch->layout;
    void        **scnFields = getArchetypeFields(scnArch, 0);
    StructLayout *layout    = sys->arch.layout;
    if (!scnLayout || !scnFields) return;

    if (layout->count > RUNTIME_MAX_SYSTEM_FIELDS)
    {
        ERROR("runtimeAddSystem: '%s' has %u fields, more than the %u the runtime can map. "
              "Its scene entities were not copied in.", layout->name, layout->count,
              RUNTIME_MAX_SYSTEM_FIELDS);
        return;
    }

    // For each archetype field: the matching scene field index, or -1. Store id fields
    // never match: the scene has no "Transform", "Render" or "Body" field.
    i32 fieldMap[RUNTIME_MAX_SYSTEM_FIELDS];
    for (u32 f = 0; f < layout->count; f++)
    {
        fieldMap[f] = -1;
        for (u32 sf = 0; sf < scnLayout->count; sf++)
        {
            if (!nameEqualsNoCase(layout->fields[f].name, scnLayout->fields[sf].name)) continue;
            if (layout->fields[f].size == scnLayout->fields[sf].size)
                fieldMap[f] = (i32)sf;
            break;
        }
    }

    // Per-entity values for the archetype's own fields (scene v7), and the entity name for
    // their log lines. loadScene already reported a block of the wrong size; it is not used.
    const u8 *valueBlocks = NULL;
    const c8 *entityNames = NULL;
    for (u32 sf = 0; sf < scnLayout->count; sf++)
    {
        const FieldInfo *info = &scnLayout->fields[sf];
        if (nameEqualsNoCase(info->name, SCENE_FIELD_VALUES_NAME) && info->size == SCENE_FIELD_VALUES_SIZE)
            valueBlocks = (const u8 *)scnFields[sf];
        if (nameEqualsNoCase(info->name, "name") && info->size == MAX_NAME_SIZE)
            entityNames = (const c8 *)scnFields[sf];
    }

    u32 added = 0;
    u32 ignoredColliders = 0;   // scene colliders on entities of an archetype with no Body field
    for (u32 id = 0; id < scn->entityCount; id++)
    {
        if (scn->archetypeHashes[id] != sys->nameHash) continue;

        void **dst      = NULL;
        u32    localIdx = 0;
        u32    poolIdx  = 0;
        if (!runtimeReserveSlot_(&sys->arch, &dst, &localIdx, &poolIdx))
        {
            ERROR("runtimeAddSystem: '%s' is full (capacity %u); scene entity %u and later ones "
                  "were not added. Raise its capacity in the editor.", layout->name,
                  sys->arch.capacity, id);
            break;
        }

        for (u32 f = 0; f < layout->count; f++)
        {
            i32 sf = fieldMap[f];
            if (sf < 0) continue;
            u32 size = layout->fields[f].size;
            memcpy((u8 *)dst[f] + (u64)size * localIdx, (u8 *)scnFields[sf] + (u64)size * id, size);
        }
        // After the name-matched copy: the entity's own values are the more specific ones.
        // The runtime has no type names, so values are matched by name and size only;
        // the editor also checks the type at play and flags a mismatch in its Inspector.
        // ponytail: a value retyped at equal size (u32 -> f32) reaches the exe as raw bytes;
        // put type names in the generated layouts if that ever bites.
        if (valueBlocks)
        {
            c8 label[64];
            snprintf(label, sizeof(label), "#%u", id);
            if (entityNames && entityNames[(u64)MAX_NAME_SIZE * id] != '\0')
                snprintf(label, sizeof(label), "%.63s", entityNames + (u64)MAX_NAME_SIZE * id);
            fieldValuesApplyToRow(valueBlocks + (u64)SCENE_FIELD_VALUES_SIZE * id, layout, dst, NULL,
                                  localIdx, label);
        }
        runtimeAttachStoreIds_(&sys->arch, poolIdx, scn, id);
        if (sys->arch.bodyField < 0)
        {
            b8 hasCollider = false;
            sceneEntityBodyDesc(scnArch, id, &hasCollider);
            if (hasCollider) ignoredColliders++;
        }

        // Game code finds an entity's slot in the archetype through the scene's ecsSlotID.
        if (scn->ecsSlotIDs) scn->ecsSlotIDs[id] = poolIdx;
        added++;
    }

    if (ignoredColliders > 0)
        WARN("runtimeAddSystem: %u scene entities of '%s' have a collider, but '%s' has no Body "
             "field, so they do not collide. Tick isPhysicsBody and regenerate it to simulate them.",
             ignoredColliders, layout->name, layout->name);
    INFO("runtimeAddSystem: '%s' filled with %u scene entities", layout->name, added);
}

DAPI Archetype *runtimeAddSystem(GameRuntime *rt, StructLayout *layout, u32 capacity,
                                 u8 flags, GetECSSystemFn getSystem)
{
    if (!rt || !layout || !layout->name || !getSystem)
    {
        ERROR("runtimeAddSystem: NULL runtime, layout, layout name or getSystem");
        return NULL;
    }

    // Editor play mode: the editor creates, fills, updates and renders archetypes itself.
    if (!rt->standaloneMode) return NULL;

    if (rt->systemCount >= RUNTIME_MAX_SYSTEMS)
    {
        ERROR("runtimeAddSystem: too many systems (max %u); '%s' was not added",
              RUNTIME_MAX_SYSTEMS, layout->name);
        return NULL;
    }
    if (capacity == 0)
    {
        ERROR("runtimeAddSystem: '%s' has capacity 0; it was not added", layout->name);
        return NULL;
    }

    RuntimeSystem *sys = &rt->systems[rt->systemCount];
    memset(sys, 0, sizeof(RuntimeSystem));
    sys->nameHash = archetypeHashFromName(layout->name);

    if (sceneRuntime && sceneRuntime->loaded && !sceneRuntime->archetypeHashes)
        WARN("runtimeAddSystem: the scene has no 'archetypeHash' field, so no scene entities can "
             "be assigned to '%s'. Re-save the scene in the editor.", layout->name);

    // Buffered: capacity is the pool size. Otherwise it is a minimum; every assigned scene
    // entity must fit.
    b8  isBuffered = FLAG_CHECK(flags, ARCH_BUFFERED);
    u32 createCap  = capacity;
    u32 matched    = runtimeCountSceneEntities_(sys->nameHash);
    if (!isBuffered && matched > createCap) createCap = matched;

    sys->arch.flags = flags;
    if (isBuffered) sys->arch.poolCapacity = capacity;
    if (!createArchetype(layout, createCap, &sys->arch))
    {
        ERROR("runtimeAddSystem: createArchetype failed for '%s'", layout->name);
        memset(sys, 0, sizeof(RuntimeSystem));
        return NULL;
    }
    rt->systemCount++;

    // Same order as the editor's play start: plugin init, fill from scene, then the
    // scene colliders this archetype does not claim.
    getSystem(&sys->plugin);
    if (sys->plugin.init) sys->plugin.init(&sys->arch);

    runtimeFillFromScene_(sys);
    rt->sceneBodiesDirty = true;    // this archetype now claims its scene entities

    return &sys->arch;
}

// A system with no entities only ticks or draws when it is buffered (spawns at runtime).
static b8 runtimeSystemIsActive_(RuntimeSystem *sys)
{
    if (FLAG_CHECK(sys->arch.flags, ARCH_BUFFERED)) return true;
    return archetypeEntityCount(&sys->arch) > 0;
}

static void runtimeRenderSystems_(GameRuntime *rt)
{
    for (u32 s = 0; s < rt->systemCount; s++)
    {
        RuntimeSystem *sys = &rt->systems[s];
        if (!runtimeSystemIsActive_(sys)) continue;
        // Renderables draw in rendererDrawRenderables; this is only for custom drawing.
        if (sys->plugin.render)
            sys->plugin.render(&sys->arch, renderer);
    }
}

DAPI void runtimeUpdate(GameRuntime *rt, f32 dt)
{
    if (!rt) return;
    rt->scene = sceneRuntime;

    if (!rt->standaloneMode) return;

    // Ready: once per system, before any system's first update. By now every
    // runtimeAddSystem has filled its archetype from the scene, so a ready function can
    // read its own rows and other archetypes' rows.
    for (u32 s = 0; s < rt->systemCount; s++)
    {
        RuntimeSystem *sys = &rt->systems[s];
        if (sys->readyCalled) continue;
        sys->readyCalled = true;
        if (sys->plugin.ready) sys->plugin.ready(&sys->arch);
    }

    // Archetype systems (the editor runs its own in play mode)
    for (u32 s = 0; s < rt->systemCount; s++)
    {
        RuntimeSystem *sys = &rt->systems[s];
        if (!sys->plugin.update || !runtimeSystemIsActive_(sys)) continue;
        sys->plugin.update(&sys->arch, dt);
    }

    // Scene colliders, if the scene or the claims changed, then step physics
    if (rt->sceneBodiesDirty)
    {
        runtimeRebuildSceneBodies_(rt);
        rt->sceneBodiesDirty = false;
    }
    if (physicsWorld)
        physWorldStep(physicsWorld, dt);

    // Push camera + time to UBO — called at end of gameUpdate so camera is already moved
    if (renderer)
        rendererBeginFrame(renderer, dt);
}

// True when runtimeBeginScenePass opened the Geometry GPU pass itself (forward rendering).
// With deferred rendering rendererBeginDeferredPass opens it and rendererEndDeferredPass closes it.
static b8 s_forwardGeometryOpen = false;

DAPI void runtimeBeginScenePass(GameRuntime *rt, f32 dt)
{
    (void)dt;
    if (!rt || !rt->standaloneMode || !renderer) return;

    if (renderer->useDeferredRendering && rt->gbufferShader)
    {
        rendererBeginDeferredPass(renderer);
        renderer->defaultShader = rt->gbufferShader;
    }
    else
    {
        profileGpuPassBegin(GPU_PASS_GEOMETRY);
        s_forwardGeometryOpen = true;
        renderer->defaultShader = rt->forwardShader;
    }

    runtimeDrawScene_(rt);
    runtimeRenderSystems_(rt);
    rendererDrawRenderables(renderer);
}

DAPI void runtimeEndScenePass(GameRuntime *rt)
{
    if (!rt || !rt->standaloneMode || !renderer) return;

    if (renderer->useDeferredRendering && rt->lightingShader)
    {
        rendererEndDeferredPass(renderer);
        rendererLightingPass(renderer, rt->lightingShader);

        // Restore default forward shader for anything drawn after (gizmos, UI, etc.)
        renderer->defaultShader = rt->forwardShader;
    }
    if (s_forwardGeometryOpen)
    {
        s_forwardGeometryOpen = false;
        profileGpuPassEnd();
    }

    // Skybox
    if (rt->skyboxMesh && rt->skyboxTex && rt->skyboxShader)
    {
        profileGpuPassBegin(GPU_PASS_SKYBOX);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glUseProgram(rt->skyboxShader);
        glBindVertexArray(rt->skyboxMesh->vao);
        // Unit 0: the skybox sampler's default. The old bind used whichever unit was active,
        // which was 0 only because the deferred rendererLightingPass happened to leave it there.
        glBindTextureUnit(0, rt->skyboxTex);
        glDrawArrays(GL_TRIANGLES, 0, 36);
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        profileCountShaderBind();
        profileCountTextureBind();
        g_drawCalls++;
        g_triangles += 12;
        g_vertices  += 36;
        profileGpuPassEnd();
    }
}

DAPI void runtimeDestroy(GameRuntime *rt)
{
    if (!rt) return;

    if (rt->standaloneMode)
    {
        // Same order as the editor's play stop: system destroy, scene colliders, physics,
        // then the archetypes (which free their own bodies).
        for (u32 s = 0; s < rt->systemCount; s++)
        {
            if (rt->systems[s].plugin.destroy) rt->systems[s].plugin.destroy();
        }
        sceneBodiesDestroy();
        physShutdown();
        for (u32 s = 0; s < rt->systemCount; s++)
            destroyArchetype(&rt->systems[s].arch);
        rt->systemCount = 0;
        sceneRuntimeDestroy();
        if (rt->skyboxMesh)     { freeMesh(rt->skyboxMesh);      rt->skyboxMesh     = NULL; }
        if (rt->skyboxTex)      { freeTexture(rt->skyboxTex);    rt->skyboxTex      = 0;    }
        if (rt->skyboxShader)   { freeShader(rt->skyboxShader);  rt->skyboxShader   = 0;    }
        if (rt->gbufferShader)  { freeShader(rt->gbufferShader); rt->gbufferShader  = 0;    }
        if (rt->lightingShader) { freeShader(rt->lightingShader);rt->lightingShader = 0;    }
    }

    prefabRegistryDestroy();
    dfree(rt, sizeof(GameRuntime), MEM_TAG_GAME);
    runtime = NULL;
}

DAPI b8 changeScene(GameRuntime *rt, const c8 *sceneName)
{
    if (!rt || !sceneName) return false;

    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/scenes/%s", rt->projectDir, sceneName);

    if (!sceneRuntimeLoad(path)) return false;

    rt->scene = sceneRuntime;

    // The old scene's colliders go with it (rebuilt before the next physics step).
    // Editor play mode builds its own from the live scene.
    if (rt->standaloneMode)
        rt->sceneBodiesDirty = true;

    // ponytail: systems are filled once in runtimeAddSystem; refill here if scene switching
    // with per-scene archetype entities is needed.
    if (rt->systemCount > 0)
        WARN("changeScene: archetype systems keep the entities copied from the first scene");

    return true;
}

DAPI Camera *getActiveCamera(GameRuntime *rt)
{
    if (!rt || !rt->renderer) return NULL;
    rt->camera = (Camera *)bufferGet(&rt->renderer->cameras, rt->renderer->activeCamera);
    return rt->camera;
}
