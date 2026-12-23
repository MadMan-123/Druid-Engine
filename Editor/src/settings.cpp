#include "settings.h"
#include "editor.h"
#include "changes.h"
#include "hub.h"
#include "project_builder.h"
#include <SDL3/SDL_process.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

//---------------------------------------------------------------------------------------------------------------------
// Values

// ---- shared with the built game: <project>/project.settings ----
// Read with the engine's projectSettingsRead (src/systems/runtime.c); keep the keys written
// by projectSettingsSave below equal to the ones it knows.
static const c8 *PROJECT_SETTINGS_FILE = "project.settings";
static const i32 WINDOW_SIDE_MIN       = 320;      // pixels
static const i32 WINDOW_SIDE_MAX       = 16384;    // pixels
static const i32 DEFAULT_WINDOW_WIDTH  = 1280;     // what the generated main.cpp asks for
static const i32 DEFAULT_WINDOW_HEIGHT = 720;

typedef struct
{
    i32  windowWidth;
    i32  windowHeight;
    bool fullscreen;
    bool vsync;
    bool forwardPipeline;    // false = deferred
    c8   windowTitle[128];   // empty = the title main.cpp gives
} GameSettings;

static GameSettings g_project;
static b8 g_projectChanged = false;    // edited in the window, not written yet

// ---- per user: .druidmeta/editor.settings ----
static const c8 *KEY_CAMERA_FOV        = "camera_fov";
static const c8 *KEY_CAMERA_NEAR       = "camera_near";
static const c8 *KEY_CAMERA_FAR        = "camera_far";
static const c8 *KEY_EDITOR_VSYNC      = "editor_vsync";
static const c8 *KEY_SHOW_COLLIDERS    = "show_colliders";
static const c8 *KEY_SHOW_LIGHTS       = "show_lights";
static const c8 *KEY_COLLIDERS_IN_PLAY = "colliders_in_play";
static const c8 *KEY_GAME_TAB_SHAPE    = "game_tab_target_shape";
static const c8 *KEY_CODE_EDITOR       = "code_editor";

static const f32 FOV_MIN  = 10.0f,  FOV_MAX  = 170.0f,    FOV_DEFAULT  = 70.0f;     // degrees
static const f32 NEAR_MIN = 0.001f, NEAR_MAX = 10.0f,     NEAR_DEFAULT = 0.1f;
static const f32 FAR_MIN  = 10.0f,  FAR_MAX  = 100000.0f, FAR_DEFAULT  = 1000.0f;

static bool g_editorVsync  = false;   // off: the editor has always run uncapped
static bool g_gameTabShape = true;    // the Game tab copies the game window's shape

// Code editors "Connect" can write files for. Only VS Code has a generator so far.
enum CodeEditor
{
    CODE_EDITOR_VSCODE = 0,
    CODE_EDITOR_VISUAL_STUDIO,
    CODE_EDITOR_JETBRAINS,
    CODE_EDITOR_NEOVIM,
    CODE_EDITOR_COUNT
};
static const c8 *CODE_EDITOR_KEYS[CODE_EDITOR_COUNT]  = { "vscode", "visual_studio", "jetbrains", "neovim" };
static const c8 *CODE_EDITOR_NAMES[CODE_EDITOR_COUNT] = { "VS Code", "Visual Studio", "JetBrains (CLion, Rider)", "Neovim" };
static const b8  CODE_EDITOR_READY[CODE_EDITOR_COUNT] = { true, false, false, false };
static i32 g_codeEditor = CODE_EDITOR_VSCODE;

// ---- the window ----
enum SettingsTab
{
    SETTINGS_TAB_NONE = -1,
    SETTINGS_TAB_RENDER = 0,
    SETTINGS_TAB_VIEWPORT,
    SETTINGS_TAB_PROJECT,
    SETTINGS_TAB_CODE_EDITOR
};
static bool g_showWindow   = false;
static i32  g_tabRequest   = SETTINGS_TAB_NONE;   // tab to bring forward on the next frame
static c8   g_startupScene[256] = "";             // shown on the Project tab
static c8   g_connectResult[512] = "";            // what the last Connect did

//---------------------------------------------------------------------------------------------------------------------
// project.settings

static void projectSettingsDefaults(GameSettings *ps)
{
    memset(ps, 0, sizeof(*ps));
    ps->windowWidth  = DEFAULT_WINDOW_WIDTH;
    ps->windowHeight = DEFAULT_WINDOW_HEIGHT;
    ps->vsync        = true;
}

// Removes spaces, tabs and line ends from both ends. Returns the new start.
static c8 *trimText(c8 *text)
{
    while (*text == ' ' || *text == '\t') text++;
    c8 *end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;
    *end = '\0';
    return text;
}

static void projectSettingsLoad(void)
{
    projectSettingsDefaults(&g_project);

    ProjectSettings saved = projectSettingsRead(hubProjectDir);
    if (!saved.found) return;   // a project without the file uses the defaults

    if (saved.windowWidth > 0)  g_project.windowWidth  = saved.windowWidth;
    if (saved.windowHeight > 0) g_project.windowHeight = saved.windowHeight;
    g_project.fullscreen      = saved.fullscreen;
    g_project.vsync           = saved.vsync;
    g_project.forwardPipeline = saved.forwardPipeline;
    snprintf(g_project.windowTitle, sizeof(g_project.windowTitle), "%s", saved.windowTitle);
}

// ponytail: the whole file is rewritten from the values the editor knows, so a key
// added by hand is lost. Keep unknown lines if games start adding their own keys.
static void projectSettingsSave(void)
{
    c8 text[1024];
    i32 length = snprintf(text, sizeof(text),
        "# Druid project settings. Written by the editor (Settings menu); the built game reads it at start.\n"
        "window_width = %d\n"
        "window_height = %d\n"
        "fullscreen = %d\n"
        "vsync = %d\n"
        "pipeline = %s\n"
        "window_title = %s\n",
        g_project.windowWidth, g_project.windowHeight,
        g_project.fullscreen ? 1 : 0, g_project.vsync ? 1 : 0,
        g_project.forwardPipeline ? "forward" : "deferred",
        g_project.windowTitle);
    if (length <= 0 || length >= (i32)sizeof(text))
    {
        ERROR("Settings: project.settings text did not fit, nothing was written");
        return;
    }

    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", hubProjectDir, PROJECT_SETTINGS_FILE);
    if (!writeFile(path, (const u8 *)text, (u32)length))
        ERROR("Settings: could not write %s", path);
}

//---------------------------------------------------------------------------------------------------------------------
// Per-user values

// Reads a number in [lo, hi] from editor.settings. Missing: *out is left alone. Bad: WARN.
static void readEditorFloat(const c8 *key, f32 lo, f32 hi, f32 *out)
{
    const c8 *text = changesSettingGet(key);
    if (!text) return;
    c8 *end = NULL;
    f32 value = strtof(text, &end);
    if (end == text || *end != '\0' || !(value >= lo && value <= hi))
    {
        WARN("editor.settings: %s = '%.40s' is not a number from %g to %g, ignored", key, text, lo, hi);
        return;
    }
    *out = value;
}

// Reads "0" or "1" from editor.settings. Missing: *out is left alone. Bad: WARN.
static void readEditorFlag(const c8 *key, bool *out)
{
    const c8 *text = changesSettingGet(key);
    if (!text) return;
    if (strcmp(text, "1") == 0)      *out = true;
    else if (strcmp(text, "0") == 0) *out = false;
    else WARN("editor.settings: %s = '%.40s' is not 0 or 1, ignored", key, text);
}

static void storeEditorFloat(const c8 *key, f32 value)
{
    c8 text[32];
    snprintf(text, sizeof(text), "%.4f", value);
    changesSettingSet(key, text);
}

static void storeEditorValues(void)
{
    // In play mode the lens is the game camera's, not the user's choice. Skip it then.
    if (!g_gameRunning)
    {
        storeEditorFloat(KEY_CAMERA_FOV,  g_editorFov);
        storeEditorFloat(KEY_CAMERA_NEAR, g_editorNear);
        storeEditorFloat(KEY_CAMERA_FAR,  g_editorFar);
    }
    changesSettingSet(KEY_EDITOR_VSYNC,      g_editorVsync        ? "1" : "0");
    changesSettingSet(KEY_SHOW_COLLIDERS,    showColliders        ? "1" : "0");
    changesSettingSet(KEY_SHOW_LIGHTS,       showLightGizmos      ? "1" : "0");
    changesSettingSet(KEY_COLLIDERS_IN_PLAY, showGizmosInPlayMode ? "1" : "0");
    changesSettingSet(KEY_GAME_TAB_SHAPE,    g_gameTabShape       ? "1" : "0");
    changesSettingSet(KEY_CODE_EDITOR,       CODE_EDITOR_KEYS[g_codeEditor]);
}

static void loadEditorValues(void)
{
    readEditorFloat(KEY_CAMERA_FOV,  FOV_MIN,  FOV_MAX,  &g_editorFov);
    readEditorFloat(KEY_CAMERA_NEAR, NEAR_MIN, NEAR_MAX, &g_editorNear);
    readEditorFloat(KEY_CAMERA_FAR,  FAR_MIN,  FAR_MAX,  &g_editorFar);
    readEditorFlag(KEY_EDITOR_VSYNC, &g_editorVsync);
    readEditorFlag(KEY_GAME_TAB_SHAPE, &g_gameTabShape);

    // The editor keeps these three as b8; read each through a bool.
    bool colliders = showColliders, lights = showLightGizmos, inPlay = showGizmosInPlayMode;
    readEditorFlag(KEY_SHOW_COLLIDERS,    &colliders);
    readEditorFlag(KEY_SHOW_LIGHTS,       &lights);
    readEditorFlag(KEY_COLLIDERS_IN_PLAY, &inPlay);
    showColliders        = colliders;
    showLightGizmos      = lights;
    showGizmosInPlayMode = inPlay;

    const c8 *codeEditor = changesSettingGet(KEY_CODE_EDITOR);
    for (i32 i = 0; codeEditor && i < CODE_EDITOR_COUNT; i++)
    {
        if (strcmp(codeEditor, CODE_EDITOR_KEYS[i]) == 0 && CODE_EDITOR_READY[i]) g_codeEditor = i;
    }
}

//---------------------------------------------------------------------------------------------------------------------
// Connect to code editor

// The folder that holds the compiler the project was configured with (g++, and next to
// it clangd and cmake), with forward slashes. Empty when the project was never built
// or the path cannot go into a JSON string; the code editor then looks on PATH.
static std::string toolchainFolder(void)
{
    c8 cachePath[MAX_PATH_LENGTH];
    snprintf(cachePath, sizeof(cachePath), "%s/build/CMakeCache.txt", hubProjectDir);
    FILE *f = fopen(cachePath, "rb");
    if (!f) return "";

    const c8 *KEY = "CMAKE_CXX_COMPILER:";
    std::string folder;
    c8 line[1024];
    while (fgets(line, sizeof(line), f))
    {
        if (strncmp(line, KEY, strlen(KEY)) != 0) continue;
        c8 *equals = strchr(line, '=');
        if (!equals) break;
        folder = trimText(equals + 1);
        break;
    }
    fclose(f);

    for (size_t i = 0; i < folder.size(); i++)
    {
        if (folder[i] == '\\') folder[i] = '/';
        // These would break out of the JSON string the path is written into.
        if (folder[i] == '"' || (unsigned char)folder[i] < 0x20) return "";
    }
    size_t lastSlash = folder.rfind('/');
    if (lastSlash == std::string::npos) return "";
    return folder.substr(0, lastSlash);
}

// "<folder>/<name>.exe" or "<folder>/<name>" when that file exists, else the bare name (found on PATH).
static std::string toolPath(const std::string &folder, const c8 *name)
{
    if (folder.empty()) return name;
    std::string withExe = folder + "/" + name + ".exe";
    if (fileExists(withExe.c_str())) return withExe;
    std::string plain = folder + "/" + name;
    if (fileExists(plain.c_str())) return plain;
    return name;
}

static b8 readTextFile(const c8 *path, std::string *out)
{
    out->clear();
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    c8 chunk[4096];
    size_t got = 0;
    while ((got = fread(chunk, 1, sizeof(chunk), f)) > 0) out->append(chunk, got);
    fclose(f);
    return true;
}

// Writes one generated file into the project. Same text already there: nothing to do.
// Different text there: the old file is copied to <name>.bak first, so a hand-made
// setup is never lost.
static b8 writeConnectFile(const c8 *relPath, const std::string &text, u32 *written, u32 *backedUp)
{
    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", hubProjectDir, relPath);

    std::string existing;
    if (readTextFile(path, &existing))
    {
        if (existing == text) return true;

        c8 backupPath[MAX_PATH_LENGTH + 8];
        snprintf(backupPath, sizeof(backupPath), "%s.bak", path);
        if (!platformFileCopy(path, backupPath))
        {
            ERROR("Connect: could not back up %s, so it was left alone", relPath);
            return false;
        }
        (*backedUp)++;
    }
    if (!writeFile(path, (const u8 *)text.c_str(), (u32)text.size()))
    {
        ERROR("Connect: could not write %s", relPath);
        return false;
    }
    (*written)++;
    return true;
}

// VS Code: code completion comes from the clangd extension, which reads
// build/compile_commands.json (CMake writes it on every build). Microsoft's own
// C++ engine is turned off so the two do not both underline the same code.
static b8 connectVSCode(void)
{
    std::string folder   = toolchainFolder();
    std::string compiler = toolPath(folder, "g++");
    std::string clangd   = toolPath(folder, "clangd");
    std::string cmake    = toolPath(folder, "cmake");
    // clangd asks the real compiler where its own headers are; it only trusts compilers on this list.
    std::string queryDriver = folder.empty() ? "**/g++*" : folder + "/*";
    std::string buildPath   = folder.empty() ? "${env:PATH}" : folder + ";${env:PATH}";

    std::string properties =
        "{\n"
        "    \"version\": 4,\n"
        "    \"configurations\": [\n"
        "        {\n"
        "            \"name\": \"Druid game\",\n"
        "            \"compileCommands\": \"${workspaceFolder}/build/compile_commands.json\",\n"
        "            \"compilerPath\": \"" + compiler + "\",\n"
        "            \"intelliSenseMode\": \"windows-gcc-x64\",\n"
        "            \"cStandard\": \"c11\",\n"
        "            \"cppStandard\": \"c++23\",\n"
        "            \"includePath\": [\n"
        "                \"${workspaceFolder}/src\",\n"
        "                \"${workspaceFolder}/deps/include\",\n"
        "                \"${workspaceFolder}/deps/include/GL\",\n"
        "                \"${workspaceFolder}/deps/include/SDL3\"\n"
        "            ],\n"
        "            \"defines\": [\n"
        "                \"DRUID_SYSTEM_EXPORT\",\n"
        "                \"GAME_EXPORT\"\n"
        "            ]\n"
        "        }\n"
        "    ]\n"
        "}\n";

    std::string settings =
        "{\n"
        "    \"files.associations\": {\n"
        "        \"druid.h\": \"c\",\n"
        "        \"druid.hpp\": \"cpp\",\n"
        "        \"*.gen.c\": \"c\"\n"
        "    },\n"
        "    \"clangd.path\": \"" + clangd + "\",\n"
        "    \"clangd.arguments\": [\n"
        "        \"--query-driver=" + queryDriver + "\",\n"
        "        \"--header-insertion=never\",\n"
        "        \"--background-index\"\n"
        "    ],\n"
        "    \"files.exclude\": {\n"
        "        \"build\": true,\n"
        "        \".cache\": true\n"
        "    },\n"
        "    \"search.exclude\": {\n"
        "        \"deps\": true\n"
        "    },\n"
        "    \"C_Cpp.intelliSenseEngine\": \"disabled\",\n"
        "    \"editor.quickSuggestions\": {\n"
        "        \"other\": \"on\",\n"
        "        \"comments\": \"off\",\n"
        "        \"strings\": \"off\"\n"
        "    },\n"
        "    \"editor.suggestOnTriggerCharacters\": true,\n"
        "    \"editor.inlineSuggest.suppressSuggestions\": false,\n"
        "    \"editor.parameterHints.enabled\": true,\n"
        "    \"editor.wordBasedSuggestions\": \"off\"\n"
        "}\n";

    std::string tasks =
        "{\n"
        "    \"version\": \"2.0.0\",\n"
        "    \"tasks\": [\n"
        "        {\n"
        "            \"label\": \"Build game\",\n"
        "            \"type\": \"shell\",\n"
        "            \"command\": \"" + cmake + "\",\n"
        "            \"args\": [\"--build\", \"build\"],\n"
        "            \"options\": {\n"
        "                \"cwd\": \"${workspaceFolder}\",\n"
        "                \"env\": { \"PATH\": \"" + buildPath + "\" }\n"
        "            },\n"
        "            \"problemMatcher\": [\"$gcc\"],\n"
        "            \"group\": { \"kind\": \"build\", \"isDefault\": true }\n"
        "        }\n"
        "    ]\n"
        "}\n";

    // VS Code offers to install what this file names when the folder is opened.
    std::string extensions =
        "{\n"
        "    \"recommendations\": [\n"
        "        \"llvm-vs-code-extensions.vscode-clangd\"\n"
        "    ]\n"
        "}\n";

    c8 vscodeDir[MAX_PATH_LENGTH];
    snprintf(vscodeDir, sizeof(vscodeDir), "%s/.vscode", hubProjectDir);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(vscodeDir), ec);
    if (ec)
    {
        ERROR("Connect: could not create %s", vscodeDir);
        return false;
    }

    u32 written = 0, backedUp = 0;
    b8 ok = true;
    ok = writeConnectFile(".vscode/c_cpp_properties.json", properties, &written, &backedUp) && ok;
    ok = writeConnectFile(".vscode/settings.json",         settings,   &written, &backedUp) && ok;
    ok = writeConnectFile(".vscode/tasks.json",            tasks,      &written, &backedUp) && ok;
    ok = writeConnectFile(".vscode/extensions.json",       extensions, &written, &backedUp) && ok;

    // .clangd removes a GCC-only flag clangd does not know. Only added when missing: it may be hand-edited.
    c8 clangdConfig[MAX_PATH_LENGTH];
    snprintf(clangdConfig, sizeof(clangdConfig), "%s/.clangd", hubProjectDir);
    if (!fileExists(clangdConfig))
    {
        if (writeClangdConfig(hubProjectDir)) written++;
        else { ERROR("Connect: could not write .clangd"); ok = false; }
    }

    snprintf(g_connectResult, sizeof(g_connectResult),
             "%s  %u files written, %u old files kept as .bak.%s",
             ok ? "Connected." : "Some files failed, see the Output panel.",
             written, backedUp,
             (written == 0 && ok) ? " (Already up to date.)" : "");
    INFO("Connect to VS Code: %s", g_connectResult);
    return ok;
}

// Starts VS Code on the project folder. Does not wait for it.
static void openInVSCode(void)
{
    // The folder goes onto a command line. Refuse the characters cmd.exe would act on.
    if (hubProjectDir[0] == '\0' || strpbrk(hubProjectDir, "\"&|<>^%") != NULL)
    {
        ERROR("Open in VS Code: the project path has a character that cannot go on a command line");
        return;
    }
#ifdef _WIN32
    // 'code' is a .cmd file on Windows, and only cmd.exe can start one.
    const c8 *args[] = { "cmd.exe", "/c", "code", hubProjectDir, NULL };
#else
    const c8 *args[] = { "code", hubProjectDir, NULL };
#endif
    SDL_Process *process = SDL_CreateProcess(args, false);
    if (!process)
    {
        ERROR("Open in VS Code: could not start 'code' (%s). Is VS Code installed and on PATH?", SDL_GetError());
        return;
    }
    SDL_DestroyProcess(process);   // frees our handle only; VS Code keeps running
    INFO("Opened %s in VS Code", hubProjectDir);
}

//---------------------------------------------------------------------------------------------------------------------
// Hooks

void settingsProjectOpened(void)
{
    loadEditorValues();
    projectSettingsLoad();
    setVSync(g_editorVsync ? 1 : 0);
}

void settingsShutdown(void)
{
    if (hubProjectDir[0] == '\0') return;
    if (g_projectChanged) projectSettingsSave();
    storeEditorValues();
}

f32 settingsGameTabAspect(void)
{
    // The self-test compares the Game tab with the Viewport pixel for pixel, so both must fill their panels.
    static const b8 selfTest = (getenv("DRUID_EDITOR_SELFTEST") != NULL);
    if (selfTest || !g_gameTabShape || g_project.windowHeight <= 0) return 0.0f;
    return (f32)g_project.windowWidth / (f32)g_project.windowHeight;
}

static void readStartupSceneName(void)
{
    g_startupScene[0] = '\0';
    c8 path[MAX_PATH_LENGTH];
    snprintf(path, sizeof(path), "%s/startup_scene.txt", hubProjectDir);
    std::string text;
    if (!readTextFile(path, &text)) return;
    snprintf(g_startupScene, sizeof(g_startupScene), "%s", text.c_str());
    trimText(g_startupScene);
}

static void openWindowOnTab(i32 tab)
{
    g_showWindow = true;
    g_tabRequest = tab;
    readStartupSceneName();
}

void settingsDrawMenu(void)
{
    if (!ImGui::BeginMenu("Settings")) return;
    if (ImGui::MenuItem("Render..."))          openWindowOnTab(SETTINGS_TAB_RENDER);
    if (ImGui::MenuItem("Viewport Camera...")) openWindowOnTab(SETTINGS_TAB_VIEWPORT);
    if (ImGui::MenuItem("Project..."))         openWindowOnTab(SETTINGS_TAB_PROJECT);
    ImGui::Separator();
    if (ImGui::MenuItem("Connect to Code Editor...")) openWindowOnTab(SETTINGS_TAB_CODE_EDITOR);
    if (ImGui::MenuItem("Open Project in VS Code"))   openInVSCode();
    ImGui::EndMenu();
}

//---------------------------------------------------------------------------------------------------------------------
// The window

// A grey note that wraps at the window edge instead of being cut off.
static void noteText(const c8 *text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// Begins one tab. Brings it forward when the menu asked for it.
static bool beginSettingsTab(const c8 *label, i32 tab)
{
    ImGuiTabItemFlags flags = (g_tabRequest == tab) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
    return ImGui::BeginTabItem(label, NULL, flags);
}

static void drawRenderTab(void)
{
    ImGui::SeparatorText("Game window");

    typedef struct { const c8 *label; i32 width; i32 height; } SizePreset;
    static const SizePreset PRESETS[] = {
        { "1280 x 720   (HD)",      1280, 720  },
        { "1600 x 900",             1600, 900  },
        { "1920 x 1080  (Full HD)", 1920, 1080 },
        { "2560 x 1440  (QHD)",     2560, 1440 },
        { "3840 x 2160  (4K)",      3840, 2160 },
    };
    const u32 PRESET_COUNT = sizeof(PRESETS) / sizeof(PRESETS[0]);

    const c8 *currentLabel = "Custom";
    for (u32 i = 0; i < PRESET_COUNT; i++)
    {
        if (PRESETS[i].width == g_project.windowWidth && PRESETS[i].height == g_project.windowHeight)
            currentLabel = PRESETS[i].label;
    }
    if (ImGui::BeginCombo("Target resolution", currentLabel))
    {
        for (u32 i = 0; i < PRESET_COUNT; i++)
        {
            if (!ImGui::Selectable(PRESETS[i].label)) continue;
            g_project.windowWidth  = PRESETS[i].width;
            g_project.windowHeight = PRESETS[i].height;
            g_projectChanged = true;
        }
        ImGui::EndCombo();
    }

    i32 size[2] = { g_project.windowWidth, g_project.windowHeight };
    if (ImGui::InputInt2("Width, height", size))
    {
        for (u32 i = 0; i < 2; i++)
        {
            if (size[i] < WINDOW_SIDE_MIN) size[i] = WINDOW_SIDE_MIN;
            if (size[i] > WINDOW_SIDE_MAX) size[i] = WINDOW_SIDE_MAX;
        }
        g_project.windowWidth  = size[0];
        g_project.windowHeight = size[1];
        g_projectChanged = true;
    }
    if (ImGui::Checkbox("Fullscreen", &g_project.fullscreen)) g_projectChanged = true;
    if (ImGui::Checkbox("VSync in the game", &g_project.vsync)) g_projectChanged = true;
    ImGui::Checkbox("Game tab uses this shape", &g_gameTabShape);
    ImGui::SetItemTooltip("The Game tab's picture gets the same width-to-height\nshape as the game window, with bars beside it.");

    ImGui::SeparatorText("Pipeline");
    i32 pipeline = g_project.forwardPipeline ? 1 : 0;
    if (ImGui::Combo("Pipeline", &pipeline, "Deferred (lit, many lights)\0Forward (unlit, uses res/shader.vert + .frag)\0"))
    {
        g_project.forwardPipeline = (pipeline == 1);
        g_projectChanged = true;
    }
    noteText("For the built game only. The editor's Viewport and Game tab always draw deferred.");

    ImGui::Spacing();
    noteText("Anti-aliasing and HDR are not in the renderer yet,\nso there is nothing to switch here for them.");
    ImGui::Spacing();
    noteText("Saved in project.settings. The built game reads it when it starts.");
}

static void drawViewportTab(void)
{
    ImGui::SeparatorText("Lens");
    ImGui::SliderFloat("FOV",       &g_editorFov,  FOV_MIN,  FOV_MAX,  "%.1f deg");
    ImGui::SliderFloat("Near Clip", &g_editorNear, NEAR_MIN, NEAR_MAX, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Far Clip",  &g_editorFar,  FAR_MIN,  FAR_MAX,  "%.0f", ImGuiSliderFlags_Logarithmic);

    ImGui::SeparatorText("Movement");
    ImGui::SliderFloat("Move Speed", &camMoveSpeed, CAM_SPEED_MIN, CAM_SPEED_MAX, "%.2f",
                       ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    noteText("(Scroll the mouse wheel over the Viewport to adjust)");

    if (ImGui::Button("Reset to defaults"))
    {
        g_editorFov  = FOV_DEFAULT;
        g_editorNear = NEAR_DEFAULT;
        g_editorFar  = FAR_DEFAULT;
        camMoveSpeed = CAM_SPEED_DEFAULT;
    }

    ImGui::SeparatorText("Editor");
    if (ImGui::Checkbox("VSync in the editor", &g_editorVsync))
        setVSync(g_editorVsync ? 1 : 0);
    ImGui::SetItemTooltip("On: the editor draws once per screen refresh, so the GPU runs cooler.\nOff: as fast as it can, which is what the Profiler numbers want.");

    // The editor keeps these as b8; ImGui wants bool.
    bool colliders = showColliders, lights = showLightGizmos, inPlay = showGizmosInPlayMode;
    if (ImGui::Checkbox("Draw colliders", &colliders))         showColliders = colliders;
    if (ImGui::Checkbox("Draw lights", &lights))               showLightGizmos = lights;
    if (ImGui::Checkbox("Colliders in play mode", &inPlay))    showGizmosInPlayMode = inPlay;

    ImGui::Spacing();
    noteText("Saved per user in .druidmeta/editor.settings.");
}

static void drawProjectTab(void)
{
    ImGui::SeparatorText("Project");
    ImGui::TextWrapped("Folder: %s", hubProjectDir);

    if (ImGui::InputTextWithHint("Window title", "(the title main.cpp gives)",
                                 g_project.windowTitle, sizeof(g_project.windowTitle)))
        g_projectChanged = true;

    ImGui::SeparatorText("Startup scene");
    ImGui::Text("%s", g_startupScene[0] != '\0' ? g_startupScene : "(none set: the first scene found is used)");
    noteText("Change it in the Scene Files panel: pick a scene, then Set as Startup.");
}

static void drawCodeEditorTab(void)
{
    ImGui::SeparatorText("Code editor");
    if (ImGui::BeginCombo("Editor", CODE_EDITOR_NAMES[g_codeEditor]))
    {
        for (i32 i = 0; i < CODE_EDITOR_COUNT; i++)
        {
            c8 label[64];
            snprintf(label, sizeof(label), "%s%s", CODE_EDITOR_NAMES[i], CODE_EDITOR_READY[i] ? "" : "  (later)");
            ImGuiSelectableFlags flags = CODE_EDITOR_READY[i] ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled;
            if (ImGui::Selectable(label, g_codeEditor == i, flags)) g_codeEditor = i;
        }
        ImGui::EndCombo();
    }

    ImGui::TextWrapped("Connect writes the files VS Code needs to complete and check your game code: "
                       ".vscode/settings.json, c_cpp_properties.json, tasks.json, extensions.json, and .clangd if it is missing.");
    ImGui::TextWrapped("A file that is already there with other text is kept as <name>.bak first.");

    c8 compileCommands[MAX_PATH_LENGTH];
    snprintf(compileCommands, sizeof(compileCommands), "%s/build/compile_commands.json", hubProjectDir);
    if (!fileExists(compileCommands))
    {
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.30f, 1.0f),
                           "Build the project once (Ctrl+B) first, then Connect.\n"
                           "The build writes the list of include paths the code editor reads,\n"
                           "and tells Connect where your compiler is.");
    }

    ImGui::Spacing();
    if (ImGui::Button("Connect")) connectVSCode();
    ImGui::SameLine();
    if (ImGui::Button("Open Project in VS Code")) openInVSCode();

    if (g_connectResult[0] != '\0') ImGui::TextWrapped("%s", g_connectResult);
    ImGui::Spacing();
    noteText("VS Code needs the clangd extension. It offers to install it\nwhen you open the folder after Connect.");
}

void settingsDrawWindow(void)
{
    // Every frame, window open or not: the View menu and the mouse wheel change these too.
    // It only marks what really changed; changes.cpp writes the file about once a second.
    // Not while something is held: a slider drag would be written at every step.
    if (!ImGui::IsAnyItemActive()) storeEditorValues();

    if (!g_showWindow) return;

    ImGui::SetNextWindowSize(ImVec2(460, 440), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Settings", &g_showWindow) && ImGui::BeginTabBar("SettingsTabs"))
    {
        if (beginSettingsTab("Render", SETTINGS_TAB_RENDER))               { drawRenderTab();     ImGui::EndTabItem(); }
        if (beginSettingsTab("Viewport Camera", SETTINGS_TAB_VIEWPORT))    { drawViewportTab();   ImGui::EndTabItem(); }
        if (beginSettingsTab("Project", SETTINGS_TAB_PROJECT))             { drawProjectTab();    ImGui::EndTabItem(); }
        if (beginSettingsTab("Code Editor", SETTINGS_TAB_CODE_EDITOR))     { drawCodeEditorTab(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
        g_tabRequest = SETTINGS_TAB_NONE;
    }
    ImGui::End();

    // Write once the mouse or keyboard has let go, not on every step of a drag or key press.
    if (g_projectChanged && !ImGui::IsAnyItemActive())
    {
        g_projectChanged = false;
        projectSettingsSave();
    }
}
