#include "changes.h"

#include "editor.h"
#include "hub.h"
#include "project_builder.h"
#include "druidmeta.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

b8 showChangesPanel      = false;   // View > Changes; hidden until asked for
b8 g_changesSelfTestBusy = false;

static UndoHistory  g_undo;
static MetaProject  g_meta;
static MetaSettings g_settings;
static b8  g_settingsUsable  = false;   // loaded cleanly (or absent): safe to write back
static b8  g_projectOpened   = false;
static b8  g_wasGameRunning  = false;
static u64 g_lastSettingsSaveMs = 0;

// Settings keys in .druidmeta/editor.settings.
static const c8 *KEY_CAMERA_SPEED = "camera_speed";
static const c8 *KEY_LAST_SCENE   = "last_scene";

// The camera speed changes with every mouse-wheel notch, so writes are spaced out.
static const u64 SETTINGS_SAVE_INTERVAL_MS = 1000;

static const ImVec4 COLOUR_ADDED    = ImVec4(0.45f, 0.80f, 0.45f, 1.0f);
static const ImVec4 COLOUR_MODIFIED = ImVec4(0.90f, 0.78f, 0.40f, 1.0f);
static const ImVec4 COLOUR_REMOVED  = ImVec4(0.90f, 0.45f, 0.45f, 1.0f);
static const ImVec4 COLOUR_ERROR    = ImVec4(0.95f, 0.40f, 0.40f, 1.0f);

//---------------------------------------------------------------------------------------------------------------------
// The live scene

static b8 sceneReady(void)
{
    if (!sceneArchetype.layout || !sceneArchetype.arena || sceneArchetype.arenaCount == 0) return false;
    return getArchetypeFields(&sceneArchetype, 0) != NULL;
}

UndoScene changesLiveScene(void)
{
    UndoScene scene;
    memset(&scene, 0, sizeof(scene));
    if (!sceneReady()) return scene;

    scene.layout = sceneArchetype.layout;
    scene.fields = getArchetypeFields(&sceneArchetype, 0);
    // The editor keeps every entity in the first chunk, so that chunk's rows are the real limit.
    scene.capacity = sceneArchetype.capacity;
    if (sceneArchetype.arena[0].entityCount < scene.capacity) scene.capacity = sceneArchetype.arena[0].entityCount;
    scene.entityCount    = entityCount;
    scene.selectedEntity = inspectorEntityID;
    scene.inspectorState = (i32)currentInspectorState;
    return scene;
}

const UndoHistory *changesHistory(void)
{
    return &g_undo;
}

// Puts what an undo / redo restored back into the editor globals and fixes
// everything derived from the scene data.
static void applyRestoredScene(const UndoScene *scene)
{
    entityCount = scene->entityCount;
    sceneArchetype.arena[0].count = entityCount;
    if (entityCount > 0 && sceneArchetype.activeChunkCount == 0)
        sceneArchetype.activeChunkCount = 1;

    inspectorEntityID     = scene->selectedEntity;
    currentInspectorState = (InspectorState)scene->inspectorState;
    if (currentInspectorState != ENTITY_VIEW) manipulateTransform = false;

    // Snapshots store each entity's archetype by name hash. The archetype list
    // may have changed since, so the index is looked up again from the hash.
    remapSceneArchetypeIDsFromHashes();
    syncSceneArchetypeHashesFromIDs();
    editorRefreshInspectorRotation();
}

// Is the user in the middle of an edit? Then the scene is not compared yet.
static b8 editInProgress(void)
{
    return ImGui::IsAnyItemActive() || canMoveAxis || g_changesSelfTestBusy;
}

// Records a pending change, if any. Hashes are brought up to date first, so
// each snapshot can put archetype assignments back by name.
static b8 recordPendingChange(void)
{
    UndoScene scene = changesLiveScene();
    if (!scene.layout) return false;
    syncSceneArchetypeHashesFromIDs();
    return undoRecordIfChanged(&g_undo, &scene);
}

//---------------------------------------------------------------------------------------------------------------------
// Undo / redo actions

static b8 undoAllowed(void)
{
    if (g_gameRunning)
    {
        INFO("Undo and redo are off while the game runs");
        return false;
    }
    return sceneReady();
}

b8 changesJump(i32 steps)
{
    if (steps == 0 || !undoAllowed()) return false;

    // An edit made this frame must become its own entry before stepping, or
    // the step would throw it away. The entry indices then no longer match
    // what was clicked, so stop here and let the user click again.
    if (recordPendingChange())
    {
        INFO("Changes: recorded a pending edit first; choose the entry again");
        return false;
    }

    UndoScene scene = changesLiveScene();
    b8 ok = undoJump(&g_undo, &scene, steps);
    // Even a partial jump moved some steps, so the editor must follow.
    applyRestoredScene(&scene);
    return ok;
}

b8 changesUndo(void)
{
    if (!undoAllowed()) return false;
    recordPendingChange();   // a just-finished edit is what gets undone
    if (g_undo.historyCount == 0) return false;

    UndoScene scene = changesLiveScene();
    if (!undoStepBack(&g_undo, &scene)) return false;
    applyRestoredScene(&scene);
    INFO("Undo: %s", g_undo.redo[g_undo.redoCount - 1].label);
    return true;
}

b8 changesRedo(void)
{
    if (!undoAllowed()) return false;
    if (recordPendingChange()) return false;   // a new change clears the redo buffer
    if (g_undo.redoCount == 0) return false;

    UndoScene scene = changesLiveScene();
    if (!undoStepForward(&g_undo, &scene)) return false;
    applyRestoredScene(&scene);
    INFO("Redo: %s", g_undo.history[g_undo.historyCount - 1].label);
    return true;
}

//---------------------------------------------------------------------------------------------------------------------
// Unsaved changes

// The scene as last saved or loaded: entity snapshot plus the material list.
static UndoSnapshot g_savedScene;
static Material    *g_savedMaterials     = NULL;
static u32          g_savedMaterialCount = 0;
static b8           g_savedValid         = false;   // false: nothing remembered, so ask to be safe
static b8           g_dirtyBeforePlay    = false;   // last answer while the game was not running

static void freeSavedState(void)
{
    undoSnapshotFree(&g_savedScene);
    free(g_savedMaterials);
    g_savedMaterials     = NULL;
    g_savedMaterialCount = 0;
    g_savedValid         = false;
}

void changesMarkSaved(void)
{
    freeSavedState();
    UndoScene scene = changesLiveScene();
    if (!scene.layout) return;   // no scene: nothing can be unsaved

    if (!undoSnapshotTake(&g_savedScene, &scene)) return;   // ERROR logged; stays "unknown", so quit asks

    u32 count = resources ? resources->materialUsed : 0;
    if (count > 0)
    {
        g_savedMaterials = (Material *)malloc(sizeof(Material) * count);
        if (!g_savedMaterials)
        {
            ERROR("changes: out of memory remembering %u materials; unsaved changes cannot be told apart, so the editor will always ask before quitting", count);
            undoSnapshotFree(&g_savedScene);
            return;
        }
        memcpy(g_savedMaterials, resources->materialBuffer, sizeof(Material) * count);
    }
    g_savedMaterialCount = count;
    g_savedValid         = true;
    g_dirtyBeforePlay    = false;
}

static b8 materialsDifferFromSaved(void)
{
    u32 count = resources ? resources->materialUsed : 0;
    if (count != g_savedMaterialCount) return true;
    if (count == 0) return false;
    return memcmp(g_savedMaterials, resources->materialBuffer, sizeof(Material) * count) != 0;
}

b8 changesHasUnsavedChanges(void)
{
    if (g_gameRunning) return g_dirtyBeforePlay;

    UndoScene scene = changesLiveScene();
    if (!scene.layout)
    {
        g_dirtyBeforePlay = false;
        return false;
    }
    if (!g_savedValid)
    {
        g_dirtyBeforePlay = true;
        return true;
    }
    g_dirtyBeforePlay = undoSceneDiffers(&g_savedScene, &scene) || materialsDifferFromSaved();
    return g_dirtyBeforePlay;
}

void changesSceneReplaced(void)
{
    UndoScene scene = changesLiveScene();
    if (!scene.layout)
    {
        undoFree(&g_undo);   // no scene: nothing to undo
        freeSavedState();
        return;
    }
    syncSceneArchetypeHashesFromIDs();
    undoReset(&g_undo, &scene);
    changesMarkSaved();      // a new or loaded scene starts out matching its file (or empty)
}

//---------------------------------------------------------------------------------------------------------------------
// Editor settings

// Case-insensitive on Windows, where the drive letter and folders may differ in case.
static b8 samePathPrefix(const c8 *path, const c8 *prefix, size_t len)
{
    for (size_t i = 0; i < len; i++)
    {
        c8 a = path[i];
        c8 b = prefix[i];
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
#ifdef _WIN32
        if (a >= 'A' && a <= 'Z') a = (c8)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (c8)(b - 'A' + 'a');
#endif
        if (a != b) return false;
    }
    return true;
}

// The open scene as a project-relative path ("scenes/level.drsc"), or false if
// it is not a saved scene file inside the project.
static b8 currentSceneRelativePath(c8 *out, u32 outSize)
{
    size_t rootLen = strlen(hubProjectDir);
    if (rootLen == 0 || scenePathBuffer[0] == '\0') return false;
    if (strlen(scenePathBuffer) <= rootLen + 1) return false;
    if (!samePathPrefix(scenePathBuffer, hubProjectDir, rootLen)) return false;
    c8 separator = scenePathBuffer[rootLen];
    if (separator != '/' && separator != '\\') return false;

    snprintf(out, outSize, "%s", scenePathBuffer + rootLen + 1);
    for (c8 *p = out; *p != '\0'; p++)
    {
        if (*p == '\\') *p = '/';
    }
    return metaPathIsSafe(out) && metaKindOfPath(out) == META_KIND_SCENE;
}

static void applyCameraSpeedSetting(void)
{
    const c8 *text = metaSettingsGet(&g_settings, KEY_CAMERA_SPEED);
    if (!text) return;

    c8 *end = NULL;
    f32 speed = strtof(text, &end);
    b8 parsed = (end != text && *end == '\0');
    if (!parsed || !(speed >= CAM_SPEED_MIN && speed <= CAM_SPEED_MAX))
    {
        WARN("editor.settings: %s = '%s' is not a number from %.2f to %.0f, ignored",
             KEY_CAMERA_SPEED, text, CAM_SPEED_MIN, CAM_SPEED_MAX);
        return;
    }
    camMoveSpeed = speed;
}

static void applyLastSceneSetting(void)
{
    const c8 *rel = metaSettingsGet(&g_settings, KEY_LAST_SCENE);
    if (!rel) return;

    // The path comes from a file: only a scene inside the project is accepted.
    if (!metaPathIsSafe(rel) || metaKindOfPath(rel) != META_KIND_SCENE)
    {
        WARN("editor.settings: %s = '%.80s' is not a scene path inside the project, ignored", KEY_LAST_SCENE, rel);
        return;
    }
    c8 fullPath[MAX_PATH_LENGTH];
    snprintf(fullPath, sizeof(fullPath), "%s/%s", hubProjectDir, rel);
    if (!fileExists(fullPath))
    {
        WARN("editor.settings: last scene %s no longer exists, ignored", rel);
        return;
    }

    c8 openRel[MAX_PATH_LENGTH];
    if (currentSceneRelativePath(openRel, sizeof(openRel)) && strcmp(openRel, rel) == 0) return;   // already open
    editorLoadSceneFile(fullPath);
}

// Set when changesSettingSet changed a value that is not on disk yet.
static b8 g_extraSettingsChanged = false;

const c8 *changesSettingGet(const c8 *key)
{
    if (!g_settingsUsable) return NULL;
    return metaSettingsGet(&g_settings, key);
}

void changesSettingSet(const c8 *key, const c8 *value)
{
    if (!g_settingsUsable) return;
    const c8 *saved = metaSettingsGet(&g_settings, key);
    if (saved && strcmp(saved, value) == 0) return;
    if (metaSettingsSet(&g_settings, key, value)) g_extraSettingsChanged = true;
}

// Writes the settings when they changed, at most once per interval unless forced.
static void saveSettingsIfChanged(b8 force)
{
    if (!g_projectOpened || !g_settingsUsable) return;

    u64 now = SDL_GetTicks();
    if (!force && now - g_lastSettingsSaveMs < SETTINGS_SAVE_INTERVAL_MS) return;

    b8 changed = g_extraSettingsChanged;
    g_extraSettingsChanged = false;
    c8 speedText[32];
    snprintf(speedText, sizeof(speedText), "%.3f", camMoveSpeed);
    const c8 *savedSpeed = metaSettingsGet(&g_settings, KEY_CAMERA_SPEED);
    if (!savedSpeed || strcmp(savedSpeed, speedText) != 0)
    {
        metaSettingsSet(&g_settings, KEY_CAMERA_SPEED, speedText);
        changed = true;
    }

    c8 sceneRel[MAX_PATH_LENGTH];
    if (currentSceneRelativePath(sceneRel, sizeof(sceneRel)))
    {
        const c8 *savedScene = metaSettingsGet(&g_settings, KEY_LAST_SCENE);
        if (!savedScene || strcmp(savedScene, sceneRel) != 0)
        {
            metaSettingsSet(&g_settings, KEY_LAST_SCENE, sceneRel);
            changed = true;
        }
    }

    g_lastSettingsSaveMs = now;
    if (!changed) return;
    if (!metaSettingsSave(hubProjectDir, &g_settings))
        g_settingsUsable = false;   // ERROR logged; stop retrying every second
}

//---------------------------------------------------------------------------------------------------------------------
// Hooks

static void logFileChanges(void)
{
    u32 counts[3] = {0, 0, 0};
    for (size_t i = 0; i < g_meta.changes.size(); i++) counts[g_meta.changes[i].type]++;
    INFO("druidmeta: %u project files changed since last seen (%u added, %u modified, %u removed)",
         (u32)g_meta.changes.size(), counts[META_ADDED], counts[META_MODIFIED], counts[META_REMOVED]);
}

void changesProjectOpened(void)
{
    if (hubProjectDir[0] == '\0')
    {
        ERROR("changes: no project folder, .druidmeta not read");
        return;
    }
    g_projectOpened = true;

    // Settings first: the last scene decides what the history starts from.
    g_settingsUsable = metaSettingsLoad(hubProjectDir, &g_settings);
    if (g_settingsUsable)
    {
        applyCameraSpeedSetting();
        applyLastSceneSetting();
    }

    if (metaOpenProject(&g_meta, hubProjectDir)) logFileChanges();

    changesSceneReplaced();
}

void changesShutdown(void)
{
    saveSettingsIfChanged(true);
    undoFree(&g_undo);
    freeSavedState();
}

void changesFrameEnd(void)
{
    saveSettingsIfChanged(false);
    if (!sceneReady()) return;

    if (g_gameRunning)
    {
        g_wasGameRunning = true;
        return;
    }
    if (g_wasGameRunning)
    {
        // Stop just put the pre-play scene back. That is not a user change:
        // take it as the current state and keep the history.
        g_wasGameRunning = false;
        UndoScene scene = changesLiveScene();
        syncSceneArchetypeHashesFromIDs();
        undoRebase(&g_undo, &scene);
        return;
    }

    if (editInProgress()) return;
    recordPendingChange();

    // Text boxes have their own Ctrl+Z; leave those keys to them while typing.
    if (ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) changesUndo();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)) changesRedo();
}

//---------------------------------------------------------------------------------------------------------------------
// UI

void changesDrawEditMenu(void)
{
    if (!ImGui::BeginMenu("Edit")) return;

    b8 canUndo = !g_gameRunning && g_undo.historyCount > 0;
    b8 canRedo = !g_gameRunning && g_undo.redoCount > 0;

    c8 undoText[UNDO_LABEL_SIZE + 16];
    c8 redoText[UNDO_LABEL_SIZE + 16];
    snprintf(undoText, sizeof(undoText), "Undo");
    snprintf(redoText, sizeof(redoText), "Redo");
    if (canUndo) snprintf(undoText, sizeof(undoText), "Undo %s", g_undo.history[g_undo.historyCount - 1].label);
    if (canRedo) snprintf(redoText, sizeof(redoText), "Redo %s", g_undo.redo[g_undo.redoCount - 1].label);

    if (ImGui::MenuItem(undoText, "Ctrl+Z", false, canUndo)) changesUndo();
    if (ImGui::MenuItem(redoText, "Ctrl+Y", false, canRedo)) changesRedo();
    ImGui::Separator();
    if (ImGui::MenuItem("Changes", NULL, showChangesPanel)) showChangesPanel = !showChangesPanel;
    ImGui::EndMenu();
}

// Newest at the top: the redo entries (dimmed), the current state, then older
// states. Each row is "the scene after this change"; clicking one goes there.
static void drawHistoryList(void)
{
    i32 jump = 0;
    b8 running = g_gameRunning;

    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    for (u32 j = 0; j < g_undo.redoCount; j++)
    {
        ImGui::PushID((int)(1000 + j));
        if (ImGui::Selectable(g_undo.redo[j].label, false) && !running)
            jump = (i32)(g_undo.redoCount - j);
        ImGui::PopID();
    }
    ImGui::PopStyleColor();

    for (u32 k = 0; k < g_undo.historyCount; k++)
    {
        u32 i = g_undo.historyCount - 1 - k;   // newest first
        b8 isCurrent = (k == 0);
        c8 row[UNDO_LABEL_SIZE + 16];
        snprintf(row, sizeof(row), "%s%s", isCurrent ? "> " : "", g_undo.history[i].label);
        ImGui::PushID((int)(2000 + i));
        if (ImGui::Selectable(row, isCurrent) && !running && !isCurrent)
            jump = -(i32)k;
        ImGui::PopID();
    }

    // The oldest state still kept: the scene before the oldest entry.
    b8 atStart = (g_undo.historyCount == 0);
    const c8 *startLabel = (g_undo.historyCount == UNDO_MAX_ENTRIES) ? "(oldest kept state)" : "(start)";
    c8 startRow[48];
    snprintf(startRow, sizeof(startRow), "%s%s", atStart ? "> " : "", startLabel);
    ImGui::PushID(3000);
    if (ImGui::Selectable(startRow, atStart) && !running && !atStart)
        jump = -(i32)g_undo.historyCount;
    ImGui::PopID();

    if (jump != 0) changesJump(jump);
}

static void drawSceneHistorySection(void)
{
    if (!ImGui::CollapsingHeader("Scene history", ImGuiTreeNodeFlags_DefaultOpen)) return;

    b8 running = g_gameRunning;
    ImGui::BeginDisabled(running || g_undo.historyCount == 0);
    if (ImGui::Button("Undo")) changesUndo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(running || g_undo.redoCount == 0);
    if (ImGui::Button("Redo")) changesRedo();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%u/%u kept, %u to redo, %.1f KB in memory (not saved)",
                        g_undo.historyCount, UNDO_MAX_ENTRIES, g_undo.redoCount,
                        (f64)undoMemoryBytes(&g_undo) / 1024.0);
    if (running) ImGui::TextDisabled("Undo is off while the game runs.");

    drawHistoryList();
}

static void drawFileChange(const MetaChange *change)
{
    const c8 *mark = "+";
    ImVec4 colour = COLOUR_ADDED;
    if (change->type == META_MODIFIED) { mark = "~"; colour = COLOUR_MODIFIED; }
    if (change->type == META_REMOVED)  { mark = "-"; colour = COLOUR_REMOVED; }
    ImGui::TextColored(colour, "%s", mark);
    ImGui::SameLine();
    ImGui::TextUnformatted(change->path);
}

static void drawProjectFilesSection(void)
{
    if (!ImGui::CollapsingHeader("Project files", ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (ImGui::Button("Rescan") && metaRescan(&g_meta)) logFileChanges();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Compare the project files with the last time they were marked as seen.");
    ImGui::SameLine();
    if (ImGui::Button("Mark all as seen") && metaMarkAllSeen(&g_meta))
        INFO("druidmeta: all project files marked as seen");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Record the files as they are now; the list below empties.");

    if (!g_meta.open)
    {
        ImGui::TextDisabled("No project open.");
        return;
    }
    if (g_meta.status == META_MANIFEST_BAD)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, COLOUR_ERROR);
        ImGui::TextWrapped(".druidmeta/%s could not be read (see Output). Mark all as seen writes a new one.",
                           META_MANIFEST_NAME);
        ImGui::PopStyleColor();
        return;
    }
    if (g_meta.changes.empty())
    {
        ImGui::TextDisabled("No file changes since last marked as seen.");
        return;
    }

    // Grouped by kind; inside each kind: added, modified, removed.
    for (u32 kind = 0; kind < META_KIND_COUNT; kind++)
    {
        u32 count = 0;
        for (size_t i = 0; i < g_meta.changes.size(); i++)
        {
            if (g_meta.changes[i].kind == (MetaFileKind)kind) count++;
        }
        if (count == 0) continue;

        c8 heading[48];
        snprintf(heading, sizeof(heading), "%s (%u)", metaKindName((MetaFileKind)kind), count);
        ImGui::SeparatorText(heading);
        for (u32 type = META_ADDED; type <= META_REMOVED; type++)
        {
            for (size_t i = 0; i < g_meta.changes.size(); i++)
            {
                const MetaChange *change = &g_meta.changes[i];
                if (change->kind == (MetaFileKind)kind && change->type == (MetaChangeType)type)
                    drawFileChange(change);
            }
        }
    }
}

void changesDrawPanel(void)
{
    if (!showChangesPanel) return;
    if (ImGui::Begin("Changes", &showChangesPanel))
    {
        drawSceneHistorySection();
        ImGui::Spacing();
        drawProjectFilesSection();
    }
    ImGui::End();
}
