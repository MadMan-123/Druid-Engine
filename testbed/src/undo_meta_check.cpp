// Self-check for the editor's undo history (Editor/src/undo.cpp) and the
// .druidmeta manifest and settings (Editor/src/druidmeta.cpp). Needs no window or GL.
//
// Build and run from the repo root with the Bash tool (MSYS2 ucrt64 GCC):
//   g++ -std=c++17 -Wall -Wextra -Iinclude -Iinclude/GL -Iinclude/SDL3 -IEditor/src testbed/src/undo_meta_check.cpp Editor/src/undo.cpp Editor/src/druidmeta.cpp bin/libdruid.dll.a -o build/undo_meta_check.exe
//   PATH="$PWD/bin:$PATH" ./build/undo_meta_check.exe build/undo_meta_tmp
//
// The argument is a scratch folder; the test makes a small fake project in it
// (deleting only that test project from a previous run first).
// Some ERROR / WARNING lines are expected: the failure paths are called on
// purpose, and "(expected ERROR above)" follows each one. Prints "ALL PASSED".

#include "undo.h"
#include "druidmeta.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } \
} while (0)

//---------------------------------------------------------------------------------------------------------------------
// A small scene like the editor's: SoA arrays, one per field.

#define TEST_CAPACITY  64u
#define TEST_NAME_SIZE 32u

static FieldInfo g_testFields[] = {
    { "position",  sizeof(f32) * 3,   FIELD_TEMP_HOT  },
    { "name",      TEST_NAME_SIZE,    FIELD_TEMP_COLD },
    { "ecsSlotID", sizeof(u32),       FIELD_TEMP_COLD },
    { "mass",      sizeof(f32),       FIELD_TEMP_COLD },
};
static StructLayout g_testLayout = { "TestEntity", g_testFields, 4 };

enum { F_POS = 0, F_NAME, F_SLOT, F_MASS };

static f32 g_pos[TEST_CAPACITY][3];
static c8  g_name[TEST_CAPACITY][TEST_NAME_SIZE];
static u32 g_slot[TEST_CAPACITY];
static f32 g_mass[TEST_CAPACITY];
static void *g_fieldArrays[4] = { g_pos, g_name, g_slot, g_mass };

static UndoScene makeScene(u32 entityCount)
{
    UndoScene scene;
    memset(&scene, 0, sizeof(scene));
    scene.layout = &g_testLayout;
    scene.fields = g_fieldArrays;
    scene.capacity = TEST_CAPACITY;
    scene.entityCount = entityCount;
    scene.selectedEntity = 0;
    scene.inspectorState = UNDO_INSPECTOR_ENTITY;
    return scene;
}

// What the editor's Create menu does: write every field of the next row.
static void addEntity(UndoScene *scene, const c8 *name)
{
    u32 id = scene->entityCount;
    g_pos[id][0] = 0.0f; g_pos[id][1] = 0.0f; g_pos[id][2] = 0.0f;
    memset(g_name[id], 0, TEST_NAME_SIZE);
    snprintf(g_name[id], TEST_NAME_SIZE, "%s", name);
    g_slot[id] = (u32)-1;
    g_mass[id] = 1.0f;
    scene->entityCount++;
    scene->selectedEntity = id;
}

// What deleteSceneEntity does: move the last row into the freed one.
static void deleteEntity(UndoScene *scene, u32 id)
{
    u32 last = scene->entityCount - 1;
    if (id != last)
    {
        memcpy(g_pos[id], g_pos[last], sizeof(g_pos[0]));
        memcpy(g_name[id], g_name[last], sizeof(g_name[0]));
        g_slot[id] = g_slot[last];
        g_mass[id] = g_mass[last];
    }
    scene->entityCount--;
}

static void testHistoryLimitAndRedo(void)
{
    UndoHistory h;
    memset(&h, 0, sizeof(h));
    memset(g_fieldArrays[0], 0, sizeof(g_pos));
    UndoScene scene = makeScene(0);
    addEntity(&scene, "A");
    addEntity(&scene, "B");
    CHECK(undoReset(&h, &scene));

    // Nothing changed: nothing recorded.
    CHECK(!undoRecordIfChanged(&h, &scene));
    CHECK(h.historyCount == 0);

    // 30 changes: mass of A = 101..130. Only the newest 25 are kept.
    for (u32 k = 1; k <= 30; k++)
    {
        g_mass[0] = 100.0f + (f32)k;
        CHECK(undoRecordIfChanged(&h, &scene));
    }
    CHECK(h.historyCount == UNDO_MAX_ENTRIES);
    CHECK(h.redoCount == 0);
    CHECK(strstr(h.history[UNDO_MAX_ENTRIES - 1].label, "mass") != NULL);

    // Undo all 25: back to the state after change 5 (the oldest kept "before").
    for (u32 i = 0; i < UNDO_MAX_ENTRIES; i++) CHECK(undoStepBack(&h, &scene));
    CHECK(g_mass[0] == 105.0f);
    CHECK(!undoStepBack(&h, &scene));          // empty
    CHECK(h.historyCount == 0 && h.redoCount == UNDO_MAX_ENTRIES);

    // Redo 3: mass 108.
    for (u32 i = 0; i < 3; i++) CHECK(undoStepForward(&h, &scene));
    CHECK(g_mass[0] == 108.0f);
    CHECK(h.historyCount == 3 && h.redoCount == UNDO_MAX_ENTRIES - 3);

    // A new change clears the redo buffer.
    g_mass[1] = 99.0f;
    CHECK(undoRecordIfChanged(&h, &scene));
    CHECK(h.redoCount == 0);
    CHECK(h.historyCount == 4);
    CHECK(!undoStepForward(&h, &scene));

    undoFree(&h);
    printf("history limit, redo buffer, redo cleared: ok\n");
}

static void testSnapshotsAndLabels(void)
{
    UndoHistory h;
    memset(&h, 0, sizeof(h));
    UndoScene scene = makeScene(0);
    addEntity(&scene, "Floor 0");
    addEntity(&scene, "Player 1");
    g_pos[1][1] = 4.0f;
    CHECK(undoReset(&h, &scene));

    UndoSnapshot start;
    CHECK(undoSnapshotTake(&start, &scene));

    // The same kinds of change the editor makes: add, move, rename, delete.
    addEntity(&scene, "Box 2");
    CHECK(undoRecordIfChanged(&h, &scene));
    CHECK(strcmp(h.history[h.historyCount - 1].label, "Add Box 2") == 0);

    g_pos[2][0] = 3.0f;
    CHECK(undoRecordIfChanged(&h, &scene));
    CHECK(strcmp(h.history[h.historyCount - 1].label, "Move Box 2") == 0);

    memset(g_name[2], 0, TEST_NAME_SIZE);
    snprintf(g_name[2], TEST_NAME_SIZE, "Crate");
    CHECK(undoRecordIfChanged(&h, &scene));
    CHECK(strcmp(h.history[h.historyCount - 1].label, "Rename Box 2 to Crate") == 0);

    scene.selectedEntity = 0;
    deleteEntity(&scene, 0);   // Floor 0 goes, Crate moves into slot 0
    CHECK(undoRecordIfChanged(&h, &scene));
    CHECK(strcmp(h.history[h.historyCount - 1].label, "Delete Floor 0") == 0);
    CHECK(h.historyCount == 4);

    UndoSnapshot end;
    CHECK(undoSnapshotTake(&end, &scene));

    // Old characters after a name's terminator are not a change.
    g_name[1][10] = 'z';
    CHECK(!undoRecordIfChanged(&h, &scene));
    g_name[1][10] = '\0';
    // The runtime slot is not a user edit either.
    g_slot[0] = 7;
    CHECK(!undoRecordIfChanged(&h, &scene));
    g_slot[0] = (u32)-1;
    CHECK(undoSceneEquals(&end, &scene));

    // Undo everything: byte-exact start state, selection from before the first change.
    for (u32 i = 0; i < 4; i++) CHECK(undoStepBack(&h, &scene));
    CHECK(undoSceneEquals(&start, &scene));
    CHECK(scene.entityCount == 2);

    // Redo everything: byte-exact end state.
    for (u32 i = 0; i < 4; i++) CHECK(undoStepForward(&h, &scene));
    CHECK(undoSceneEquals(&end, &scene));

    // Jump: back 3 (to "after Add Box 2"), then forward 2.
    CHECK(undoJump(&h, &scene, -3));
    CHECK(scene.entityCount == 3 && strcmp(g_name[2], "Box 2") == 0 && g_pos[2][0] == 0.0f);
    CHECK(h.historyCount == 1 && h.redoCount == 3);
    CHECK(undoJump(&h, &scene, 2));
    CHECK(strcmp(g_name[2], "Crate") == 0 && g_pos[2][0] == 3.0f);
    CHECK(!undoJump(&h, &scene, 5));   // only one left to redo: stops there, says so
    CHECK(undoSceneEquals(&end, &scene));

    // Selection is clamped when the restored scene is smaller.
    CHECK(undoJump(&h, &scene, -1));   // before the delete: 3 entities
    scene.selectedEntity = 2;
    CHECK(!undoRecordIfChanged(&h, &scene));   // selection only: no entry
    CHECK(undoStepForward(&h, &scene));        // redo the delete: 2 entities
    CHECK(scene.entityCount == 2);
    CHECK(scene.selectedEntity == 0);          // the selection stored with the delete
    // Hand-made case: a snapshot whose selection points past the end.
    {
        UndoHistory h2;
        memset(&h2, 0, sizeof(h2));
        UndoScene s2 = makeScene(scene.entityCount);
        s2.selectedEntity = 1;
        CHECK(undoReset(&h2, &s2));
        addEntity(&s2, "Extra");                // selects row 2
        CHECK(undoRecordIfChanged(&h2, &s2));
        h2.history[0].before.selectedEntity = 5; // pretend it was stale
        CHECK(undoStepBack(&h2, &s2));
        CHECK(s2.entityCount == 2 && s2.selectedEntity == 1);
        // An empty restored scene clears the selection.
        undoFree(&h2);
        UndoScene empty = makeScene(0);
        CHECK(undoReset(&h2, &empty));
        addEntity(&empty, "Only");
        CHECK(undoRecordIfChanged(&h2, &empty));
        CHECK(undoStepBack(&h2, &empty));
        CHECK(empty.entityCount == 0 && empty.inspectorState == UNDO_INSPECTOR_EMPTY);
        undoFree(&h2);
    }

    // A snapshot that no longer fits is refused and the scene is left alone.
    {
        UndoHistory h3;
        memset(&h3, 0, sizeof(h3));
        UndoScene s3 = makeScene(0);
        addEntity(&s3, "One");
        addEntity(&s3, "Two");
        CHECK(undoReset(&h3, &s3));
        deleteEntity(&s3, 1);
        CHECK(undoRecordIfChanged(&h3, &s3));
        s3.capacity = 1;                       // the 2-entity snapshot cannot fit now
        UndoSnapshot before;
        CHECK(undoSnapshotTake(&before, &s3));
        CHECK(!undoStepBack(&h3, &s3));
        printf("(expected ERROR above)\n");
        CHECK(undoSceneEquals(&before, &s3));
        CHECK(h3.historyCount == 1);
        undoSnapshotFree(&before);
        undoFree(&h3);
    }

    CHECK(undoMemoryBytes(&h) > 0);
    undoSnapshotFree(&start);
    undoSnapshotFree(&end);
    undoFree(&h);
    printf("snapshots byte-exact, labels, jump, selection clamp, refusal: ok\n");
}

//---------------------------------------------------------------------------------------------------------------------
// .druidmeta

static std::string g_root;

static void writeText(const c8 *relPath, const c8 *text)
{
    fs::path full = fs::path(g_root) / relPath;
    fs::create_directories(full.parent_path());
    FILE *f = fopen(full.string().c_str(), "wb");
    CHECK(f != NULL);
    fwrite(text, 1, strlen(text), f);
    CHECK(fclose(f) == 0);
}

static std::string readText(const c8 *relPath)
{
    fs::path full = fs::path(g_root) / relPath;
    FILE *f = fopen(full.string().c_str(), "rb");
    CHECK(f != NULL);
    std::string text;
    c8 buffer[512];
    size_t got = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, got);
    fclose(f);
    return text;
}

static void bumpTime(const c8 *relPath, i32 seconds)
{
    fs::path full = fs::path(g_root) / relPath;
    fs::last_write_time(full, fs::last_write_time(full) + std::chrono::seconds(seconds));
}

static const MetaChange *findChange(const MetaProject &p, const c8 *path)
{
    for (size_t i = 0; i < p.changes.size(); i++)
    {
        if (strcmp(p.changes[i].path, path) == 0) return &p.changes[i];
    }
    return NULL;
}

static b8 noTempFilesLeft(void)
{
    fs::path dir = fs::path(g_root) / META_DIR_NAME;
    for (const fs::directory_entry &entry : fs::directory_iterator(dir))
    {
        std::string name = entry.path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) return false;
    }
    return true;
}

static void testPathRules(void)
{
    const c8 *safe[] = { "src/main.cpp", "res/models/a b.obj", "CMakeLists.txt", "scenes/x.drsc", "res/.hidden" };
    const c8 *unsafe[] = { "", "/etc/passwd", "../x", "src/../../x", "src/./a", "src//a", "C:/Windows/x",
                           "src\\a.c", "src/a\tb", "src/a\nb", "src/.." };
    for (u32 i = 0; i < sizeof(safe) / sizeof(safe[0]); i++) CHECK(metaPathIsSafe(safe[i]));
    for (u32 i = 0; i < sizeof(unsafe) / sizeof(unsafe[0]); i++) CHECK(!metaPathIsSafe(unsafe[i]));
    c8 longPath[META_PATH_SIZE + 8];
    memset(longPath, 'a', sizeof(longPath) - 1);
    longPath[sizeof(longPath) - 1] = '\0';
    memcpy(longPath, "src/", 4);
    CHECK(!metaPathIsSafe(longPath));

    CHECK(metaKindOfPath("src/a.c") == META_KIND_CODE);
    CHECK(metaKindOfPath("res/t.png") == META_KIND_ASSET);
    CHECK(metaKindOfPath("res/textures.meta") == META_KIND_SETTINGS);
    CHECK(metaKindOfPath("scenes/s.drsc") == META_KIND_SCENE);
    CHECK(metaKindOfPath("prefabs/p.prefab") == META_KIND_PREFAB);
    CHECK(metaKindOfPath("CMakeLists.txt") == META_KIND_SETTINGS);
    CHECK(metaKindOfPath("editor.conf") == META_KIND_SETTINGS);
    CHECK(metaKindOfPath("build/x.o") == META_KIND_NONE);
    CHECK(metaKindOfPath("readme.txt") == META_KIND_NONE);
    printf("path rules: ok\n");
}

static void testManifest(void)
{
    // A small project, plus files that must not be tracked.
    writeText("src/a.c", "int a;\n");
    writeText("res/tex.png", "PNGDATA");
    writeText("res/textures.meta", "meta 1\n");
    writeText("scenes/s.drsc", "scene");
    writeText("prefabs/p.prefab", "prefab");
    writeText("CMakeLists.txt", "project(x)\n");
    writeText(".clangd", "CompileFlags:\n");
    writeText("build/junk.o", "junk");
    writeText("src/build/gen.o", "junk");
    writeText("__play_snapshot__.drsc", "temp");
    writeText("scenes/__play_snapshot__.drsc", "temp");
    writeText("notes.txt", "not tracked");

    // First open: creates the manifest quietly, nothing changed.
    MetaProject p;
    CHECK(metaOpenProject(&p, g_root.c_str()));
    CHECK(p.status == META_MANIFEST_OK);
    CHECK(p.changes.empty());
    CHECK(p.seen.size() == 7);
    for (size_t i = 0; i < p.seen.size(); i++)
    {
        CHECK(strstr(p.seen[i].path, "build") == NULL);
        CHECK(strstr(p.seen[i].path, "__play_snapshot__") == NULL);
        CHECK(p.seen[i].hashKnown);
    }
    std::string manifest = readText(".druidmeta/files.manifest");
    CHECK(manifest.compare(0, 18, "druidmeta-files 1\n") == 0);
    CHECK(manifest.find("src/a.c\t7\t") != std::string::npos);
    CHECK(noTempFilesLeft());

    // Open again: still nothing.
    CHECK(metaRescan(&p));
    CHECK(p.changes.empty());

    // Added, modified (new size), removed.
    writeText("src/b.c", "int b;\n");
    writeText("res/tex.png", "PNGDATA-LONGER");
    fs::remove(fs::path(g_root) / "scenes/s.drsc");
    CHECK(metaRescan(&p));
    CHECK(p.changes.size() == 3);
    const MetaChange *added = findChange(p, "src/b.c");
    const MetaChange *modified = findChange(p, "res/tex.png");
    const MetaChange *removed = findChange(p, "scenes/s.drsc");
    CHECK(added && added->type == META_ADDED && added->kind == META_KIND_CODE);
    CHECK(modified && modified->type == META_MODIFIED && modified->kind == META_KIND_ASSET);
    CHECK(removed && removed->type == META_REMOVED && removed->kind == META_KIND_SCENE);

    // Mark all as seen: manifest rewritten (replacing the old file), nothing changed.
    CHECK(metaMarkAllSeen(&p));
    CHECK(p.changes.empty());
    CHECK(metaRescan(&p));
    CHECK(p.changes.empty());
    CHECK(noTempFilesLeft());

    // Touched without a change (same bytes, new time): not reported.
    writeText("src/a.c", "int a;\n");
    bumpTime("src/a.c", 10);
    CHECK(metaRescan(&p));
    CHECK(p.changes.empty());

    // Same size, new content, new time: the hash catches it.
    writeText("src/a.c", "int z;\n");
    bumpTime("src/a.c", 20);
    CHECK(metaRescan(&p));
    CHECK(p.changes.size() == 1);
    CHECK(findChange(p, "src/a.c") && findChange(p, "src/a.c")->type == META_MODIFIED);
    CHECK(metaMarkAllSeen(&p));

    // Two saves of the same size within one second: the second is still seen,
    // because the file time is read in 100 ns steps, not whole seconds.
    writeText("src/a.c", "int q;\n");
    CHECK(metaMarkAllSeen(&p));
    writeText("src/a.c", "int y;\n");
    CHECK(metaRescan(&p));
    CHECK(p.changes.size() == 1);
    CHECK(metaMarkAllSeen(&p));

    // Lines with paths that escape the root are reported and ignored; the rest still loads.
    std::string good = readText(".druidmeta/files.manifest");
    std::string evil = good;
    evil += "../../outside.txt\t1\t1\t0000000000000000\n";
    evil += "src/../../outside.c\t1\t1\t0000000000000000\n";
    evil += "C:/Windows/win.ini\t1\t1\t0000000000000000\n";
    evil += "src/x.c\tnot-a-number\t1\t0000000000000000\n";
    evil += "only one column\n";
    writeText(".druidmeta/files.manifest", evil.c_str());
    CHECK(metaRescan(&p));
    printf("(expected 5 ERRORs above)\n");
    CHECK(p.status == META_MANIFEST_OK);
    CHECK(p.changes.empty());
    for (size_t i = 0; i < p.seen.size(); i++) CHECK(strstr(p.seen[i].path, "..") == NULL);

    // A corrupt manifest: reported, left alone, nothing listed until "Mark all as seen".
    writeText(".druidmeta/files.manifest", "garbage\x01\x02\n");
    CHECK(!metaRescan(&p));
    printf("(expected ERROR above)\n");
    CHECK(p.status == META_MANIFEST_BAD);
    CHECK(p.changes.empty());
    CHECK(readText(".druidmeta/files.manifest") == "garbage\x01\x02\n");
    CHECK(metaMarkAllSeen(&p));
    CHECK(p.status == META_MANIFEST_OK);
    CHECK(metaRescan(&p));
    CHECK(p.changes.empty());
    printf("manifest create, added/modified/removed, touch, mark as seen, bad lines, corrupt: ok\n");
}

static void testSettings(void)
{
    // Missing file: empty settings, no error.
    MetaSettings s;
    CHECK(metaSettingsLoad(g_root.c_str(), &s));
    CHECK(s.items.empty());

    writeText(".druidmeta/editor.settings",
              "druidmeta-settings 1\n"
              "# a comment\n"
              "camera_speed = 3.5\n"
              "some_future_key = keep me = really\n"
              "this line has no equals sign\n"
              "bad key! = x\n");
    CHECK(metaSettingsLoad(g_root.c_str(), &s));
    printf("(expected 2 WARNINGs above)\n");
    CHECK(s.items.size() == 2);
    CHECK(strcmp(metaSettingsGet(&s, "camera_speed"), "3.5") == 0);
    CHECK(strcmp(metaSettingsGet(&s, "some_future_key"), "keep me = really") == 0);
    CHECK(metaSettingsGet(&s, "last_scene") == NULL);

    CHECK(metaSettingsSet(&s, "last_scene", "scenes/scene.drsc"));
    CHECK(metaSettingsSet(&s, "camera_speed", "12.000"));
    CHECK(!metaSettingsSet(&s, "bad key", "x"));
    CHECK(!metaSettingsSet(&s, "ok_key", "line\nbreak"));
    printf("(expected 2 ERRORs above)\n");
    CHECK(metaSettingsSave(g_root.c_str(), &s));
    CHECK(noTempFilesLeft());

    MetaSettings again;
    CHECK(metaSettingsLoad(g_root.c_str(), &again));
    CHECK(again.items.size() == 3);
    CHECK(strcmp(metaSettingsGet(&again, "camera_speed"), "12.000") == 0);
    CHECK(strcmp(metaSettingsGet(&again, "some_future_key"), "keep me = really") == 0);
    CHECK(strcmp(metaSettingsGet(&again, "last_scene"), "scenes/scene.drsc") == 0);
    CHECK(readText(".druidmeta/editor.settings").compare(0, 21, "druidmeta-settings 1\n") == 0);

    // A file that is not ours: reported, and loading says not to save over it.
    writeText(".druidmeta/editor.settings", "something else\n");
    MetaSettings foreign;
    CHECK(!metaSettingsLoad(g_root.c_str(), &foreign));
    printf("(expected ERROR above)\n");
    printf("settings round trip with unknown keys: ok\n");
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: undo_meta_check <scratch folder>\n");
        return 1;
    }

    testHistoryLimitAndRedo();
    testSnapshotsAndLabels();

    // Only the test's own project folder inside the scratch folder is cleared.
    fs::path project = fs::path(argv[1]) / "undo_meta_project";
    fs::remove_all(project);
    fs::create_directories(project);
    g_root = project.generic_string();

    testPathRules();
    testManifest();
    testSettings();

    printf("ALL PASSED\n");
    return 0;
}
