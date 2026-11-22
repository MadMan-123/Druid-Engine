
// Define DRUID_H to enable archetype definitions in this compilation unit
#define DRUID_H

#include "editor.h"
#include "hub.h"
#include "project_builder.h"
#include "archetype_header.h"
#include "changes.h"
#include "console.h"
#include "../deps/imgui/imgui.h"
#include "../deps/imgui/imgui_impl_opengl3.h"
#include "../deps/imgui/imgui_impl_sdl3.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <iostream>

#include "../deps/imgui/imgui_internal.h"
#include "entitypicker.h"

// OpenGL constants (from GL/gl.h)
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370
#define GL_LINEAR 0x2601
#define GL_NEAREST 0x2600
#define GL_MIN_FILTER 0x2801
#define GL_MAG_FILTER 0x2800

#ifdef _WIN32
#pragma push_macro("ERROR")
#undef ERROR
#include <windows.h>
#pragma pop_macro("ERROR")
#else
#include <sys/stat.h>
#endif

// Some platform/third-party headers may define ERROR as a non-callable macro.
// Force this translation unit to use the engine logging API macro.
#ifdef ERROR
#undef ERROR
#endif
#define ERROR(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_ERROR, message, ##__VA_ARGS__)

// SceneEntity archetype definition — field order matches rebindArchetypeFields() expectations
#define SCENEENTITY_FIELDS(FIELD)                                                   \
    FIELD(SE_POS,           "position",          Vec3, HOT)                         \
    FIELD(SE_ROT,           "rotation",          Vec4, HOT)                         \
    FIELD(SE_SCALE,         "scale",             Vec3, HOT)                         \
    FIELD(SE_ACTIVE,        "isActive",          b8,   HOT)                         \
    FIELD(SE_NAME,          "name",              c8[MAX_NAME_SIZE], COLD)           \
    FIELD(SE_MODEL_ID,      "modelID",           u32,  COLD)                        \
    FIELD(SE_SHADER,        "shaderHandle",      u32,  COLD)                        \
    FIELD(SE_MATERIAL,      "materialID",        u32,  COLD)                        \
    FIELD(SE_ARCH_ID,       "archetypeID",       u32,  COLD)                        \
    FIELD(SE_ARCH_HASH,     "archetypeHash",     u64,  COLD)                        \
    FIELD(SE_SCENE_CAM,     "isSceneCamera",     b8,   COLD)                        \
    FIELD(SE_ECS_SLOT,      "ecsSlotID",         u32,  COLD)                        \
    FIELD(SE_TAG,           "tag",               c8[32], COLD)                      \
    FIELD(SE_PHYS_TYPE,     "physicsBodyType",   u32,  COLD)                        \
    FIELD(SE_MASS,          "mass",              f32,  COLD)                        \
    FIELD(SE_COLLIDER_SHAPE,"colliderShape",     u32,  COLD)                        \
    FIELD(SE_SPHERE_R,      "sphereRadius",      f32,  COLD)                        \
    FIELD(SE_HALF_X,        "colliderHalfX",     f32,  COLD)                        \
    FIELD(SE_HALF_Y,        "colliderHalfY",     f32,  COLD)                        \
    FIELD(SE_HALF_Z,        "colliderHalfZ",     f32,  COLD)                        \
    FIELD(SE_IS_LIGHT,      "isLight",           b8,   COLD)                        \
    FIELD(SE_LIGHT_TYPE,    "lightType",         u32,  COLD)                        \
    FIELD(SE_LIGHT_RANGE,   "lightRange",        f32,  COLD)                        \
    FIELD(SE_LIGHT_R,       "lightColorR",       f32,  COLD)                        \
    FIELD(SE_LIGHT_G,       "lightColorG",       f32,  COLD)                        \
    FIELD(SE_LIGHT_B,       "lightColorB",       f32,  COLD)                        \
    FIELD(SE_LIGHT_INT,     "lightIntensity",    f32,  COLD)                        \
    FIELD(SE_LIGHT_DIR_X,   "lightDirX",         f32,  COLD)                        \
    FIELD(SE_LIGHT_DIR_Y,   "lightDirY",         f32,  COLD)                        \
    FIELD(SE_LIGHT_DIR_Z,   "lightDirZ",         f32,  COLD)                        \
    FIELD(SE_LIGHT_IN_CONE, "lightInnerCone",    f32,  COLD)                        \
    FIELD(SE_LIGHT_OUT_CONE,"lightOuterCone",    f32,  COLD)                        \
    FIELD(SE_COLLIDER_OFF_X,"ColliderOffsetX",   f32,  COLD)                        \
    FIELD(SE_COLLIDER_OFF_Y,"ColliderOffsetY",   f32,  COLD)                        \
    FIELD(SE_COLLIDER_OFF_Z,"ColliderOffsetZ",   f32,  COLD)                        \
    FIELD(SE_FIELD_VALUES,  SCENE_FIELD_VALUES_NAME, u8[SCENE_FIELD_VALUES_SIZE], COLD)

// Enum for field indices
enum { SCENEENTITY_FIELDS(_ARCH_ENUM_ENTRY) SceneEntity_FIELD_COUNT };

// Field metadata
FieldInfo SceneEntity_fields[] = { SCENEENTITY_FIELDS(_ARCH_FIELD_ENTRY) };
StructLayout SceneEntity = { "SceneEntity", SceneEntity_fields,
                             (u32)(sizeof(SceneEntity_fields) / sizeof(FieldInfo)) };

// Editor-side registry of user-created archetypes
static ArchetypeRegistry g_archRegistry = {0};

// archetypeHashFromName lives in the engine (scene.c) so the standalone runtime
// matches scene entities to archetypes with the exact same hash.

void syncSceneArchetypeHashesFromIDs()
{
    if (!archetypeIDs || !archetypeHashes) return;
    for (u32 e = 0; e < entityCount; e++)
    {
        u32 id = archetypeIDs[e];
        if (id == (u32)-1 || id >= g_archRegistry.count)
            archetypeHashes[e] = 0ull;
        else
            archetypeHashes[e] = archetypeHashFromName(g_archRegistry.entries[id].name);
    }
}

void remapSceneArchetypeIDsFromHashes()
{
    if (!archetypeIDs || !archetypeHashes) return;
    for (u32 e = 0; e < entityCount; e++)
    {
        u64 h = archetypeHashes[e];

        // Back-compat: old scenes have only numeric IDs. Promote once to hash.
        if (h == 0ull)
        {
            u32 oldId = archetypeIDs[e];
            if (oldId != (u32)-1 && oldId < g_archRegistry.count)
            {
                h = archetypeHashFromName(g_archRegistry.entries[oldId].name);
                archetypeHashes[e] = h;
            }
            else
            {
                archetypeIDs[e] = (u32)-1;
                continue;
            }
        }

        u32 mapped = (u32)-1;
        for (u32 a = 0; a < g_archRegistry.count; a++)
        {
            if (archetypeHashFromName(g_archRegistry.entries[a].name) == h)
            {
                mapped = a;
                break;
            }
        }
        archetypeIDs[e] = mapped;
        if (mapped == (u32)-1)
            archetypeHashes[e] = 0ull;
    }
}


Application *editor = nullptr;

// UI state for scene menu modals
c8 scenePathBuffer[512] = "";
static b8 showSaveModal = false;
static b8 showLoadModal = false;
static b8 showNewSceneModal = false;
static b8 showProfiler = true;    // the panel the user opens every session
static b8 showDebug = false;      // rarely wanted; View > Debug turns it on
static b8 showScenesPanel = true;
b8 showSkyboxSettings = false;
static b8 showCameraSettings = false;
b8 showColliders = true;
static b8 showLightGizmos = true;
static b8 showGizmosInPlayMode = false;

// The Entities panel has a "Scene" tab and a "Runtime" tab. Setting the request
// makes the panel switch to that tab on its next draw (Play and Stop use this).
enum EntitiesTab { ENTITIES_TAB_NONE = 0, ENTITIES_TAB_SCENE, ENTITIES_TAB_RUNTIME };
static EntitiesTab g_entitiesTabRequest = ENTITIES_TAB_NONE;
static void drawRuntimeEntitiesTab(void);

// Editor camera clip/fov settings — adjusted via Camera Settings panel
static f32 g_editorFov  = 70.0f;
static f32 g_editorNear = 0.1f;
static f32 g_editorFar  = 1000.0f;

// Skybox face paths (6 faces: right, left, top, bottom, front, back)
static c8 g_skyboxFaces[6][512] = {
    "../res/Textures/Skybox/right.jpg",
    "../res/Textures/Skybox/left.jpg",
    "../res/Textures/Skybox/top.jpg",
    "../res/Textures/Skybox/bottom.jpg",
    "../res/Textures/Skybox/front.jpg",
    "../res/Textures/Skybox/back.jpg"
};

static const c8 *g_skyboxFaceSuffixes[6] = {
    "right.jpg", "left.jpg", "top.jpg",
    "bottom.jpg", "front.jpg", "back.jpg"
};

// Multi-FBO system
Framebuffer viewportFBs[MAX_FBOS] = {0};
Framebuffer finalDisplayFB = {0};  // Final processed result for ImGui
u32 viewportWidth = 0;
u32 viewportHeight = 0;
u32 activeFBO = 0;  // Which FBO to render to

// Screen quad for FBO rendering
Mesh *screenQuadMesh = nullptr;
Mesh *skyboxMesh = nullptr;
u32 cubeMapTexture = 0;
u32 skyboxShader = 0;
u32 skyboxViewLoc = 0;
u32 skyboxProjLoc = 0;

// Shared error string for skybox UI feedback
static char g_skyboxError[256] = "";

// Reload cubemap from 6 individual face texture paths
static void reloadSkyboxFromFaces(const c8 *facePaths[6])
{
    const c8 *faces[6];
    for (u32 i = 0; i < 6; i++)
        faces[i] = facePaths[i];

    // Validate that all 6 face files exist before attempting GPU upload
    b8 allValid = true;
    for (u32 i = 0; i < 6; i++)
    {
        if (!facePaths[i] || facePaths[i][0] == '\0')
        {
            ERROR("Skybox face %u: path is empty", i);
            allValid = false;
            continue;
        }
        if (!fileExists(facePaths[i]))
        {
            ERROR("Skybox face %u missing: %s", i, facePaths[i]);
            allValid = false;
        }
    }
    if (!allValid)
    {
        WARN("Cannot load skybox: one or more face images missing");
        snprintf(g_skyboxError, sizeof(g_skyboxError), "Failed to load skybox: one or more face files not found");
        return;
    }

    // Create the new cubemap FIRST, before destroying the old one
    u32 newTex = createCubeMapTexture(faces, 6);
    if (newTex == 0)
    {
        ERROR("Failed to load skybox cubemap");
        snprintf(g_skyboxError, sizeof(g_skyboxError), "Failed to create cubemap texture (check face image formats)");
        return;
    }

    // Only destroy the old texture after the new one succeeds
    if (cubeMapTexture != 0)
        freeTexture(cubeMapTexture);
    cubeMapTexture = newTex;

    // store the new paths
    for (u32 i = 0; i < 6; i++)
    {
        strncpy(g_skyboxFaces[i], facePaths[i], sizeof(g_skyboxFaces[i]) - 1);
        g_skyboxFaces[i][sizeof(g_skyboxFaces[i]) - 1] = '\0';
    }

    // Keep the renderer's env map in sync with the skybox cubemap
    if (renderer)
        renderer->envMapTex = cubeMapTexture;

    // Clear any previous error on success
    g_skyboxError[0] = '\0';
    INFO("Skybox reloaded");
}

static GizmoColor makeGizmoColor(f32 r, f32 g, f32 b, f32 a)
{
    GizmoColor c;
    c.r = r;
    c.g = g;
    c.b = b;
    c.a = a;
    return c;
}

// Convenience: load skybox from a folder using standard naming
static void reloadSkyboxFromFolder(const c8 *folderPath)
{
    const c8 *suffixes[6] = {"right.jpg","left.jpg","top.jpg","bottom.jpg","front.jpg","back.jpg"};
    c8 paths[6][512];
    const c8 *ptrs[6];
    for (u32 i = 0; i < 6; i++)
    {
        snprintf(paths[i], sizeof(paths[i]), "%s/%s", folderPath, suffixes[i]);
        ptrs[i] = paths[i];
    }
    reloadSkyboxFromFaces(ptrs);
}

f32 viewportWidthPixels = 0.0f;
f32 viewportHeightPixels = 0.0f;
f32 viewportOffsetX = 0.0f;
f32 viewportOffsetY = 0.0f;

Camera sceneCam = {0};
u32 g_editorCamSlot = (u32)-1; // renderer camera slot
b8 *sceneCameraFlags = NULL;
u32 entitySizeCache = 0;
Vec3 EulerAngles = v3Zero;

b8 manipulateTransform = false;

u32 entityCount = 0;
InspectorState currentInspectorState = EMPTY_VIEW;

u32 inspectorEntityID = 0;

u32 arrowShader = 0;
u32 colourLocation = 0;
u32 fboShader = 0;  // FBO post-processing shader
u32 deferredLightingShader = 0;

ManipulateTransformState manipulateState = MANIPULATE_POSITION;

// ---- Live ECS system plugins loaded from the game DLL ----
// During play mode, the editor auto-discovers ECS system entry points from
// the game DLL and calls their update/render callbacks each frame.
static ECSSystemPlugin g_ecsSystems[MAX_ARCHETYPE_SYSTEMS] = {0};
static b8              g_ecsSystemLoaded[MAX_ARCHETYPE_SYSTEMS] = {0};
static u32             g_ecsSystemCount = 0;

// ---- Per-archetype system data (created at play start, destroyed at stop) ----
// Each registered archetype gets its own Archetype instance populated only
// with the scene entities assigned to it. This way each ECS system operates
// on its own field layout and entity set.
// Maximum number of fields per archetype tracked by the editor's scanner and
// prefab UI. All per-field arrays (g_scannedFields, g_scannedFieldNames,
// g_ecsFieldMap, hcIsHot) must use this — a size mismatch corrupts adjacent
// archetype memory at runtime.
#define PREFAB_UI_MAX_FIELDS 64
#define PREFAB_UI_FIELD_DATA 256  // bytes per field
#define EDITOR_FIELD_NAME_MAX 128 // length of in-editor cached field names

static Archetype g_ecsArchetypes[MAX_ARCHETYPE_SYSTEMS] = {0};
static u32      *g_ecsSceneMap[MAX_ARCHETYPE_SYSTEMS]    = {0}; // per-sys idx → scene entity id
static u32       g_ecsArchEntityCount[MAX_ARCHETYPE_SYSTEMS] = {0};
static i32       g_ecsFieldMap[MAX_ARCHETYPE_SYSTEMS][PREFAB_UI_MAX_FIELDS]; // [sys][field] → scene field idx (-1 = no match)

// Scanned field storage — populated by scanProjectArchetypes so the registry
// has valid layout.fields pointers even before the DLL is loaded.
static FieldInfo g_scannedFields[MAX_ARCHETYPE_SYSTEMS][PREFAB_UI_MAX_FIELDS];
static c8        g_scannedFieldNames[MAX_ARCHETYPE_SYSTEMS][PREFAB_UI_MAX_FIELDS][EDITOR_FIELD_NAME_MAX];
// Each field's C type as the header writes it ("u32", "Vec3", "c8[256]"; "" = not known), so the
// value widgets can use the real type rather than guess from the size (a u32 and an f32 are both 4).
static c8        g_scannedFieldTypes[MAX_ARCHETYPE_SYSTEMS][PREFAB_UI_MAX_FIELDS][ARCH_HEADER_TYPE_MAX];

static void setScannedFieldType(u32 archIndex, u32 field, const c8 *typeName)
{
    if (archIndex >= MAX_ARCHETYPE_SYSTEMS || field >= PREFAB_UI_MAX_FIELDS) return;
    snprintf(g_scannedFieldTypes[archIndex][field], ARCH_HEADER_TYPE_MAX, "%s", typeName ? typeName : "");
}


// ---- Resource Manager state (hosts Materials, Textures, Shaders, Models tabs) ----
static b8          showResourceManager   = false;
static i32         g_resourceManagerTab  = 3;   // 0=Textures 1=Shaders 2=Models 3=Materials
static i32         g_selectedMaterialIdx = -1;
static c8          g_matNameFilter[128]  = "";

// ---- Material preset browser state ----
#define MAX_MATERIAL_PRESETS 128
static c8  g_matPresetPaths[MAX_MATERIAL_PRESETS][MAX_PATH_LENGTH];
static c8  g_matPresetNames[MAX_MATERIAL_PRESETS][MAX_NAME_SIZE];
static u32 g_matPresetCount = 0;
static b8  g_matPresetBrowserOpen = false;

// ---- Material dirty-tracking (clean snapshot for unsaved-changes detection) ----
static Material g_matCleanState = {0};
static i32      g_matCleanIdx   = -1;

// Preview resources (lazily initialised on first use, destroyed in destroy())
static GBuffer     g_matPreviewGBuffer   = {0};
static Framebuffer g_matPreviewOutputFBO = {0};
static Mesh       *g_matPreviewSphere    = nullptr;
static b8          g_matPreviewReady     = false;
static const u32   MATPREVIEW_SIZE       = 256;

// Model preview resources
static GBuffer     g_modelPreviewGBuffer   = {0};
static Framebuffer g_modelPreviewOutputFBO = {0};
static b8          g_modelPreviewReady     = false;
static i32         g_selectedModelIdx      = -1;

// Render the selected material onto a sphere using the full deferred pipeline.
// Must be called after uploadSceneLights() has run (i.e. after drawViewportWindow).
static void renderMaterialPreview(u32 matIdx)
{
    if (!resources || matIdx >= resources->materialUsed) return;

    // Lazy init
    if (!g_matPreviewReady)
    {
        g_matPreviewGBuffer   = createGBuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE);
        g_matPreviewOutputFBO = createFramebuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE, GL_RGBA8, false);
        framebufferSetName(&g_matPreviewOutputFBO, "Material preview FB");
        g_matPreviewSphere    = createSphereMesh();
        g_matPreviewReady = (g_matPreviewGBuffer.fbo != 0
                           && g_matPreviewOutputFBO.fbo != 0
                           && g_matPreviewSphere != nullptr);
        if (!g_matPreviewReady) return;
    }

    Material *mat = &resources->materialBuffer[matIdx];

    // Save GL state
    GLint prevFBO;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    GLint prevViewport[4];
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    // Override core UBO with a fixed preview camera
    Vec3 previewCamPos = {0.0f, 0.4f, 2.6f};
    Vec3 previewTarget = {0.0f, 0.0f, 0.0f};
    Vec3 up            = {0.0f, 1.0f, 0.0f};
    Mat4 previewView   = mat4LookAt(previewCamPos, previewTarget, up);
    Mat4 previewProj   = mat4Perspective(radians(45.0f), 1.0f, 0.1f, 20.0f);
    updateCoreShaderUBO(0.0f, &previewCamPos, &previewView, &previewProj);

    // --- G-Buffer pass ---
    glBindFramebuffer(GL_FRAMEBUFFER, g_matPreviewGBuffer.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    glUseProgram(shader);
    Mat4 identity = mat4Identity();
    glUniformMatrix4fv(glGetUniformLocation(shader, "model"), 1, GL_FALSE, (f32 *)&identity);
    GLint baseLoc = glGetUniformLocation(shader, "u_modelBaseIndex");
    if (baseLoc >= 0) glUniform1i(baseLoc, -1);
    MaterialUniforms mu = getMaterialUniforms(shader);
    updateMaterial(mat, &mu);
    drawMesh(g_matPreviewSphere);

    // --- Lighting pass (identical to scene deferred pass) ---
    glBindFramebuffer(GL_FRAMEBUFFER, g_matPreviewOutputFBO.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.08f, 0.08f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);

    glUseProgram(deferredLightingShader);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_matPreviewGBuffer.positionTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gPosition"), 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_matPreviewGBuffer.normalTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gNormal"), 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, g_matPreviewGBuffer.albedoSpecTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gAlbedoSpec"), 2);

    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cubeMapTexture);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "envMap"), 3);

    // Light SSBO (binding 3) was already populated by uploadSceneLights() this frame
    glBindVertexArray(screenQuadMesh->vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    glEnable(GL_DEPTH_TEST);

    // Restore framebuffer and viewport (UBO restored by rendererBeginFrame next frame)
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
}

void shutdownMaterialRegistry()
{
    if (g_matPreviewGBuffer.fbo)
    {
        glDeleteFramebuffers(1, &g_matPreviewGBuffer.fbo);
        if (g_matPreviewGBuffer.positionTex)  glDeleteTextures(1, &g_matPreviewGBuffer.positionTex);
        if (g_matPreviewGBuffer.normalTex)    glDeleteTextures(1, &g_matPreviewGBuffer.normalTex);
        if (g_matPreviewGBuffer.albedoSpecTex)glDeleteTextures(1, &g_matPreviewGBuffer.albedoSpecTex);
        if (g_matPreviewGBuffer.depthTex)     glDeleteTextures(1, &g_matPreviewGBuffer.depthTex);
        g_matPreviewGBuffer = {0};
    }
    if (g_matPreviewOutputFBO.fbo)
    {
        destroyFramebuffer(&g_matPreviewOutputFBO);
        g_matPreviewOutputFBO = {0};
    }
    if (g_matPreviewSphere)
    {
        freeMesh(g_matPreviewSphere);
        g_matPreviewSphere = nullptr;
    }
    g_matPreviewReady = false;

    if (g_modelPreviewGBuffer.fbo)
    {
        glDeleteFramebuffers(1, &g_modelPreviewGBuffer.fbo);
        if (g_modelPreviewGBuffer.positionTex)  glDeleteTextures(1, &g_modelPreviewGBuffer.positionTex);
        if (g_modelPreviewGBuffer.normalTex)    glDeleteTextures(1, &g_modelPreviewGBuffer.normalTex);
        if (g_modelPreviewGBuffer.albedoSpecTex)glDeleteTextures(1, &g_modelPreviewGBuffer.albedoSpecTex);
        if (g_modelPreviewGBuffer.depthTex)     glDeleteTextures(1, &g_modelPreviewGBuffer.depthTex);
        g_modelPreviewGBuffer = {0};
    }
    if (g_modelPreviewOutputFBO.fbo)
    {
        destroyFramebuffer(&g_modelPreviewOutputFBO);
        g_modelPreviewOutputFBO = {0};
    }
    g_modelPreviewReady = false;
}

static void renderModelPreview(u32 modelIdx)
{
    if (!resources || modelIdx >= resources->modelUsed) return;
    if (!shader || !deferredLightingShader || !screenQuadMesh) return;
    Model *model = &resources->modelBuffer[modelIdx];
    if (model->meshCount == 0) return;

    if (!g_modelPreviewReady)
    {
        g_modelPreviewGBuffer   = createGBuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE);
        g_modelPreviewOutputFBO = createFramebuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE, GL_RGBA8, false);
        g_modelPreviewReady = (g_modelPreviewGBuffer.fbo != 0 && g_modelPreviewOutputFBO.fbo != 0);
        if (!g_modelPreviewReady) return;
    }

    GLint prevFBO; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    GLint prevViewport[4]; glGetIntegerv(GL_VIEWPORT, prevViewport);

    f32 r    = (model->boundingRadius > 0.0f) ? model->boundingRadius : 1.0f;
    Vec3 camPos = {r * 1.2f, r * 0.6f, r * 2.0f};
    Vec3 target = {0.0f, 0.0f, 0.0f};
    Vec3 up     = {0.0f, 1.0f, 0.0f};
    Mat4 view   = mat4LookAt(camPos, target, up);
    Mat4 proj   = mat4Perspective(radians(45.0f), 1.0f, r * 0.01f, r * 20.0f);
    updateCoreShaderUBO(0.0f, &camPos, &view, &proj);

    // G-Buffer pass
    glBindFramebuffer(GL_FRAMEBUFFER, g_modelPreviewGBuffer.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    glUseProgram(shader);
    Mat4 modelMat = mat4Identity();
    glUniformMatrix4fv(glGetUniformLocation(shader, "model"), 1, GL_FALSE, (f32 *)&modelMat);
    GLint baseLoc = glGetUniformLocation(shader, "u_modelBaseIndex");
    if (baseLoc >= 0) glUniform1i(baseLoc, -1);
    MaterialUniforms mu = getMaterialUniforms(shader);

    // Fallback material used when a mesh has no material assignment, so we always
    // call updateMaterial — preventing stale scene G-buffer textures from bleeding in.
    Material fallbackMat = {0};
    fallbackMat.colour   = {0.8f, 0.8f, 0.8f};
    fallbackMat.roughness = 0.5f;

    for (u32 m = 0; m < model->meshCount; m++)
    {
        u32 meshIdx = model->meshIndices[m];
        if (meshIdx >= resources->meshUsed) continue;
        Material *matToUse = &fallbackMat;
        if (model->materialIndices && m < model->materialCount)
        {
            u32 matIdx = model->materialIndices[m];
            if (matIdx < resources->materialUsed)
                matToUse = &resources->materialBuffer[matIdx];
        }
        updateMaterial(matToUse, &mu);
        drawMesh(&resources->meshBuffer[meshIdx]);
    }

    // Lighting pass
    glBindFramebuffer(GL_FRAMEBUFFER, g_modelPreviewOutputFBO.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.08f, 0.08f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);

    glUseProgram(deferredLightingShader);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.positionTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gPosition"), 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.normalTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gNormal"), 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.albedoSpecTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gAlbedoSpec"), 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cubeMapTexture);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "envMap"), 3);

    glBindVertexArray(screenQuadMesh->vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    glEnable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
}

// Per-model thumbnail cache — rendered once, stored as individual GL textures.
#define MAX_MODEL_THUMBS 512
static u32 s_modelThumbTex[MAX_MODEL_THUMBS] = {0};

static u32 modelThumbGet(u32 modelIdx)
{
    if (!resources || modelIdx >= resources->modelUsed) return 0;
    if (modelIdx >= MAX_MODEL_THUMBS) return 0;
    if (s_modelThumbTex[modelIdx]) return s_modelThumbTex[modelIdx];

    renderModelPreview(modelIdx);
    if (!g_modelPreviewOutputFBO.fbo) return 0;

    glGenTextures(1, &s_modelThumbTex[modelIdx]);
    glBindTexture(GL_TEXTURE_2D, s_modelThumbTex[modelIdx]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, MATPREVIEW_SIZE, MATPREVIEW_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);

    GLint prevRead; glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevRead);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_modelPreviewOutputFBO.fbo);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, MATPREVIEW_SIZE, MATPREVIEW_SIZE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, prevRead);
    glBindTexture(GL_TEXTURE_2D, 0);

    return s_modelThumbTex[modelIdx];
}

void modelThumbsClear()
{
    for (u32 i = 0; i < MAX_MODEL_THUMBS; i++)
    {
        if (s_modelThumbTex[i]) { glDeleteTextures(1, &s_modelThumbTex[i]); s_modelThumbTex[i] = 0; }
    }
}

// Render a prefab model preview with orbit camera into g_modelPreviewGBuffer/OutputFBO.
// modelIdx: index in resources->modelBuffer  (u32)-1 to just clear
// scale: applied to model matrix
// yaw, pitch: orbit camera angles in radians
// colliderShape: 0=none, 1=sphere, 2=box  (explicit, not inferred from field values)
static void renderPrefabPreview(u32 modelIdx, Vec3 scale, f32 yaw, f32 pitch, f32 zoom,
                                 StructLayout *layout, void *fieldData, i32 colliderShape)
{
    if (!shader || !deferredLightingShader || !screenQuadMesh) return;

    if (!g_modelPreviewReady)
    {
        g_modelPreviewGBuffer   = createGBuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE);
        g_modelPreviewOutputFBO = createFramebuffer(MATPREVIEW_SIZE, MATPREVIEW_SIZE, GL_RGBA8, false);
        g_modelPreviewReady = (g_modelPreviewGBuffer.fbo != 0 && g_modelPreviewOutputFBO.fbo != 0);
        if (!g_modelPreviewReady) return;
    }

    GLint prevFBO; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    GLint prevViewport[4]; glGetIntegerv(GL_VIEWPORT, prevViewport);

    // Orbit camera
    f32 dist = 2.0f;
    if (resources && modelIdx < resources->modelUsed)
    {
        f32 r = resources->modelBuffer[modelIdx].boundingRadius;
        if (r > 0.0f) dist = r * 2.5f;
    }
    dist *= zoom;  // Apply zoom multiplier
    pitch = clamp(pitch, -1.4f, 1.4f);
    Vec3 camPos = {
        dist * cosf(pitch) * sinf(yaw),
        dist * sinf(pitch),
        dist * cosf(pitch) * cosf(yaw)
    };
    Vec3 target = {0.0f, 0.0f, 0.0f};
    Vec3 up     = {0.0f, 1.0f, 0.0f};
    Mat4 view   = mat4LookAt(camPos, target, up);
    Mat4 proj   = mat4Perspective(radians(45.0f), 1.0f, dist * 0.01f, dist * 20.0f);
    updateCoreShaderUBO(0.0f, &camPos, &view, &proj);

    // G-Buffer pass
    glBindFramebuffer(GL_FRAMEBUFFER, g_modelPreviewGBuffer.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    if (resources && modelIdx < resources->modelUsed)
    {
        Model *model = &resources->modelBuffer[modelIdx];
        glUseProgram(shader);

        // Build scale matrix
        Mat4 modelMat = mat4ScaleVec(scale);
        glUniformMatrix4fv(glGetUniformLocation(shader, "model"), 1, GL_FALSE, (f32 *)&modelMat);
        GLint baseLoc = glGetUniformLocation(shader, "u_modelBaseIndex");
        if (baseLoc >= 0) glUniform1i(baseLoc, -1);
        MaterialUniforms mu = getMaterialUniforms(shader);

        Material fallbackMat = {0};
        fallbackMat.colour   = {0.8f, 0.8f, 0.8f};
        fallbackMat.roughness = 0.5f;
        for (u32 m = 0; m < model->meshCount; m++)
        {
            u32 meshIdx = model->meshIndices[m];
            if (meshIdx >= resources->meshUsed) continue;
            Material *matToUse = &fallbackMat;
            if (model->materialIndices && m < model->materialCount)
            {
                u32 matIdx = model->materialIndices[m];
                if (matIdx < resources->materialUsed)
                    matToUse = &resources->materialBuffer[matIdx];
            }
            updateMaterial(matToUse, &mu);
            drawMesh(&resources->meshBuffer[meshIdx]);
        }
    }

    // Lighting pass
    glBindFramebuffer(GL_FRAMEBUFFER, g_modelPreviewOutputFBO.fbo);
    glViewport(0, 0, (GLsizei)MATPREVIEW_SIZE, (GLsizei)MATPREVIEW_SIZE);
    glClearColor(0.08f, 0.08f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(deferredLightingShader);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.positionTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gPosition"), 0);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.normalTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gNormal"), 1);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, g_modelPreviewGBuffer.albedoSpecTex);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "gAlbedoSpec"), 2);
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_CUBE_MAP, cubeMapTexture);
    glUniform1i(glGetUniformLocation(deferredLightingShader, "envMap"), 3);
    glBindVertexArray(screenQuadMesh->vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    // Draw collider gizmos overlay — driven by explicit colliderShape, not field values
    if (colliderShape > 0 && layout && fieldData)
    {
        u8 (*fields)[PREFAB_UI_FIELD_DATA] = (u8 (*)[PREFAB_UI_FIELD_DATA])fieldData;

        Mat4 gView = mat4LookAt(
            {dist * cosf(pitch) * sinf(yaw), dist * sinf(pitch), dist * cosf(pitch) * cosf(yaw)},
            {0.0f, 0.0f, 0.0f},
            {0.0f, 1.0f, 0.0f}
        );
        Mat4 gProj     = mat4Perspective(radians(45.0f), 1.0f, dist * 0.01f, dist * 20.0f);
        Mat4 viewProj  = mat4Mul(gProj, gView);

        // Model always at origin in preview; find field indices for sizes and offset
        i32 radiusF = -1, halfXF = -1, halfYF = -1, halfZF = -1;
        i32 offXF = -1, offYF = -1, offZF = -1;
        for (u32 f = 0; f < layout->count; f++)
        {
            const c8 *n = layout->fields[f].name;
            if (!n) continue;
            if      (strcmp(n, "SphereRadius")    == 0) radiusF = (i32)f;
            else if (strcmp(n, "ColliderHalfX")   == 0) halfXF  = (i32)f;
            else if (strcmp(n, "ColliderHalfY")   == 0) halfYF  = (i32)f;
            else if (strcmp(n, "ColliderHalfZ")   == 0) halfZF  = (i32)f;
            else if (strcmp(n, "ColliderOffsetX") == 0) offXF   = (i32)f;
            else if (strcmp(n, "ColliderOffsetY") == 0) offYF   = (i32)f;
            else if (strcmp(n, "ColliderOffsetZ") == 0) offZF   = (i32)f;
        }

        Vec3 origin = {
            (offXF >= 0) ? *(f32*)fields[offXF] : 0.0f,
            (offYF >= 0) ? *(f32*)fields[offYF] : 0.0f,
            (offZF >= 0) ? *(f32*)fields[offZF] : 0.0f,
        };
        glDisable(GL_DEPTH_TEST);  // output FBO has no depth attachment
        gizmoBeginFrame();
        if (colliderShape == 1) // Sphere
        {
            f32 r = (radiusF >= 0) ? *(f32*)fields[radiusF] : 0.0f;
            if (r <= 0.0f) r = 0.5f;
            gizmoDrawSphere(origin, r, makeGizmoColor(0.0f, 1.0f, 0.0f, 1.0f));
        }
        else if (colliderShape == 2) // Box
        {
            f32 hx = (halfXF >= 0) ? *(f32*)fields[halfXF] : 0.0f;
            f32 hy = (halfYF >= 0) ? *(f32*)fields[halfYF] : 0.0f;
            f32 hz = (halfZF >= 0) ? *(f32*)fields[halfZF] : 0.0f;
            if (hx <= 0.0f) hx = 0.5f;
            if (hy <= 0.0f) hy = 0.5f;
            if (hz <= 0.0f) hz = 0.5f;
            gizmoDrawBox(origin, {hx, hy, hz}, makeGizmoColor(0.0f, 1.0f, 0.0f, 1.0f));
        }
        gizmoEndFrame(viewProj);
        glEnable(GL_DEPTH_TEST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
}

// ---- Shader hot-reload ----

struct TrackedProjectShader {
    c8  name[128];
    c8  vertPath[512];
    c8  fragPath[512];
    u64 vertMtime;
    u64 fragMtime;
    b8  valid;
};
struct EditorTrackedShader {
    const c8 *vertPath;
    const c8 *fragPath;
    u32      *handlePtr;
    u64       vertMtime;
    u64       fragMtime;
};

static TrackedProjectShader g_trackedProjectShaders[128] = {};
static u32                  g_trackedProjectShaderCount  = 0;
static u64                  g_lastResCheckMs             = 0;
static EditorTrackedShader  g_editorShaders[] = {
    { "../res/shader.vert",            "../res/shader.frag",            &shader,                0, 0 },
    { "../res/arrow.vert",             "../res/arrow.frag",             &arrowShader,           0, 0 },
    { "../res/Skybox.vert",            "../res/Skybox.frag",            &skyboxShader,          0, 0 },
    { "../res/FBOShader.vert",         "../res/FBOShader.frag",         &fboShader,             0, 0 },
    { "../res/deferred_lighting.vert", "../res/deferred_lighting.frag", &deferredLightingShader,0, 0 },
    { "../res/idShader.vert",          "../res/idShader.frag",          &idShader,              0, 0 },
};
static const u32 g_editorShaderCount = (u32)(sizeof(g_editorShaders) / sizeof(g_editorShaders[0]));

static u64 getFileMtime(const c8 *path)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &d)) return 0;
    ULARGE_INTEGER ul;
    ul.LowPart  = d.ftLastWriteTime.dwLowDateTime;
    ul.HighPart = d.ftLastWriteTime.dwHighDateTime;
    return (u64)ul.QuadPart;
#else
    struct stat st;
    return (stat(path, &st) == 0) ? (u64)st.st_mtime : 0;
#endif
}

// Populate project shader tracking table from scratch.
// Also snapshots current mtimes for editor shaders as the change-detection baseline.
// Call once after project resources are loaded (main.cpp) and after manual reload.
void buildShaderSourceTable(const c8 *resDir)
{
    // Baseline editor shader mtimes so we only recompile when files actually change
    for (u32 i = 0; i < g_editorShaderCount; i++) {
        g_editorShaders[i].vertMtime = getFileMtime(g_editorShaders[i].vertPath);
        g_editorShaders[i].fragMtime = getFileMtime(g_editorShaders[i].fragPath);
    }
    g_trackedProjectShaderCount = 0;
    if (!resources || !resDir || resDir[0] == '\0') return;
    HashMap *map = &resources->shaderIDs;
    for (u32 i = 0; i < map->capacity && g_trackedProjectShaderCount < 128; i++) {
        if (!map->pairs[i].occupied) continue;
        const c8 *name = (const c8 *)map->pairs[i].key;
        c8 vertPath[512], fragPath[512];
        snprintf(vertPath, sizeof(vertPath), "%s%s.vert", resDir, name);
        snprintf(fragPath, sizeof(fragPath), "%s%s.frag", resDir, name);
        if (!fileExists(vertPath) || !fileExists(fragPath)) continue;
        TrackedProjectShader &t = g_trackedProjectShaders[g_trackedProjectShaderCount++];
        strncpy(t.name,     name,     sizeof(t.name)     - 1); t.name[sizeof(t.name)-1]         = '\0';
        strncpy(t.vertPath, vertPath, sizeof(t.vertPath) - 1); t.vertPath[sizeof(t.vertPath)-1] = '\0';
        strncpy(t.fragPath, fragPath, sizeof(t.fragPath) - 1); t.fragPath[sizeof(t.fragPath)-1] = '\0';
        t.vertMtime = getFileMtime(vertPath);
        t.fragMtime = getFileMtime(fragPath);
        t.valid = true;
    }
}

// Merge new project shaders into the tracking table without resetting existing entries.
static void mergeShaderSourceTable(const c8 *resDir)
{
    if (!resources || !resDir || resDir[0] == '\0') return;
    HashMap *map = &resources->shaderIDs;
    for (u32 i = 0; i < map->capacity && g_trackedProjectShaderCount < 128; i++) {
        if (!map->pairs[i].occupied) continue;
        const c8 *name = (const c8 *)map->pairs[i].key;
        b8 found = false;
        for (u32 j = 0; j < g_trackedProjectShaderCount; j++)
            if (strcmp(g_trackedProjectShaders[j].name, name) == 0) { found = true; break; }
        if (found) continue;
        c8 vertPath[512], fragPath[512];
        snprintf(vertPath, sizeof(vertPath), "%s%s.vert", resDir, name);
        snprintf(fragPath, sizeof(fragPath), "%s%s.frag", resDir, name);
        if (!fileExists(vertPath) || !fileExists(fragPath)) continue;
        TrackedProjectShader &t = g_trackedProjectShaders[g_trackedProjectShaderCount++];
        strncpy(t.name,     name,     sizeof(t.name)     - 1); t.name[sizeof(t.name)-1]         = '\0';
        strncpy(t.vertPath, vertPath, sizeof(t.vertPath) - 1); t.vertPath[sizeof(t.vertPath)-1] = '\0';
        strncpy(t.fragPath, fragPath, sizeof(t.fragPath) - 1); t.fragPath[sizeof(t.fragPath)-1] = '\0';
        t.vertMtime = getFileMtime(vertPath);
        t.fragMtime = getFileMtime(fragPath);
        t.valid = true;
    }
}

// Recompile all tracked shaders whose source mtimes have changed.
static void recompileChangedShaders()
{
    // Editor shaders
    for (u32 i = 0; i < g_editorShaderCount; i++) {
        EditorTrackedShader &e = g_editorShaders[i];
        u64 newVert = getFileMtime(e.vertPath);
        u64 newFrag = getFileMtime(e.fragPath);
        if (newVert == e.vertMtime && newFrag == e.fragMtime) continue;
        u32 oldProg = *e.handlePtr;
        u32 newProg = createGraphicsProgram(e.vertPath, e.fragPath);
        if (newProg == 0) { ERROR("Hot-reload: failed to recompile %s", e.vertPath); continue; }
        if (shaderHandles && oldProg != 0)
            for (u32 j = 0; j < entityCount; j++)
                if (shaderHandles[j] == oldProg) shaderHandles[j] = newProg;
        freeShader(oldProg);
        *e.handlePtr = newProg;
        e.vertMtime  = newVert;
        e.fragMtime  = newFrag;
        INFO("Shader recompiled: %s", e.vertPath);
        if (e.handlePtr == &shader) {
            materialUniforms = getMaterialUniforms(shader);
        } else if (e.handlePtr == &arrowShader) {
            colourLocation = glGetUniformLocation(arrowShader, "colour");
        } else if (e.handlePtr == &skyboxShader) {
            skyboxViewLoc = glGetUniformLocation(skyboxShader, "view");
            skyboxProjLoc = glGetUniformLocation(skyboxShader, "projection");
        } else if (e.handlePtr == &idShader) {
            idLocation = glGetUniformLocation(idShader, "entityID");
        }
    }
    // Project shaders
    for (u32 i = 0; i < g_trackedProjectShaderCount; i++) {
        TrackedProjectShader &t = g_trackedProjectShaders[i];
        if (!t.valid) continue;
        u64 newVert = getFileMtime(t.vertPath);
        u64 newFrag = getFileMtime(t.fragPath);
        if (newVert == t.vertMtime && newFrag == t.fragMtime) continue;
        u32 idx = 0;
        if (!findInMap(&resources->shaderIDs, t.name, &idx)) continue;
        u32 oldProg = resources->shaderHandles[idx];
        u32 newProg = createGraphicsProgram(t.vertPath, t.fragPath);
        if (newProg == 0) { ERROR("Hot-reload: failed to recompile project shader %s", t.name); continue; }
        if (shaderHandles && oldProg != 0)
            for (u32 j = 0; j < entityCount; j++)
                if (shaderHandles[j] == oldProg) shaderHandles[j] = newProg;
        freeShader(oldProg);
        resources->shaderHandles[idx] = newProg;
        t.vertMtime = newVert;
        t.fragMtime = newFrag;
        INFO("Project shader recompiled: %s", t.name);
    }
}

// Manual full reload: pick up new assets, merge new shader tracking entries,
// then force-recompile all tracked shaders regardless of mtime.
void reloadProjectResources()
{
    if (!hubProjectDir[0] || !resources) return;
    c8 projRes[MAX_PATH_LENGTH];
    snprintf(projRes, sizeof(projRes), "%s/res/", hubProjectDir);
    readResources(resources, projRes);
    applyMaterialPresets(resources, hubProjectDir);
    mergeShaderSourceTable(projRes);
    // Force all tracked shaders to recompile by zeroing mtimes
    for (u32 i = 0; i < g_editorShaderCount; i++)
        g_editorShaders[i].vertMtime = g_editorShaders[i].fragMtime = 0;
    for (u32 i = 0; i < g_trackedProjectShaderCount; i++)
        g_trackedProjectShaders[i].vertMtime = g_trackedProjectShaders[i].fragMtime = 0;
    recompileChangedShaders();
    INFO("Project resources reloaded");
}

// Poll for file changes every 2 seconds; recompile changed shaders automatically.
static void checkForResourceChanges()
{
    if (!hubProjectDir[0] || !resources) return;
    u64 now = (u64)SDL_GetTicks();
    if (now - g_lastResCheckMs < 2000) return;
    g_lastResCheckMs = now;

    c8 projRes[MAX_PATH_LENGTH];
    snprintf(projRes, sizeof(projRes), "%s/res/", hubProjectDir);
    readResources(resources, projRes);
    mergeShaderSourceTable(projRes);
    recompileChangedShaders();
}

// ---- helpers ----

// Case-insensitive string comparison for matching ECS fields to scene fields.
static int fieldNameCmp(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

// Look up a known type size by name (mirrors the Archetype Designer table, which now
// lives in archetype_header.cpp so the chunk struct parser shares it).
static u32 knownTypeSize(const char *typeName)
{
    return headerTypeSize(typeName);
}

// Populate per-system Archetype instances from the scene archetype.

static i32 findSceneCameraEntity()
{
    if (!sceneCameraFlags)
        return -1;

    for (u32 i = 0; i < entityCount; i++)
    {
        if (isActive && isActive[i] && sceneCameraFlags[i])
            return (i32)i;
    }
    return -1;
}

static void setSceneCameraEntity(u32 entityID)
{
    if (!sceneCameraFlags)
        return;

    for (u32 i = 0; i < entityCount; i++)
        sceneCameraFlags[i] = (i == entityID);
}

void applySceneCameraEntityToSceneCam()
{
    i32 camEntity = findSceneCameraEntity();
    if (camEntity < 0)
        return;

    sceneCam.pos = positions[camEntity];
    sceneCam.orientation = rotations[camEntity];
}

static b8 projectSkyboxExists(c8 *outFolder, u32 folderSize)
{
    if (!hubProjectDir[0])
        return false;

    c8 folder[512];
    snprintf(folder, sizeof(folder), "%s/res/Textures/Skybox", hubProjectDir);

    for (u32 i = 0; i < 6; i++)
    {
        c8 facePath[512];
        snprintf(facePath, sizeof(facePath), "%s/%s", folder, g_skyboxFaceSuffixes[i]);
        if (!fileExists(facePath))
            return false;
    }

    if (outFolder && folderSize > 0)
    {
        strncpy(outFolder, folder, folderSize - 1);
        outFolder[folderSize - 1] = '\0';
    }
    return true;
}

static void saveSkyboxFacesToProject(const c8 *facePaths[6])
{
    if (!hubProjectDir[0])
    {
        WARN("No project open - cannot persist skybox");
        return;
    }

    c8 folder[512];
    snprintf(folder, sizeof(folder), "%s/res/Textures/Skybox", hubProjectDir);
    createDir(folder);

    u32 copied = 0;
    for (u32 i = 0; i < 6; i++)
    {
        if (!facePaths[i] || facePaths[i][0] == '\0')
            continue;

        c8 dst[512];
        snprintf(dst, sizeof(dst), "%s/%s", folder, g_skyboxFaceSuffixes[i]);
        if (platformFileCopy(facePaths[i], dst))
            copied++;
        else
            WARN("Failed to copy skybox face %u to %s", i, dst);
    }

    if (copied == 6)
    {
        reloadSkyboxFromFolder(folder);
        INFO("Skybox saved to project resources");
    }
    else
    {
        WARN("Skybox saved partially (%u/6 faces)", copied);
    }
}

void loadPreferredSkybox()
{
    c8 folder[512];
    if (projectSkyboxExists(folder, sizeof(folder)))
    {
        reloadSkyboxFromFolder(folder);
        return;
    }

    const c8 *faces[6];
    for (u32 i = 0; i < 6; i++)
        faces[i] = g_skyboxFaces[i];
    reloadSkyboxFromFaces(faces);
}

static void drawSceneCameraMarker(const Transform &t)
{
    glUseProgram(arrowShader);
    updateShaderModel(arrowShader, t);
    glUniform3f(colourLocation, 1.0f, 0.85f, 0.2f);
    drawMesh(cubeMesh);
}
// The row's store ids from the scene entity, same as the standalone runtime: a transform
// (Transform field), a renderable from its model and material (Render field) and a body
// from its physics fields (Body field). An archetype without a Transform field is
// data-only and gets none. The attach calls log their own errors; the row then stays
// without that id.
static void attachStoreIdsFromScene(Archetype *arch, u32 row, u32 sceneID)
{
    if (arch->transformField < 0) return;
    if (transformIDIsInvalid(archetypeAttachTransform(arch, row, positions[sceneID], rotations[sceneID], scales[sceneID])))
        return;

    if (arch->renderField >= 0)
    {
        RenderID render = archetypeAttachRenderable(arch, row, modelIDs[sceneID]);
        if (!renderableIDIsInvalid(render) && entityMaterialIDs && entityMaterialIDs[sceneID] != (u32)-1)
            renderableSetMaterial(render, entityMaterialIDs[sceneID]);
    }

    if (arch->bodyField >= 0)
    {
        BodyDesc desc = sceneEntityBodyDesc(&sceneArchetype, sceneID, nullptr);
        archetypeAttachBody(arch, row, &desc);
    }
}

// Flags a registry entry hands to the runtime Archetype. ARCH_PHYSICS_BODY is a file
// flag (the Body field is the truth), and old headers may carry bit 4, which was the
// file-only uniform-scale flag but means ARCH_NO_SPLIT at runtime.
static u8 runtimeArchetypeFlags(u8 fileFlags)
{
    u8 keep = (u8)((1u << ARCH_SINGLE) | (1u << ARCH_PERSISTENT) | (1u << ARCH_BUFFERED));
    return fileFlags & keep;
}

static const c8 *archetypeFieldType(u32 archID, const c8 *fieldName);   // defined with the value widget

// Call after ECS system discovery in doBuildAndRun().
static void populateEcsArchetypes()
{
    // Clean up any leftovers
    for (u32 a = 0; a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (g_ecsArchetypes[a].arena) destroyArchetype(&g_ecsArchetypes[a]);
        memset(&g_ecsArchetypes[a], 0, sizeof(Archetype));
        free(g_ecsSceneMap[a]);
        g_ecsSceneMap[a] = nullptr;
        g_ecsArchEntityCount[a] = 0;
        memset(g_ecsFieldMap[a], -1, sizeof(g_ecsFieldMap[a]));
    }

    void **scnFields = getArchetypeFields(&sceneArchetype, 0);
    if (!scnFields) return;

    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (!g_ecsSystemLoaded[a]) continue;

        // Look up the StructLayout compiled into the game DLL.
        c8 symName[256];
        snprintf(symName, sizeof(symName), "%s_layout", g_archRegistry.entries[a].name);
        StructLayout *dllLayout = (StructLayout *)dllSymbol(&g_gameDLL.dll, symName);
        if (!dllLayout)
        {
            WARN("Could not find '%s' in DLL — skipping ECS archetype", symName);
            continue;
        }

        // Count scene entities assigned to this archetype
        u32 matchCount = 0;
        for (u32 id = 0; id < entityCount; id++)
            if (archetypeIDs && archetypeIDs[id] == a) matchCount++;

        // Always create the archetype even if no scene entities are assigned
        // (e.g. Bullet — entities are spawned at runtime via createEntityInArchetype).
        // Use a minimum capacity of 256 for dynamic archetypes so spawning works.
        u32 archCapacity = matchCount > 0 ? matchCount : 256;
        // A buffered pool needs storage for its whole Pool Size, not just for
        // the entities already placed in the scene, or spawns run out of room.
        const u32 registryPoolSize = g_archRegistry.entries[a].poolCapacity;
        if (FLAG_CHECK(g_archRegistry.entries[a].flags, ARCH_BUFFERED) && registryPoolSize > archCapacity)
            archCapacity = registryPoolSize;

        // Create per-system archetype using the DLL layout
        Archetype *sysArch = &g_ecsArchetypes[a];
        sysArch->flags         = runtimeArchetypeFlags(g_archRegistry.entries[a].flags);
        sysArch->poolCapacity  = g_archRegistry.entries[a].poolCapacity;
        if (!createArchetype(dllLayout, archCapacity, sysArch))
        {
            ERROR("Failed to create per-system archetype for '%s'", g_archRegistry.entries[a].name);
            continue;
        }

        // The archetype exists and is empty: the same moment runtimeAddSystem calls init.
        // The system keeps this pointer (and may register callbacks on it); the slot's address
        // is fixed for the whole play session. Rows are copied in below, after init.
        if (g_ecsSystems[a].init) g_ecsSystems[a].init(sysArch);

        g_ecsSceneMap[a] = matchCount > 0 ? (u32 *)calloc(matchCount, sizeof(u32)) : nullptr;

        // Build field mapping: for each system field, find a scene field with
        // the same name (case-insensitive) AND the same byte size. Store id fields
        // never match: the scene has no "Transform", "Render" or "Body" field.
        u32 mappedCount = 0;
        for (u32 f = 0; f < dllLayout->count && f < PREFAB_UI_MAX_FIELDS; f++)
        {
            g_ecsFieldMap[a][f] = -1;
            for (u32 sf = 0; sf < sceneArchetype.layout->count; sf++)
            {
                if (fieldNameCmp(dllLayout->fields[f].name, sceneArchetype.layout->fields[sf].name) != 0)
                    continue;
                if (dllLayout->fields[f].size == sceneArchetype.layout->fields[sf].size)
                {
                    g_ecsFieldMap[a][f] = (i32)sf;
                    mappedCount++;
                }
                break;
            }
        }

        // Each DLL field's type from the header, so a value saved as another type is not
        // written into it. Past PREFAB_UI_MAX_FIELDS no types: values are then checked by size only.
        const c8 *fieldTypeList[PREFAB_UI_MAX_FIELDS];
        const c8 *const *fieldTypes = nullptr;
        if (dllLayout->count <= PREFAB_UI_MAX_FIELDS)
        {
            for (u32 f = 0; f < dllLayout->count; f++)
                fieldTypeList[f] = archetypeFieldType(a, dllLayout->fields[f].name);
            fieldTypes = fieldTypeList;
        }

        // Populate the per-system archetype with matching scene entities
        const b8 isBufferedArch = FLAG_CHECK(sysArch->flags, ARCH_BUFFERED);
        void **sysFields = getArchetypeFields(sysArch, 0);
        u32 idx = 0;
        u32 ignoredColliders = 0;   // scene colliders on entities of an archetype with no Body field
        for (u32 id = 0; id < entityCount; id++)
        {
            if (!archetypeIDs || archetypeIDs[id] != a) continue;

            // Buffered (pooled) archetypes must get their slot from the pool.
            // Writing the row directly leaves Alive false, so the entity never
            // updates or draws, and leaves the slot on the free list, so a later
            // spawn overwrites it. A fresh pool hands out 0, 1, 2, ... which is
            // the same order as idx.
            if (isBufferedArch)
            {
                u32 poolIdx = archetypePoolSpawn(sysArch);
                if (poolIdx != idx)
                {
                    ERROR("ECS archetype '%s': pool gave slot %u for scene entity %u (expected %u). "
                          "Pool Size is probably smaller than the %u scene entities assigned to it.",
                          g_archRegistry.entries[a].name, poolIdx, id, idx, matchCount);
                    break;
                }
            }

            if (g_ecsSceneMap[a]) g_ecsSceneMap[a][idx] = id;

            // Record the ECS slot index back into the scene entity so game code
            // can look up its own position in the ECS SoA arrays.
            if (ecsSlotIDs) ecsSlotIDs[id] = idx;

            // Copy matching fields from scene → per-system
            for (u32 f = 0; f < dllLayout->count && f < PREFAB_UI_MAX_FIELDS; f++)
            {
                i32 sf = g_ecsFieldMap[a][f];
                if (sf < 0) continue;
                u32 sz = dllLayout->fields[f].size;
                memcpy((u8 *)sysFields[f] + sz * idx,
                       (u8 *)scnFields[sf] + sz * id, sz);
            }
            // The entity's own data values, by field name, after the name-matched copy above:
            // they are the more specific ones. Same function as the standalone runtime.
            if (entityFieldValues)
            {
                c8 label[64];
                snprintf(label, sizeof(label), "%.63s", &names[id * MAX_NAME_SIZE]);
                fieldValuesApplyToRow(entityFieldValues + (u64)SCENE_FIELD_VALUES_SIZE * id, dllLayout,
                                      sysFields, fieldTypes, idx, label);
            }
            // The pool already counted this row for buffered archetypes. A normal archetype keeps
            // two counts, and removeEntityFromArchetype subtracts from the cached one: leaving it
            // at 0 would make the first despawn wrap it around to 4 billion.
            if (!isBufferedArch)
            {
                sysArch->arena[0].count++;
                sysArch->cachedEntityCount++;
            }
            // After the count, so the attach calls see a spawned row.
            attachStoreIdsFromScene(sysArch, idx, id);
            if (sysArch->bodyField < 0)
            {
                b8 hasCollider = false;
                sceneEntityBodyDesc(&sceneArchetype, id, &hasCollider);
                if (hasCollider) ignoredColliders++;
            }
            idx++;
        }
        g_ecsArchEntityCount[a] = idx;   // idx, not matchCount: the loop can stop early

        // Set activeChunkCount so save/iteration sees the entities
        if (matchCount > 0 && sysArch->activeChunkCount == 0)
            sysArch->activeChunkCount = 1;

        if (ignoredColliders > 0)
            WARN("ECS archetype '%s': %u of its scene entities have a collider, but it has no Body "
                 "field, so they do not collide. Tick isPhysicsBody and regenerate it to simulate them.",
                 g_archRegistry.entries[a].name, ignoredColliders);

        INFO("ECS archetype '%s': %u entities (%u capacity), %u/%u fields mapped to scene",
             g_archRegistry.entries[a].name, matchCount, archCapacity, mappedCount, dllLayout->count);
    }
}

// Destroy all per-system archetypes. Call from doStopGame().
static void cleanupEcsArchetypes()
{
    for (u32 a = 0; a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (g_ecsArchetypes[a].arena) destroyArchetype(&g_ecsArchetypes[a]);
        memset(&g_ecsArchetypes[a], 0, sizeof(Archetype));
        free(g_ecsSceneMap[a]);
        g_ecsSceneMap[a] = nullptr;
        g_ecsArchEntityCount[a] = 0;
    }
}

// A g_ecsSceneMap entry with no scene entity behind it: the entity was despawned during play
// (entityDespawn), so its row is gone or now belongs to something spawned at runtime.
static const u32 ECS_NO_SCENE_ENTITY = (u32)-1;

// Told by entityApplyDespawns about every removal, so the scene-to-row table follows the
// archetype instead of pointing at rows that are gone or have moved:
//   - the removed row's scene entity loses its row (ecsSlotIDs -1) and is never synced again,
//     so it stays hidden for the rest of the session (Stop restores it from the snapshot);
//   - a swap-remove moved the last row into the hole, so that row's scene entity follows it.
// The table keeps its length, and every entry is either still right or ECS_NO_SCENE_ENTITY,
// so nothing indexes a row that no longer matches the archetype.
static void onEcsEntityDespawned(Archetype *arch, u32 removedRow, u32 movedFromRow)
{
    for (u32 a = 0; a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (arch != &g_ecsArchetypes[a]) continue;

        u32 *map    = g_ecsSceneMap[a];
        u32  mapLen = g_ecsArchEntityCount[a];
        if (!map) return;   // no scene entity of this archetype: only runtime spawns

        if (removedRow < mapLen)
        {
            u32 removedScene = map[removedRow];
            if (removedScene != ECS_NO_SCENE_ENTITY && ecsSlotIDs) ecsSlotIDs[removedScene] = (u32)-1;
            map[removedRow] = ECS_NO_SCENE_ENTITY;
        }
        if (movedFromRow == ARCHETYPE_NO_ROW || movedFromRow >= mapLen) return;

        // movedFromRow > removedRow, so removedRow is inside the table too.
        u32 movedScene = map[movedFromRow];
        map[movedFromRow] = ECS_NO_SCENE_ENTITY;
        map[removedRow]   = movedScene;
        if (movedScene != ECS_NO_SCENE_ENTITY && ecsSlotIDs) ecsSlotIDs[movedScene] = removedRow;
        return;
    }
}

// Static bodies for scene entities with a collider that no running ECS archetype
// claims (a plain floor, walls). Same rule as the standalone runtime, but built from
// the editor's live scene. Freed with sceneBodiesDestroy at play stop.
static void createSceneColliderBodies()
{
    if (entityCount == 0) return;
    b8 *claimed = (b8 *)calloc(entityCount, sizeof(b8));
    if (!claimed)
    {
        ERROR("createSceneColliderBodies: out of memory; the scene has no colliders this run");
        return;
    }
    for (u32 id = 0; id < entityCount; id++)
    {
        u32 aid = archetypeIDs ? archetypeIDs[id] : (u32)-1;
        claimed[id] = aid < MAX_ARCHETYPE_SYSTEMS && g_ecsSystemLoaded[aid] && g_ecsArchetypes[aid].arena;
    }
    // sceneBodiesCreate reads arena[0].count; the editor keeps the real count in entityCount.
    sceneArchetype.arena[0].count = entityCount;
    sceneBodiesCreate(&sceneArchetype, claimed);
    free(claimed);
}

// Sync per-system archetype data back to the scene archetype so the editor
// renderer draws entities at their ECS-updated positions / rotations.
static void syncEcsToScene()
{
    void **scnFields = getArchetypeFields(&sceneArchetype, 0);
    if (!scnFields) return;

    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (!g_ecsSystemLoaded[a] || g_ecsArchEntityCount[a] == 0) continue;

        void **sysFields = getArchetypeFields(&g_ecsArchetypes[a], 0);
        if (!sysFields) continue;

        StructLayout *sysLayout = g_ecsArchetypes[a].layout;

        // Store-based: position / rotation / scale live in the transform store.
        // Rows without a valid transform (failed attach) are left alone.
        const i32 transformField = g_ecsArchetypes[a].transformField;
        if (transformField >= 0)
        {
            TransformID *ids = (TransformID *)sysFields[transformField];
            for (u32 idx = 0; idx < g_ecsArchEntityCount[a]; idx++)
            {
                u32 sceneID = g_ecsSceneMap[a][idx];
                if (sceneID == ECS_NO_SCENE_ENTITY) continue;   // despawned: stays where it was
                if (!transformIsValid(ids[idx])) continue;
                Transform t = transformGet(ids[idx]);
                positions[sceneID] = t.pos;
                rotations[sceneID] = t.rot;
                scales[sceneID]    = t.scale;
            }
        }

        for (u32 idx = 0; idx < g_ecsArchEntityCount[a]; idx++)
        {
            u32 sceneID = g_ecsSceneMap[a][idx];
            if (sceneID == ECS_NO_SCENE_ENTITY) continue;
            for (u32 f = 0; f < sysLayout->count && f < PREFAB_UI_MAX_FIELDS; f++)
            {
                i32 sf = g_ecsFieldMap[a][f];
                if (sf < 0) continue;
                u32 sz = sysLayout->fields[f].size;
                memcpy((u8 *)scnFields[sf] + sz * sceneID,
                       (u8 *)sysFields[f]  + sz * idx, sz);
            }
        }
    }
}

static void drawTextureSelector(const c8 *label, u32 *textureHandle, const c8 *comboID)
{
    if (!textureHandle || !resources) return;

    // Resolve current texture name for display
    const c8 *currentName = "None";
    for (u32 i = 0; i < resources->textureIDs.capacity; i++)
    {
        if (!resources->textureIDs.pairs[i].occupied) continue;
        u32 idx = *(u32 *)resources->textureIDs.pairs[i].value;
        if (idx < resources->textureUsed && resources->textureHandles[idx] == *textureHandle)
        {
            currentName = (const c8 *)resources->textureIDs.pairs[i].key;
            break;
        }
    }

    ImGui::Text("%s", label);
    ImGui::Image((void *)(intptr_t)(*textureHandle), ImVec2(64, 64), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::TextDisabled("%s", currentName);

    c8 btnLabel[64];
    snprintf(btnLabel, sizeof(btnLabel), "Pick...##TxBtn_%s", label);
    c8 popupID[64];
    snprintf(popupID, sizeof(popupID), "TxPicker_%s", label);

    if (ImGui::Button(btnLabel))
        ImGui::OpenPopup(popupID);
    ImGui::EndGroup();

    if (ImGui::BeginPopup(popupID))
    {
        const f32 thumbSize = 64.0f;
        const int maxCols   = 6;
        const f32 spacing   = 4.0f;
        // Account for ImageButton frame padding so all columns are fully visible
        const f32 btnW = thumbSize + ImGui::GetStyle().FramePadding.x * 2.0f;
        const f32 childW = maxCols * btnW + (maxCols - 1) * spacing
                           + ImGui::GetStyle().ScrollbarSize + 8.0f;
        ImGui::BeginChild("##tpGrid", ImVec2(childW, 380.0f), false);
        int col = 0;
        for (u32 i = 0; i < resources->textureIDs.capacity; i++)
        {
            if (!resources->textureIDs.pairs[i].occupied) continue;
            const c8 *name = (const c8 *)resources->textureIDs.pairs[i].key;
            u32 idx        = *(u32 *)resources->textureIDs.pairs[i].value;
            if (idx >= resources->textureUsed) continue;
            u32 handle = resources->textureHandles[idx];

            ImGui::PushID((int)idx);
            if (col > 0) ImGui::SameLine(0, 4.0f);

            bool selected = (*textureHandle == handle);
            if (selected)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

            c8 imgBtnID[16];
            snprintf(imgBtnID, sizeof(imgBtnID), "##tb%u", idx);
            if (ImGui::ImageButton(imgBtnID, (void *)(intptr_t)handle, ImVec2(thumbSize, thumbSize), ImVec2(0, 1), ImVec2(1, 0)))
            {
                *textureHandle = handle;
                ImGui::CloseCurrentPopup();
            }
            if (selected)
                ImGui::PopStyleColor();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", name);

            ImGui::PopID();
            col = (col + 1) % maxCols;
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
}

static void drawModelPickerPopup(const c8 *popupID, u32 *modelID)
{
    if (!resources || !ImGui::BeginPopup(popupID)) return;

    // Selected model preview using cached thumbnail
    u32 selThumb = (*modelID != (u32)-1 && *modelID < resources->modelUsed)
                   ? modelThumbGet(*modelID) : 0;
    if (selThumb)
    {
        f32 pw = ImGui::GetContentRegionAvail().x;
        f32 off = (pw - 100.0f) * 0.5f;
        if (off > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + off);
        ImGui::Image((void *)(intptr_t)selThumb, ImVec2(100.0f, 100.0f), ImVec2(0, 1), ImVec2(1, 0));
    }
    else
        ImGui::Dummy(ImVec2(0, 4.0f));

    ImGui::Separator();

    const f32 thumbSize = 64.0f;
    const f32 spacing   = 4.0f;
    const f32 btnW      = thumbSize + ImGui::GetStyle().FramePadding.x * 2.0f;
    const int cols      = 4;
    const f32 childW    = cols * btnW + (cols - 1) * spacing + ImGui::GetStyle().ScrollbarSize + 8.0f;
    ImGui::BeginChild("##mdlPickGrid", ImVec2(childW, 300.0f), false);

    // None button
    bool noneSelected = (*modelID == (u32)-1);
    if (noneSelected) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button("None##mdlpknone", ImVec2(childW - ImGui::GetStyle().ScrollbarSize - 4.0f, 24.0f)))
    { *modelID = (u32)-1; ImGui::CloseCurrentPopup(); }
    if (noneSelected) ImGui::PopStyleColor();
    ImGui::Separator();

    int col = 0;
    for (u32 mi = 0; mi < resources->modelUsed; mi++)
    {
        ImGui::PushID((int)mi + 20000);
        if (col > 0) ImGui::SameLine(0, spacing);

        bool sel = (*modelID == mi);
        u32 thumb = modelThumbGet(mi);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

        c8 btnID[32]; snprintf(btnID, sizeof(btnID), "##mpk%u", mi);
        b8 clicked = false;
        if (thumb)
            clicked = ImGui::ImageButton(btnID, (void *)(intptr_t)thumb, ImVec2(thumbSize, thumbSize), ImVec2(0, 1), ImVec2(1, 0));
        else
            clicked = ImGui::Button(btnID, ImVec2(thumbSize + ImGui::GetStyle().FramePadding.x * 2.0f, thumbSize + ImGui::GetStyle().FramePadding.y * 2.0f));

        if (clicked) { *modelID = mi; ImGui::CloseCurrentPopup(); }
        if (sel) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\nmeshes: %u  r: %.2f",
                resources->modelBuffer[mi].name,
                resources->modelBuffer[mi].meshCount,
                resources->modelBuffer[mi].boundingRadius);

        ImGui::PopID();
        col = (col + 1) % cols;
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

static void resizeViewportFramebuffers(u32 width, u32 height)
{
    if (width <= 0 || height <= 0)
        return; // Ignore invalid sizes
    if (width == viewportWidth && height == viewportHeight) // No resize needed
        return;

    viewportWidth = width;
    viewportHeight = height;

    // Resize all FBOs, except the Game panel's: those follow the Game panel's size
    // (resizeGameTargets).
    for (u32 i = 0; i < MAX_FBOS; i++)
    {
        if (i == GAME_FBO_INDEX || i == GAME_DISPLAY_FBO_INDEX) continue;
        if (viewportFBs[i].fbo == 0)
        {
            viewportFBs[i] = createFramebuffer(viewportWidth, viewportHeight, GL_RGBA8, true);
            c8 name[32];
            if (i == ID_FBO_INDEX) snprintf(name, sizeof(name), "Picking ID FB");
            else                   snprintf(name, sizeof(name), "Viewport FB %u", i);
            framebufferSetName(&viewportFBs[i], name);
        }
        else
        {
            resizeFramebuffer(&viewportFBs[i], viewportWidth, viewportHeight);
        }
    }
    
    // Resize GBuffer to match the viewport so the depth blit dimensions match
    if (renderer && renderer->useDeferredRendering)
    {
        rendererEnableDeferred(renderer, viewportWidth, viewportHeight);
    }

    // Resize final display FBO
    if (finalDisplayFB.fbo == 0)
    {
        finalDisplayFB = createFramebuffer(viewportWidth, viewportHeight, GL_RGBA8, false);
        framebufferSetName(&finalDisplayFB, "Final display FB");
    }
    else
    {
        resizeFramebuffer(&finalDisplayFB, viewportWidth, viewportHeight);
    }
}

static void uploadSceneLights()
{
    if (!isLight || !positions) return;

    GPULight lights[MAX_LIGHTS];
    u32 count = 0;
    u32 total = sceneArchetype.arena[0].count;

    for (u32 i = 0; i < total && count < MAX_LIGHTS; i++)
    {
        if (!isLight[i]) continue;

        GPULight *l = &lights[count];
        l->posX = positions[i].x;
        l->posY = positions[i].y;
        l->posZ = positions[i].z;
        l->range     = lightRanges      ? lightRanges[i]      : 10.0f;
        l->colorR    = lightColorRs     ? lightColorRs[i]     : 1.0f;
        l->colorG    = lightColorGs     ? lightColorGs[i]     : 1.0f;
        l->colorB    = lightColorBs     ? lightColorBs[i]     : 1.0f;
        l->intensity = lightIntensities ? lightIntensities[i] : 1.0f;
        l->dirX      = lightDirXs       ? lightDirXs[i]       : 0.0f;
        l->dirY      = lightDirYs       ? lightDirYs[i]       : -1.0f;
        l->dirZ      = lightDirZs       ? lightDirZs[i]       : 0.0f;
        l->innerCone = lightInnerCones  ? lightInnerCones[i]  : 0.9063f;
        l->outerCone = lightOuterCones  ? lightOuterCones[i]  : 0.8192f;
        l->type      = lightTypes       ? lightTypes[i]        : LIGHT_TYPE_POINT;
        l->_pad[0]   = 0.0f;
        l->_pad[1]   = 0.0f;
        count++;
    }

    rendererUploadLights(renderer, lights, count);
}

void resetEditorCamera()
{
    const Vec3 START_POSITION   = {0.0f, 3.0f, 10.0f};  // above and behind the origin
    const f32  START_PITCH_DEG  = -15.0f;               // looking slightly down at it

    yaw          = 0.0f;
    currentPitch = radians(START_PITCH_DEG);
    Vec4 yawQuat   = quatFromAxisAngle(v3Up, yaw);
    Vec4 pitchQuat = quatFromAxisAngle(v3Right, currentPitch);

    sceneCam.pos         = START_POSITION;
    sceneCam.orientation = quatNormalize(quatMul(yawQuat, pitchQuat));
}

//=====================================================================================================================
// Drawing the scene
//
// The Viewport (editor camera) and the Game panel (the player's camera) are two
// pictures of the same scene. Each fills in a SceneView and hands it to
// drawSceneView, so both go through the same draw code. rendererBeginFrame runs
// once per frame before either picture (drawViewportWindow); each picture then
// uploads its own camera.

typedef struct
{
    const Camera *camera;         // whose eyes: sceneCam, or the game's camera
    Framebuffer  *target;         // colour + depth the picture ends up in
    u32           gBuffer;        // renderer GBuffer slot for the deferred path, (u32)-1 for none
    b8            editorOverlays; // gizmos, collider and light outlines, transform handles, camera markers
    b8            debugView;      // show renderer->debugView; false draws the lit picture
} SceneView;

// Self-test only: draws the Viewport without its editor overlays, so it can be
// compared pixel for pixel with the Game panel from the same camera.
static b8 g_selfTestHideOverlays = false;
static i32 g_selfTestAdvancedForce = -1;    // self-test: 1 opens the Inspector's Advanced section, 0 closes it, -1 leaves it alone
static b8 g_selfTestScrollToMaterial = false;   // self-test: keep the Inspector's Material block at the top of the panel
static b8 g_selfTestActive       = false;   // the self-test is running (set by the first tick)

// The skybox, behind everything already drawn (depth test LEQUAL, no depth writes).
static void drawSkybox()
{
    profileGpuPassBegin(GPU_PASS_SKYBOX);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glUseProgram(skyboxShader);
    glBindVertexArray(skyboxMesh->vao);
    // Unit 0: the skybox sampler's default. A plain glBindTexture used whichever unit was
    // active, which the engine no longer resets to 0 (the previews leave unit 3 active).
    glBindTextureUnit(0, cubeMapTexture);
    glDrawArrays(GL_TRIANGLES, 0, 36);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    profileGpuPassEnd();
}

// Every active scene entity that has a model. Camera entities have none; their marker
// is an editor overlay (drawSceneCameraMarkers).
static void drawSceneEntities()
{
    PROFILE_SCOPE("Scene Render");
    Transform newTransform = {0};
    u32 lastBoundShader = 0;
    MaterialUniforms cachedUniforms = {0};
    for (u32 id = 0; id < entityCount; id++)
    {
        if (!isActive[id]) continue;

        // In play mode, entities assigned to a running archetype are drawn by
        // rendererDrawRenderables (drawGameRenderCallbacks). Skip them here to
        // prevent double-rendering (ghost/duplicate models with mismatched materials).
        if (archetypeIDs)
        {
            u32 aid = archetypeIDs[id];
            if (aid != (u32)-1
                && aid < MAX_ARCHETYPE_SYSTEMS
                && g_ecsSystemLoaded[aid]
                && g_ecsArchetypes[aid].arena)
                continue;
        }

        newTransform = {positions[id], rotations[id], scales[id]};

        u32 modelID = modelIDs[id];
        if (modelID == (u32)-1 || modelID >= resources->modelUsed)
            continue;

        Model *model = &resources->modelBuffer[modelID];

        u32 entityShader = shaderHandles[id];
        u32 shaderToUse = (entityShader != 0) ? entityShader : shader;

        // Only re-bind shader + re-query uniform locations when shader changes
        if (shaderToUse != lastBoundShader)
        {
            glUseProgram(shaderToUse);
            cachedUniforms = getMaterialUniforms(shaderToUse);
            lastBoundShader = shaderToUse;
        }
        updateShaderModel(shaderToUse, newTransform);

        for (u32 i = 0; i < model->meshCount; i++)
        {
            u32 meshIndex = model->meshIndices[i];
            if (meshIndex >= resources->meshUsed) continue;

            Mesh *mesh = &resources->meshBuffer[meshIndex];
            if (!mesh || mesh->vao == 0) continue;

            u32 materialIndex = model->materialIndices[i];
            if (entityMaterialIDs && entityMaterialIDs[id] != (u32)-1)
                materialIndex = entityMaterialIDs[id];
            if (materialIndex < resources->materialUsed)
            {
                Material *material = &resources->materialBuffer[materialIndex];
                updateMaterial(material, &cachedUniforms);
            }
            drawMesh(mesh);
        }
    }
}

// Play mode: the archetype render callbacks, every renderable (store-based
// archetypes) in one pass, then the game plugin's render. All of it goes to the
// bound target (GBuffer if deferred, the view's framebuffer if forward).
// Runs once per picture, so twice a frame when the Viewport and the Game panel
// both show. The engine's own callbacks only draw (runtimeBeginScenePass and
// runtimeEndScenePass do nothing in editor play); game code that changes state
// in a render callback would see it called twice.
static void drawGameRenderCallbacks(f32 dt)
{
    PROFILE_SCOPE("ECS Render");
    // Game code reads input through the engine; it only gets it while the Game
    // panel has the input (see updateGameInputOwner).
    setGameInputBlocked(!g_gameHasInput);
    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (g_ecsArchEntityCount[a] == 0 && !FLAG_CHECK(g_ecsArchetypes[a].flags, ARCH_BUFFERED)) continue;
        if (g_ecsSystemLoaded[a] && g_ecsSystems[a].render)
            g_ecsSystems[a].render(&g_ecsArchetypes[a], renderer);
    }
    if (renderer)
        rendererDrawRenderables(renderer);
    g_gameDLL.plugin.render(dt);
    setGameInputBlocked(false);
}

// Editor overlay: the scene camera entity as a flat yellow box (the camera body, longest
// along its view axis) and a small view pyramid in gizmo lines showing where it looks and
// which way is up. Drawn after lighting, into the view's target with its depth, so the
// box is hidden behind scene geometry like a real object.
// WHY not with the scene geometry: in the deferred path the box went into the G-buffer
// with a flat-colour shader that writes only the first target (position); the lighting
// pass then shaded it from whatever normal and albedo were left there, which showed as
// a pale, shapeless quad.
//
// Edit mode: one marker per scene camera entity, at the entity. Play mode: ONE marker
// for the game's live camera (the renderer's active slot, the camera the Game panel
// draws with), so the Viewport shows where the game looks from. The entity's own
// marker is not drawn then: the game moves its camera, the entity stays where it was.

// Last marker drawn, for the self-test to compare with the camera it should follow.
static b8   g_markerDrawn       = false;
static Vec3 g_markerPos         = {0.0f, 0.0f, 0.0f};
static Vec3 g_markerForward     = {0.0f, 0.0f, -1.0f};

// The yellow body box and the view pyramid of a camera at pos/rot. viewLength is how
// far the pyramid reaches; halfW and halfH are the far rectangle's half sizes.
static void drawCameraMarker(Vec3 pos, Vec4 rot, f32 viewLength, f32 halfW, f32 halfH)
{
    const Vec3 BODY_HALF_SIZE = {0.2f, 0.2f, 0.35f};
    const f32  UP_MARK_HEIGHT = 0.2f;   // the little triangle above the top edge
    GizmoColor colour = makeGizmoColor(1.0f, 0.85f, 0.2f, 1.0f);

    Transform body = {pos, rot, BODY_HALF_SIZE};
    drawSceneCameraMarker(body);

    Vec3 forward = quatTransform(rot, v3Forward);
    Vec3 right   = v3Scale(quatTransform(rot, v3Right), halfW);
    Vec3 up      = v3Scale(quatTransform(rot, v3Up), halfH);
    Vec3 centre  = v3Add(pos, v3Scale(forward, viewLength));
    Vec3 topLeft     = v3Add(v3Sub(centre, right), up);
    Vec3 topRight    = v3Add(v3Add(centre, right), up);
    Vec3 bottomRight = v3Sub(v3Add(centre, right), up);
    Vec3 bottomLeft  = v3Sub(v3Sub(centre, right), up);

    gizmoDrawLine(pos, topLeft, colour);
    gizmoDrawLine(pos, topRight, colour);
    gizmoDrawLine(pos, bottomRight, colour);
    gizmoDrawLine(pos, bottomLeft, colour);
    gizmoDrawLine(topLeft, topRight, colour);
    gizmoDrawLine(topRight, bottomRight, colour);
    gizmoDrawLine(bottomRight, bottomLeft, colour);
    gizmoDrawLine(bottomLeft, topLeft, colour);

    Vec3 upTip = v3Add(v3Add(centre, up), v3Scale(quatTransform(rot, v3Up), UP_MARK_HEIGHT));
    Vec3 upLeft  = v3Add(v3Sub(centre, v3Scale(right, 0.5f)), up);
    Vec3 upRight = v3Add(v3Add(centre, v3Scale(right, 0.5f)), up);
    gizmoDrawLine(upLeft, upTip, colour);
    gizmoDrawLine(upTip, upRight, colour);

    g_markerDrawn   = true;
    g_markerPos     = pos;
    g_markerForward = forward;
}

// Play mode: the marker for the game's camera, with the pyramid cut from its real
// field of view and aspect. The aspect is the Game panel's, as set the last time
// that panel drew (gameViewCamera); 16:9 until it has.
static void drawGameCameraMarker()
{
    const f32 GAME_VIEW_LENGTH = 1.5f;    // long enough to read the direction at a glance
    const f32 MIN_FOV_DEG      = 1.0f;
    const f32 MAX_FOV_DEG      = 170.0f;
    const f32 DEFAULT_ASPECT   = 16.0f / 9.0f;

    Camera *cam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
    if (!cam) return;   // the Game panel says "no active camera"; nothing to mark

    f32 fovDeg = clamp(cam->fovDeg, MIN_FOV_DEG, MAX_FOV_DEG);
    f32 aspect = (cam->aspect > 0.01f) ? cam->aspect : DEFAULT_ASPECT;
    f32 halfH  = GAME_VIEW_LENGTH * tanf(radians(fovDeg) * 0.5f);
    drawCameraMarker(cam->pos, cam->orientation, GAME_VIEW_LENGTH, halfH * aspect, halfH);
}

static void drawSceneCameraMarkers()
{
    g_markerDrawn = false;
    if (g_gameRunning && g_gameDLL.loaded)
    {
        drawGameCameraMarker();
        return;
    }
    if (!sceneCameraFlags) return;

    const f32 VIEW_LENGTH = 1.0f;   // pyramid depth along the view direction
    const f32 VIEW_HALF_W = 0.45f;
    const f32 VIEW_HALF_H = 0.3f;
    for (u32 id = 0; id < entityCount; id++)
    {
        if (!isActive[id] || !sceneCameraFlags[id]) continue;
        drawCameraMarker(positions[id], rotations[id], VIEW_LENGTH, VIEW_HALF_W, VIEW_HALF_H);
    }
}

// Edit mode: an outline for every scene entity with a configured collider.
static void drawSceneColliderOutlines()
{
    if (!showColliders || !colliderShapes) return;

    for (u32 id = 0; id < entityCount; id++)
    {
        if (!isActive[id] || colliderShapes[id] == 0) continue;

        Vec3 pos = positions[id];
        if (colliderOffsetXs || colliderOffsetYs || colliderOffsetZs)
        {
            Vec3 off = { colliderOffsetXs ? colliderOffsetXs[id] : 0.0f,
                         colliderOffsetYs ? colliderOffsetYs[id] : 0.0f,
                         colliderOffsetZs ? colliderOffsetZs[id] : 0.0f };
            pos = v3Add(pos, off);
        }
        GizmoColor col = (manipulateTransform && id == (u32)inspectorEntityID)
                         ? makeGizmoColor(1.0f, 1.0f, 0.0f, 1.0f)
                         : makeGizmoColor(0.0f, 1.0f, 0.0f, 1.0f);

        if (colliderShapes[id] == 1 && sphereRadii) // Sphere
        {
            // Size 0 means "from the scale", the same rule bodyCreate uses.
            f32 r = sphereRadii[id];
            if (r <= 0.0f)
            {
                Vec3 sc = scales[id];
                r = fabsf(sc.x);
                if (fabsf(sc.y) > r) r = fabsf(sc.y);
                if (fabsf(sc.z) > r) r = fabsf(sc.z);
            }
            gizmoDrawSphere(pos, r, col);
        }
        else if (colliderShapes[id] == 2 && colliderHalfXs) // Box
        {
            // All three 0 means "from the scale", the same rule bodyCreate uses.
            // The built-in meshes span -1..1, so the half size is the scale itself.
            Vec3 half = {colliderHalfXs[id], colliderHalfYs[id], colliderHalfZs[id]};
            if (half.x <= 0.0f && half.y <= 0.0f && half.z <= 0.0f)
                half = {fabsf(scales[id].x), fabsf(scales[id].y), fabsf(scales[id].z)};
            gizmoDrawBox(pos, half, col);
        }
    }
}

// Edit mode: a marker for every scene entity marked as a light.
static void drawLightGizmos()
{
    if (!showLightGizmos || !isLight) return;

    for (u32 id = 0; id < entityCount; id++)
    {
        if (!isActive[id] || !isLight[id]) continue;

        Vec3 pos = positions[id];
        f32 cr = lightColorRs ? lightColorRs[id] : 1.0f;
        f32 cg = lightColorGs ? lightColorGs[id] : 1.0f;
        f32 cb = lightColorBs ? lightColorBs[id] : 1.0f;
        GizmoColor col = makeGizmoColor(cr, cg, cb, 1.0f);
        u32 lt = lightTypes ? lightTypes[id] : 0;

        if (lt == LIGHT_TYPE_POINT)
        {
            f32 r = lightRanges ? lightRanges[id] * 0.1f : 0.3f;
            if (r < 0.1f) r = 0.1f;
            if (r > 2.0f) r = 2.0f;
            gizmoDrawSphere(pos, r, col);
        }
        else if (lt == LIGHT_TYPE_DIRECTIONAL)
        {
            Vec3 dir = {
                lightDirXs ? lightDirXs[id] : 0.0f,
                lightDirYs ? lightDirYs[id] : -1.0f,
                lightDirZs ? lightDirZs[id] : 0.0f
            };
            Vec3 end = v3Add(pos, v3Scale(dir, 2.0f));
            gizmoDrawArrow(pos, end, 0.15f, col);
        }
        else if (lt == LIGHT_TYPE_SPOT)
        {
            Vec3 dir = {
                lightDirXs ? lightDirXs[id] : 0.0f,
                lightDirYs ? lightDirYs[id] : -1.0f,
                lightDirZs ? lightDirZs[id] : 0.0f
            };
            Vec3 end = v3Add(pos, v3Scale(dir, 2.0f));
            gizmoDrawArrow(pos, end, 0.15f, col);
            f32 outerCos = lightOuterCones ? lightOuterCones[id] : 0.8192f;
            f32 coneRadius = sqrtf(1.0f - outerCos * outerCos) / (outerCos > 0.01f ? outerCos : 0.01f);
            gizmoDrawCircle(end, dir, coneRadius, col);
        }
    }
}

// Edit mode: the X/Y/Z move handles on the selected entity, drawn on top. They
// keep the same size on screen, so they scale with the distance to the camera.
static void drawTransformHandles(Vec3 cameraPos)
{
    if (!manipulateTransform) return;

    Vec3 pos = positions[inspectorEntityID];

    f32 dist = v3Mag(v3Sub(pos, cameraPos));
    if (dist < 1.0f) dist = 1.0f;
    f32 gizmoScale = dist * 0.12f;

    const f32 scaleSize   = 0.06f * gizmoScale;
    const f32 scaleLength = 1.0f  * gizmoScale;
    const f32 offset      = 0.5f  * gizmoScale;

    Vec3 offX = {offset, 0.0f,    0.0f};
    Vec3 offY = {0.0f,   offset,  0.0f};
    Vec3 offZ = {0.0f,   0.0f,   -offset};
    Transform X = {v3Add(pos, offX), quatIdentity(), {scaleLength, scaleSize, scaleSize}};
    Transform Y = {v3Add(pos, offY), quatIdentity(), {scaleSize, scaleLength, scaleSize}};
    Transform Z = {v3Add(pos, offZ), quatIdentity(), {scaleSize, scaleSize, scaleLength}};

    glDisable(GL_DEPTH_TEST);
    glUseProgram(arrowShader);

    updateShaderModel(arrowShader, X);
    glUniform3f(colourLocation, 1.0f, 0.2f, 0.2f);
    drawMesh(cubeMesh);

    updateShaderModel(arrowShader, Y);
    glUniform3f(colourLocation, 0.2f, 1.0f, 0.2f);
    drawMesh(cubeMesh);

    updateShaderModel(arrowShader, Z);
    glUniform3f(colourLocation, 0.2f, 0.4f, 1.0f);
    drawMesh(cubeMesh);

    glEnable(GL_DEPTH_TEST);
}

// Editor-only drawing on top of the scene. Edit mode: collider and light outlines
// from the scene, and the transform handles. Play mode: every live physics body,
// when View > Colliders In Play Mode is on.
static void drawEditorOverlays(const Camera *cam)
{
    if (g_gameRunning)
    {
        if (showColliders && showGizmosInPlayMode)
        {
            bodyDebugDraw([](Vec3 center, Vec3 half, f32 radius, u32 shape, void *)
            {
                if (shape == PSHAPE_BOX)
                    gizmoDrawBox(center, half, makeGizmoColor(0.0f, 1.0f, 0.0f, 1.0f));
                else
                    gizmoDrawSphere(center, radius, makeGizmoColor(0.0f, 1.0f, 0.0f, 1.0f));
            }, nullptr);
        }
    }
    else
    {
        drawSceneColliderOutlines();
        drawLightGizmos();
        drawTransformHandles(cam->pos);
    }

    // Flush the gizmo batch (drawn on top, depth test off)
    Mat4 view = getView(cam, false);
    Mat4 vp = mat4Mul(cam->projection, view);
    gizmoEndFrame(vp);
}

// Draws one picture of the scene from view->camera into view->target.
// rendererBeginFrame must already have run this frame.
static void drawSceneView(const SceneView *view, f32 dt)
{
    // Framebuffer not created yet (the first frames): nothing to draw into.
    if (!view->target || view->target->fbo == 0) return;

    if (renderer)
        rendererUseCamera(renderer, view->camera);

    // The renderer's deferred calls work on its active GBuffer. Point it at this
    // view's GBuffer, which has this view's size, and put it back at the end.
    u32 savedGBuffer = (u32)-1;
    if (renderer)
    {
        savedGBuffer = renderer->activeGBuffer;
        renderer->activeGBuffer = view->gBuffer;
    }
    b8 deferred = renderer && renderer->useDeferredRendering
                  && view->gBuffer != (u32)-1
                  && deferredLightingShader != 0;
    b8 gameRunning = g_gameRunning && g_gameDLL.loaded;

    // The debug view is one renderer field that the geometry and lighting passes read.
    // A view that does not show it turns it off for its own draw, then puts it back.
    // WHY: debugging overdraw in the Viewport should leave the Game panel looking like the game.
    u32 savedDebugView = DEBUG_VIEW_LIT;
    if (renderer)
    {
        savedDebugView = renderer->debugView;
        if (!view->debugView)
            renderer->debugView = DEBUG_VIEW_LIT;
    }

    b8 overlays = view->editorOverlays && !g_selfTestHideOverlays;
    if (overlays)
        gizmoBeginFrame();

    bindFramebuffer(view->target);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0.2f, 0.4f, 0.8f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Deferred: all geometry goes into the GBuffer, the skybox comes after lighting.
    // Forward: the skybox goes first, straight into the target.
    if (deferred)
        rendererBeginDeferredPass(renderer);
    else
        drawSkybox();

    drawSceneEntities();
    if (gameRunning)
        drawGameRenderCallbacks(dt);

    if (deferred)
    {
        rendererEndDeferredPass(renderer);
        uploadSceneLights();

        // Lighting writes the target; it also copies the GBuffer depth into it,
        // so the skybox and the overlays after it are depth-correct.
        bindFramebuffer(view->target);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        rendererLightingPass(renderer, deferredLightingShader);
        drawSkybox();
    }

    if (overlays)
    {
        drawSceneCameraMarkers();
        drawEditorOverlays(view->camera);
    }

    unbindFramebuffer();
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);

    if (renderer)
    {
        renderer->activeGBuffer = savedGBuffer;
        renderer->debugView     = savedDebugView;
    }
}

ImVec2 g_viewportScreenPos = ImVec2(0, 0);
ImVec2 g_viewportSize = ImVec2(0, 0);

// Shows the camera speed for a moment after it changes, so the mouse wheel
// gives feedback. Drawn on top of the Viewport picture, top-left corner.
static void drawCameraSpeedOverlay(ImVec2 pictureTopLeft)
{
    const f64 SHOW_SECONDS = 1.2;
    const f64 FADE_SECONDS = 0.3;
    const ImVec2 MARGIN  = ImVec2(12.0f, 12.0f);
    const ImVec2 PADDING = ImVec2(8.0f, 5.0f);

    static f32 lastSpeed = -1.0f;
    static f64 hideAt    = 0.0;

    if (lastSpeed < 0.0f)
        lastSpeed = camMoveSpeed;   // first frame: nothing has changed yet
    f64 now = ImGui::GetTime();
    if (camMoveSpeed != lastSpeed)
    {
        lastSpeed = camMoveSpeed;
        hideAt    = now + SHOW_SECONDS;
    }
    if (now >= hideAt) return;

    f32 alpha = 1.0f;
    f64 secondsLeft = hideAt - now;
    if (secondsLeft < FADE_SECONDS)
        alpha = (f32)(secondsLeft / FADE_SECONDS);

    c8 text[64];
    snprintf(text, sizeof(text), "Camera speed  %.2f units/s", camMoveSpeed);
    ImVec2 textSize = ImGui::CalcTextSize(text);
    ImVec2 boxMin   = ImVec2(pictureTopLeft.x + MARGIN.x, pictureTopLeft.y + MARGIN.y);
    ImVec2 boxMax   = ImVec2(boxMin.x + textSize.x + PADDING.x * 2.0f, boxMin.y + textSize.y + PADDING.y * 2.0f);

    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(boxMin, boxMax, IM_COL32(11, 13, 16, (int)(210.0f * alpha)), 4.0f);
    draw->AddText(ImVec2(boxMin.x + PADDING.x, boxMin.y + PADDING.y),
                  IM_COL32(108, 194, 138, (int)(255.0f * alpha)), text);
}

// Self-test only: pretends the mouse is over the Viewport. The ImGui backend
// re-reads the real pointer every frame, so a fake pointer position cannot be
// held; the test drives the wheel through the camera code with this instead.
static b8 g_selfTestForceViewportHover = false;

static void drawViewportWindow()
{
    // No scrolling: the mouse wheel over this panel belongs to the camera speed.
    ImGui::Begin("Viewport", NULL, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImVec2 viewportWindowPos =
        ImGui::GetWindowPos();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    canMoveViewPort =
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
        || g_selfTestForceViewportHover;

    // The mouse wheel over the Viewport sets the camera speed. It is read here,
    // inside the frame: ImGui clears the wheel when the frame ends, so update()
    // in main.cpp would never see it. The window does not scroll (see the flags
    // above), so no other panel reacts. The Viewport is the editor camera in play
    // mode too, so the wheel works there as well.
    if (canMoveViewPort && ImGui::GetIO().MouseWheel != 0.0f)
        cameraSpeedFromWheel(ImGui::GetIO().MouseWheel);

    // The picture fills the panel, and the camera's aspect follows the panel's
    // shape. (It used to be a fixed 16:9 box, which left empty bars.)
    const f32 MIN_VIEWPORT_SIDE = 16.0f;    // a collapsed panel must not give a 0-sized target
    f32 targetW = (avail.x > MIN_VIEWPORT_SIDE) ? avail.x : MIN_VIEWPORT_SIDE;
    f32 targetH = (avail.y > MIN_VIEWPORT_SIDE) ? avail.y : MIN_VIEWPORT_SIDE;
    const f32 targetAspect = targetW / targetH;

    // Only resize FBOs when dimensions actually change
    static i32 s_lastFBOW = 0, s_lastFBOH = 0;
    if ((i32)targetW != s_lastFBOW || (i32)targetH != s_lastFBOH)
    {
        resizeViewportFramebuffers((i32)targetW, (i32)targetH);
        resizeIDFramebuffer((i32)targetW, (i32)targetH);
        s_lastFBOW = (i32)targetW;
        s_lastFBOH = (i32)targetH;
    }

    ImVec2 cursor = ImGui::GetCursorPos();
    ImVec2 imageOffset =
        ImVec2((avail.x - targetW) * 0.5f, (avail.y - targetH) * 0.5f);
    ImGui::SetCursorPos(
        ImVec2(cursor.x + imageOffset.x, cursor.y + imageOffset.y));

    // Save image position for mouse picking — must include the content region
    // offset (title bar + padding) so viewport-relative coords are correct.
    g_viewportScreenPos = ImGui::GetCursorScreenPos();
    g_viewportSize = ImVec2(targetW, targetH);

    // update camera projection — values driven by Camera Settings panel
    sceneCam.fovDeg   = g_editorFov;
    sceneCam.aspect   = targetAspect;
    sceneCam.nearClip = g_editorNear;
    sceneCam.farClip  = g_editorFar;
    sceneCam.projection =
        mat4Perspective(radians(g_editorFov), targetAspect, g_editorNear, g_editorFar);

    // Edit mode: the renderer's camera slot follows the editor camera, so Play
    // starts the game camera here when the scene has no camera entity. In play
    // mode the game owns that slot; the editor camera is drawn without it.
    if (renderer && !g_gameRunning && g_editorCamSlot != (u32)-1)
    {
        Camera *rCam = rendererGetCamera(renderer, g_editorCamSlot);
        if (rCam) *rCam = sceneCam;
    }

    // Push the editor camera BEFORE the ID pass so that entity/gizmo picking
    // uses the current frame's view/projection matrices.
    if (renderer)
        rendererUseCamera(renderer, &sceneCam);
    renderIDPass();

    // Once per frame, before any picture: time, instance buffers, frame cursors.
    // Each picture (this one, then the Game panel's) uploads its own camera.
    f32 dt = (f32)(1.0 / (editor->fps > 0.0 ? editor->fps : 60.0));
    if (renderer)
        rendererBeginFrame(renderer, dt);

    SceneView view = {0};
    view.camera         = &sceneCam;
    view.target         = &viewportFBs[activeFBO];
    view.gBuffer        = renderer ? renderer->activeGBuffer : (u32)-1;
    view.editorOverlays = true;
    view.debugView      = true;
    drawSceneView(&view, dt);

    // Debug: Show what's happening with the conditions
        b8 shaderReady = (fboShader != 0);
        b8 finalFBOReady = (finalDisplayFB.fbo != 0);  
        b8 activeFBOReady = (viewportFBs[activeFBO].fbo != 0);    // Post-processing pipeline: render active FBO through shader to final display FBO
    if (shaderReady && finalFBOReady && activeFBOReady) {
        // Bind final display FBO as render target
        profileGpuPassBegin(GPU_PASS_POST);
        bindFramebuffer(&finalDisplayFB);
        glClear(GL_COLOR_BUFFER_BIT);

        // Render active FBO through post-processing shader
        renderFBOToScreen(activeFBO, fboShader);

        // Unbind FBO
        unbindFramebuffer();
        profileGpuPassEnd();
        
        // Display the processed result
        ImGui::Image((void *)(intptr_t)finalDisplayFB.texture, ImVec2(targetW, targetH),
                     ImVec2(0, 1), ImVec2(1, 0));
    } else {
        // Fallback to raw texture if available
        if (activeFBOReady) {
            ImGui::Image((void *)(intptr_t)viewportFBs[activeFBO].texture, ImVec2(targetW, targetH),
                         ImVec2(0, 1), ImVec2(1, 0));
        } else {
            ImGui::Text("FBOs not ready - Viewport: %dx%d", viewportWidth, viewportHeight);
        }
    }

    drawCameraSpeedOverlay(g_viewportScreenPos);

    ImGui::End();

}

//=====================================================================================================================
// Game panel
//
// What the player sees. In play mode: the game's active camera. In edit mode: the
// scene's camera entity, so a shot can be framed before pressing Play. No editor
// overlays. Drawn only while the panel is visible (not closed, collapsed or a
// tab behind another one).

static b8  showGameWindow   = true;     // View > Game
static b8  g_focusGameTab   = false;    // set by Play: bring the Game tab forward (focusGameTabIfAsked)
static u32 g_gameGBuffer    = (u32)-1;  // renderer GBuffer slot sized to the Game panel
static i32 g_gameDrawnFrame = -1;       // ImGui frame the Game picture was last drawn (self-test check)
static Vec3 g_gamePanelCamPos   = {0.0f, 0.0f, 0.0f};   // position of the camera the Game panel last drew with (self-test check)
static i32  g_gamePanelCamDrawn = -1;                   // ImGui frame that was
b8 g_gameHasInput = false;              // see updateGameInputOwner

// The Game panel's own targets: its scene picture, that picture after
// post-processing, and a GBuffer of the same size for the deferred path.
static void resizeGameTargets(u32 width, u32 height)
{
    Framebuffer *scene   = &viewportFBs[GAME_FBO_INDEX];
    Framebuffer *display = &viewportFBs[GAME_DISPLAY_FBO_INDEX];
    if (scene->fbo != 0 && scene->width == width && scene->height == height) return;

    if (scene->fbo == 0)
    {
        *scene = createFramebuffer(width, height, GL_RGBA8, true);
        framebufferSetName(scene, "Game FB");
    }
    else
    {
        resizeFramebuffer(scene, width, height);
    }
    if (display->fbo == 0)
    {
        *display = createFramebuffer(width, height, GL_RGBA8, false);
        framebufferSetName(display, "Game display FB");
    }
    else
    {
        resizeFramebuffer(display, width, height);
    }

    if (!renderer || !renderer->useDeferredRendering) return;
    if (g_gameGBuffer != (u32)-1)
        rendererReleaseGBuffer(renderer, g_gameGBuffer);
    g_gameGBuffer = rendererAcquireGBuffer(renderer, width, height);
    if (g_gameGBuffer == (u32)-1)
        ERROR("Game panel: no free GBuffer slot, so the Game view is drawn without deferred lighting");
}

// The camera the Game panel draws with, or NULL when there is none. Its aspect
// is set to the panel's. Play mode: the game's own camera (the renderer's active
// slot). Edit mode: the scene camera entity, filled into 'scratch', with the
// editor's lens, which is the lens the game camera starts with on Play.
// ponytail: always a perspective projection; a game that sets its own (e.g.
// orthographic) projection gets it overwritten here.
static Camera *gameViewCamera(Camera *scratch, f32 aspect)
{
    Camera *cam = NULL;
    if (g_gameRunning)
    {
        cam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
    }
    else
    {
        i32 camEntity = findSceneCameraEntity();
        if (camEntity < 0) return NULL;
        *scratch = sceneCam;
        scratch->pos         = positions[camEntity];
        scratch->orientation = rotations[camEntity];
        cam = scratch;
    }
    if (!cam) return NULL;

    cam->aspect     = aspect;
    cam->projection = mat4Perspective(radians(cam->fovDeg), aspect, cam->nearClip, cam->farClip);
    return cam;
}

// Who gets the keyboard and mouse during play, decided once per frame here:
//   - a text field anywhere in the editor is being typed into  -> not the game
//   - the Game panel is hovered                                 -> the game
//   - the Game panel is focused and the Viewport is not hovered -> the game
//   - a mouse button is still held from when the game had input -> the game
//     (a right-drag to look around may leave the panel)
//   - anything else                                             -> not the game
// The editor camera moves only while the Viewport is hovered and the game does
// not have input (update() in main.cpp). Game code reads input through the
// engine, which reports nothing while setGameInputBlocked is on; the editor turns
// it on around the game's update and render calls when g_gameHasInput is false.
static void updateGameInputOwner(b8 panelHovered, b8 panelFocused)
{
    if (!g_gameRunning || ImGui::GetIO().WantTextInput)
    {
        g_gameHasInput = false;
        return;
    }
    if (panelHovered)
    {
        g_gameHasInput = true;
        return;
    }
    if (panelFocused && !canMoveViewPort)
    {
        g_gameHasInput = true;
        return;
    }
    b8 buttonHeld = ImGui::IsMouseDown(ImGuiMouseButton_Left)
                 || ImGui::IsMouseDown(ImGuiMouseButton_Right)
                 || ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    if (g_gameHasInput && buttonHeld) return;   // keep it until the button is let go
    g_gameHasInput = false;
}

// Text in the middle of the panel, for when there is no picture.
static void drawGamePanelMessage(const c8 *message, const c8 *hint)
{
    ImVec2 avail    = ImGui::GetContentRegionAvail();
    ImVec2 cursor   = ImGui::GetCursorPos();
    ImVec2 textSize = ImGui::CalcTextSize(message);
    f32 lineHeight  = ImGui::GetTextLineHeightWithSpacing();
    ImGui::SetCursorPos(ImVec2(cursor.x + (avail.x - textSize.x) * 0.5f,
                               cursor.y + avail.y * 0.5f - lineHeight));
    ImGui::TextUnformatted(message);

    ImVec2 hintSize = ImGui::CalcTextSize(hint);
    ImGui::SetCursorPosX(cursor.x + (avail.x - hintSize.x) * 0.5f);
    ImGui::TextDisabled("%s", hint);
}

// Must run after drawViewportWindow: that one starts the renderer's frame and
// decides whether the Viewport is hovered.
static void drawGameWindow()
{
    if (!showGameWindow)
    {
        g_gameHasInput = false;
        return;
    }

    // No scrolling, as in the Viewport: the mouse wheel over the picture is the game's.
    b8 visible = ImGui::Begin("Game", &showGameWindow,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!visible)
    {
        // Collapsed, or a tab behind another one: nobody sees it, so it costs nothing.
        g_gameHasInput = false;
        ImGui::End();
        return;
    }
    updateGameInputOwner(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem),
                         ImGui::IsWindowFocused());

    // The picture fills the panel and the camera's aspect follows the panel's shape.
    const f32 MIN_GAME_SIDE = 16.0f;    // a collapsed panel must not give a 0-sized target
    ImVec2 avail = ImGui::GetContentRegionAvail();
    f32 targetW = (avail.x > MIN_GAME_SIDE) ? avail.x : MIN_GAME_SIDE;
    f32 targetH = (avail.y > MIN_GAME_SIDE) ? avail.y : MIN_GAME_SIDE;

    Camera scratch;
    Camera *cam = gameViewCamera(&scratch, targetW / targetH);
    if (cam)
    {
        g_gamePanelCamPos    = cam->pos;
        g_gamePanelCamDrawn  = ImGui::GetFrameCount();
    }
    if (!cam)
    {
        if (g_gameRunning)
            drawGamePanelMessage("The game has no active camera", "The renderer's active camera slot is empty");
        else
            drawGamePanelMessage("No camera in the scene", "Add one with Create > Camera");
        ImGui::End();
        return;
    }

    resizeGameTargets((u32)targetW, (u32)targetH);

    SceneView view = {0};
    view.camera         = cam;
    view.target         = &viewportFBs[GAME_FBO_INDEX];
    view.gBuffer        = g_gameGBuffer;
    view.editorOverlays = false;
    view.debugView      = false;   // the Game panel always shows the lit game
    f32 dt = (f32)(1.0 / (editor->fps > 0.0 ? editor->fps : 60.0));
    drawSceneView(&view, dt);

    // Same post-processing as the Viewport, into the Game panel's display target.
    Framebuffer *display = &viewportFBs[GAME_DISPLAY_FBO_INDEX];
    u32 shownTexture = viewportFBs[GAME_FBO_INDEX].texture;
    if (fboShader != 0 && display->fbo != 0)
    {
        profileGpuPassBegin(GPU_PASS_POST);
        bindFramebuffer(display);
        glClear(GL_COLOR_BUFFER_BIT);
        renderFBOToScreen(GAME_FBO_INDEX, fboShader);
        unbindFramebuffer();
        profileGpuPassEnd();
        shownTexture = display->texture;
    }
    ImGui::Image((void *)(intptr_t)shownTexture, ImVec2(targetW, targetH), ImVec2(0, 1), ImVec2(1, 0));
    g_gameDrawnFrame = ImGui::GetFrameCount();

    ImGui::End();
}

// Play asks for the Game tab to come forward. Done after every panel has been
// drawn: a panel that appears this frame (the Build Log, on the first Play) takes
// the focus when it begins, and the last focus request of the frame wins.
// A closed Game panel is left closed.
static void focusGameTabIfAsked()
{
    if (!g_focusGameTab) return;
    g_focusGameTab = false;
    if (showGameWindow)
        ImGui::SetWindowFocus("Game");
}

static void drawDebugWindow()
{
    if (!showDebug) return;

    const c8 *inspectorStateName = "UNKNOWN";
    switch (currentInspectorState)
    {
    case EMPTY_VIEW:  inspectorStateName = "EMPTY_VIEW";  break;
    case ENTITY_VIEW: inspectorStateName = "ENTITY_VIEW"; break;
    case SKYBOX_VIEW: inspectorStateName = "SKYBOX_VIEW"; break;
    default: break;
    }
    ImGui::Begin("Debug", &showDebug);

    // VSync toggle
    {
        static bool vsyncOn = false;
        if (ImGui::Checkbox("VSync", &vsyncOn))
            setVSync(vsyncOn ? 1 : 0);
    }
    ImGui::Separator();

    ImGui::Text("FPS %lf", editor->fps);
    ImGui::Text("Entity Count: %d", entityCount);
    ImGui::Text("Entity Size: %d", entitySize);
    ImGui::Text("Inspector Entity ID: %d", inspectorEntityID);
    ImGui::Text("Inspector State: %s", inspectorStateName);
    ImGui::Text("Viewport Size: %u x %u", viewportWidth, viewportHeight);
    
    // Multi-FBO System Info
    ImGui::Separator();
    ImGui::Text("Multi-FBO System");
    ImGui::Text("Active FBO: %d (ID: %d)", activeFBO, viewportFBs[activeFBO].fbo);
    ImGui::Text("Final Display FBO: ID %d", finalDisplayFB.fbo);
    ImGui::Text("FBO Shader: ID %d", fboShader);
    ImGui::Text("Screen Quad: %s", screenQuadMesh ? "Created" : "NULL");
    ImGui::Text("FBOs Created: %d/%d", 
               (viewportFBs[0].fbo != 0) + (viewportFBs[1].fbo != 0) + (viewportFBs[2].fbo != 0) + (viewportFBs[3].fbo != 0),
               MAX_FBOS);
    
    // Scene rendering debug info
    ImGui::Separator();
    ImGui::Text("Scene Content");
    ImGui::Text("Skybox Mesh: %s (VAO: %d)", skyboxMesh ? "Loaded" : "NULL", skyboxMesh ? skyboxMesh->vao : 0);
    ImGui::Text("Skybox Shader: %d", skyboxShader);
    ImGui::Text("Entities: %d/%d active", entityCount, entitySizeCache);
    if (entityCount > 0) {
        ImGui::Text("First entity model ID: %d", modelIDs[0]);
    }
    // input axis
    ImGui::Text("Input Axis: (%.2f, %.2f)", xInputAxis, yInputAxis);
    ImGui::Text("Mouse Position: (%.2f, %.2f)", ImGui::GetMousePos().x,
                ImGui::GetMousePos().y);

    if (resources)
    {
        // resource manager info
        ImGui::Text("Resources:");
        ImGui::Text("Meshes: %d : %d", resources->meshUsed,
                    resources->meshCount);
        ImGui::Text("Textures: %d : %d", resources->textureUsed,
                    resources->textureCount);
        ImGui::Text("Shaders: %d : %d", resources->shaderUsed,
                    resources->shaderCount);
        ImGui::Text("Materials: %d : %d", resources->materialUsed,
                    resources->materialCount);
        ImGui::Text("Models: %d : %d", resources->modelUsed,
                    resources->modelCount);
    }

    i32 dummy = -1; // No selection
    (void)dummy;
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Scan the project src/ directory for archetype system files and populate
// g_archRegistry so the archetype designer shows already-generated
// archetypes on project open.
//
// Detection heuristic: any .c file in src/ that contains the marker string
//   "FieldInfo <Name>_fields[]"
// is treated as an archetype system file. We also parse the preceding comment
// block for field indices, names, and C types so the registry entry holds a
// usable layout.
// ---------------------------------------------------------------------------
static b8 hasArchetypeMarkerLine(const c8 *text, const c8 *marker)
{
    if (!text || !marker) return false;

    const c8 *p = text;
    const u32 markerLen = (u32)strlen(marker);

    while (*p)
    {
        // Find start of current line
        const c8 *line = p;

        // Skip optional indentation
        while (*line == ' ' || *line == '\t') line++;

        // Expect exact marker line: // <marker>
        if (line[0] == '/' && line[1] == '/')
        {
            line += 2;
            while (*line == ' ' || *line == '\t') line++;

            if (strncmp(line, marker, markerLen) == 0)
            {
                const c8 tail = line[markerLen];
                if (tail == '\0' || tail == '\r' || tail == '\n')
                    return true;
            }
        }

        // Advance to next line
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }

    return false;
}

void scanProjectArchetypes(const c8 *projectDir)
{
    if (!projectDir || projectDir[0] == '\0') return;

    c8 srcDir[MAX_PATH_LENGTH];
    snprintf(srcDir, sizeof(srcDir), "%s/src", projectDir);

    u32 totalFiles = 0;
    c8 **files = listFilesInDirectory(srcDir, &totalFiles);
    if (!files || totalFiles == 0) return;

    for (u32 fi = 0; fi < totalFiles; fi++)
    {
        const c8 *path = files[fi];
        u32 plen = (u32)strlen(path);

        // look at .c and .cpp files
        b8 isCFile   = (plen >= 2 && strcmp(path + plen - 2, ".c")   == 0);
        b8 isCppFile = (plen >= 4 && strcmp(path + plen - 4, ".cpp") == 0);
        if (!isCFile && !isCppFile)
        {
            free(files[fi]);
            continue;
        }

        FILE *f = fopen(path, "r");
        if (!f) { free(files[fi]); continue; }

        // Read the file into memory (limit to 64 KB)
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 65536) { fclose(f); free(files[fi]); continue; }

        c8 *buf = (c8 *)malloc((u32)sz + 1);
        fread(buf, 1, (u32)sz, f);
        buf[sz] = '\0';
        fclose(f);

        // Detect archetype source files — two supported formats:
        //   Old: DSAPI FieldInfo Name_fields[] = { ... }
        //   New: DEFINE_ARCHETYPE(Name, NAME_FIELDS)
        c8 archName[MAX_SCENE_NAME] = {0};
        b8 isNewFormat = false;

        const c8 *marker = strstr(buf, "FieldInfo ");
        if (marker && strstr(marker, "_fields[]"))
        {
            // Old format — extract name between "FieldInfo " and "_fields[]"
            const c8 *nameStart = marker + strlen("FieldInfo ");
            const c8 *nameEnd   = strstr(nameStart, "_fields[]");
            if (!nameEnd || nameEnd <= nameStart)
            {
                free(buf);
                free(files[fi]);
                continue;
            }
            u32 nameLen = (u32)(nameEnd - nameStart);
            if (nameLen >= MAX_SCENE_NAME) nameLen = MAX_SCENE_NAME - 1;
            memcpy(archName, nameStart, nameLen);
            archName[nameLen] = '\0';
        }
        else
        {
            // New format — look for DEFINE_ARCHETYPE(Name, ...) (C), or
            // DRUID_ARCHETYPE_DEFINE(Name) (C++, layout built from the chunk struct)
            const c8 *da = strstr(buf, "DEFINE_ARCHETYPE(");
            u32 defineLen = (u32)strlen("DEFINE_ARCHETYPE(");
            if (!da)
            {
                da = strstr(buf, "DRUID_ARCHETYPE_DEFINE(");
                defineLen = (u32)strlen("DRUID_ARCHETYPE_DEFINE(");
            }
            if (!da)
            {
                free(buf);
                free(files[fi]);
                continue;
            }
            da += defineLen;
            // skip whitespace
            while (*da == ' ' || *da == '\t') da++;
            const c8 *daEnd = da;
            while (*daEnd && *daEnd != ',' && *daEnd != ')' && *daEnd != ' ' && *daEnd != '\t') daEnd++;
            u32 nameLen = (u32)(daEnd - da);
            if (nameLen == 0 || nameLen >= MAX_SCENE_NAME)
            {
                free(buf);
                free(files[fi]);
                continue;
            }
            memcpy(archName, da, nameLen);
            archName[nameLen] = '\0';
            isNewFormat = true;
        }

        // Skip "game" or "game.c" - that's the main game plugin, not an archetype
        if (strcmp(archName, "game") == 0)
        {
            free(buf);
            free(files[fi]);
            continue;
        }

        // Check if already registered
        b8 alreadyRegistered = false;
        for (u32 r = 0; r < g_archRegistry.count; r++)
        {
            if (strcmp(g_archRegistry.entries[r].name, archName) == 0)
            { alreadyRegistered = true; break; }
        }
        if (alreadyRegistered || g_archRegistry.count >= MAX_ARCHETYPE_SYSTEMS)
        {
            free(buf);
            free(files[fi]);
            continue;
        }

        // Parse field entries from { "name", sizeof(type) } patterns
        // and populate the registry layout with proper FieldInfo data.
        ArchetypeFileEntry *entry = &g_archRegistry.entries[g_archRegistry.count];
        memset(entry, 0, sizeof(ArchetypeFileEntry));
        strncpy(entry->name, archName, MAX_SCENE_NAME - 1);
        snprintf(entry->headerPath, MAX_PATH_LENGTH, "src/%s.h", archName);
        // The real extension: Edit reads this file back, and a C++ archetype has no .c.
        snprintf(entry->sourcePath, MAX_PATH_LENGTH, "src/%s.%s", archName, isCppFile ? "cpp" : "c");
        entry->layout.name = entry->name;

        u32 regIdx = g_archRegistry.count;

        // Parse field entries and store field info.
        // Old format: { "name", sizeof(type) } entries in the .c file.
        // New format: FIELD(ENUM, "name", type, HOT|COLD) entries in the .h file's FIELDS macro.
        u32 fieldCount        = 0;
        b8  foundFlagsInHeader = false;
        b8  headerUnreadable   = false;   // a chunk struct that does not parse: skip, do not list 0 fields

        if (!isNewFormat)
        {
            // --- Old format: parse from the already-loaded .c buffer ---
            const c8 *scan = strstr(buf, "_fields[] = {");
            if (scan)
            {
                scan = strchr(scan, '{');
                if (scan) scan++; // skip the opening {

                while (scan && fieldCount < PREFAB_UI_MAX_FIELDS)
                {
                    // find next field entry — accept both { "name" and {"name"
                    const c8 *e1 = strstr(scan, "{ \"");
                    const c8 *e2 = strstr(scan, "{\"");
                    const c8 *entryStart = NULL;
                    u32       nameOff    = 0;
                    if (e1 && e2) { entryStart = (e1 < e2) ? e1 : e2; nameOff = (entryStart == e1) ? 3 : 2; }
                    else if (e1)  { entryStart = e1; nameOff = 3; }
                    else if (e2)  { entryStart = e2; nameOff = 2; }
                    if (!entryStart) break;
                    const c8 *closeBrace = strstr(scan, "};");
                    if (closeBrace && entryStart > closeBrace) break;

                    const c8 *ns = entryStart + nameOff;
                    const c8 *ne = strchr(ns, '"');
                    if (ne && (u32)(ne - ns) < 128)
                    {
                        memset(g_scannedFieldNames[regIdx][fieldCount], 0, 128);
                        memcpy(g_scannedFieldNames[regIdx][fieldCount], ns, (u32)(ne - ns));
                    }

                    u32 parsedSize = 0;
                    setScannedFieldType(regIdx, fieldCount, "");
                    const c8 *szOf = strstr(entryStart, "sizeof(");
                    if (szOf)
                    {
                        szOf += 7;
                        const c8 *szEnd = strchr(szOf, ')');
                        if (szEnd)
                        {
                            c8 typeBuf[64] = {0};
                            u32 tlen = (u32)(szEnd - szOf);
                            if (tlen < 64) memcpy(typeBuf, szOf, tlen);
                            parsedSize = knownTypeSize(typeBuf);
                            setScannedFieldType(regIdx, fieldCount, typeBuf);
                        }
                    }

                    g_scannedFields[regIdx][fieldCount].name = g_scannedFieldNames[regIdx][fieldCount];
                    g_scannedFields[regIdx][fieldCount].size = parsedSize;

                    scan = entryStart + 3;
                    fieldCount++;

                    const c8 *entryEnd = strchr(scan, '}');
                    if (entryEnd) scan = entryEnd + 1;
                    else break;
                }
            }
        }
        else
        {
            // --- New format: parse FIELD(ENUM, "name", type, HOT|COLD) from the .h file ---
            // Build path to the .h file: same directory as the .c file, same base name.
            c8 hPath[MAX_PATH_LENGTH] = {0};
            strncpy(hPath, path, MAX_PATH_LENGTH - 1);
            u32 hLen = (u32)strlen(hPath);
            // Replace trailing ".c" or ".cpp" with ".h"
            if (hLen >= 4 && strcmp(hPath + hLen - 4, ".cpp") == 0)
                strcpy(hPath + hLen - 4, ".h");
            else if (hLen >= 2 && strcmp(hPath + hLen - 2, ".c") == 0)
                strcpy(hPath + hLen - 2, ".h");

            FILE *hf = fopen(hPath, "r");
            if (hf)
            {
                fseek(hf, 0, SEEK_END);
                long hsz = ftell(hf);
                fseek(hf, 0, SEEK_SET);
                if (hsz > 0 && hsz <= 65536)
                {
                    c8 *hbuf = (c8 *)malloc((u32)hsz + 1);
                    fread(hbuf, 1, (u32)hsz, hf);
                    hbuf[hsz] = '\0';
                    fclose(hf);

                    // Find the #define ARCHNAME_FIELDS(FIELD) macro
                    // Build the search token: "ARCHNAME_FIELDS("
                    c8 upperName[MAX_SCENE_NAME * 2] = {0};
                    for (u32 ci = 0; archName[ci]; ci++)
                        upperName[ci] = (archName[ci] >= 'a' && archName[ci] <= 'z')
                                        ? (c8)(archName[ci] - 32) : archName[ci];
                    c8 fieldsMacroToken[MAX_SCENE_NAME * 2 + 16] = {0};
                    snprintf(fieldsMacroToken, sizeof(fieldsMacroToken), "%s_FIELDS(", upperName);

                    const c8 *hScan = strstr(hbuf, fieldsMacroToken);
                    if (hScan)
                    {
                        // Walk through FIELD( entries until end of macro (no trailing backslash)
                        while (hScan && fieldCount < PREFAB_UI_MAX_FIELDS)
                        {
                            const c8 *fe = strstr(hScan, "FIELD(");
                            if (!fe) break;

                            // Skip past "FIELD("
                            fe += 6;
                            // Skip enum name argument (up to first comma)
                            const c8 *comma1 = strchr(fe, ',');
                            if (!comma1) break;
                            comma1++;
                            // Skip whitespace before the quoted name
                            while (*comma1 == ' ' || *comma1 == '\t') comma1++;
                            if (*comma1 != '"') { hScan = comma1; continue; }
                            const c8 *ns = comma1 + 1;
                            const c8 *ne = strchr(ns, '"');
                            if (!ne || (u32)(ne - ns) >= 128) { hScan = comma1 + 1; continue; }

                            memset(g_scannedFieldNames[regIdx][fieldCount], 0, 128);
                            memcpy(g_scannedFieldNames[regIdx][fieldCount], ns, (u32)(ne - ns));

                            // Skip past closing quote and comma to get the type argument
                            const c8 *comma2 = strchr(ne + 1, ',');
                            u32 parsedSize = 0;
                            setScannedFieldType(regIdx, fieldCount, "");
                            if (comma2)
                            {
                                comma2++;
                                while (*comma2 == ' ' || *comma2 == '\t') comma2++;
                                const c8 *typeEnd = comma2;
                                while (*typeEnd && *typeEnd != ',' && *typeEnd != ')' &&
                                       *typeEnd != ' ' && *typeEnd != '\t' &&
                                       *typeEnd != '\r' && *typeEnd != '\n' && *typeEnd != '\\')
                                    typeEnd++;
                                c8 typeBuf[64] = {0};
                                u32 tlen = (u32)(typeEnd - comma2);
                                if (tlen > 0 && tlen < 64)
                                {
                                    memcpy(typeBuf, comma2, tlen);
                                    parsedSize = knownTypeSize(typeBuf);
                                    setScannedFieldType(regIdx, fieldCount, typeBuf);
                                }
                            }

                            g_scannedFields[regIdx][fieldCount].name = g_scannedFieldNames[regIdx][fieldCount];
                            g_scannedFields[regIdx][fieldCount].size = parsedSize;
                            fieldCount++;
                            hScan = ne + 1;
                        }
                    }
                    else
                    {
                        // No <NAME>_FIELDS macro: a C++ archetype, whose <Name>Chunk struct is the
                        // field list (what DRUID_ARCHETYPE_DEFINE builds the layout from).
                        HeaderField parsed[ARCH_HEADER_MAX_FIELDS];
                        u32 parsedCount = 0;
                        ChunkStructResult result = parseChunkStruct(hbuf, hPath, archName, parsed,
                                                                    PREFAB_UI_MAX_FIELDS, &parsedCount);
                        if (result == CHUNK_STRUCT_NOT_FOUND)
                            ERROR("%s: neither %s nor 'typedef struct %sChunk' found, so the fields of '%s' "
                                  "cannot be read", hPath, fieldsMacroToken, archName, archName);
                        if (result != CHUNK_STRUCT_OK)
                            headerUnreadable = true;     // the ERROR is already in the Console
                        for (u32 pi = 0; pi < parsedCount; pi++)
                        {
                            memset(g_scannedFieldNames[regIdx][pi], 0, EDITOR_FIELD_NAME_MAX);
                            strncpy(g_scannedFieldNames[regIdx][pi], parsed[pi].name, EDITOR_FIELD_NAME_MAX - 1);
                            g_scannedFields[regIdx][pi].name        = g_scannedFieldNames[regIdx][pi];
                            g_scannedFields[regIdx][pi].size        = parsed[pi].size;
                            g_scannedFields[regIdx][pi].temperature = parsed[pi].temperature;
                            setScannedFieldType(regIdx, pi, parsed[pi].typeName);
                        }
                        fieldCount = parsedCount;
                    }

                    // New-format headers carry DRUID_FLAGS and the capacity inside
                    // the sentinel block — read them here before freeing hbuf.
                    {
                        const c8 *hfm = strstr(hbuf, "// DRUID_FLAGS ");
                        if (hfm)
                        {
                            unsigned int pf = 0;
                            if (sscanf(hfm, "// DRUID_FLAGS %x", &pf) == 1)
                            {
                                entry->flags = (u8)(pf & 0xFFu);
                                foundFlagsInHeader = true;
                            }
                        }
                        // Current headers: #define <UPPER>_CAPACITY n (written for every archetype,
                        // but only a pool size when buffered). Older headers: #define POOL_CAPACITY n.
                        c8 capacityDefine[MAX_SCENE_NAME * 2 + 32];
                        snprintf(capacityDefine, sizeof(capacityDefine), "#define %s_CAPACITY ", upperName);
                        const c8 *hcap = strstr(hbuf, capacityDefine);
                        const c8 *hpc  = strstr(hbuf, "#define POOL_CAPACITY ");
                        if (hcap && FLAG_CHECK(entry->flags, ARCH_BUFFERED))
                            entry->poolCapacity = (u32)atoi(hcap + strlen(capacityDefine));
                        else if (hpc)
                            entry->poolCapacity = (u32)atoi(hpc + 22);
                    }

                    free(hbuf);
                }
                else
                {
                    fclose(hf);
                }
            }
        }

        if (headerUnreadable)
        {
            ERROR("Archetype '%s' is not listed: its header could not be read (see above)", archName);
            free(buf);
            free(files[fi]);
            continue;
        }

        entry->layout.count  = fieldCount;
        entry->layout.fields = g_scannedFields[regIdx];

        // Prefer canonical flags marker — new files put it in the .h sentinel block
        // (already scanned above); old files put it in the .c source buffer.
        b8 hasCanonicalFlags = foundFlagsInHeader;
        if (!hasCanonicalFlags)
        {
            const c8 *flagsMarker = strstr(buf, "// DRUID_FLAGS ");
            if (flagsMarker)
            {
                unsigned int parsedFlags = 0;
                if (sscanf(flagsMarker, "// DRUID_FLAGS %x", &parsedFlags) == 1)
                {
                    entry->flags = (u8)(parsedFlags & 0xFFu);
                    hasCanonicalFlags = true;
                }
            }
        }

        // Legacy fallback for older generated files without DRUID_FLAGS marker.
        if (!hasCanonicalFlags)
        {
            if (hasArchetypeMarkerLine(buf, "isSingle"))
                FLAG_SET(entry->flags, ARCH_SINGLE);

            if (hasArchetypeMarkerLine(buf, "isBuffered"))
                FLAG_SET(entry->flags, ARCH_BUFFERED);

            if (hasArchetypeMarkerLine(buf, "isPhysicsBody"))
                FLAG_SET(entry->flags, ARCH_PHYSICS_BODY);
        }

        // ARCH_SINGLE + ARCH_PHYSICS_BODY is valid (e.g. Player archetype).
        // Previously this code would clear ARCH_SINGLE for physics bodies,
        // but the two flags are independent and can be combined.

        // Scan for POOL_CAPACITY in the .c source as fallback (old files).
        // New files have it in the .h and it was already read above.
        if (entry->poolCapacity == 0)
        {
            const char *pcDef = strstr(buf, "#define POOL_CAPACITY ");
            if (pcDef) entry->poolCapacity = (u32)atoi(pcDef + 22);
        }

        // A header generated before the stores (PositionX/Y/Z, no Transform field) still
        // scans, but nothing draws or simulates it any more, so say so once here.
        b8 hasTransformField = false;
        b8 hasLegacyPosition = false;
        for (u32 f = 0; f < fieldCount; f++)
        {
            if (strcmp(g_scannedFieldNames[regIdx][f], "Transform") == 0) hasTransformField = true;
            if (strcmp(g_scannedFieldNames[regIdx][f], "PositionX") == 0) hasLegacyPosition = true;
        }
        if (hasLegacyPosition && !hasTransformField)
            WARN("Archetype '%s' (%s) has the legacy layout (PositionX/Y/Z, no Transform field). "
                 "It will not be drawn or simulated. Click Edit, then Regenerate, to convert it.",
                 archName, path);

        g_archRegistry.count++;
        INFO("Scanned archetype: %s (%u fields) from %s", archName, fieldCount, path);

        free(buf);
        free(files[fi]);
    }

    free(files);

    // Auto-register built-in StaticObject archetype if not found in project files
    {
        b8 hasStaticObject = false;
        for (u32 a = 0; a < g_archRegistry.count; a++)
            if (strcmp(g_archRegistry.entries[a].name, "StaticObject") == 0)
            { hasStaticObject = true; break; }

        if (!hasStaticObject && g_archRegistry.count < MAX_ARCHETYPE_SYSTEMS)
        {
            u32 idx = g_archRegistry.count;
            ArchetypeFileEntry *entry = &g_archRegistry.entries[idx];
            strncpy(entry->name, "StaticObject", MAX_SCENE_NAME - 1);
            entry->headerPath[0] = '\0';
            entry->sourcePath[0] = '\0';
            entry->flags = 0;
            FLAG_SET(entry->flags, ARCH_PHYSICS_BODY);
            entry->poolCapacity = 0;

            // Same layout "Create StaticObject" generates: the three store ids.
            static const c8 *soFieldNames[] = { "Transform", "Render", "Body" };
            static const c8 *soFieldTypes[] = { "TransformID", "RenderID", "BodyID" };
            const u32 soCount = 3;

            for (u32 f = 0; f < soCount; f++)
            {
                setScannedFieldType(idx, f, soFieldTypes[f]);
                strncpy(g_scannedFieldNames[idx][f], soFieldNames[f], EDITOR_FIELD_NAME_MAX - 1);
                g_scannedFields[idx][f].name = g_scannedFieldNames[idx][f];
                g_scannedFields[idx][f].size = sizeof(u32);     // TransformID, RenderID, BodyID
                g_scannedFields[idx][f].temperature = FIELD_TEMP_HOT;
            }
            entry->layout.name   = entry->name;
            entry->layout.fields = g_scannedFields[idx];
            entry->layout.count  = soCount;
            g_archRegistry.count++;

            INFO("Auto-registered built-in archetype: StaticObject");
        }
    }

    // Archetype registry order can change after scanning; rebuild numeric IDs
    // from persisted stable hashes so entities don't drift between archetypes.
    remapSceneArchetypeIDsFromHashes();
}

// The fields the Archetype Designer puts in front of the user's fields: the store ids.
// Transform (TransformID) and Render (RenderID) always; Body (BodyID) for a physics
// body. The engine stores own position / rotation / scale, the model and the body.
// Returns how many fields it wrote (at most ARCH_AUTO_FIELD_MAX).
#define ARCH_AUTO_FIELD_MAX 3
static u32 buildAutoFields(bool isPhysicsBody, FieldInfo *outFields, const c8 **outTypes)
{
    outFields[0] = { "Transform", sizeof(TransformID), FIELD_TEMP_HOT }; outTypes[0] = "TransformID";
    outFields[1] = { "Render",    sizeof(RenderID),    FIELD_TEMP_HOT }; outTypes[1] = "RenderID";
    if (!isPhysicsBody) return 2;
    outFields[2] = { "Body",      sizeof(BodyID),      FIELD_TEMP_HOT }; outTypes[2] = "BodyID";
    return 3;
}

// Field names an archetype header from before the stores carried. Edit drops them from
// the designer so Regenerate converts the header to the store layout.
static bool isLegacyLayoutField(const c8 *name)
{
    static const c8 *legacyNames[] = {
        "PositionX", "PositionY", "PositionZ", "Rotation", "Scale", "ModelID",
        "LinearVelocityX", "LinearVelocityY", "LinearVelocityZ", "ForceX", "ForceY", "ForceZ",
        "PhysicsBodyType", "Mass", "InvMass", "Restitution", "LinearDamping", "SphereRadius",
        "ColliderHalfX", "ColliderHalfY", "ColliderHalfZ",
        "ColliderOffsetX", "ColliderOffsetY", "ColliderOffsetZ",
    };
    for (u32 i = 0; i < sizeof(legacyNames) / sizeof(legacyNames[0]); i++)
    {
        if (strcmp(name, legacyNames[i]) == 0) return true;
    }
    return false;
}

static void drawArchetypesWindow()
{
    // ---- archetype designer state (persists across frames) ----
    static c8  archName[128]           = "";
    static bool archIsSingle           = false;
    static bool archIsPersistent       = false;
    static bool archIsBuffered         = false;
    static bool archIsPhysicsBody      = false;
    static i32 archBufferSize          = 100;  // pool size for buffered archetypes

    // field editing table
    #define ARCH_MAX_FIELDS 64
    static c8  fieldNames[ARCH_MAX_FIELDS][128];
    static i32 fieldTypeIndex[ARCH_MAX_FIELDS]; // combo selection
    static u32 fieldCount                       = 0;
    static bool firstInit                       = true;

    if (firstInit)
    {
        memset(fieldNames, 0, sizeof(fieldNames));
        memset(fieldTypeIndex, 0, sizeof(fieldTypeIndex));
        firstInit = false;

        // No default rows: the auto Transform / Render (/ Body) fields cover drawing and physics.
        fieldCount = 0;
    }

    // built-in type list — maps to sizeof used by generateArchetypeFiles
    static const c8 *typeNames[]  = { "f32", "i32", "u32", "b8", "Vec2", "Vec3", "Vec4", "Mat4", "u64", "c8[256]", "TransformID", "RenderID", "BodyID" };
    static const u32 typeSizes[]  = { 4,      4,     4,     1,    8,      12,     16,     64,     8,     256,       4,             4,          4        };
    static const u32 typeCount    = sizeof(typeSizes) / sizeof(typeSizes[0]);

    // result message
    static c8  resultMsg[256] = "";

    ImGui::Begin("Archetypes");

    // ---- Registered Archetypes list ----
    ImGui::SeparatorText("Your archetypes");
    if (ImGui::SmallButton("Rescan project") && hubProjectDir[0] != '\0')
        scanProjectArchetypes(hubProjectDir);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Read the archetype headers in the project's src folder again.");

    if (g_archRegistry.count > 0)
    {
        for (u32 a = 0; a < g_archRegistry.count; a++)
        {
            ArchetypeFileEntry *entry = &g_archRegistry.entries[a];
            ImGui::PushID((int)a + 1000);

            ImGui::BulletText("%s  (%u fields%s%s%s%s)",
                entry->name,
                entry->layout.count,
                FLAG_CHECK(entry->flags, ARCH_SINGLE) ? ", single" : "",
                FLAG_CHECK(entry->flags, ARCH_PERSISTENT) ? ", persistent" : "",
                FLAG_CHECK(entry->flags, ARCH_BUFFERED) ? ", buffered" : "",
                FLAG_CHECK(entry->flags, ARCH_PHYSICS_BODY) ? ", physics" : "");

            ImGui::SameLine();
            if (ImGui::SmallButton("Remove"))
            {
                // Unassign this archetype from all scene entities that reference it.
                // Entities pointing at higher indices get their ID decremented to
                // keep the registry compact.
                if (archetypeIDs)
                {
                    for (u32 e = 0; e < entityCount; e++)
                    {
                        if (archetypeIDs[e] == a)
                            archetypeIDs[e] = (u32)-1;
                        else if (archetypeIDs[e] > a && archetypeIDs[e] != (u32)-1)
                            archetypeIDs[e]--;
                    }
                }

                // layout.fields points into g_scannedFields (static) — do not free()
                // Shift registry entries AND the parallel scanned-field arrays together
                // so layout.fields pointers remain valid after the shift.
                for (u32 r = a; r + 1 < g_archRegistry.count; r++)
                {
                    g_archRegistry.entries[r] = g_archRegistry.entries[r + 1];
                    memcpy(g_scannedFields[r],     g_scannedFields[r + 1],     sizeof(g_scannedFields[0]));
                    memcpy(g_scannedFieldNames[r], g_scannedFieldNames[r + 1], sizeof(g_scannedFieldNames[0]));
                    memcpy(g_scannedFieldTypes[r], g_scannedFieldTypes[r + 1], sizeof(g_scannedFieldTypes[0]));
                    // Fix layout.name (points into entry->name) and
                    // layout.fields (points into the static row) after the copy.
                    g_archRegistry.entries[r].layout.name   = g_archRegistry.entries[r].name;
                    g_archRegistry.entries[r].layout.fields = g_scannedFields[r];
                    for (u32 f = 0; f < g_archRegistry.entries[r].layout.count; f++)
                        g_scannedFields[r][f].name = g_scannedFieldNames[r][f];
                }
                u32 last = g_archRegistry.count - 1;
                memset(&g_archRegistry.entries[last], 0, sizeof(ArchetypeFileEntry));
                memset(g_scannedFields[last],     0, sizeof(g_scannedFields[0]));
                memset(g_scannedFieldNames[last], 0, sizeof(g_scannedFieldNames[0]));
                memset(g_scannedFieldTypes[last], 0, sizeof(g_scannedFieldTypes[0]));
                g_archRegistry.count--;

                remapSceneArchetypeIDsFromHashes();

                ImGui::PopID();
                break;  // iterator invalidated — exit the loop
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("Edit"))
            {
                // Load this archetype into the designer fields
                strncpy(archName, entry->name, sizeof(archName) - 1);
                archIsSingle      = FLAG_CHECK(entry->flags, ARCH_SINGLE)      != 0;
                archIsPersistent  = FLAG_CHECK(entry->flags, ARCH_PERSISTENT)  != 0;
                archIsBuffered    = FLAG_CHECK(entry->flags, ARCH_BUFFERED)     != 0;
                archIsPhysicsBody = FLAG_CHECK(entry->flags, ARCH_PHYSICS_BODY) != 0;
                archBufferSize    = entry->poolCapacity > 0 ? (i32)entry->poolCapacity : 100;
                b8 loadedLegacy   = false;
                b8 headerUnreadable = false;   // chunk struct did not parse: leave the designer empty

                // We need to re-parse the actual field data from the .c file
                // to populate fieldNames and fieldTypeIndex
                c8 srcPath[MAX_PATH_LENGTH];
                snprintf(srcPath, sizeof(srcPath), "%s/%s", hubProjectDir, entry->sourcePath);
                FILE *ef = fopen(srcPath, "r");
                if (ef)
                {
                    fseek(ef, 0, SEEK_END);
                    long esz = ftell(ef);
                    fseek(ef, 0, SEEK_SET);
                    if (esz > 0 && esz < 65536)
                    {
                        c8 *ebuf = (c8 *)malloc((u32)esz + 1);
                        fread(ebuf, 1, (u32)esz, ef);
                        ebuf[esz] = '\0';

                        // Parse field entries. Two formats supported:
                        //   Old: { "name", sizeof(Type) } entries in the .c file
                        //   New: FIELD(ENUM, "name", type, HOT|COLD) in the .h
                        //        file's NAME_FIELDS(FIELD) macro
                        u32 allFieldCount = 0;
                        c8  allFieldNames[ARCH_MAX_FIELDS + 3][128];
                        i32 allFieldTypeIdx[ARCH_MAX_FIELDS + 3];
                        memset(allFieldNames, 0, sizeof(allFieldNames));
                        memset(allFieldTypeIdx, 0, sizeof(allFieldTypeIdx));

                        // New format first — look for DEFINE_ARCHETYPE (C) or
                        // DRUID_ARCHETYPE_DEFINE (C++) in the source, then parse FIELD(...)
                        // or the chunk struct from the sibling .h file.
                        b8 parsedNewFormat = false;
                        if (strstr(ebuf, "DEFINE_ARCHETYPE(") != NULL ||
                            strstr(ebuf, "DRUID_ARCHETYPE_DEFINE(") != NULL)
                        {
                            c8 hPath[MAX_PATH_LENGTH] = {0};
                            strncpy(hPath, srcPath, MAX_PATH_LENGTH - 1);
                            u32 hLen = (u32)strlen(hPath);
                            if (hLen >= 4 && strcmp(hPath + hLen - 4, ".cpp") == 0)
                                strcpy(hPath + hLen - 4, ".h");
                            else if (hLen >= 2 && strcmp(hPath + hLen - 2, ".c") == 0)
                                strcpy(hPath + hLen - 2, ".h");

                            FILE *hf = fopen(hPath, "r");
                            if (hf)
                            {
                                fseek(hf, 0, SEEK_END);
                                long hsz = ftell(hf);
                                fseek(hf, 0, SEEK_SET);
                                if (hsz > 0 && hsz <= 65536)
                                {
                                    c8 *hbuf = (c8 *)malloc((u32)hsz + 1);
                                    fread(hbuf, 1, (u32)hsz, hf);
                                    hbuf[hsz] = '\0';

                                    // Build "<UPPER>_FIELDS(" token (matches generator)
                                    c8 upperName[MAX_SCENE_NAME * 2] = {0};
                                    for (u32 ci = 0; entry->name[ci]; ci++)
                                        upperName[ci] = (entry->name[ci] >= 'a' && entry->name[ci] <= 'z')
                                                         ? (c8)(entry->name[ci] - 32) : entry->name[ci];
                                    c8 macroToken[MAX_SCENE_NAME * 2 + 16] = {0};
                                    snprintf(macroToken, sizeof(macroToken), "%s_FIELDS(", upperName);

                                    const c8 *hScan = strstr(hbuf, macroToken);
                                    if (!hScan)
                                    {
                                        // No FIELDS macro: a C++ archetype, the chunk struct is the field list.
                                        HeaderField parsed[ARCH_HEADER_MAX_FIELDS];
                                        u32 parsedCount = 0;
                                        ChunkStructResult result = parseChunkStruct(hbuf, hPath, entry->name,
                                                                                    parsed, ARCH_HEADER_MAX_FIELDS, &parsedCount);
                                        if (result == CHUNK_STRUCT_NOT_FOUND)
                                            ERROR("%s: neither %s nor 'typedef struct %sChunk' found, so the "
                                                  "fields of '%s' cannot be read", hPath, macroToken, entry->name, entry->name);
                                        if (result != CHUNK_STRUCT_OK)
                                            headerUnreadable = true;     // the ERROR is already in the Console
                                        for (u32 pi = 0; pi < parsedCount && allFieldCount < ARCH_MAX_FIELDS + 3; pi++)
                                        {
                                            memcpy(allFieldNames[allFieldCount], parsed[pi].name, sizeof(allFieldNames[0]));
                                            allFieldTypeIdx[allFieldCount] = 0;
                                            for (u32 t = 0; t < typeCount; t++)
                                            {
                                                if (strcmp(parsed[pi].typeName, typeNames[t]) == 0)
                                                { allFieldTypeIdx[allFieldCount] = (i32)t; break; }
                                            }
                                            allFieldCount++;
                                        }
                                    }
                                    while (hScan && allFieldCount < ARCH_MAX_FIELDS + 3)
                                    {
                                        const c8 *fe = strstr(hScan, "FIELD(");
                                        if (!fe) break;
                                        fe += 6;
                                        const c8 *comma1 = strchr(fe, ',');
                                        if (!comma1) break;
                                        comma1++;
                                        while (*comma1 == ' ' || *comma1 == '\t') comma1++;
                                        if (*comma1 != '"') { hScan = comma1; continue; }
                                        const c8 *ns = comma1 + 1;
                                        const c8 *ne = strchr(ns, '"');
                                        if (!ne || (ne - ns) >= 128) { hScan = comma1 + 1; continue; }
                                        memcpy(allFieldNames[allFieldCount], ns, (u32)(ne - ns));

                                        // Type argument follows the next comma
                                        const c8 *comma2 = strchr(ne + 1, ',');
                                        allFieldTypeIdx[allFieldCount] = 0;
                                        if (comma2)
                                        {
                                            comma2++;
                                            while (*comma2 == ' ' || *comma2 == '\t') comma2++;
                                            const c8 *typeEnd = comma2;
                                            while (*typeEnd && *typeEnd != ',' && *typeEnd != ')'
                                                && *typeEnd != ' ' && *typeEnd != '\t'
                                                && *typeEnd != '\r' && *typeEnd != '\n' && *typeEnd != '\\')
                                                typeEnd++;
                                            c8 typeBuf[64] = {0};
                                            u32 tlen = (u32)(typeEnd - comma2);
                                            if (tlen > 0 && tlen < 64)
                                            {
                                                memcpy(typeBuf, comma2, tlen);
                                                for (u32 t = 0; t < typeCount; t++)
                                                {
                                                    if (strcmp(typeBuf, typeNames[t]) == 0)
                                                    { allFieldTypeIdx[allFieldCount] = (i32)t; break; }
                                                }
                                            }
                                        }

                                        allFieldCount++;
                                        hScan = ne + 1;
                                    }

                                    parsedNewFormat = (allFieldCount > 0);

                                    // If the header carries DRUID_FLAGS in the sentinel block,
                                    // reflect that immediately in the designer's checkboxes.
                                    // NOTE: ARCH_* are bit indices — must use FLAG_CHECK, not raw &
                                    const c8 *hfm_flag = strstr(hbuf, "// DRUID_FLAGS ");
                                    if (hfm_flag)
                                    {
                                        unsigned int pf = 0;
                                        if (sscanf(hfm_flag, "// DRUID_FLAGS %x", &pf) == 1)
                                        {
                                            archIsSingle      = FLAG_CHECK(pf, ARCH_SINGLE)              != 0;
                                            archIsPersistent  = FLAG_CHECK(pf, ARCH_PERSISTENT)          != 0;
                                            archIsBuffered    = FLAG_CHECK(pf, ARCH_BUFFERED)             != 0;
                                            archIsPhysicsBody = FLAG_CHECK(pf, ARCH_PHYSICS_BODY)        != 0;
                                        }
                                    }

                                    free(hbuf);
                                }
                                fclose(hf);
                            }
                        }

                        if (!parsedNewFormat)
                        {
                            const c8 *scan = strstr(ebuf, "_fields[] = {");
                            if (scan)
                            {
                                scan = strchr(scan, '{');
                                if (scan) scan++;

                                while (scan && allFieldCount < ARCH_MAX_FIELDS + 3)
                                {
                                    const c8 *e1b = strstr(scan, "{ \"");
                                    const c8 *e2b = strstr(scan, "{\"");
                                    const c8 *es  = NULL; u32 nsOff = 0;
                                    if (e1b && e2b) { es = (e1b < e2b) ? e1b : e2b; nsOff = (es == e1b) ? 3 : 2; }
                                    else if (e1b)   { es = e1b; nsOff = 3; }
                                    else if (e2b)   { es = e2b; nsOff = 2; }
                                    if (!es) break;
                                    const c8 *closeBr = strstr(scan, "};");
                                    if (closeBr && es > closeBr) break;

                                    const c8 *ns = es + nsOff;
                                    const c8 *ne = strchr(ns, '"');
                                    if (ne && (ne - ns) < 128)
                                        memcpy(allFieldNames[allFieldCount], ns, (u32)(ne - ns));

                                    const c8 *szOf = strstr(es, "sizeof(");
                                    if (szOf)
                                    {
                                        szOf += 7;
                                        const c8 *szEnd = strchr(szOf, ')');
                                        if (szEnd)
                                        {
                                            c8 typeBuf[64] = {0};
                                            u32 tlen = (u32)(szEnd - szOf);
                                            if (tlen < 64) memcpy(typeBuf, szOf, tlen);
                                            allFieldTypeIdx[allFieldCount] = 0;
                                            for (u32 t = 0; t < typeCount; t++)
                                            {
                                                if (strcmp(typeBuf, typeNames[t]) == 0)
                                                { allFieldTypeIdx[allFieldCount] = (i32)t; break; }
                                            }
                                        }
                                    }

                                    allFieldCount++;
                                    const c8 *entryEnd = strchr(es + 1, '}');
                                    scan = entryEnd ? entryEnd + 1 : nullptr;
                                }
                            }
                        }

                        // The designer only shows the user's own fields: drop the
                        // leading Alive (buffered), the auto store ids (Transform,
                        // Render, Body) and, for a header from before the stores, its
                        // legacy transform / ModelID / physics fields, so Regenerate
                        // converts it to the store layout.
                        b8 hasTransformField = false;
                        b8 hasBodyField      = false;
                        for (u32 j = 0; j < allFieldCount; j++)
                        {
                            if (strcmp(allFieldNames[j], "Transform") == 0) hasTransformField = true;
                            if (strcmp(allFieldNames[j], "Body") == 0)      hasBodyField = true;
                        }
                        loadedLegacy = !hasTransformField;

                        fieldCount = 0;
                        for (u32 j = 0; j < allFieldCount && fieldCount < ARCH_MAX_FIELDS; j++)
                        {
                            const c8 *n = allFieldNames[j];
                            if (j == 0 && strcmp(n, "Alive") == 0) continue;
                            if (strcmp(n, "Transform") == 0 || strcmp(n, "Render") == 0 || strcmp(n, "Body") == 0) continue;
                            if (loadedLegacy && isLegacyLayoutField(n)) continue;
                            memcpy(fieldNames[fieldCount], n, 128);
                            fieldTypeIndex[fieldCount] = allFieldTypeIdx[j];
                            fieldCount++;
                        }

                        // The Body field is the truth; the legacy "// isPhysicsBody"
                        // marker covers headers written before DRUID_FLAGS.
                        if (hasBodyField) archIsPhysicsBody = true;
                        if (!archIsPhysicsBody && hasArchetypeMarkerLine(ebuf, "isPhysicsBody"))
                            archIsPhysicsBody = true;

                        free(ebuf);
                    }
                    fclose(ef);
                    if (headerUnreadable)
                    {
                        // Clearing the name makes Regenerate refuse ("Click Edit first"), so an
                        // empty designer can never overwrite the header's real fields.
                        archName[0] = '\0';
                        fieldCount  = 0;
                        snprintf(resultMsg, sizeof(resultMsg), "Could not read the fields of %s from its header "
                                 "(see the Console). Fix the header, then click Edit again.", entry->name);
                    }
                    else if (loadedLegacy)
                        snprintf(resultMsg, sizeof(resultMsg), "Loaded %s: legacy layout. Regenerate converts it to "
                                 "Transform / Render%s. Its .c is kept and still uses the old fields: "
                                 "fix it, or delete it to get a new one.", entry->name, archIsPhysicsBody ? " / Body" : "");
                    else
                        snprintf(resultMsg, sizeof(resultMsg), "Loaded %s into designer.", entry->name);
                }
                else
                {
                    snprintf(resultMsg, sizeof(resultMsg), "Could not open %s for editing.", srcPath);
                }
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("Regenerate"))
            {
                if (strcmp(archName, entry->name) == 0)
                {
                    // Auto fields first, then the user's fields (same as Generate).
                    FieldInfo rFields[ARCH_MAX_FIELDS + ARCH_AUTO_FIELD_MAX];
                    const c8 *rTypes[ARCH_MAX_FIELDS + ARCH_AUTO_FIELD_MAX];
                    const u32 rgTfCount = buildAutoFields(archIsPhysicsBody, rFields, rTypes);
                    const u32 rgTotal = rgTfCount + fieldCount;
                    for (u32 i = 0; i < fieldCount; i++)
                    {
                        rFields[rgTfCount + i].name = fieldNames[i];
                        rFields[rgTfCount + i].size = typeSizes[fieldTypeIndex[i]];
                        rFields[rgTfCount + i].temperature = FIELD_TEMP_COLD;
                        rTypes[rgTfCount + i]       = typeNames[fieldTypeIndex[i]];
                    }
                    // Ensure header has a DRUID_GEN sentinel with complete block so Regenerate can update it.
                    {
                        c8 hPath[MAX_PATH_LENGTH];
                        snprintf(hPath, sizeof(hPath), "%s/src/%s.h", hubProjectDir, archName);
                        FILE *hf = fopen(hPath, "r");
                        if (hf)
                        {
                            fseek(hf, 0, SEEK_END);
                            long hsz = ftell(hf);
                            fseek(hf, 0, SEEK_SET);
                            if (hsz > 0 && hsz <= 65536)
                            {
                                c8 *hbuf = (c8 *)malloc((u32)hsz + 1);
                                if (hbuf)
                                {
                                    fread(hbuf, 1, (u32)hsz, hf);
                                    hbuf[hsz] = '\0';
                                    c8 beginTag[256];
                                    snprintf(beginTag, sizeof(beginTag), "// <DRUID_GEN_BEGIN %s>", archName);
                                    if (!strstr(hbuf, beginTag))
                                    {
                                        fclose(hf);
                                        hf = fopen(hPath, "a");
                                        if (hf)
                                        {
                                            c8 upperName[256];
                                            for (u32 i = 0; archName[i] != '\0' && i + 1 < sizeof(upperName); i++)
                                                upperName[i] = (c8)toupper((unsigned char)archName[i]);
                                            upperName[strlen(archName)] = '\0';

                                            u8 genFlags = 0;
                                            if (archIsSingle)      FLAG_SET(genFlags, ARCH_SINGLE);
                                            if (archIsPersistent)  FLAG_SET(genFlags, ARCH_PERSISTENT);
                                            if (archIsPhysicsBody) FLAG_SET(genFlags, ARCH_PHYSICS_BODY);
                                            if (archIsBuffered)    FLAG_SET(genFlags, ARCH_BUFFERED);

                                            fprintf(hf, "\n// <DRUID_GEN_BEGIN %s>\n", archName);
                                            fprintf(hf, "// DRUID_FLAGS 0x%02X\n", (unsigned int)genFlags);
                                            if (archIsBuffered) fprintf(hf, "// isBuffered\n");
                                            if (archIsSingle) fprintf(hf, "// isSingle\n");
                                            if (archIsPhysicsBody) fprintf(hf, "// isPhysicsBody\n");
                                            // Same capacity/flags lines generateArchetypeFiles writes (ecssystem.c buildGenBlock)
                                            fprintf(hf, "#define %s_CAPACITY %u\n", upperName,
                                                    (archIsBuffered && archBufferSize > 0) ? (u32)archBufferSize : (u32)ARCHETYPE_DEFAULT_CAPACITY);
                                            fprintf(hf, "#define %s_FLAGS 0x%02X\n", upperName, (unsigned int)genFlags);
                                            fprintf(hf, "\n#define %s_FIELDS(FIELD) \\\n", upperName);
                                            
                                            // Placeholder block for the generator to replace: Alive if buffered, then user fields
                                            if (archIsBuffered)
                                                fprintf(hf, "    FIELD(%s_ALIVE, \"Alive\", b8, COLD) \\\n", upperName);
                                            
                                            // User fields (from the designer)
                                            for (u32 i = 0; i < fieldCount; i++)
                                            {
                                                c8 snake[256], enumName[256];
                                                const c8 *fname = fieldNames[i];
                                                u32 si = 0;
                                                for (u32 j = 0; fname[j] != '\0' && si + 1 < sizeof(snake); j++)
                                                {
                                                    if (j > 0 && (unsigned char)fname[j] >= 'A' && (unsigned char)fname[j] <= 'Z')
                                                        snake[si++] = '_';
                                                    snake[si++] = (c8)toupper((unsigned char)fname[j]);
                                                }
                                                snake[si] = '\0';
                                                snprintf(enumName, sizeof(enumName), "%s_%s", upperName, snake);
                                                b8 isLast = (i == fieldCount - 1);
                                                fprintf(hf, "    FIELD(%s, \"%s\", %s, %s)%s\n",
                                                    enumName, fieldNames[i], typeNames[fieldTypeIndex[i]],
                                                    (typeSizes[fieldTypeIndex[i]] == sizeof(f32) || typeSizes[fieldTypeIndex[i]] == sizeof(Vec3) || typeSizes[fieldTypeIndex[i]] == sizeof(Vec4)) ? "HOT" : "COLD",
                                                    isLast ? "" : " \\");
                                            }

                                            fprintf(hf, "\nDECLARE_ARCHETYPE(%s, %s_FIELDS)\n", archName, upperName);
                                            fprintf(hf, "// <DRUID_GEN_END %s>\n", archName);
                                            fclose(hf);
                                        }
                                    }
                                    else
                                        fclose(hf);
                                    free(hbuf);
                                }
                                else
                                    fclose(hf);
                            }
                            else
                                fclose(hf);
                        }
                        else
                            fclose(hf);
                    }
                    if (generateArchetypeFiles(hubProjectDir, archName, rFields, rTypes, rgTotal, archIsSingle, archIsBuffered, (u32)archBufferSize, archIsPersistent, false))
                    {
                        // Update registry fields to match regenerated set (cap at 32 for UI)
                        u32 nextIdx = 0;
                        for (u32 i = 0; i < rgTotal && i < PREFAB_UI_MAX_FIELDS; i++)
                        {
                            strncpy(g_scannedFieldNames[a][i], rFields[i].name, EDITOR_FIELD_NAME_MAX - 1);
                            g_scannedFields[a][i].name = g_scannedFieldNames[a][i];
                            g_scannedFields[a][i].size = rFields[i].size;
                            g_scannedFields[a][i].temperature = rFields[i].temperature;
                            setScannedFieldType(a, i, rTypes[i]);
                            nextIdx++;
                        }
                        entry->layout.fields = g_scannedFields[a];
                        entry->layout.count  = nextIdx;
                        entry->flags = 0;
                        if (archIsSingle && !archIsBuffered) FLAG_SET(entry->flags, ARCH_SINGLE);
                        if (archIsPersistent)  FLAG_SET(entry->flags, ARCH_PERSISTENT);
                        if (archIsBuffered)    FLAG_SET(entry->flags, ARCH_BUFFERED);
                        if (archIsPhysicsBody) FLAG_SET(entry->flags, ARCH_PHYSICS_BODY);
                        entry->poolCapacity  = (u32)archBufferSize;
                        snprintf(resultMsg, sizeof(resultMsg), "Regenerated %s files.", archName);
                    }
                    else
                        snprintf(resultMsg, sizeof(resultMsg), "Failed to regenerate %s!", archName);
                }
                else
                {
                    snprintf(resultMsg, sizeof(resultMsg),
                             "Click Edit on '%s' first, then Regenerate.", entry->name);
                }
            }

            ImGui::PopID();
        }
    }
    else
    {
        ImGui::TextDisabled("None yet. Fill in the form below and press Generate.");
    }


    // ---- New / edit form ----
    ImGui::Spacing();
    ImGui::SeparatorText("New archetype");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##archName", "Name, for example Enemy", archName, sizeof(archName));

    // isBuffered locks out isSingle (buffered pools are always multi-entity)
    const bool singleLockedByBuffered = archIsBuffered;
    if (singleLockedByBuffered && archIsSingle)
        archIsSingle = false;

    static bool archUseCpp = false;
    const f32 secondColumnX = ImGui::GetContentRegionAvail().x * 0.5f;

    if (singleLockedByBuffered)
        ImGui::BeginDisabled();
    ImGui::Checkbox("Only one exists", &archIsSingle);
    if (singleLockedByBuffered)
        ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("isSingle. For things like the player.\nNot allowed together with Pooled.");

    ImGui::SameLine(secondColumnX);
    ImGui::Checkbox("Has physics", &archIsPhysicsBody);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("isPhysicsBody. Adds a Body field, so each entity gets a rigid body.");

    ImGui::Checkbox("Keep between scenes", &archIsPersistent);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("isPersistent. Entities survive a scene switch.");

    ImGui::SameLine(secondColumnX);
    if (ImGui::Checkbox("Pooled", &archIsBuffered) && archIsBuffered)
        archIsSingle = false;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("isBuffered. A fixed pool you spawn from at run time (bullets, enemies).\nAdds an Alive field.");

    ImGui::Checkbox("Write C++ (.cpp) instead of C", &archUseCpp);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Only matters the first time. An existing source file keeps its language.");

    if (archIsBuffered)
    {
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt("Pool size", &archBufferSize, 10, 1000);
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Fields");
    // The store ids are added for you (buildAutoFields).
    if (archIsPhysicsBody)
        ImGui::TextDisabled("Added for you: Transform, Render, Body");
    else
        ImGui::TextDisabled("Added for you: Transform, Render");
    ImGui::Text("Your fields (%u / %u)", fieldCount, (u32)ARCH_MAX_FIELDS);

    // field table
    if (ImGui::BeginTable("##fields", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
    {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed, 24.0f);
        ImGui::TableHeadersRow();

        u32 removeIdx = (u32)-1;
        for (u32 i = 0; i < fieldCount; i++)
        {
            ImGui::TableNextRow();
            ImGui::PushID((int)i);

            ImGui::TableSetColumnIndex(0);
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##fn", fieldNames[i], sizeof(fieldNames[i]));

            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##ft", &fieldTypeIndex[i], typeNames, (int)typeCount);

            ImGui::TableSetColumnIndex(2);
            if (ImGui::SmallButton("X"))
                removeIdx = i;

            ImGui::PopID();
        }
        ImGui::EndTable();

        // deferred remove to avoid iterator invalidation
        if (removeIdx != (u32)-1 && removeIdx < fieldCount)
        {
            for (u32 j = removeIdx; j < fieldCount - 1; j++)
            {
                memcpy(fieldNames[j], fieldNames[j + 1], sizeof(fieldNames[j]));
                fieldTypeIndex[j] = fieldTypeIndex[j + 1];
            }
            fieldCount--;
        }
    }

    if (fieldCount < ARCH_MAX_FIELDS)
    {
        if (ImGui::Button("+ Add Field"))
        {
            memset(fieldNames[fieldCount], 0, sizeof(fieldNames[fieldCount]));
            fieldTypeIndex[fieldCount] = 0;
            fieldCount++;
        }
    }

    ImGui::Separator();

    // Generate button — transform-only archetypes are valid (fieldCount may be 0)
    bool canGenerate = (archName[0] != '\0' && hubProjectDir[0] != '\0');
    if (!canGenerate) ImGui::BeginDisabled();

    if (ImGui::Button("Generate files"))
    {
        // Auto fields first, then the user's fields.
        FieldInfo allFields[ARCH_MAX_FIELDS + ARCH_AUTO_FIELD_MAX];
        const c8 *allTypes[ARCH_MAX_FIELDS + ARCH_AUTO_FIELD_MAX];
        const u32 tfCount = buildAutoFields(archIsPhysicsBody, allFields, allTypes);
        const u32 totalFields = tfCount + fieldCount;

        for (u32 i = 0; i < fieldCount; i++)
        {
            allFields[tfCount + i].name = fieldNames[i];
            allFields[tfCount + i].size = typeSizes[fieldTypeIndex[i]];
            allFields[tfCount + i].temperature = FIELD_TEMP_COLD;
            allTypes[tfCount + i]       = typeNames[fieldTypeIndex[i]];
        }

        // Ensure header has a DRUID_GEN sentinel with complete block so the generator can update it.
        {
            c8 hPath[MAX_PATH_LENGTH];
            snprintf(hPath, sizeof(hPath), "%s/src/%s.h", hubProjectDir, archName);
            FILE *hf = fopen(hPath, "r");
            if (hf)
            {
                fseek(hf, 0, SEEK_END);
                long hsz = ftell(hf);
                fseek(hf, 0, SEEK_SET);
                if (hsz > 0 && hsz <= 65536)
                {
                    c8 *hbuf = (c8 *)malloc((u32)hsz + 1);
                    if (hbuf)
                    {
                        fread(hbuf, 1, (u32)hsz, hf);
                        hbuf[hsz] = '\0';
                        c8 beginTag[256];
                        snprintf(beginTag, sizeof(beginTag), "// <DRUID_GEN_BEGIN %s>", archName);
                        if (!strstr(hbuf, beginTag))
                        {
                            fclose(hf);
                            hf = fopen(hPath, "a");
                            if (hf)
                            {
                                c8 upperName[256];
                                for (u32 i = 0; archName[i] != '\0' && i + 1 < sizeof(upperName); i++)
                                    upperName[i] = (c8)toupper((unsigned char)archName[i]);
                                upperName[strlen(archName)] = '\0';

                                u8 genFlags = 0;
                                if (archIsSingle) FLAG_SET(genFlags, ARCH_SINGLE);
                                if (archIsBuffered) FLAG_SET(genFlags, ARCH_BUFFERED);
                                if (archIsPhysicsBody) FLAG_SET(genFlags, ARCH_PHYSICS_BODY);

                                fprintf(hf, "\n// <DRUID_GEN_BEGIN %s>\n", archName);
                                fprintf(hf, "// DRUID_FLAGS 0x%02X\n", (unsigned int)genFlags);
                                if (archIsBuffered) fprintf(hf, "// isBuffered\n");
                                if (archIsSingle) fprintf(hf, "// isSingle\n");
                                if (archIsPhysicsBody) fprintf(hf, "// isPhysicsBody\n");
                                // Same capacity/flags lines generateArchetypeFiles writes (ecssystem.c buildGenBlock)
                                fprintf(hf, "#define %s_CAPACITY %u\n", upperName,
                                        (archIsBuffered && archBufferSize > 0) ? (u32)archBufferSize : (u32)ARCHETYPE_DEFAULT_CAPACITY);
                                fprintf(hf, "#define %s_FLAGS 0x%02X\n", upperName, (unsigned int)genFlags);
                                fprintf(hf, "\n#define %s_FIELDS(FIELD) \\\n", upperName);
                                
                                // Placeholder block for the generator to replace: Alive if buffered, then user fields
                                if (archIsBuffered)
                                    fprintf(hf, "    FIELD(%s_ALIVE, \"Alive\", b8, COLD) \\\n", upperName);
                                
                                // User fields (from the designer)
                                for (u32 i = 0; i < fieldCount; i++)
                                {
                                    c8 snake[256], enumName[256];
                                    const c8 *fname = fieldNames[i];
                                    u32 si = 0;
                                    for (u32 j = 0; fname[j] != '\0' && si + 1 < sizeof(snake); j++)
                                    {
                                        if (j > 0 && (unsigned char)fname[j] >= 'A' && (unsigned char)fname[j] <= 'Z')
                                            snake[si++] = '_';
                                        snake[si++] = (c8)toupper((unsigned char)fname[j]);
                                    }
                                    snake[si] = '\0';
                                    snprintf(enumName, sizeof(enumName), "%s_%s", upperName, snake);
                                    b8 isLast = (i == fieldCount - 1);
                                    fprintf(hf, "    FIELD(%s, \"%s\", %s, %s)%s\n",
                                        enumName, fieldNames[i], typeNames[fieldTypeIndex[i]],
                                        (typeSizes[fieldTypeIndex[i]] == sizeof(f32) || typeSizes[fieldTypeIndex[i]] == sizeof(Vec3) || typeSizes[fieldTypeIndex[i]] == sizeof(Vec4)) ? "HOT" : "COLD",
                                        isLast ? "" : " \\");
                                }

                                fprintf(hf, "\nDECLARE_ARCHETYPE(%s, %s_FIELDS)\n", archName, upperName);
                                fprintf(hf, "// <DRUID_GEN_END %s>\n", archName);
                                fclose(hf);
                            }
                        }
                        else
                            fclose(hf);
                        free(hbuf);
                    }
                    else
                        fclose(hf);
                }
                else
                    fclose(hf);
            }
            else
            {
                // Header doesn't exist; generator will create it.
            }
        }
        if (generateArchetypeFiles(hubProjectDir, archName, allFields, allTypes, totalFields, archIsSingle, archIsBuffered, (u32)archBufferSize, archIsPersistent, archUseCpp))
        {
            snprintf(resultMsg, sizeof(resultMsg), "Generated %s archetype files.", archName);

            // Register in the editor-side archetype registry
            if (g_archRegistry.count < MAX_ARCHETYPE_SYSTEMS)
            {
                u32 regIdx = g_archRegistry.count;
                for (u32 r = 0; r < g_archRegistry.count; r++)
                {
                    if (strcmp(g_archRegistry.entries[r].name, archName) == 0)
                    { regIdx = r; break; }
                }
                ArchetypeFileEntry *entry = &g_archRegistry.entries[regIdx];
                strncpy(entry->name, archName, MAX_SCENE_NAME - 1);
                snprintf(entry->headerPath, MAX_PATH_LENGTH, "src/%s.h", archName);
                snprintf(entry->sourcePath, MAX_PATH_LENGTH, "src/%s.%s", archName, archUseCpp ? "cpp" : "c");
                entry->flags = 0;
                if (archIsSingle && !archIsBuffered) FLAG_SET(entry->flags, ARCH_SINGLE);
                if (archIsPersistent)  FLAG_SET(entry->flags, ARCH_PERSISTENT);
                if (archIsBuffered)    FLAG_SET(entry->flags, ARCH_BUFFERED);
                if (archIsPhysicsBody) FLAG_SET(entry->flags, ARCH_PHYSICS_BODY);
                entry->poolCapacity  = (u32)archBufferSize;
                entry->layout.name  = entry->name;
                entry->layout.count = totalFields;
                // Copy user/prototype fields into the registry slot
                u32 nextIdx = 0;
                for (u32 i = 0; i < totalFields && i < PREFAB_UI_MAX_FIELDS; i++)
                {
                    strncpy(g_scannedFieldNames[regIdx][i], allFields[i].name, EDITOR_FIELD_NAME_MAX - 1);
                    g_scannedFields[regIdx][i].name = g_scannedFieldNames[regIdx][i];
                    g_scannedFields[regIdx][i].size = allFields[i].size;
                    g_scannedFields[regIdx][i].temperature = allFields[i].temperature;
                    setScannedFieldType(regIdx, i, allTypes[i]);
                    nextIdx++;
                }

                entry->layout.fields = g_scannedFields[regIdx];
                entry->layout.count = nextIdx;
                if (regIdx == g_archRegistry.count)
                    g_archRegistry.count++;
            }
        }
        else
            snprintf(resultMsg, sizeof(resultMsg), "Failed to generate archetype files!");
    }

    if (!canGenerate) ImGui::EndDisabled();

    if (resultMsg[0] != '\0')
    {
        ImGui::TextWrapped("%s", resultMsg);
    }

    // ---- Quick-create templates ----
    ImGui::Spacing();
    ImGui::SeparatorText("Ready-made");
    if (ImGui::Button("Create StaticObject") && hubProjectDir[0] != '\0')
    {
        // Check if StaticObject already has files. The scanner also registers a built-in
        // StaticObject with no files (headerPath ""), which must not block this button.
        b8 exists = false;
        for (u32 a = 0; a < g_archRegistry.count; a++)
            if (strcmp(g_archRegistry.entries[a].name, "StaticObject") == 0
                && g_archRegistry.entries[a].headerPath[0] != '\0')
            { exists = true; break; }

        if (exists)
        {
            snprintf(resultMsg, sizeof(resultMsg), "StaticObject archetype already exists.");
        }
        else
        {
            // Transform, Render, Body: drawn and given a body from the scene entity's
            // physics fields (static unless the entity says otherwise).
            FieldInfo soFields[ARCH_AUTO_FIELD_MAX];
            const c8 *soTypes[ARCH_AUTO_FIELD_MAX];
            u32 soCount = buildAutoFields(true, soFields, soTypes);

            if (generateArchetypeFiles(hubProjectDir, "StaticObject",
                    soFields, soTypes, soCount,
                    false, false, 0, false, false))
            {
                snprintf(resultMsg, sizeof(resultMsg), "Generated StaticObject archetype.");
                scanProjectArchetypes(hubProjectDir);
            }
            else
                snprintf(resultMsg, sizeof(resultMsg), "Failed to generate StaticObject archetype.");
        }
    }
    ImGui::TextWrapped("A solid object with no code: Transform, Render and Body. "
                       "Its collider comes from the scene entity.");

    // ---- Hot / Cold Field Separation ----
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Advanced: hot / cold field split"))
    {
        // State persists across frames
        static i32  hcSelectedArch = -1;  // index into g_archRegistry
        // Per-field hot/cold flags — true = hot, false = cold
        // Indexed by [archIdx][fieldIdx], supports up to 32 archetypes × 32 fields
        static bool hcIsHot[MAX_ARCHETYPE_SYSTEMS][PREFAB_UI_MAX_FIELDS];
        static bool hcInitDone[MAX_ARCHETYPE_SYSTEMS];

        const u32 CACHE_LINE = 64u; // bytes

        // Archetype selector combo
        ImGui::SetNextItemWidth(220.0f);
        const c8 *previewName = (hcSelectedArch >= 0 && hcSelectedArch < (i32)g_archRegistry.count)
                                ? g_archRegistry.entries[hcSelectedArch].name
                                : "(select archetype)";
        if (ImGui::BeginCombo("Archetype##hc", previewName))
        {
            for (u32 a = 0; a < g_archRegistry.count; a++)
            {
                bool sel = (hcSelectedArch == (i32)a);
                if (ImGui::Selectable(g_archRegistry.entries[a].name, sel))
                {
                    hcSelectedArch = (i32)a;
                    // Default: first 3 fields (the store ids) are hot, rest cold
                    if (!hcInitDone[a] && g_archRegistry.entries[a].layout.count > 0)
                    {
                        for (u32 f = 0; f < g_archRegistry.entries[a].layout.count && f < PREFAB_UI_MAX_FIELDS; f++)
                            hcIsHot[a][f] = (f < 3); // store ids hot by default
                        hcInitDone[a] = true;
                    }
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        if (hcSelectedArch < 0 || hcSelectedArch >= (i32)g_archRegistry.count)
        {
            ImGui::TextDisabled("Select a registered archetype to analyse its hot/cold split.");
        }
        else
        {
            ArchetypeFileEntry *ae = &g_archRegistry.entries[hcSelectedArch];
            const u32 nFields = ae->layout.count < PREFAB_UI_MAX_FIELDS ? ae->layout.count : PREFAB_UI_MAX_FIELDS;

            // Initialise defaults on first view of this archetype
            if (!hcInitDone[hcSelectedArch])
            {
                for (u32 f = 0; f < nFields; f++)
                    hcIsHot[hcSelectedArch][f] = (f < 3);
                hcInitDone[hcSelectedArch] = true;
            }

            // Field table with Hot/Cold radio toggles
            ImGui::Text("Tag each field as Hot (accessed every frame) or Cold (rarely accessed):");

            if (ImGui::BeginTable("##hcfields", 4,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("Field",  ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Size",   ImGuiTableColumnFlags_WidthFixed, 48.0f);
                ImGui::TableSetupColumn("Hot",    ImGuiTableColumnFlags_WidthFixed, 40.0f);
                ImGui::TableSetupColumn("Cold",   ImGuiTableColumnFlags_WidthFixed, 40.0f);
                ImGui::TableHeadersRow();

                for (u32 f = 0; f < nFields; f++)
                {
                    ImGui::TableNextRow();
                    ImGui::PushID((int)f + 5000);

                    const c8 *fname = ae->layout.fields ? ae->layout.fields[f].name : "?";
                    u32 fsize = ae->layout.fields ? ae->layout.fields[f].size : 0;

                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(fname ? fname : "?");

                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%ub", fsize);

                    bool *isHot = &hcIsHot[hcSelectedArch][f];

                    ImGui::TableSetColumnIndex(2);
                    bool hotVal = *isHot;
                    if (ImGui::RadioButton("##hot", hotVal))
                        *isHot = true;

                    ImGui::TableSetColumnIndex(3);
                    bool coldVal = !(*isHot);
                    if (ImGui::RadioButton("##cold", coldVal))
                        *isHot = false;

                    ImGui::PopID();
                }
                ImGui::EndTable();
            }

            ImGui::Separator();

            // Compute hot / cold sizes
            u32 hotBytes = 0, coldBytes = 0;
            for (u32 f = 0; f < nFields; f++)
            {
                u32 sz = ae->layout.fields ? ae->layout.fields[f].size : 0;
                if (hcIsHot[hcSelectedArch][f])
                    hotBytes += sz;
                else
                    coldBytes += sz;
            }
            u32 totalBytes = hotBytes + coldBytes;

            // Cache line analysis
            u32 hotCacheLines  = (hotBytes  + CACHE_LINE - 1) / CACHE_LINE;
            u32 coldCacheLines = (coldBytes + CACHE_LINE - 1) / CACHE_LINE;
            u32 mixedCacheLines = (totalBytes + CACHE_LINE - 1) / CACHE_LINE;

            // Memory layout summary
            ImGui::Text("Memory Layout (per entity)");

            // Hot strip
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18f, 0.55f, 0.18f, 0.35f));
            ImGui::BeginChild("##hotblock", ImVec2(-1.0f, 28.0f), true);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
            ImGui::Text("  HOT   %u bytes  →  %u cache line%s",
                        hotBytes, hotCacheLines, hotCacheLines == 1 ? "" : "s");
            ImGui::EndChild();
            ImGui::PopStyleColor();

            // Cold strip
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18f, 0.35f, 0.65f, 0.35f));
            ImGui::BeginChild("##coldblock", ImVec2(-1.0f, 28.0f), true);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
            ImGui::Text("  COLD  %u bytes  →  %u cache line%s",
                        coldBytes, coldCacheLines, coldCacheLines == 1 ? "" : "s");
            ImGui::EndChild();
            ImGui::PopStyleColor();

            ImGui::Spacing();

            // Savings stat
            if (mixedCacheLines > 0)
            {
                ImGui::Text("Mixed layout (no split): %u cache lines per entity", mixedCacheLines);
                ImGui::Text("Hot-only iteration:       %u cache lines per entity  (%.0f%% fewer loads)",
                            hotCacheLines,
                            100.0f * (1.0f - (f32)hotCacheLines / (f32)mixedCacheLines));
            }

            ImGui::Spacing();

            // Batch size hint (how many entities fit in L1 data cache, typically 32 KB)
            const u32 L1_BYTES = 32768u;
            u32 hotBatch  = (hotBytes  > 0) ? (L1_BYTES / hotBytes)  : 0;
            u32 mixedBatch = (totalBytes > 0) ? (L1_BYTES / totalBytes) : 0;
            ImGui::TextDisabled("L1 cache (32 KB): fits ~%u entities hot-only vs ~%u entities mixed",
                                hotBatch, mixedBatch);

            ImGui::Spacing();
            ImGui::TextDisabled("To implement the split: define two archetypes (e.g. %sHot / %sCold)",
                                ae->name, ae->name);
            ImGui::TextDisabled("sharing the same entity index. Hot archetype holds per-frame fields;");
            ImGui::TextDisabled("cold holds model IDs, textures, and other rarely-touched data.");
        }
    }

    ImGui::End();
    #undef ARCH_MAX_FIELDS
}

// --------------------------------------------------------------------------
// In-editor prefab binary loader

struct EditorPrefabData
{
    c8  prefabName[MAX_SCENE_NAME];
    c8  archName[MAX_SCENE_NAME];
    u32 fieldCount;
    c8  fieldNames[PREFAB_UI_MAX_FIELDS][PREFAB_FIELD_NAME_MAX];
    u32 fieldSizes[PREFAB_UI_MAX_FIELDS];
    u8  fieldData[PREFAB_UI_MAX_FIELDS][PREFAB_UI_FIELD_DATA];
};

// Parse a .prefab binary file into EditorPrefabData. Returns false on error.
static bool loadPrefabForEditor(const c8 *path, EditorPrefabData *out)
{
    if (!path || !out) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;

    u32 magic = 0, version = 0;
    bool ok = (fread(&magic,   sizeof(u32), 1, f) == 1 && magic   == PREFAB_MAGIC &&
               fread(&version, sizeof(u32), 1, f) == 1 && version == PREFAB_VERSION);
    if (!ok) { fclose(f); return false; }

    memset(out, 0, sizeof(EditorPrefabData));
    if (fread(out->prefabName, 1, MAX_SCENE_NAME, f) != MAX_SCENE_NAME ||
        fread(out->archName,   1, MAX_SCENE_NAME, f) != MAX_SCENE_NAME)
    { fclose(f); return false; }

    u32 fc = 0;
    if (fread(&fc, sizeof(u32), 1, f) != 1 || fc > PREFAB_UI_MAX_FIELDS)
    { fclose(f); return false; }
    out->fieldCount = fc;

    for (u32 i = 0; i < fc; i++)
    {
        if (fread(out->fieldNames[i], 1, PREFAB_FIELD_NAME_MAX, f) != PREFAB_FIELD_NAME_MAX)
        { fclose(f); return false; }
        u32 fsz = 0;
        if (fread(&fsz, sizeof(u32), 1, f) != 1) { fclose(f); return false; }
        out->fieldSizes[i] = fsz < PREFAB_UI_FIELD_DATA ? fsz : PREFAB_UI_FIELD_DATA;
        if (fread(out->fieldData[i], 1, fsz, f) != fsz) { fclose(f); return false; }
    }
    fclose(f);
    return true;
}

// --------------------------------------------------------------------------
// One editable widget for a value of an archetype field type: the prefab editor, the
// Inspector's "Data" section (saved values) and its "Data (live)" section (the running row)
// all use this. `type` is the C type from the archetype header ("f32", "Vec3", "c8[256]").
// A type it has no widget for (Mat4, the id types), an unknown type, or a size that does not
// match the type is shown read-only: guessing from the size alone would show a u32 as a float.
// Draws one widget with the id "##v"; draw the row label first. Returns true when it changed.
static const f32 VALUE_DRAG_SPEED = 0.01f;

static b8 drawTypedValueWidget(const c8 *type, void *data, u32 size)
{
    if (!type) type = "";
    u32 typeSize = headerTypeSize(type);
    if (typeSize == 0 || typeSize != size)
    {
        ImGui::TextDisabled("%s, %u bytes (read only)", type[0] != '\0' ? type : "unknown type", size);
        return false;
    }

    if (strcmp(type, "f32") == 0) return ImGui::DragFloat("##v", (f32 *)data, VALUE_DRAG_SPEED);
    if (strcmp(type, "i32") == 0) return ImGui::DragScalar("##v", ImGuiDataType_S32, data, 1.0f);
    if (strcmp(type, "u32") == 0) return ImGui::DragScalar("##v", ImGuiDataType_U32, data, 1.0f);
    if (strcmp(type, "u64") == 0) return ImGui::DragScalar("##v", ImGuiDataType_U64, data, 1.0f);
    if (strcmp(type, "Vec2") == 0) return ImGui::DragFloat2("##v", (f32 *)data, VALUE_DRAG_SPEED);
    if (strcmp(type, "Vec3") == 0) return ImGui::DragFloat3("##v", (f32 *)data, VALUE_DRAG_SPEED);
    if (strcmp(type, "Vec4") == 0) return ImGui::DragFloat4("##v", (f32 *)data, VALUE_DRAG_SPEED);
    if (strcmp(type, "b8") == 0)
    {
        bool checked = *(b8 *)data != 0;
        if (!ImGui::Checkbox("##v", &checked)) return false;
        *(b8 *)data = (b8)checked;
        return true;
    }
    if (strncmp(type, "c8[", 3) == 0)
    {
        // A text field from a file or a game may have no terminator; InputText needs one.
        ((c8 *)data)[size - 1] = '\0';
        return ImGui::InputText("##v", (c8 *)data, (size_t)size);
    }

    ImGui::TextDisabled("%s (read only)", type);
    return false;
}

// The C type of one of an archetype's fields, by field name ("" when not known).
static const c8 *archetypeFieldType(u32 archID, const c8 *fieldName)
{
    if (archID >= g_archRegistry.count || !fieldName) return "";
    const ArchetypeFileEntry *entry = &g_archRegistry.entries[archID];
    if (!entry->layout.fields) return "";
    for (u32 f = 0; f < entry->layout.count && f < PREFAB_UI_MAX_FIELDS; f++)
    {
        const c8 *name = entry->layout.fields[f].name;
        if (name && strcmp(name, fieldName) == 0) return g_scannedFieldTypes[archID][f];
    }
    return "";
}

// Helper: find field index by display name in archetype layout
static i32 pfFindField(ArchetypeFileEntry *ae, const c8 *name)
{
    if (!ae || !ae->layout.fields) return -1;
    u32 nf = ae->layout.count < PREFAB_UI_MAX_FIELDS ? ae->layout.count : PREFAB_UI_MAX_FIELDS;
    for (u32 f = 0; f < nf; f++)
        if (ae->layout.fields[f].name && strcmp(ae->layout.fields[f].name, name) == 0)
            return (i32)f;
    return -1;
}

enum PfUIState { PFUI_ARCH_SELECT, PFUI_PREFAB_LIST, PFUI_PREFAB_EDIT };

static void drawPrefabsWindow()
{
    static PfUIState s_state      = PFUI_ARCH_SELECT;
    static i32       s_selArch    = -1;
    static c8        s_prefabName[128]  = "";
    static c8        s_editingFile[MAX_PATH_LENGTH] = "";  // empty = new prefab
    static u8        s_fieldData[PREFAB_UI_MAX_FIELDS][PREFAB_UI_FIELD_DATA];
    static bool      s_firstInit  = true;
    static c8        s_resultMsg[256] = "";
    static f32       s_previewYaw   = 0.5f;
    static f32       s_previewPitch = 0.3f;
    static f32       s_previewZoom  = 1.0f;  // Camera distance multiplier
    // Euler angles (degrees) maintained alongside the Rotation quaternion field
    static Vec3      s_eulerDeg = {0, 0, 0};
    static i32       s_lastArchForEuler = -1;
    // 0 = None, 1 = Sphere, 2 = Box
    static i32       s_colliderShape = 0;

    if (s_firstInit)
    {
        memset(s_fieldData, 0, sizeof(s_fieldData));
        s_firstInit = false;
    }

    ImGui::Begin("Prefabs");

    if (hubProjectDir[0] == '\0')
    {
        ImGui::TextDisabled("Open a project first.");
        ImGui::End();
        return;
    }

    // =========================================================================
    // STATE: ARCH_SELECT — show all archetypes as a clickable list
    // =========================================================================
    if (s_state == PFUI_ARCH_SELECT)
    {
        ImGui::Text("Select Archetype");
        ImGui::Separator();

        if (g_archRegistry.count == 0)
        {
            ImGui::TextDisabled("No archetypes registered. Generate one in the Archetypes panel first.");
        }
        else
        {
            for (u32 a = 0; a < g_archRegistry.count; a++)
            {
                ArchetypeFileEntry *ae = &g_archRegistry.entries[a];
                ImGui::PushID((int)a);

                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.15f, 0.18f, 0.22f, 1.0f));
                c8 childId[64]; snprintf(childId, sizeof(childId), "##arch%u", a);
                ImGui::BeginChild(childId, ImVec2(-1, 52), true);

                ImGui::Text("%s", ae->name);
                ImGui::SameLine();
                ImGui::TextDisabled("  %u fields%s%s%s",
                    ae->layout.count,
                    FLAG_CHECK(ae->flags, ARCH_SINGLE)      ? "  single"   : "",
                    FLAG_CHECK(ae->flags, ARCH_PHYSICS_BODY) ? "  physics"  : "",
                    FLAG_CHECK(ae->flags, ARCH_BUFFERED)     ? "  buffered" : "");
                if (ImGui::SmallButton("Open Prefabs"))
                {
                    s_selArch = (i32)a;
                    s_state   = PFUI_PREFAB_LIST;
                    s_resultMsg[0] = '\0';
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
                ImGui::Spacing();
            }
        }
        ImGui::End();
        return;
    }

    // =========================================================================
    // STATE: PREFAB_LIST — prefabs for the selected archetype
    // =========================================================================
    if (s_state == PFUI_PREFAB_LIST)
    {
        ArchetypeFileEntry *ae = (s_selArch >= 0 && s_selArch < (i32)g_archRegistry.count)
                               ? &g_archRegistry.entries[s_selArch] : nullptr;
        if (!ae) { s_state = PFUI_ARCH_SELECT; ImGui::End(); return; }

        if (ImGui::SmallButton("< Back")) { s_state = PFUI_ARCH_SELECT; ImGui::End(); return; }
        ImGui::SameLine();
        ImGui::Text("%s  Prefabs", ae->name);
        ImGui::Separator();

        // List .prefab files matching this archetype
        c8 prefabDir[MAX_PATH_LENGTH];
        snprintf(prefabDir, sizeof(prefabDir), "%s/prefabs", hubProjectDir);
        u32 fileCount = 0;
        c8 **files = listFilesInDirectory(prefabDir, &fileCount);
        bool hasAny = false;
        static c8 s_pendingDelete[MAX_PATH_LENGTH] = "";

        if (files)
        {
            for (u32 i = 0; i < fileCount; i++)
            {
                const c8 *fp = files[i];
                u32 flen = (u32)strlen(fp);
                if (flen <= 7 || strcmp(fp + flen - 7, ".prefab") != 0)
                { free(files[i]); continue; }

                // Peek at archName without fully loading
                EditorPrefabData pd;
                if (!loadPrefabForEditor(fp, &pd) ||
                    strcmp(pd.archName, ae->name) != 0)
                { free(files[i]); continue; }

                hasAny = true;
                ImGui::PushID((int)(i + 8000));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.14f, 0.17f, 0.21f, 1.0f));
                c8 cid[64]; snprintf(cid, sizeof(cid), "##pf%u", i);
                ImGui::BeginChild(cid, ImVec2(-1, 44), true);

                ImGui::Text("%s", pd.prefabName);
                ImGui::SameLine();
                ImGui::TextDisabled("  %u fields", pd.fieldCount);
                ImGui::SameLine(ImGui::GetContentRegionAvail().x - 90);
                if (ImGui::SmallButton("Edit"))
                {
                    // Load into editor state
                    strncpy(s_prefabName, pd.prefabName, sizeof(s_prefabName) - 1);
                    strncpy(s_editingFile, fp, MAX_PATH_LENGTH - 1);
                    memset(s_fieldData, 0, sizeof(s_fieldData));
                    u32 nf = ae->layout.count < PREFAB_UI_MAX_FIELDS ? ae->layout.count : PREFAB_UI_MAX_FIELDS;
                    for (u32 f = 0; f < nf; f++)
                    {
                        const c8 *fn = ae->layout.fields ? ae->layout.fields[f].name : nullptr;
                        if (!fn) continue;
                        for (u32 p = 0; p < pd.fieldCount; p++)
                        {
                            if (strcmp(pd.fieldNames[p], fn) == 0)
                            {
                                u32 cp = pd.fieldSizes[p] < PREFAB_UI_FIELD_DATA ? pd.fieldSizes[p] : PREFAB_UI_FIELD_DATA;
                                memcpy(s_fieldData[f], pd.fieldData[p], cp);
                                break;
                            }
                        }
                    }
                    // Sync euler from stored Rotation quaternion
                    i32 rotF = pfFindField(ae, "Rotation");
                    if (rotF >= 0)
                    {
                        Vec3 eu = eulerFromQuat(*(Vec4*)s_fieldData[rotF]);
                        s_eulerDeg = {degrees(eu.x), degrees(eu.y), degrees(eu.z)};
                    }
                    s_lastArchForEuler = s_selArch;
                    // Infer collider shape from stored field data
                    {
                        i32 srF2 = pfFindField(ae, "SphereRadius");
                        i32 hxF2 = pfFindField(ae, "ColliderHalfX");
                        f32 sr2  = (srF2 >= 0) ? *(f32*)s_fieldData[srF2] : 0.0f;
                        f32 hx2  = (hxF2 >= 0) ? *(f32*)s_fieldData[hxF2] : 0.0f;
                        s_colliderShape = (sr2 > 0.0f) ? 1 : (hx2 > 0.0f ? 2 : 0);
                    }
                    s_previewYaw = 0.5f; s_previewPitch = 0.3f; s_previewZoom = 1.0f;
                    s_state = PFUI_PREFAB_EDIT;
                    s_resultMsg[0] = '\0';
                }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.12f, 0.12f, 1.0f));
                if (ImGui::SmallButton("Del"))
                    strncpy(s_pendingDelete, fp, MAX_PATH_LENGTH - 1);
                ImGui::PopStyleColor();

                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
                ImGui::Spacing();
                free(files[i]);
            }
            free(files);
        }

        if (s_pendingDelete[0] != '\0')
        {
            remove(s_pendingDelete);
            snprintf(s_resultMsg, sizeof(s_resultMsg), "Deleted prefab.");
            s_pendingDelete[0] = '\0';
        }

        if (!hasAny) ImGui::TextDisabled("No prefabs for %s yet.", ae->name);

        ImGui::Spacing();
        if (ImGui::Button("+ Add Prefab"))
        {
            memset(s_fieldData, 0, sizeof(s_fieldData));
            s_prefabName[0]   = '\0';
            s_editingFile[0]  = '\0';
            // Init Scale to {1,1,1} if present
            i32 scF = pfFindField(ae, "Scale");
            if (scF >= 0 && ae->layout.fields[scF].size == 12)
                *(Vec3*)s_fieldData[scF] = {1.0f, 1.0f, 1.0f};
            i32 scF1 = pfFindField(ae, "Scale");
            if (scF1 >= 0 && ae->layout.fields[scF1].size == 4)
                *(f32*)s_fieldData[scF1] = 1.0f;
            // Init Rotation to identity
            i32 rotF = pfFindField(ae, "Rotation");
            if (rotF >= 0) *(Vec4*)s_fieldData[rotF] = quatIdentity();
            s_eulerDeg = {0, 0, 0};
            s_lastArchForEuler = s_selArch;
            s_colliderShape = 0;
            s_previewYaw = 0.5f; s_previewPitch = 0.3f; s_previewZoom = 1.0f;
            s_state = PFUI_PREFAB_EDIT;
            s_resultMsg[0] = '\0';
        }

        if (s_resultMsg[0] != '\0')
        {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", s_resultMsg);
        }
        ImGui::End();
        return;
    }

    // =========================================================================
    // STATE: PREFAB_EDIT — full prefab editor with 3D preview
    // =========================================================================
    {
        ArchetypeFileEntry *ae = (s_selArch >= 0 && s_selArch < (i32)g_archRegistry.count)
                               ? &g_archRegistry.entries[s_selArch] : nullptr;
        if (!ae) { s_state = PFUI_ARCH_SELECT; ImGui::End(); return; }
        u32 nf = ae->layout.count < PREFAB_UI_MAX_FIELDS ? ae->layout.count : PREFAB_UI_MAX_FIELDS;

        // Back / title row
        if (ImGui::SmallButton("< Back"))
        {
            s_state = PFUI_PREFAB_LIST;
            s_resultMsg[0] = '\0';
            ImGui::End();
            return;
        }
        ImGui::SameLine();
        ImGui::Text("%s  /  %s",
            ae->name,
            s_prefabName[0] ? s_prefabName : "(new prefab)");
        ImGui::Separator();

        // Read ModelID and Scale for preview
        u32  previewModelID = (u32)-1;
        Vec3 previewScale   = {1.0f, 1.0f, 1.0f};
        i32  modelF  = pfFindField(ae, "ModelID");
        i32  scaleF  = pfFindField(ae, "Scale");
        i32  scaleF1 = (scaleF >= 0 && ae->layout.fields[scaleF].size == 4) ? scaleF : -1;
        if (scaleF >= 0 && ae->layout.fields[scaleF].size == 4)  scaleF = -1; // vec3 only
        if (scaleF >= 0)  previewScale   = *(Vec3*)s_fieldData[scaleF];
        if (scaleF1 >= 0) previewScale   = {*(f32*)s_fieldData[scaleF1], *(f32*)s_fieldData[scaleF1], *(f32*)s_fieldData[scaleF1]};
        if (modelF >= 0 && ae->layout.fields[modelF].size == 4)
            previewModelID = *(u32*)s_fieldData[modelF];

        // ---- Left column: 3D preview (scales with available space) ----
        ImVec2 available = ImGui::GetContentRegionAvail();
        // Square preview: 40% of width, capped by available height minus hint text
        float previewSz = fmaxf(available.x * 0.40f, 220.0f);
        previewSz = fminf(previewSz, available.y - 40.0f);   // leave room for hint text
        previewSz = fmaxf(previewSz, 180.0f);
        float panelWidth = available.x;
        bool  hasSplit   = (panelWidth > previewSz + 220.0f);

        if (hasSplit)
        {
            ImGui::BeginChild("##pfpreviewcol", ImVec2(previewSz, -1), false);
        }

        // Render into FBO and display
        renderPrefabPreview(previewModelID, previewScale, s_previewYaw, s_previewPitch,
                           s_previewZoom, &ae->layout, s_fieldData, s_colliderShape);

        if (g_modelPreviewOutputFBO.fbo != 0)
        {
            // Display preview as square image scaled to calculated size
            ImGui::Image(
                (ImTextureID)(u64)g_modelPreviewOutputFBO.texture,
                ImVec2(previewSz, previewSz),
                ImVec2(0, 1), ImVec2(1, 0));
            if (ImGui::IsItemHovered() && ImGui::IsMouseDragging(0))
            {
                ImVec2 delta = ImGui::GetIO().MouseDelta;
                s_previewYaw   += delta.x * 0.012f;
                s_previewPitch += delta.y * 0.012f;
            }
            if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0.0f)
            {
                f32 wheel = ImGui::GetIO().MouseWheel;
                f32 stepMag = (s_previewZoom > 1.0f) ? 0.5f : (s_previewZoom > 0.01f) ? 0.05f : 0.001f;
                s_previewZoom += wheel * -stepMag;
                s_previewZoom = clamp(s_previewZoom, 0.001f, 10.0f);
            }
            ImGui::TextDisabled("Drag to orbit, Scroll to zoom");
        }
        else
        {
            ImGui::TextDisabled("(preview unavailable)");
        }

        if (hasSplit)
        {
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("##pffields", ImVec2(0, -1), false);
        }

        // ---- Right column: field editor sections ----
        ImGui::SetNextItemWidth(200.0f);
        ImGui::InputText("Name##pfn", s_prefabName, sizeof(s_prefabName));
        ImGui::Spacing();

        // Helpers: field categorisation
        auto isTransform = [](const c8 *n) {
            return strcmp(n,"PositionX")==0 || strcmp(n,"PositionY")==0 || strcmp(n,"PositionZ")==0 ||
                   strcmp(n,"Rotation")==0  || strcmp(n,"Scale")==0;
        };
        auto isPhysics = [](const c8 *n) {
            return strcmp(n,"PhysicsBodyType")==0 || strcmp(n,"Mass")==0 || strcmp(n,"InvMass")==0 ||
                   strcmp(n,"Restitution")==0 || strcmp(n,"LinearDamping")==0 ||
                   strcmp(n,"SphereRadius")==0 ||
                   strcmp(n,"ColliderHalfX")==0 || strcmp(n,"ColliderHalfY")==0 || strcmp(n,"ColliderHalfZ")==0 ||
                   strcmp(n,"ColliderOffsetX")==0 || strcmp(n,"ColliderOffsetY")==0 || strcmp(n,"ColliderOffsetZ")==0 ||
                   strcmp(n,"LinearVelocityX")==0 || strcmp(n,"LinearVelocityY")==0 || strcmp(n,"LinearVelocityZ")==0 ||
                   strcmp(n,"ForceX")==0 || strcmp(n,"ForceY")==0 || strcmp(n,"ForceZ")==0;
        };
        auto isRender = [](const c8 *n) { return strcmp(n,"ModelID")==0; };
        // Store ids (Transform / Render / Body) are handed out at spawn and mean nothing
        // in a prefab file: never shown, edited or saved. Store-based prefabs are slice 3.
        auto isStoreId = [](const c8 *n) {
            return strcmp(n,"Transform")==0 || strcmp(n,"Render")==0 || strcmp(n,"Body")==0;
        };

        // ---- Transform section ----
        if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
        {
            i32 pxF = pfFindField(ae, "PositionX");
            i32 pyF = pfFindField(ae, "PositionY");
            i32 pzF = pfFindField(ae, "PositionZ");
            if (pxF >= 0 && pyF >= 0 && pzF >= 0)
            {
                f32 pos[3] = {*(f32*)s_fieldData[pxF], *(f32*)s_fieldData[pyF], *(f32*)s_fieldData[pzF]};
                if (ImGui::DragFloat3("Position", pos, 0.01f))
                {
                    *(f32*)s_fieldData[pxF] = pos[0];
                    *(f32*)s_fieldData[pyF] = pos[1];
                    *(f32*)s_fieldData[pzF] = pos[2];
                }
            }
            i32 rotF = pfFindField(ae, "Rotation");
            if (rotF >= 0 && ae->layout.fields[rotF].size == 16)
            {
                if (s_lastArchForEuler != s_selArch)
                {
                    Vec3 eu = eulerFromQuat(*(Vec4*)s_fieldData[rotF]);
                    s_eulerDeg = {degrees(eu.x), degrees(eu.y), degrees(eu.z)};
                    s_lastArchForEuler = s_selArch;
                }
                if (ImGui::DragFloat3("Rotation##euler", (f32*)&s_eulerDeg, 0.5f))
                {
                    Vec3 rad = {radians(s_eulerDeg.x), radians(s_eulerDeg.y), radians(s_eulerDeg.z)};
                    *(Vec4*)s_fieldData[rotF] = quatFromEuler(rad);
                }
            }
            if (scaleF >= 0)
                ImGui::DragFloat3("Scale", (f32*)s_fieldData[scaleF], 0.005f);
            if (scaleF1 >= 0)
                ImGui::DragFloat("Scale##f", (f32*)s_fieldData[scaleF1], 0.005f);
        }

        // ---- Rendering section ----
        if (ImGui::CollapsingHeader("Rendering", ImGuiTreeNodeFlags_DefaultOpen))
        {
            if (modelF >= 0 && resources)
            {
                u32 mid = *(u32*)s_fieldData[modelF];
                const c8 *preview = (mid == (u32)-1) ? "None"
                    : (mid < resources->modelUsed ? resources->modelBuffer[mid].name : "Invalid");
                ImGui::TextDisabled("Model: %s", preview);
                ImGui::SameLine();
                if (ImGui::Button("Pick...##MdlBtnPfab"))
                    ImGui::OpenPopup("##MdlPickPfab");
                drawModelPickerPopup("##MdlPickPfab", (u32*)s_fieldData[modelF]);
                if (mid != (u32)-1 && mid < resources->modelUsed)
                {
                    f32 r = resources->modelBuffer[mid].boundingRadius;
                    ImGui::TextDisabled("Bounding radius: %.4g  (scale 1 = %.4g world units)", r, r);
                }
            }
            else if (modelF < 0)
            {
                ImGui::TextDisabled("No ModelID field on this archetype.");
            }
        }

        // ---- Physics / Collider section ----
        bool hasPhysicsFields = false;
        for (u32 f = 0; f < nf && !hasPhysicsFields; f++)
            if (ae->layout.fields && ae->layout.fields[f].name && isPhysics(ae->layout.fields[f].name))
                hasPhysicsFields = true;

        if (hasPhysicsFields && ImGui::CollapsingHeader("Physics / Collider", ImGuiTreeNodeFlags_DefaultOpen))
        {
            i32 btF = pfFindField(ae, "PhysicsBodyType");
            if (btF >= 0 && ae->layout.fields[btF].size == 4)
            {
                static const c8 *bodyTypes[] = {"Static", "Dynamic", "Kinematic"};
                i32 bt = (i32)*(u32*)s_fieldData[btF];
                if (bt < 0 || bt > 2) bt = 0;
                if (ImGui::Combo("Body Type", &bt, bodyTypes, 3))
                    *(u32*)s_fieldData[btF] = (u32)bt;
            }

            // Collider shape picker — drives which size fields are shown
            {
                static const c8 *shapeNames[] = {"None", "Sphere", "Box"};
                ImGui::Combo("Collider Shape", &s_colliderShape, shapeNames, 3);
            }

            // Shape-specific size fields
            if (s_colliderShape == 1) // Sphere
            {
                i32 srF = pfFindField(ae, "SphereRadius");
                if (srF >= 0)
                    ImGui::DragFloat("Sphere Radius", (f32*)s_fieldData[srF], 0.005f, 0.001f, 100.0f);
                else
                    ImGui::TextDisabled("No SphereRadius field on this archetype.");
            }
            else if (s_colliderShape == 2) // Box
            {
                i32 hxF = pfFindField(ae, "ColliderHalfX");
                i32 hyF = pfFindField(ae, "ColliderHalfY");
                i32 hzF = pfFindField(ae, "ColliderHalfZ");
                if (hxF >= 0 && hyF >= 0 && hzF >= 0)
                {
                    f32 half[3] = {*(f32*)s_fieldData[hxF], *(f32*)s_fieldData[hyF], *(f32*)s_fieldData[hzF]};
                    if (ImGui::DragFloat3("Box Half-Extents", half, 0.005f, 0.001f, 100.0f))
                    {
                        *(f32*)s_fieldData[hxF] = half[0];
                        *(f32*)s_fieldData[hyF] = half[1];
                        *(f32*)s_fieldData[hzF] = half[2];
                    }
                }
                else
                    ImGui::TextDisabled("No ColliderHalfX/Y/Z fields on this archetype.");
            }

            // Collider offset (shared for both sphere and box)
            {
                i32 oxF = pfFindField(ae, "ColliderOffsetX");
                i32 oyF = pfFindField(ae, "ColliderOffsetY");
                i32 ozF = pfFindField(ae, "ColliderOffsetZ");
                
                if (oxF >= 0 && oyF >= 0 && ozF >= 0)
                {
                    f32 offset[3] = {*(f32*)s_fieldData[oxF], *(f32*)s_fieldData[oyF], *(f32*)s_fieldData[ozF]};
                    if (ImGui::DragFloat3("Collider Offset", offset, 0.01f, -100.0f, 100.0f))
                    {
                        *(f32*)s_fieldData[oxF] = offset[0];
                        *(f32*)s_fieldData[oyF] = offset[1];
                        *(f32*)s_fieldData[ozF] = offset[2];
                    }
                }
            }

            ImGui::Spacing();
            // Mass / InvMass / Restitution / Damping
            for (const c8 *fn : {"Mass", "InvMass", "Restitution", "LinearDamping"})
            {
                i32 fi = pfFindField(ae, fn);
                if (fi >= 0 && ae->layout.fields[fi].size == 4)
                {
                    ImGui::PushID(fi + 12000);
                    ImGui::DragFloat(fn, (f32*)s_fieldData[fi], 0.001f, 0.0f, 1000.0f);
                    ImGui::PopID();
                }
            }
        }

        // ---- ECS Data section — all remaining fields ----
        bool hasOther = false;
        for (u32 f = 0; f < nf && !hasOther; f++)
        {
            const c8 *fn = ae->layout.fields ? ae->layout.fields[f].name : nullptr;
            if (fn && !isTransform(fn) && !isPhysics(fn) && !isRender(fn) && !isStoreId(fn)) hasOther = true;
        }
        if (hasOther && ImGui::CollapsingHeader("ECS Data", ImGuiTreeNodeFlags_DefaultOpen))
        {
            if (ImGui::BeginTable("##ecsd", 2,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
            {
                ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 130.0f);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();

                for (u32 f = 0; f < nf; f++)
                {
                    const FieldInfo *fi = ae->layout.fields ? &ae->layout.fields[f] : nullptr;
                    if (!fi || !fi->name || fi->size == 0) continue;
                    if (isTransform(fi->name) || isPhysics(fi->name) || isRender(fi->name) || isStoreId(fi->name)) continue;

                    ImGui::TableNextRow();
                    ImGui::PushID((int)f + 13000);
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(fi->name);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::SetNextItemWidth(-1);
                    if (fi->size > PREFAB_UI_FIELD_DATA)
                        ImGui::TextDisabled("%u bytes, more than a prefab value holds", fi->size);
                    else
                        drawTypedValueWidget(archetypeFieldType((u32)s_selArch, fi->name), s_fieldData[f], fi->size);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }

        // ---- Save / Cancel ----
        ImGui::Spacing();
        ImGui::Separator();
        bool canSave = (s_prefabName[0] != '\0');
        if (!canSave) ImGui::BeginDisabled();
        if (ImGui::Button("Save Prefab"))
        {
            c8 pfDir[MAX_PATH_LENGTH];
            snprintf(pfDir, sizeof(pfDir), "%s/prefabs", hubProjectDir);
            createDir(pfDir);

            c8        fnames[PREFAB_UI_MAX_FIELDS][PREFAB_FIELD_NAME_MAX];
            const void *fvals[PREFAB_UI_MAX_FIELDS];
            u32        fsizes[PREFAB_UI_MAX_FIELDS];
            u32        fcount = 0;
            for (u32 f = 0; f < nf && fcount < PREFAB_UI_MAX_FIELDS; f++)
            {
                const FieldInfo *fi = ae->layout.fields ? &ae->layout.fields[f] : nullptr;
                if (!fi || !fi->name || fi->size == 0) continue;
                if (isStoreId(fi->name)) continue;
                strncpy(fnames[fcount], fi->name, PREFAB_FIELD_NAME_MAX - 1);
                fnames[fcount][PREFAB_FIELD_NAME_MAX - 1] = '\0';
                fvals[fcount]  = s_fieldData[f];
                fsizes[fcount] = fi->size < PREFAB_UI_FIELD_DATA ? fi->size : PREFAB_UI_FIELD_DATA;
                fcount++;
            }

            c8 outPath[MAX_PATH_LENGTH];
            snprintf(outPath, sizeof(outPath), "%s/prefabs/%s.prefab", hubProjectDir, s_prefabName);
            if (prefabSave(outPath, ae->name, s_prefabName,
                           (const c8(*)[PREFAB_FIELD_NAME_MAX])fnames,
                           fvals, fsizes, fcount))
            {
                snprintf(s_resultMsg, sizeof(s_resultMsg), "Saved '%s.prefab'.", s_prefabName);
                if (s_editingFile[0] == '\0')
                    strncpy(s_editingFile, outPath, MAX_PATH_LENGTH - 1);
            }
            else
                snprintf(s_resultMsg, sizeof(s_resultMsg), "Failed to save '%s.prefab'!", s_prefabName);
        }
        if (!canSave)
        {
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Enter a prefab name first.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Spawn in Scene") && canSave && entityCount < entitySizeCache)
        {
            u32 id = entityCount;
            isActive[id]           = true;
            rotations[id]          = quatIdentity();
            modelIDs[id]           = (u32)-1;
            entityMaterialIDs[id]  = (u32)-1;
            shaderHandles[id]      = 0;
            archetypeIDs[id]       = (u32)s_selArch;
            if (archetypeHashes) archetypeHashes[id] = archetypeHashFromName(ae->name);
            if (ecsSlotIDs)       ecsSlotIDs[id]      = (u32)-1;
            if (sceneCameraFlags) sceneCameraFlags[id] = false;
            if (entityTags)       entityTags[id * 32]  = '\0';
            if (isLight)          isLight[id]          = false;
            snprintf(&names[id * MAX_NAME_SIZE], MAX_NAME_SIZE, "%s", s_prefabName);

            // Pull scene-visible fields from prefab data
            i32 pxF = pfFindField(ae, "PositionX"), pyF = pfFindField(ae, "PositionY"), pzF = pfFindField(ae, "PositionZ");
            positions[id] = {
                (pxF >= 0 ? *(f32*)s_fieldData[pxF] : 0.0f),
                (pyF >= 0 ? *(f32*)s_fieldData[pyF] : 0.0f),
                (pzF >= 0 ? *(f32*)s_fieldData[pzF] : 0.0f)
            };
            scales[id] = (scaleF >= 0) ? *(Vec3*)s_fieldData[scaleF]
                        : (scaleF1 >= 0 ? Vec3{*(f32*)s_fieldData[scaleF1], *(f32*)s_fieldData[scaleF1], *(f32*)s_fieldData[scaleF1]}
                                        : Vec3{1,1,1});
            if (modelF >= 0) modelIDs[id] = *(u32*)s_fieldData[modelF];

            // Physics body type
            i32 btF2 = pfFindField(ae, "PhysicsBodyType");
            if (btF2 >= 0 && physicsBodyTypes)
                physicsBodyTypes[id] = *(u32*)s_fieldData[btF2];

            // Collider shape + size
            if (colliderShapes)
                colliderShapes[id] = (u32)s_colliderShape;
            if (s_colliderShape == 1 && sphereRadii)
            {
                i32 srF2 = pfFindField(ae, "SphereRadius");
                sphereRadii[id] = (srF2 >= 0) ? *(f32*)s_fieldData[srF2] : 0.5f;
            }
            else if (s_colliderShape == 2 && colliderHalfXs && colliderHalfYs && colliderHalfZs)
            {
                i32 hxF2 = pfFindField(ae, "ColliderHalfX");
                i32 hyF2 = pfFindField(ae, "ColliderHalfY");
                i32 hzF2 = pfFindField(ae, "ColliderHalfZ");
                colliderHalfXs[id] = (hxF2 >= 0) ? *(f32*)s_fieldData[hxF2] : 0.5f;
                colliderHalfYs[id] = (hyF2 >= 0) ? *(f32*)s_fieldData[hyF2] : 0.5f;
                colliderHalfZs[id] = (hzF2 >= 0) ? *(f32*)s_fieldData[hzF2] : 0.5f;
            }

            // Mass
            {
                i32 massF = pfFindField(ae, "Mass");
                if (massF >= 0 && masses)
                    masses[id] = *(f32*)s_fieldData[massF];
            }

            entityCount++;
            sceneArchetype.arena[0].count = entityCount;
            if (sceneArchetype.activeChunkCount == 0) sceneArchetype.activeChunkCount = 1;
            snprintf(s_resultMsg, sizeof(s_resultMsg), "Spawned '%s' in scene.", s_prefabName);
        }

        if (s_resultMsg[0] != '\0')
        {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", s_resultMsg);
        }

        if (hasSplit) ImGui::EndChild();
    }

    ImGui::End();
}

// Ring buffer for frame time history
#define PROFILER_HISTORY_SIZE 120
static f32 frameTimeHistory[PROFILER_HISTORY_SIZE] = {0};
static f32 fpsHistory[PROFILER_HISTORY_SIZE] = {0};
static u32 profilerHistoryIndex = 0;
static f64 profilerAccumulator = 0.0;
static u32 profilerFrameCount = 0;
static f32 profilerAvgFps = 0.0f;
static f32 profilerAvgFrameTime = 0.0f;
static f32 profilerMinFrameTime = 9999.0f;
static f32 profilerMaxFrameTime = 0.0f;

// ── GPU section of the Profiler ──────────────────────────────────────────────────────────────
//
// Lines here are kept under about 32 characters: the panel is about 330 px wide at 1920.

// The pass times are read back a frame or two late and jump around from frame to frame, so
// the bars show a running average: each new value moves the average a tenth of the way.
static const f32 GPU_SMOOTHING = 0.1f;
static f32 g_gpuSmoothPassUs[GPU_PASS_COUNT] = {0};
static f32 g_gpuSmoothFrameUs = 0.0f;

static void smoothToward(f32 *average, f32 value)
{
    if (*average <= 0.0f) { *average = value; return; }   // first value: start there, not at 0
    *average += (value - *average) * GPU_SMOOTHING;
}

// A bar with the name on the left and "ms  share" on the right, in the editor's green.
static void drawGpuBar(const c8 *name, f32 ms, f32 share)
{
    const ImU32 BAR_BACK = IM_COL32(27, 31, 37, 255);
    const ImU32 BAR_FILL = IM_COL32(47, 107, 74, 255);
    const ImU32 TEXT_COL = IM_COL32(197, 202, 209, 255);

    f32 width  = ImGui::GetContentRegionAvail().x;
    f32 height = ImGui::GetFrameHeight();
    ImVec2 topLeft = ImGui::GetCursorScreenPos();
    ImVec2 bottomRight = ImVec2(topLeft.x + width, topLeft.y + height);

    if (share < 0.0f) share = 0.0f;
    if (share > 1.0f) share = 1.0f;

    ImDrawList *draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(topLeft, bottomRight, BAR_BACK, 3.0f);
    if (share > 0.0f)
        draw->AddRectFilled(topLeft, ImVec2(topLeft.x + width * share, bottomRight.y), BAR_FILL, 3.0f);

    f32 textY = topLeft.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
    draw->AddText(ImVec2(topLeft.x + 6.0f, textY), TEXT_COL, name);

    c8 right[32];
    snprintf(right, sizeof(right), "%.2f ms %3.0f%%", ms, share * 100.0f);
    f32 rightWidth = ImGui::CalcTextSize(right).x;
    draw->AddText(ImVec2(bottomRight.x - rightWidth - 6.0f, textY), TEXT_COL, right);

    ImGui::Dummy(ImVec2(width, height));
}

// The colour key for the current debug view. Only drawn when it is not Lit.
static void drawDebugViewLegend()
{
    if (!renderer || renderer->debugView == DEBUG_VIEW_LIT) return;

    u32 view = renderer->debugView;
    ImGui::Text("View: %s", debugViewName(view));

    if (view == DEBUG_VIEW_ALBEDO)
    {
        ImGui::TextDisabled("Flat colour of each surface.");
        return;
    }
    if (view == DEBUG_VIEW_NORMALS)
    {
        ImGui::TextDisabled("Colour = direction the");
        ImGui::TextDisabled("surface faces (xyz = rgb).");
        return;
    }
    if (view == DEBUG_VIEW_DEPTH)
    {
        ImGui::TextDisabled("White = at the camera,");
        ImGui::TextDisabled("black = 50 units or more.");
        return;
    }
    if (view == DEBUG_VIEW_ROUGH_METAL)
    {
        ImGui::TextDisabled("Red = roughness,");
        ImGui::TextDisabled("green = metallic.");
        return;
    }

    // Heat maps: black for 0, then a ramp that reaches red at DEBUG_HEAT_MAX.
    if (view == DEBUG_VIEW_LIGHT_COUNT) ImGui::TextDisabled("Lights reaching each pixel.");
    else                                ImGui::TextDisabled("Fragments drawn on each pixel.");

    const f32 SWATCH_W = 20.0f;
    f32 height = ImGui::GetFrameHeight() * 0.7f;
    f32 rampWidth = ImGui::GetContentRegionAvail().x - SWATCH_W - 6.0f;
    if (rampWidth < 40.0f) rampWidth = 40.0f;

    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList *draw = ImGui::GetWindowDrawList();

    // The black swatch is "0".
    draw->AddRectFilled(origin, ImVec2(origin.x + SWATCH_W, origin.y + height), IM_COL32(0, 0, 0, 255), 2.0f);
    draw->AddRect(origin, ImVec2(origin.x + SWATCH_W, origin.y + height), IM_COL32(60, 66, 76, 255), 2.0f);

    // The ramp: one gradient quad per segment of debugHeatColour.
    const u32 SEGMENTS = 16;
    f32 rampLeft = origin.x + SWATCH_W + 6.0f;
    for (u32 s = 0; s < SEGMENTS; s++)
    {
        f32 t0 = (f32)s / (f32)SEGMENTS;
        f32 t1 = (f32)(s + 1) / (f32)SEGMENTS;
        Vec3 c0 = debugHeatColour(t0);
        Vec3 c1 = debugHeatColour(t1);
        ImU32 col0 = IM_COL32((int)(c0.x * 255), (int)(c0.y * 255), (int)(c0.z * 255), 255);
        ImU32 col1 = IM_COL32((int)(c1.x * 255), (int)(c1.y * 255), (int)(c1.z * 255), 255);
        ImVec2 a = ImVec2(rampLeft + rampWidth * t0, origin.y);
        ImVec2 b = ImVec2(rampLeft + rampWidth * t1, origin.y + height);
        draw->AddRectFilledMultiColor(a, b, col0, col1, col1, col0);
    }

    // Labels under the key: 0 under the swatch, then 1 and DEBUG_HEAT_MAX+ at the ends of the ramp.
    ImGui::Dummy(ImVec2(rampWidth + SWATCH_W + 6.0f, height));
    ImVec2 labelPos = ImGui::GetCursorScreenPos();
    const ImU32 LABEL_COL = IM_COL32(111, 119, 131, 255);
    draw->AddText(ImVec2(origin.x + 4.0f, labelPos.y), LABEL_COL, "0");
    draw->AddText(ImVec2(rampLeft, labelPos.y), LABEL_COL, "1");
    c8 top[8];
    snprintf(top, sizeof(top), "%d+", DEBUG_HEAT_MAX);
    draw->AddText(ImVec2(rampLeft + rampWidth - ImGui::CalcTextSize(top).x, labelPos.y), LABEL_COL, top);
    ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
}

static void drawRenderTargetList()
{
    const GpuRenderTarget *targets = NULL;
    u32 count = profileRenderTargetList(&targets);

    u64 totalBytes = 0;
    for (u32 i = 0; i < count; i++)
        totalBytes += targets[i].bytes;

    c8 header[64];
    snprintf(header, sizeof(header), "Render targets: %u, %.1f MB###rtlist", count, (f32)totalBytes / (1024.0f * 1024.0f));
    if (!ImGui::TreeNode(header)) return;

    // Two lines per target so a long name still fits: the name, then size, format and memory.
    for (u32 i = 0; i < count; i++)
    {
        ImGui::TextUnformatted(targets[i].name);
        ImGui::TextDisabled("  %ux%u %s %.2f MB", targets[i].width, targets[i].height,
                            targets[i].format, (f32)targets[i].bytes / (1024.0f * 1024.0f));
    }
    ImGui::TextDisabled("Sizes are width x height x bytes");
    ImGui::TextDisabled("per pixel; no mips or padding.");
    ImGui::TreePop();
}

static void drawGpuProfilerSection(const ProfileFrame *prof)
{
    if (!ImGui::CollapsingHeader("GPU", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (!prof)
    {
        ImGui::TextDisabled("(no data)");
        return;
    }

    // Smooth the numbers.
    smoothToward(&g_gpuSmoothFrameUs, (f32)prof->gpuFrameTime_us);
    f32 passSumUs = 0.0f;
    for (u32 p = 0; p < GPU_PASS_COUNT; p++)
    {
        smoothToward(&g_gpuSmoothPassUs[p], (f32)prof->gpuPassTime_us[p]);
        passSumUs += g_gpuSmoothPassUs[p];
    }

    // Shares are of the frame's GPU time. If the passes add up to more than the frame (the
    // frame query and the pass timestamps are read at different frames), use their sum so no
    // bar passes 100%.
    f32 denominator = (g_gpuSmoothFrameUs > passSumUs) ? g_gpuSmoothFrameUs : passSumUs;
    if (denominator <= 0.0f)
    {
        ImGui::TextDisabled("(waiting for GPU timers)");
    }
    else
    {
        // The frame figure is the GPU's clock from the start of the frame to the end of it, so it
        // includes time the GPU sat idle (waiting for vsync or for the CPU). The passes are the work.
        ImGui::Text("GPU frame:  %.2f ms", g_gpuSmoothFrameUs / 1000.0f);
        ImGui::TextDisabled("In passes:  %.2f ms", passSumUs / 1000.0f);

        for (u32 p = 0; p < GPU_PASS_COUNT; p++)
        {
            f32 us = g_gpuSmoothPassUs[p];
            drawGpuBar(profileGpuPassName((GpuPass)p), us / 1000.0f, us / denominator);
        }

        // The rest of the frame: GPU work outside any named pass, and idle time between them.
        f32 unattributedUs = g_gpuSmoothFrameUs - passSumUs;
        if (unattributedUs < 0.0f) unattributedUs = 0.0f;
        drawGpuBar("Idle or unnamed", unattributedUs / 1000.0f, unattributedUs / denominator);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Time the GPU sat idle (vsync, or waiting\nfor the CPU) plus work outside a named pass.");
    }

    ImGui::Spacing();
    if (ImGui::BeginTable("##gpucounters", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
    {
        ImGui::TableSetupColumn("Counter", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Count",   ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableHeadersRow();

        auto row = [](const char *label, u32 value)
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(label);
            ImGui::TableSetColumnIndex(1); ImGui::Text("%u", value);
        };
        row("Draw calls",       prof->drawCalls);
        row("  instanced",      prof->instancedDraws);
        row("  indirect",       prof->indirectDraws);
        row("  indirect cmds",  prof->indirectCommands);
        row("Triangles",        prof->triangles);
        row("Shader binds",     prof->shaderBinds);
        row("Texture binds",    prof->textureBinds);
        ImGui::EndTable();
    }

    ImGui::Spacing();
    drawDebugViewLegend();
    drawRenderTargetList();
}

static void drawProfilerWindow()
{
    if (!showProfiler) return;

    ImGui::Begin("Profiler", &showProfiler);

    f32 dt        = (f32)(1.0 / (editor->fps > 0.0 ? editor->fps : 1.0));
    f32 currentFps = (f32)editor->fps;
    f32 dtMs      = dt * 1000.0f;

    // ── Ring buffer update ──
    frameTimeHistory[profilerHistoryIndex] = dtMs;
    fpsHistory[profilerHistoryIndex]       = currentFps;
    profilerHistoryIndex = (profilerHistoryIndex + 1) % PROFILER_HISTORY_SIZE;

    profilerAccumulator += dt;
    profilerFrameCount++;
    if (profilerAccumulator >= 0.5f)
    {
        profilerAvgFps       = (f32)(profilerFrameCount / profilerAccumulator);
        profilerAvgFrameTime = (f32)(profilerAccumulator / profilerFrameCount) * 1000.0f;
        profilerAccumulator  = 0.0;
        profilerFrameCount   = 0;
    }

    profilerMinFrameTime = 9999.0f;
    profilerMaxFrameTime = 0.0f;
    for (u32 i = 0; i < PROFILER_HISTORY_SIZE; i++)
    {
        if (frameTimeHistory[i] > 0.0f)
        {
            if (frameTimeHistory[i] < profilerMinFrameTime) profilerMinFrameTime = frameTimeHistory[i];
            if (frameTimeHistory[i] > profilerMaxFrameTime) profilerMaxFrameTime = frameTimeHistory[i];
        }
    }

    // ── Header ──
    ImGui::Text("FPS: %.1f  (avg %.1f)", currentFps, profilerAvgFps);
    ImGui::Text("Frame: %.2f ms  |  min %.2f  max %.2f  avg %.2f",
                dtMs, profilerMinFrameTime, profilerMaxFrameTime, profilerAvgFrameTime);

    const ProfileFrame *prof = profileGetCurrentFrame();

    ImGui::Separator();

    // ── Frame time graph ──
    {
        f32 ordered[PROFILER_HISTORY_SIZE];
        for (u32 i = 0; i < PROFILER_HISTORY_SIZE; i++)
            ordered[i] = frameTimeHistory[(profilerHistoryIndex + i) % PROFILER_HISTORY_SIZE];
        c8 overlay[32];
        snprintf(overlay, sizeof(overlay), "%.2f ms", dtMs);
        ImGui::PlotLines("##FrameTime", ordered, PROFILER_HISTORY_SIZE, 0, overlay,
                         0.0f, profilerMaxFrameTime * 1.2f, ImVec2(0, 50));
    }

    ImGui::Separator();

    // ── Timing ──
    if (ImGui::CollapsingHeader("Timing", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (prof)
        {
            ImGui::Text("CPU Frame:  %.2f us  (%.3f ms)  [%llu cycles]",
                        (f32)prof->frameTime_us,
                        (f32)(prof->frameTime_us / 1000.0),
                        (unsigned long long)prof->frameCycles);
            ImGui::Text("GPU Frame:  %.2f us  (%.3f ms)",
                        (f32)prof->gpuFrameTime_us,
                        (f32)(prof->gpuFrameTime_us / 1000.0));
            f64 cpuGpuRatio = (prof->gpuFrameTime_us > 0.0)
                              ? prof->frameTime_us / prof->gpuFrameTime_us : 0.0;
            ImGui::Text("CPU/GPU ratio: %.2fx", (f32)cpuGpuRatio);
        }
        else
        {
            ImGui::TextDisabled("(no data)");
        }
    }

    ImGui::Separator();

    drawGpuProfilerSection(prof);

    ImGui::Separator();

    // ── Geometry ──
    if (ImGui::CollapsingHeader("Geometry", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (prof)
        {
            ImGui::Text("Draw Calls:   %u", prof->drawCalls);
            ImGui::Text("Triangles:    %u  (%s)", prof->triangles,
                        prof->triangles > 1000000 ? "HIGH" :
                        prof->triangles > 100000  ? "MED"  : "LOW");
            ImGui::Text("Vertices:     %u", prof->vertices);
            ImGui::Text("Prims Gen:    %llu", (unsigned long long)prof->primitivesGenerated);
            ImGui::Text("Entities:     %u", prof->entityCount);
            // triangles per draw call
            f32 triPerDC = prof->drawCalls > 0
                           ? (f32)prof->triangles / (f32)prof->drawCalls : 0.0f;
            ImGui::Text("Tri/Draw:     %.1f", triPerDC);
        }
        else
        {
            ImGui::TextDisabled("(no data)");
        }
    }

    ImGui::Separator();

    // ── GL State Changes ──
    if (ImGui::CollapsingHeader("GL State Changes", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (prof)
        {
            if (ImGui::BeginTable("##glstate", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
            {
                ImGui::TableSetupColumn("Counter", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Count",   ImGuiTableColumnFlags_WidthFixed, 60.0f);
                ImGui::TableHeadersRow();

                auto row = [](const char *label, u32 val)
                {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(label);
                    ImGui::TableSetColumnIndex(1); ImGui::Text("%u", val);
                };

                row("Shader Binds",    prof->shaderBinds);
                row("Texture Binds",   prof->textureBinds);
                row("VAO Binds",       prof->vaoBinds);
                row("Buffer Binds",    prof->bufferBinds);
                row("Uniform Uploads", prof->uniformUploads);
                row("FBO Binds",       prof->fboBinds);

                ImGui::EndTable();
            }

            // buffer upload bandwidth
            f32 uploadKB = (f32)prof->bufferUploadBytes / 1024.0f;
            ImGui::Text("GPU Upload:  %u calls  %.1f KB/frame", prof->bufferUploadsCount, uploadKB);
        }
        else
        {
            ImGui::TextDisabled("(no data)");
        }
    }

    ImGui::Separator();

    // ── Memory ──
    if (ImGui::CollapsingHeader("Memory", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (g_memory)
        {
            ImGui::Text("Total:    %.2f / %.2f MB",
                        (f32)memGetTotalUsed() / (1024.0f * 1024.0f),
                        (f32)memGetTotalSize() / (1024.0f * 1024.0f));
            ImGui::Text("Allocs:   %u", memGetAllocCount());

            // Per-arena progress bars
            for (u32 a = 0; a < MEM_ARENA_COUNT; a++)
            {
                u64 used = memGetArenaUsed((MemArenaID)a);
                u64 size = memGetArenaSize((MemArenaID)a);
                f32 frac = size > 0 ? (f32)used / (f32)size : 0.0f;
                c8 overlay[64];
                snprintf(overlay, sizeof(overlay), "%.1f / %.1f MB",
                         (f32)used / (1024.0f * 1024.0f),
                         (f32)size / (1024.0f * 1024.0f));
                ImGui::Text("%-10s", memGetArenaName((MemArenaID)a));
                ImGui::SameLine();
                ImGui::ProgressBar(frac, ImVec2(-1, 0), overlay);
            }

            if (ImGui::TreeNode("Per-Tag Breakdown"))
            {
                for (u32 t = 0; t < MEM_TAG_MAX; t++)
                {
                    u64 usage = memGetTagUsage((MemTag)t);
                    if (usage == 0) continue;
                    const c8 *name = memGetTagName((MemTag)t);
                    if (usage < 1024)
                        ImGui::Text("  %-14s %llu B", name, (unsigned long long)usage);
                    else if (usage < 1024 * 1024)
                        ImGui::Text("  %-14s %.1f KB", name, (f32)usage / 1024.0f);
                    else
                        ImGui::Text("  %-14s %.2f MB", name, (f32)usage / (1024.0f * 1024.0f));
                }
                ImGui::TreePop();
            }

            // Memory config editor (sizes for next launch)
            if (ImGui::TreeNode("Arena Config"))
            {
                static MemoryConfig editCfg = {0};
                static b8 loaded = false;
                if (!loaded)
                {
                    c8 cfgPath[512];
                    snprintf(cfgPath, sizeof(cfgPath), "%s/memory.conf", hubProjectDir);
                    if (!memLoadConfig(cfgPath, &editCfg))
                        editCfg = memDefaultConfig();
                    loaded = true;
                }

                ImGui::Text("Arena sizes (MB) — applied on next launch");
                ImGui::InputScalar("Total",    ImGuiDataType_U64, &editCfg.totalMB);
                ImGui::InputScalar("General",  ImGuiDataType_U64, &editCfg.arenaMB[MEM_ARENA_GENERAL]);
                ImGui::InputScalar("ECS",      ImGuiDataType_U64, &editCfg.arenaMB[MEM_ARENA_ECS]);
                ImGui::InputScalar("Renderer", ImGuiDataType_U64, &editCfg.arenaMB[MEM_ARENA_RENDERER]);
                ImGui::InputScalar("Physics",  ImGuiDataType_U64, &editCfg.arenaMB[MEM_ARENA_PHYSICS]);
                ImGui::InputScalar("Frame",    ImGuiDataType_U64, &editCfg.arenaMB[MEM_ARENA_FRAME]);

                if (ImGui::Button("Save Config"))
                {
                    c8 cfgPath[512];
                    snprintf(cfgPath, sizeof(cfgPath), "%s/memory.conf", hubProjectDir);
                    if (memSaveConfig(cfgPath, &editCfg))
                        INFO("Memory config saved to %s", cfgPath);
                }
                ImGui::SameLine();
                if (ImGui::Button("Reset Defaults"))
                {
                    editCfg = memDefaultConfig();
                }
                ImGui::TreePop();
            }
        }
        else if (prof)
        {
            ImGui::Text("Allocs/frame:   %u  (%.1f KB)",
                        prof->heapAllocCount,
                        (f32)prof->heapAllocBytes / 1024.0f);
            ImGui::Text("Frees/frame:    %llu", (unsigned long long)prof->heapFreeCount);
            ImGui::Text("Live heap:      %.2f MB",
                        (f32)prof->heapLiveBytes / (1024.0f * 1024.0f));
        }
        else
        {
            ImGui::TextDisabled("(no data)");
        }
    }

    ImGui::Separator();

    // ── Per-scope breakdown ──
    if (ImGui::CollapsingHeader("Scope Breakdown", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (prof && prof->count > 0)
        {
            f64 totalUs = 0.0;
            for (u32 i = 0; i < prof->count; i++)
                totalUs += prof->entries[i].elapsed_us;

            if (ImGui::BeginTable("##scopes", 4,
                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("Scope",    ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("us",       ImGuiTableColumnFlags_WidthFixed, 70.0f);
                ImGui::TableSetupColumn("cycles",   ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("%",        ImGuiTableColumnFlags_WidthFixed, 45.0f);
                ImGui::TableHeadersRow();

                for (u32 i = 0; i < prof->count; i++)
                {
                    const ProfileEntry *e = &prof->entries[i];
                    f32 pct = (totalUs > 0.0) ? (f32)(e->elapsed_us / totalUs * 100.0) : 0.0f;

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(e->name);
                    ImGui::TableSetColumnIndex(1); ImGui::Text("%.1f", (f32)e->elapsed_us);
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%llu", (unsigned long long)e->cycles);
                    ImGui::TableSetColumnIndex(3);

                    if      (pct >= 50.0f) ImGui::TextColored(ImVec4(1,0.3f,0.3f,1), "%.1f%%", pct);
                    else if (pct >= 20.0f) ImGui::TextColored(ImVec4(1,1,0.2f,1),    "%.1f%%", pct);
                    else                   ImGui::TextColored(ImVec4(0.4f,1,0.4f,1), "%.1f%%", pct);
                }

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::TextDisabled("TOTAL");
                ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("%.1f", (f32)totalUs);
                ImGui::TableSetColumnIndex(2); ImGui::TextDisabled("—");
                ImGui::TableSetColumnIndex(3); ImGui::TextDisabled("100%%");

                ImGui::EndTable();
            }
        }
        else
        {
            ImGui::TextDisabled("(no data — build with -DDRUID_PROFILE)");
        }
    }

    ImGui::Separator();

    // ── Resources ──
    if (ImGui::CollapsingHeader("Resources"))
    {
        ImGui::Text("Entities: %u / %u  |  Viewport: %u x %u",
                    entityCount, entitySizeCache, viewportWidth, viewportHeight);
        if (resources)
        {
            ImGui::Text("Meshes %u/%u  Textures %u/%u  Shaders %u/%u",
                        resources->meshUsed,    resources->meshCount,
                        resources->textureUsed, resources->textureCount,
                        resources->shaderUsed,  resources->shaderCount);
            ImGui::Text("Materials %u/%u  Models %u/%u",
                        resources->materialUsed, resources->materialCount,
                        resources->modelUsed,    resources->modelCount);
        }
    }

    ImGui::End();
}
static Vec3 EulerAnglesDegrees = v3Zero;

void editorRefreshInspectorRotation(void)
{
    if (currentInspectorState != ENTITY_VIEW || inspectorEntityID >= entityCount || !rotations) return;
    Vec3 eulerRadians = eulerFromQuat(rotations[inspectorEntityID]);
    EulerAnglesDegrees.x = degrees(eulerRadians.x);
    EulerAnglesDegrees.y = degrees(eulerRadians.y);
    EulerAnglesDegrees.z = degrees(eulerRadians.z);
}

// Helper: create a blank scene, resetting all editor state.
static void createBlankScene(u32 capacity)
{
    destroyArchetype(&sceneArchetype);

    entitySizeCache = capacity;
    entitySize      = (i32)capacity;
    entityCount     = 0;

    if (!createArchetype(&SceneEntity, entitySizeCache, &sceneArchetype))
    {
        FATAL("Failed to create new scene archetype");
        return;
    }

    rebindArchetypeFields();

    // Reset camera to default position
    resetEditorCamera();

    // Clear the current scene file path
    scenePathBuffer[0] = '\0';

    // Reset inspector
    inspectorEntityID    = 0;
    currentInspectorState = EMPTY_VIEW;
    manipulateTransform  = false;
    changesSceneReplaced();

    INFO("Created blank scene with capacity %u", entitySizeCache);
}

// Helper: load a scene file into the editor, replacing the current scene.
void editorLoadSceneFile(const c8 *filePath)
{
    SceneData sd = loadScene(filePath);
    if (sd.archetypeCount > 0 && sd.archetypes)
    {
        sceneRemapModelIDs(&sd);

        destroyArchetype(&sceneArchetype);

        sceneArchetype  = sd.archetypes[0];
        dfree(sd.archetypes, sizeof(Archetype) * sd.archetypeCount, MEM_TAG_SCENE);
        sd.archetypes = nullptr;
        entitySizeCache = sceneArchetype.capacity;
        
        // Validate that arena was properly initialized before accessing it
        if (sceneArchetype.arenaCount > 0 && sceneArchetype.arena)
        {
            entityCount = sceneArchetype.arena[0].count;
        }
        else
        {
            ERROR("editorLoadSceneFile: loaded archetype has no valid arena (arenaCount=%u, arena=%p)",
                  sceneArchetype.arenaCount, sceneArchetype.arena);
            entityCount = 0;
        }
        entitySize      = (i32)entitySizeCache;

        migrateSceneArchetypeIfNeeded();
        rebindArchetypeFields();
        remapSceneArchetypeIDsFromHashes();
        applySceneCameraEntityToSceneCam();

        if (sd.materialCount > 0 && sd.materials)
        {
            u32 count = sd.materialCount;
            if (count > resources->materialCount)
                count = resources->materialCount;
            memcpy(resources->materialBuffer, sd.materials,
                   sizeof(Material) * count);
            resources->materialUsed = count;
            dfree(sd.materials, sizeof(Material) * sd.materialCount, MEM_TAG_SCENE);
            editorAdoptSceneTexRefs(&sd);
        }
        if (sd.modelRefs)
            dfree(sd.modelRefs, sizeof(c8[MAX_NAME_SIZE]) * sd.modelRefCount, MEM_TAG_SCENE);

        // Update the scene path buffer
        strncpy(scenePathBuffer, filePath, sizeof(scenePathBuffer) - 1);
        scenePathBuffer[sizeof(scenePathBuffer) - 1] = '\0';

        // Reset inspector
        inspectorEntityID    = 0;
        currentInspectorState = EMPTY_VIEW;
        manipulateTransform  = false;
        changesSceneReplaced();

        INFO("Loaded scene from %s (%u entities)", filePath, entityCount);
    }
    else
    {
        ERROR("Failed to load scene from %s", filePath);
    }
}

// Panel: list all .drsc files in the project scenes/ directory.
static void drawScenesPanel()
{
    if (!showScenesPanel) return;

    ImGui::Begin("Scene Files", &showScenesPanel);

    // Rescan when the panel first opens or when user requests
    static c8 **sceneFiles = nullptr;
    static u32 sceneFileCount = 0;
    static b8 needsRescan = true;
    static i32 selectedIndex = -1;

    if (ImGui::Button("Refresh"))
        needsRescan = true;

    if (needsRescan)
    {
        // Free previous scan
        if (sceneFiles)
        {
            for (u32 i = 0; i < sceneFileCount; i++)
                free(sceneFiles[i]);
            free(sceneFiles);
            sceneFiles = nullptr;
        }
        sceneFileCount = 0;
        selectedIndex = -1;

        c8 scenesDir[512];
        snprintf(scenesDir, sizeof(scenesDir), "%s/scenes", hubProjectDir);

        u32 totalFiles = 0;
        c8 **allFiles = listFilesInDirectory(scenesDir, &totalFiles);
        if (allFiles && totalFiles > 0)
        {
            sceneFiles = (c8 **)malloc(sizeof(c8 *) * totalFiles);
            for (u32 i = 0; i < totalFiles; i++)
            {
                u32 len = (u32)strlen(allFiles[i]);
                if (len > 5 && strcmp(allFiles[i] + len - 5, ".drsc") == 0)
                {
                    sceneFiles[sceneFileCount] = allFiles[i];
                    sceneFileCount++;
                }
                else
                {
                    free(allFiles[i]);
                }
            }
            free(allFiles);
        }
        needsRescan = false;
    }

    ImGui::Separator();

    // List .drsc files
    if (sceneFileCount == 0)
    {
        ImGui::TextDisabled("No .drsc files in scenes/");
    }
    else
    {
        for (u32 i = 0; i < sceneFileCount; i++)
        {
            // Show just the filename
            const c8 *name = sceneFiles[i];
            const c8 *slash = strrchr(name, '/');
            if (!slash) slash = strrchr(name, '\\');
            const c8 *display = slash ? slash + 1 : name;

            // Highlight the currently loaded scene
            b8 isCurrent = (scenePathBuffer[0] != '\0'
                            && strcmp(sceneFiles[i], scenePathBuffer) == 0);

            if (isCurrent)
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 1.0f, 0.4f, 1.0f));

            b8 isSelected = ((i32)i == selectedIndex);
            if (ImGui::Selectable(display, isSelected))
                selectedIndex = (i32)i;

            // Double-click to load
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
            {
                editorLoadSceneFile(sceneFiles[i]);
                needsRescan = true;
            }

            if (isCurrent)
                ImGui::PopStyleColor();
        }
    }

    ImGui::Separator();

    // Action buttons
    b8 hasSelection = (selectedIndex >= 0 && (u32)selectedIndex < sceneFileCount);

    if (ImGui::Button("Load") && hasSelection)
    {
        editorLoadSceneFile(sceneFiles[selectedIndex]);
        needsRescan = true;
    }
    ImGui::SameLine();

    if (ImGui::Button("New Scene"))
    {
        createBlankScene(128);
        needsRescan = true;
    }
    ImGui::SameLine();

    if (ImGui::Button("Set as Startup") && hasSelection)
    {
        // Extract just the filename from the full path
        const c8 *name = sceneFiles[selectedIndex];
        const c8 *slash = strrchr(name, '/');
        if (!slash) slash = strrchr(name, '\\');
        const c8 *filename = slash ? slash + 1 : name;

        c8 cfgPath[512];
        snprintf(cfgPath, sizeof(cfgPath), "%s/startup_scene.txt", hubProjectDir);
        FILE *cfg = fopen(cfgPath, "wb");
        if (cfg)
        {
            fwrite(filename, 1, strlen(filename), cfg);
            fclose(cfg);
            INFO("Set startup scene to '%s'", filename);
        }
        else
        {
            ERROR("Failed to write startup_scene.txt");
        }
    }

    ImGui::End();
}

// Scene collider shape values, as the Inspector's "Shape" combo stores them.
#define SCENE_COLLIDER_NONE   0u
#define SCENE_COLLIDER_SPHERE 1u
#define SCENE_COLLIDER_BOX    2u

#define NO_ENTITY ((u32)-1)

// Adds one entity to the scene and selects it in the Inspector.
// modelName is a resource model name ("Box", "Plane", "Sphere") or NULL for none.
// Returns the new entity's index, or NO_ENTITY if the scene is full.
// Every per-entity field is written here, because the slot may hold stale data
// from a scene that was loaded before.
static u32 addSceneEntity(const c8 *baseName, const c8 *modelName, u32 colliderShape)
{
    if (entityCount >= entitySizeCache)
    {
        WARN("Cannot add entity: reached maximum entity count (%u)", entitySizeCache);
        return NO_ENTITY;
    }

    u32 id = entityCount;

    u32 modelID = (u32)-1;
    if (modelName && resources && !findInMap(&resources->modelIDs, modelName, &modelID))
    {
        modelID = (u32)-1;
        WARN("addSceneEntity: no model named '%s', entity has no model", modelName);
    }

    isActive[id]          = true;
    positions[id]         = {0, 0, 0};
    rotations[id]         = quatIdentity();
    scales[id]            = {1, 1, 1};
    modelIDs[id]          = modelID;
    entityMaterialIDs[id] = (u32)-1;
    shaderHandles[id]     = 0;
    archetypeIDs[id]      = (u32)-1;
    if (archetypeHashes)  archetypeHashes[id]  = 0ull;
    if (ecsSlotIDs)       ecsSlotIDs[id]       = (u32)-1;
    if (sceneCameraFlags) sceneCameraFlags[id] = false;
    if (entityTags)       entityTags[id * 32]  = '\0';
    if (isLight)          isLight[id]          = false;

    // Physics: a static body. Collider size 0 means "use the entity's scale".
    if (physicsBodyTypes) physicsBodyTypes[id] = PHYS_BODY_STATIC;
    if (masses)           masses[id]           = 0.0f;
    if (colliderShapes)   colliderShapes[id]   = colliderShape;
    if (sphereRadii)      sphereRadii[id]      = 0.0f;
    if (colliderHalfXs)   colliderHalfXs[id]   = 0.0f;
    if (colliderHalfYs)   colliderHalfYs[id]   = 0.0f;
    if (colliderHalfZs)   colliderHalfZs[id]   = 0.0f;
    if (colliderOffsetXs) colliderOffsetXs[id] = 0.0f;
    if (colliderOffsetYs) colliderOffsetYs[id] = 0.0f;
    if (colliderOffsetZs) colliderOffsetZs[id] = 0.0f;
    if (entityFieldValues) memset(entityFieldValues + (u64)SCENE_FIELD_VALUES_SIZE * id, 0, SCENE_FIELD_VALUES_SIZE);

    snprintf(&names[id * MAX_NAME_SIZE], MAX_NAME_SIZE, "%s %u", baseName, id);

    entityCount++;
    sceneArchetype.arena[0].count = entityCount;
    if (sceneArchetype.activeChunkCount == 0)
        sceneArchetype.activeChunkCount = 1;

    // Select it, so the Inspector shows the new entity straight away.
    currentInspectorState = ENTITY_VIEW;
    inspectorEntityID     = id;
    EulerAnglesDegrees    = {0, 0, 0};
    return id;
}

// Makes an entity a white point light. Used by the Create menu and the Inspector's Add menu.
static void setLightDefaults(u32 id)
{
    if (!isLight) return;
    isLight[id] = true;
    if (lightTypes)       lightTypes[id]       = LIGHT_TYPE_POINT;
    if (lightColorRs)     lightColorRs[id]     = 1.0f;
    if (lightColorGs)     lightColorGs[id]     = 1.0f;
    if (lightColorBs)     lightColorBs[id]     = 1.0f;
    if (lightIntensities) lightIntensities[id] = 1.0f;
    if (lightRanges)      lightRanges[id]      = 10.0f;
    if (lightDirXs)       lightDirXs[id]       = 0.0f;
    if (lightDirYs)       lightDirYs[id]       = -1.0f;
    if (lightDirZs)       lightDirZs[id]       = 0.0f;
    if (lightInnerCones)  lightInnerCones[id]  = 0.9063f;
    if (lightOuterCones)  lightOuterCones[id]  = 0.8192f;
}

// A point light, hanging above the origin.
static void addSceneLight(void)
{
    u32 id = addSceneEntity("Light", NULL, SCENE_COLLIDER_NONE);
    if (id == NO_ENTITY || !isLight) return;

    setLightDefaults(id);
    positions[id] = {0, 3, 0};
}

// A floor you can stand things on: a flat box whose top face is at y = 0,
// with a static box collider the same size.
static void addSceneFloor(void)
{
    const f32 FLOOR_WIDTH     = 20.0f;
    const f32 FLOOR_THICKNESS = 1.0f;

    u32 id = addSceneEntity("Floor", "Box", SCENE_COLLIDER_BOX);
    if (id == NO_ENTITY) return;

    // The Box mesh spans -1..1, so a scale of 1 is 2 units wide: scale = half the size.
    scales[id]    = {FLOOR_WIDTH * 0.5f, FLOOR_THICKNESS * 0.5f, FLOOR_WIDTH * 0.5f};
    positions[id] = {0, -FLOOR_THICKNESS * 0.5f, 0};
}

// The game camera, placed where the editor camera is looking from right now.
static void addSceneCamera(void)
{
    u32 id = addSceneEntity("Camera", NULL, SCENE_COLLIDER_NONE);
    if (id == NO_ENTITY || !sceneCameraFlags) return;

    positions[id] = sceneCam.pos;
    rotations[id] = sceneCam.orientation;
    setSceneCameraEntity(id);
}

// Removes one entity. The last entity is moved into its slot, so indices stay
// packed: after this call the entity that was last has index `id`.
static void deleteSceneEntity(u32 id)
{
    if (id >= entityCount) return;

    u32 last = entityCount - 1;
    if (id != last)
    {
        void **fields = getArchetypeFields(&sceneArchetype, 0);
        u32 fieldTotal = sceneArchetype.layout->count;
        for (u32 f = 0; f < fieldTotal; f++)
        {
            u32 size = sceneArchetype.layout->fields[f].size;
            u8 *base = (u8 *)fields[f];
            memcpy(base + id * size, base + last * size, size);
        }
    }
    entityCount--;
    sceneArchetype.arena[0].count = entityCount;

    if (entityCount == 0)
        currentInspectorState = EMPTY_VIEW;
    else if (inspectorEntityID >= entityCount)
        inspectorEntityID = entityCount - 1;

    // The selected index can now hold a different entity (the one moved into
    // the freed slot). The Inspector only refreshes its rotation boxes when the
    // index changes, so refresh them here or they keep the deleted entity's angles.
    if (entityCount > 0)
    {
        Vec3 eulerRadians = eulerFromQuat(rotations[inspectorEntityID]);
        EulerAnglesDegrees.x = degrees(eulerRadians.x);
        EulerAnglesDegrees.y = degrees(eulerRadians.y);
        EulerAnglesDegrees.z = degrees(eulerRadians.z);
    }
}

// Copies every field of one entity into a new entity and selects the copy.
static void duplicateSceneEntity(u32 id)
{
    if (id >= entityCount) return;
    if (entityCount >= entitySizeCache)
    {
        WARN("Cannot duplicate entity: reached maximum entity count (%u)", entitySizeCache);
        return;
    }

    u32 copy = entityCount;
    void **fields = getArchetypeFields(&sceneArchetype, 0);
    u32 fieldTotal = sceneArchetype.layout->count;
    for (u32 f = 0; f < fieldTotal; f++)
    {
        u32 size = sceneArchetype.layout->fields[f].size;
        u8 *base = (u8 *)fields[f];
        memcpy(base + copy * size, base + id * size, size);
    }

    // These two belong to one entity only, so the copy must not keep them.
    if (ecsSlotIDs)       ecsSlotIDs[copy]       = (u32)-1;
    if (sceneCameraFlags) sceneCameraFlags[copy] = false;

    // Nudge it sideways so the copy is not hidden inside the original.
    positions[copy].x += 1.0f;

    entityCount++;
    sceneArchetype.arena[0].count = entityCount;

    currentInspectorState = ENTITY_VIEW;
    inspectorEntityID     = copy;
}

// True if `needle` appears anywhere in `text`, ignoring upper/lower case.
// An empty needle matches everything.
static b8 containsNoCase(const c8 *text, const c8 *needle)
{
    if (needle[0] == '\0') return true;
    for (u32 start = 0; text[start] != '\0'; start++)
    {
        u32 k = 0;
        while (needle[k] != '\0' && text[start + k] != '\0'
               && tolower((unsigned char)text[start + k]) == tolower((unsigned char)needle[k]))
            k++;
        if (needle[k] == '\0') return true;
    }
    return false;
}

// The one list of things you can add to a scene. Shown in the top "Create"
// menu and behind the "+ Add" button in the Entities panel.
static void drawCreateEntityItems(void)
{
    if (ImGui::MenuItem("Empty Entity"))  addSceneEntity("Entity", NULL, SCENE_COLLIDER_NONE);
    ImGui::Separator();
    if (ImGui::MenuItem("Floor"))         addSceneFloor();
    if (ImGui::MenuItem("Box"))           addSceneEntity("Box", "Box", SCENE_COLLIDER_BOX);
    if (ImGui::MenuItem("Sphere"))        addSceneEntity("Sphere", "Sphere", SCENE_COLLIDER_SPHERE);
    if (ImGui::MenuItem("Plane"))         addSceneEntity("Plane", "Plane", SCENE_COLLIDER_NONE);
    ImGui::Separator();
    if (ImGui::MenuItem("Point Light"))   addSceneLight();
    if (ImGui::MenuItem("Camera"))        addSceneCamera();
}

// The "Scene" tab of the Entities panel: the entities saved in the scene.
static void drawSceneEntitiesTab(void)
{
    if (ImGui::Button("+ Add"))
        ImGui::OpenPopup("##AddEntityPopup");
    if (ImGui::BeginPopup("##AddEntityPopup"))
    {
        drawCreateEntityItems();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%u / %u entities", entityCount, entitySizeCache);

    // Rarely changed, so it is folded away instead of sitting above the list.
    if (ImGui::TreeNode("Scene size"))
    {
        ImGui::InputInt("Max Entity Size", &entitySize);
        ImGui::TreePop();
    }

    // One search box: matches the entity's name or its tag.
    static c8 searchText[64] = "";
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##EntitySearch", "Search name or tag...", searchText, sizeof(searchText));

    ImGui::Separator();

    // Delete and duplicate change the list, so they run after the loop.
    u32 deleteID    = NO_ENTITY;
    u32 duplicateID = NO_ENTITY;

    for (u32 i = 0; i < entityCount; i++)
    {
        const c8 *entityName = &names[i * MAX_NAME_SIZE];
        const c8 *entityTag  = entityTags ? &entityTags[i * 32] : "";
        if (!containsNoCase(entityName, searchText) && !containsNoCase(entityTag, searchText))
            continue;

        // What kind of thing it is, shown before the name.
        const c8 *kind = "";
        if (sceneCameraFlags && sceneCameraFlags[i]) kind = "[Camera] ";
        else if (isLight && isLight[i])              kind = "[Light] ";

        c8 label[320];
        snprintf(label, sizeof(label), "%s%s", kind,
                 (entityName[0] == '\0') ? "(no name)" : entityName);

        ImGui::PushID((int)i);

        b8 selected = (currentInspectorState == ENTITY_VIEW && inspectorEntityID == i);
        b8 clicked = ImGui::Selectable(label, selected, ImGuiSelectableFlags_AllowOverlap);
        if (clicked)
        {
            // The Inspector notices the new id and refreshes its rotation fields.
            currentInspectorState = ENTITY_VIEW;
            inspectorEntityID = i;
        }

        if (ImGui::BeginPopupContextItem("##EntityMenu"))
        {
            if (ImGui::MenuItem("Duplicate")) duplicateID = i;
            if (ImGui::MenuItem("Delete"))    deleteID = i;
            ImGui::EndPopup();
        }

        // Archetype, tag and "off" marker, dimmed, on the same row.
        if (archetypeIDs && archetypeIDs[i] < g_archRegistry.count)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", g_archRegistry.entries[archetypeIDs[i]].name);
        }
        if (entityTag[0] != '\0')
        {
            ImGui::SameLine();
            ImGui::TextDisabled("#%s", entityTag);
        }
        if (isActive && !isActive[i])
        {
            ImGui::SameLine();
            ImGui::TextDisabled("(off)");
        }

        ImGui::PopID();
    }

    // Delete key removes the selected entity while this panel has focus.
    if (ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive()
        && ImGui::IsKeyPressed(ImGuiKey_Delete)
        && currentInspectorState == ENTITY_VIEW)
        deleteID = inspectorEntityID;

    if (duplicateID != NO_ENTITY) duplicateSceneEntity(duplicateID);
    if (deleteID != NO_ENTITY)    deleteSceneEntity(deleteID);

    if (entityCount == 0)
        ImGui::TextDisabled("The scene is empty. Press + Add.");
}

// One panel for both lists: "Scene" is what the scene file holds, "Runtime" is
// what exists while the game runs.
static void drawSceneListWindow()
{
    ImGui::Begin("Entities");

    if (ImGui::BeginTabBar("##EntitiesTabs", ImGuiTabBarFlags_DrawSelectedOverline))
    {
        // A request selects a tab for one frame; after that the user's choice stands.
        ImGuiTabItemFlags sceneFlags   = ImGuiTabItemFlags_None;
        ImGuiTabItemFlags runtimeFlags = ImGuiTabItemFlags_None;
        if (g_entitiesTabRequest == ENTITIES_TAB_SCENE)   sceneFlags   = ImGuiTabItemFlags_SetSelected;
        if (g_entitiesTabRequest == ENTITIES_TAB_RUNTIME) runtimeFlags = ImGuiTabItemFlags_SetSelected;
        g_entitiesTabRequest = ENTITIES_TAB_NONE;

        if (ImGui::BeginTabItem("Scene", NULL, sceneFlags))
        {
            drawSceneEntitiesTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Runtime", NULL, runtimeFlags))
        {
            drawRuntimeEntitiesTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

//=====================================================================================================================
// Inspector layout helpers
//
// Every row is "label on the left in a fixed-width column, the widget fills the
// rest". In a very narrow panel the label moves above its widget instead, so
// nothing is squeezed or cut off.

static const f32 INSPECTOR_LABEL_CHARS   = 11.0f;   // width of the label column, in characters of the font
static const f32 INSPECTOR_STACK_BELOW   = 310.0f;  // content narrower than this: label above the widget (X Y Z fields would get too small)
static const f32 INSPECTOR_MARKER_WIDTH  = 14.0f;   // the coloured X / Y / Z box before a field
static const f32 INSPECTOR_FIELD_PAD_X   = 4.0f;    // tighter frame padding, so numbers fit in narrow fields

static const f32 RESET_TO_ZERO[3] = {0.0f, 0.0f, 0.0f};
static const f32 RESET_TO_ONE[3]  = {1.0f, 1.0f, 1.0f};
static const f32 RESET_TO_DOWN[3] = {0.0f, -1.0f, 0.0f};

static f32 inspectorLabelColumnWidth(void)
{
    return ImGui::CalcTextSize("0").x * INSPECTOR_LABEL_CHARS;
}

// Copies `label` into `out`, cut short with ".." if it is wider than maxWidth.
// Returns true when it had to be cut.
static b8 fitLabelToWidth(const c8 *label, f32 maxWidth, c8 *out, u32 outSize)
{
    snprintf(out, outSize, "%s", label);
    if (ImGui::CalcTextSize(out).x <= maxWidth) return false;

    u32 length = (u32)strlen(out);
    while (length > 1)
    {
        length--;
        snprintf(out, outSize, "%.*s..", (int)length, label);
        if (ImGui::CalcTextSize(out).x <= maxWidth) break;
    }
    return true;
}

// Draws a row's label and leaves the cursor where the widget goes, with the next
// widget set to fill the rest of the row. An empty label gives an empty column
// (for a second line of widgets under the first). Returns true if the label
// text was clicked.
static b8 inspectorLabel(const c8 *label)
{
    b8 stacked = ImGui::GetContentRegionAvail().x < INSPECTOR_STACK_BELOW;
    b8 clicked = false;

    if (stacked)
    {
        if (label[0] != '\0')
        {
            ImGui::TextUnformatted(label);
            clicked = ImGui::IsItemClicked();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        return clicked;
    }

    f32 rowStartX   = ImGui::GetCursorPosX();
    f32 columnWidth = inspectorLabelColumnWidth();
    if (label[0] == '\0')
    {
        // Empty column: stay on this new line and start the widget in the second
        // column. (SameLine here would pull it up onto the previous row.)
        ImGui::SetCursorPosX(rowStartX + columnWidth);
        ImGui::SetNextItemWidth(-FLT_MIN);
        return false;
    }

    ImGui::AlignTextToFramePadding();
    c8 shown[64];
    b8 cut = fitLabelToWidth(label, columnWidth - ImGui::GetStyle().ItemSpacing.x, shown, sizeof(shown));
    ImGui::TextUnformatted(shown);
    clicked = ImGui::IsItemClicked();
    if (cut && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", label);
    ImGui::SameLine();
    ImGui::SetCursorPosX(rowStartX + columnWidth);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return clicked;
}

// Short grey help text under a row, wrapped to the panel width.
static void inspectorHelp(const c8 *text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// Three drag fields in one row, each behind a coloured X, Y or Z box.
// Clicking a box puts that one value back to its reset value; clicking the label
// resets all three. Edits the three floats in place. Returns true if any changed.
// minValue = maxValue = 0 means no limit.
static b8 inspectorVec3Row(const c8 *label, f32 *values, f32 dragSpeed, f32 minValue, f32 maxValue,
                           const f32 *resetTo, const c8 *format)
{
    static const c8 *AXIS_NAMES[3] = {"X", "Y", "Z"};
    static const ImVec4 AXIS_COLOURS[3] = {
        ImVec4(0.62f, 0.27f, 0.27f, 1.0f),
        ImVec4(0.30f, 0.55f, 0.32f, 1.0f),
        ImVec4(0.27f, 0.42f, 0.68f, 1.0f),
    };
    static const ImVec4 AXIS_COLOURS_HOVER[3] = {
        ImVec4(0.78f, 0.34f, 0.34f, 1.0f),
        ImVec4(0.38f, 0.70f, 0.40f, 1.0f),
        ImVec4(0.34f, 0.54f, 0.85f, 1.0f),
    };

    b8 changed = false;
    ImGui::PushID(label);

    if (inspectorLabel(label))
    {
        for (u32 i = 0; i < 3; i++) values[i] = resetTo[i];
        changed = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("Click to reset %s", label);
    }

    f32 spacing  = ImGui::GetStyle().ItemInnerSpacing.x;
    f32 fieldWidth = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f - INSPECTOR_MARKER_WIDTH;
    if (fieldWidth < 1.0f) fieldWidth = 1.0f;

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(INSPECTOR_FIELD_PAD_X, ImGui::GetStyle().FramePadding.y));
    for (u32 i = 0; i < 3; i++)
    {
        if (i > 0) ImGui::SameLine(0.0f, spacing);
        ImGui::PushID((int)i);

        ImGui::PushStyleColor(ImGuiCol_Button,        AXIS_COLOURS[i]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, AXIS_COLOURS_HOVER[i]);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  AXIS_COLOURS_HOVER[i]);
        if (ImGui::Button(AXIS_NAMES[i], ImVec2(INSPECTOR_MARKER_WIDTH, 0.0f)))
        {
            values[i] = resetTo[i];
            changed = true;
        }
        ImGui::PopStyleColor(3);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Reset %s to %g", AXIS_NAMES[i], resetTo[i]);

        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetNextItemWidth(fieldWidth);
        if (ImGui::DragFloat("##v", &values[i], dragSpeed, minValue, maxValue, format))
            changed = true;

        ImGui::PopID();
    }
    ImGui::PopStyleVar();

    ImGui::PopID();
    return changed;
}

// A collapsible section header. If removeClicked is not NULL, a small "Remove"
// button sits at the right end of the header and sets *removeClicked when pressed.
// Returns true when the section is open.
static b8 inspectorSection(const c8 *title, b8 *removeClicked)
{
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen;
    if (removeClicked) flags |= ImGuiTreeNodeFlags_AllowOverlap;

    ImVec2 headerPos  = ImGui::GetCursorScreenPos();
    f32    rightEdge  = headerPos.x + ImGui::GetContentRegionAvail().x;
    b8     open       = ImGui::CollapsingHeader(title, flags);
    f32    headerHigh = ImGui::GetItemRectSize().y;

    if (!removeClicked) return open;

    const c8 *buttonText = "Remove";
    const f32 BUTTON_PAD_Y = 2.0f;
    f32 buttonWidth  = ImGui::CalcTextSize(buttonText).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    f32 buttonHeight = ImGui::GetFontSize() + BUTTON_PAD_Y * 2.0f;

    ImGui::PushID(title);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, BUTTON_PAD_Y));
    ImGui::SetCursorScreenPos(ImVec2(rightEdge - buttonWidth - 4.0f, headerPos.y + (headerHigh - buttonHeight) * 0.5f));
    if (ImGui::Button(buttonText))
        *removeClicked = true;
    ImGui::PopStyleVar();
    ImGui::PopID();

    // The button is shorter than the header, so put the cursor back below the header.
    ImGui::SetCursorScreenPos(ImVec2(headerPos.x, headerPos.y + headerHigh + ImGui::GetStyle().ItemSpacing.y));
    return open;
}

//=====================================================================================================================
// Material controls, shared by the Inspector and the Resource Manager

// The Resource Manager's "Save Preset" button shows when the material differs from the
// remembered clean state. Remember it when a material is first shown, before any edit,
// so an edit made in either panel can be saved as a preset from the other.
static void materialRememberCleanState(u32 matIdx)
{
    if (g_matCleanIdx == (i32)matIdx) return;
    g_matCleanState = resources->materialBuffer[matIdx];
    g_matCleanIdx   = (i32)matIdx;
}

// The editable controls of one material: the four texture slots, colour, metallic,
// roughness, emissive and opacity, with the ranges the material editor has always had.
// One function for both panels, so they cannot drift apart. The material is edited in
// place in resources->materialBuffer; there is no separate apply step (the scene's
// material block is written from that buffer on save, and "Save Preset" is in the
// Resource Manager). compact: the texture slots sit under a collapsed "Textures" node,
// for the narrow Inspector.
static void drawMaterialControls(Material *mat, b8 compact)
{
    b8 showTextures = true;
    if (compact)
        showTextures = ImGui::TreeNode("Textures");
    if (showTextures)
    {
        drawTextureSelector("Albedo",    &mat->albedoTex,    "##RegAlb");
        drawTextureSelector("Normal",    &mat->normalTex,    "##RegNrm");
        drawTextureSelector("Metallic",  &mat->metallicTex,  "##RegMet");
        drawTextureSelector("Roughness", &mat->roughnessTex, "##RegRou");
        if (compact) ImGui::TreePop();
    }

    inspectorLabel("Colour");
    ImGui::ColorEdit3("##matColour", (f32 *)&mat->colour);
    inspectorLabel("Metallic");
    ImGui::SliderFloat("##matMetal", &mat->metallic, 0.0f, 1.0f);
    inspectorLabel("Roughness");
    ImGui::SliderFloat("##matRough", &mat->roughness, 0.0f, 1.0f);
    inspectorLabel("Emissive");
    ImGui::SliderFloat("##matEmit", &mat->emissive, 0.0f, 10.0f);
    inspectorLabel("Opacity");
    ImGui::SliderFloat("##matOpacity", &mat->transparency, 0.0f, 1.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Model opacity/transparency (0 = invisible, 1 = opaque).\nAlpha cutoff is controlled per-texture in the Textures tab.");
}

// How many scene entities are drawn with this material: those assigned it, and those
// with no assignment whose model uses it for some mesh.
static u32 countEntitiesUsingMaterial(u32 matIdx)
{
    u32 users = 0;
    for (u32 id = 0; id < entityCount; id++)
    {
        u32 assigned = entityMaterialIDs ? entityMaterialIDs[id] : (u32)-1;
        if (assigned != (u32)-1)
        {
            if (assigned == matIdx) users++;
            continue;
        }
        u32 modelID = modelIDs[id];
        if (modelID >= resources->modelUsed) continue;
        const Model *model = &resources->modelBuffer[modelID];
        for (u32 m = 0; m < model->meshCount; m++)
        {
            if (model->materialIndices[m] == matIdx)
            {
                users++;
                break;
            }
        }
    }
    return users;
}

// The name a material is registered under, or NULL when it has none (a material made
// by the scene file alone has no name in the name map).
static const c8 *materialNameOf(u32 matIdx)
{
    for (u32 i = 0; i < resources->materialIDs.capacity; i++)
    {
        if (!resources->materialIDs.pairs[i].occupied) continue;
        if (*(u32 *)resources->materialIDs.pairs[i].value == matIdx)
            return (const c8 *)resources->materialIDs.pairs[i].key;
    }
    return NULL;
}

// Adds a copy of material srcIdx to the resource manager under a name that is not taken
// yet: wantedName, or wantedName followed by " 2", " 3", ... Same registration as the
// Resource Manager's other ways to add a material: next free slot of the buffer, an entry
// in the name map, materialUsed up by one. Returns the new index, or (u32)-1 after an
// ERROR (bad source, or the buffer is full); nothing is written then.
static u32 addMaterialCopy(u32 srcIdx, const c8 *wantedName)
{
    if (!resources || srcIdx >= resources->materialUsed)
    {
        ERROR("Material copy: source material %u does not exist", srcIdx);
        return (u32)-1;
    }
    if (resources->materialUsed >= resources->materialCount)
    {
        ERROR("Material copy: the material buffer is full (%u of %u slots). Nothing was copied.",
              resources->materialUsed, resources->materialCount);
        return (u32)-1;
    }

    // The map's keys are fixed-size buffers, so the name goes into a zeroed one.
    c8 finalName[MAX_NAME_SIZE];
    memset(finalName, 0, sizeof(finalName));
    snprintf(finalName, sizeof(finalName), "%s", wantedName);
    for (u32 attempt = 2; attempt < 10000; attempt++)
    {
        u32 taken = 0;
        if (!findInMap(&resources->materialIDs, finalName, &taken)) break;
        const u32 SUFFIX_ROOM = 12;   // " " + up to 10 digits + terminator
        memset(finalName, 0, sizeof(finalName));
        snprintf(finalName, sizeof(finalName), "%.*s %u", (int)(MAX_NAME_SIZE - SUFFIX_ROOM), wantedName, attempt);
    }

    u32 newIdx = resources->materialUsed;
    resources->materialBuffer[newIdx] = resources->materialBuffer[srcIdx];
    if (!insertMap(&resources->materialIDs, finalName, &newIdx))
    {
        ERROR("Material copy: could not register the name '%.80s'. Nothing was copied.", finalName);
        return (u32)-1;
    }
    resources->materialUsed++;
    INFO("Copied material %u to '%.80s' (slot %u)", srcIdx, finalName, newIdx);
    return newIdx;
}

// "Make unique": gives the entity its own copy of the material it shows now, named
// "<material> (<entity>)", as its per-entity material. Other entities keep the original.
// The copy edits freely; it stays in the resource list if this is undone.
static void makeEntityMaterialUnique(u32 eid, u32 currentMatIdx)
{
    if (!entityMaterialIDs)
    {
        ERROR("Make unique: this scene has no per-entity material field");
        return;
    }
    const c8 *original = materialNameOf(currentMatIdx);
    c8 originalText[64];
    if (original) snprintf(originalText, sizeof(originalText), "%s", original);
    else          snprintf(originalText, sizeof(originalText), "Material_%u", currentMatIdx);

    const c8 *entityName = &names[eid * MAX_NAME_SIZE];
    c8 entityText[64];
    if (entityName[0] != '\0') snprintf(entityText, sizeof(entityText), "%s", entityName);
    else                       snprintf(entityText, sizeof(entityText), "entity %u", eid);

    c8 wanted[160];
    snprintf(wanted, sizeof(wanted), "%s (%s)", originalText, entityText);
    u32 copy = addMaterialCopy(currentMatIdx, wanted);
    if (copy == (u32)-1) return;   // ERROR already logged; the entity keeps its material
    entityMaterialIDs[eid] = copy;
}

//=====================================================================================================================
// Raw SoA fields

// The Transform, Render and Body columns hold store ids. Shown read-only as slot and
// generation: a float or integer widget would let a click point the row at someone else's
// slot. Returns false if this is not a store id field.
static bool drawStoreIdField(const c8 *fieldName, u32 fieldSize, const void *ptr)
{
    if (fieldSize != sizeof(u32)) return false;
    bool isStoreId = strcmp(fieldName, "Transform") == 0 || strcmp(fieldName, "Render") == 0
                  || strcmp(fieldName, "Body") == 0;
    if (!isStoreId) return false;

    // All three id types pack the same way (slot in the low bits, generation above), so one
    // raw read serves them; it is the one place the editor treats an id as a number on purpose.
    u32 value = *(const u32 *)ptr;
    inspectorLabel(fieldName);
    if (value == STORE_ID_INVALID_VALUE)
        ImGui::TextDisabled("none");
    else
        ImGui::Text("slot %u / gen %u", value & TRANSFORM_INDEX_MASK, value >> TRANSFORM_INDEX_BITS);
    return true;
}

// Render an editable widget for a single SoA field of the selected entity.
// Uses field size + name heuristics to pick the right ImGui widget.
static void drawSoAField(const c8 *fieldName, u32 fieldSize, void *ptr)
{
    if (drawStoreIdField(fieldName, fieldSize, ptr)) return;

    if (fieldSize == sizeof(b8))
    {
        inspectorLabel(fieldName);
        bool v = *(b8 *)ptr;
        if (ImGui::Checkbox("##v", &v))
            *(b8 *)ptr = (b8)v;
        return;
    }

    if (fieldSize >= 64)  // c8[] string buffer
    {
        inspectorLabel(fieldName);
        ImGui::InputText("##v", (c8 *)ptr, (size_t)fieldSize);
        return;
    }

    if (fieldSize == sizeof(Vec4))
    {
        inspectorLabel(fieldName);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(INSPECTOR_FIELD_PAD_X, ImGui::GetStyle().FramePadding.y));
        ImGui::DragFloat4("##v", (f32 *)ptr, 0.001f, 0.0f, 0.0f, "%.2f");
        ImGui::PopStyleVar();
        return;
    }

    if (fieldSize == sizeof(Vec3))
    {
        inspectorVec3Row(fieldName, (f32 *)ptr, 0.01f, 0.0f, 0.0f, RESET_TO_ZERO, "%.2f");
        return;
    }

    if (fieldSize == sizeof(Vec2))
    {
        inspectorLabel(fieldName);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(INSPECTOR_FIELD_PAD_X, ImGui::GetStyle().FramePadding.y));
        ImGui::DragFloat2("##v", (f32 *)ptr, 0.01f, 0.0f, 0.0f, "%.2f");
        ImGui::PopStyleVar();
        return;
    }

    if (fieldSize == sizeof(u32))
    {
        // Heuristic: name ends in "ID", "id", "Handle", "Index", "Count" → treat as uint
        u32 nameLen = (u32)strlen(fieldName);
        bool isUint = (nameLen >= 2 && strcmp(fieldName + nameLen - 2, "ID") == 0)
                   || (nameLen >= 2 && strcmp(fieldName + nameLen - 2, "id") == 0)
                   || (nameLen >= 5 && strcmp(fieldName + nameLen - 5, "Index") == 0)
                   || (nameLen >= 5 && strcmp(fieldName + nameLen - 5, "Count") == 0)
                   || (nameLen >= 6 && strcmp(fieldName + nameLen - 6, "Handle") == 0)
                   || strstr(fieldName, "Shader") != nullptr;
        inspectorLabel(fieldName);
        if (isUint)
        {
            i32 v = (i32)*(u32 *)ptr;
            if (ImGui::InputInt("##v", &v))
                *(u32 *)ptr = (u32)(v < 0 ? 0 : v);
        }
        else
        {
            ImGui::DragFloat("##v", (f32 *)ptr, 0.01f);
        }
        return;
    }

    // Fallback — show as hex dump
    ImGui::TextDisabled("%s  (%u bytes)", fieldName, fieldSize);
}

// Every SoA field of the sceneArchetype for one entity. Debug view: it is the
// same data as the controls above, in raw form.
static void drawSoARawFields(u32 entityID)
{
    void **fields = getArchetypeFields(&sceneArchetype, 0);
    StructLayout *layout = sceneArchetype.layout;
    if (!fields || !layout || entityID >= sceneArchetype.arena[0].count)
        return;

    ImGui::PushID((int)entityID + 10000);

    for (u32 f = 0; f < layout->count; f++)
    {
        const c8 *fname = layout->fields[f].name;
        u32       fsize = layout->fields[f].size;
        void     *ptr   = (u8 *)fields[f] + (u64)fsize * entityID;

        // A binary block: a text box here would let typing corrupt it. The Data section edits it.
        if (fname && strcmp(fname, SCENE_FIELD_VALUES_NAME) == 0)
        {
            ImGui::TextDisabled("%s  (%u bytes, edited in Data)", fname, fsize);
            continue;
        }

        ImGui::PushID((int)f);
        drawSoAField(fname, fsize, ptr);
        ImGui::PopID();
    }

    ImGui::PopID();
}

//=====================================================================================================================
// Entity data values: per scene entity, a value for each of its archetype's own fields
// (Health, Speed, ...), kept in the entity's "fieldValues" block (format in druid.h).
// The Inspector's "Data" section edits them; play start writes them into the archetype row.

// The entity's value block, or NULL when the scene has none.
static u8 *entityDataBlock(u32 eid)
{
    if (!entityFieldValues || eid >= entityCount) return nullptr;
    return entityFieldValues + (u64)SCENE_FIELD_VALUES_SIZE * eid;
}

// Store one value for the entity. The Inspector's Data rows and the self-test both come here.
// Logs an ERROR and returns false when it cannot (no block, no room, corrupt block).
static b8 entityDataSetValue(u32 eid, const c8 *fieldName, const c8 *type, const void *value, u32 size)
{
    u8 *block = entityDataBlock(eid);
    if (!block)
    {
        ERROR("Data: entity %u has no data block; '%s' was not stored", eid, fieldName);
        return false;
    }
    return fieldValuesSet(block, fieldName, type, value, size);
}

static b8 archetypeHasField(u32 archID, const c8 *fieldName)
{
    if (archID >= g_archRegistry.count) return false;
    const StructLayout *layout = &g_archRegistry.entries[archID].layout;
    for (u32 f = 0; f < layout->count && layout->fields; f++)
    {
        if (layout->fields[f].name && strcmp(layout->fields[f].name, fieldName) == 0) return true;
    }
    return false;
}

// Does a saved value fit this field as it is now? Same size, and the same type when both know it.
static b8 savedValueFitsField(const FieldValueInfo *saved, const c8 *fieldType, u32 fieldSize)
{
    if (saved->size != fieldSize) return false;
    if (saved->type[0] == '\0' || fieldType[0] == '\0') return true;
    return strcmp(saved->type, fieldType) == 0;
}

// The rule when an entity's archetype changes (or is removed, newArchID = -1): values whose
// name, size and type match a field of the new archetype are kept (an Enemy and a Player that
// both have Health keep it), every other value is dropped, named in one INFO line. So nothing
// stale stays attached silently.
// Defaults: the new archetype's other fields start with no value (zero in the row). A default
// source, such as a prefab of the new archetype, would be stamped into the block here.
static void entityDataOnArchetypeChanged(u32 eid, u32 newArchID)
{
    u8 *block = entityDataBlock(eid);
    if (!block) return;

    FieldValueList list;
    c8 why[128];
    if (!fieldValuesParse(block, &list, why, sizeof(why)))
    {
        ERROR("Data: entity %u had corrupt data values (%s); cleared", eid, why);
        memset(block, 0, SCENE_FIELD_VALUES_SIZE);
        return;
    }

    c8 dropped[256] = "";
    u32 droppedCount = 0;
    for (u32 i = 0; i < list.count; i++)
    {
        const FieldValueInfo *saved = &list.items[i];
        b8 keep = false;
        if (newArchID < g_archRegistry.count)
        {
            const StructLayout *layout = &g_archRegistry.entries[newArchID].layout;
            for (u32 f = 0; f < layout->count && layout->fields; f++)
            {
                if (!layout->fields[f].name || strcmp(layout->fields[f].name, saved->name) != 0) continue;
                keep = savedValueFitsField(saved, archetypeFieldType(newArchID, saved->name), layout->fields[f].size);
                break;
            }
        }
        if (keep) continue;
        size_t used = strlen(dropped);
        snprintf(dropped + used, sizeof(dropped) - used, "%s%s", droppedCount > 0 ? ", " : "", saved->name);
        droppedCount++;
        fieldValuesRemove(block, saved->name);   // the list's offsets are stale now, names are not
    }
    if (droppedCount > 0)
        INFO("Data: '%.63s' dropped %u value(s) that do not fit its new archetype: %s",
             &names[eid * MAX_NAME_SIZE], droppedCount, dropped);
}

// "Keep" during play: values to copy into their entity's saved data when play stops (Stop puts
// the pre-play scene back, so they are written after that).
struct KeptValue
{
    u32 sceneID;
    c8  name[FIELD_VALUE_NAME_MAX];
    c8  type[FIELD_VALUE_TYPE_MAX];
    u32 size;
    u8  value[SCENE_FIELD_VALUES_SIZE];
};
// ponytail: a fixed list; a Keep beyond it logs an ERROR. Plenty for hand-picked values.
static const u32 KEPT_VALUES_MAX = 32;
static KeptValue g_keptValues[KEPT_VALUES_MAX];
static u32       g_keptValueCount = 0;

// Remember a live value for its entity. The same entity and field again replaces the earlier one.
static b8 entityDataKeepLiveValue(u32 sceneID, const c8 *fieldName, const c8 *type, const void *value, u32 size)
{
    if (size == 0 || size > SCENE_FIELD_VALUES_SIZE || strlen(fieldName) >= FIELD_VALUE_NAME_MAX
        || strlen(type) >= FIELD_VALUE_TYPE_MAX)
    {
        ERROR("Data: '%s' (%u bytes) cannot be kept", fieldName, size);
        return false;
    }
    KeptValue *slot = nullptr;
    for (u32 i = 0; i < g_keptValueCount; i++)
    {
        if (g_keptValues[i].sceneID == sceneID && strcmp(g_keptValues[i].name, fieldName) == 0)
            slot = &g_keptValues[i];
    }
    if (!slot)
    {
        if (g_keptValueCount >= KEPT_VALUES_MAX)
        {
            ERROR("Data: already keeping %u values; '%s' was not kept", KEPT_VALUES_MAX, fieldName);
            return false;
        }
        slot = &g_keptValues[g_keptValueCount++];
    }
    slot->sceneID = sceneID;
    snprintf(slot->name, sizeof(slot->name), "%s", fieldName);
    snprintf(slot->type, sizeof(slot->type), "%s", type);
    slot->size = size;
    memcpy(slot->value, value, size);
    INFO("Data: '%s' will be kept when play stops", fieldName);
    return true;
}

// Called once the pre-play scene is back: writes the kept values into the saved data.
static void entityDataApplyKeptValues(void)
{
    for (u32 i = 0; i < g_keptValueCount; i++)
    {
        const KeptValue *kept = &g_keptValues[i];
        if (kept->sceneID >= entityCount)
        {
            ERROR("Data: kept '%s' belongs to entity %u, which is not in the scene; not kept",
                  kept->name, kept->sceneID);
            continue;
        }
        if (entityDataSetValue(kept->sceneID, kept->name, kept->type, kept->value, kept->size))
            INFO("Data: kept '%s' for '%.63s'", kept->name, &names[kept->sceneID * MAX_NAME_SIZE]);
    }
    g_keptValueCount = 0;
}

//=====================================================================================================================
// Inspector sections, in the order they are shown

// Name, active tick, tag, and the Goto and Delete buttons.
// Returns true if the entity was deleted (the caller must stop drawing it).
static b8 drawInspectorHeader(u32 eid)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##Name", "Name", &names[eid * MAX_NAME_SIZE], MAX_NAME_SIZE);

    inspectorLabel("Active");
    bool active = (bool)isActive[eid];
    if (ImGui::Checkbox("##Active", &active))
        isActive[eid] = (b8)active;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("An inactive entity is not drawn and has no physics.");

    if (entityTags)
    {
        inspectorLabel("Tag");
        ImGui::InputTextWithHint("##Tag", "none", &entityTags[eid * 32], 32);
    }

    // Two buttons share the row, half each.
    f32 halfWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Goto", ImVec2(halfWidth, 0.0f)))
    {
        Vec3 entityPos = positions[eid];
        Vec3 camPos    = { entityPos.x, entityPos.y + 2.0f, entityPos.z + 5.0f };
        Vec3 dir       = v3Norm(v3Sub(entityPos, camPos));
        yaw            = atan2f(dir.x, -dir.z);
        currentPitch   = asinf(dir.y);
        Vec4 yawQ      = quatFromAxisAngle(v3Up, yaw);
        Vec4 pitchQ    = quatFromAxisAngle(v3Right, currentPitch);
        sceneCam.pos         = camPos;
        sceneCam.orientation = quatNormalize(quatMul(yawQ, pitchQ));
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move the editor camera to this entity");
    ImGui::SameLine();
    b8 deleted = false;
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.15f, 0.15f, 1.0f));
    if (ImGui::Button("Delete", ImVec2(halfWidth, 0.0f)))
    {
        deleteSceneEntity(eid);
        deleted = true;
    }
    ImGui::PopStyleColor();
    return deleted;
}

static void drawInspectorTransform(u32 eid)
{
    if (!inspectorSection("Transform", NULL)) return;

    inspectorVec3Row("Position", (f32 *)&positions[eid], 0.01f, 0.0f, 0.0f, RESET_TO_ZERO, "%.2f");
    if (inspectorVec3Row("Rotation", (f32 *)&EulerAnglesDegrees, 0.5f, 0.0f, 0.0f, RESET_TO_ZERO, "%.1f"))
    {
        Vec3 eulerRadians = { radians(EulerAnglesDegrees.x),
                              radians(EulerAnglesDegrees.y),
                              radians(EulerAnglesDegrees.z) };
        rotations[eid] = quatFromEuler(eulerRadians);
    }
    inspectorVec3Row("Scale", (f32 *)&scales[eid], 0.01f, 0.0f, 0.0f, RESET_TO_ONE, "%.2f");
}

// The shader combo row. The shader is stored as a GL handle, so the name is found by search.
static void drawInspectorShaderRow(u32 eid)
{
    if (!shaderHandles) return;

    const c8 *currentShaderName = "None";
    for (u32 si = 0; si < resources->shaderIDs.capacity; si++)
    {
        if (!resources->shaderIDs.pairs[si].occupied) continue;
        u32 idx = *(u32 *)resources->shaderIDs.pairs[si].value;
        if (resources->shaderHandles[idx] == shaderHandles[eid])
        { currentShaderName = (const c8 *)resources->shaderIDs.pairs[si].key; break; }
    }

    inspectorLabel("Shader");
    if (!ImGui::BeginCombo("##shader", currentShaderName)) return;

    for (u32 si = 0; si < resources->shaderIDs.capacity; si++)
    {
        if (!resources->shaderIDs.pairs[si].occupied) continue;
        const c8 *sname  = (const c8 *)resources->shaderIDs.pairs[si].key;
        u32 idx          = *(u32 *)resources->shaderIDs.pairs[si].value;
        u32 shandle      = resources->shaderHandles[idx];
        bool isSel       = (shaderHandles[eid] == shandle);
        if (ImGui::Selectable(sname, isSel))
            shaderHandles[eid] = shandle;
        if (isSel) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
}

// Model stats, collapsed by default: useful but not primary.
static void drawInspectorModelInfo(u32 eid)
{
    u32 currentModelID = modelIDs[eid];
    if (currentModelID >= resources->modelUsed || !ImGui::TreeNode("Model Info")) return;

    Model *infoModel = &resources->modelBuffer[currentModelID];
    ImGui::Text("ID %u  |  Meshes %u  |  Materials %u",
                currentModelID, infoModel->meshCount, infoModel->materialCount);
    u32 totalTris = 0;
    for (u32 i = 0; i < infoModel->meshCount; i++)
    {
        u32 mi = infoModel->meshIndices[i];
        if (mi < resources->meshUsed) totalTris += resources->meshBuffer[mi].drawCount / 3;
    }
    ImGui::Text("Triangles: %u", totalTris);
    if (ImGui::TreeNode("Mesh Breakdown"))
    {
        for (u32 i = 0; i < infoModel->meshCount; i++)
        {
            u32 mi  = infoModel->meshIndices[i];
            u32 mat = (i < infoModel->materialCount) ? infoModel->materialIndices[i] : (u32)-1;
            if (mi >= resources->meshUsed) { ImGui::TextDisabled("Mesh %u: invalid", i); continue; }
            u32 tris = resources->meshBuffer[mi].drawCount / 3;
            if (mat == (u32)-1) ImGui::Text("Mesh %u: %u tris, no mat", i, tris);
            else                ImGui::Text("Mesh %u: %u tris, mat %u", i, tris, mat);
        }
        ImGui::TreePop();
    }
    ImGui::TreePop();
}

// The material combo, an Edit button, and a read-only summary of the material in use.
static void drawInspectorMaterial(u32 eid)
{
    u32 modelID = modelIDs[eid];
    u32 defaultMaterialIndex = (u32)-1;
    if (modelID < resources->modelUsed)
    {
        Model *model = &resources->modelBuffer[modelID];
        if (model->meshCount > 0)
            defaultMaterialIndex = model->materialIndices[0];
    }

    // Current effective material
    u32 assignedID = entityMaterialIDs ? entityMaterialIDs[eid] : (u32)-1;
    u32 effectiveIdx = (assignedID != (u32)-1) ? assignedID : defaultMaterialIndex;

    // Find current material name for the combo preview
    const c8 *comboPreview = "(none)";
    if (effectiveIdx == defaultMaterialIndex && assignedID == (u32)-1)
        comboPreview = "Default";
    if (effectiveIdx < resources->materialUsed)
    {
        const c8 *registeredName = materialNameOf(effectiveIdx);
        if (registeredName) comboPreview = registeredName;
    }

    // Material assignment dropdown. The Edit button sits under it, so a long
    // material name gets the whole row.
    inspectorLabel("Material");
    if (ImGui::BeginCombo("##matAssign", comboPreview))
    {
        // Default option (use model's own material)
        bool defSel = (assignedID == (u32)-1);
        if (ImGui::Selectable("Default (model)", defSel))
        {
            if (entityMaterialIDs) entityMaterialIDs[eid] = (u32)-1;
        }
        if (defSel) ImGui::SetItemDefaultFocus();
        ImGui::Separator();
        // All named materials from registry
        for (u32 i = 0; i < resources->materialIDs.capacity; i++)
        {
            if (!resources->materialIDs.pairs[i].occupied) continue;
            u32 idx = *(u32 *)resources->materialIDs.pairs[i].value;
            if (idx >= resources->materialUsed) continue;
            const c8 *mname = (const c8 *)resources->materialIDs.pairs[i].key;
            bool sel = (assignedID == idx);
            ImGui::PushID((int)idx);
            if (ImGui::Selectable(mname, sel))
            {
                if (entityMaterialIDs) entityMaterialIDs[eid] = idx;
            }
            if (sel) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", comboPreview);   // the full name, in case the row cut it short

    if (effectiveIdx >= resources->materialUsed) return;

    // The same controls as the Resource Manager's material editor, on the same buffer.
    // The Open button stays: it jumps to the preview, "Save Preset" and "Load Preset".
    materialRememberCleanState(effectiveIdx);
    Material *mat = &resources->materialBuffer[effectiveIdx];
    drawMaterialControls(mat, true);

    inspectorLabel("");
    if (ImGui::Button("Open material editor##matEdit"))
    {
        g_selectedMaterialIdx = (i32)effectiveIdx;
        showResourceManager   = true;
        g_resourceManagerTab  = 3;
    }

    // A material is shared by everything that uses it.
    u32 users = countEntitiesUsingMaterial(effectiveIdx);
    c8 sharedText[160];
    if (assignedID == (u32)-1 && users > 1)
        snprintf(sharedText, sizeof(sharedText),
                 "This is the model's own material, used by %u entities. Editing it changes them all.", users);
    else if (assignedID == (u32)-1)
        snprintf(sharedText, sizeof(sharedText), "This is the model's own material. Only this entity uses it.");
    else if (users > 1)
        snprintf(sharedText, sizeof(sharedText), "Shared by %u entities. Editing it changes them all.", users);
    else
        snprintf(sharedText, sizeof(sharedText), "Unique to this entity. Only it uses this material.");
    inspectorHelp(sharedText);

    // Shared: offer a private copy. Already unique: nothing to offer, so no button.
    if (users > 1 && ImGui::Button("Make unique##matUnique", ImVec2(-FLT_MIN, 0.0f)))
        makeEntityMaterialUnique(eid, effectiveIdx);
    if (users > 1 && ImGui::IsItemHovered())
        ImGui::SetTooltip("Give this entity its own copy of the material, so editing it\nchanges only this entity.");

    // The way back to the model's own material (the picker's "Default (model)" does the same).
    if (assignedID != (u32)-1 && entityMaterialIDs && ImGui::Button("Use model's material##matDefault", ImVec2(-FLT_MIN, 0.0f)))
        entityMaterialIDs[eid] = (u32)-1;
}

static void drawInspectorRendering(u32 eid)
{
    if (!inspectorSection("Rendering", NULL)) return;

    // Model picker: one button that shows the current model and opens the picker.
    u32 currentModelID = modelIDs[eid];
    const c8 *modelName = "None";
    if (currentModelID != (u32)-1)
        modelName = (currentModelID < resources->modelUsed) ? resources->modelBuffer[currentModelID].name : "Invalid";
    c8 buttonText[MAX_NAME_SIZE + 16];
    snprintf(buttonText, sizeof(buttonText), "%s##MdlBtnInsp", modelName);

    inspectorLabel("Model");
    if (ImGui::Button(buttonText, ImVec2(-FLT_MIN, 0.0f)))
        ImGui::OpenPopup("##MdlPickInsp");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\nClick to pick another model.", modelName);
    drawModelPickerPopup("##MdlPickInsp", &modelIDs[eid]);

    drawInspectorShaderRow(eid);
    drawInspectorModelInfo(eid);

    ImGui::SeparatorText("Material");
    if (g_selfTestScrollToMaterial) ImGui::SetScrollHereY(0.0f);
    drawInspectorMaterial(eid);
}

static void drawInspectorPhysics(u32 eid)
{
    // The scene entity's physics fields always feed the body: an unassigned
    // entity with a collider becomes a static scene body, and an entity of an
    // archetype with a Body field gets its body built from these same fields
    // (sceneEntityBodyDesc). So this section is always shown.
    if (!inspectorSection("Physics", NULL)) return;

    static const c8 *bodyTypeNames[] = { "Static", "Dynamic", "Kinematic" };
    if (physicsBodyTypes)
    {
        int bt = (int)physicsBodyTypes[eid];
        if (bt < 0 || bt > 2) bt = 0;
        inspectorLabel("Body Type");
        if (ImGui::Combo("##bodyType", &bt, bodyTypeNames, 3))
        {
            physicsBodyTypes[eid] = (u32)bt;
            // A dynamic body needs a mass to fall. Start it at 1 kg.
            if (bt == PHYS_BODY_DYNAMIC && masses && masses[eid] <= 0.0f)
                masses[eid] = 1.0f;
        }
        if (bt == 0)      inspectorHelp("Static: never moves. Not affected by forces or gravity.");
        else if (bt == 1) inspectorHelp("Dynamic: simulated. Falls, gets pushed. Needs a mass above 0.");
        else              inspectorHelp("Kinematic: moved by code. Pushes dynamic bodies, is not pushed.");
    }

    if (masses)
    {
        inspectorLabel("Mass");
        ImGui::DragFloat("##mass", &masses[eid], 0.5f, 0.0f, 100000.0f, "%.1f kg");
        if (masses[eid] < 0.0f) masses[eid] = 0.0f;
        b8 isDynamic = physicsBodyTypes && physicsBodyTypes[eid] == PHYS_BODY_DYNAMIC;
        if (masses[eid] == 0.0f && isDynamic)
            inspectorHelp("A Dynamic body with mass 0 gets 1 kg when the game starts, and a warning is logged.");
        else if (masses[eid] == 0.0f)
            inspectorHelp("Mass only matters for Dynamic bodies.");
    }

    // In play mode the entity's archetype row may own a body; show it live.
    if (!archetypeIDs) return;
    u32 archID = archetypeIDs[eid];
    u32 slot   = ecsSlotIDs ? ecsSlotIDs[eid] : (u32)-1;
    BodyID body = BODY_INVALID;
    if (archID < MAX_ARCHETYPE_SYSTEMS && g_ecsSystemLoaded[archID] && g_ecsArchetypes[archID].arena)
    {
        Archetype *physArch = &g_ecsArchetypes[archID];
        if (physArch->bodyField >= 0 && slot < physArch->arena[0].count)
            body = ((BodyID *)getArchetypeFields(physArch, 0)[physArch->bodyField])[slot];
    }
    if (bodyIsValid(body))
    {
        u32 b = bodyIndex(body);
        ImGui::SeparatorText("Runtime");
        inspectorLabel("Damping");
        ImGui::DragFloat("##damping", &bodies->damping[b], 0.001f, 0.0f, 1.0f, "%.3f");
        Vec3 v = bodies->velocity[b];
        ImGui::Text("Velocity %.2f %.2f %.2f", v.x, v.y, v.z);
        ImGui::TextDisabled("Speed    %.2f m/s", sqrtf(v3Dot(v, v)));
        Vec3 f = bodies->force[b];
        ImGui::Text("Force    %.2f %.2f %.2f", f.x, f.y, f.z);
    }
    else if (archID < g_archRegistry.count)
    {
        inspectorHelp("Velocity and damping show here in play mode, for an archetype with a Body field.");
    }
}

// Which collider shape the entity has: 0 none, 1 sphere, 2 box. Same rule as the
// engine (sceneEntityBodyDesc): an explicit shape wins, otherwise a size decides,
// so scenes saved before the shape field existed still show their collider.
static u32 entityColliderShape(u32 eid)
{
    if (!colliderShapes) return 0;
    u32 shape = colliderShapes[eid];
    if (shape == 1 || shape == 2) return shape;

    b8 hasHalf = colliderHalfXs && colliderHalfYs && colliderHalfZs
              && (colliderHalfXs[eid] > 0.0f || colliderHalfYs[eid] > 0.0f || colliderHalfZs[eid] > 0.0f);
    if (hasHalf) return 2;
    if (sphereRadii && sphereRadii[eid] > 0.0f) return 1;
    return 0;
}

// Shown only when the entity has a collider. The Add menu creates one.
static void drawInspectorCollider(u32 eid)
{
    b8 removeClicked = false;
    b8 open = inspectorSection("Collider", &removeClicked);
    if (removeClicked)
    {
        // Zero the sizes too, or the engine would infer a collider from them again.
        colliderShapes[eid] = 0;
        if (sphereRadii)    sphereRadii[eid]    = 0.0f;
        if (colliderHalfXs) colliderHalfXs[eid] = 0.0f;
        if (colliderHalfYs) colliderHalfYs[eid] = 0.0f;
        if (colliderHalfZs) colliderHalfZs[eid] = 0.0f;
        return;
    }
    if (!open) return;

    // Which scene entities have "Match Transform" ticked. Per session, not saved.
    static bool colliderMatchTransform[4096] = {false};
    b8 canMatch = (eid < 4096);

    int shape = (int)entityColliderShape(eid);     // 1 = sphere, 2 = box
    static const c8 *shapeNames[] = { "Sphere", "Box" };
    int shapeIndex = shape - 1;
    inspectorLabel("Shape");
    if (ImGui::Combo("##shape", &shapeIndex, shapeNames, 2))
        colliderShapes[eid] = (u32)(shapeIndex + 1);
    shape = (int)entityColliderShape(eid);

    b8 matching = false;
    if (canMatch)
    {
        inspectorLabel("Auto size");
        ImGui::Checkbox("##matchTransform", &colliderMatchTransform[eid]);
        matching = colliderMatchTransform[eid];
    }

    // Auto size copies the entity's scale into the collider every frame.
    if (matching)
    {
        Vec3 s = scales[eid];
        if (shape == 1 && sphereRadii)
        {
            f32 r = s.x; if (s.y > r) r = s.y; if (s.z > r) r = s.z;
            sphereRadii[eid] = r;
        }
        else if (shape == 2 && colliderHalfXs && colliderHalfYs && colliderHalfZs)
        { colliderHalfXs[eid] = s.x; colliderHalfYs[eid] = s.y; colliderHalfZs[eid] = s.z; }
    }

    if (matching) ImGui::BeginDisabled();
    if (shape == 1 && sphereRadii)
    {
        inspectorLabel("Radius");
        ImGui::DragFloat("##radius", &sphereRadii[eid], 0.05f, 0.0f, 500.0f, "%.2f m");
        if (sphereRadii[eid] <= 0.0f && !matching)
            inspectorHelp("Radius 0 means: use the entity's scale.");
    }
    else if (shape == 2 && colliderHalfXs && colliderHalfYs && colliderHalfZs)
    {
        f32 he[3] = { colliderHalfXs[eid], colliderHalfYs[eid], colliderHalfZs[eid] };
        if (inspectorVec3Row("Half size", he, 0.05f, 0.0f, 500.0f, RESET_TO_ZERO, "%.2f"))
        { colliderHalfXs[eid] = he[0]; colliderHalfYs[eid] = he[1]; colliderHalfZs[eid] = he[2]; }
        b8 allZero = (he[0] <= 0.0f && he[1] <= 0.0f && he[2] <= 0.0f);
        if (allZero && !matching)
            inspectorHelp("Size 0 means: use the entity's scale.");
        else
            ImGui::TextDisabled("Full size %.2f x %.2f x %.2f", he[0] * 2.f, he[1] * 2.f, he[2] * 2.f);
    }
    if (matching) ImGui::EndDisabled();
    if (matching) inspectorHelp("Auto size: the collider follows the entity's scale.");

    // Offset moves the collider away from the entity's centre (both shapes).
    if (colliderOffsetXs && colliderOffsetYs && colliderOffsetZs)
    {
        f32 off[3] = { colliderOffsetXs[eid], colliderOffsetYs[eid], colliderOffsetZs[eid] };
        if (inspectorVec3Row("Offset", off, 0.01f, -100.0f, 100.0f, RESET_TO_ZERO, "%.2f"))
        { colliderOffsetXs[eid] = off[0]; colliderOffsetYs[eid] = off[1]; colliderOffsetZs[eid] = off[2]; }
    }
}

// Shown only when the entity is a light. The Add menu makes an entity one.
static void drawInspectorLight(u32 eid)
{
    b8 removeClicked = false;
    b8 open = inspectorSection("Light", &removeClicked);
    if (removeClicked)
    {
        isLight[eid] = false;
        return;
    }
    if (!open) return;

    static const c8 *lightTypeNames[] = { "Point", "Directional", "Spot" };
    if (lightTypes)
    {
        int lt = (int)lightTypes[eid];
        if (lt < 0 || lt > 2) lt = 0;
        inspectorLabel("Type");
        if (ImGui::Combo("##lightType", &lt, lightTypeNames, 3))
            lightTypes[eid] = (u32)lt;
    }
    if (lightColorRs && lightColorGs && lightColorBs)
    {
        f32 col[3] = { lightColorRs[eid], lightColorGs[eid], lightColorBs[eid] };
        inspectorLabel("Colour");
        if (ImGui::ColorEdit3("##lightColour", col))
        { lightColorRs[eid] = col[0]; lightColorGs[eid] = col[1]; lightColorBs[eid] = col[2]; }
    }
    if (lightIntensities)
    {
        inspectorLabel("Intensity");
        ImGui::DragFloat("##lightIntensity", &lightIntensities[eid], 0.05f, 0.0f, 100.0f, "%.2f");
    }

    u32 lt = lightTypes ? lightTypes[eid] : 0;
    if (lt != LIGHT_TYPE_DIRECTIONAL && lightRanges)
    {
        inspectorLabel("Range");
        ImGui::DragFloat("##lightRange", &lightRanges[eid], 0.1f, 0.1f, 1000.0f, "%.1f m");
    }
    if ((lt == LIGHT_TYPE_DIRECTIONAL || lt == LIGHT_TYPE_SPOT) && lightDirXs && lightDirYs && lightDirZs)
    {
        f32 dir[3] = { lightDirXs[eid], lightDirYs[eid], lightDirZs[eid] };
        if (inspectorVec3Row("Direction", dir, 0.01f, -1.0f, 1.0f, RESET_TO_DOWN, "%.2f"))
        { lightDirXs[eid] = dir[0]; lightDirYs[eid] = dir[1]; lightDirZs[eid] = dir[2]; }
        inspectorHelp("The way the light points. It does not follow the entity's rotation.");
    }
    if (lt == LIGHT_TYPE_SPOT)
    {
        if (lightInnerCones)
        {
            inspectorLabel("Inner cone");
            ImGui::DragFloat("##lightInner", &lightInnerCones[eid], 0.005f, 0.0f, 1.0f, "%.3f (cos)");
        }
        if (lightOuterCones)
        {
            inspectorLabel("Outer cone");
            ImGui::DragFloat("##lightOuter", &lightOuterCones[eid], 0.005f, 0.0f, 1.0f, "%.3f (cos)");
        }
        inspectorHelp("Cone values are cosines of the angle: 1 is a thin beam, 0 is a wide one.");
    }
}

// Shown only when this entity is the scene camera.
static void drawInspectorSceneCamera(u32 eid)
{
    b8 removeClicked = false;
    b8 open = inspectorSection("Scene Camera", &removeClicked);
    if (removeClicked)
    {
        sceneCameraFlags[eid] = false;
        return;
    }
    if (!open) return;

    inspectorHelp("The game looks through this entity.");
    if (ImGui::Button("Move View To Camera##sc", ImVec2(-FLT_MIN, 0.0f)))
        applySceneCameraEntityToSceneCam();
    if (ImGui::Button("Match Camera To View##sc", ImVec2(-FLT_MIN, 0.0f)))
    { positions[eid] = sceneCam.pos; rotations[eid] = sceneCam.orientation; }
}

// One "+ Add" button for the things an entity can gain. Items already present are
// left out; with nothing left to add the button is not shown.
static void drawInspectorAddMenu(u32 eid)
{
    b8 canAddLight    = isLight && !isLight[eid];
    b8 canAddCollider = colliderShapes && entityColliderShape(eid) == 0;
    b8 canAddCamera   = sceneCameraFlags && !sceneCameraFlags[eid];
    if (!canAddLight && !canAddCollider && !canAddCamera) return;

    ImGui::Spacing();
    if (ImGui::Button("+ Add", ImVec2(-FLT_MIN, 0.0f)))
        ImGui::OpenPopup("##InspectorAdd");
    if (!ImGui::BeginPopup("##InspectorAdd")) return;

    if (canAddCollider && ImGui::MenuItem("Box Collider"))
        colliderShapes[eid] = 2;
    if (canAddCollider && ImGui::MenuItem("Sphere Collider"))
        colliderShapes[eid] = 1;
    if (canAddLight && ImGui::MenuItem("Light"))
        setLightDefaults(eid);
    if (canAddCamera && ImGui::MenuItem("Scene Camera"))
    {
        setSceneCameraEntity(eid);
        applySceneCameraEntityToSceneCam();
    }
    ImGui::EndPopup();
}

// The prefab row of the Archetype section: pick a prefab of this archetype and
// stamp its position, scale and model onto the entity.
static void drawInspectorApplyPrefab(u32 eid, u32 currentArchID)
{
    if (currentArchID >= g_archRegistry.count || hubProjectDir[0] == '\0') return;

    const c8 *archName = g_archRegistry.entries[currentArchID].name;

    // Collect matching .prefab files for this archetype
    static c8   s_applyPrefabFiles[32][MAX_PATH_LENGTH];
    static c8   s_applyPrefabNames[32][MAX_SCENE_NAME];
    static u32  s_applyPrefabCount = 0;
    static u32  s_applyForArch     = (u32)-1;

    if (s_applyForArch != currentArchID)
    {
        s_applyForArch     = currentArchID;
        s_applyPrefabCount = 0;
        c8 pfDir[MAX_PATH_LENGTH];
        snprintf(pfDir, sizeof(pfDir), "%s/prefabs", hubProjectDir);
        u32 fc = 0;
        c8 **flist = listFilesInDirectory(pfDir, &fc);
        if (flist)
        {
            for (u32 fi = 0; fi < fc && s_applyPrefabCount < 32; fi++)
            {
                u32 flen = (u32)strlen(flist[fi]);
                if (flen > 7 && strcmp(flist[fi] + flen - 7, ".prefab") == 0)
                {
                    EditorPrefabData pd;
                    if (loadPrefabForEditor(flist[fi], &pd) &&
                        strcmp(pd.archName, archName) == 0)
                    {
                        strncpy(s_applyPrefabFiles[s_applyPrefabCount], flist[fi], MAX_PATH_LENGTH - 1);
                        strncpy(s_applyPrefabNames[s_applyPrefabCount], pd.prefabName, MAX_SCENE_NAME - 1);
                        s_applyPrefabCount++;
                    }
                }
                free(flist[fi]);
            }
            free(flist);
        }
    }

    if (s_applyPrefabCount == 0)
    {
        char help[256];
        snprintf(help, sizeof(help), "No prefabs for '%s'. Make one in the Prefabs panel.", archName);
        inspectorHelp(help);
        return;
    }

    static int s_applySelIdx = -1;
    const c8 *applyPreview = (s_applySelIdx >= 0 && (u32)s_applySelIdx < s_applyPrefabCount)
                           ? s_applyPrefabNames[s_applySelIdx] : "(pick a prefab)";
    inspectorLabel("Prefab");
    if (ImGui::BeginCombo("##applyPrefab", applyPreview))
    {
        for (u32 pi = 0; pi < s_applyPrefabCount; pi++)
        {
            bool psel = (s_applySelIdx == (i32)pi);
            if (ImGui::Selectable(s_applyPrefabNames[pi], psel))
                s_applySelIdx = (i32)pi;
            if (psel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    // Buttons on their own row, under the combo.
    inspectorLabel("");
    if (ImGui::Button("Apply") && s_applySelIdx >= 0)
    {
        EditorPrefabData pd;
        if (loadPrefabForEditor(s_applyPrefabFiles[s_applySelIdx], &pd))
        {
            for (u32 p = 0; p < pd.fieldCount; p++)
            {
                if      (strcmp(pd.fieldNames[p], "PositionX") == 0 && pd.fieldSizes[p] == 4)
                    positions[eid].x = *(f32*)pd.fieldData[p];
                else if (strcmp(pd.fieldNames[p], "PositionY") == 0 && pd.fieldSizes[p] == 4)
                    positions[eid].y = *(f32*)pd.fieldData[p];
                else if (strcmp(pd.fieldNames[p], "PositionZ") == 0 && pd.fieldSizes[p] == 4)
                    positions[eid].z = *(f32*)pd.fieldData[p];
                else if (strcmp(pd.fieldNames[p], "Scale") == 0 && pd.fieldSizes[p] == 12)
                    scales[eid] = *(Vec3*)pd.fieldData[p];
                else if (strcmp(pd.fieldNames[p], "ModelID") == 0 && pd.fieldSizes[p] == 4)
                    modelIDs[eid] = *(u32*)pd.fieldData[p];
            }
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Stamp prefab data (position, scale, modelID) onto this entity.");
    ImGui::SameLine();
    if (ImGui::Button("Rescan##ap"))
        s_applyForArch = (u32)-1; // force re-scan next frame
}

// The archetype's field list (names and sizes). In play mode the live values are in the
// "Data (live)" section instead (drawInspectorLiveData).
static void drawInspectorArchetypeFields(u32 currentArchID)
{
    if (currentArchID >= g_archRegistry.count || g_gameRunning) return;

    ArchetypeFileEntry *archEntry = &g_archRegistry.entries[currentArchID];
    StructLayout *layout = &archEntry->layout;
    if (!layout->fields)
    {
        ImGui::TextDisabled("%u fields (start play to inspect)", layout->count);
        return;
    }
    ImGui::SeparatorText("Fields");
    for (u32 f = 0; f < layout->count; f++)
    {
        u32 fsz = layout->fields[f].size;
        if (fsz > 0) ImGui::TextDisabled("%s  (%u bytes)", layout->fields[f].name, fsz);
        else         ImGui::TextDisabled("%s", layout->fields[f].name);
    }
}

// The archetype picker, the prefab row and the field list: the top of the Data section.
static void drawInspectorArchetypePicker(u32 eid)
{
    u32 currentArchID = archetypeIDs[eid];
    const c8 *archPreview = (currentArchID < g_archRegistry.count)
        ? g_archRegistry.entries[currentArchID].name : "None";

    inspectorLabel("Archetype");
    if (ImGui::BeginCombo("##archCombo", archPreview))
    {
        if (ImGui::Selectable("None", currentArchID == (u32)-1))
        {
            if (currentArchID != (u32)-1) entityDataOnArchetypeChanged(eid, (u32)-1);
            archetypeIDs[eid] = (u32)-1;
            if (archetypeHashes) archetypeHashes[eid] = 0ull;
        }
        for (u32 a = 0; a < g_archRegistry.count; a++)
        {
            bool sel = (currentArchID == a);
            if (ImGui::Selectable(g_archRegistry.entries[a].name, sel))
            {
                if (currentArchID != a) entityDataOnArchetypeChanged(eid, a);
                archetypeIDs[eid] = a;
                if (archetypeHashes)
                    archetypeHashes[eid] = archetypeHashFromName(g_archRegistry.entries[a].name);
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    // Read again: the combo may just have changed it.
    currentArchID = archetypeIDs[eid];
    drawInspectorApplyPrefab(eid, currentArchID);
    drawInspectorArchetypeFields(currentArchID);
}

// One saved-value row of the Data section: the field's widget on the saved value (zero when
// there is none yet), or, when the saved value no longer fits the field, what it was saved as
// and a Reset button.
static void drawEntityDataRow(u32 eid, const u8 *block, const FieldValueList *saved,
                              const c8 *fieldName, const c8 *fieldType, u32 fieldSize)
{
    inspectorLabel(fieldName);
    if (fieldSize > SCENE_FIELD_VALUES_SIZE - FIELD_VALUE_HEADER_SIZE)
    {
        ImGui::TextDisabled("%u bytes, more than an entity's data holds", fieldSize);
        return;
    }

    const FieldValueInfo *value = fieldValuesFind(saved, fieldName);
    if (value && !savedValueFitsField(value, fieldType, fieldSize))
    {
        ImGui::TextDisabled("saved as %s, %u bytes: not used", value->type[0] ? value->type : "?", value->size);
        inspectorLabel("");
        if (ImGui::Button("Reset"))
            fieldValuesRemove(entityDataBlock(eid), fieldName);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The field is now %s, %u bytes. Reset drops the old value.", fieldType, fieldSize);
        return;
    }

    u8 buffer[SCENE_FIELD_VALUES_SIZE];
    memset(buffer, 0, sizeof(buffer));
    if (value) memcpy(buffer, block + value->offset, fieldSize);
    if (drawTypedValueWidget(fieldType, buffer, fieldSize))
        entityDataSetValue(eid, fieldName, fieldType, buffer, fieldSize);
}

// Edit mode: the entity's saved values for its archetype's own fields.
static void drawInspectorSavedData(u32 eid, u32 archID)
{
    u8 *block = entityDataBlock(eid);
    if (!block)
    {
        inspectorHelp("This scene has no data values. Save it again with this editor to add them.");
        return;
    }
    FieldValueList saved;
    c8 why[128];
    if (!fieldValuesParse(block, &saved, why, sizeof(why)))
    {
        // Only fieldValuesSet writes the block and loadScene checks it, so this is a bug: say so.
        ImGui::TextColored(ImVec4(0.95f, 0.40f, 0.40f, 1.0f), "Data is corrupt: %s", why);
        if (ImGui::Button("Clear data"))
            memset(block, 0, SCENE_FIELD_VALUES_SIZE);
        return;
    }

    const StructLayout *layout = &g_archRegistry.entries[archID].layout;
    u32 rows = 0;
    for (u32 f = 0; f < layout->count && layout->fields; f++)
    {
        const c8 *fieldName = layout->fields[f].name;
        if (!fieldName || fieldValuesIsEngineField(fieldName)) continue;
        ImGui::PushID((int)f);
        drawEntityDataRow(eid, block, &saved, fieldName, archetypeFieldType(archID, fieldName), layout->fields[f].size);
        ImGui::PopID();
        rows++;
    }
    if (rows == 0)
    {
        inspectorHelp("This archetype has no fields of its own. Add some in the Archetype Designer.");
        return;
    }

    // Saved values whose field is gone (renamed or removed): kept, so renaming back restores
    // them, but shown so they are not attached silently.
    c8 unused[256] = "";
    u32 unusedCount = 0;
    for (u32 i = 0; i < saved.count; i++)
    {
        if (archetypeHasField(archID, saved.items[i].name)) continue;
        size_t used = strlen(unused);
        snprintf(unused + used, sizeof(unused) - used, "%s%s", unusedCount > 0 ? ", " : "", saved.items[i].name);
        unusedCount++;
    }
    if (unusedCount > 0)
    {
        c8 help[320];
        snprintf(help, sizeof(help), "Saved for fields this archetype no longer has: %s", unused);
        inspectorHelp(help);
        if (ImGui::Button("Drop these"))
        {
            for (u32 i = 0; i < saved.count; i++)
            {
                if (!archetypeHasField(archID, saved.items[i].name)) fieldValuesRemove(block, saved.items[i].name);
            }
        }
    }
    inspectorHelp("Saved with the scene. Written into the entity's archetype row when play starts.");
}

// Play mode: where the entity's row is in its running archetype, or -1.
static u32 liveRowOfEntity(u32 archID, u32 eid)
{
    if (archID >= MAX_ARCHETYPE_SYSTEMS || !g_ecsSystemLoaded[archID] || !g_ecsArchetypes[archID].arena)
        return (u32)-1;
    if (!g_ecsSceneMap[archID]) return (u32)-1;
    for (u32 i = 0; i < g_ecsArchEntityCount[archID]; i++)
    {
        if (g_ecsSceneMap[archID][i] == eid) return i;
    }
    return (u32)-1;
}

// Play mode: the address of one field of the entity's running row, or NULL.
static void *liveFieldValue(u32 archID, u32 eid, const c8 *fieldName, u32 *outSize)
{
    u32 row = liveRowOfEntity(archID, eid);
    if (row == (u32)-1) return nullptr;
    Archetype *arch = &g_ecsArchetypes[archID];
    void **fields = getArchetypeFields(arch, 0);
    if (!fields || !arch->layout) return nullptr;
    for (u32 f = 0; f < arch->layout->count; f++)
    {
        if (!arch->layout->fields[f].name || strcmp(arch->layout->fields[f].name, fieldName) != 0) continue;
        *outSize = arch->layout->fields[f].size;
        return (u8 *)fields[f] + (u64)arch->layout->fields[f].size * row;
    }
    return nullptr;
}

// Play mode: the running row's values. Edits go straight into the row, so the game sees them
// at once; they are not saved (Stop restores the scene) unless Keep is pressed.
static void drawInspectorLiveData(u32 eid, u32 archID)
{
    u32 row = liveRowOfEntity(archID, eid);
    if (row == (u32)-1)
    {
        inspectorHelp("This entity is not running in its archetype (no game system, or it was not added).");
        return;
    }
    Archetype *arch = &g_ecsArchetypes[archID];
    void **fields = getArchetypeFields(arch, 0);
    if (!fields || !arch->layout) return;

    const c8 *KEEP_TEXT = "Keep";
    f32 keepWidth = ImGui::CalcTextSize(KEEP_TEXT).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    for (u32 f = 0; f < arch->layout->count; f++)
    {
        const c8 *fieldName = arch->layout->fields[f].name;
        u32 size = arch->layout->fields[f].size;
        void *value = (u8 *)fields[f] + (u64)size * row;
        ImGui::PushID((int)(5000 + f));
        if (fieldValuesIsEngineField(fieldName))
        {
            // Store ids (slot / gen) and Alive: the engine's, read only.
            if (!drawStoreIdField(fieldName, size, value))
            {
                inspectorLabel(fieldName);
                ImGui::TextDisabled("%u bytes (engine field)", size);
            }
            ImGui::PopID();
            continue;
        }

        const c8 *type = archetypeFieldType(archID, fieldName);
        inspectorLabel(fieldName);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - keepWidth - ImGui::GetStyle().ItemSpacing.x);
        drawTypedValueWidget(type, value, size);
        ImGui::SameLine();
        if (ImGui::Button(KEEP_TEXT))
            entityDataKeepLiveValue(eid, fieldName, type, value, size);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Save this value into the entity's Data, so it stays after Stop.");
        ImGui::PopID();
    }
    inspectorHelp("Changes here go straight into the running game. Stop puts the saved Data back; "
                  "press Keep to save a value.");
}

// The "Data" section, directly under Transform: the entity's game data. The archetype
// picker comes first (it decides what data there is), then the values: the saved ones in
// edit mode, the running row's in play mode. Shown for every entity, with or without an
// archetype.
static void drawInspectorData(u32 eid)
{
    if (!archetypeIDs) return;
    if (!inspectorSection("Data", NULL)) return;

    drawInspectorArchetypePicker(eid);

    u32 archID = archetypeIDs[eid];
    if (archID >= g_archRegistry.count)
    {
        inspectorHelp("An archetype gives this entity its own data and code.");
        return;
    }

    ImGui::SeparatorText(g_gameRunning ? "Values (live)" : "Values");
    if (g_gameRunning)
        drawInspectorLiveData(eid, archID);
    else
        drawInspectorSavedData(eid, archID);
}

// The raw data behind every control above. Not a component, so it looks different from
// them: no filled header bar, dimmed text, a thin line and some space above, and closed
// until asked for. (A tree node has no bar; CollapsingHeader does.)
static void drawInspectorAdvanced(u32 eid)
{
    const f32 SPACE_ABOVE   = 14.0f;
    const f32 DIMMED_ALPHA  = 0.65f;   // contents: slightly dimmed, still readable and editable

    ImGui::Dummy(ImVec2(0.0f, SPACE_ABOVE));
    ImGui::Separator();
    if (g_selfTestAdvancedForce >= 0) ImGui::SetNextItemOpen(g_selfTestAdvancedForce == 1, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    b8 open = ImGui::TreeNodeEx("Advanced", ImGuiTreeNodeFlags_SpanAvailWidth);
    ImGui::PopStyleColor();
    if (!open) return;

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, DIMMED_ALPHA);
    inspectorHelp("Raw fields of this scene entity. For debugging; most have a proper control above.");
    drawSoARawFields(eid);
    ImGui::PopStyleVar();
    ImGui::TreePop();
}

static void drawInspectorWindow()
{
    ImGui::Begin("Inspector");
    switch (currentInspectorState)
    {
    default:
    case InspectorState::EMPTY_VIEW:
        ImGui::Spacing();
        ImGui::TextWrapped("Nothing selected.");
        ImGui::Spacing();
        ImGui::TextWrapped("Click an entity in the Viewport or in the Entities panel. "
                           "To make a new one, use the Create menu at the top.");
        break;
    case InspectorState::SKYBOX_VIEW:
        ImGui::Text("Skybox Settings");
        ImGui::Separator();
        if (ImGui::Button("Edit Skybox Textures"))
            showSkyboxSettings = true;
        break;
    case InspectorState::ENTITY_VIEW:
        if (!positions || !rotations || !scales || !isActive || !names
            || !modelIDs || inspectorEntityID >= entityCount) {
            ImGui::TextDisabled("No entity selected or scene not loaded.");
            break;
        }

        // Sync euler angles whenever a different entity is selected
        {
            static u32 lastInspectorID = (u32)-1;
            if (inspectorEntityID != lastInspectorID)
            {
                lastInspectorID = inspectorEntityID;
                Vec3 r = eulerFromQuat(rotations[inspectorEntityID]);
                EulerAnglesDegrees.x = degrees(r.x);
                EulerAnglesDegrees.y = degrees(r.y);
                EulerAnglesDegrees.z = degrees(r.z);
            }
        }

        {
            u32 eid = inspectorEntityID;
            if (drawInspectorHeader(eid)) break;   // deleted: nothing left to draw

            // Order: Transform, Data (archetype and its values), the components, "+ Add"
            // at the end of the components, Advanced last.
            drawInspectorTransform(eid);
            drawInspectorData(eid);
            drawInspectorRendering(eid);
            drawInspectorPhysics(eid);
            if (entityColliderShape(eid) != 0)              drawInspectorCollider(eid);
            if (isLight && isLight[eid])                    drawInspectorLight(eid);
            if (sceneCameraFlags && sceneCameraFlags[eid])  drawInspectorSceneCamera(eid);
            drawInspectorAddMenu(eid);
            drawInspectorAdvanced(eid);
        }
        break;
    }

    ImGui::End();
}



// Initialize all FBOs and screen quad
void initMultiFBOs()
{
    // Create screen quad mesh if not already created
    if (screenQuadMesh == nullptr)
    {
        screenQuadMesh = createQuadMesh();
    }
    
    // Initialize all FBOs as empty - they will be created on first resize
    for (u32 i = 0; i < MAX_FBOS; i++)
    {
        memset(&viewportFBs[i], 0, sizeof(Framebuffer));
    }
    memset(&finalDisplayFB, 0, sizeof(Framebuffer));
    
    // Reset viewport dimensions
    viewportWidth = 0;
    viewportHeight = 0;
    activeFBO = 0;
}

// Cleanup all FBOs and screen quad
void destroyMultiFBOs()
{
    for (u32 i = 0; i < MAX_FBOS; i++)
    {
        if (viewportFBs[i].fbo != 0)
        {
            destroyFramebuffer(&viewportFBs[i]);
            memset(&viewportFBs[i], 0, sizeof(Framebuffer));
        }
    }
    
    if (finalDisplayFB.fbo != 0) 
    {
        destroyFramebuffer(&finalDisplayFB);
        memset(&finalDisplayFB, 0, sizeof(Framebuffer));
    }
    
    if (screenQuadMesh)
    {
        freeMesh(screenQuadMesh);
        screenQuadMesh = nullptr;
    }
}

// Render FBO texture to screen using screen quad
void renderFBOToScreen(u32 fboIndex, u32 shaderProgram)
{
    if (fboIndex >= MAX_FBOS || !screenQuadMesh || viewportFBs[fboIndex].fbo == 0 || shaderProgram == 0) return;
    
    glDisable(GL_DEPTH_TEST);
    glUseProgram(shaderProgram);
    
    // Bind texture to unit 0 (OpenGL will use this by default)
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, viewportFBs[fboIndex].texture);
    
    // Draw screen quad using glDrawArrays since it has no indices
    glBindVertexArray(screenQuadMesh->vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    
    glEnable(GL_DEPTH_TEST);
}

static void drawSkyboxSettingsWindow()
{
    if (!showSkyboxSettings) return;

    ImGui::Begin("Skybox Settings", &showSkyboxSettings);
    
    static const c8 *faceLabels[6] = {
        "Right  (+X)", "Left   (-X)", "Top    (+Y)",
        "Bottom (-Y)", "Front  (+Z)", "Back   (-Z)"
    };

    // Per-face texture path inputs
    static c8 faceInputs[6][512] = {0};
    static b8 initInputs = false;
    if (!initInputs)
    {
        for (u32 i = 0; i < 6; i++)
            strncpy(faceInputs[i], g_skyboxFaces[i], sizeof(faceInputs[i]) - 1);
        initInputs = true;
    }

    ImGui::Text("Set each cubemap face texture:");
    ImGui::Separator();

    for (u32 i = 0; i < 6; i++)
    {
        ImGui::PushID((int)i);
        ImGui::Text("%s", faceLabels[i]);
        ImGui::SameLine(120.0f);
        ImGui::SetNextItemWidth(-1.0f);
        c8 label[32];
        snprintf(label, sizeof(label), "##face%u", i);
        ImGui::InputText(label, faceInputs[i], sizeof(faceInputs[i]));
        ImGui::PopID();
    }

    ImGui::Separator();

    if (ImGui::Button("Apply"))
    {
        const c8 *ptrs[6];
        for (u32 i = 0; i < 6; i++) ptrs[i] = faceInputs[i];
        reloadSkyboxFromFaces(ptrs);
    }

    ImGui::SameLine();
    if (ImGui::Button("Apply To Project"))
    {
        const c8 *ptrs[6];
        for (u32 i = 0; i < 6; i++) ptrs[i] = faceInputs[i];
        saveSkyboxFacesToProject(ptrs);
    }

    ImGui::SameLine();

    // Quick-fill from folder shortcut
    static c8 folderInput[512] = {0};
    ImGui::SetNextItemWidth(250.0f);
    ImGui::InputText("##folderPath", folderInput, sizeof(folderInput));
    ImGui::SameLine();
    if (ImGui::Button("Load Folder"))
    {
        if (folderInput[0] != '\0')
        {
            const c8 *suffixes[6] = {"right.jpg","left.jpg","top.jpg","bottom.jpg","front.jpg","back.jpg"};
            for (u32 i = 0; i < 6; i++)
                snprintf(faceInputs[i], sizeof(faceInputs[i]), "%s/%s", folderInput, suffixes[i]);
        }
    }

    // Quick-pick: use project's res/Textures/Skybox
    if (hubProjectDir[0] != '\0')
    {
        if (ImGui::Button("Use Project Skybox"))
        {
            c8 projSkybox[512];
            snprintf(projSkybox, sizeof(projSkybox), "%s/res/Textures/Skybox", hubProjectDir);
            const c8 *suffixes[6] = {"right.jpg","left.jpg","top.jpg","bottom.jpg","front.jpg","back.jpg"};
            for (u32 i = 0; i < 6; i++)
                snprintf(faceInputs[i], sizeof(faceInputs[i]), "%s/%s", projSkybox, suffixes[i]);
            const c8 *ptrs[6];
            for (u32 i = 0; i < 6; i++) ptrs[i] = faceInputs[i];
            reloadSkyboxFromFaces(ptrs);
        }
    }

    ImGui::Separator();

    // Show error feedback from last load attempt
    if (g_skyboxError[0] != '\0')
    {
        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "%s", g_skyboxError);
    }

    ImGui::Text("Cubemap Texture ID: %u", cubeMapTexture);

    ImGui::End();
}

// ---- Resource Manager tabs ----

static void drawResourceTab_Textures()
{
    if (!resources) return;
    static c8 texFilter[128] = "";
    static bool texGridView = false;
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputText("Filter##texF", texFilter, sizeof(texFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%u / %u used", resources->textureUsed, resources->textureCount);
    ImGui::SameLine();
    if (ImGui::Button(texGridView ? "List View" : "Grid View"))
        texGridView = !texGridView;
    ImGui::Separator();

    if (texGridView)
    {
        static i32 s_selTex = -1;

        const f32 thumbSize = 80.0f;
        const f32 padding   = 4.0f;
        f32 panelWidth = ImGui::GetContentRegionAvail().x;
        int cols = (int)(panelWidth / (thumbSize + padding));
        if (cols < 1) cols = 1;

        f32 detailH = (s_selTex >= 0 && (u32)s_selTex < resources->textureUsed) ? 58.0f : 26.0f;
        ImGui::BeginChild("##texGrid", ImVec2(0, -detailH), false);
        int col = 0;
        for (u32 i = 0; i < resources->textureIDs.capacity; i++)
        {
            if (!resources->textureIDs.pairs[i].occupied) continue;
            const c8 *name = (const c8 *)resources->textureIDs.pairs[i].key;
            u32 idx        = *(u32 *)resources->textureIDs.pairs[i].value;
            if (idx >= resources->textureUsed) continue;
            if (texFilter[0] != '\0' && !strstr(name, texFilter)) continue;

            u32 glHandle = resources->textureHandles[idx];
            ImGui::PushID((int)idx);
            if (col > 0) ImGui::SameLine(0, padding);

            bool selected = (s_selTex == (i32)idx);
            if (selected)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

            c8 tgID[16];
            snprintf(tgID, sizeof(tgID), "##tg%u", idx);
            if (glHandle)
            {
                if (ImGui::ImageButton(tgID, (void *)(intptr_t)glHandle, ImVec2(thumbSize, thumbSize), ImVec2(0, 1), ImVec2(1, 0)))
                    s_selTex = selected ? -1 : (i32)idx;
            }
            else
            {
                if (ImGui::Button(tgID, ImVec2(thumbSize, thumbSize)))
                    s_selTex = selected ? -1 : (i32)idx;
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(120,120,120,180));
            }
            if (selected) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\nslot %u  GL %u", name, idx, glHandle);

            ImGui::PopID();
            col = (col + 1) % cols;
        }
        ImGui::EndChild();

        ImGui::Separator();
        if (s_selTex < 0 || (u32)s_selTex >= resources->textureUsed)
        {
            ImGui::TextDisabled("Click a texture to edit its settings.");
        }
        else
        {
            u32 idx = (u32)s_selTex;
            const c8 *selName = "(unknown)";
            for (u32 k = 0; k < resources->textureIDs.capacity; k++)
            {
                if (!resources->textureIDs.pairs[k].occupied) continue;
                if (*(u32 *)resources->textureIDs.pairs[k].value == idx)
                { selName = (const c8 *)resources->textureIDs.pairs[k].key; break; }
            }
            ImGui::Text("%s", selName);
            ImGui::SameLine(); ImGui::TextDisabled("GL %u", resources->textureHandles[idx]);

            ImGui::PushID((int)idx + 90000);
            if (resources->textureFlags)
            {
                b8 isT = (resources->textureFlags[idx] & 0x01) != 0;
                ImGui::SameLine();
                if (ImGui::Checkbox("Alpha Cutoff", &isT))
                { if (isT) resources->textureFlags[idx] |= 0x01; else resources->textureFlags[idx] &= ~0x01; }
                if (isT && resources->textureAlphaThresholds)
                { ImGui::SameLine(); ImGui::SetNextItemWidth(80.0f); ImGui::SliderFloat("Threshold", &resources->textureAlphaThresholds[idx], 0.0f, 1.0f, "%.2f"); }
            }
            if (resources->textureWrapModes)
            {
                i32 wi = 0; u32 wm = resources->textureWrapModes[idx];
                if (wm == GL_CLAMP_TO_EDGE) wi = 1; else if (wm == GL_MIRRORED_REPEAT) wi = 2;
                ImGui::SameLine(); ImGui::SetNextItemWidth(90.0f);
                if (ImGui::Combo("Wrap", &wi, "Repeat\0Clamp\0Mirror\0"))
                {
                    u32 nw = wi == 1 ? GL_CLAMP_TO_EDGE : wi == 2 ? GL_MIRRORED_REPEAT : GL_REPEAT;
                    resources->textureWrapModes[idx] = nw;
                    u32 gh = resources->textureHandles[idx];
                    if (gh) { glTextureParameteri(gh, GL_TEXTURE_WRAP_S, nw); glTextureParameteri(gh, GL_TEXTURE_WRAP_T, nw); }
                }
            }
            if (resources->textureFilterModes)
            {
                i32 fi = (resources->textureFilterModes[idx] == GL_NEAREST) ? 1 : 0;
                ImGui::SameLine(); ImGui::SetNextItemWidth(90.0f);
                if (ImGui::Combo("Filter", &fi, "Linear\0Nearest\0"))
                {
                    u32 nf = fi == 1 ? GL_NEAREST : GL_LINEAR;
                    resources->textureFilterModes[idx] = nf;
                    u32 gh = resources->textureHandles[idx];
                    if (gh) { glTextureParameteri(gh, GL_MIN_FILTER, nf); glTextureParameteri(gh, GL_MAG_FILTER, nf); }
                }
            }
            ImGui::PopID();
        }
        return;
    }

    const f32 thumbSize = 64.0f;
    ImGui::BeginChild("##texList", ImVec2(0, 0), false);
    for (u32 i = 0; i < resources->textureIDs.capacity; i++)
    {
        if (!resources->textureIDs.pairs[i].occupied) continue;
        const c8 *name = (const c8 *)resources->textureIDs.pairs[i].key;
        u32 idx        = *(u32 *)resources->textureIDs.pairs[i].value;
        if (idx >= resources->textureUsed) continue;
        if (texFilter[0] != '\0' && !strstr(name, texFilter)) continue;

        u32 glHandle = resources->textureHandles[idx];
        ImGui::PushID((int)idx);
        if (glHandle)
            ImGui::Image((void *)(intptr_t)glHandle, ImVec2(thumbSize, thumbSize), ImVec2(0,1), ImVec2(1,0));
        else
        {
            ImGui::Dummy(ImVec2(thumbSize, thumbSize));
            ImGui::GetWindowDrawList()->AddRect(
                ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                IM_COL32(120,120,120,180));
        }
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Text("%s", name);
        ImGui::TextDisabled("slot %u  GL %u", idx, glHandle);
        
        // Alpha cutoff toggle
        if (resources->textureFlags)
        {
            b8 isTransparent = (resources->textureFlags[idx] & 0x01) != 0;
            if (ImGui::Checkbox("Alpha Cutoff##tex", &isTransparent))
            {
                if (isTransparent)
                    resources->textureFlags[idx] |= 0x01;
                else
                    resources->textureFlags[idx] &= ~0x01;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Enable alpha cutoff for this texture");
            
            // Alpha threshold slider (only when enabled)
            if (isTransparent && resources->textureAlphaThresholds)
            {
                ImGui::SetNextItemWidth(100.0f);
                ImGui::SliderFloat("Threshold##tex", &resources->textureAlphaThresholds[idx], 0.0f, 1.0f, "%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Alpha threshold: pixels below this value will be discarded");
            }
        }
        
        // Wrap mode selector
        if (resources->textureWrapModes)
        {
            i32 wrapIndex = 0;
            u32 wrapMode = resources->textureWrapModes[idx];
            if (wrapMode == GL_CLAMP_TO_EDGE) wrapIndex = 1;
            else if (wrapMode == GL_MIRRORED_REPEAT) wrapIndex = 2;
            
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::Combo("Wrap##tex", &wrapIndex, "Repeat\0Clamp\0Mirror\0"))
            {
                u32 newWrap = GL_REPEAT;
                if (wrapIndex == 1) newWrap = GL_CLAMP_TO_EDGE;
                else if (wrapIndex == 2) newWrap = GL_MIRRORED_REPEAT;
                
                INFO("COMBO CHANGE: texture '%s' (idx %u) wrap mode changed to %u", name, idx, newWrap);
                resources->textureWrapModes[idx] = newWrap;
                
                // Apply to GL texture immediately
                u32 glHandle = resources->textureHandles[idx];
                if (glHandle != 0)
                {
                    glTextureParameteri(glHandle, GL_TEXTURE_WRAP_S, newWrap);
                    glTextureParameteri(glHandle, GL_TEXTURE_WRAP_T, newWrap);
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Texture wrapping mode: Repeat, Clamp, or Mirror");
        }
        
        // Filter mode selector
        if (resources->textureFilterModes)
        {
            i32 filterIndex = 0;
            u32 filterMode = resources->textureFilterModes[idx];
            if (filterMode == GL_NEAREST) filterIndex = 1;
            
            ImGui::SetNextItemWidth(100.0f);
            if (ImGui::Combo("Filter##tex", &filterIndex, "Linear\0Nearest\0"))
            {
                u32 newFilter = GL_LINEAR;
                if (filterIndex == 1) newFilter = GL_NEAREST;
                
                INFO("COMBO CHANGE: texture '%s' (idx %u) filter mode changed to %u", name, idx, newFilter);
                resources->textureFilterModes[idx] = newFilter;
                
                // Apply to GL texture immediately
                u32 glHandle = resources->textureHandles[idx];
                if (glHandle != 0)
                {
                    glTextureParameteri(glHandle, GL_MIN_FILTER, newFilter);
                    glTextureParameteri(glHandle, GL_MAG_FILTER, newFilter);
                }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Texture filtering mode: Linear (smooth) or Nearest (pixelated)");
        }
        
        ImGui::EndGroup();
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

static void drawResourceTab_Shaders()
{
    if (!resources) return;
    ImGui::TextDisabled("%u project  +  %u editor  shaders tracked",
        g_trackedProjectShaderCount, g_editorShaderCount);
    ImGui::Separator();

    ImGui::BeginChild("##shaderList", ImVec2(0, 0), false);

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.75f, 0.3f, 1.0f));
    ImGui::TextUnformatted("Editor shaders");
    ImGui::PopStyleColor();
    ImGui::Separator();
    for (u32 i = 0; i < g_editorShaderCount; i++)
    {
        EditorTrackedShader &e = g_editorShaders[i];
        ImGui::PushID((int)i);
        ImGui::BeginGroup();
        ImGui::Text("%s", e.vertPath);
        ImGui::TextDisabled("frag: %s  GL: %u", e.fragPath, *e.handlePtr);
        if (ImGui::SmallButton("Recompile"))
        {
            u32 old = *e.handlePtr;
            u32 np  = createGraphicsProgram(e.vertPath, e.fragPath);
            if (np) {
                if (shaderHandles && old)
                    for (u32 j = 0; j < entityCount; j++)
                        if (shaderHandles[j] == old) shaderHandles[j] = np;
                freeShader(old);
                *e.handlePtr = np;
                e.vertMtime = getFileMtime(e.vertPath);
                e.fragMtime = getFileMtime(e.fragPath);
                if (e.handlePtr == &shader)       materialUniforms = getMaterialUniforms(shader);
                else if (e.handlePtr == &arrowShader) colourLocation = glGetUniformLocation(arrowShader, "colour");
                else if (e.handlePtr == &skyboxShader) {
                    skyboxViewLoc = glGetUniformLocation(skyboxShader, "view");
                    skyboxProjLoc = glGetUniformLocation(skyboxShader, "projection");
                } else if (e.handlePtr == &idShader) idLocation = glGetUniformLocation(idShader, "entityID");
                INFO("Recompiled: %s", e.vertPath);
            } else ERROR("Failed to recompile: %s", e.vertPath);
        }
        ImGui::EndGroup();
        ImGui::Separator();
        ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.85f, 0.5f, 1.0f));
    ImGui::TextUnformatted("Project shaders");
    ImGui::PopStyleColor();
    ImGui::Separator();
    if (g_trackedProjectShaderCount == 0)
        ImGui::TextDisabled("No project shaders loaded.");
    for (u32 i = 0; i < g_trackedProjectShaderCount; i++)
    {
        TrackedProjectShader &t = g_trackedProjectShaders[i];
        if (!t.valid) continue;
        u32 idx = 0;
        u32 glHandle = 0;
        if (findInMap(&resources->shaderIDs, t.name, &idx))
            glHandle = resources->shaderHandles[idx];
        ImGui::PushID((int)(1000 + i));
        ImGui::BeginGroup();
        ImGui::Text("%s", t.name);
        ImGui::TextDisabled("vert: %s  GL: %u", t.vertPath, glHandle);
        ImGui::TextDisabled("frag: %s", t.fragPath);
        if (ImGui::SmallButton("Recompile##proj"))
        {
            u32 np = createGraphicsProgram(t.vertPath, t.fragPath);
            if (np && glHandle) {
                if (shaderHandles)
                    for (u32 j = 0; j < entityCount; j++)
                        if (shaderHandles[j] == glHandle) shaderHandles[j] = np;
                freeShader(glHandle);
                resources->shaderHandles[idx] = np;
                t.vertMtime = getFileMtime(t.vertPath);
                t.fragMtime = getFileMtime(t.fragPath);
                INFO("Recompiled project shader: %s", t.name);
            } else ERROR("Failed to recompile project shader: %s", t.name);
        }
        ImGui::EndGroup();
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

static void drawResourceTab_Models()
{
    if (!resources) return;
    static bool mdlGridView = false;
    static c8 mdlFilter[128] = "";

    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputText("Filter##mdlF", mdlFilter, sizeof(mdlFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%u / %u models", resources->modelUsed, resources->modelCount);
    ImGui::SameLine();
    if (ImGui::Button(mdlGridView ? "List View" : "Grid View"))
        mdlGridView = !mdlGridView;
    ImGui::Separator();

    if (mdlGridView)
    {
        const int   mdlCols    = 4;
        const float mdlThumb   = 80.0f;
        const float mdlSpacing = ImGui::GetStyle().ItemSpacing.x;
        const float mdlFP      = ImGui::GetStyle().FramePadding.x;
        const float mdlBtnW    = mdlThumb + mdlFP * 2.0f;
        const float mdlPanelW  = mdlCols * mdlBtnW + (mdlCols - 1) * mdlSpacing
                                 + ImGui::GetStyle().ScrollbarSize + 8.0f;

        ImGui::BeginChild("##mdlGridLeft", ImVec2(mdlPanelW, 0), true);
        int col = 0;
        for (u32 i = 0; i < resources->modelIDs.capacity; i++)
        {
            if (!resources->modelIDs.pairs[i].occupied) continue;
            const c8 *name = (const c8 *)resources->modelIDs.pairs[i].key;
            u32 idx        = *(u32 *)resources->modelIDs.pairs[i].value;
            if (idx >= resources->modelUsed) continue;
            if (mdlFilter[0] != '\0' && !strstr(name, mdlFilter)) continue;
            Model *m = &resources->modelBuffer[idx];

            ImGui::PushID((int)idx);
            bool sel   = (g_selectedModelIdx == (i32)idx);
            u32  thumb = modelThumbGet(idx);

            ImGui::BeginGroup();

            if (sel)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));

            bool clicked = false;
            if (thumb)
                clicked = ImGui::ImageButton("##t", (void *)(intptr_t)thumb,
                                             ImVec2(mdlThumb, mdlThumb), ImVec2(0, 1), ImVec2(1, 0));
            else
                clicked = ImGui::Button("##t", ImVec2(mdlBtnW, mdlBtnW));

            if (clicked)
                g_selectedModelIdx = (i32)idx;

            if (sel)
                ImGui::PopStyleColor();

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\nmeshes: %u  r: %.2f", name, m->meshCount, m->boundingRadius);

            ImGui::EndGroup();
            ImGui::PopID();

            col++;
            if (col < mdlCols)
                ImGui::SameLine();
            else
                col = 0;
        }
        ImGui::EndChild();
    }
    else
    {
        ImGui::BeginChild("##modelList", ImVec2(220, 0), true);
        for (u32 i = 0; i < resources->modelIDs.capacity; i++)
        {
            if (!resources->modelIDs.pairs[i].occupied) continue;
            const c8 *name = (const c8 *)resources->modelIDs.pairs[i].key;
            u32 idx        = *(u32 *)resources->modelIDs.pairs[i].value;
            if (idx >= resources->modelUsed) continue;
            if (mdlFilter[0] != '\0' && !strstr(name, mdlFilter)) continue;
            Model *m = &resources->modelBuffer[idx];
            ImGui::PushID((int)idx);
            bool selected = (g_selectedModelIdx == (i32)idx);
            c8 label[128];
            snprintf(label, sizeof(label), "%s##mdl%u", name, idx);
            if (ImGui::Selectable(label, selected))
                g_selectedModelIdx = (i32)idx;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("meshes: %u  radius: %.2f", m->meshCount, m->boundingRadius);
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    ImGui::SameLine();

    // Right panel — preview + info (shared by both modes)
    ImGui::BeginChild("##modelDetail", ImVec2(0, 0), false);

    if (g_selectedModelIdx < 0 || (u32)g_selectedModelIdx >= resources->modelUsed)
    {
        ImGui::TextDisabled("Select a model from the list.");
        ImGui::EndChild();
        return;
    }

    u32 modelIdx = (u32)g_selectedModelIdx;
    Model *m = &resources->modelBuffer[modelIdx];

    // Find model name
    const c8 *modelName = "(unnamed)";
    for (u32 i = 0; i < resources->modelIDs.capacity; i++)
    {
        if (!resources->modelIDs.pairs[i].occupied) continue;
        if (*(u32 *)resources->modelIDs.pairs[i].value == modelIdx)
        { modelName = (const c8 *)resources->modelIDs.pairs[i].key; break; }
    }

    // Rendered preview centred in panel
    renderModelPreview(modelIdx);
    if (g_modelPreviewOutputFBO.texture)
    {
        static const f32 MDL_PREV = 180.0f;
        f32 panelW  = ImGui::GetContentRegionAvail().x;
        f32 offsetX = (panelW - MDL_PREV) * 0.5f;
        if (offsetX > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offsetX);
        ImGui::Image(
            (void *)(intptr_t)g_modelPreviewOutputFBO.texture,
            ImVec2(MDL_PREV, MDL_PREV),
            ImVec2(0, 1), ImVec2(1, 0));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Deferred preview with scene lights");
    }

    ImGui::Spacing();
    ImGui::Text("%s", modelName);
    ImGui::Separator();
    ImGui::TextDisabled("Slot:          %u", modelIdx);
    ImGui::TextDisabled("Meshes:        %u", m->meshCount);
    ImGui::TextDisabled("Materials:     %u", m->materialCount);
    ImGui::TextDisabled("Bounding r:    %.3f", m->boundingRadius);

    // Per-mesh material assignments
    if (m->meshCount > 0 && m->materialIndices)
    {
        ImGui::Spacing();
        ImGui::TextUnformatted("Mesh materials:");
        for (u32 mi = 0; mi < m->meshCount && mi < m->materialCount; mi++)
        {
            u32 matIdx = m->materialIndices[mi];
            const c8 *matName = "(unknown)";
            if (matIdx < resources->materialUsed)
            {
                for (u32 k = 0; k < resources->materialIDs.capacity; k++)
                {
                    if (!resources->materialIDs.pairs[k].occupied) continue;
                    if (*(u32 *)resources->materialIDs.pairs[k].value == matIdx)
                    { matName = (const c8 *)resources->materialIDs.pairs[k].key; break; }
                }
            }
            ImGui::TextDisabled("  [%u] %s", mi, matName);
        }
    }

    ImGui::EndChild();
}

static void scanMaterialPresets(const c8 *projectDir)
{
    g_matPresetCount = 0;
    if (!projectDir || projectDir[0] == '\0') return;

    c8 presetsDir[MAX_PATH_LENGTH];
    snprintf(presetsDir, sizeof(presetsDir), "%s/materials", projectDir);

    u32 totalFiles = 0;
    c8 **files = listFilesInDirectory(presetsDir, &totalFiles);
    if (!files) return;

    for (u32 i = 0; i < totalFiles && g_matPresetCount < MAX_MATERIAL_PRESETS; i++)
    {
        u32 len = (u32)strlen(files[i]);
        if (len > 5 && strcmp(files[i] + len - 5, ".drmt") == 0)
        {
            strncpy(g_matPresetPaths[g_matPresetCount], files[i], MAX_PATH_LENGTH - 1);
            g_matPresetPaths[g_matPresetCount][MAX_PATH_LENGTH - 1] = '\0';

            // Read just the name field from the file header without a full load
            c8 presetName[MAX_NAME_SIZE] = "";
            loadMaterial(files[i], presetName, MAX_NAME_SIZE);
            if (presetName[0] != '\0')
                strncpy(g_matPresetNames[g_matPresetCount], presetName, MAX_NAME_SIZE - 1);
            else
            {
                // Fall back to filename stem
                const c8 *stem = strrchr(files[i], '/');
                stem = stem ? stem + 1 : files[i];
                strncpy(g_matPresetNames[g_matPresetCount], stem, MAX_NAME_SIZE - 1);
            }
            g_matPresetNames[g_matPresetCount][MAX_NAME_SIZE - 1] = '\0';
            g_matPresetCount++;
        }
        free(files[i]);
    }
    free(files);
}

static void drawResourceTab_Materials()
{
    if (!resources) return;

    // Left panel — material list
    ImGui::BeginChild("##matList", ImVec2(220, 0), true);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##filter", g_matNameFilter, sizeof(g_matNameFilter));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Filter materials by name");
    ImGui::Separator();

    for (u32 i = 0; i < resources->materialIDs.capacity; i++)
    {
        if (!resources->materialIDs.pairs[i].occupied) continue;
        const c8 *name = (const c8 *)resources->materialIDs.pairs[i].key;
        u32 idx        = *(u32 *)resources->materialIDs.pairs[i].value;
        if (idx >= resources->materialUsed) continue;
        if (g_matNameFilter[0] != '\0' && !strstr(name, g_matNameFilter)) continue;
        bool selected = (g_selectedMaterialIdx == (i32)idx);
        ImGui::PushID((int)idx);
        if (ImGui::Selectable(name, selected))
            g_selectedMaterialIdx = (i32)idx;
        ImGui::PopID();
    }
    ImGui::Spacing();
    if (ImGui::Button("+ New Material", ImVec2(-1, 0)))
    {
        if (resources->materialUsed < resources->materialCount)
        {
            u32 newIdx = resources->materialUsed;
            Material blank = {0};
            blank.colour    = {1.0f, 1.0f, 1.0f};
            blank.roughness = 0.5f;
            resources->materialBuffer[newIdx] = blank;
            c8 newName[64];
            snprintf(newName, sizeof(newName), "Material_%u", newIdx);
            insertMap(&resources->materialIDs, newName, &resources->materialUsed);
            resources->materialUsed++;
            g_selectedMaterialIdx = (i32)newIdx;
            g_matCleanState = blank;
            g_matCleanIdx   = (i32)newIdx;
            INFO("Created material '%s' at index %u", newName, newIdx);
        }
        else WARN("Material buffer full");
    }

    // A copy of the selected material, under a new name, ready to edit on its own.
    if (ImGui::Button("Duplicate", ImVec2(-1, 0)) && g_selectedMaterialIdx >= 0)
    {
        const c8 *sourceName = materialNameOf((u32)g_selectedMaterialIdx);
        c8 copyName[160];
        snprintf(copyName, sizeof(copyName), "%s copy", sourceName ? sourceName : "Material");
        u32 copy = addMaterialCopy((u32)g_selectedMaterialIdx, copyName);
        if (copy != (u32)-1)
        {
            g_selectedMaterialIdx = (i32)copy;
            g_matCleanState = resources->materialBuffer[copy];
            g_matCleanIdx   = (i32)copy;
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy the selected material under a new name");

    // Load preset into the material buffer
    if (ImGui::Button("Load Preset...", ImVec2(-1, 0)))
    {
        scanMaterialPresets(hubProjectDir);
        g_matPresetBrowserOpen = true;
        ImGui::OpenPopup("##matPresetBrowser");
    }

    if (ImGui::BeginPopup("##matPresetBrowser"))
    {
        ImGui::Text("Material Presets");
        ImGui::Separator();
        if (g_matPresetCount == 0)
            ImGui::TextDisabled("No .drmt files found in <project>/materials/");

        for (u32 p = 0; p < g_matPresetCount; p++)
        {
            if (ImGui::Selectable(g_matPresetNames[p]))
            {
                if (resources->materialUsed < resources->materialCount)
                {
                    u32 newIdx = resources->materialUsed;
                    c8 loadedName[MAX_NAME_SIZE] = "";
                    Material loaded = loadMaterial(g_matPresetPaths[p], loadedName, MAX_NAME_SIZE);
                    resources->materialBuffer[newIdx] = loaded;

                    // Use loaded name; if already taken append index suffix
                    c8 finalName[MAX_NAME_SIZE];
                    if (loadedName[0] != '\0')
                        snprintf(finalName, sizeof(finalName), "%s", loadedName);
                    else
                        snprintf(finalName, sizeof(finalName), "Material_%u", newIdx);

                    // Avoid duplicate name in map
                    u32 dummy = 0;
                    if (findInMap(&resources->materialIDs, finalName, &dummy))
                        snprintf(finalName, sizeof(finalName), "%s_%u", loadedName, newIdx);

                    insertMap(&resources->materialIDs, finalName, &newIdx);
                    resources->materialUsed++;
                    g_selectedMaterialIdx = (i32)newIdx;
                    g_matCleanState = loaded;
                    g_matCleanIdx   = (i32)newIdx;
                    INFO("Loaded material preset '%s' into slot %u", finalName, newIdx);
                }
                else WARN("Material buffer full — cannot load preset");
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    ImGui::EndChild();

    ImGui::SameLine();

    // Right panel — preview + editor
    ImGui::BeginChild("##matEdit", ImVec2(0, 0), false);
    if (g_selectedMaterialIdx < 0 || (u32)g_selectedMaterialIdx >= resources->materialUsed)
    {
        ImGui::TextDisabled("Select a material from the list to edit it.");
        ImGui::EndChild();
        return;
    }

    u32 matIdx = (u32)g_selectedMaterialIdx;
    Material *mat = &resources->materialBuffer[matIdx];

    // Snapshot the clean state whenever the selection changes
    materialRememberCleanState(matIdx);

    const c8 *matName = materialNameOf(matIdx);
    if (!matName) matName = "(unnamed)";

    // Preview centred above properties (stacked vertically to keep the panel narrow)
    static const f32 PREV_DISP = 180.0f;
    if (deferredLightingShader && screenQuadMesh)
    {
        renderMaterialPreview(matIdx);
        f32 panelW  = ImGui::GetContentRegionAvail().x;
        f32 offsetX = (panelW - PREV_DISP) * 0.5f;
        if (offsetX > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + offsetX);
        ImGui::Image(
            (void *)(intptr_t)g_matPreviewOutputFBO.texture,
            ImVec2(PREV_DISP, PREV_DISP),
            ImVec2(0, 1), ImVec2(1, 0));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Full deferred pipeline preview with scene lights");
    }
    else ImGui::TextDisabled("Preview unavailable (deferred shader not loaded)");

    ImGui::Spacing();
    ImGui::Text("Material: %s  [%u]", matName, matIdx);
    ImGui::Separator();
    drawMaterialControls(mat, false);   // the same controls as the Inspector's Material block
    ImGui::Spacing();
    ImGui::Separator();

    // Show Save Preset only when the material has unsaved changes
    if (memcmp(mat, &g_matCleanState, sizeof(Material)) != 0)
    {
        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.18f, 0.45f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.58f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.14f, 0.35f, 0.14f, 1.0f));
        if (ImGui::Button("Save Preset", ImVec2(-1, 0)))
        {
            if (hubProjectDir[0] != '\0')
            {
                c8 presetsDir[MAX_PATH_LENGTH];
                snprintf(presetsDir, sizeof(presetsDir), "%s/materials", hubProjectDir);
                createDir(presetsDir);

                c8 filePath[MAX_PATH_LENGTH];
                snprintf(filePath, sizeof(filePath), "%s/%s.drmt", presetsDir, matName);
                if (saveMaterial(filePath, matName, mat))
                {
                    g_matCleanState = *mat;  // mark clean
                }
            }
            else WARN("No project loaded — cannot save preset");
        }
        ImGui::PopStyleColor(3);
        ImGui::Separator();
    }

    if (currentInspectorState == ENTITY_VIEW && inspectorEntityID < entityCount && entityMaterialIDs)
    {
        if (ImGui::Button("Assign to Selected Entity"))
        {
            entityMaterialIDs[inspectorEntityID] = matIdx;
            INFO("Assigned mat %u to entity %u", matIdx, inspectorEntityID);
        }
        ImGui::SameLine();
        const c8 *ename = names ? &names[inspectorEntityID * MAX_NAME_SIZE] : "?";
        ImGui::TextDisabled("-> %s", (ename && ename[0]) ? ename : "(unnamed)");
    }
    else ImGui::TextDisabled("Select an entity in the scene to assign this material.");

    ImGui::EndChild();
}

static void drawResourceTab_Audio()
{
    static c8 audioFilter[128] = "";
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputText("Filter##audF", audioFilter, sizeof(audioFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%u / %u used", resources->audioUsed, resources->audioCount);
    ImGui::Separator();

    if (resources->audioUsed == 0)
    {
        ImGui::TextDisabled("No audio clips loaded.");
        ImGui::TextDisabled("Drop .wav or .mp3 files into your project's audio/ folder.");
        return;
    }

    ImGui::BeginChild("##audioList", ImVec2(0, 0), false);
    for (u32 i = 0; i < resources->audioIDs.capacity; i++)
    {
        if (!resources->audioIDs.pairs[i].occupied) continue;
        const c8 *name = (const c8 *)resources->audioIDs.pairs[i].key;
        u32 idx        = *(u32 *)resources->audioIDs.pairs[i].value;
        if (idx >= resources->audioUsed) continue;
        if (audioFilter[0] != '\0' && !strstr(name, audioFilter)) continue;

        AudioClip *clip = &resources->audioBuffer[idx];

        ImGui::PushID((int)idx);
        ImGui::AlignTextToFramePadding();

        // Play button
        if (audio && ImGui::SmallButton("Play"))
            playSoundID(idx, 0.8f);
        ImGui::SameLine();

        // Name + info
        f32 seconds = 0.0f;
        if (clip->spec.freq > 0 && clip->spec.channels > 0)
        {
            u32 bytesPerSample = 0;
            switch (clip->spec.format)
            {
                case SDL_AUDIO_U8:  case SDL_AUDIO_S8:  bytesPerSample = 1; break;
                case SDL_AUDIO_S16: case SDL_AUDIO_S16BE: bytesPerSample = 2; break;
                case SDL_AUDIO_S32: case SDL_AUDIO_F32: bytesPerSample = 4; break;
                default: bytesPerSample = 2; break;
            }
            u32 bytesPerFrame = bytesPerSample * clip->spec.channels;
            if (bytesPerFrame > 0)
                seconds = (f32)clip->byteLen / (f32)(bytesPerFrame * clip->spec.freq);
        }

        c8 info[128];
        snprintf(info, sizeof(info), "%s  [%uch  %uHz  %.1fs  %ukB]",
                 name,
                 clip->spec.channels,
                 clip->spec.freq,
                 seconds,
                 clip->byteLen / 1024);
        ImGui::TextUnformatted(info);

        ImGui::PopID();
    }
    ImGui::EndChild();
}

static void drawResourceManagerWindow()
{
    if (!showResourceManager) return;
    if (!resources) return;

    ImGui::SetNextWindowSize(ImVec2(660, 560), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Resource Manager", &showResourceManager))
    { ImGui::End(); return; }

    // If tab was set externally (e.g. from inspector Edit button), jump to it
    static i32 pendingTab = -1;
    if (g_resourceManagerTab >= 0) { pendingTab = g_resourceManagerTab; g_resourceManagerTab = -1; }

    if (ImGui::BeginTabBar("##resTabs"))
    {
        auto setTabActive = [&](i32 tabIdx) -> ImGuiTabItemFlags {
            if (pendingTab == tabIdx) { pendingTab = -1; return ImGuiTabItemFlags_SetSelected; }
            return ImGuiTabItemFlags_None;
        };

        if (ImGui::BeginTabItem("Textures", nullptr, setTabActive(0)))
        { drawResourceTab_Textures(); ImGui::EndTabItem(); }

        if (ImGui::BeginTabItem("Shaders", nullptr, setTabActive(1)))
        { drawResourceTab_Shaders(); ImGui::EndTabItem(); }

        if (ImGui::BeginTabItem("Models", nullptr, setTabActive(2)))
        { drawResourceTab_Models(); ImGui::EndTabItem(); }

        if (ImGui::BeginTabItem("Materials", nullptr, setTabActive(3)))
        { drawResourceTab_Materials(); ImGui::EndTabItem(); }

        if (ImGui::BeginTabItem("Audio", nullptr, setTabActive(4)))
        { drawResourceTab_Audio(); ImGui::EndTabItem(); }

        ImGui::EndTabBar();
    }

    ImGui::End();
}


//=====================================================================================================================
// loaded entities
//=====================================================================================================================
// Most rows one archetype table shows; more would freeze the UI with millions of entities.
#define LOADED_ENTITIES_DISPLAY_MAX 500

// One table of an archetype's rows, read from the stores: Alive (buffered), model
// (renderable), position and scale (transform), velocity (body). A dead or unattached
// row shows "-", because every id is checked before it is read.
static void drawStoreEntityTable(Archetype *arch, const c8 *tableId)
{
    const i32 aliveField = FLAG_CHECK(arch->flags, ARCH_BUFFERED) ? 0 : -1;  // pools keep Alive at index 0

    for (u32 c = 0; c < arch->activeChunkCount; c++)
    {
        void **fields = getArchetypeFields(arch, c);
        if (!fields) continue;
        u32 chunkCount = arch->arena[c].count;

        b8          *alive = aliveField >= 0          ? (b8          *)fields[aliveField]          : nullptr;
        TransformID *tids  = arch->transformField >= 0 ? (TransformID *)fields[arch->transformField] : nullptr;
        RenderID    *rids  = arch->renderField    >= 0 ? (RenderID    *)fields[arch->renderField]    : nullptr;
        BodyID      *bids  = arch->bodyField      >= 0 ? (BodyID      *)fields[arch->bodyField]      : nullptr;

        u32 displayMax = chunkCount < LOADED_ENTITIES_DISPLAY_MAX ? chunkCount : LOADED_ENTITIES_DISPLAY_MAX;
        if (chunkCount > displayMax)
            ImGui::TextDisabled("Showing %u / %u (capped for performance)", displayMax, chunkCount);

        if (!tids)
        {
            ImGui::TextDisabled("No Transform field: data-only, not drawn or simulated.");
            continue;
        }

        ImGui::PushID((int)c);
        if (ImGui::BeginTable(tableId, 6,
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
            ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 16)))
        {
            ImGui::TableSetupColumn("ID",       ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Alive",    ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Model",    ImGuiTableColumnFlags_WidthFixed, 50.0f);
            // Wide enough for "-123.4, -123.4, -123.4". In a narrow panel the table scrolls sideways
            // instead of cutting the numbers off.
            const f32 VECTOR_COLUMN_WIDTH = 170.0f;
            ImGui::TableSetupColumn("Position", ImGuiTableColumnFlags_WidthFixed, VECTOR_COLUMN_WIDTH);
            ImGui::TableSetupColumn("Scale",    ImGuiTableColumnFlags_WidthFixed, VECTOR_COLUMN_WIDTH);
            ImGui::TableSetupColumn("Velocity", ImGuiTableColumnFlags_WidthFixed, VECTOR_COLUMN_WIDTH);
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper;
            clipper.Begin((int)displayMax);
            while (clipper.Step())
            {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++)
                {
                    u32 e = (u32)row;
                    const bool hasTransform = transformIsValid(tids[e]);
                    const bool hasRender    = rids && renderableIsValid(rids[e]);
                    const bool hasBody      = bids && bodyIsValid(bids[e]);
                    Transform  storeT = hasTransform ? transformGet(tids[e]) : Transform{};

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%u", e);

                    ImGui::TableSetColumnIndex(1);
                    if (alive)
                        ImGui::TextColored(alive[e] ? ImVec4(0,1,0,1) : ImVec4(1,0,0,1), alive[e] ? "Y" : "N");
                    else
                        ImGui::TextDisabled("-");

                    ImGui::TableSetColumnIndex(2);
                    if (hasRender) ImGui::Text("%u", renderables->modelID[renderableIndex(rids[e])]);
                    else           ImGui::TextDisabled("-");

                    ImGui::TableSetColumnIndex(3);
                    if (hasTransform) ImGui::Text("%.1f, %.1f, %.1f", storeT.pos.x, storeT.pos.y, storeT.pos.z);
                    else              ImGui::TextDisabled("-");

                    ImGui::TableSetColumnIndex(4);
                    if (hasTransform) ImGui::Text("%.2f, %.2f, %.2f", storeT.scale.x, storeT.scale.y, storeT.scale.z);
                    else              ImGui::TextDisabled("-");

                    ImGui::TableSetColumnIndex(5);
                    if (hasBody)
                    {
                        Vec3 v = bodies->velocity[bodyIndex(bids[e])];
                        ImGui::Text("%.2f, %.2f, %.2f", v.x, v.y, v.z);
                    }
                    else
                        ImGui::TextDisabled("-");
                }
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    }
}

static u32 archetypeRowCount(const Archetype *arch)
{
    // A pool's chunk count is a high-water mark: despawned rows stay below it. Count the live ones.
    if (FLAG_CHECK(arch->flags, ARCH_BUFFERED)) return arch->cachedEntityCount;
    u32 count = 0;
    for (u32 c = 0; c < arch->activeChunkCount; c++)
        count += arch->arena[c].count;
    return count;
}

// The "Runtime" tab of the Entities panel: the live entities, per archetype.
static void drawRuntimeEntitiesTab(void)
{
    if (!g_gameRunning)
    {
        ImGui::Spacing();
        ImGui::TextWrapped("The game is not running.");
        ImGui::TextDisabled("Press Play (F5) to see the live entities here.");
        return;
    }

    u32 totalEntities = 0;
    u32 totalArchetypes = 0;

    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        Archetype *arch = &g_ecsArchetypes[a];
        if (!arch->layout || !arch->arena) continue;

        u32 count = archetypeRowCount(arch);
        if (count == 0) continue;

        totalArchetypes++;
        totalEntities += count;

        c8 header[128];
        snprintf(header, sizeof(header), "%s (%u entities)###arch%u",
                 g_archRegistry.entries[a].name, count, a);
        if (!ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen)) continue;

        StructLayout *layout = arch->layout;
        if (ImGui::TreeNode("Fields"))
        {
            for (u32 f = 0; f < layout->count; f++)
                ImGui::BulletText("[%u] %s (%u bytes)", f, layout->fields[f].name, layout->fields[f].size);
            ImGui::TreePop();
        }
        drawStoreEntityTable(arch, "##entities");
    }

    // Game-side archetypes — query via druidGetGameArchetypes export if game is running
    if (g_gameRunning && g_gameDLL.loaded)
    {
        typedef u32 (*GetArchsFn)(Archetype **out, u32 max);
        GetArchsFn getArchs = (GetArchsFn)dllSymbol(&g_gameDLL.dll, "druidGetGameArchetypes");
        if (getArchs)
        {
            Archetype *gameArchs[32];
            u32 gameArchCount = getArchs(gameArchs, 32);

            for (u32 a = 0; a < gameArchCount; a++)
            {
                Archetype *arch = gameArchs[a];
                if (!arch || !arch->layout || !arch->arena) continue;

                u32 count = archetypeRowCount(arch);
                totalArchetypes++;
                totalEntities += count;

                c8 header[128];
                snprintf(header, sizeof(header), "%s (%u entities) [game]###gameArch%u",
                         arch->layout->name, count, a);
                if (ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen))
                    drawStoreEntityTable(arch, "##gameEntities");
            }
        }
    }

    if (totalArchetypes == 0)
        ImGui::TextDisabled("The game is running, but no archetype has any entities yet.");
    else
        ImGui::Text("Total: %u archetypes, %u entities, %u bodies", totalArchetypes, totalEntities,
                    bodies ? bodies->liveCount : 0);
}

// temporary file used to snapshot the scene before play-mode
static const c8 *PLAY_SNAPSHOT_PATH = "__play_snapshot__.drsc";
static b8 g_hasPlaySnapshot = false;

static b8 saveEditorSceneTo(const c8 *fullPath);

static void snapshotScene()
{
    c8 fullPath[MAX_PATH_LENGTH];
    snprintf(fullPath, sizeof(fullPath), "%s/%s", hubProjectDir, PLAY_SNAPSHOT_PATH);
    g_hasPlaySnapshot = saveEditorSceneTo(fullPath);
    if (!g_hasPlaySnapshot)
        WARN("Failed to snapshot scene before play");
}

// The live scene (entities and materials) to a scene file. Used by the play snapshot and the self-test.
static b8 saveEditorSceneTo(const c8 *fullPath)
{
    SceneData sd = {0};
    sd.archetypeCount = 1;
    sd.archetypes = &sceneArchetype;
    strncpy(sd.archetypeNames[0], "SceneEntity", MAX_SCENE_NAME - 1);
    sceneArchetype.arena[0].count = entityCount;
    sceneArchetype.cachedEntityCount = entityCount;
    if (entityCount > 0 && sceneArchetype.activeChunkCount == 0)
        sceneArchetype.activeChunkCount = 1;
    sd.materialCount = resources->materialUsed;
    sd.materials     = resources->materialBuffer;
    editorLendSceneTexRefs(&sd);
    syncSceneArchetypeHashesFromIDs();
    return saveScene(fullPath, &sd);
}

// Every save the user asks for goes through here (Ctrl+S, Save As, Save & Exit), so the
// "saved" state used by the unsaved-changes check is updated in one place.
// Refused while the game runs: the scene on screen is then the play state, and saving it
// would write moved entities over the real scene.
static b8 saveSceneForUser(const c8 *fullPath, c8 *why, u32 whySize)
{
    if (g_gameRunning)
    {
        snprintf(why, whySize, "The game is running, so the scene on screen is its play state. Stop the game, then save.");
        ERROR("Save: %s", why);
        return false;
    }
    if (!saveEditorSceneTo(fullPath))
    {
        snprintf(why, whySize, "The file could not be written: %.200s", fullPath);
        ERROR("Failed to save scene to %s", fullPath);
        return false;
    }
    changesMarkSaved();
    INFO("Scene saved to %s", fullPath);
    return true;
}

b8 editorSaveCurrentScene(c8 *why, u32 whySize)
{
    if (scenePathBuffer[0] == '\0')
    {
        snprintf(why, whySize, "This scene has no file yet. Use Scene > Save Scene As... first.");
        ERROR("Save: %s", why);
        return false;
    }
    return saveSceneForUser(scenePathBuffer, why, whySize);
}

void editorSceneDisplayName(c8 *out, u32 outSize)
{
    const c8 *path = scenePathBuffer;
    if (path[0] == '\0')
    {
        snprintf(out, outSize, "Untitled");
        return;
    }
    const c8 *slash = strrchr(path, '/');
    const c8 *backslash = strrchr(path, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    const c8 *name = slash ? slash + 1 : path;

    snprintf(out, outSize, "%s", name);
    size_t length = strlen(out);
    if (length > 5 && strcmp(out + length - 5, ".drsc") == 0)
        out[length - 5] = '\0';
}

static void restoreSnapshot()
{
    if (!g_hasPlaySnapshot) return;

    c8 fullPath[MAX_PATH_LENGTH];
    snprintf(fullPath, sizeof(fullPath), "%s/%s", hubProjectDir, PLAY_SNAPSHOT_PATH);

    SceneData sd = loadScene(fullPath);
    if (sd.archetypeCount > 0 && sd.archetypes)
    {
        sceneRemapModelIDs(&sd);

        // During play mode the game DLL may have reallocated archetype arenas,
        // leaving stale pointers. Zero out before destroy to avoid heap corruption.
        // intentional leak — one-time play-mode allocs
        if (sceneArchetype.arena)
        {
            for (u32 ci = 0; ci < sceneArchetype.arenaCount; ci++)
            {
                sceneArchetype.arena[ci].fields = nullptr;
                sceneArchetype.arena[ci].data   = nullptr;
            }
        }
        destroyArchetype(&sceneArchetype);
        sceneArchetype  = sd.archetypes[0];
        dfree(sd.archetypes, sizeof(Archetype) * sd.archetypeCount, MEM_TAG_SCENE);
        sd.archetypes = nullptr;
        entitySizeCache = sceneArchetype.capacity;
        
        // Validate that arena was properly initialized before accessing it
        if (sceneArchetype.arenaCount > 0 && sceneArchetype.arena)
        {
            entityCount = sceneArchetype.arena[0].count;
        }
        else
        {
            ERROR("restoreSnapshot: loaded archetype has no valid arena (arenaCount=%u, arena=%p)",
                  sceneArchetype.arenaCount, sceneArchetype.arena);
            entityCount = 0;
        }
        entitySize      = (i32)entitySizeCache;
        migrateSceneArchetypeIfNeeded();
        rebindArchetypeFields();
        remapSceneArchetypeIDsFromHashes();
        applySceneCameraEntityToSceneCam();

        if (sd.materialCount > 0 && sd.materials)
        {
            u32 count = sd.materialCount;
            if (count > resources->materialCount)
                count = resources->materialCount;
            memcpy(resources->materialBuffer, sd.materials,
                   sizeof(Material) * count);
            resources->materialUsed = count;
            dfree(sd.materials, sizeof(Material) * sd.materialCount, MEM_TAG_SCENE);
            editorAdoptSceneTexRefs(&sd);
        }
        if (sd.modelRefs)
            dfree(sd.modelRefs, sizeof(c8[MAX_NAME_SIZE]) * sd.modelRefCount, MEM_TAG_SCENE);

        inspectorEntityID     = 0;
        currentInspectorState = EMPTY_VIEW;
        manipulateTransform   = false;
        INFO("Scene restored from play-mode snapshot");
    }
    else
    {
        WARN("Failed to restore scene from snapshot");
    }

    remove(fullPath);
    g_hasPlaySnapshot = false;
}

// Play starts the game camera (the renderer's active camera slot) at the scene's
// camera entity, if there is one. Otherwise it starts where the editor camera is,
// because edit mode keeps that slot in step with the editor camera. The editor
// camera itself does not move: the Viewport keeps its view during play.
static void startGameCameraAtSceneCamera()
{
    i32 camEntity = findSceneCameraEntity();
    if (camEntity < 0) return;

    Camera *gameCam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
    if (!gameCam)
    {
        ERROR("Play: the renderer has no active camera, so the scene camera cannot be applied");
        return;
    }
    gameCam->pos         = positions[camEntity];
    gameCam->orientation = rotations[camEntity];
}

void doBuildAndRun()
{
    if (g_gameRunning && g_gameDLL.loaded)
    {
        g_gameDLL.plugin.destroy();
        unloadGameDLL(&g_gameDLL);
        g_gameRunning = false;
    }

    // The compiler's output goes into the Output panel as "Build" lines.
    consoleShowBuild();
    b8 built = buildProject(hubProjectDir, g_buildLog, sizeof(g_buildLog));
    consoleAddBuildLog(g_buildLog);
    if (!built)
    {
        ERROR("Build failed");
        return;
    }

    c8 dllPath[MAX_PATH_LENGTH];
    b8 dllLoaded = false;

#ifdef _WIN32
    // Try common DLL naming conventions and output directories (MinGW, MSVC Debug/Release)
    static const c8 *dllCandidates[] = {
        "bin/libgame.dll",
        "bin/game.dll",
        "bin/Debug/game.dll",
        "bin/Debug/libgame.dll",
        "bin/Release/game.dll",
        "bin/Release/libgame.dll"
    };
    for (u32 ci = 0; ci < sizeof(dllCandidates) / sizeof(dllCandidates[0]); ci++)
    {
        snprintf(dllPath, sizeof(dllPath), "%s/%s", hubProjectDir, dllCandidates[ci]);
        if (fileExists(dllPath) && loadGameDLL(dllPath, &g_gameDLL))
        {
            dllLoaded = true;
            break;
        }
    }
#else
    snprintf(dllPath, sizeof(dllPath), "%s/bin/libgame.so", hubProjectDir);
    dllLoaded = loadGameDLL(dllPath, &g_gameDLL);
#endif

    if (!dllLoaded)
    {
        ERROR("Failed to load game DLL (tried multiple paths under %s/bin/)", hubProjectDir);
        return;
    }

    // snapshot the current scene so we can restore it when play stops
    snapshotScene();
    g_keptValueCount = 0;   // Keep presses belong to one run

    startGameCameraAtSceneCamera();

    g_gameDLL.plugin.init(hubProjectDir);

    // Auto-discover ECS system entry points from the loaded game DLL.
    // For each registered archetype, try to find druidGetECSSystem_<name>.
    g_ecsSystemCount = 0;
    if (g_archRegistry.count == 0)
        WARN("No archetypes registered — ECS system discovery will be skipped. "
             "Create archetypes in the Prefabs window first.");
    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        ECSSystemPlugin sys = {0};
        INFO("Looking for ECS entry: druidGetECSSystem_%s", g_archRegistry.entries[a].name);
        if (loadECSSystemFromHandle(&g_gameDLL.dll, g_archRegistry.entries[a].name, &sys))
        {
            g_ecsSystems[a] = sys;
            g_ecsSystemLoaded[a] = true;
            g_ecsSystemCount++;
            // init is NOT called here: populateEcsArchetypes (below) destroys, zeroes and
            // re-creates the archetype slot, which would wipe whatever init registered on it
            // (collision callbacks, trigger flag). It calls init once the archetype exists.
            INFO("Loaded ECS system: %s", g_archRegistry.entries[a].name);
        }
        else
        {
            g_ecsSystemLoaded[a] = false;
        }
    }

    // Create per-system archetypes so each ECS system only touches its own
    // entities (those with a matching archetypeID in the scene).
    populateEcsArchetypes();
    entitySetDespawnObserver(onEcsEntityDespawned);

    // Physics world with the game's configured gravity and timestep. It simulates every
    // body in the body store: the archetype rows got theirs in populateEcsArchetypes,
    // and scene colliders no running archetype claims get static ones here.
    RuntimeConfig runtimeCfg = runtimeDefaultConfig();
    physInit(runtimeCfg.gravity, runtimeCfg.physicsTimestep);
    if (!physicsWorld)
        ERROR("doBuildAndRun: physInit failed — nothing will be simulated");
    createSceneColliderBodies();

    g_gameRunning = true;
    g_entitiesTabRequest = ENTITIES_TAB_RUNTIME;
    g_focusGameTab = true;
    INFO("Game started (%u ECS systems discovered)", g_ecsSystemCount);
}

void doStopGame()
{
    if (!g_gameRunning) return;

    // Destroy ECS systems before unloading the DLL
    for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
    {
        if (g_ecsSystemLoaded[a] && g_ecsSystems[a].destroy)
            g_ecsSystems[a].destroy();
        g_ecsSystemLoaded[a] = false;
        memset(&g_ecsSystems[a], 0, sizeof(ECSSystemPlugin));
    }
    g_ecsSystemCount = 0;

    // Scene colliders and the world go first; the archetypes free their own bodies.
    sceneBodiesDestroy();
    physShutdown();

    // Destroy per-system archetypes (must happen while DLL is still loaded
    // since the layouts belong to the DLL). This also drops their queued despawns and
    // zeroes their collision callbacks, so nothing points into the DLL after it unloads.
    entitySetDespawnObserver(NULL);
    cleanupEcsArchetypes();

    if (g_gameDLL.loaded)
        g_gameDLL.plugin.destroy();

    unloadGameDLL(&g_gameDLL);
    g_gameRunning = false;

    // restore the scene to its pre-play state. The editor camera stays where it
    // is: restoreSnapshot would move it to the scene camera entity, and the
    // Viewport is the free editor camera before, during and after play.
    Camera editorCam = sceneCam;
    restoreSnapshot();
    sceneCam = editorCam;
    // After the restore, or it would overwrite them. Part of the post-Stop state, so not an
    // undo entry of their own.
    entityDataApplyKeptValues();
    g_entitiesTabRequest = ENTITIES_TAB_SCENE;   // the runtime list is empty now
    INFO("Game stopped");
}

static void drawCameraSettingsWindow()
{
    if (!showCameraSettings) return;

    ImGui::SetNextWindowSize(ImVec2(320, 220), ImGuiCond_FirstUseEver);
    ImGui::Begin("Camera Settings", &showCameraSettings);

    ImGui::SliderFloat("FOV",      &g_editorFov,  10.0f,  170.0f, "%.1f deg");
    ImGui::SliderFloat("Near Clip",&g_editorNear,  0.001f, 10.0f,  "%.3f",  ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Far Clip", &g_editorFar,   10.0f,  100000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text("Movement");
    ImGui::SliderFloat("Move Speed", &camMoveSpeed, CAM_SPEED_MIN, CAM_SPEED_MAX, "%.2f",
                       ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    ImGui::TextDisabled("(Scroll the mouse wheel over the Viewport to adjust)");

    ImGui::Spacing();
    ImGui::TextDisabled("Current: FOV %.1f  Near %.4f  Far %.0f", g_editorFov, g_editorNear, g_editorFar);

    if (ImGui::Button("Reset to defaults"))
    {
        g_editorFov  = 70.0f;
        g_editorNear = 0.1f;
        g_editorFar  = 1000.0f;
        camMoveSpeed = CAM_SPEED_DEFAULT;
    }

    ImGui::End();
}

// A saved layout from before the Profiler became a default panel may never have
// placed it. Dock it beside the Inspector, once per start, if it has no dock
// node. A saved layout that already docked it is left alone.
// ponytail: a Profiler the user dragged out into a floating window has no dock
// node either, so it is docked again on the next start. Add a "placed" marker
// to the ini if that ever annoys.
static void dockProfilerIfUnplaced(void)
{
    static b8 done = false;
    if (done) return;
    done = true;

    ImGuiWindowSettings *profiler = ImGui::FindWindowSettingsByID(ImHashStr("Profiler"));
    if (profiler && profiler->DockId != 0) return;

    ImGuiWindowSettings *inspector = ImGui::FindWindowSettingsByID(ImHashStr("Inspector"));
    if (!inspector || inspector->DockId == 0)
    {
        WARN("Layout: the Inspector has no dock node, so the Profiler is left floating");
        return;
    }
    ImGui::DockBuilderDockWindow("Profiler", inspector->DockId);
    INFO("Layout: docked the Profiler beside the Inspector");
}

// A saved layout from before the Game panel existed never placed it. Dock it as
// a tab beside the Viewport, once per start, if it has no dock node.
// ponytail: same limit as dockProfilerIfUnplaced: a Game panel dragged out into
// a floating window is docked again on the next start.
static void dockGameIfUnplaced(void)
{
    static b8 done = false;
    if (done) return;
    done = true;

    ImGuiWindowSettings *game = ImGui::FindWindowSettingsByID(ImHashStr("Game"));
    if (game && game->DockId != 0) return;

    ImGuiWindowSettings *viewport = ImGui::FindWindowSettingsByID(ImHashStr("Viewport"));
    if (!viewport || viewport->DockId == 0)
    {
        WARN("Layout: the Viewport has no dock node, so the Game panel is left floating");
        return;
    }
    ImGui::DockBuilderDockWindow("Game", viewport->DockId);
    INFO("Layout: docked the Game panel beside the Viewport");
}

// Set by View > Reset Layout. Acted on at the start of the next frame, because
// the dock layout must be rebuilt before the dockspace is drawn.
static b8 g_resetLayout = false;

// Docks every panel in its default place:
//
//   +----------------------------+--------------+-------------+
//   |                            | Entities     | Inspector   |
//   |                            | (Scene,      | Profiler    |
//   |                            |  Runtime)    |             |
//   |    Viewport (Game tab)     +--------------+-------------+
//   |                            | Archetypes   | Output      |
//   |                            | Scene Files  | Changes     |
//   |                            | Prefabs      |             |
//   +----------------------------+--------------+-------------+
//
// The viewport gets the most room. The middle column is "what exists",
// the right column is "the thing I selected" above the logs.
static void buildDefaultLayout(ImGuiID dockspaceID, ImVec2 size)
{
    const f32 RIGHT_WIDTH   = 0.19f;  // share of the whole window
    const f32 MIDDLE_WIDTH  = 0.26f;  // share of what is left after the right column
    const f32 TOP_HEIGHT    = 0.50f;  // top panel's share of each side column

    ImGui::DockBuilderRemoveNode(dockspaceID);
    ImGui::DockBuilderAddNode(dockspaceID, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceID, size);

    ImGuiID centre       = dockspaceID;
    ImGuiID right        = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, RIGHT_WIDTH, nullptr, &centre);
    ImGuiID middle       = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, MIDDLE_WIDTH, nullptr, &centre);
    ImGuiID rightBottom  = 0;
    ImGuiID rightTop     = ImGui::DockBuilderSplitNode(right, ImGuiDir_Up, TOP_HEIGHT, nullptr, &rightBottom);
    ImGuiID middleBottom = 0;
    ImGuiID middleTop    = ImGui::DockBuilderSplitNode(middle, ImGuiDir_Up, TOP_HEIGHT, nullptr, &middleBottom);

    // Viewport first, so it is the tab shown on start; Game is the tab beside it.
    ImGui::DockBuilderDockWindow("Viewport", centre);
    ImGui::DockBuilderDockWindow("Game", centre);

    ImGui::DockBuilderDockWindow("Entities", middleTop);

    ImGui::DockBuilderDockWindow("Scene Files", middleBottom);
    ImGui::DockBuilderDockWindow("Prefabs", middleBottom);
    ImGui::DockBuilderDockWindow("Resource Manager", middleBottom);
    ImGui::DockBuilderDockWindow("Archetypes", middleBottom);

    // The first window docked is the tab shown on start: the Inspector, with the
    // Profiler beside it. Debug is hidden by default but keeps its place here for
    // when View > Debug turns it on.
    ImGui::DockBuilderDockWindow("Inspector", rightTop);
    ImGui::DockBuilderDockWindow("Profiler", rightTop);
    ImGui::DockBuilderDockWindow("Debug", rightTop);
    ImGui::DockBuilderDockWindow("Camera Settings", rightTop);
    ImGui::DockBuilderDockWindow("Skybox Settings", rightTop);

    ImGui::DockBuilderDockWindow("Output", rightBottom);
    ImGui::DockBuilderDockWindow("Changes", rightBottom);

    ImGui::DockBuilderFinish(dockspaceID);
}

//=====================================================================================================================
// Editor self-test
//
// Runs only when the environment variable DRUID_EDITOR_SELFTEST holds a project
// folder. It skips the hub, builds a tiny scene (a floor and one Player box),
// saves a picture of the viewport in edit mode, presses Play, saves another
// picture, writes the Output log to a file, and exits.
//
// It exists so the editor's drawing and play mode can be checked without a
// person clicking through them. Pictures and log go to the folder named by
// DRUID_EDITOR_SELFTEST_OUT (default: the current folder).

// Writes tightly packed BGR pixels (bottom row first, as glReadPixels returns them) as a 24-bit .bmp.
static void selfTestWriteBmp(const c8 *outDir, const c8 *fileName, const u8 *pixels, u32 w, u32 h)
{
    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", outDir, fileName);
    FILE *f = fopen(path, "wb");
    if (!f)
    {
        ERROR("selftest: cannot write %s", path);
        return;
    }

    // 24-bit BMP: 54-byte header, rows padded to a multiple of 4 bytes.
    u32 rowBytes  = (w * 3 + 3) & ~3u;
    u32 fileBytes = 54 + rowBytes * h;
    u8 header[54] = {'B', 'M'};
    memcpy(header + 2,  &fileBytes, 4);
    u32 dataOffset = 54;  memcpy(header + 10, &dataOffset, 4);
    u32 infoSize   = 40;  memcpy(header + 14, &infoSize, 4);
    memcpy(header + 18, &w, 4);
    memcpy(header + 22, &h, 4);
    u16 planes = 1;       memcpy(header + 26, &planes, 2);
    u16 bits   = 24;      memcpy(header + 28, &bits, 2);
    fwrite(header, 1, sizeof(header), f);

    u8 padding[3] = {0, 0, 0};
    for (u32 y = 0; y < h; y++)
    {
        fwrite(pixels + (size_t)y * w * 3, 1, w * 3, f);
        fwrite(padding, 1, rowBytes - w * 3, f);
    }
    fclose(f);
    INFO("selftest: saved %ux%u picture to %s", w, h, path);
}

// Reads one framebuffer's colour as tightly packed BGR, bottom row first. The caller
// frees the result. NULL (with an ERROR naming 'what') when it cannot.
static u8 *selfTestReadFramebuffer(const Framebuffer *fb, const c8 *what)
{
    u32 w = fb->width;
    u32 h = fb->height;
    if (fb->fbo == 0 || w == 0 || h == 0)
    {
        ERROR("selftest: %s framebuffer is not ready", what);
        return NULL;
    }

    u8 *pixels = (u8 *)malloc((size_t)w * h * 3);
    if (!pixels)
    {
        ERROR("selftest: out of memory for the %s picture", what);
        return NULL;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_BGR, GL_UNSIGNED_BYTE, pixels);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    return pixels;
}

// Saves one framebuffer's colour as a .bmp file. 'what' names it in errors.
static void selfTestSaveFramebuffer(const Framebuffer *fb, const c8 *what, const c8 *outDir, const c8 *fileName)
{
    u8 *pixels = selfTestReadFramebuffer(fb, what);
    if (!pixels) return;
    selfTestWriteBmp(outDir, fileName, pixels, fb->width, fb->height);
    free(pixels);
}

// Saves the picture the Viewport panel shows.
static void selfTestSaveViewport(const c8 *outDir, const c8 *fileName)
{
    selfTestSaveFramebuffer(&finalDisplayFB, "viewport", outDir, fileName);
}

// Saves the picture the Game panel shows. It must have been drawn this frame,
// or the file would hold an old picture and prove nothing.
static void selfTestSaveGameView(const c8 *outDir, const c8 *fileName)
{
    if (g_gameDrawnFrame != ImGui::GetFrameCount())
    {
        ERROR("selftest: the Game panel was not drawn this frame, so %s was not saved", fileName);
        return;
    }
    selfTestSaveFramebuffer(&viewportFBs[GAME_DISPLAY_FBO_INDEX], "Game panel", outDir, fileName);
}

// Puts the editor camera at 'pos', turned by yaw and pitch in degrees, and keeps
// the yaw/pitch globals (which the mouse look builds on) in step.
static void selfTestAimEditorCamera(Vec3 pos, f32 yawDeg, f32 pitchDeg)
{
    yaw          = radians(yawDeg);
    currentPitch = radians(pitchDeg);
    Vec4 yawQuat   = quatFromAxisAngle(v3Up, yaw);
    Vec4 pitchQuat = quatFromAxisAngle(v3Right, currentPitch);
    sceneCam.pos         = pos;
    sceneCam.orientation = quatNormalize(quatMul(yawQuat, pitchQuat));
}

// A whole-window picture can only be taken after ImGui has drawn, which happens
// after the panels. So the tick only names the file it wants; render() in
// main.cpp then calls editorSelfTestCaptureWindow() once the frame is drawn.
static const c8 *g_selfTestWindowShotName = NULL;
static const c8 *g_selfTestOutDir         = ".";

void editorSelfTestCaptureWindow(void)
{
    if (!g_selfTestWindowShotName) return;
    const c8 *fileName = g_selfTestWindowShotName;
    g_selfTestWindowShotName = NULL;

    ImGuiIO &io = ImGui::GetIO();
    u32 w = (u32)(io.DisplaySize.x * io.DisplayFramebufferScale.x);
    u32 h = (u32)(io.DisplaySize.y * io.DisplayFramebufferScale.y);
    if (w == 0 || h == 0)
    {
        ERROR("selftest: window has no size");
        return;
    }

    u8 *pixels = (u8 *)malloc((size_t)w * h * 3);
    if (!pixels)
    {
        ERROR("selftest: out of memory for the window picture");
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_BGR, GL_UNSIGNED_BYTE, pixels);

    selfTestWriteBmp(g_selfTestOutDir, fileName, pixels, w, h);
    free(pixels);
}

static void selfTestSaveLog(const c8 *outDir)
{
    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/selftest_log.txt", outDir);
    FILE *f = fopen(path, "w");
    if (!f) return;
    consoleWriteAll(f);
    fclose(f);
}

// Scrolls the Inspector to a fraction of its length (0 top, 1 bottom), so a tall
// Inspector can be photographed in parts. Takes effect on the next frame.
static void selfTestScrollInspector(f32 fraction)
{
    ImGuiWindow *window = ImGui::FindWindowByName("Inspector");
    if (!window) return;
    ImGui::SetScrollY(window, window->ScrollMax.y * fraction);
}

// Undo / redo through the same calls the UI makes (Create menu, gizmo-style
// moves, the name box, Delete, Edit > Undo / Redo, a click in the Changes panel,
// Ctrl+Z / Ctrl+Y as ImGui key events). Runs after play, so the play pictures
// and the player's landing are unchanged. Every check logs INFO when it holds
// and ERROR when it does not.
static void selfTestUndoRedo(u32 frame, u32 framePlay, u32 frameStart)
{
    static u32 historyBeforePlay = 0;
    static u32 historyAtStart    = 0;
    static u32 countAtStart      = 0;
    static u32 boxA = NO_ENTITY;
    static u32 boxB = NO_ENTITY;
    static UndoSnapshot startState;
    static UndoSnapshot endState;

    const u32 MOVE_FRAMES    = 10;     // one gizmo drag, held this many frames
    const f32 MOVE_PER_FRAME = 0.3f;
    const u32 CHANGES_MADE   = 5;      // add, add, move, rename, delete

    if (frame == framePlay - 1) historyBeforePlay = changesHistory()->historyCount;
    if (frame < frameStart) return;
    u32 step = frame - frameStart;
    ImGuiIO &io = ImGui::GetIO();

    if (step == 0) doStopGame();
    if (step == 2)
    {
        u32 afterStop = changesHistory()->historyCount;
        if (afterStop == historyBeforePlay)
            INFO("selftest: undo history %u entries before play and after stop (play adds none)", afterStop);
        else
            ERROR("selftest: undo history %u entries before play but %u after stop", historyBeforePlay, afterStop);

        showChangesPanel = true;
        historyAtStart = afterStop;
        countAtStart   = entityCount;
        UndoScene live = changesLiveScene();
        undoSnapshotTake(&startState, &live);
    }
    if (step == 3) boxA = addSceneEntity("Box", "Box", SCENE_COLLIDER_BOX);
    if (step == 4) boxB = addSceneEntity("Box", "Box", SCENE_COLLIDER_BOX);
    if (step == 5) g_changesSelfTestBusy = true;   // like holding the gizmo
    if (step >= 5 && step < 5 + MOVE_FRAMES && boxA != NO_ENTITY) positions[boxA].x += MOVE_PER_FRAME;
    if (step == 5 + MOVE_FRAMES) g_changesSelfTestBusy = false;
    if ((step == 16 || step == 17) && boxA != NO_ENTITY)
    {
        // What the name box writes. The second time it is the same name: no entry.
        c8 *name = &names[boxA * MAX_NAME_SIZE];
        memset(name, 0, MAX_NAME_SIZE);
        snprintf(name, MAX_NAME_SIZE, "Crate");
    }
    if (step == 18 && boxB != NO_ENTITY) deleteSceneEntity(boxB);
    if (step == 19)
    {
        const UndoHistory *h = changesHistory();
        if (h->historyCount == historyAtStart + CHANGES_MADE)
            INFO("selftest: %u scene changes recorded as %u entries (a 10-frame drag is one entry, a same-name rename none)",
                 CHANGES_MADE, CHANGES_MADE);
        else
            ERROR("selftest: expected %u new undo entries, got %u", CHANGES_MADE, h->historyCount - historyAtStart);
        for (u32 i = historyAtStart; i < h->historyCount; i++)
            INFO("selftest: undo entry %u: %s", i, h->history[i].label);
        UndoScene live = changesLiveScene();
        undoSnapshotTake(&endState, &live);
    }
    if (step >= 20 && step < 20 + CHANGES_MADE) changesUndo();
    if (step == 25)
    {
        UndoScene live = changesLiveScene();
        if (undoSceneEquals(&startState, &live) && entityCount == countAtStart)
            INFO("selftest: after %u undos the scene equals the start state byte for byte", CHANGES_MADE);
        else
            ERROR("selftest: after %u undos the scene differs from the start state", CHANGES_MADE);
    }
    if (step >= 26 && step < 26 + CHANGES_MADE) changesRedo();
    if (step == 31)
    {
        UndoScene live = changesLiveScene();
        if (undoSceneEquals(&endState, &live))
            INFO("selftest: after %u redos the scene equals the end state byte for byte", CHANGES_MADE);
        else
            ERROR("selftest: after %u redos the scene differs from the end state", CHANGES_MADE);
    }
    if (step == 32)
    {
        changesJump(-3);   // the Changes panel row "Add Box ...": back past delete, rename and move
        if (entityCount == countAtStart + 2 && changesHistory()->redoCount == 3)
            INFO("selftest: jump to an entry: %u entities, 3 to redo", entityCount);
        else
            ERROR("selftest: jump to an entry left %u entities and %u to redo", entityCount, changesHistory()->redoCount);
        ImGui::SetWindowFocus("Changes");
    }
    if (step == 34) g_selfTestWindowShotName = "selftest_window_changes.bmp";
    if (step == 35) { io.AddKeyEvent(ImGuiMod_Ctrl, true);  io.AddKeyEvent(ImGuiKey_Z, true); }
    if (step == 36) { io.AddKeyEvent(ImGuiKey_Z, false);    io.AddKeyEvent(ImGuiMod_Ctrl, false); }
    if (step == 37)
    {
        if (changesHistory()->historyCount == historyAtStart + 1)
            INFO("selftest: Ctrl+Z undid one change");
        else
            ERROR("selftest: Ctrl+Z: history has %u new entries, expected 1", changesHistory()->historyCount - historyAtStart);
    }
    if (step == 38) { io.AddKeyEvent(ImGuiMod_Ctrl, true);  io.AddKeyEvent(ImGuiKey_Y, true); }
    if (step == 39) { io.AddKeyEvent(ImGuiKey_Y, false);    io.AddKeyEvent(ImGuiMod_Ctrl, false); }
    if (step == 40)
    {
        if (changesHistory()->historyCount == historyAtStart + 2)
            INFO("selftest: Ctrl+Y redid one change");
        else
            ERROR("selftest: Ctrl+Y: history has %u new entries, expected 2", changesHistory()->historyCount - historyAtStart);
        undoSnapshotFree(&startState);
        undoSnapshotFree(&endState);
    }
}

// Entity data values (the Inspector's "Data" section), through the calls its widgets make:
// entityDataSetValue (an edit-mode row), the live row pointer (a "Data (live)" row) and
// entityDataKeepLiveValue (its Keep button). Separate from the picture steps; every check logs
// INFO when it holds and ERROR when it does not.
struct SelfTestDataFrames
{
    u32 set;          // edit mode: set Health and Speed
    u32 picture;      // edit mode: Inspector scrolled to Data, whole-window picture
    u32 liveRead;     // play: the row must hold the set values
    u32 liveChange;   // play: Health changed live, Speed changed live and kept
    u32 liveCheck;    // play: the row must hold the live values
    u32 afterStop;    // edit mode again (Stop is selfTestUndoRedo's first step)
    u32 undoStart;    // edit mode: one value edit, undo, redo, save, picture
};

static const u32  SELFTEST_HEALTH      = 150;
static const f32  SELFTEST_SPEED       = 6.5f;
static const u32  SELFTEST_HEALTH_LIVE = 42;
static const f32  SELFTEST_SPEED_KEPT  = 9.25f;
static const u32  SELFTEST_HEALTH_UNDO = 300;
static const u32  SELFTEST_DATA_FRAMES = 12;   // frames the undo part needs

// Reads a saved value of the entity; false when it has none of that size.
static b8 selfTestSavedValue(u32 eid, const c8 *fieldName, void *out, u32 size)
{
    const u8 *block = entityDataBlock(eid);
    FieldValueList list;
    c8 why[128];
    if (!block || !fieldValuesParse(block, &list, why, sizeof(why))) return false;
    const FieldValueInfo *info = fieldValuesFind(&list, fieldName);
    if (!info || info->size != size) return false;
    memcpy(out, block + info->offset, size);
    return true;
}

// The live row's Health and Speed; false when the entity has no running row with them.
static b8 selfTestLiveValues(u32 archID, u32 eid, u32 **health, f32 **speed)
{
    u32 healthSize = 0;
    u32 speedSize  = 0;
    *health = (u32 *)liveFieldValue(archID, eid, "Health", &healthSize);
    *speed  = (f32 *)liveFieldValue(archID, eid, "Speed", &speedSize);
    return *health && *speed && healthSize == sizeof(u32) && speedSize == sizeof(f32);
}

static void selfTestEntityData(u32 frame, u32 eid, const SelfTestDataFrames *at, const c8 *outDir)
{
    static u8  blockBeforeEdit[SCENE_FIELD_VALUES_SIZE];
    static u8  blockAfterEdit[SCENE_FIELD_VALUES_SIZE];
    static u32 historyBeforeEdit = 0;

    if (eid == NO_ENTITY || eid >= entityCount || !archetypeIDs) return;
    u32 archID = archetypeIDs[eid];
    if (archID >= g_archRegistry.count)
    {
        if (frame == at->set) ERROR("selftest: data: the Player entity has no archetype");
        return;
    }

    if (frame == at->set)
    {
        const c8 *healthType = archetypeFieldType(archID, "Health");
        const c8 *speedType  = archetypeFieldType(archID, "Speed");
        INFO("selftest: data: Player fields Health is '%s', Speed is '%s' (from the header)", healthType, speedType);
        if (strcmp(healthType, "u32") != 0 || strcmp(speedType, "f32") != 0)
            ERROR("selftest: data: expected Health u32 and Speed f32");
        u32 health = SELFTEST_HEALTH;
        f32 speed  = SELFTEST_SPEED;
        b8 ok = entityDataSetValue(eid, "Health", healthType, &health, sizeof(health))
             && entityDataSetValue(eid, "Speed", speedType, &speed, sizeof(speed));
        if (ok) INFO("selftest: data: set Health %u and Speed %.2f on the Player in edit mode", health, speed);
        else    ERROR("selftest: data: setting Health and Speed failed");
        selfTestScrollInspector(1.0f);
    }
    if (frame == at->picture)
    {
        g_selfTestWindowShotName = "selftest_window_data_edit.bmp";
        selfTestScrollInspector(0.0f);   // the next pictures expect the top
    }

    if (frame == at->liveRead || frame == at->liveCheck)
    {
        u32 *health = nullptr;
        f32 *speed  = nullptr;
        if (!selfTestLiveValues(archID, eid, &health, &speed))
        {
            ERROR("selftest: data: the Player has no running row with Health and Speed");
            return;
        }
        b8 isRead = (frame == at->liveRead);
        u32 wantHealth = isRead ? SELFTEST_HEALTH : SELFTEST_HEALTH_LIVE;
        f32 wantSpeed  = isRead ? SELFTEST_SPEED  : SELFTEST_SPEED_KEPT;
        const c8 *what = isRead ? "at play start" : "after the live change";
        if (*health == wantHealth && *speed == wantSpeed)
            INFO("selftest: data: archetype row %s: Health %u, Speed %.2f (as expected)", what, *health, *speed);
        else
            ERROR("selftest: data: archetype row %s: Health %u, Speed %.2f, expected %u and %.2f",
                  what, *health, *speed, wantHealth, wantSpeed);
    }
    if (frame == at->liveChange)
    {
        u32 *health = nullptr;
        f32 *speed  = nullptr;
        if (!selfTestLiveValues(archID, eid, &health, &speed)) return;   // liveRead logged it
        *health = SELFTEST_HEALTH_LIVE;   // what a "Data (live)" widget writes
        *speed  = SELFTEST_SPEED_KEPT;
        entityDataKeepLiveValue(eid, "Speed", archetypeFieldType(archID, "Speed"), speed, sizeof(f32));
        INFO("selftest: data: live Health set to %u (not kept), Speed to %.2f (kept)",
             SELFTEST_HEALTH_LIVE, SELFTEST_SPEED_KEPT);
    }

    if (frame == at->afterStop)
    {
        u32 health = 0;
        f32 speed  = 0.0f;
        b8 have = selfTestSavedValue(eid, "Health", &health, sizeof(health))
               && selfTestSavedValue(eid, "Speed", &speed, sizeof(speed));
        if (have && health == SELFTEST_HEALTH && speed == SELFTEST_SPEED_KEPT)
            INFO("selftest: data: after Stop the saved Health is %u again (live change gone), Speed %.2f (kept)",
                 health, speed);
        else
            ERROR("selftest: data: after Stop saved Health %u, Speed %.2f; expected %u and %.2f",
                  health, speed, SELFTEST_HEALTH, SELFTEST_SPEED_KEPT);
    }

    if (frame < at->undoStart) return;
    u32 step = frame - at->undoStart;
    if (step == 0)
    {
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = eid;
        memcpy(blockBeforeEdit, entityDataBlock(eid), SCENE_FIELD_VALUES_SIZE);
        historyBeforeEdit = changesHistory()->historyCount;
        u32 health = SELFTEST_HEALTH_UNDO;
        entityDataSetValue(eid, "Health", archetypeFieldType(archID, "Health"), &health, sizeof(health));
        memcpy(blockAfterEdit, entityDataBlock(eid), SCENE_FIELD_VALUES_SIZE);
    }
    if (step == 2)
    {
        const UndoHistory *h = changesHistory();
        if (h->historyCount == historyBeforeEdit + 1)
            INFO("selftest: data: one value edit is one undo entry: %s", h->history[h->historyCount - 1].label);
        else
            ERROR("selftest: data: a value edit made %u undo entries, expected 1", h->historyCount - historyBeforeEdit);
        changesUndo();
    }
    if (step == 3)
    {
        if (memcmp(entityDataBlock(eid), blockBeforeEdit, SCENE_FIELD_VALUES_SIZE) == 0)
            INFO("selftest: data: undo put the entity's data back byte for byte");
        else
            ERROR("selftest: data: after undo the entity's data differs from before the edit");
        changesRedo();
    }
    if (step == 4)
    {
        u32 health = 0;
        selfTestSavedValue(eid, "Health", &health, sizeof(health));
        if (memcmp(entityDataBlock(eid), blockAfterEdit, SCENE_FIELD_VALUES_SIZE) == 0 && health == SELFTEST_HEALTH_UNDO)
            INFO("selftest: data: redo put Health %u back byte for byte", health);
        else
            ERROR("selftest: data: after redo Health is %u, expected %u", health, SELFTEST_HEALTH_UNDO);

        // A scene file with these values, for the standalone game check. In the output folder,
        // not the project: the self-test never saves into the project.
        c8 path[MAX_PATH_LENGTH];
        snprintf(path, sizeof(path), "%s/selftest_data.drsc", outDir);
        if (saveEditorSceneTo(path)) INFO("selftest: data: scene with values saved to %s", path);
        else                         ERROR("selftest: data: could not save %s", path);
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = eid;
        ImGui::SetWindowFocus("Inspector");
    }
    // Scrolled on several frames: the Inspector's scroll range is only right once it has been
    // drawn in front again.
    if (step >= 5 && step <= 7) selfTestScrollInspector(1.0f);
    if (step == 9)  g_selfTestWindowShotName = "selftest_window_data_after_stop.bmp";
    if (step == 10) selfTestScrollInspector(0.0f);
}

// GPU self-test, switched on by DRUID_EDITOR_SELFTEST_GPU=1: four lights in the scene, one
// viewport picture per debug view in edit mode and again in play mode, GPU pass times and
// GPU object labels in the log.
static b8 g_selfTestGpu = false;

static void selfTestScrollWindow(const c8 *windowName, f32 fraction)
{
    ImGuiWindow *window = ImGui::FindWindowByName(windowName);
    if (!window) return;
    ImGui::SetScrollY(window, window->ScrollMax.y * fraction);
}

// Lights with overlapping ranges, so the light count view has different counts to show.
static void selfTestAddGpuLights(void)
{
    struct TestLight { Vec3 pos; f32 range; f32 r, g, b; u32 type; };
    const TestLight lights[] = {
        {{-4.0f, 2.0f,  2.0f},  8.0f, 1.0f, 0.3f, 0.2f, LIGHT_TYPE_POINT},
        {{ 3.0f, 2.0f,  1.0f},  6.0f, 0.2f, 0.4f, 1.0f, LIGHT_TYPE_POINT},
        {{ 0.0f, 3.0f,  3.0f}, 12.0f, 1.0f, 1.0f, 0.9f, LIGHT_TYPE_POINT},
        {{ 0.0f, 5.0f,  0.0f}, 10.0f, 0.3f, 1.0f, 0.3f, LIGHT_TYPE_SPOT},
    };
    const u32 count = (u32)(sizeof(lights) / sizeof(lights[0]));
    for (u32 i = 0; i < count; i++)
    {
        addSceneLight();
        u32 id = entityCount - 1;
        positions[id] = lights[i].pos;
        if (lightRanges)      lightRanges[id]      = lights[i].range;
        if (lightColorRs)     lightColorRs[id]     = lights[i].r;
        if (lightColorGs)     lightColorGs[id]     = lights[i].g;
        if (lightColorBs)     lightColorBs[id]     = lights[i].b;
        if (lightIntensities) lightIntensities[id] = 3.0f;
        if (lightTypes)       lightTypes[id]       = lights[i].type;
    }
}

// A few coloured boxes standing behind each other, so the albedo and roughness/metallic views
// have different values to show and the overdraw view has pixels covered more than once.
// The materials are added in memory only: the self-test never saves.
static void selfTestAddGpuBoxes(void)
{
    struct TestBox { Vec3 pos; f32 size; Vec3 colour; f32 roughness; f32 metallic; };
    const TestBox boxes[] = {
        {{-4.0f, 1.5f, -2.0f}, 1.5f, {0.9f, 0.2f, 0.2f}, 0.2f, 0.0f},   // red, smooth, in front
        {{-4.0f, 1.0f, -5.0f}, 1.0f, {0.2f, 0.8f, 0.2f}, 0.8f, 0.0f},   // green, rough, behind it
        {{-4.0f, 1.0f, -8.0f}, 1.0f, {0.9f, 0.8f, 0.2f}, 0.5f, 0.5f},   // yellow, behind both
        {{ 4.0f, 1.0f, -3.0f}, 1.0f, {0.3f, 0.4f, 1.0f}, 0.3f, 1.0f},   // blue metal
    };
    const u32 count = (u32)(sizeof(boxes) / sizeof(boxes[0]));
    for (u32 i = 0; i < count; i++)
    {
        if (resources->materialUsed >= resources->materialCount) return;
        u32 materialIndex = resources->materialUsed++;
        Material material = {0};
        material.colour       = boxes[i].colour;
        material.roughness    = boxes[i].roughness;
        material.metallic     = boxes[i].metallic;
        material.transparency = 1.0f;
        resources->materialBuffer[materialIndex] = material;

        u32 id = addSceneEntity("Test box", "Box", SCENE_COLLIDER_NONE);
        if (id == NO_ENTITY) return;
        positions[id]         = boxes[i].pos;
        scales[id]            = {boxes[i].size, boxes[i].size, boxes[i].size};
        entityMaterialIDs[id] = materialIndex;
    }
}

static void selfTestLogGpuTimes(const c8 *tag)
{
    const ProfileFrame *prof = profileGetCurrentFrame();
    if (!prof) return;
    INFO("selftest: gpu [%s] cpu frame %.3f ms, gpu frame %.3f ms, passes %.3f ms: geometry %.3f lighting %.3f skybox %.3f post %.3f gizmos %.3f ui %.3f other %.3f",
         tag, prof->frameTime_us / 1000.0, prof->gpuFrameTime_us / 1000.0, prof->gpuPassSum_us / 1000.0,
         prof->gpuPassTime_us[GPU_PASS_GEOMETRY] / 1000.0, prof->gpuPassTime_us[GPU_PASS_LIGHTING] / 1000.0,
         prof->gpuPassTime_us[GPU_PASS_SKYBOX] / 1000.0, prof->gpuPassTime_us[GPU_PASS_POST] / 1000.0,
         prof->gpuPassTime_us[GPU_PASS_GIZMOS] / 1000.0, prof->gpuPassTime_us[GPU_PASS_UI] / 1000.0,
         prof->gpuPassTime_us[GPU_PASS_OTHER] / 1000.0);
    INFO("selftest: counters [%s] draws %u (instanced %u, indirect %u/%u cmds) tris %u shader binds %u texture binds %u",
         tag, prof->drawCalls, prof->instancedDraws, prof->indirectDraws, prof->indirectCommands,
         prof->triangles, prof->shaderBinds, prof->textureBinds);
}

// Reads GPU labels back from the driver: the proof they exist without a capture tool.
static void selfTestLogGpuLabels(void)
{
    if (!gpuDebugAvailable())
    {
        INFO("selftest: KHR_debug is not available, no labels to read back");
        return;
    }
    c8 label[128];
    struct { const c8 *what; GLenum identifier; u32 name; } probes[8];
    u32 probeCount = 0;
    GBuffer *gb = (renderer && renderer->activeGBuffer != (u32)-1)
                  ? (GBuffer *)bufferGet(&renderer->gBuffers, renderer->activeGBuffer) : NULL;
    if (gb)
    {
        probes[probeCount++] = {"G-buffer FBO",        GL_FRAMEBUFFER, gb->fbo};
        probes[probeCount++] = {"G-buffer normal tex", GL_TEXTURE,     gb->normalTex};
    }
    probes[probeCount++] = {"lighting program",  GL_PROGRAM,     deferredLightingShader};
    probes[probeCount++] = {"viewport FBO 0",    GL_FRAMEBUFFER, viewportFBs[0].fbo};
    probes[probeCount++] = {"final display FBO", GL_FRAMEBUFFER, finalDisplayFB.fbo};
    if (renderer) probes[probeCount++] = {"light SSBO", GL_BUFFER, renderer->lightSSBO};
    for (u32 i = 0; i < probeCount; i++)
    {
        if (gpuGetLabel(probes[i].identifier, probes[i].name, label, sizeof(label)))
            INFO("selftest: label of %s (GL name %u) = \"%s\"", probes[i].what, probes[i].name, label);
        else
            ERROR("selftest: %s (GL name %u) has no label", probes[i].what, probes[i].name);
    }
}

static void selfTestLogRenderTargets(void)
{
    const GpuRenderTarget *targets = NULL;
    u32 count = profileRenderTargetList(&targets);
    u64 total = 0;
    for (u32 i = 0; i < count; i++)
    {
        INFO("selftest: render target \"%s\" %ux%u %s %.2f MB", targets[i].name, targets[i].width,
             targets[i].height, targets[i].format, (f64)targets[i].bytes / (1024.0 * 1024.0));
        total += targets[i].bytes;
    }
    INFO("selftest: %u render targets, %.2f MB", count, (f64)total / (1024.0 * 1024.0));
}

// One picture per debug view, a few frames each (set it, let it settle, log, save it), then back to Lit.
static const u32 SELFTEST_VIEW_STEP_FRAMES = 8;
static const u32 SELFTEST_VIEW_LOG_STEP = 6;     // GPU times are logged well after the view was set and after the last picture read-back
static const u32 SELFTEST_VIEW_SHOT_STEP = 7;
static const u32 SELFTEST_VIEW_BLOCK_FRAMES = DEBUG_VIEW_COUNT * SELFTEST_VIEW_STEP_FRAMES + 2;

static void selfTestViewBlock(u32 frame, u32 blockStart, const c8 *modeTag, const c8 *outDir)
{
    static const c8 *const slugs[DEBUG_VIEW_COUNT] =
        { "lit", "albedo", "normals", "depth", "roughmetal", "lightcount", "overdraw" };

    if (!renderer || frame < blockStart) return;
    u32 offset = frame - blockStart;
    if (offset == DEBUG_VIEW_COUNT * SELFTEST_VIEW_STEP_FRAMES)
    {
        renderer->debugView = DEBUG_VIEW_LIT;
        return;
    }
    if (offset > DEBUG_VIEW_COUNT * SELFTEST_VIEW_STEP_FRAMES) return;

    u32 view = offset / SELFTEST_VIEW_STEP_FRAMES;
    u32 step = offset % SELFTEST_VIEW_STEP_FRAMES;
    if (step == 0)
    {
        renderer->debugView = view;
        ImGui::SetWindowFocus("Profiler");
    }
    if (step == 1 && view == DEBUG_VIEW_LIT)
        selfTestScrollWindow("Profiler", 0.2f);    // the top of the GPU section: frame time and the pass bars
    if (step == 1 && (view == DEBUG_VIEW_LIGHT_COUNT || view == DEBUG_VIEW_OVERDRAW))
        selfTestScrollWindow("Profiler", 0.3f);    // further down: the counters and the heat map key
    if (step == SELFTEST_VIEW_LOG_STEP)
        selfTestLogGpuTimes(slugs[view]);
    if (step == SELFTEST_VIEW_SHOT_STEP)
    {
        c8 file[96];
        snprintf(file, sizeof(file), "selftest_%s_view_%u_%s.bmp", modeTag, view, slugs[view]);
        selfTestSaveViewport(outDir, file);
        if (view == DEBUG_VIEW_LIT || view == DEBUG_VIEW_LIGHT_COUNT || view == DEBUG_VIEW_OVERDRAW)
        {
            snprintf(file, sizeof(file), "selftest_%s_window_%s.bmp", modeTag, slugs[view]);
            g_selfTestWindowShotName = strdup(file);   // leaks a few bytes in a test run; the name must outlive this call
        }
    }
}

// Window resize at the end of the self-test, switched on by DRUID_EDITOR_SELFTEST_RESIZE=WIDTHxHEIGHT:
// the window is made that size, then put back. Every panel framebuffer and the G-buffers are
// recreated both times (immutable texture storage cannot be resized in place); the render target
// list, the labels and a Viewport picture after each step show that the new objects are in use.
static b8  g_selfTestResize  = false;
static i32 g_selfTestResizeW = 0;
static i32 g_selfTestResizeH = 0;
static const u32 SELFTEST_RESIZE_SETTLE_FRAMES = 10;   // the docked panels follow the window a frame or two later
static const u32 SELFTEST_RESIZE_BLOCK_FRAMES  = 2 * SELFTEST_RESIZE_SETTLE_FRAMES + 4;

static void selfTestResizeBlock(u32 frame, u32 blockStart, const c8 *outDir)
{
    static i32 originalW = 0;
    static i32 originalH = 0;
    if (!g_selfTestResize || frame < blockStart) return;
    u32 step = frame - blockStart;

    SDL_Window *window = display ? display->sdlWindow : NULL;
    if (!window)
    {
        if (step == 0) ERROR("selftest: no window to resize");
        return;
    }

    const u32 STEP_SHRUNK   = SELFTEST_RESIZE_SETTLE_FRAMES;
    const u32 STEP_RESTORE  = STEP_SHRUNK + 2;
    const u32 STEP_RESTORED = STEP_RESTORE + SELFTEST_RESIZE_SETTLE_FRAMES;
    if (step == 0)
    {
        // The Game panel draws (and so resizes its targets) only when it is in front and the
        // scene has a camera. The self-test removed its camera earlier; put one back.
        u32 camEntity = addSceneEntity("Camera", NULL, SCENE_COLLIDER_NONE);
        if (camEntity != NO_ENTITY && sceneCameraFlags)
        {
            positions[camEntity] = {6.0f, 4.0f, 6.0f};
            rotations[camEntity] = quatNormalize(quatMul(quatFromAxisAngle(v3Up, radians(45.0f)),
                                                         quatFromAxisAngle(v3Right, radians(-25.0f))));
            setSceneCameraEntity(camEntity);
        }
        else
        {
            ERROR("selftest: resize: could not add a scene camera, the Game panel will not resize");
        }
        ImGui::SetWindowFocus("Game");

        SDL_GetWindowSize(window, &originalW, &originalH);
        INFO("selftest: resize: render targets before");
        selfTestLogRenderTargets();
        if (!SDL_SetWindowSize(window, g_selfTestResizeW, g_selfTestResizeH))
            ERROR("selftest: SDL_SetWindowSize(%d, %d) failed: %s", g_selfTestResizeW, g_selfTestResizeH, SDL_GetError());
        INFO("selftest: resize: window %dx%d -> %dx%d", originalW, originalH, g_selfTestResizeW, g_selfTestResizeH);
    }
    if (step == STEP_SHRUNK || step == STEP_RESTORED)
    {
        const c8 *tag = (step == STEP_SHRUNK) ? "resized" : "restored";
        INFO("selftest: resize: %s, Viewport %ux%u; render targets now", tag, viewportWidth, viewportHeight);
        selfTestLogRenderTargets();
        selfTestLogGpuLabels();
        selfTestLogGpuTimes(tag);
        c8 file[64];
        snprintf(file, sizeof(file), "selftest_%s_viewport.bmp", tag);
        selfTestSaveViewport(outDir, file);
        snprintf(file, sizeof(file), "selftest_%s_game.bmp", tag);
        selfTestSaveGameView(outDir, file);
        g_selfTestWindowShotName = (step == STEP_SHRUNK) ? "selftest_window_resized.bmp" : "selftest_window_restored.bmp";
    }
    if (step == STEP_RESTORE)
    {
        if (!SDL_SetWindowSize(window, originalW, originalH))
            ERROR("selftest: SDL_SetWindowSize(%d, %d) failed: %s", originalW, originalH, SDL_GetError());
        INFO("selftest: resize: window back to %dx%d", originalW, originalH);
    }
}

// Same-camera check. The Viewport and the Game panel draw the same scene through the
// same code (drawSceneView), so with the editor camera put exactly on the game's camera
// (position, orientation, field of view, near/far; the panels share one dock node, so
// the size and aspect match too) the two pictures must be the same, pixel for pixel.
// The Viewport's overlays are switched off for the comparison (g_selfTestHideOverlays).
// The scene uses the monkey model: an asymmetric shape, turned on all three axes and
// scaled differently per axis, once as a plain scene entity and once as a Player
// archetype entity (drawn by rendererDrawRenderables in play mode). A box looks the same
// under most wrong rotations, which is how a wrong rotation went unseen before.
// Runs once in edit mode and once in play mode, each followed by a picture pair from a
// different editor camera (overlays on), which is what a person sees.
static const c8 *const SAMECAM_MODEL          = "monkey3.obj";
static const u32 SAMECAM_SETTLE_FRAMES        = 4;    // camera copied this many frames before the pictures
static const u32 SAMECAM_PLAY_WAIT_FRAMES     = 60;   // play started, scripts have run, physics has settled
static const u32 SAMECAM_MAX_CHANNEL_DIFF     = 0;    // same inputs through the same draw code: exact
static const f32 SAMECAM_TRANSFORM_TOLERANCE  = 1e-5f;

static const u32 SAMECAM_STEP_EDIT_SHOT       = 1 + SAMECAM_SETTLE_FRAMES;
static const u32 SAMECAM_STEP_EDIT_WIDE       = SAMECAM_STEP_EDIT_SHOT + 1;
static const u32 SAMECAM_STEP_EDIT_WIDE_SHOT  = SAMECAM_STEP_EDIT_WIDE + 3;
static const u32 SAMECAM_STEP_EDIT_WIDE_HIDE  = SAMECAM_STEP_EDIT_WIDE_SHOT + 1;   // same camera, overlays off
static const u32 SAMECAM_STEP_EDIT_WIDE_KEEP  = SAMECAM_STEP_EDIT_WIDE_HIDE + 2;   // kept for edit-vs-play
static const u32 SAMECAM_STEP_PLAY            = SAMECAM_STEP_EDIT_WIDE_KEEP + 1;
static const u32 SAMECAM_STEP_PLAY_SHOT       = SAMECAM_STEP_PLAY + SAMECAM_PLAY_WAIT_FRAMES;
static const u32 SAMECAM_STEP_PLAY_WIDE       = SAMECAM_STEP_PLAY_SHOT + 1;
static const u32 SAMECAM_STEP_PLAY_WIDE_SHOT  = SAMECAM_STEP_PLAY_WIDE + 3;
static const u32 SAMECAM_STEP_PLAY_WIDE_HIDE  = SAMECAM_STEP_PLAY_WIDE_SHOT + 1;
static const u32 SAMECAM_STEP_PLAY_WIDE_CMP   = SAMECAM_STEP_PLAY_WIDE_HIDE + 2;
static const u32 SAMECAM_STEP_STOP            = SAMECAM_STEP_PLAY_WIDE_CMP + 1;
static const u32 SAMECAM_STEP_AFTER_STOP      = SAMECAM_STEP_STOP + 2;
static const u32 SAMECAM_BLOCK_FRAMES         = SAMECAM_STEP_AFTER_STOP + 2;

// What the check placed, so play mode and stop can be checked against it.
typedef struct
{
    u32  entity;     // scene index, NO_ENTITY when it could not be added
    Vec4 rotation;
    Vec3 scale;
} SameCamPlaced;

static SameCamPlaced g_sameCamPlain = {NO_ENTITY, {0, 0, 0, 1}, {1, 1, 1}};
static SameCamPlaced g_sameCamArch  = {NO_ENTITY, {0, 0, 0, 1}, {1, 1, 1}};

// Yaw about Y, then pitch about X, then roll about Z, in degrees.
static Vec4 selfTestYawPitchRoll(f32 yawDeg, f32 pitchDeg, f32 rollDeg)
{
    Vec4 yawQuat   = quatFromAxisAngle(v3Up, radians(yawDeg));
    Vec4 pitchQuat = quatFromAxisAngle(v3Right, radians(pitchDeg));
    Vec4 rollQuat  = quatFromAxisAngle({0.0f, 0.0f, 1.0f}, radians(rollDeg));
    return quatNormalize(quatMul(quatMul(yawQuat, pitchQuat), rollQuat));
}

static SameCamPlaced selfTestAddMonkey(const c8 *name, Vec3 pos, Vec4 rotation, Vec3 scale)
{
    SameCamPlaced placed = {NO_ENTITY, rotation, scale};
    u32 id = addSceneEntity(name, SAMECAM_MODEL, SCENE_COLLIDER_BOX);
    if (id == NO_ENTITY) return placed;
    if (modelIDs[id] == (u32)-1)
        ERROR("selftest: same-camera: no model '%s' in Editor/res, the check cannot see rotations", SAMECAM_MODEL);
    positions[id] = pos;
    rotations[id] = rotation;
    scales[id]    = scale;
    placed.entity = id;
    return placed;
}

// A fresh scene: floor, the two monkeys, a light and a scene camera. In memory only.
static void selfTestBuildSameCamScene(void)
{
    entityCount = 0;
    sceneArchetype.arena[0].count = 0;
    addSceneFloor();

    g_sameCamPlain = selfTestAddMonkey("Monkey", {-2.0f, 1.2f, 0.0f},
                                       selfTestYawPitchRoll(35.0f, 25.0f, -40.0f), {1.3f, 0.7f, 1.0f});
    g_sameCamArch  = selfTestAddMonkey("Player monkey", {2.0f, 1.2f, -1.0f},
                                       selfTestYawPitchRoll(-50.0f, -20.0f, 30.0f), {0.8f, 1.2f, 0.9f});
    if (g_sameCamArch.entity != NO_ENTITY)
    {
        // Static, so it stays where it was put and play mode can be checked against it.
        // The Player script's camera then sits still behind it.
        for (u32 a = 0; a < g_archRegistry.count; a++)
        {
            if (strcmp(g_archRegistry.entries[a].name, "Player") == 0)
                archetypeIDs[g_sameCamArch.entity] = a;
        }
        if (archetypeIDs[g_sameCamArch.entity] == (u32)-1)
            ERROR("selftest: same-camera: the project has no Player archetype, the archetype draw path is not checked");
        syncSceneArchetypeHashesFromIDs();
    }

    addSceneLight();
    u32 light = entityCount - 1;
    positions[light] = {1.0f, 4.0f, 3.0f};
    if (lightRanges)      lightRanges[light]      = 15.0f;
    if (lightIntensities) lightIntensities[light] = 3.0f;

    u32 cam = addSceneEntity("Camera", NULL, SCENE_COLLIDER_NONE);
    if (cam != NO_ENTITY && sceneCameraFlags)
    {
        positions[cam] = {0.5f, 3.0f, 8.0f};
        rotations[cam] = selfTestYawPitchRoll(8.0f, -15.0f, 0.0f);
        setSceneCameraEntity(cam);
    }
    else
    {
        ERROR("selftest: same-camera: could not add a scene camera");
    }

    currentInspectorState = EMPTY_VIEW;   // no transform handles on a selected entity
    manipulateTransform   = false;
    INFO("selftest: same-camera scene built, %u entities", entityCount);
}

// Puts the editor camera exactly on the camera the Game panel draws with.
// Returns false (with an ERROR) when there is none.
static b8 selfTestEditorCameraOnGameCamera(void)
{
    if (g_gameRunning)
    {
        Camera *gameCam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
        if (!gameCam)
        {
            ERROR("selftest: same-camera: the game has no active camera");
            return false;
        }
        sceneCam.pos         = gameCam->pos;
        sceneCam.orientation = gameCam->orientation;
        g_editorFov  = gameCam->fovDeg;
        g_editorNear = gameCam->nearClip;
        g_editorFar  = gameCam->farClip;
        return true;
    }
    // Edit mode: the Game panel uses the scene camera entity with the editor's lens.
    i32 camEntity = findSceneCameraEntity();
    if (camEntity < 0)
    {
        ERROR("selftest: same-camera: the scene has no camera entity");
        return false;
    }
    sceneCam.pos         = positions[camEntity];
    sceneCam.orientation = rotations[camEntity];
    return true;
}

// The camera the Game panel drew with this frame, for the log.
static const Camera *selfTestGameCameraNow(Camera *scratch)
{
    if (g_gameRunning)
        return renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
    i32 camEntity = findSceneCameraEntity();
    if (camEntity < 0) return NULL;
    *scratch = sceneCam;
    scratch->pos         = positions[camEntity];
    scratch->orientation = rotations[camEntity];
    return scratch;
}

// Pixels (BGR, 3 bytes each) whose largest channel difference is over
// SAMECAM_MAX_CHANNEL_DIFF. The largest difference seen goes to *maxDiff.
static u32 selfTestCountDifferingPixels(const u8 *a, const u8 *b, u32 pixelCount, u32 *maxDiff)
{
    u32 differing = 0;
    *maxDiff = 0;
    for (u32 p = 0; p < pixelCount; p++)
    {
        u32 pixelMax = 0;
        for (u32 c = 0; c < 3; c++)
        {
            i32 d = (i32)a[p * 3 + c] - (i32)b[p * 3 + c];
            u32 absDiff = (u32)(d < 0 ? -d : d);
            if (absDiff > pixelMax) pixelMax = absDiff;
        }
        if (pixelMax > SAMECAM_MAX_CHANNEL_DIFF) differing++;
        if (pixelMax > *maxDiff) *maxDiff = pixelMax;
    }
    return differing;
}

// Edit-vs-play: the Viewport from one fixed editor camera, overlays off, in edit mode
// and again in play mode. Nothing in the scene moves (the Player monkey is static), so
// the pictures must match. In play mode the Player monkey is drawn by the renderables
// path from the transform store, in edit mode from the scene arrays: this catches a
// rotation or scale that is lost or changed on the way into the store.
static u8 *g_sameCamEditReference = NULL;   // Viewport pixels in edit mode
static u32 g_sameCamEditRefW = 0;
static u32 g_sameCamEditRefH = 0;

static void selfTestKeepEditReference(void)
{
    free(g_sameCamEditReference);
    g_sameCamEditReference = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
    g_sameCamEditRefW = finalDisplayFB.width;
    g_sameCamEditRefH = finalDisplayFB.height;
}

static void selfTestCompareEditPlay(const c8 *outDir)
{
    selfTestSaveViewport(outDir, "selftest_samecam_editplay_play.bmp");
    if (!g_sameCamEditReference)
    {
        ERROR("selftest: same-camera [edit vs play]: FAIL, no edit-mode picture was kept");
        return;
    }
    selfTestWriteBmp(outDir, "selftest_samecam_editplay_edit.bmp", g_sameCamEditReference, g_sameCamEditRefW, g_sameCamEditRefH);
    if (finalDisplayFB.width != g_sameCamEditRefW || finalDisplayFB.height != g_sameCamEditRefH)
    {
        ERROR("selftest: same-camera [edit vs play]: FAIL, the Viewport changed size: %ux%u then %ux%u",
              g_sameCamEditRefW, g_sameCamEditRefH, finalDisplayFB.width, finalDisplayFB.height);
        return;
    }
    u8 *play = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
    if (!play)
    {
        ERROR("selftest: same-camera [edit vs play]: FAIL, the play picture could not be read");
        return;
    }
    u32 pixelCount = g_sameCamEditRefW * g_sameCamEditRefH;
    u32 maxDiff    = 0;
    u32 differing  = selfTestCountDifferingPixels(g_sameCamEditReference, play, pixelCount, &maxDiff);
    free(play);
    free(g_sameCamEditReference);
    g_sameCamEditReference = NULL;

    if (differing == 0)
        INFO("selftest: same-camera [edit vs play]: PASS, the Viewport is identical in edit and play mode "
             "(max channel difference %u)", maxDiff);
    else
        ERROR("selftest: same-camera [edit vs play]: FAIL, %u of %u pixels differ (max channel difference %u)",
              differing, pixelCount, maxDiff);
}

// Both pictures of this frame: saved, then compared. Logs PASS as INFO, FAIL as ERROR.
static void selfTestCompareViews(const c8 *tag, const c8 *outDir)
{
    Camera scratch;
    const Camera *gameCam = selfTestGameCameraNow(&scratch);
    if (!gameCam)
    {
        ERROR("selftest: same-camera [%s]: FAIL, no game camera to compare with", tag);
        return;
    }
    // The comparison only means something if the two cameras really are the same.
    b8 sameCamera = memcmp(&gameCam->pos, &sceneCam.pos, sizeof(Vec3)) == 0
                 && memcmp(&gameCam->orientation, &sceneCam.orientation, sizeof(Vec4)) == 0
                 && gameCam->fovDeg == sceneCam.fovDeg && gameCam->nearClip == sceneCam.nearClip
                 && gameCam->farClip == sceneCam.farClip && gameCam->aspect == sceneCam.aspect;
    if (!sameCamera)
    {
        ERROR("selftest: same-camera [%s]: FAIL, the cameras differ: editor pos (%.3f, %.3f, %.3f) fov %.2f aspect %.4f, "
              "game pos (%.3f, %.3f, %.3f) fov %.2f aspect %.4f", tag,
              sceneCam.pos.x, sceneCam.pos.y, sceneCam.pos.z, sceneCam.fovDeg, sceneCam.aspect,
              gameCam->pos.x, gameCam->pos.y, gameCam->pos.z, gameCam->fovDeg, gameCam->aspect);
        return;
    }

    c8 file[96];
    snprintf(file, sizeof(file), "selftest_samecam_%s_viewport.bmp", tag);
    selfTestSaveViewport(outDir, file);
    snprintf(file, sizeof(file), "selftest_samecam_%s_game.bmp", tag);
    selfTestSaveGameView(outDir, file);

    const Framebuffer *viewportFB = &finalDisplayFB;
    const Framebuffer *gameFB     = &viewportFBs[GAME_DISPLAY_FBO_INDEX];
    if (viewportFB->width != gameFB->width || viewportFB->height != gameFB->height)
    {
        ERROR("selftest: same-camera [%s]: FAIL, the panels differ in size: Viewport %ux%u, Game %ux%u",
              tag, viewportFB->width, viewportFB->height, gameFB->width, gameFB->height);
        return;
    }
    u8 *a = selfTestReadFramebuffer(viewportFB, "viewport");
    u8 *b = selfTestReadFramebuffer(gameFB, "Game panel");
    if (!a || !b)
    {
        ERROR("selftest: same-camera [%s]: FAIL, a picture could not be read", tag);
        free(a);
        free(b);
        return;
    }

    u32 pixelCount = viewportFB->width * viewportFB->height;
    u32 maxDiff    = 0;
    u32 differing  = selfTestCountDifferingPixels(a, b, pixelCount, &maxDiff);
    free(a);
    free(b);

    if (differing == 0)
        INFO("selftest: same-camera [%s]: PASS, Viewport and Game identical (%ux%u, max channel difference %u)",
             tag, viewportFB->width, viewportFB->height, maxDiff);
    else
        ERROR("selftest: same-camera [%s]: FAIL, %u of %u pixels differ (max channel difference %u)",
              tag, differing, pixelCount, maxDiff);
}

static b8 selfTestNear(f32 a, f32 b)
{
    return fabsf(a - b) <= SAMECAM_TRANSFORM_TOLERANCE;
}

// The scene arrays still hold what was placed. In play mode syncEcsToScene copies
// archetype rows back from the transform store every frame, so for the Player
// monkey this checks the store got the rotation and scale when play started.
static void selfTestCheckPlaced(const SameCamPlaced *placed, const c8 *what, const c8 *when)
{
    if (placed->entity == NO_ENTITY || placed->entity >= entityCount)
    {
        ERROR("selftest: same-camera: %s is missing %s", what, when);
        return;
    }
    Vec4 r = rotations[placed->entity];
    Vec3 s = scales[placed->entity];
    // q and -q are the same rotation.
    f32 dot = r.x * placed->rotation.x + r.y * placed->rotation.y + r.z * placed->rotation.z + r.w * placed->rotation.w;
    b8 rotationOk = selfTestNear(fabsf(dot), 1.0f);
    b8 scaleOk    = selfTestNear(s.x, placed->scale.x) && selfTestNear(s.y, placed->scale.y) && selfTestNear(s.z, placed->scale.z);
    if (rotationOk && scaleOk)
        INFO("selftest: same-camera: %s keeps its rotation and scale %s", what, when);
    else
        ERROR("selftest: same-camera: %s %s has rotation (%.4f, %.4f, %.4f, %.4f) scale (%.4f, %.4f, %.4f), "
              "placed with (%.4f, %.4f, %.4f, %.4f) scale (%.4f, %.4f, %.4f)", what, when,
              r.x, r.y, r.z, r.w, s.x, s.y, s.z,
              placed->rotation.x, placed->rotation.y, placed->rotation.z, placed->rotation.w,
              placed->scale.x, placed->scale.y, placed->scale.z);
}

static void selfTestSameCameraBlock(u32 frame, u32 blockStart, const c8 *outDir)
{
    if (frame < blockStart) return;
    u32 step = frame - blockStart;
    if (step >= SAMECAM_BLOCK_FRAMES) return;

    // Roughly where the user's screenshot was taken from: up, to the side, looking down.
    const Vec3 WIDE_POS       = {6.0f, 7.0f, 12.0f};
    const f32  WIDE_YAW_DEG   = 26.6f;
    const f32  WIDE_PITCH_DEG = -27.6f;

    // The lens is copied from the game camera in play mode; put the editor's back afterwards.
    static f32 savedFov  = 0.0f;
    static f32 savedNear = 0.0f;
    static f32 savedFar  = 0.0f;

    if (step == 0)
    {
        savedFov  = g_editorFov;
        savedNear = g_editorNear;
        savedFar  = g_editorFar;
        selfTestBuildSameCamScene();
        ImGui::SetWindowFocus("Game");   // drawn only while it is the front tab
        g_selfTestHideOverlays = true;
    }

    // Edit mode, same camera.
    if (step >= 1 && step <= SAMECAM_STEP_EDIT_SHOT && !g_gameRunning)
        selfTestEditorCameraOnGameCamera();
    if (step == SAMECAM_STEP_EDIT_SHOT)
        selfTestCompareViews("edit", outDir);

    // Edit mode, the editor camera somewhere else, overlays on.
    if (step == SAMECAM_STEP_EDIT_WIDE)
    {
        g_selfTestHideOverlays = false;
        selfTestAimEditorCamera(WIDE_POS, WIDE_YAW_DEG, WIDE_PITCH_DEG);
    }
    if (step == SAMECAM_STEP_EDIT_WIDE_SHOT)
    {
        selfTestSaveViewport(outDir, "selftest_samecam_edit_wide_viewport.bmp");
        selfTestSaveGameView(outDir, "selftest_samecam_edit_wide_game.bmp");
    }
    if (step == SAMECAM_STEP_EDIT_WIDE_HIDE) g_selfTestHideOverlays = true;
    if (step == SAMECAM_STEP_EDIT_WIDE_KEEP)
    {
        selfTestKeepEditReference();
        g_selfTestHideOverlays = false;
    }

    // Play mode, same camera.
    if (step == SAMECAM_STEP_PLAY) doBuildAndRun();
    if (step == SAMECAM_STEP_PLAY_SHOT - SAMECAM_SETTLE_FRAMES)
    {
        if (!g_gameRunning) ERROR("selftest: same-camera: the game is not running");
        ImGui::SetWindowFocus("Game");
        g_selfTestHideOverlays = true;
    }
    if (step >= SAMECAM_STEP_PLAY_SHOT - SAMECAM_SETTLE_FRAMES && step <= SAMECAM_STEP_PLAY_SHOT && g_gameRunning)
        selfTestEditorCameraOnGameCamera();
    if (step == SAMECAM_STEP_PLAY_SHOT)
    {
        selfTestCompareViews("play", outDir);
        selfTestCheckPlaced(&g_sameCamPlain, "the plain monkey", "in play mode");
        selfTestCheckPlaced(&g_sameCamArch,  "the Player monkey", "in play mode");
    }

    // Play mode, the editor camera somewhere else, overlays on.
    if (step == SAMECAM_STEP_PLAY_WIDE)
    {
        g_selfTestHideOverlays = false;
        selfTestAimEditorCamera(WIDE_POS, WIDE_YAW_DEG, WIDE_PITCH_DEG);
    }
    if (step == SAMECAM_STEP_PLAY_WIDE_SHOT)
    {
        selfTestSaveViewport(outDir, "selftest_samecam_play_wide_viewport.bmp");
        selfTestSaveGameView(outDir, "selftest_samecam_play_wide_game.bmp");
    }
    if (step == SAMECAM_STEP_PLAY_WIDE_HIDE) g_selfTestHideOverlays = true;
    if (step == SAMECAM_STEP_PLAY_WIDE_CMP)
    {
        selfTestCompareEditPlay(outDir);
        g_selfTestHideOverlays = false;
    }

    if (step == SAMECAM_STEP_STOP) doStopGame();
    if (step == SAMECAM_STEP_AFTER_STOP)
    {
        selfTestCheckPlaced(&g_sameCamPlain, "the plain monkey", "after stop");
        selfTestCheckPlaced(&g_sameCamArch,  "the Player monkey", "after stop");
        g_editorFov  = savedFov;
        g_editorNear = savedNear;
        g_editorFar  = savedFar;
    }
}

//=====================================================================================================================
// Self-test blocks for the camera marker, the Inspector layout, materials and unsaved changes.
// Each block builds its own scene, so it does not depend on what ran before. Every check
// logs INFO when it holds and ERROR when it does not.

static c8 g_selfTestShotBuffer[128];
static const c8 *g_selfTestSizeTag = "";   // "w1280_" when the window size was chosen: keeps the two runs' pictures apart
static const c8 *g_selfTestTempSceneName = "selftest_tmp.drsc";

// Names the whole-window picture for this frame (taken after ImGui has drawn).
static void selfTestWindowShot(const c8 *name)
{
    snprintf(g_selfTestShotBuffer, sizeof(g_selfTestShotBuffer), "selftest_%s%s.bmp", g_selfTestSizeTag, name);
    g_selfTestWindowShotName = g_selfTestShotBuffer;
}

// The scene's file is a temporary one inside the private project, so the project's own
// scene is never overwritten by the save checks.
static void selfTestUseTempScenePath(void)
{
    snprintf(scenePathBuffer, sizeof(scenePathBuffer), "%s/scenes/%s", hubProjectDir, g_selfTestTempSceneName);
}

static void selfTestRemoveTempScene(void)
{
    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/scenes/%s", hubProjectDir, g_selfTestTempSceneName);
    remove(path);
}

static void selfTestCheck(b8 ok, const c8 *text)
{
    if (ok) INFO("selftest: PASS: %s", text);
    else    ERROR("selftest: FAIL: %s", text);
}

// Puts the editor camera at eye, looking at target. The yaw sign is chosen by trying both,
// so it does not depend on remembering the quaternion convention.
static void selfTestAimAt(Vec3 eye, Vec3 target)
{
    Vec3 dir = v3Norm(v3Sub(target, eye));
    f32 pitchDeg = degrees(asinf(dir.y));
    f32 yawDeg   = degrees(atan2f(dir.x, -dir.z));

    selfTestAimEditorCamera(eye, yawDeg, pitchDeg);
    f32 dotA = v3Dot(quatTransform(sceneCam.orientation, v3Forward), dir);
    selfTestAimEditorCamera(eye, -yawDeg, pitchDeg);
    f32 dotB = v3Dot(quatTransform(sceneCam.orientation, v3Forward), dir);
    if (dotA > dotB) selfTestAimEditorCamera(eye, yawDeg, pitchDeg);
}

// Where a world point lands in a picture of w x h (row 0 = bottom, as glReadPixels gives it).
// False when the point is behind the camera. The editor camera's projection is filled in by
// the Viewport every frame.
static b8 selfTestProject(const Camera *cam, Vec3 point, u32 w, u32 h, i32 *outX, i32 *outY)
{
    Mat4 view = getView(cam, false);
    if (mat4TransformPoint(view, point).z >= 0.0f) return false;
    Vec3 ndc = mat4TransformPoint(mat4Mul(cam->projection, view), point);
    *outX = (i32)((ndc.x * 0.5f + 0.5f) * (f32)w);
    *outY = (i32)((ndc.y * 0.5f + 0.5f) * (f32)h);
    return true;
}

// Marker-yellow pixels (BGR pixels) in a square of +-radius around (cx, cy).
static u32 selfTestCountYellow(const u8 *pixels, u32 w, u32 h, i32 cx, i32 cy, i32 radius)
{
    u32 count = 0;
    for (i32 y = cy - radius; y <= cy + radius; y++)
    {
        if (y < 0 || y >= (i32)h) continue;
        for (i32 x = cx - radius; x <= cx + radius; x++)
        {
            if (x < 0 || x >= (i32)w) continue;
            const u8 *p = pixels + ((size_t)y * w + (u32)x) * 3;
            i32 blue = p[0], green = p[1], red = p[2];
            if (red >= 170 && green >= 130 && blue <= 110 && red - blue >= 100) count++;
        }
    }
    return count;
}

// Mean colour (r, g, b) of a square of +-radius around (cx, cy).
static Vec3 selfTestMeanColour(const u8 *pixels, u32 w, u32 h, i32 cx, i32 cy, i32 radius)
{
    f64 sum[3] = {0.0, 0.0, 0.0};
    u32 count = 0;
    for (i32 y = cy - radius; y <= cy + radius; y++)
    {
        if (y < 0 || y >= (i32)h) continue;
        for (i32 x = cx - radius; x <= cx + radius; x++)
        {
            if (x < 0 || x >= (i32)w) continue;
            const u8 *p = pixels + ((size_t)y * w + (u32)x) * 3;
            sum[0] += p[2]; sum[1] += p[1]; sum[2] += p[0];
            count++;
        }
    }
    if (count == 0) return {0.0f, 0.0f, 0.0f};
    return {(f32)(sum[0] / count), (f32)(sum[1] / count), (f32)(sum[2] / count)};
}

// Pixels that differ at all inside a square of +-radius around (cx, cy), between two pictures.
static u32 selfTestRegionDiff(const u8 *a, const u8 *b, u32 w, u32 h, i32 cx, i32 cy, i32 radius)
{
    u32 differing = 0;
    for (i32 y = cy - radius; y <= cy + radius; y++)
    {
        if (y < 0 || y >= (i32)h) continue;
        for (i32 x = cx - radius; x <= cx + radius; x++)
        {
            if (x < 0 || x >= (i32)w) continue;
            size_t at = ((size_t)y * w + (u32)x) * 3;
            if (memcmp(a + at, b + at, 3) != 0) differing++;
        }
    }
    return differing;
}

static u32 selfTestPlayerArchetype(void)
{
    for (u32 a = 0; a < g_archRegistry.count; a++)
    {
        if (strcmp(g_archRegistry.entries[a].name, "Player") == 0) return a;
    }
    ERROR("selftest: the project has no Player archetype");
    return (u32)-1;
}

// The running body of a scene entity of an archetype with a Body field, or BODY_INVALID.
static BodyID selfTestEntityBody(u32 eid)
{
    u32 archID = archetypeIDs[eid];
    u32 slot   = ecsSlotIDs ? ecsSlotIDs[eid] : (u32)-1;
    if (archID >= MAX_ARCHETYPE_SYSTEMS || !g_ecsSystemLoaded[archID] || !g_ecsArchetypes[archID].arena)
        return BODY_INVALID;
    Archetype *arch = &g_ecsArchetypes[archID];
    if (arch->bodyField < 0 || slot >= arch->arena[0].count) return BODY_INVALID;
    return ((BodyID *)getArchetypeFields(arch, 0)[arch->bodyField])[slot];
}

// The material the Inspector shows for an entity: its own, or the model's first.
static u32 selfTestEffectiveMaterial(u32 eid)
{
    if (entityMaterialIDs && entityMaterialIDs[eid] != (u32)-1) return entityMaterialIDs[eid];
    u32 modelID = modelIDs[eid];
    if (modelID >= resources->modelUsed) return (u32)-1;
    const Model *model = &resources->modelBuffer[modelID];
    return model->meshCount > 0 ? model->materialIndices[0] : (u32)-1;
}

//---------------------------------------------------------------------------------------------------------------------
// Block 1: the Viewport's camera marker follows the game's camera during play.
// Edit mode: the marker sits on the scene camera entity. Play mode: it sits on the game's live
// camera, whose position and view direction the Player script changes as the player walks.

static const u32 MARKER_STEP_BUILD      = 0;
static const u32 MARKER_STEP_EDIT_SHOT  = 6;
static const u32 MARKER_STEP_PLAY       = 8;
static const u32 MARKER_STEP_A_SHOT     = 80;    // play settled, camera still
static const u32 MARKER_STEP_GAME_HIDE  = 82;    // overlays off: the Game panel must not change
static const u32 MARKER_STEP_GAME_CMP   = 85;
static const u32 MARKER_STEP_WALK_FIRST = 86;    // the player walks +x, and the script drags the camera along
static const u32 MARKER_STEP_WALK_LAST  = 135;
static const u32 MARKER_STEP_B_SHOT     = 138;
static const u32 MARKER_STEP_STOP       = 142;
static const u32 MARKER_STEP_STOPPED    = 146;
static const u32 MARKER_BLOCK_FRAMES    = MARKER_STEP_STOPPED + 2;

static void selfTestMarkerLogFrame(u32 step, const c8 *tag)
{
    Camera *cam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
    INFO("selftest: marker [%s] step %u: drawn=%d marker pos (%.3f, %.3f, %.3f) dir (%.3f, %.3f, %.3f); "
         "Game panel camera pos (%.3f, %.3f, %.3f); game camera now (%.3f, %.3f, %.3f)",
         tag, step, (int)g_markerDrawn, g_markerPos.x, g_markerPos.y, g_markerPos.z,
         g_markerForward.x, g_markerForward.y, g_markerForward.z,
         g_gamePanelCamPos.x, g_gamePanelCamPos.y, g_gamePanelCamPos.z,
         cam ? cam->pos.x : 0.0f, cam ? cam->pos.y : 0.0f, cam ? cam->pos.z : 0.0f);
}

static void selfTestCameraMarkerBlock(u32 frame, u32 blockStart, const c8 *outDir)
{
    if (frame < blockStart) return;
    u32 step = frame - blockStart;
    if (step >= MARKER_BLOCK_FRAMES) return;

    const Vec3 CAMERA_ENTITY_POS = {-6.0f, 3.0f, -6.0f};   // far from where the game camera will be
    const Vec3 EDITOR_EYE        = {18.0f, 10.0f, 8.0f};
    const Vec3 EDITOR_TARGET     = {-2.0f, 2.0f, 2.0f};
    const i32  SEARCH_RADIUS     = 40;                     // pixels around a projected point
    const f32  WALK_SPEED        = 12.0f;

    static u32 playerEntity = NO_ENTITY;
    static u32 cameraEntity = NO_ENTITY;
    static u8 *gameWithMarkerOverlay = NULL;
    static Vec3 markerA = {0, 0, 0};
    static u32 comparedFrames = 0;
    static u32 mismatchFrames = 0;

    if (step == MARKER_STEP_BUILD)
    {
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;
        addSceneFloor();
        playerEntity = addSceneEntity("Player", "Box", SCENE_COLLIDER_BOX);
        if (playerEntity != NO_ENTITY)
        {
            positions[playerEntity] = {0.0f, 1.0f, 0.0f};
            if (physicsBodyTypes) physicsBodyTypes[playerEntity] = PHYS_BODY_DYNAMIC;
            archetypeIDs[playerEntity] = selfTestPlayerArchetype();
            syncSceneArchetypeHashesFromIDs();
        }
        cameraEntity = addSceneEntity("Camera", NULL, SCENE_COLLIDER_NONE);
        if (cameraEntity != NO_ENTITY && sceneCameraFlags)
        {
            positions[cameraEntity] = CAMERA_ENTITY_POS;
            rotations[cameraEntity] = selfTestYawPitchRoll(135.0f, -20.0f, 0.0f);
            setSceneCameraEntity(cameraEntity);
        }
        currentInspectorState = EMPTY_VIEW;
        manipulateTransform   = false;
        ImGui::SetWindowFocus("Viewport");
        g_selfTestHideOverlays = false;
        selfTestAimAt(EDITOR_EYE, EDITOR_TARGET);
        INFO("selftest: marker: scene built (scene camera entity %u at (%.1f, %.1f, %.1f))", cameraEntity,
             CAMERA_ENTITY_POS.x, CAMERA_ENTITY_POS.y, CAMERA_ENTITY_POS.z);
    }

    // Edit mode: the marker is on the camera entity.
    if (step == MARKER_STEP_EDIT_SHOT)
    {
        selfTestSaveViewport(outDir, "selftest_marker_edit.bmp");
        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        i32 x = 0, y = 0;
        if (pixels && selfTestProject(&sceneCam, CAMERA_ENTITY_POS, finalDisplayFB.width, finalDisplayFB.height, &x, &y))
        {
            u32 yellow = selfTestCountYellow(pixels, finalDisplayFB.width, finalDisplayFB.height, x, y, SEARCH_RADIUS);
            selfTestCheck(yellow > 0, "edit mode: the camera marker is drawn at the scene camera entity");
            INFO("selftest: marker: edit mode, %u yellow pixels around the entity at pixel (%d, %d)", yellow, x, y);
        }
        else
            ERROR("selftest: marker: could not check the edit-mode picture");
        free(pixels);
    }
    if (step == MARKER_STEP_PLAY) doBuildAndRun();

    // Play mode: every frame, the marker must be at the camera the Game panel drew with.
    // (Not while the self-test has the overlays switched off: no marker is drawn then.)
    if (step >= MARKER_STEP_A_SHOT - 10 && step < MARKER_STEP_STOP && g_gameRunning && !g_selfTestHideOverlays)
    {
        comparedFrames++;
        b8 drawnNow = g_markerDrawn && g_gamePanelCamDrawn == ImGui::GetFrameCount();
        b8 samePos  = drawnNow && memcmp(&g_markerPos, &g_gamePanelCamPos, sizeof(Vec3)) == 0;
        if (!samePos)
        {
            mismatchFrames++;
            if (mismatchFrames <= 3) selfTestMarkerLogFrame(step, "MISMATCH");
        }
    }

    // Play mode, camera still: pictures, and the old marker must be gone.
    if (step == MARKER_STEP_A_SHOT)
    {
        selfTestMarkerLogFrame(step, "A");
        markerA = g_markerPos;
        selfTestSaveViewport(outDir, "selftest_marker_play_a.bmp");
        selfTestSaveGameView(outDir, "selftest_marker_game_a.bmp");
        gameWithMarkerOverlay = selfTestReadFramebuffer(&viewportFBs[GAME_DISPLAY_FBO_INDEX], "Game panel");

        Camera *gameCam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        u32 w = finalDisplayFB.width, h = finalDisplayFB.height;
        i32 x = 0, y = 0, ex = 0, ey = 0;
        if (pixels && gameCam
            && selfTestProject(&sceneCam, g_markerPos, w, h, &x, &y)
            && selfTestProject(&sceneCam, CAMERA_ENTITY_POS, w, h, &ex, &ey))
        {
            u32 atGameCamera = selfTestCountYellow(pixels, w, h, x, y, SEARCH_RADIUS);
            u32 atOldEntity  = selfTestCountYellow(pixels, w, h, ex, ey, SEARCH_RADIUS);
            INFO("selftest: marker: play mode, yellow pixels %u at the game camera (pixel %d, %d), %u at the scene camera entity (pixel %d, %d)",
                 atGameCamera, x, y, atOldEntity, ex, ey);
            selfTestCheck(atGameCamera > 0, "play mode: the marker is drawn at the game's camera");
            selfTestCheck(atOldEntity == 0, "play mode: no stale marker at the scene camera entity's place");
        }
        else
            ERROR("selftest: marker: could not check the play-mode picture");
        free(pixels);

        Vec3 gameForward = gameCam ? quatTransform(gameCam->orientation, v3Forward) : v3Zero;
        selfTestCheck(gameCam && v3Dot(gameForward, g_markerForward) > 0.9999f,
                      "play mode: the marker points the way the game camera looks");
    }
    // Overlays off, same camera: the Game panel picture must be identical (it never has a marker).
    if (step == MARKER_STEP_GAME_HIDE) g_selfTestHideOverlays = true;
    if (step == MARKER_STEP_GAME_CMP)
    {
        u8 *gameWithout = selfTestReadFramebuffer(&viewportFBs[GAME_DISPLAY_FBO_INDEX], "Game panel");
        if (gameWithout && gameWithMarkerOverlay)
        {
            u32 maxDiff = 0;
            u32 pixelCount = viewportFBs[GAME_DISPLAY_FBO_INDEX].width * viewportFBs[GAME_DISPLAY_FBO_INDEX].height;
            u32 differing = selfTestCountDifferingPixels(gameWithMarkerOverlay, gameWithout, pixelCount, &maxDiff);
            // The sky's water sparkles change from frame to frame, so a couple of pixels can differ,
            // some strongly. A marker would change hundreds of pixels, so allow 0.01 percent.
            u32 allowed = pixelCount / 10000;
            INFO("selftest: marker: Game panel with overlays on vs off: %u of %u pixels differ (allowed %u), largest channel difference %u",
                 differing, pixelCount, allowed, maxDiff);
            selfTestCheck(differing <= allowed, "the Game panel shows no camera marker");
        }
        else
            ERROR("selftest: marker: could not compare the Game panel pictures");
        free(gameWithout);
        free(gameWithMarkerOverlay);
        gameWithMarkerOverlay = NULL;
        g_selfTestHideOverlays = false;
    }

    // The player walks; the script moves the game camera with it. The tick runs after the
    // script, so a velocity set here is what the next physics step uses.
    if (step >= MARKER_STEP_WALK_FIRST && step <= MARKER_STEP_WALK_LAST && g_gameRunning && playerEntity != NO_ENTITY)
    {
        BodyID body = selfTestEntityBody(playerEntity);
        if (bodyIsValid(body))
        {
            Vec3 velocity = bodyGetVelocity(body);
            velocity.x = WALK_SPEED;
            bodySetVelocity(body, velocity);
        }
        else if (step == MARKER_STEP_WALK_FIRST)
            ERROR("selftest: marker: the Player has no running body to walk");
    }
    if (step == MARKER_STEP_B_SHOT)
    {
        selfTestMarkerLogFrame(step, "B");
        selfTestSaveViewport(outDir, "selftest_marker_play_b.bmp");
        f32 moved = v3Mag(v3Sub(g_markerPos, markerA));
        INFO("selftest: marker: the marker moved %.3f units between picture A and picture B", moved);
        selfTestCheck(moved > 1.0f, "play mode: the marker moves when the game moves its camera");

        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        i32 x = 0, y = 0;
        if (pixels && selfTestProject(&sceneCam, g_markerPos, finalDisplayFB.width, finalDisplayFB.height, &x, &y))
            selfTestCheck(selfTestCountYellow(pixels, finalDisplayFB.width, finalDisplayFB.height, x, y, SEARCH_RADIUS) > 0,
                          "play mode: the marker is drawn at the camera's new place");
        free(pixels);

        INFO("selftest: marker: %u play frames compared, %u had the marker somewhere other than the Game panel's camera",
             comparedFrames, mismatchFrames);
        selfTestCheck(comparedFrames > 0 && mismatchFrames == 0,
                      "every play frame: the marker is at the camera the Game panel drew with");
    }
    if (step == MARKER_STEP_STOP) doStopGame();
    if (step == MARKER_STEP_STOPPED)
    {
        selfTestSaveViewport(outDir, "selftest_marker_stopped.bmp");
        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        i32 x = 0, y = 0;
        if (pixels && selfTestProject(&sceneCam, CAMERA_ENTITY_POS, finalDisplayFB.width, finalDisplayFB.height, &x, &y))
            selfTestCheck(selfTestCountYellow(pixels, finalDisplayFB.width, finalDisplayFB.height, x, y, SEARCH_RADIUS) > 0,
                          "after Stop: the marker is back on the scene camera entity");
        free(pixels);
    }
}

//---------------------------------------------------------------------------------------------------------------------
// Block 2: the Inspector's order and look. Whole-window pictures of the Inspector scrolled to the
// top, the middle and the end, for an entity with an archetype, a collider and a light (edit
// mode, then play mode) and for an entity without an archetype.

static const u32 INSPECT_STEP_EDIT_TOP   = 4;
static const u32 INSPECT_STEP_EDIT_MID   = 7;
static const u32 INSPECT_STEP_EDIT_END   = 10;
static const u32 INSPECT_STEP_ADV_OPEN   = 11;
static const u32 INSPECT_STEP_ADV_SHOT   = 14;
static const u32 INSPECT_STEP_PLAIN      = 16;
static const u32 INSPECT_STEP_PLAIN_TOP  = 19;
static const u32 INSPECT_STEP_PLAIN_END  = 22;
static const u32 INSPECT_STEP_PLAY       = 24;
static const u32 INSPECT_STEP_PLAY_TOP   = 90;
static const u32 INSPECT_STEP_PLAY_MID   = 93;
static const u32 INSPECT_STEP_PLAY_END   = 96;
static const u32 INSPECT_STEP_STOP       = 98;
static const u32 INSPECT_BLOCK_FRAMES    = INSPECT_STEP_STOP + 3;

static void selfTestInspectorBlock(u32 frame, u32 blockStart)
{
    if (frame < blockStart) return;
    u32 step = frame - blockStart;
    if (step >= INSPECT_BLOCK_FRAMES) return;

    static u32 hero = NO_ENTITY;    // archetype, collider, light
    static u32 crate = NO_ENTITY;   // none of those

    if (step == 0)
    {
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;
        addSceneFloor();
        hero = addSceneEntity("Hero", "Box", SCENE_COLLIDER_BOX);
        if (hero != NO_ENTITY)
        {
            positions[hero] = {0.0f, 1.0f, 0.0f};
            archetypeIDs[hero] = selfTestPlayerArchetype();
            syncSceneArchetypeHashesFromIDs();
            setLightDefaults(hero);
        }
        crate = addSceneEntity("Crate", "Box", SCENE_COLLIDER_NONE);
        if (crate != NO_ENTITY) positions[crate] = {3.0f, 1.0f, 0.0f};
        g_selfTestAdvancedForce = 0;
        ImGui::SetWindowFocus("Viewport");
        ImGui::SetWindowFocus("Inspector");
    }
    if (step == 2)
    {
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = hero;
        selfTestScrollInspector(0.0f);
    }
    if (step == INSPECT_STEP_EDIT_TOP) selfTestWindowShot("inspector_edit_top");
    if (step == INSPECT_STEP_EDIT_TOP + 1) selfTestScrollInspector(0.5f);
    if (step == INSPECT_STEP_EDIT_MID) selfTestWindowShot("inspector_edit_mid");
    if (step == INSPECT_STEP_EDIT_MID + 1) selfTestScrollInspector(1.0f);
    if (step == INSPECT_STEP_EDIT_END) selfTestWindowShot("inspector_edit_end");
    if (step == INSPECT_STEP_ADV_OPEN) g_selfTestAdvancedForce = 1;
    if (step == INSPECT_STEP_ADV_OPEN + 1) selfTestScrollInspector(1.0f);
    if (step == INSPECT_STEP_ADV_SHOT) selfTestWindowShot("inspector_edit_advanced_open");
    if (step == INSPECT_STEP_ADV_SHOT + 1) g_selfTestAdvancedForce = 0;

    if (step == INSPECT_STEP_PLAIN)
    {
        inspectorEntityID = crate;
        selfTestScrollInspector(0.0f);
    }
    if (step == INSPECT_STEP_PLAIN_TOP) selfTestWindowShot("inspector_noarchetype_top");
    if (step == INSPECT_STEP_PLAIN_TOP + 1) selfTestScrollInspector(1.0f);
    if (step == INSPECT_STEP_PLAIN_END) selfTestWindowShot("inspector_noarchetype_end");

    if (step == INSPECT_STEP_PLAY)
    {
        inspectorEntityID = hero;
        selfTestScrollInspector(0.0f);
        doBuildAndRun();
        ImGui::SetWindowFocus("Inspector");
    }
    if (step == INSPECT_STEP_PLAY_TOP) selfTestWindowShot("inspector_play_top");
    if (step == INSPECT_STEP_PLAY_TOP + 1) selfTestScrollInspector(0.5f);
    if (step == INSPECT_STEP_PLAY_MID) selfTestWindowShot("inspector_play_mid");
    if (step == INSPECT_STEP_PLAY_MID + 1) selfTestScrollInspector(1.0f);
    if (step == INSPECT_STEP_PLAY_END) selfTestWindowShot("inspector_play_end");
    if (step == INSPECT_STEP_STOP) doStopGame();
}

//---------------------------------------------------------------------------------------------------------------------
// Block 3: materials. Two boxes share the model's material. Editing the controls changes both.
// "Make unique" gives one a copy; editing the copy changes only that box. Undo puts the box
// back on the shared material. A save and a reload keep both boxes on the right materials.

static const u32 MAT_STEP_SHARED_SHOT = 4;    // Inspector with the Make unique button, and the first picture
static const u32 MAT_STEP_UNIQUE      = 6;
static const u32 MAT_STEP_EDIT_COPY   = 8;
static const u32 MAT_STEP_COPY_SHOT   = 11;
static const u32 MAT_STEP_UNDO        = 13;
static const u32 MAT_STEP_UNDO_SHOT   = 16;
static const u32 MAT_STEP_REDO        = 17;
static const u32 MAT_STEP_REDO_SHOT   = 20;
static const u32 MAT_STEP_RM_SHOT     = 24;   // Resource Manager showing the copy
static const u32 MAT_STEP_SAVE        = 28;
static const u32 MAT_STEP_EDIT_SHARED = 30;   // a material-only edit: the scene counts as unsaved
static const u32 MAT_STEP_CHECK_DIRTY = 32;
static const u32 MAT_STEP_SAVE2       = 33;
static const u32 MAT_STEP_RELOAD      = 36;
static const u32 MAT_STEP_RELOADED    = 39;
static const u32 MAT_STEP_DUPLICATE   = 41;
static const u32 MAT_STEP_DUP_SHOT    = 45;
static const u32 MAT_STEP_DELETE      = 47;
static const u32 MAT_BLOCK_FRAMES     = 52;

static void selfTestMaterialBlock(u32 frame, u32 blockStart, const c8 *outDir)
{
    if (frame < blockStart) return;
    u32 step = frame - blockStart;
    if (step >= MAT_BLOCK_FRAMES) return;

    const Vec3 BOX_A_POS = {-2.0f, 1.0f, 0.0f};
    const Vec3 BOX_B_POS = { 2.0f, 1.0f, 0.0f};
    const i32  BOX_RADIUS_PX = 25;   // inside the box's picture, away from its edges

    static u32 boxA = NO_ENTITY;
    static u32 boxB = NO_ENTITY;
    static u32 sharedMaterial = (u32)-1;
    static f32 sharedRoughnessAfterEdit = 0.0f;   // what the material-only edit below wrote
    static u32 copyMaterial   = (u32)-1;
    static u32 usedBefore     = 0;
    static u32 historyBefore  = 0;
    static u8 *pictureShared  = NULL;   // both boxes on the shared material
    static u8 *pictureCopy    = NULL;   // B on its edited copy
    static u32 materialsAtSave = 0;

    u32 w = finalDisplayFB.width, h = finalDisplayFB.height;
    i32 ax = 0, ay = 0, bx = 0, by = 0;
    selfTestProject(&sceneCam, BOX_A_POS, w, h, &ax, &ay);
    selfTestProject(&sceneCam, BOX_B_POS, w, h, &bx, &by);

    if (step == 0)
    {
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;
        boxA = addSceneEntity("BoxA", "Box", SCENE_COLLIDER_NONE);
        boxB = addSceneEntity("BoxB", "Box", SCENE_COLLIDER_NONE);
        if (boxA != NO_ENTITY) positions[boxA] = BOX_A_POS;
        if (boxB != NO_ENTITY) positions[boxB] = BOX_B_POS;
        selfTestUseTempScenePath();
        c8 why[256];
        if (!editorSaveCurrentScene(why, sizeof(why))) ERROR("selftest: materials: could not save the start scene: %s", why);
        selfTestAimAt({0.0f, 3.0f, 9.0f}, {0.0f, 1.0f, 0.0f});
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = boxA;
        ImGui::SetWindowFocus("Viewport");
        ImGui::SetWindowFocus("Inspector");
        sharedMaterial = (boxA != NO_ENTITY) ? selfTestEffectiveMaterial(boxA) : (u32)-1;
        usedBefore     = resources->materialUsed;
        selfTestCheck(!changesHasUnsavedChanges(), "materials: the scene is clean after a save");
    }
    if (step == 2) g_selfTestScrollToMaterial = true;

    if (step == MAT_STEP_SHARED_SHOT)
    {
        selfTestWindowShot("material_inspector_shared");
        selfTestSaveViewport(outDir, "selftest_material_shared.bmp");
        free(pictureShared);
        pictureShared = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        u32 usersA = countEntitiesUsingMaterial(selfTestEffectiveMaterial(boxA));
        u32 usersB = countEntitiesUsingMaterial(selfTestEffectiveMaterial(boxB));
        INFO("selftest: materials: shared material %u is used by %u entities (A) and %u (B)", sharedMaterial, usersA, usersB);
        selfTestCheck(usersA == 2 && usersB == 2, "materials: both boxes show 'shared by 2'");
        historyBefore = changesHistory()->historyCount;
    }

    // Make unique: the same function the button calls.
    if (step == MAT_STEP_UNIQUE)
    {
        makeEntityMaterialUnique(boxB, selfTestEffectiveMaterial(boxB));
        copyMaterial = entityMaterialIDs[boxB];
        const c8 *copyName = (copyMaterial != (u32)-1) ? materialNameOf(copyMaterial) : NULL;
        INFO("selftest: materials: Make unique gave BoxB material %u named '%s' (was %u, %u materials before, %u now)",
             copyMaterial, copyName ? copyName : "(none)", sharedMaterial, usedBefore, resources->materialUsed);
        selfTestCheck(copyMaterial != (u32)-1 && copyMaterial != sharedMaterial && resources->materialUsed == usedBefore + 1,
                      "materials: a new material was added and assigned to BoxB only");
        selfTestCheck(entityMaterialIDs[boxA] == (u32)-1, "materials: BoxA keeps the model's own material");
        selfTestCheck(copyName && strstr(copyName, "BoxB") != NULL, "materials: the copy's name contains the entity's name");
        selfTestCheck(countEntitiesUsingMaterial(copyMaterial) == 1 && countEntitiesUsingMaterial(sharedMaterial) == 1,
                      "materials: each box now shows 'unique' (used by 1 entity)");
        selfTestCheck(changesHasUnsavedChanges(), "materials: Make unique makes the scene unsaved");
    }
    // Edit the copy: red, smooth. The same buffer the Inspector's sliders write.
    if (step == MAT_STEP_EDIT_COPY && copyMaterial != (u32)-1)
    {
        Material *copy = &resources->materialBuffer[copyMaterial];
        copy->colour    = {1.0f, 0.1f, 0.1f};
        copy->roughness = 0.2f;
        INFO("selftest: materials: copy %u set to colour (1.0, 0.1, 0.1), roughness 0.2", copyMaterial);
        selfTestCheck(resources->materialBuffer[sharedMaterial].roughness != 0.2f,
                      "materials: the original material was not touched by the edit");
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = boxB;
    }
    if (step == MAT_STEP_COPY_SHOT)
    {
        selfTestWindowShot("material_inspector_unique");
        selfTestSaveViewport(outDir, "selftest_material_copy_edited.bmp");
        free(pictureCopy);
        pictureCopy = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        if (pictureShared && pictureCopy)
        {
            u32 diffA = selfTestRegionDiff(pictureShared, pictureCopy, w, h, ax, ay, BOX_RADIUS_PX);
            u32 diffB = selfTestRegionDiff(pictureShared, pictureCopy, w, h, bx, by, BOX_RADIUS_PX);
            Vec3 colourBefore = selfTestMeanColour(pictureShared, w, h, bx, by, BOX_RADIUS_PX);
            Vec3 colourAfter  = selfTestMeanColour(pictureCopy, w, h, bx, by, BOX_RADIUS_PX);
            INFO("selftest: materials: box A region %u pixels changed, box B region %u changed; B mean colour (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f)",
                 diffA, diffB, colourBefore.x, colourBefore.y, colourBefore.z, colourAfter.x, colourAfter.y, colourAfter.z);
            selfTestCheck(diffA == 0, "materials: BoxA did not change when the copy was edited");
            selfTestCheck(diffB > 0 && colourAfter.x > colourAfter.y + 50.0f && colourAfter.y < colourBefore.y,
                          "materials: BoxB turned red when its copy was edited");
        }
        else
            ERROR("selftest: materials: no pictures to compare");
    }

    // Undo: one entry, and BoxB goes back to the shared material (the copy stays in the list).
    if (step == MAT_STEP_UNDO)
    {
        u32 entries = changesHistory()->historyCount;
        INFO("selftest: materials: undo history now %u entries (%u before Make unique)", entries, historyBefore);
        selfTestCheck(entries == historyBefore + 1, "materials: Make unique is one undo entry");
        changesUndo();
    }
    if (step == MAT_STEP_UNDO + 1)
    {
        selfTestCheck(entityMaterialIDs[boxB] == (u32)-1, "materials: undo put BoxB back on the model's shared material");
        selfTestCheck(resources->materialUsed == usedBefore + 1, "materials: the copy stays in the material list after undo");
        selfTestCheck(countEntitiesUsingMaterial(sharedMaterial) == 2, "materials: after undo the shared material is used by 2 entities again");
    }
    if (step == MAT_STEP_UNDO_SHOT)
    {
        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        if (pixels && pictureShared)
            selfTestCheck(selfTestRegionDiff(pictureShared, pixels, w, h, bx, by, BOX_RADIUS_PX) == 0,
                          "materials: after undo BoxB looks as it did before Make unique");
        free(pixels);
    }
    if (step == MAT_STEP_REDO) changesRedo();
    if (step == MAT_STEP_REDO + 1)
        selfTestCheck(entityMaterialIDs[boxB] == copyMaterial, "materials: redo put BoxB back on its copy");
    if (step == MAT_STEP_REDO_SHOT)
    {
        u8 *pixels = selfTestReadFramebuffer(&finalDisplayFB, "viewport");
        if (pixels && pictureCopy)
            selfTestCheck(selfTestRegionDiff(pictureCopy, pixels, w, h, bx, by, BOX_RADIUS_PX) == 0,
                          "materials: after redo BoxB is red again");
        free(pixels);
    }

    // The Resource Manager shows the same values (same buffer, same shared controls).
    if (step == MAT_STEP_RM_SHOT - 2 && copyMaterial != (u32)-1)
    {
        g_selectedMaterialIdx = (i32)copyMaterial;
        showResourceManager   = true;
        g_resourceManagerTab  = 3;
        ImGui::SetWindowFocus("Resource Manager");
    }
    if (step == MAT_STEP_RM_SHOT)
    {
        selfTestWindowShot("material_resource_manager");
        const Material *copy = &resources->materialBuffer[copyMaterial];
        INFO("selftest: materials: the Resource Manager has material %u selected: colour (%.2f, %.2f, %.2f), roughness %.2f",
             copyMaterial, copy->colour.x, copy->colour.y, copy->colour.z, copy->roughness);
    }
    if (step == MAT_STEP_RM_SHOT + 1)
    {
        showResourceManager = false;
        ImGui::SetWindowFocus("Inspector");
    }

    // Save: the copy goes into the scene file's material block.
    if (step == MAT_STEP_SAVE)
    {
        c8 why[256];
        selfTestCheck(changesHasUnsavedChanges(), "materials: unsaved before the save");
        selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "materials: the scene saved");
        selfTestCheck(!changesHasUnsavedChanges(), "materials: clean after the save");
        materialsAtSave = resources->materialUsed;
    }
    // A material-only edit (no entity data changes): the scene must count as unsaved.
    if (step == MAT_STEP_EDIT_SHARED)
    {
        // Move the value by a fixed step instead of writing a fixed number: a
        // material that already had that number would make this edit a no-op,
        // and the "unsaved" check below would fail for the wrong reason.
        const f32 ROUGHNESS_STEP = 0.25f;
        f32 *roughness = &resources->materialBuffer[sharedMaterial].roughness;
        INFO("selftest: materials: shared material %u roughness was %.2f", sharedMaterial, *roughness);
        if (*roughness > 0.5f) *roughness -= ROUGHNESS_STEP;
        else                   *roughness += ROUGHNESS_STEP;
        sharedRoughnessAfterEdit = *roughness;
    }
    if (step == MAT_STEP_CHECK_DIRTY)
        selfTestCheck(changesHasUnsavedChanges(), "materials: a material-only edit makes the scene unsaved");
    if (step == MAT_STEP_SAVE2)
    {
        c8 why[256];
        selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "materials: the scene saved again");
        selfTestCheck(!changesHasUnsavedChanges(), "materials: clean after the second save");
    }

    // Reload the file: both boxes must still be on the right materials.
    if (step == MAT_STEP_RELOAD)
    {
        // Scramble the live state first, so a reload that did nothing would be seen.
        resources->materialBuffer[copyMaterial].colour = {0.0f, 0.0f, 1.0f};
        entityMaterialIDs[boxB] = (u32)-1;
        editorLoadSceneFile(scenePathBuffer);
    }
    if (step == MAT_STEP_RELOADED)
    {
        boxA = boxB = NO_ENTITY;
        for (u32 i = 0; i < entityCount; i++)
        {
            // addSceneEntity appends the entity number to the name ("BoxB 1").
            if (strncmp(&names[i * MAX_NAME_SIZE], "BoxA", 4) == 0) boxA = i;
            if (strncmp(&names[i * MAX_NAME_SIZE], "BoxB", 4) == 0) boxB = i;
        }
        selfTestCheck(boxA != NO_ENTITY && boxB != NO_ENTITY, "materials: reload: both boxes are in the scene");
        if (boxA != NO_ENTITY && boxB != NO_ENTITY)
        {
            const Material *copy = &resources->materialBuffer[copyMaterial];
            INFO("selftest: materials: after reload BoxA material id %d, BoxB material id %d (copy is %u): colour (%.2f, %.2f, %.2f) roughness %.2f; %u materials (%u saved)",
                 (i32)entityMaterialIDs[boxA], (i32)entityMaterialIDs[boxB], copyMaterial,
                 copy->colour.x, copy->colour.y, copy->colour.z, copy->roughness,
                 resources->materialUsed, materialsAtSave);
            selfTestCheck(entityMaterialIDs[boxA] == (u32)-1, "materials: reload: BoxA is on the model's material");
            selfTestCheck(entityMaterialIDs[boxB] == copyMaterial, "materials: reload: BoxB points at its copy");
            selfTestCheck(copy->colour.x > 0.99f && copy->colour.y < 0.11f && copy->colour.z < 0.11f && fabsf(copy->roughness - 0.2f) < 1e-4f,
                          "materials: reload: the copy still has the edited colour and roughness");
            selfTestCheck(fabsf(resources->materialBuffer[sharedMaterial].roughness - sharedRoughnessAfterEdit) < 1e-4f,
                          "materials: reload: the shared material still has its edit");
            selfTestCheck(!changesHasUnsavedChanges(), "materials: a freshly loaded scene is clean");
        }
    }

    // A duplicate of BoxB shares its unique material, which is then no longer unique.
    if (step == MAT_STEP_DUPLICATE && boxB != NO_ENTITY)
    {
        duplicateSceneEntity(boxB);   // selects the copy
        u32 dup = inspectorEntityID;
        selfTestCheck(dup != boxB && entityMaterialIDs[dup] == copyMaterial, "materials: the duplicate shares BoxB's material");
        selfTestCheck(countEntitiesUsingMaterial(copyMaterial) == 2, "materials: the copy is now shared by 2 entities");
    }
    if (step == MAT_STEP_DUP_SHOT) selfTestWindowShot("material_inspector_duplicate_shared");
    // Deleting an entity leaves its material in the list.
    if (step == MAT_STEP_DELETE)
    {
        u32 before = resources->materialUsed;
        deleteSceneEntity(inspectorEntityID);
        INFO("selftest: materials: deleting the duplicate left %u materials in the list (was %u): the unique copy of a deleted entity stays", resources->materialUsed, before);
        selfTestCheck(resources->materialUsed == before, "materials: a deleted entity's material stays in the list (no cleanup yet)");
    }
    if (step == MAT_BLOCK_FRAMES - 1)
    {
        g_selfTestScrollToMaterial = false;
        free(pictureShared); pictureShared = NULL;
        free(pictureCopy);   pictureCopy   = NULL;
        selfTestRemoveTempScene();
    }
}

//---------------------------------------------------------------------------------------------------------------------
// Block 4: unsaved changes, through the same functions the quit path uses
// (changesHasUnsavedChanges, editorSaveCurrentScene, createBlankScene).

static const u32 UNSAVED_BLOCK_FRAMES = 100;

static void selfTestDirtyLog(const c8 *when, b8 expected)
{
    b8 dirty = changesHasUnsavedChanges();
    INFO("selftest: unsaved: %s: %s (expected %s)", when, dirty ? "UNSAVED" : "not dirty", expected ? "UNSAVED" : "not dirty");
    selfTestCheck(dirty == expected, when);
}

static void selfTestUnsavedBlock(u32 frame, u32 blockStart)
{
    if (frame < blockStart) return;
    u32 step = frame - blockStart;
    if (step >= UNSAVED_BLOCK_FRAMES) return;

    static u32 box = NO_ENTITY;
    c8 why[256];

    if (step == 0)
    {
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;
        addSceneFloor();
        box = addSceneEntity("Box", "Box", SCENE_COLLIDER_NONE);
        positions[box] = {0.0f, 1.0f, 0.0f};
        selfTestUseTempScenePath();
        selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "unsaved: the start scene saved");
    }
    if (step == 3) selfTestDirtyLog("a saved scene", false);

    if (step == 4) positions[box].x += 1.0f;                       // one edit
    if (step == 6) selfTestDirtyLog("after one edit", true);

    if (step == 7) changesUndo();                                  // back to the saved state
    if (step == 9) selfTestDirtyLog("after undo (back to the saved state)", false);

    if (step == 10) changesRedo();
    if (step == 12) selfTestDirtyLog("after redo", true);
    if (step == 13) selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "unsaved: the save worked");
    if (step == 15) selfTestDirtyLog("after redo and save", false);

    // A held edit counts: change a value while the history is told to wait (like a held widget).
    if (step == 16) g_changesSelfTestBusy = true;
    if (step == 17) positions[box].y += 0.5f;
    if (step == 18) selfTestDirtyLog("while an edit is still held", true);
    if (step == 19) positions[box].y -= 0.5f;
    if (step == 20) selfTestDirtyLog("held edit put back by hand", false);
    if (step == 21) g_changesSelfTestBusy = false;

    // Play: an edit made during play is thrown away on Stop, so Stop leaves the answer as it was.
    if (step == 24) doBuildAndRun();
    if (step == 40) positions[box].x += 3.0f;
    if (step == 41) selfTestDirtyLog("during play (answer from before Play)", false);
    if (step == 44) doStopGame();
    if (step == 48) selfTestDirtyLog("after an edit during play, then Stop", false);

    // New Scene.
    if (step == 50) createBlankScene(128);
    if (step == 53) selfTestDirtyLog("New Scene, empty", false);
    if (step == 54) addSceneEntity("Box", "Box", SCENE_COLLIDER_NONE);
    if (step == 56) selfTestDirtyLog("New Scene plus one entity (never saved)", true);
    if (step == 57) selfTestCheck(scenePathBuffer[0] == '\0', "unsaved: a new scene has no file path yet");

    // Load: a scene file replaces the scene, and it starts clean.
    if (step == 60)
    {
        selfTestUseTempScenePath();   // the file saved in step 13 has the floor and the box
        editorLoadSceneFile(scenePathBuffer);
    }
    if (step == 63) selfTestDirtyLog("a scene just loaded", false);
    if (step == 64) isActive[0] = !isActive[0];                    // a different kind of edit
    if (step == 66) selfTestDirtyLog("after toggling Active", true);
    if (step == 67) isActive[0] = !isActive[0];
    if (step == 69) selfTestDirtyLog("Active toggled back", false);

    if (step == UNSAVED_BLOCK_FRAMES - 1) selfTestRemoveTempScene();
}

//---------------------------------------------------------------------------------------------------------------------
// Block 5: entityDespawn, <name>Entity and a callback registered in start, through the editor's play mode.
// Needs the project's Player (with a Score field), a pooled Pickup (trigger: gives the Player a point and
// despawns itself) and a normal Coin archetype. Pickup A sits under the falling Player; pickup B does not
// get touched. The block plays twice: the second Play has a freshly loaded game DLL.
//
// The editor's frame rate varies a lot from run to run, and physics follows the wall clock, so the
// play part waits for what it needs (the Player landed, then a settle time) instead of counting frames.

static const u32 PICKUP_STEP_BUILD      = 0;
static const u32 PICKUP_STEP_SAVE       = 3;     // only when DRUID_EDITOR_SELFTEST_PICKUP_SCENE names a file
static const u32 PICKUP_STEP_EDIT_SHOT  = 6;
static const u32 PICKUP_STEP_PLAY_1     = 8;
static const u32 PICKUP_FRAMES_BEFORE   = 6;     // play frames before the "before" picture: the Player is still high
static const f32 PICKUP_LANDED_Y        = 1.05f; // the Player rests at about 1.0
static const f64 PICKUP_LAND_TIMEOUT_S  = 20.0;
static const f64 PICKUP_SETTLE_S        = 1.5;   // after landing: long enough for a wrong second point to show
static const u32 PICKUP_SETTLE_FRAMES   = 30;
static const f64 PICKUP_LOG_EVERY_S     = 0.5;
static const f64 PICKUP_BLOCK_TIMEOUT_S = 180.0;
static const u32 PICKUP_COIN_FRAMES     = 4;     // frames from the coin despawns to the check
static b8 g_selfTestPickupDone = false;          // the self-test exits when this is true

typedef enum
{
    PICKUP_PHASE_EDIT,
    PICKUP_PHASE_STARTING,
    PICKUP_PHASE_BEFORE,
    PICKUP_PHASE_FALLING,
    PICKUP_PHASE_SETTLING,
    PICKUP_PHASE_COINS,
    PICKUP_PHASE_STOPPING,
    PICKUP_PHASE_DONE
} PickupPhase;

static u32 selfTestArchetypeIndex(const c8 *name)
{
    for (u32 a = 0; a < g_archRegistry.count; a++)
    {
        if (strcmp(g_archRegistry.entries[a].name, name) == 0) return a;
    }
    return (u32)-1;
}

// One scene entity of the pickup block: a box (or monkey) of an archetype, static, at a place.
static u32 selfTestAddOfArchetype(const c8 *name, const c8 *model, u32 archID, Vec3 position, Vec3 scale,
                                  u32 bodyType)
{
    u32 id = addSceneEntity(name, model, SCENE_COLLIDER_BOX);
    if (id == NO_ENTITY) return NO_ENTITY;
    positions[id] = position;
    scales[id]    = scale;
    if (physicsBodyTypes) physicsBodyTypes[id] = bodyType;
    archetypeIDs[id] = archID;
    return id;
}

// The Player's live Score, read the way the Inspector's Runtime values do.
static b8 selfTestPlayerScore(u32 playerArch, u32 playerEntity, u32 *outScore)
{
    u32 size = 0;
    void *value = liveFieldValue(playerArch, playerEntity, "Score", &size);
    if (!value || size != sizeof(u32)) return false;
    memcpy(outScore, value, sizeof(u32));
    return true;
}

// What the engine says, what the Runtime tab prints, and what the editor's scene-to-row table says
// about one archetype's scene entities. All three must agree.
typedef struct
{
    u32 live;       // archetypeEntityCount: entities that exist
    u32 tabRows;    // archetypeRowCount: the number the Runtime tab prints in its header
    u32 withRow;    // listed scene entities that still have a running row
} PickupCounts;

static PickupCounts selfTestPickupCounts(u32 archID, const u32 *sceneEntities, u32 sceneEntityCount)
{
    PickupCounts counts = {0, 0, 0};
    Archetype *arch = &g_ecsArchetypes[archID];
    if (!arch->arena) return counts;
    counts.live    = archetypeEntityCount(arch);
    counts.tabRows = archetypeRowCount(arch);
    for (u32 i = 0; i < sceneEntityCount; i++)
    {
        if (liveRowOfEntity(archID, sceneEntities[i]) != (u32)-1) counts.withRow++;
    }
    return counts;
}

static void selfTestPickupLog(const c8 *tag, u32 playerArch, u32 playerEntity, u32 pickupArch,
                              const u32 *pickups, u32 pickupCount, u32 *outScore, PickupCounts *outCounts)
{
    u32 score = (u32)-1;
    if (!selfTestPlayerScore(playerArch, playerEntity, &score))
        ERROR("selftest: pickup [%s]: cannot read the Player's Score", tag);
    PickupCounts counts = selfTestPickupCounts(pickupArch, pickups, pickupCount);
    INFO("selftest: pickup [%s]: Player score %u, live pickups %u, Runtime tab rows %u, scene pickups with a row %u",
         tag, score, counts.live, counts.tabRows, counts.withRow);
    *outScore  = score;
    *outCounts = counts;
}

typedef struct
{
    PickupPhase phase;
    u32 run;            // 0 = first Play, 1 = second
    u32 frames;         // frames since the phase began
    f64 phaseStart;     // wall clock, seconds
    f64 lastLog;
} PickupState;

static void selfTestPickupEnter(PickupState *state, PickupPhase next, f64 now)
{
    state->phase      = next;
    state->frames     = 0;
    state->phaseStart = now;
    state->lastLog    = now;
}

static void selfTestPickupBlock(u32 frame, u32 blockStart, const c8 *outDir)
{
    if (frame < blockStart || g_selfTestPickupDone) return;
    u32 step = frame - blockStart;

    const Vec3 PLAYER_START   = {0.0f, 5.0f, 0.0f};       // falls onto pickup A
    const Vec3 PICKUP_A_POS   = {0.0f, 1.0f, 0.0f};
    const Vec3 PICKUP_B_POS   = {4.0f, 1.0f, 3.0f};
    const Vec3 PICKUP_SCALE   = {0.6f, 0.6f, 0.6f};
    const Vec3 COIN_POS[3]    = {{-3.0f, 1.0f, -4.0f}, {0.0f, 1.0f, -4.0f}, {3.0f, 1.0f, -4.0f}};
    const Vec3 EDITOR_EYE     = {-8.0f, 6.0f, 11.0f};
    const Vec3 EDITOR_TARGET  = {0.0f, 1.0f, 0.0f};

    static PickupState state = {PICKUP_PHASE_EDIT, 0, 0, 0.0, 0.0};
    static f64 blockStartTime = 0.0;
    static u32 playerEntity = NO_ENTITY;
    static u32 pickups[2]   = {NO_ENTITY, NO_ENTITY};
    static u32 coins[3]     = {NO_ENTITY, NO_ENTITY, NO_ENTITY};
    static u32 playerArch   = (u32)-1;
    static u32 pickupArch   = (u32)-1;
    static u32 coinArch     = (u32)-1;
    static u32 builtEntityCount = 0;
    static const void *callbackFirstPlay = NULL;

    f64 now = ImGui::GetTime();
    u32 score = 0;
    PickupCounts counts = {0, 0, 0};
    c8 text[160];

    if (step == PICKUP_STEP_BUILD)
    {
        blockStartTime = now;
        playerArch = selfTestArchetypeIndex("Player");
        pickupArch = selfTestArchetypeIndex("Pickup");
        coinArch   = selfTestArchetypeIndex("Coin");
        if (playerArch == (u32)-1 || pickupArch == (u32)-1 || coinArch == (u32)-1)
        {
            ERROR("selftest: pickup: the project needs Player, Pickup and Coin archetypes; this block is skipped");
            g_selfTestPickupDone = true;
            return;
        }
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;
        addSceneFloor();
        playerEntity = selfTestAddOfArchetype("Player", "Box", playerArch, PLAYER_START, {1.0f, 1.0f, 1.0f},
                                              PHYS_BODY_DYNAMIC);
        pickups[0] = selfTestAddOfArchetype("Pickup A", SAMECAM_MODEL, pickupArch, PICKUP_A_POS, PICKUP_SCALE, PHYS_BODY_STATIC);
        pickups[1] = selfTestAddOfArchetype("Pickup B", SAMECAM_MODEL, pickupArch, PICKUP_B_POS, PICKUP_SCALE, PHYS_BODY_STATIC);
        for (u32 i = 0; i < 3; i++)
            coins[i] = selfTestAddOfArchetype("Coin", "Box", coinArch, COIN_POS[i], {0.5f, 0.5f, 0.5f}, PHYS_BODY_STATIC);
        syncSceneArchetypeHashesFromIDs();
        builtEntityCount = entityCount;

        currentInspectorState = EMPTY_VIEW;
        manipulateTransform   = false;
        ImGui::SetWindowFocus("Viewport");
        selfTestAimAt(EDITOR_EYE, EDITOR_TARGET);
        INFO("selftest: pickup: scene built, %u entities (Player %u, pickups %u and %u, coins %u %u %u)",
             entityCount, playerEntity, pickups[0], pickups[1], coins[0], coins[1], coins[2]);
    }
    if (playerEntity == NO_ENTITY || pickups[0] == NO_ENTITY || pickups[1] == NO_ENTITY)
    {
        ERROR("selftest: pickup: the scene could not be built; this block is skipped");
        g_selfTestPickupDone = true;
        return;
    }
    if (now - blockStartTime > PICKUP_BLOCK_TIMEOUT_S)
    {
        selfTestCheck(false, "pickup: the block finished in time");
        g_selfTestPickupDone = true;
        return;
    }
    state.frames++;
    const c8 *runTag = state.run == 0 ? "play 1" : "play 2";

    // A saved copy of the scene, so the standalone exe can run the same one.
    if (step == PICKUP_STEP_SAVE)
    {
        const c8 *scenePath = getenv("DRUID_EDITOR_SELFTEST_PICKUP_SCENE");
        if (scenePath && scenePath[0] != '\0')
        {
            snprintf(scenePathBuffer, sizeof(scenePathBuffer), "%s", scenePath);
            c8 why[256];
            selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "pickup: the scene was saved for the standalone run");
        }
    }
    if (step == PICKUP_STEP_EDIT_SHOT) selfTestSaveViewport(outDir, "selftest_pickup_edit.bmp");

    if (state.phase == PICKUP_PHASE_EDIT)
    {
        if (step == PICKUP_STEP_PLAY_1)
        {
            doBuildAndRun();
            selfTestPickupEnter(&state, PICKUP_PHASE_STARTING, now);
        }
        return;
    }

    if (state.phase == PICKUP_PHASE_STARTING)
    {
        if (state.frames != 2) return;
        Archetype *arch = &g_ecsArchetypes[pickupArch];
        INFO("selftest: pickup [%s]: callback %p, trigger flag %d", runTag, (const void *)arch->cbs.onTriggerEnter,
             (int)arch->isTrigger);
        snprintf(text, sizeof(text), "pickup %s: pickupStart registered the trigger callback and the trigger flag", runTag);
        selfTestCheck(arch->cbs.onTriggerEnter != NULL && arch->isTrigger, text);
        if (state.run == 0)
            callbackFirstPlay = (const void *)arch->cbs.onTriggerEnter;
        else
            INFO("selftest: pickup: callback address play 1 %p, play 2 %p (a fresh DLL; the score below shows it fires once)",
                 callbackFirstPlay, (const void *)arch->cbs.onTriggerEnter);
        selfTestPickupEnter(&state, PICKUP_PHASE_BEFORE, now);
        return;
    }

    if (state.phase == PICKUP_PHASE_BEFORE)
    {
        if (state.frames != PICKUP_FRAMES_BEFORE) return;
        selfTestPickupLog(runTag, playerArch, playerEntity, pickupArch, pickups, 2, &score, &counts);
        snprintf(text, sizeof(text), "pickup %s before the touch: score 0, 2 live pickups, tab and table agree", runTag);
        selfTestCheck(score == 0 && counts.live == 2 && counts.tabRows == 2 && counts.withRow == 2, text);
        selfTestSaveViewport(outDir, state.run == 0 ? "selftest_pickup_before_1.bmp" : "selftest_pickup_before_2.bmp");
        selfTestSaveGameView(outDir, state.run == 0 ? "selftest_pickup_game_before_1.bmp" : "selftest_pickup_game_before_2.bmp");
        selfTestPickupEnter(&state, PICKUP_PHASE_FALLING, now);
        return;
    }

    if (state.phase == PICKUP_PHASE_FALLING)
    {
        // Progress lines, so a wrong count on the way down shows (a score of 2 would appear here).
        if (now - state.lastLog >= PICKUP_LOG_EVERY_S)
        {
            state.lastLog = now;
            selfTestPickupLog(runTag, playerArch, playerEntity, pickupArch, pickups, 2, &score, &counts);
            INFO("selftest: pickup [%s]: Player y %.2f", runTag, positions[playerEntity].y);
            if (score > 1) ERROR("selftest: pickup [%s]: the score went past 1", runTag);
        }
        b8 landed   = positions[playerEntity].y <= PICKUP_LANDED_Y;
        b8 timedOut = now - state.phaseStart > PICKUP_LAND_TIMEOUT_S;
        if (timedOut)
        {
            snprintf(text, sizeof(text), "pickup %s: the Player landed in time", runTag);
            selfTestCheck(false, text);
        }
        if (landed || timedOut) selfTestPickupEnter(&state, PICKUP_PHASE_SETTLING, now);
        return;
    }

    if (state.phase == PICKUP_PHASE_SETTLING)
    {
        if (now - state.phaseStart < PICKUP_SETTLE_S || state.frames < PICKUP_SETTLE_FRAMES) return;
        selfTestPickupLog(runTag, playerArch, playerEntity, pickupArch, pickups, 2, &score, &counts);
        snprintf(text, sizeof(text), "pickup %s: the Player rests at y about 1.00 (%.3f)", runTag, positions[playerEntity].y);
        selfTestCheck(fabsf(positions[playerEntity].y - 1.0f) < 0.05f, text);
        snprintf(text, sizeof(text), "pickup %s after the touch: score exactly 1, 1 live pickup, tab and table agree", runTag);
        selfTestCheck(score == 1 && counts.live == 1 && counts.tabRows == 1 && counts.withRow == 1, text);
        snprintf(text, sizeof(text), "pickup %s: A is gone, B still runs", runTag);
        selfTestCheck(liveRowOfEntity(pickupArch, pickups[0]) == (u32)-1
                      && liveRowOfEntity(pickupArch, pickups[1]) != (u32)-1, text);
        snprintf(text, sizeof(text), "pickup %s: A has no slot any more (ecsSlotID -1)", runTag);
        selfTestCheck(ecsSlotIDs && ecsSlotIDs[pickups[0]] == (u32)-1, text);
        selfTestSaveViewport(outDir, state.run == 0 ? "selftest_pickup_after_1.bmp" : "selftest_pickup_after_2.bmp");
        selfTestSaveGameView(outDir, state.run == 0 ? "selftest_pickup_game_after_1.bmp" : "selftest_pickup_game_after_2.bmp");
        selfTestPickupEnter(&state, state.run == 0 ? PICKUP_PHASE_COINS : PICKUP_PHASE_STOPPING, now);
        return;
    }

    // Normal (swap-remove) archetype: coin 0 and coin 2 of 3 go in the same frame, from normal code.
    // Coin 1 then moves to row 0, and the editor's table has to follow it. The queue is applied by the
    // next physics step.
    if (state.phase == PICKUP_PHASE_COINS)
    {
        Archetype *arch = &g_ecsArchetypes[coinArch];
        if (state.frames == 1)
        {
            INFO("selftest: pickup: coins before: %u live, rows of the scene coins %u %u %u", archetypeEntityCount(arch),
                 liveRowOfEntity(coinArch, coins[0]), liveRowOfEntity(coinArch, coins[1]), liveRowOfEntity(coinArch, coins[2]));
            snprintf(text, sizeof(text), "coins: 3 live before (%u)", archetypeEntityCount(arch));
            selfTestCheck(archetypeEntityCount(arch) == 3 && archetypeRowCount(arch) == 3, text);
            entityDespawn({arch, liveRowOfEntity(coinArch, coins[0])});
            entityDespawn({arch, liveRowOfEntity(coinArch, coins[2])});
        }
        if (state.frames == 1 + PICKUP_COIN_FRAMES)
        {
            u32 rowOfMiddle = liveRowOfEntity(coinArch, coins[1]);
            INFO("selftest: pickup: coins after: %u live, rows of the scene coins %u %u %u", archetypeEntityCount(arch),
                 liveRowOfEntity(coinArch, coins[0]), rowOfMiddle, liveRowOfEntity(coinArch, coins[2]));
            selfTestCheck(archetypeEntityCount(arch) == 1 && archetypeRowCount(arch) == 1,
                          "coins: 1 of 3 left after two despawns in one frame");
            selfTestCheck(liveRowOfEntity(coinArch, coins[0]) == (u32)-1 && liveRowOfEntity(coinArch, coins[2]) == (u32)-1
                          && rowOfMiddle == 0, "coins: the middle coin moved to row 0, the others have no row");
            selfTestCheck(ecsSlotIDs && ecsSlotIDs[coins[1]] == 0 && ecsSlotIDs[coins[0]] == (u32)-1
                          && ecsSlotIDs[coins[2]] == (u32)-1, "coins: ecsSlotIDs follow the swap");
            // The moved row really is the middle coin: its transform is where the scene put it.
            if (rowOfMiddle != (u32)-1 && arch->transformField >= 0)
            {
                TransformID *ids = (TransformID *)getArchetypeFields(arch, 0)[arch->transformField];
                Vec3 at = transformGetPosition(ids[rowOfMiddle]);
                selfTestCheck(v3Mag(v3Sub(at, COIN_POS[1])) < 0.001f, "coins: row 0 is the middle coin (its transform)");
                selfTestCheck(v3Mag(v3Sub(positions[coins[1]], COIN_POS[1])) < 0.001f
                              && v3Mag(v3Sub(positions[coins[0]], COIN_POS[0])) < 0.001f,
                              "coins: syncing to the scene moved nobody");
            }
            g_entitiesTabRequest     = ENTITIES_TAB_RUNTIME;
            g_selfTestWindowShotName = "selftest_window_pickup_runtime.bmp";   // taken at the end of this frame
        }
        if (state.frames == 2 + PICKUP_COIN_FRAMES) selfTestPickupEnter(&state, PICKUP_PHASE_STOPPING, now);
        return;
    }

    if (state.phase == PICKUP_PHASE_STOPPING)
    {
        if (state.frames == 1) doStopGame();
        if (state.frames == 4)
        {
            Archetype *arch = &g_ecsArchetypes[pickupArch];
            snprintf(text, sizeof(text), "pickup after Stop (%s): no callback pointer survives", runTag);
            selfTestCheck(arch->cbs.onTriggerEnter == NULL && !arch->isTrigger, text);
            snprintf(text, sizeof(text), "pickup after Stop (%s): the scene is back (%u entities, both pickups)", runTag, entityCount);
            selfTestCheck(entityCount == builtEntityCount && isActive[pickups[0]] && isActive[pickups[1]]
                          && positions[pickups[0]].x == PICKUP_A_POS.x && positions[pickups[0]].y == PICKUP_A_POS.y
                          && positions[playerEntity].y == PLAYER_START.y, text);
        }
        if (state.frames == 6)
        {
            if (state.run == 0)
            {
                state.run = 1;
                doBuildAndRun();
                selfTestPickupEnter(&state, PICKUP_PHASE_STARTING, now);
            }
            else
            {
                selfTestPickupEnter(&state, PICKUP_PHASE_DONE, now);
            }
        }
        return;
    }

    if (state.phase == PICKUP_PHASE_DONE)
    {
        selfTestCheck(g_ecsArchetypes[pickupArch].arena == NULL, "pickup: nothing is left running at the end of the block");
        g_selfTestPickupDone = true;
    }
}

//---------------------------------------------------------------------------------------------------------------------
// Quit modes (DRUID_EDITOR_SELFTEST_QUIT): instead of the long run, build the Player scene, get
// into a state, ask to quit the way the window close button does (editorRequestQuit), and
// report what happened. "clean" and "play" must exit without the dialog; "dirty" and "playdirty"
// must open it; "failsave" checks that a save that cannot work does not count as saved.

static const c8 *g_selfTestQuitMode = NULL;

static void selfTestQuitBlock(u32 frame, u32 playerEntity, const c8 *outDir)
{
    const u32 FRAME_SAVE    = 40;
    const u32 FRAME_PLAY    = 44;
    const u32 FRAME_EDIT    = 100;
    const u32 FRAME_ASK     = 104;
    const u32 FRAME_CHECK   = 110;
    const u32 FRAME_SHOT    = 114;
    const u32 FRAME_GIVE_UP = 120;

    b8 playing  = (strcmp(g_selfTestQuitMode, "play") == 0 || strcmp(g_selfTestQuitMode, "playdirty") == 0);
    b8 wantsDialog = (strcmp(g_selfTestQuitMode, "dirty") == 0 || strcmp(g_selfTestQuitMode, "playdirty") == 0);
    b8 editBeforePlay = (strcmp(g_selfTestQuitMode, "playdirty") == 0);
    c8 why[256];

    if (strcmp(g_selfTestQuitMode, "failsave") == 0)
    {
        if (frame == FRAME_SAVE)
        {
            createBlankScene(128);
            addSceneEntity("Box", "Box", SCENE_COLLIDER_NONE);
        }
        if (frame == FRAME_SAVE + 3)
        {
            selfTestDirtyLog("failsave: a new scene with one entity", true);
            b8 saved = editorSaveCurrentScene(why, sizeof(why));
            INFO("selftest: failsave: Save with no file name: saved=%d, reason: %s", (int)saved, why);
            selfTestCheck(!saved && changesHasUnsavedChanges(), "failsave: no file name: not saved, still unsaved");

            snprintf(scenePathBuffer, sizeof(scenePathBuffer), "%s/no_such_folder/x.drsc", hubProjectDir);
            saved = editorSaveCurrentScene(why, sizeof(why));
            INFO("selftest: failsave: Save to an impossible path: saved=%d, reason: %s", (int)saved, why);
            selfTestCheck(!saved && changesHasUnsavedChanges(), "failsave: impossible path: not saved, still unsaved");

            // Quit now: the dialog must open.
            editorRequestQuit();
        }
        if (frame == FRAME_SAVE + 6)
        {
            b8 open = ImGui::IsPopupOpen("Save before exiting?");
            selfTestCheck(open && editor->state != EXIT, "failsave: quitting with unsaved changes opens the dialog");
            g_selfTestWindowShotName = "selftest_quit_failsave_modal.bmp";
        }
        if (frame == FRAME_SAVE + 9)
        {
            INFO("selftest: quit mode failsave done");
            selfTestSaveLog(outDir);
            exit(0);
        }
        return;
    }

    if (frame == FRAME_SAVE)
    {
        selfTestUseTempScenePath();
        selfTestCheck(editorSaveCurrentScene(why, sizeof(why)), "quit: the scene saved (clean start)");
    }
    if (editBeforePlay && frame == FRAME_SAVE + 2)
        positions[playerEntity].x += 1.0f;               // unsaved before Play
    if (playing && frame == FRAME_PLAY) doBuildAndRun();
    if (playing && !editBeforePlay && frame == FRAME_EDIT)
    {
        // An edit made while the game runs is thrown away on Stop: it must not count.
        positions[playerEntity].x += 5.0f;
        selfTestCheck(g_gameRunning, "quit: the game is running");
    }
    if (!playing && wantsDialog && frame == FRAME_EDIT)
        positions[playerEntity].x += 1.0f;

    if (frame == FRAME_ASK)
    {
        INFO("selftest: quit mode %s: asking to quit now (game running=%d, unsaved answer=%d)",
             g_selfTestQuitMode, (int)g_gameRunning, (int)changesHasUnsavedChanges());
        selfTestSaveLog(outDir);   // the exit path saves it again with everything after this
        editorRequestQuit();
    }
    // A clean quit never gets here: the process has already exited.
    if (frame == FRAME_CHECK)
    {
        b8 dialog = ImGui::IsPopupOpen("Save before exiting?");
        INFO("selftest: quit mode %s: dialog open=%d, game running=%d, exit requested=%d",
             g_selfTestQuitMode, (int)dialog, (int)g_gameRunning, (int)(editor->state == EXIT));
        selfTestCheck(wantsDialog && dialog && editor->state != EXIT && !g_gameRunning,
                      "quit: with unsaved changes the dialog opens (and a running game was stopped first)");
        g_selfTestWindowShotName = "selftest_quit_modal.bmp";
    }
    if (frame == FRAME_SHOT && wantsDialog)
    {
        // "Exit without Saving": what that button does.
        INFO("selftest: quit mode %s: discarding and exiting, like the Exit without Saving button", g_selfTestQuitMode);
        editor->state = EXIT;
    }
    if (frame == FRAME_GIVE_UP)
    {
        ERROR("selftest: quit mode %s: the editor did not exit", g_selfTestQuitMode);
        selfTestSaveLog(outDir);
        exit(1);
    }
}

//---------------------------------------------------------------------------------------------------------------------

// Called from destroy() so a run that ends by quitting still leaves its whole log.
void editorSelfTestFinish(void)
{
    if (!g_selfTestActive) return;
    selfTestRemoveTempScene();
    selfTestSaveLog(g_selfTestOutDir);
}

// Called once per frame. Does nothing unless the self-test is switched on.
static void editorSelfTestTick(void)
{
    static const c8 *outDir = NULL;
    static b8  checked = false;
    static b8  active  = false;
    static u32 frame   = 0;
    static u32 playerEntity = NO_ENTITY;

    if (!checked)
    {
        checked = true;
        active  = (getenv("DRUID_EDITOR_SELFTEST") != NULL);
        g_selfTestActive = active;
        const c8 *quitMode = getenv("DRUID_EDITOR_SELFTEST_QUIT");
        if (quitMode && quitMode[0] != '\0') g_selfTestQuitMode = quitMode;
        if (getenv("DRUID_EDITOR_SELFTEST_WIDTH")) g_selfTestSizeTag = "narrow_";
        g_selfTestGpu = (getenv("DRUID_EDITOR_SELFTEST_GPU") != NULL);
        outDir  = getenv("DRUID_EDITOR_SELFTEST_OUT");
        if (!outDir) outDir = ".";
        g_selfTestOutDir = outDir;

        const c8 *resizeText = getenv("DRUID_EDITOR_SELFTEST_RESIZE");
        if (resizeText)
        {
            g_selfTestResize = (sscanf(resizeText, "%dx%d", &g_selfTestResizeW, &g_selfTestResizeH) == 2
                                && g_selfTestResizeW > 0 && g_selfTestResizeH > 0);
            if (!g_selfTestResize)
                ERROR("selftest: DRUID_EDITOR_SELFTEST_RESIZE=\"%s\" is not WIDTHxHEIGHT; no resize step", resizeText);
        }
    }
    if (!active) return;
    frame++;

    // Frame numbers leave time for the panels and framebuffers to settle. A
    // scroll takes effect on the next frame, so its picture is two frames later.
    const u32 FRAME_BUILD_SCENE    = 30;
    const u32 FRAME_WHEEL_SCROLL   = 41;   // two notches up: the speed must go up by 1.25 x 1.25
    const u32 FRAME_WHEEL_LOG      = 44;
    const u32 FRAME_EDIT_SHOT      = 45;
    const u32 FRAME_PLAYER_TOP     = 46;   // Inspector shots of the Player: top, middle, bottom
    const u32 FRAME_PLAYER_MID     = 49;
    const u32 FRAME_PLAYER_END     = 52;
    const u32 FRAME_LIGHT_ADD      = 53;   // a light, only so the Inspector can be seen with one
    const u32 FRAME_LIGHT_TOP      = 55;
    const u32 FRAME_LIGHT_MID      = 58;
    const u32 FRAME_LIGHT_END      = 61;
    const u32 FRAME_LIGHT_REMOVE   = 62;   // gone again, so the play picture is unchanged
    const u32 FRAME_PROFILER_SHOT  = 64;   // Profiler tab brought forward
    const u32 FRAME_INSPECTOR_BACK = 65;
    const u32 FRAME_RUNTIME_IDLE   = 66;   // Entities > Runtime while the game is not running
    // With the GPU self-test, a block of debug view pictures runs before Play and another after it.
    const u32 viewBlock            = g_selfTestGpu ? SELFTEST_VIEW_BLOCK_FRAMES : 0;
    const u32 FRAME_VIEWS_EDIT     = 70;
    const u32 FRAME_PLAY           = 70 + viewBlock;
    const u32 FRAME_PLAY_SHOT      = 245 + viewBlock;  // about 3 seconds of play
    const u32 FRAME_PLAY_END       = 248 + viewBlock;  // Inspector scrolled down to the archetype fields
    // The play debug views start after the camera-moved pictures (FRAME_PLAY_END + 2)
    // and finish before the undo test stops the game, so no two steps share a frame.
    const u32 FRAME_VIEWS_PLAY     = FRAME_PLAY_END + 4;
    const u32 FRAME_UNDO_TEST      = FRAME_VIEWS_PLAY + viewBlock;  // Stop, then undo / redo checks (selfTestUndoRedo)
    // Entity data values (selfTestEntityData): set before the Player pictures, read and changed
    // just before the play pictures, checked after Stop, then its own undo part.
    SelfTestDataFrames dataFrames;
    dataFrames.set        = 39;
    dataFrames.picture    = 42;
    dataFrames.liveRead   = FRAME_PLAY_SHOT - 4;
    dataFrames.liveChange = FRAME_PLAY_SHOT - 3;
    dataFrames.liveCheck  = FRAME_PLAY_SHOT - 2;
    dataFrames.afterStop  = FRAME_UNDO_TEST + 1;
    dataFrames.undoStart  = FRAME_UNDO_TEST + 42;
    // The same-camera block replaces the scene with its own, so it runs after
    // every check that needs the Player scene.
    const u32 FRAME_SAME_CAMERA    = dataFrames.undoStart + SELFTEST_DATA_FRAMES;  // selfTestSameCameraBlock
    const u32 FRAME_RESIZE         = FRAME_SAME_CAMERA + SAMECAM_BLOCK_FRAMES;  // optional (selfTestResizeBlock)
    // The camera marker, Inspector layout, material and unsaved-changes blocks run last.
    const u32 FRAME_MARKER_BLOCK   = FRAME_RESIZE + (g_selfTestResize ? SELFTEST_RESIZE_BLOCK_FRAMES : 0);
    const u32 FRAME_INSPECT_BLOCK  = FRAME_MARKER_BLOCK + MARKER_BLOCK_FRAMES;
    const u32 FRAME_MATERIAL_BLOCK = FRAME_INSPECT_BLOCK + INSPECT_BLOCK_FRAMES;
    const u32 FRAME_UNSAVED_BLOCK  = FRAME_MATERIAL_BLOCK + MAT_BLOCK_FRAMES;
    const u32 FRAME_PICKUP_BLOCK   = FRAME_UNSAVED_BLOCK + UNSAVED_BLOCK_FRAMES;   // runs until it says it is done

    if (frame == FRAME_BUILD_SCENE)
    {
        // Start from an empty scene, so a scene the project loaded on start-up
        // does not change the result. In memory only: the self-test never saves.
        entityCount = 0;
        sceneArchetype.arena[0].count = 0;

        addSceneFloor();
        playerEntity = addSceneEntity("Player", "Box", SCENE_COLLIDER_BOX);
        if (playerEntity != NO_ENTITY)
        {
            positions[playerEntity] = {0.0f, 4.0f, 0.0f};
            if (physicsBodyTypes) physicsBodyTypes[playerEntity] = PHYS_BODY_DYNAMIC;
            // Mass is left at 0 on purpose: a dynamic body must still fall (bodyCreate gives it 1 kg).
            if (masses)           masses[playerEntity]           = 0.0f;
            for (u32 a = 0; a < g_archRegistry.count; a++)
            {
                if (strcmp(g_archRegistry.entries[a].name, "Player") == 0)
                    archetypeIDs[playerEntity] = a;
            }
            if (archetypeIDs[playerEntity] == (u32)-1)
                WARN("selftest: the project has no Player archetype, the box stays a plain entity");
            syncSceneArchetypeHashesFromIDs();

            // Select the Player so the Inspector shows a full entity.
            currentInspectorState = ENTITY_VIEW;
            inspectorEntityID     = playerEntity;
        }
        if (g_selfTestGpu && playerEntity != NO_ENTITY)
        {
            selfTestAddGpuLights();
            selfTestAddGpuBoxes();
            inspectorEntityID = playerEntity;   // adding lights selected the last one
        }
        INFO("selftest: scene built, %u entities", entityCount);
    }
    if (g_selfTestGpu && frame == FRAME_BUILD_SCENE + 10)
    {
        selfTestLogGpuLabels();
        selfTestLogRenderTargets();
    }
    // A project that was just opened with its saved scene has nothing to save.
    if (frame == FRAME_BUILD_SCENE - 10)
        selfTestDirtyLog("project open with its saved scene", false);
    if (g_selfTestQuitMode && frame > FRAME_BUILD_SCENE)
    {
        selfTestQuitBlock(frame, playerEntity, outDir);
        return;
    }

    // The Inspector shares a tab strip with other panels. Bring it forward for the pictures.
    if (frame == FRAME_BUILD_SCENE + 1) ImGui::SetWindowFocus("Inspector");

    // Game panel in edit mode: first with no camera in the scene (a message), then
    // from a camera entity placed off to the side. The camera goes again
    // afterwards, so play starts exactly as before.
    const u32 FRAME_GAME_TAB       = 32;
    const u32 FRAME_GAME_NO_CAMERA = 34;
    const u32 FRAME_GAME_ADD_CAM   = 35;
    const u32 FRAME_GAME_EDIT_SHOT = 37;
    const u32 FRAME_GAME_DONE      = 38;
    static u32 selfTestCamEntity = NO_ENTITY;
    if (frame == FRAME_GAME_TAB)       ImGui::SetWindowFocus("Game");
    if (frame == FRAME_GAME_NO_CAMERA) g_selfTestWindowShotName = "selftest_window_game_nocam.bmp";
    if (frame == FRAME_GAME_ADD_CAM)
    {
        // A camera at (6, 4, 6) looking back at the origin: yaw 45, pitch -25 degrees.
        const Vec3 CAMERA_POS = {6.0f, 4.0f, 6.0f};
        selfTestCamEntity = addSceneEntity("Camera", NULL, SCENE_COLLIDER_NONE);
        if (selfTestCamEntity != NO_ENTITY && sceneCameraFlags)
        {
            Vec4 yawQuat   = quatFromAxisAngle(v3Up, radians(45.0f));
            Vec4 pitchQuat = quatFromAxisAngle(v3Right, radians(-25.0f));
            positions[selfTestCamEntity] = CAMERA_POS;
            rotations[selfTestCamEntity] = quatNormalize(quatMul(yawQuat, pitchQuat));
            setSceneCameraEntity(selfTestCamEntity);
        }
        else
        {
            ERROR("selftest: could not add a scene camera entity");
        }
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = playerEntity;
    }
    if (frame == FRAME_GAME_EDIT_SHOT)
    {
        selfTestSaveGameView(outDir, "selftest_game_edit.bmp");
        g_selfTestWindowShotName = "selftest_window_game_edit.bmp";
    }
    if (frame == FRAME_GAME_DONE)
    {
        if (selfTestCamEntity != NO_ENTITY && selfTestCamEntity == entityCount - 1)
            deleteSceneEntity(selfTestCamEntity);
        else if (selfTestCamEntity != NO_ENTITY)
            ERROR("selftest: the camera entity is no longer the last one, it was not removed");
        currentInspectorState = ENTITY_VIEW;
        inspectorEntityID     = playerEntity;
        ImGui::SetWindowFocus("Viewport");
    }

    // Drive the mouse-wheel path of the camera: act as if the pointer is over the
    // Viewport, then scroll. The speed is logged a few frames later (the wheel
    // event is applied on the next frame).
    static f32 speedBeforeWheel = 0.0f;
    g_selfTestForceViewportHover = (frame >= FRAME_WHEEL_SCROLL - 1 && frame <= FRAME_WHEEL_LOG + 4);
    if (frame == FRAME_WHEEL_SCROLL)
    {
        speedBeforeWheel = camMoveSpeed;
        ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
    }
    if (frame == FRAME_WHEEL_LOG)
        INFO("selftest: camera speed %.3f -> %.3f after 2 wheel notches over the Viewport (expected %.3f)",
             speedBeforeWheel, camMoveSpeed, speedBeforeWheel * CAM_SPEED_STEP * CAM_SPEED_STEP);
    if (frame == FRAME_EDIT_SHOT) selfTestSaveViewport(outDir, "selftest_edit.bmp");

    // Inspector pictures: the Player, then a light.
    if (frame == FRAME_PLAYER_TOP)     g_selfTestWindowShotName = "selftest_window_edit.bmp";
    if (frame == FRAME_PLAYER_TOP + 1) selfTestScrollInspector(0.6f);
    if (frame == FRAME_PLAYER_MID)     g_selfTestWindowShotName = "selftest_window_edit_mid.bmp";
    if (frame == FRAME_PLAYER_MID + 1) selfTestScrollInspector(1.0f);
    if (frame == FRAME_PLAYER_END)     g_selfTestWindowShotName = "selftest_window_edit_end.bmp";
    if (frame == FRAME_LIGHT_ADD)
    {
        addSceneLight();
        if (entityCount > 0)
        {
            currentInspectorState = ENTITY_VIEW;
            inspectorEntityID     = entityCount - 1;
        }
        selfTestScrollInspector(0.0f);
    }
    if (frame == FRAME_LIGHT_TOP)      g_selfTestWindowShotName = "selftest_window_light.bmp";
    if (frame == FRAME_LIGHT_TOP + 1)  selfTestScrollInspector(0.5f);
    if (frame == FRAME_LIGHT_MID)      g_selfTestWindowShotName = "selftest_window_light_mid.bmp";
    if (frame == FRAME_LIGHT_MID + 1)  selfTestScrollInspector(1.0f);
    if (frame == FRAME_LIGHT_END)      g_selfTestWindowShotName = "selftest_window_light_end.bmp";
    if (frame == FRAME_LIGHT_REMOVE)
    {
        if (entityCount > 0) deleteSceneEntity(entityCount - 1);
        inspectorEntityID = playerEntity;
        currentInspectorState = ENTITY_VIEW;
        ImGui::SetWindowFocus("Profiler");
    }
    if (frame == FRAME_PROFILER_SHOT) g_selfTestWindowShotName = "selftest_window_profiler.bmp";
    if (frame == FRAME_INSPECTOR_BACK)
    {
        ImGui::SetWindowFocus("Inspector");
        selfTestScrollInspector(0.0f);
    }
    if (frame == FRAME_RUNTIME_IDLE)     g_entitiesTabRequest = ENTITIES_TAB_RUNTIME;
    if (frame == FRAME_RUNTIME_IDLE + 2) g_selfTestWindowShotName = "selftest_window_runtime_idle.bmp";
    if (frame == FRAME_RUNTIME_IDLE + 3) g_entitiesTabRequest = ENTITIES_TAB_SCENE;
    if (g_selfTestGpu) selfTestViewBlock(frame, FRAME_VIEWS_EDIT, "edit", outDir);
    if (frame == FRAME_PLAY)      doBuildAndRun();
    if (frame > FRAME_PLAY && frame % 30 == 0 && playerEntity != NO_ENTITY && playerEntity < entityCount)
    {
        Camera *cam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
        INFO("selftest: frame %u running=%d player scene pos (%.2f, %.2f, %.2f) cam (%.2f, %.2f, %.2f) renderables=%u bodies=%u",
             frame, (int)g_gameRunning,
             positions[playerEntity].x, positions[playerEntity].y, positions[playerEntity].z,
             cam ? cam->pos.x : 0.0f, cam ? cam->pos.y : 0.0f, cam ? cam->pos.z : 0.0f,
             renderables ? renderables->liveCount : 0u, bodies ? bodies->liveCount : 0u);
    }
    // Play starts with the Game tab in front, so this window picture shows it.
    if (frame == FRAME_PLAY_SHOT)
    {
        selfTestSaveViewport(outDir, "selftest_play.bmp");
        selfTestSaveGameView(outDir, "selftest_game_play.bmp");
        g_selfTestWindowShotName = "selftest_window_play.bmp";

        Camera *gameCam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
        Framebuffer *gameFB = &viewportFBs[GAME_FBO_INDEX];
        f32 panelAspect = gameFB->height ? (f32)gameFB->width / (f32)gameFB->height : 0.0f;
        INFO("selftest: Game panel %ux%u (aspect %.3f), game camera aspect %.3f; "
             "Viewport %ux%u (aspect %.3f), editor camera aspect %.3f",
             gameFB->width, gameFB->height, panelAspect, gameCam ? gameCam->aspect : 0.0f,
             viewportWidth, viewportHeight, viewportHeight ? (f32)viewportWidth / (f32)viewportHeight : 0.0f,
             sceneCam.aspect);
    }
    if (frame == FRAME_PLAY_SHOT + 1)
    {
        selfTestScrollInspector(1.0f);
        // Fly the editor camera somewhere else during play: the Viewport must
        // follow it, the Game panel must not.
        selfTestAimEditorCamera({-7.0f, 5.0f, 7.0f}, -45.0f, -27.0f);
    }
    if (frame == FRAME_PLAY_END)      g_selfTestWindowShotName = "selftest_window_play_end.bmp";
    if (frame == FRAME_PLAY_END + 2)
    {
        selfTestSaveViewport(outDir, "selftest_play_cam2.bmp");
        selfTestSaveGameView(outDir, "selftest_game_play_cam2.bmp");
        Camera *gameCam = renderer ? rendererGetCamera(renderer, renderer->activeCamera) : NULL;
        INFO("selftest: editor camera now (%.2f, %.2f, %.2f), game camera (%.2f, %.2f, %.2f)",
             sceneCam.pos.x, sceneCam.pos.y, sceneCam.pos.z,
             gameCam ? gameCam->pos.x : 0.0f, gameCam ? gameCam->pos.y : 0.0f, gameCam ? gameCam->pos.z : 0.0f);
    }
    if (g_selfTestGpu && frame >= FRAME_VIEWS_PLAY) selfTestViewBlock(frame, FRAME_VIEWS_PLAY, "play", outDir);
    if (g_selfTestGpu && frame == FRAME_UNDO_TEST - 1)
    {
        selfTestLogGpuTimes("end");
        selfTestLogRenderTargets();
    }
    selfTestUndoRedo(frame, FRAME_PLAY, FRAME_UNDO_TEST);
    selfTestEntityData(frame, playerEntity, &dataFrames, outDir);
    selfTestSameCameraBlock(frame, FRAME_SAME_CAMERA, outDir);
    selfTestResizeBlock(frame, FRAME_RESIZE, outDir);
    selfTestCameraMarkerBlock(frame, FRAME_MARKER_BLOCK, outDir);
    selfTestInspectorBlock(frame, FRAME_INSPECT_BLOCK);
    selfTestMaterialBlock(frame, FRAME_MATERIAL_BLOCK, outDir);
    selfTestUnsavedBlock(frame, FRAME_UNSAVED_BLOCK);
    selfTestPickupBlock(frame, FRAME_PICKUP_BLOCK, outDir);
    if (frame >= FRAME_PICKUP_BLOCK && g_selfTestPickupDone)
    {
        selfTestSaveLog(outDir);
        exit(0);
    }
}

void drawDockspaceAndPanels()
{
    static b8 dockspaceOpen = true;
    static ImGuiDockNodeFlags dockspace_flags = ImGuiDockNodeFlags_None;
    ImGuiWindowFlags window_flags =
        ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;

    ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                    ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    window_flags |=
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.25f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

    ImGui::Begin("MainDockSpace", &dockspaceOpen, window_flags);
    ImGui::PopStyleVar(3);

    ImGuiID dockspace_id = ImGui::GetID("MainDockSpaceID");

    // Build the default layout when there is no saved one, or when asked to.
    // This must happen before DockSpace() is called for the frame.
    ImGuiDockNode *savedLayout = ImGui::DockBuilderGetNode(dockspace_id);
    if (g_resetLayout || !savedLayout || !savedLayout->IsSplitNode())
    {
        g_resetLayout = false;
        buildDefaultLayout(dockspace_id, viewport->WorkSize);
    }

    dockProfilerIfUnplaced();   // after the layout exists, before any panel is drawn
    dockGameIfUnplaced();
    ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);

    // Main menu bar
    if (ImGui::BeginMenuBar())
    {

        // Scene UI
        if (ImGui::BeginMenu("Scene"))
        {
            if (ImGui::MenuItem("New Scene"))
            {
                // Optionally show a modal to set name/capacity
                showNewSceneModal = true;
            }
            if (ImGui::MenuItem("Save Scene As..."))
            {
                showSaveModal = true;
            }
            if (ImGui::MenuItem("Load Scene..."))
            {
                showLoadModal = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Skybox Settings..."))
            {
                showSkyboxSettings = true;
            }
            ImGui::Separator();
            ImGui::EndMenu();
        }
        changesDrawEditMenu();
        // Everything you can add, in one place.
        if (ImGui::BeginMenu("Create"))
        {
            drawCreateEntityItems();
            ImGui::Separator();
            // The designer is a panel, not a popup, so this just brings it forward.
            if (ImGui::MenuItem("Archetype..."))
                ImGui::SetWindowFocus("Archetypes");
            if (ImGui::MenuItem("Scene..."))
                showNewSceneModal = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View"))
        {
            if (ImGui::MenuItem("Reset Layout"))
                g_resetLayout = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Game", NULL, showGameWindow))
                showGameWindow = !showGameWindow;
            if (ImGui::MenuItem("Profiler", NULL, showProfiler))
            {
                showProfiler = !showProfiler;
            }
            if (ImGui::MenuItem("Scene Files", NULL, showScenesPanel))
            {
                showScenesPanel = !showScenesPanel;
            }
            if (ImGui::MenuItem("Camera Settings", NULL, showCameraSettings))
            {
                showCameraSettings = !showCameraSettings;
            }
            if (ImGui::MenuItem("Draw Colliders", NULL, showColliders))
            {
                showColliders = !showColliders;
            }
            if (ImGui::MenuItem("Colliders In Play Mode", NULL, showGizmosInPlayMode))
            {
                showGizmosInPlayMode = !showGizmosInPlayMode;
            }
            if (ImGui::MenuItem("Draw Lights", NULL, showLightGizmos))
            {
                showLightGizmos = !showLightGizmos;
            }
            if (renderer)
            {
                // The lighting pass draws this instead of the lit frame (see DebugView in druid.h).
                ImGui::Separator();
                int view = (int)renderer->debugView;
                const c8 *viewNames[DEBUG_VIEW_COUNT];
                for (u32 v = 0; v < DEBUG_VIEW_COUNT; v++)
                    viewNames[v] = debugViewName(v);
                ImGui::SetNextItemWidth(170.0f);
                if (ImGui::Combo("Debug view", &view, viewNames, DEBUG_VIEW_COUNT))
                    renderer->debugView = (u32)view;
                ImGui::Separator();
            }
            if (ImGui::MenuItem("Debug", NULL, showDebug))
                showDebug = !showDebug;
            if (ImGui::MenuItem("Resource Manager", NULL, showResourceManager))
                showResourceManager = !showResourceManager;
            if (ImGui::MenuItem("Changes", NULL, showChangesPanel))
                showChangesPanel = !showChangesPanel;
            ImGui::EndMenu();
        }

        // project menu
        if (ImGui::BeginMenu("Project"))
        {
            if (ImGui::MenuItem("Build", "Ctrl+B"))
            {
                consoleShowBuild();
                buildProject(hubProjectDir, g_buildLog, sizeof(g_buildLog));
                consoleAddBuildLog(g_buildLog);
            }
            if (ImGui::MenuItem("Build & Run", "F5"))
            {
                doBuildAndRun();
            }
            if (ImGui::MenuItem("Stop", "Shift+F5", false, g_gameRunning))
            {
                doStopGame();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Regenerate Default Files"))
            {
                if (generateProjectFiles(hubProjectDir))
                    INFO("Regenerated default project files.");
                else
                    ERROR("Failed to regenerate project files.");
            }
            if (ImGui::MenuItem("Update Engine Files"))
            {
                consoleShowBuild();
                b8 updated = updateProject(hubProjectDir, g_buildLog, sizeof(g_buildLog));
                consoleAddBuildLog(g_buildLog);
                if (updated)
                    INFO("Engine files updated in project.");
                else
                    ERROR("Failed to update engine files. See the Build lines above.");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Build Game (Standalone)"))
            {
                consoleShowBuild();
                b8 exported = buildStandalone(hubProjectDir, scenePathBuffer, g_buildLog, sizeof(g_buildLog));
                consoleAddBuildLog(g_buildLog);
                if (exported)
                    INFO("Standalone game built and packaged to export/");
                else
                    ERROR("Failed to build standalone game. See the Build lines above.");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Reload Resources"))
            {
                reloadProjectResources();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Open Project Folder"))
            {
                if (hubProjectDir[0] != '\0')
                {
#ifdef _WIN32
                    c8 normalized[MAX_PATH_LENGTH];
                    strncpy(normalized, hubProjectDir, sizeof(normalized) - 1);
                    normalized[sizeof(normalized) - 1] = '\0';
                    for (u32 i = 0; normalized[i] != '\0'; i++)
                        if (normalized[i] == '\\') normalized[i] = '/';

                    c8 url[MAX_PATH_LENGTH + 16];
                    snprintf(url, sizeof(url), "file:///%s", normalized);
                    if (!SDL_OpenURL(url))
                        ERROR("Failed to open project folder: %s", hubProjectDir);
#elif __APPLE__
                    c8 cmd[1024];
                    snprintf(cmd, sizeof(cmd), "open \"%s\"", hubProjectDir);
                    system(cmd);
#else
                    c8 cmd[1024];
                    snprintf(cmd, sizeof(cmd), "xdg-open \"%s\"", hubProjectDir);
                    system(cmd);
#endif
                }
            }
            ImGui::EndMenu();
        }

        // run/stop buttons
        ImGui::Separator();
        // Soft green for Play, soft red for Stop: clear, but not glaring.
        if (!g_gameRunning)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.56f, 0.80f, 0.58f, 1.0f));
            if (ImGui::MenuItem("  Play (F5)  "))
                doBuildAndRun();
            ImGui::PopStyleColor();
        }
        else
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.90f, 0.52f, 0.50f, 1.0f));
            if (ImGui::MenuItem("  Stop (Shift+F5)  "))
                doStopGame();
            ImGui::PopStyleColor();
            ImGui::TextDisabled("  game is running");
        }

        // The open scene, with a mark when it has changes that are not saved. Called every
        // frame in edit mode, which also keeps the answer from before Play fresh.
        {
            c8 sceneName[128];
            editorSceneDisplayName(sceneName, sizeof(sceneName));
            ImGui::Separator();
            if (changesHasUnsavedChanges())
                ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.30f, 1.0f), "  %s *", sceneName);
            else
                ImGui::TextDisabled("  %s", sceneName);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(changesHasUnsavedChanges() ? "Unsaved changes (Ctrl+S saves)" : "No unsaved changes");
        }

        ImGui::EndMenuBar();
    }

    //--actual docked windows--
    drawViewportWindow();
    drawGameWindow();     // after the Viewport: see drawGameWindow
    drawDebugWindow();
    drawArchetypesWindow();
    drawPrefabsWindow();
    drawScenesPanel();
    drawSceneListWindow();
    drawInspectorWindow();
    drawProfilerWindow();
    drawSkyboxSettingsWindow();
    drawCameraSettingsWindow();
    consoleDraw();
    drawResourceManagerWindow();
    changesDrawPanel();
    checkForResourceChanges();
    focusGameTabIfAsked();    // after every panel: see focusGameTabIfAsked

    // Calculate timestep for physics and game updates
    f32 dt = (f32)(1.0 / (editor->fps > 0.0 ? editor->fps : 60.0));

    // Step the physics world in both edit and game mode (for real-time preview)
    physTick(dt);

    // tick game plugin + ECS systems
    if (g_gameRunning && g_gameDLL.loaded)
    {
        // Game code reads input through the engine; it only gets it while the
        // Game panel has the input (see updateGameInputOwner). Off again below.
        setGameInputBlocked(!g_gameHasInput);
        g_gameDLL.plugin.update(dt);

        // Run ECS system update callbacks on per-system archetypes
        {
        PROFILE_SCOPE("ECS Update");
        for (u32 a = 0; a < g_archRegistry.count && a < MAX_ARCHETYPE_SYSTEMS; a++)
        {
            if (!g_ecsSystemLoaded[a] || !g_ecsSystems[a].update) continue;
            // Runtime-spawn archetypes must tick even with zero scene entities.
            // Prefer explicit buffered flag, but fall back to non-zero poolCapacity
            // in case source metadata parsing missed ARCH_BUFFERED.
            if (g_ecsArchEntityCount[a] > 0
                || FLAG_CHECK(g_ecsArchetypes[a].flags, ARCH_BUFFERED)
                || g_ecsArchetypes[a].poolCapacity > 0)
                g_ecsSystems[a].update(&g_ecsArchetypes[a], dt);
        }
        } // PROFILE_SCOPE("ECS Update")
        setGameInputBlocked(false);

        // Sync ECS-updated data (position, rotation, …) back to the scene
        // archetype so the editor renderer draws entities correctly.
        syncEcsToScene();
    }

    ImGui::End(); // MainDockSpace

    editorSelfTestTick();

    // --- Scene menu modals ---
    // The file name is typed into its own buffer, not scenePathBuffer: that one holds the
    // open scene's path (Ctrl+S and the quit dialog save to it), and must only change
    // when a save has worked.
    static c8 saveAsName[128] = "";
    static c8 saveAsError[256] = "";
    if (showSaveModal)
    {
        ImGui::OpenPopup("Save Scene As");
        showSaveModal = false;
        saveAsError[0] = '\0';
        if (scenePathBuffer[0] == '\0')
            snprintf(saveAsName, sizeof(saveAsName), "scene");
        else
            editorSceneDisplayName(saveAsName, sizeof(saveAsName));
    }
    if (ImGui::BeginPopupModal("Save Scene As", NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::Text("Saves to: %s/scenes/", hubProjectDir);
        ImGui::InputText("Filename", saveAsName, sizeof(saveAsName));
        if (saveAsError[0] != '\0')
            ImGui::TextColored(ImVec4(0.95f, 0.40f, 0.40f, 1.0f), "%s", saveAsError);
        if (ImGui::Button("Save"))
        {
            // Strip .drsc if the user already typed it
            c8 cleanName[128];
            snprintf(cleanName, sizeof(cleanName), "%s", saveAsName);
            u32 nameLen = (u32)strlen(cleanName);
            if (nameLen > 5 && strcmp(cleanName + nameLen - 5, ".drsc") == 0)
                cleanName[nameLen - 5] = '\0';

            // The name becomes a file inside <project>/scenes/: no folders, no drive letters.
            b8 nameOk = (cleanName[0] != '\0') && !strpbrk(cleanName, "/\\:");
            if (!nameOk)
            {
                snprintf(saveAsError, sizeof(saveAsError), "Use a plain file name: no folders, slashes or colons.");
            }
            else
            {
                c8 fullPath[MAX_PATH_LENGTH];
                snprintf(fullPath, sizeof(fullPath), "%s/scenes/%s.drsc", hubProjectDir, cleanName);
                if (saveSceneForUser(fullPath, saveAsError, sizeof(saveAsError)))
                {
                    snprintf(scenePathBuffer, sizeof(scenePathBuffer), "%s", fullPath);
                    saveAsError[0] = '\0';
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    if (showLoadModal)
    {
        // Scan for .drsc files when opening the modal
        ImGui::OpenPopup("Load Scene");
        showLoadModal = false;
    }
    if (ImGui::BeginPopupModal("Load Scene", NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        // Scan scenes directory for .drsc files
        static c8 **sceneFiles = nullptr;
        static u32 sceneFileCount = 0;
        static b8 needsScan = true;

        if (needsScan)
        {
            // Free previous scan
            if (sceneFiles)
            {
                for (u32 i = 0; i < sceneFileCount; i++)
                    free(sceneFiles[i]);
                free(sceneFiles);
                sceneFiles = nullptr;
            }
            sceneFileCount = 0;

            c8 scenesDir[512];
            snprintf(scenesDir, sizeof(scenesDir), "%s/scenes", hubProjectDir);

            u32 totalFiles = 0;
            c8 **allFiles = listFilesInDirectory(scenesDir, &totalFiles);

            // Filter for .drsc extension
            if (allFiles && totalFiles > 0)
            {
                sceneFiles = (c8 **)malloc(sizeof(c8 *) * totalFiles);
                for (u32 i = 0; i < totalFiles; i++)
                {
                    u32 len = (u32)strlen(allFiles[i]);
                    if (len > 5 && strcmp(allFiles[i] + len - 5, ".drsc") == 0)
                    {
                        sceneFiles[sceneFileCount] = allFiles[i];
                        sceneFileCount++;
                    }
                    else
                    {
                        free(allFiles[i]);
                    }
                }
                free(allFiles);
            }
            needsScan = false;
        }

        ImGui::Text("Available Scenes:");
        ImGui::Separator();
        if (sceneFileCount == 0)
        {
            ImGui::TextDisabled("No .drsc files found in scenes/");
        }
        else
        {
            for (u32 i = 0; i < sceneFileCount; i++)
            {
                // Show just the filename
                const c8 *name = sceneFiles[i];
                const c8 *slash = strrchr(name, '/');
                if (!slash) slash = strrchr(name, '\\');
                const c8 *display = slash ? slash + 1 : name;

                if (ImGui::Selectable(display))
                {
                    strncpy(scenePathBuffer, sceneFiles[i], sizeof(scenePathBuffer) - 1);
                    scenePathBuffer[sizeof(scenePathBuffer) - 1] = '\0';
                }
            }
        }
        ImGui::Separator();
        ImGui::InputText("Path", scenePathBuffer, sizeof(scenePathBuffer));
        if (ImGui::Button("Load"))
        {
            editorLoadSceneFile(scenePathBuffer);
            needsScan = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { needsScan = true; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    if (showNewSceneModal)
    {
        ImGui::OpenPopup("New Scene");
        showNewSceneModal = false;
    }
    if (ImGui::BeginPopupModal("New Scene", NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        static i32 newCapacity = 128;
        ImGui::InputInt("Initial Capacity", &newCapacity);
        if (newCapacity < 1) newCapacity = 1;
        if (ImGui::Button("Create"))
        {
            createBlankScene((u32)newCapacity);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    // Last, so every edit made this frame (panels, modals, self-test) is seen.
    changesFrameEnd();
}


