#include "hub.h"
#include "project_builder.h"
#include "../deps/imgui/imgui.h"
#include "../deps/imgui/imgui_impl_opengl3.h"
#include "../deps/imgui/imgui_impl_sdl3.h"

Application *hubApplication = NULL;
c8 hubProjectDir[MAX_PATH_LENGTH] = "";
b8   hubProjectSelected             = false;

// Config file written next to the editor binary
static const c8 *HUB_CONFIG = "../projects.conf";

// Required subdirs for a valid Druid project
static const c8 *REQUIRED_DIRS[]  = { "src", "res", "bin", "scenes" };
static const u32   REQUIRED_DIR_COUNT = 4;

#define MAX_SAVED_PROJECTS 64
static c8  savedProjects[MAX_SAVED_PROJECTS][MAX_PATH_LENGTH];
static i32 savedCount          = 0;
static i32 selectedProjectIdx  = -1;

static c8  statusMsg[MAX_PATH_LENGTH] = "";
static f32   statusTimer                = 0.0f;

static void setStatus(const c8 *msg)
{
    strncpy(statusMsg, msg, sizeof(statusMsg) - 1);
    statusMsg[sizeof(statusMsg) - 1] = '\0';
    statusTimer = 4.0f;
}

// Returns pointer to the last path component (the project folder name).
static const c8 *pathBasename(const c8 *path)
{
    const c8 *s = strrchr(path, '/');
    const c8 *b = strrchr(path, '\\');
    const c8 *sep = s > b ? s : b;
    return sep ? sep + 1 : path;
}

static b8 isValidProject(const c8 *path)
{
    if (!dirExists(path))
        return false;
    c8 sub[MAX_PATH_LENGTH];
    for (u32 i = 0; i < REQUIRED_DIR_COUNT; i++)
    {
        snprintf(sub, sizeof(sub), "%s/%s", path, REQUIRED_DIRS[i]);
        if (!dirExists(sub))
            return false;
    }
    return true;
}

static b8 scaffoldProject(const c8 *path)
{
    c8 sub[MAX_PATH_LENGTH];
    for (u32 i = 0; i < REQUIRED_DIR_COUNT; i++)
    {
        snprintf(sub, sizeof(sub), "%s/%s", path, REQUIRED_DIRS[i]);
        if (!createDir(sub))
            return false;
    }
    // also create deps
    snprintf(sub, sizeof(sub), "%s/deps", path);
    createDir(sub);
    return true;
}


static void saveConfig()
{
    c8 buf[MAX_SAVED_PROJECTS * MAX_PATH_LENGTH];
    u32 offset = 0;
    for (i32 i = 0; i < savedCount; i++)
    {
        u32 len = (u32)strlen((c8 *)savedProjects[i]);
        if (offset + len + 1 >= sizeof(buf))
            break;
        memcpy(buf + offset, savedProjects[i], len);
        offset += len;
        buf[offset++] = '\n';
    }
    writeFile(HUB_CONFIG, (const u8 *)buf , offset);
}

static void loadConfig()
{
    savedCount = 0;
    if (!fileExists(HUB_CONFIG))
        return;

    FileData *fd = loadFile(HUB_CONFIG);
    if (!fd)
        return;

    c8 *cursor = (c8 *)fd->data;
    c8 *end    = cursor + fd->size;
    while (cursor < end && savedCount < MAX_SAVED_PROJECTS)
    {
        c8 *nl = cursor;
        while (nl < end && *nl != '\n' && *nl != '\r')
            nl++;

        u32 len = (u32)(nl - cursor);
        if (len > 0 && len < MAX_PATH_LENGTH)
        {
            memcpy(savedProjects[savedCount], cursor, len);
            savedProjects[savedCount][len] = '\0';
            normalizePath(savedProjects[savedCount]);
            savedCount++;
        }
        cursor = nl + 1;
        if (cursor < end && cursor[-1] == '\r' && cursor[0] == '\n')
            cursor++;
    }

    freeFileData(fd);
}

static void addToSaved(const c8 *path)
{
    for (i32 i = 0; i < savedCount; i++)
    {
        if (strcmp((c8 *)savedProjects[i], path) == 0)
        {
            for (i32 j = i; j < savedCount - 1; j++)
                memcpy(savedProjects[j], savedProjects[j + 1], MAX_PATH_LENGTH);
            savedCount--;
            break;
        }
    }
    if (savedCount < MAX_SAVED_PROJECTS)
    {
        for (i32 i = savedCount; i > 0; i--)
            memcpy(savedProjects[i], savedProjects[i - 1], MAX_PATH_LENGTH);
        strncpy((c8 *)savedProjects[0], path, MAX_PATH_LENGTH - 1);
        savedProjects[0][MAX_PATH_LENGTH - 1] = '\0';
        savedCount++;
    }
    saveConfig();
}

static void removeFromSaved(i32 idx)
{
    if (idx < 0 || idx >= savedCount) return;
    for (i32 i = idx; i < savedCount - 1; i++)
        memcpy(savedProjects[i], savedProjects[i + 1], MAX_PATH_LENGTH);
    savedCount--;
    selectedProjectIdx = -1;
    saveConfig();
}


// Self-contained pump: polls and forwards SDL events directly within this
// module rather than through druid.dll's shared processInput()/onInputEvent
// callback indirection. Kept this way after the real bug (a stale
// Editor/bin/libdruid.dll silently mismatching the Application struct layout
// editor.exe was built against — see the POST_BUILD fix in
// Editor/CMakeLists.txt) turned out to also explain the driver-level hang
// this replaced; a self-contained pump is simpler and avoids depending on a
// struct shared across the DLL boundary for anything but init/update/render.
static SDL_Event s_hubEvnt;
void hubProcessInput(void *appData)
{
    Application *app = (Application *)appData;
    SDL_PumpEvents();
    while (SDL_PollEvent(&s_hubEvnt))
    {
        if (ImGui::GetCurrentContext())
            ImGui_ImplSDL3_ProcessEvent(&s_hubEvnt);
        if (s_hubEvnt.type == SDL_EVENT_QUIT)
            app->state = EXIT;
    }
}

// Turns a web-style colour (0xRRGGBB) into an ImGui colour.
static ImVec4 themeColour(u32 hex, f32 alpha)
{
    f32 r = (f32)((hex >> 16) & 0xFF) / 255.0f;
    f32 g = (f32)((hex >> 8) & 0xFF) / 255.0f;
    f32 b = (f32)(hex & 0xFF) / 255.0f;
    return ImVec4(r, g, b, alpha);
}

void applyEditorTheme()
{
    // ---- Palette ----------------------------------------------------------
    // A dark terminal look: near-black panels, soft grey text, one green accent.
    // Change the look of the whole editor by editing these values.
    const u32 BG_DEEP    = 0x0B0D10;   // menu bar, title bars, unselected tabs
    const u32 BG_PANEL   = 0x111418;   // panel background
    const u32 BG_FIELD   = 0x1B1F25;   // text boxes, sliders, buttons, section headers
    const u32 BG_HOVER   = 0x262B33;   // the above when the mouse is over it
    const u32 BG_ACTIVE  = 0x323843;   // the above while pressed
    const u32 BORDER     = 0x242932;
    const u32 TEXT       = 0xC5CAD1;   // soft grey, not white
    const u32 TEXT_DIM   = 0x6F7783;
    const u32 ACCENT     = 0x6CC28A;   // terminal green: ticks, sliders, the open tab's line
    const u32 ACCENT_DIM = 0x2C4A3A;   // selected rows

    // ---- Font -------------------------------------------------------------
    // A fixed-width coding font, for the terminal feel. The first file that
    // exists is used. If none do, ImGui falls back to its built-in font.
    const c8 *FONT_PATHS[] = {
        "C:/Windows/Fonts/CascadiaMono.ttf",
        "C:/Windows/Fonts/consola.ttf",
    };
    const u32 FONT_PATH_COUNT = sizeof(FONT_PATHS) / sizeof(FONT_PATHS[0]);
    const f32 FONT_SIZE = 15.0f;
    ImGuiIO &io = ImGui::GetIO();
    for (u32 i = 0; i < FONT_PATH_COUNT; i++)
    {
        if (!fileExists(FONT_PATHS[i])) continue;
        io.Fonts->AddFontFromFileTTF(FONT_PATHS[i], FONT_SIZE);
        break;
    }

    // ---- Shape and spacing --------------------------------------------------
    // Roomy and slightly rounded, so it reads as modern, not boxy.
    ImGui::StyleColorsDark();   // start from the defaults, then override
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowPadding     = ImVec2(10.0f, 10.0f);
    style.FramePadding      = ImVec2(8.0f, 4.0f);
    style.ItemSpacing       = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    style.IndentSpacing     = 16.0f;
    style.ScrollbarSize     = 12.0f;
    style.GrabMinSize       = 10.0f;
    style.WindowRounding    = 4.0f;
    style.ChildRounding     = 3.0f;
    style.FrameRounding     = 3.0f;
    style.PopupRounding     = 4.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding      = 3.0f;
    style.TabRounding       = 3.0f;
    style.WindowBorderSize  = 1.0f;
    style.FrameBorderSize   = 0.0f;
    style.PopupBorderSize   = 1.0f;
    style.SeparatorTextBorderSize = 1.0f;
    style.WindowMenuButtonPosition = ImGuiDir_None;   // hides the small arrow on every tab bar

    // ---- Colours ------------------------------------------------------------
    ImVec4 *c = style.Colors;
    c[ImGuiCol_Text]                 = themeColour(TEXT, 1.0f);
    c[ImGuiCol_TextDisabled]         = themeColour(TEXT_DIM, 1.0f);
    c[ImGuiCol_WindowBg]             = themeColour(BG_PANEL, 1.0f);
    c[ImGuiCol_ChildBg]              = themeColour(BG_PANEL, 0.0f);
    c[ImGuiCol_PopupBg]              = themeColour(BG_DEEP, 0.98f);
    c[ImGuiCol_Border]               = themeColour(BORDER, 1.0f);
    c[ImGuiCol_BorderShadow]         = themeColour(BG_DEEP, 0.0f);

    c[ImGuiCol_FrameBg]              = themeColour(BG_FIELD, 1.0f);
    c[ImGuiCol_FrameBgHovered]       = themeColour(BG_HOVER, 1.0f);
    c[ImGuiCol_FrameBgActive]        = themeColour(BG_ACTIVE, 1.0f);

    c[ImGuiCol_TitleBg]              = themeColour(BG_DEEP, 1.0f);
    c[ImGuiCol_TitleBgActive]        = themeColour(BG_DEEP, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]     = themeColour(BG_DEEP, 1.0f);
    c[ImGuiCol_MenuBarBg]            = themeColour(BG_DEEP, 1.0f);

    c[ImGuiCol_ScrollbarBg]          = themeColour(BG_PANEL, 0.0f);
    c[ImGuiCol_ScrollbarGrab]        = themeColour(BG_HOVER, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered] = themeColour(BG_ACTIVE, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive]  = themeColour(ACCENT_DIM, 1.0f);

    c[ImGuiCol_CheckMark]            = themeColour(ACCENT, 1.0f);
    c[ImGuiCol_SliderGrab]           = themeColour(ACCENT, 0.55f);
    c[ImGuiCol_SliderGrabActive]     = themeColour(ACCENT, 1.0f);

    c[ImGuiCol_Button]               = themeColour(BG_FIELD, 1.0f);
    c[ImGuiCol_ButtonHovered]        = themeColour(BG_HOVER, 1.0f);
    c[ImGuiCol_ButtonActive]         = themeColour(ACCENT_DIM, 1.0f);

    // ImGui uses these three for both section headers and selected list rows,
    // so both get the same dim green. They cannot be coloured separately here.
    c[ImGuiCol_Header]               = themeColour(ACCENT_DIM, 0.55f);
    c[ImGuiCol_HeaderHovered]        = themeColour(ACCENT_DIM, 0.80f);
    c[ImGuiCol_HeaderActive]         = themeColour(ACCENT_DIM, 1.0f);

    c[ImGuiCol_Separator]            = themeColour(BORDER, 1.0f);
    c[ImGuiCol_SeparatorHovered]     = themeColour(ACCENT_DIM, 1.0f);
    c[ImGuiCol_SeparatorActive]      = themeColour(ACCENT, 1.0f);
    c[ImGuiCol_ResizeGrip]           = themeColour(BG_HOVER, 0.0f);
    c[ImGuiCol_ResizeGripHovered]    = themeColour(ACCENT_DIM, 0.8f);
    c[ImGuiCol_ResizeGripActive]     = themeColour(ACCENT, 1.0f);

    // Tabs: the open tab matches the panel under it, with a green line on top.
    c[ImGuiCol_Tab]                       = themeColour(BG_DEEP, 1.0f);
    c[ImGuiCol_TabHovered]                = themeColour(BG_HOVER, 1.0f);
    c[ImGuiCol_TabSelected]               = themeColour(BG_PANEL, 1.0f);
    c[ImGuiCol_TabSelectedOverline]       = themeColour(ACCENT, 1.0f);
    c[ImGuiCol_TabDimmed]                 = themeColour(BG_DEEP, 1.0f);
    c[ImGuiCol_TabDimmedSelected]         = themeColour(BG_PANEL, 1.0f);
    c[ImGuiCol_TabDimmedSelectedOverline] = themeColour(BORDER, 1.0f);

    c[ImGuiCol_DockingPreview]       = themeColour(ACCENT, 0.30f);
    c[ImGuiCol_DockingEmptyBg]       = themeColour(BG_DEEP, 1.0f);

    c[ImGuiCol_TableHeaderBg]        = themeColour(BG_FIELD, 1.0f);
    c[ImGuiCol_TableBorderStrong]    = themeColour(BORDER, 1.0f);
    c[ImGuiCol_TableBorderLight]     = themeColour(BORDER, 0.6f);
    c[ImGuiCol_TableRowBg]           = themeColour(BG_PANEL, 0.0f);
    c[ImGuiCol_TableRowBgAlt]        = themeColour(BG_FIELD, 0.35f);

    c[ImGuiCol_TextSelectedBg]       = themeColour(ACCENT_DIM, 0.9f);
    c[ImGuiCol_DragDropTarget]       = themeColour(ACCENT, 0.9f);
    c[ImGuiCol_NavCursor]            = themeColour(ACCENT, 1.0f);
    c[ImGuiCol_ModalWindowDimBg]     = themeColour(BG_DEEP, 0.6f);
}

void hubStart()
{
    loadConfig();

    // Unlike the editor, the hub never had a vsync/frame-rate cap — it was
    // spinning as fast as the CPU/GPU allowed, hammering SwapBuffers and the
    // per-frame GPU timer queries uncapped. Cap it like a normal UI screen.
    setVSync(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    applyEditorTheme();

    ImGui_ImplSDL3_InitForOpenGL(display->sdlWindow,
                                 display->glContext);
    ImGui_ImplOpenGL3_Init("#version 410");
}

void hubUpdate(f32 dt)
{
    if (statusTimer > 0.0f)
        statusTimer -= dt;

    if (hubProjectSelected)
        hubApplication->state = EXIT;
}

void hubRender(f32 dt)
{
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    ImVec2 displaySize = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(displaySize);
    ImGui::Begin("##hub", nullptr,
                 ImGuiWindowFlags_NoTitleBar  | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove      | ImGuiWindowFlags_NoBringToFrontOnFocus);

    const c8 *title = "DRUID ENGINE";
    f32 titleW = ImGui::CalcTextSize(title).x;
    ImGui::SetCursorPosX((displaySize.x - titleW) * 0.5f);
    ImGui::TextUnformatted(title);
    ImGui::Separator();
    ImGui::Spacing();

    const f32 listW = displaySize.x * 0.6f;
    ImGui::BeginChild("##projectList", ImVec2(listW, displaySize.y - 120.0f), true);

    ImGui::TextDisabled("Recent Projects");
    ImGui::Separator();

    for (i32 i = 0; i < savedCount; i++)
    {
        const c8 *p     = (const c8 *)savedProjects[i];
        b8          valid = isValidProject(p);
        b8        sel   = (i == selectedProjectIdx);

        if (!valid)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6f, 0.6f, 0.6f, 1.0f));

        c8 label[MAX_PATH_LENGTH + 16];
        snprintf(label, sizeof(label), "%s##%d", pathBasename(p), i);

        if (ImGui::Selectable(label, sel, ImGuiSelectableFlags_AllowDoubleClick))
        {
            selectedProjectIdx = i;
            strncpy(hubProjectDir, p, sizeof(hubProjectDir) - 1);
            hubProjectDir[sizeof(hubProjectDir) - 1] = '\0';
            if (ImGui::IsMouseDoubleClicked(0) && valid)
                hubProjectSelected = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(p);
            if (!valid)
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Missing required directories!");
            ImGui::EndTooltip();
        }

        if (!valid)
            ImGui::PopStyleColor();
    }

    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##actions", ImVec2(0.0f, displaySize.y - 120.0f), false);

    ImGui::TextDisabled("Project Path");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText("##projectDir", hubProjectDir, sizeof(hubProjectDir));
    ImGui::Spacing();
    ImGui::Spacing();

    const f32 bw = -1.0f;
    const f32 bh = 28.0f;

    // Load existing project
    if (ImGui::Button("Load Project", ImVec2(bw, bh)))
    {
        normalizePath(hubProjectDir);
        if (hubProjectDir[0] == '\0')
            setStatus("Enter a project directory first.");
        else if (!isValidProject(hubProjectDir))
            setStatus("Not a valid Druid project (missing src/res/bin/scenes).");
        else
        {
            addToSaved(hubProjectDir);
            hubProjectSelected = true;
        }
    }

    ImGui::Spacing();

    // Create new project at typed path
    if (ImGui::Button("New Project", ImVec2(bw, bh)))
    {
        normalizePath(hubProjectDir);
        if (hubProjectDir[0] == '\0')
            setStatus("Enter a project directory first.");
        else if (isValidProject(hubProjectDir))
            setStatus("A project already exists there. Use Load Project.");
        else if (scaffoldProject(hubProjectDir))
        {
            // Generate default source files, shaders, and CMakeLists
            if (generateProjectFiles(hubProjectDir))
                setStatus("Project created with default files.");
            else
                setStatus("Project dirs created but failed to write template files.");
            addToSaved(hubProjectDir);
            hubProjectSelected = true;
        }
        else
            setStatus("Failed to create directories. Check the path.");
    }

    ImGui::Spacing();

    // update engine headers/libs/dlls in existing project
    {
        b8 canUpdate = hubProjectDir[0] != '\0' && isValidProject(hubProjectDir);
        ImGui::BeginDisabled(!canUpdate);
        if (ImGui::Button("Update Project", ImVec2(bw, bh)))
        {
            c8 log[4096];
            if (updateProject(hubProjectDir, log, sizeof(log)))
                setStatus("Engine files updated.");
            else
                setStatus("Update failed. Check engine build.");
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted("Build the engine and copy headers/libs/DLLs into the project.");
            ImGui::EndTooltip();
        }
        ImGui::EndDisabled();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::BeginDisabled(selectedProjectIdx < 0);
    if (ImGui::Button("Remove from List", ImVec2(bw, bh)))
        removeFromSaved(selectedProjectIdx);
    ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (ImGui::Button("Cancel", ImVec2(bw, bh)))
        hubApplication->state = EXIT;

    ImGui::EndChild();

    ImGui::SetCursorPos(ImVec2(8.0f, displaySize.y - 30.0f));
    ImGui::Separator();
    if (statusTimer > 0.0f)
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "%s", statusMsg);

    ImGui::End();

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void hubDestroy()
{
    saveConfig();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}