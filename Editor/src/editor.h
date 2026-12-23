#pragma once

#include <SDL3/SDL.h>
#include <GL/glew.h>
#include <imgui.h>
#include <druid.h>
#include "project_builder.h"
#define MAX_CONSOLE_LINE_LENGTH 256
#define DRUID_PROFILE 1 // Set to 1 to enable profiling, 0 to disable

// Forward declarations and global variables shared across the Editor
extern Application* editor;

// SceneEntity archetype (defined in editor.cpp)
extern FieldInfo SceneEntity_fields[];
extern StructLayout SceneEntity;

// Shared rendering globals for the viewport - Multi-FBO system
#define MAX_FBOS 5
#define ID_FBO_INDEX 4  // Last FBO slot for ID picking
#define GAME_FBO_INDEX 1          // Game panel: the scene picture (sized to the Game panel)
#define GAME_DISPLAY_FBO_INDEX 2  // Game panel: that picture after post-processing
extern Framebuffer viewportFBs[MAX_FBOS];
extern Framebuffer finalDisplayFB;
extern u32 viewportWidth;
extern u32 viewportHeight;
extern u32 activeFBO;

// Screen quad for FBO rendering
extern Mesh* screenQuadMesh;

// Skybox resources
extern Mesh* skyboxMesh;
extern u32 cubeMapTexture;
extern u32 skyboxShader;
extern u32 skyboxViewLoc;
extern u32 skyboxProjLoc;

// Scene camera accessible from multiple files
extern Camera sceneCam;
extern u32 g_editorCamSlot; // renderer camera slot
extern b8 *sceneCameraFlags;
extern i32 entitySize;
extern u32 entitySizeCache;
extern u32 entityCount;
extern Archetype sceneArchetype;

extern b8* isActive;
extern Vec3* positions;
extern Vec4* rotations;
extern Vec3* scales;
extern c8* names;
extern u32 *modelIDs;
extern u32 *shaderHandles;
extern u32 *entityMaterialIDs;
extern u32 *archetypeIDs;
extern u64 *archetypeHashes;
extern u32 *ecsSlotIDs;
extern c8  *entityTags;
extern u32 *physicsBodyTypes;
extern f32 *masses;
extern u32 *colliderShapes;
extern f32 *sphereRadii;
extern f32 *colliderHalfXs;
extern f32 *colliderHalfYs;
extern f32 *colliderHalfZs;
extern f32 *colliderOffsetXs;
extern f32 *colliderOffsetYs;
extern f32 *colliderOffsetZs;
// Each entity's data values for its archetype's own fields: SCENE_FIELD_VALUES_SIZE bytes
// per entity (format in druid.h). NULL when the scene has no such field.
extern u8  *entityFieldValues;
extern b8  *isLight;
extern u32 *lightTypes;
extern f32 *lightRanges;
extern f32 *lightColorRs;
extern f32 *lightColorGs;
extern f32 *lightColorBs;
extern f32 *lightIntensities;
extern f32 *lightDirXs;
extern f32 *lightDirYs;
extern f32 *lightDirZs;
extern f32 *lightInnerCones;
extern f32 *lightOuterCones;
extern Mesh* cubeMesh;
extern Material* materials;

extern f32 yaw;
extern f32 currentPitch;

// Editor camera fly speed, in units per second. Each mouse-wheel notch over the
// Viewport multiplies it (see cameraSpeedFromWheel), so one notch feels the same
// in a tiny scene and in a huge one. The default crosses the 20 unit default
// floor in a couple of seconds.
static const f32 CAM_SPEED_DEFAULT = 8.0f;
static const f32 CAM_SPEED_MIN     = 0.05f;
static const f32 CAM_SPEED_MAX     = 500.0f;
static const f32 CAM_SPEED_STEP    = 1.25f;   // speed multiplier per wheel notch
extern f32 camMoveSpeed;
void cameraSpeedFromWheel(f32 wheelNotches);

extern b8 canMoveViewPort;
extern b8 g_gameHasInput;   // play mode: the game gets keyboard + mouse this frame (Game panel)
extern b8 g_runtimeFreeView;
extern b8 manipulateTransform;
extern u32 shader;
extern f32 viewportWidthPixels;
extern f32 viewportHeightPixels;
extern f32 viewportOffsetX;
extern f32 viewportOffsetY;

extern ImVec2 g_viewportScreenPos;
extern ImVec2 g_viewportSize;

extern Mesh* cubeMesh;
extern u32 arrowShader;
extern u32 colourLocation;
extern u32 fboShader;
extern u32 deferredLightingShader;
extern b8 canMoveAxis;
extern b8 showSkyboxSettings;
extern b8 showColliders;
extern b8 showLightGizmos;
extern b8 showGizmosInPlayMode;
// The Viewport camera's lens (Settings > Viewport Camera).
extern f32 g_editorFov;    // degrees
extern f32 g_editorNear;
extern f32 g_editorFar;
extern Vec3 manipulateAxis;

extern c8 scenePathBuffer[512];


extern MaterialUniforms materialUniforms;
typedef enum{
    MANIPULATE_POSITION = 0,
    MANIPULATE_ROTATION = 1,
    MANIPULATE_SCALE = 2,
    MANIPULATE_MAX = 3
}ManipulateTransformState;

enum InspectorState{
    EMPTY_VIEW = -1,
    ENTITY_VIEW = 0,  //view entities component data
    SKYBOX_VIEW = 1,  //view skybox settings
    MAX_STATE
};
extern InspectorState currentInspectorState; 
extern u32 inspectorEntityID;

extern ManipulateTransformState manipulateState;
// Application lifecycle hooks implemented for the Editor
void editorProcessInput(void* appData);
void init();
void update(f32 dt);
void render(f32 dt);
void destroy();

// Project build & game DLL management (implemented in editor.cpp)
void doBuildAndRun();
void doStopGame();
void resetRuntimeFreeViewState();

// Snap sceneCam to the first active Player entity (eye-height adjusted).
// Returns true when a Player entity was found.
b8 snapRuntimeFreeViewToPlayerEntity();

// Editsor UI drawing entry point (panels, dockspace, etc.)
void drawDockspaceAndPanels();

// Rebind the global field pointers after the archetype changes
void rebindArchetypeFields();

// Migrate a loaded scene archetype to the current SceneEntity layout if it
// has fewer fields (e.g. old scenes missing archetypeID). Safe to call even
// when no migration is needed.
void migrateSceneArchetypeIfNeeded();

// Scan the project src/ for archetype system files and populate the editor
// registry. Should be called once after a project is opened.
void scanProjectArchetypes(const c8 *projectDir);

// Stable-archetype mapping helpers:
// - hashes are persisted with the scene
// - IDs are rebuilt from hashes after registry changes/load
void syncSceneArchetypeHashesFromIDs();
void remapSceneArchetypeIDsFromHashes();

// Sync the editor camera from the designated scene-camera entity, if present.
void applySceneCameraEntityToSceneCam();
// Puts the editor camera at its start position, above the origin looking slightly down.
void resetEditorCamera();

// Release material registry GPU resources (preview FBO, GBuffer, sphere mesh).
void shutdownMaterialRegistry();

// Build/reset the shader source-path tracking table from resDir.
// Call once after the initial readResources() on project open.
void buildShaderSourceTable(const c8 *resDir);

// Reload all project resources (new assets + force-recompile all shaders).
void reloadProjectResources();

// The open scene's material texture names (SceneData.texRefs) live for the whole session.
// Adopt: call where a loaded scene's materials are copied into resources->materialBuffer;
// takes sd's texRefs and frees the previous scene's.
// Lend: call on a SceneData about to be saved, so slots whose texture is not loaded keep their name.
void editorAdoptSceneTexRefs(SceneData *sd);
void editorLendSceneTexRefs(SceneData *sd);

// Load a scene file into the editor, replacing the current scene (Load Scene).
void editorLoadSceneFile(const c8 *filePath);

// Save the open scene to the file it came from (Ctrl+S, "Save & Exit"). Returns false
// and fills `why` (one plain sentence) when it did not save: no file yet, the game is
// running, or the write failed. On success the scene counts as saved (changesMarkSaved).
b8 editorSaveCurrentScene(c8 *why, u32 whySize);

// What the window close button does (main.cpp): exits at once when the scene has no
// unsaved changes, otherwise opens the "Save before exiting?" dialog. The self-test
// calls it to drive the same path.
void editorRequestQuit(void);

// The open scene's file name without folder or extension, or "Untitled" for a new
// scene that has no file yet. For the menu bar and the quit dialog.
void editorSceneDisplayName(c8 *out, u32 outSize);

// Refresh the Inspector's rotation boxes from the selected entity's rotation,
// after something other than the Inspector changed it (undo, redo).
void editorRefreshInspectorRotation(void);

// Load the project skybox if present, otherwise fall back to defaults.
void loadPreferredSkybox();


// Multi-FBO system functions
void initMultiFBOs();
void destroyMultiFBOs();
void renderFBOToScreen(u32 fboIndex, u32 shaderProgram);

void modelThumbsClear();

// Self-test only: called from destroy(), writes the log so a run that ended by quitting keeps it all.
void editorSelfTestFinish(void);

// Self-test only: saves the whole window after ImGui has drawn it, if the
// self-test asked for a picture this frame. Call right after RenderDrawData.
void editorSelfTestCaptureWindow(void);
