#include "console.h"
#include "project_builder.h"    // g_buildInProgress
#include "../deps/imgui/imgui.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

// How many lines are kept. When full, the oldest line is dropped, so a flood
// of messages can never stop new ones from showing (the old console simply
// stopped logging at its limit).
#define CONSOLE_MAX_LINES 10000

struct ConsoleLine
{
    c8 *text;       // owned copy, freed when the line is dropped
    u8  level;      // LogLevel
    u8  source;     // LogSource
};

// A ring: s_first is the oldest line, s_count how many are stored.
static ConsoleLine *s_lines = NULL;
static u32 s_first = 0;
static u32 s_count = 0;

// ---- Filters ---------------------------------------------------------------
// One switch per source and per level. A line shows only if both are on.
static bool s_showSource[LOG_SRC_MAX] = {true, true, true, true};
static bool s_showLevel[LOG_MAX]      = {true, true, true, true, true, true};
static c8   s_search[128]             = "";
static bool s_autoScroll              = true;

// How many stored lines each source has, shown on its button.
static u32 s_sourceCount[LOG_SRC_MAX] = {0, 0, 0, 0};

// Indices (into the ring, 0 = oldest) of the lines that pass the filters.
// Rebuilt only when a line was added or a filter changed.
static u32 *s_visible      = NULL;
static u32  s_visibleCount = 0;
static bool s_visibleDirty = true;

static bool s_focusRequested = false;

static const c8 *SOURCE_NAMES[LOG_SRC_MAX] = {"Engine", "Game", "Editor", "Build"};
static const c8 *SOURCE_TAGS[LOG_SRC_MAX]  = {"engine", "game  ", "editor", "build "};
static const c8 *SOURCE_HELP[LOG_SRC_MAX]  = {
    "Engine internals: renderer, physics, resources, scene loading.",
    "Lines logged by your game code (INFO, WARN, ERROR in the game project).",
    "The editor itself: panels, project scanning, play and stop.",
    "Compiler and CMake output from building the project.",
};

static ConsoleLine *lineAt(u32 index)
{
    return &s_lines[(s_first + index) % CONSOLE_MAX_LINES];
}

void consoleInit(void)
{
    if (s_lines) return;
    s_lines   = (ConsoleLine *)calloc(CONSOLE_MAX_LINES, sizeof(ConsoleLine));
    s_visible = (u32 *)calloc(CONSOLE_MAX_LINES, sizeof(u32));
    if (!s_lines || !s_visible)
    {
        // No console to log into, so this goes to the terminal only.
        fprintf(stderr, "consoleInit: out of memory, the Output panel will be empty\n");
        free(s_lines);
        free(s_visible);
        s_lines   = NULL;
        s_visible = NULL;
    }
}

static void consoleClear(void)
{
    if (!s_lines) return;
    for (u32 i = 0; i < s_count; i++)
    {
        free(lineAt(i)->text);
        lineAt(i)->text = NULL;
    }
    s_first = 0;
    s_count = 0;
    memset(s_sourceCount, 0, sizeof(s_sourceCount));
    s_visibleDirty = true;
}

void consoleShutdown(void)
{
    consoleClear();
    free(s_lines);
    free(s_visible);
    s_lines   = NULL;
    s_visible = NULL;
}

static void consoleAdd(LogSource source, LogLevel level, const c8 *text)
{
    if (!s_lines || !text) return;
    if (source < 0 || source >= LOG_SRC_MAX) source = LOG_SRC_APP;
    if (level < 0 || level >= LOG_MAX)       level  = LOG_INFO;

    if (s_count == CONSOLE_MAX_LINES)
    {
        // Full: drop the oldest line to make room.
        ConsoleLine *oldest = lineAt(0);
        s_sourceCount[oldest->source]--;
        free(oldest->text);
        oldest->text = NULL;
        s_first = (s_first + 1) % CONSOLE_MAX_LINES;
        s_count--;
    }

    ConsoleLine *line = lineAt(s_count);
    line->text   = strdup(text);
    line->level  = (u8)level;
    line->source = (u8)source;
    if (!line->text) return;    // out of memory: skip this line

    s_count++;
    s_sourceCount[source]++;
    s_visibleDirty = true;
}

void consoleLogSink(LogSource source, LogLevel level, const c8 *message)
{
    consoleAdd(source, level, message);
}

// True if `needle` appears in `text`, ignoring upper / lower case.
static bool containsNoCase(const c8 *text, const c8 *needle)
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

void consoleAddBuildLog(const c8 *buildLog)
{
    if (!buildLog) return;

    c8 line[LOG_BUFFER_SIZE];
    u32 length = 0;
    for (u32 i = 0; ; i++)
    {
        c8 ch = buildLog[i];
        b8 endOfLine = (ch == '\n' || ch == '\0');
        if (!endOfLine)
        {
            // Over-long lines are cut, not wrapped: build output this long is noise.
            if (ch != '\r' && length + 1 < sizeof(line)) line[length++] = ch;
            continue;
        }

        line[length] = '\0';
        if (length > 0)
        {
            // Compilers write "error:" / "warning:"; CMake and ninja write "FAILED".
            LogLevel level = LOG_INFO;
            if (containsNoCase(line, "error") || containsNoCase(line, "FAILED")) level = LOG_ERROR;
            else if (containsNoCase(line, "warning"))                            level = LOG_WARNING;
            consoleAdd(LOG_SRC_BUILD, level, line);
        }
        length = 0;
        if (ch == '\0') break;
    }
}

void consoleShowBuild(void)
{
    s_showSource[LOG_SRC_BUILD] = true;
    s_visibleDirty   = true;
    s_focusRequested = true;
}

void consoleWriteAll(FILE *file)
{
    if (!file || !s_lines) return;
    for (u32 i = 0; i < s_count; i++)
    {
        fprintf(file, "%s\n", lineAt(i)->text);
    }
}

static bool linePassesFilters(const ConsoleLine *line)
{
    if (!s_showSource[line->source]) return false;
    if (!s_showLevel[line->level])   return false;
    return containsNoCase(line->text, s_search);
}

static void rebuildVisible(void)
{
    s_visibleCount = 0;
    for (u32 i = 0; i < s_count; i++)
    {
        if (linePassesFilters(lineAt(i))) s_visible[s_visibleCount++] = i;
    }
    s_visibleDirty = false;
}

// The terminal's colours (src/core/logging.c): red for errors, yellow
// warnings, green info, cyan debug, plain trace.
static ImVec4 levelColour(u8 level)
{
    switch (level)
    {
    case LOG_FATAL:
    case LOG_ERROR:   return ImVec4(0.96f, 0.38f, 0.36f, 1.0f);
    case LOG_WARNING: return ImVec4(0.90f, 0.76f, 0.35f, 1.0f);
    case LOG_INFO:    return ImVec4(0.50f, 0.80f, 0.52f, 1.0f);
    case LOG_DEBUG:   return ImVec4(0.42f, 0.74f, 0.80f, 1.0f);
    default:          return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    }
}

// A button that stays lit while its switch is on. Returns true when clicked.
static bool filterToggle(const c8 *label, bool *on, const c8 *help)
{
    // An "off" switch is drawn dim, so the row reads at a glance.
    if (!*on) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.45f);
    else      ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
    bool clicked = ImGui::SmallButton(label);
    if (!*on) ImGui::PopStyleVar();
    else      ImGui::PopStyleColor();

    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
    if (clicked)
    {
        *on = !*on;
        s_visibleDirty = true;
    }
    return clicked;
}

// Shows only one source: the quick way to "just my game" or "just the build".
static void soloSource(u32 source)
{
    for (u32 s = 0; s < LOG_SRC_MAX; s++) s_showSource[s] = (s == source);
    s_visibleDirty = true;
}

static void copyVisibleToClipboard(void)
{
    size_t total = 0;
    for (u32 v = 0; v < s_visibleCount; v++) total += strlen(lineAt(s_visible[v])->text) + 1;
    if (total == 0) return;

    c8 *text = (c8 *)malloc(total + 1);
    if (!text) return;
    size_t offset = 0;
    for (u32 v = 0; v < s_visibleCount; v++)
    {
        const c8 *line = lineAt(s_visible[v])->text;
        size_t length = strlen(line);
        memcpy(text + offset, line, length);
        offset += length;
        text[offset++] = '\n';
    }
    text[offset] = '\0';
    ImGui::SetClipboardText(text);
    free(text);
}

static void drawFilterRows(void)
{
    // ---- Row 1: where the line came from ----
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("From");
    for (u32 s = 0; s < LOG_SRC_MAX; s++)
    {
        ImGui::SameLine();
        c8 label[48];
        snprintf(label, sizeof(label), "%s %u###src%u", SOURCE_NAMES[s], s_sourceCount[s], s);
        filterToggle(label, &s_showSource[s], SOURCE_HELP[s]);
        // Right-click a source to see only that one.
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) soloSource(s);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("All"))
    {
        for (u32 s = 0; s < LOG_SRC_MAX; s++) s_showSource[s] = true;
        s_visibleDirty = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Show every source again.\nTip: right-click a source to show only that one.");

    // ---- Row 2: how serious it is ----
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Show");
    ImGui::SameLine();
    bool errorsOn = s_showLevel[LOG_ERROR];
    if (filterToggle("Errors", &errorsOn, "Errors and fatal errors."))
    {
        s_showLevel[LOG_ERROR] = errorsOn;
        s_showLevel[LOG_FATAL] = errorsOn;
    }
    ImGui::SameLine();
    filterToggle("Warnings", &s_showLevel[LOG_WARNING], "Warnings.");
    ImGui::SameLine();
    filterToggle("Info", &s_showLevel[LOG_INFO], "Normal messages.");
    ImGui::SameLine();
    bool debugOn = s_showLevel[LOG_DEBUG];
    if (filterToggle("Debug", &debugOn, "Debug and trace detail. The noisiest level."))
    {
        s_showLevel[LOG_DEBUG] = debugOn;
        s_showLevel[LOG_TRACE] = debugOn;
    }

    // ---- Row 3: search and actions ----
    ImGui::SetNextItemWidth(-190.0f);
    if (ImGui::InputTextWithHint("##consoleSearch", "Search...", s_search, sizeof(s_search)))
        s_visibleDirty = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) consoleClear();
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy")) copyVisibleToClipboard();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy the lines shown below.");
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &s_autoScroll);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keep the newest line in view.");
}

void consoleDraw(void)
{
    if (s_focusRequested)
    {
        ImGui::SetNextWindowFocus();
        s_focusRequested = false;
    }
    ImGui::Begin("Output");

    drawFilterRows();

    // Before the count below is printed, so it matches what is listed.
    if (s_visibleDirty && s_lines) rebuildVisible();

    if (g_buildInProgress)
        ImGui::TextColored(levelColour(LOG_WARNING), "Building...");
    else
        ImGui::TextDisabled("%u of %u lines shown", s_visibleCount, s_count);
    ImGui::Separator();

    ImGui::BeginChild("##log_scroll", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
    {
        ImGuiListClipper clipper;
        clipper.Begin((int)s_visibleCount);
        while (clipper.Step())
        {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++)
            {
                const ConsoleLine *line = lineAt(s_visible[row]);

                // Where it came from, dimmed, then the line in its level colour.
                ImGui::TextDisabled("%s", SOURCE_TAGS[line->source]);
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, levelColour(line->level));
                ImGui::TextUnformatted(line->text);
                ImGui::PopStyleColor();

                // Right-click any line to copy it.
                ImGui::PushID(row);
                if (ImGui::BeginPopupContextItem("##linecopy", ImGuiPopupFlags_MouseButtonRight))
                {
                    if (ImGui::MenuItem("Copy Line")) ImGui::SetClipboardText(line->text);
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }
        if (s_visibleCount == 0 && s_count > 0)
            ImGui::TextDisabled("Nothing matches the filters. Press All, or clear the search.");
    }
    if (s_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f)
        ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();

    ImGui::End();
}
