// Self-check for per-entity archetype data values (fieldvalues.c) and their trip through a
// scene file (scene.c, format v7). Needs no window or GL.
//
// Build and run from the repository root with the Bash tool:
//   gcc -std=c11 -Wall -Wextra -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/entity_data_check.c bin/libdruid.dll.a -o build/entity_data_check.exe
//   PATH="$PWD/bin:$PATH" ./build/entity_data_check.exe <folder for temporary scene files>
//
// Some ERROR and WARN lines are expected: the test calls the failure paths on purpose and
// prints "(expected ... above)" after each. It prints "ALL PASSED" at the end.

#define DRUID_SYSTEM_EXPORT
#include <druid.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } \
} while (0)

#define TITLE_SIZE 32   // a c8[32] text field

static const c8 *g_tempDir = ".";

// ---------------------------------------------------------------------------------------------
// Block encoding

static void testRoundTripTypes(void)
{
    u8 block[SCENE_FIELD_VALUES_SIZE];
    memset(block, 0, sizeof(block));

    u32  health = 120;
    f32  speed  = 7.5f;
    Vec3 home   = {1.0f, 2.0f, 3.0f};
    b8   boss   = true;
    u64  seed   = 0x1122334455667788ull;
    c8   title[TITLE_SIZE] = "Sir Robin";

    CHECK(fieldValuesSet(block, "Health", "u32", &health, sizeof(health)));
    CHECK(fieldValuesSet(block, "Speed", "f32", &speed, sizeof(speed)));
    CHECK(fieldValuesSet(block, "Home", "Vec3", &home, sizeof(home)));
    CHECK(fieldValuesSet(block, "Boss", "b8", &boss, sizeof(boss)));
    CHECK(fieldValuesSet(block, "Seed", "u64", &seed, sizeof(seed)));
    CHECK(fieldValuesSet(block, "Title", "c8[32]", title, sizeof(title)));

    FieldValueList list;
    c8 why[128];
    CHECK(fieldValuesParse(block, &list, why, sizeof(why)));
    CHECK(list.count == 6);

    const FieldValueInfo *h = fieldValuesFind(&list, "Health");
    const FieldValueInfo *t = fieldValuesFind(&list, "Title");
    const FieldValueInfo *v = fieldValuesFind(&list, "Home");
    CHECK(h && h->size == 4 && strcmp(h->type, "u32") == 0 && *(u32 *)(block + h->offset) == 120);
    CHECK(t && t->size == TITLE_SIZE && strcmp((const c8 *)block + t->offset, "Sir Robin") == 0);
    CHECK(v && memcmp(block + v->offset, &home, sizeof(home)) == 0);
    CHECK(fieldValuesFind(&list, "health") == NULL);   // names are exact

    // Same type and size: overwritten in place, nothing else moves.
    u8 before[SCENE_FIELD_VALUES_SIZE];
    memcpy(before, block, sizeof(block));
    health = 5;
    CHECK(fieldValuesSet(block, "Health", "u32", &health, sizeof(health)));
    u32 differing = 0;
    for (u32 i = 0; i < SCENE_FIELD_VALUES_SIZE; i++) if (before[i] != block[i]) differing++;
    CHECK(differing == 1);

    // Setting the value it already has changes no byte (undo compares bytes).
    memcpy(before, block, sizeof(block));
    CHECK(fieldValuesSet(block, "Health", "u32", &health, sizeof(health)));
    CHECK(memcmp(before, block, sizeof(block)) == 0);

    // Retyped: replaced (moved to the end), still one record of that name.
    f32 healthF = 99.0f;
    CHECK(fieldValuesSet(block, "Health", "f32", &healthF, sizeof(healthF)));
    CHECK(fieldValuesParse(block, &list, why, sizeof(why)) && list.count == 6);
    h = fieldValuesFind(&list, "Health");
    CHECK(h && strcmp(h->type, "f32") == 0 && *(f32 *)(block + h->offset) == 99.0f);

    // Remove: the rest stay intact, the freed tail is zero.
    CHECK(fieldValuesRemove(block, "Home"));
    CHECK(!fieldValuesRemove(block, "Home"));
    CHECK(fieldValuesParse(block, &list, why, sizeof(why)) && list.count == 5);
    t = fieldValuesFind(&list, "Title");
    CHECK(t && strcmp((const c8 *)block + t->offset, "Sir Robin") == 0);
    CHECK(fieldValuesFind(&list, "Seed") && *(u64 *)(block + fieldValuesFind(&list, "Seed")->offset) == seed);

    // A value that does not fit is refused and the block is left as it was.
    u8 big[SCENE_FIELD_VALUES_SIZE - 100];
    memset(big, 7, sizeof(big));
    memcpy(before, block, sizeof(block));
    CHECK(!fieldValuesSet(block, "Huge", "c8[412]", big, sizeof(big)));
    printf("(expected ERROR above: no room)\n");
    CHECK(memcmp(before, block, sizeof(block)) == 0);

    // The Archetype Designer's text type, c8[256], fits next to a few numbers.
    u8 textBlock[SCENE_FIELD_VALUES_SIZE];
    memset(textBlock, 0, sizeof(textBlock));
    c8 longText[256] = "A c8[256] field, the designer's text type";
    CHECK(fieldValuesSet(textBlock, "Description", "c8[256]", longText, sizeof(longText)));
    CHECK(fieldValuesSet(textBlock, "Health", "u32", &health, sizeof(health)));
    CHECK(fieldValuesParse(textBlock, &list, why, sizeof(why)) && list.count == 2);
    CHECK(strcmp((const c8 *)textBlock + fieldValuesFind(&list, "Description")->offset, longText) == 0);

    // Engine fields are recognised.
    CHECK(fieldValuesIsEngineField("Transform") && fieldValuesIsEngineField("Alive"));
    CHECK(!fieldValuesIsEngineField("Health"));
    printf("block round trip (u32 f32 Vec3 b8 u64 c8[32]): ok\n");
}

// Puts one raw record at `at`: lengths exactly as given, so corrupt ones can be built.
static u32 putRecord(u8 *block, u32 at, u32 nameLength, const c8 *name, u32 typeLength,
                     const c8 *type, u32 valueSize)
{
    block[at]     = (u8)nameLength;
    block[at + 1] = (u8)typeLength;
    block[at + 2] = (u8)(valueSize & 0xFF);
    block[at + 3] = (u8)(valueSize >> 8);
    memcpy(block + at + 4, name, nameLength);
    memcpy(block + at + 4 + nameLength, type, typeLength);
    return at + 4 + nameLength + typeLength + valueSize;
}

static void expectCorrupt(const u8 *block, const c8 *what)
{
    FieldValueList list;
    c8 why[128];
    list.count = 99;
    CHECK(!fieldValuesParse(block, &list, why, sizeof(why)));
    CHECK(list.count == 0 && why[0] != '\0');
    printf("  corrupt (%s) rejected: %s\n", what, why);
}

static void testCorruptBlocks(void)
{
    u8 block[SCENE_FIELD_VALUES_SIZE];
    u32 at = 0;

    memset(block, 0, sizeof(block));
    putRecord(block, 0, 6, "Health", 3, "u32", 1000);              // value runs past the end
    expectCorrupt(block, "value past end");

    memset(block, 0, sizeof(block));
    at = putRecord(block, 0, 1, "A", 0, "", SCENE_FIELD_VALUES_SIZE - 7);   // ends 2 bytes before the end
    block[at] = 1;                                                         // a header cut by the end
    expectCorrupt(block, "header past end");

    memset(block, 0, sizeof(block));
    putRecord(block, 0, 6, "Health", 3, "u32", 0);
    expectCorrupt(block, "zero size");

    memset(block, 0, sizeof(block));
    at = putRecord(block, 0, 6, "Health", 3, "u32", 4);
    putRecord(block, at, 6, "Health", 3, "u32", 4);
    expectCorrupt(block, "duplicate");

    memset(block, 0, sizeof(block));
    at = putRecord(block, 0, 6, "Health", 3, "u32", 4);
    block[at + 5] = 0x42;                                             // garbage after the end
    expectCorrupt(block, "tail");

    memset(block, 0, sizeof(block));
    c8 longName[80];
    memset(longName, 'a', sizeof(longName));
    putRecord(block, 0, 70, longName, 0, "", 4);                      // name over FIELD_VALUE_NAME_MAX
    expectCorrupt(block, "long name");

    memset(block, 0, sizeof(block));
    putRecord(block, 0, 3, "a\nb", 0, "", 4);
    expectCorrupt(block, "unprintable name");

    // Every function refuses to work on a corrupt block rather than guess.
    u32 one = 1;
    CHECK(!fieldValuesSet(block, "Speed", "f32", &one, sizeof(one)));
    printf("(expected ERROR above: corrupt block)\n");
    CHECK(!fieldValuesRemove(block, "a\nb"));
    u32 target = 0;
    FieldInfo fi = {"Health", sizeof(u32), FIELD_TEMP_COLD};
    StructLayout layout = {"Player", &fi, 1};
    void *fields[1] = {&target};
    CHECK(fieldValuesApplyToRow(block, &layout, fields, NULL, 0, "Player 1") == 0);
    printf("(expected ERROR above: corrupt data not applied)\n");

    // Random bytes: must never crash or report success with records outside the block.
    srand(12345);
    for (u32 round = 0; round < 20000; round++)
    {
        for (u32 i = 0; i < SCENE_FIELD_VALUES_SIZE; i++) block[i] = (u8)(rand() & 0xFF);
        // Half the rounds get a zero tail and small lengths, so some blocks get deep into parsing.
        if (round % 2 == 0)
        {
            u32 start = (u32)rand() % SCENE_FIELD_VALUES_SIZE;
            memset(block + start, 0, SCENE_FIELD_VALUES_SIZE - start);
            block[0] = (u8)(1 + rand() % 8);
            block[1] = (u8)(rand() % 4);
            block[3] = 0;
        }
        FieldValueList list;
        c8 why[128];
        if (!fieldValuesParse(block, &list, why, sizeof(why))) continue;
        for (u32 r = 0; r < list.count; r++)
            CHECK(list.items[r].offset + list.items[r].size <= SCENE_FIELD_VALUES_SIZE);
    }
    printf("corrupt blocks rejected, 20000 random blocks parsed without leaving the block: ok\n");
}

// ---------------------------------------------------------------------------------------------
// Applying to an archetype row

static void testApplyToRow(void)
{
    // The archetype as it is now: Health (u32), Speed (f32), Title (c8[32]), Armor (u64).
    FieldInfo fieldInfo[] = {
        {"Transform", sizeof(u32),   FIELD_TEMP_HOT},
        {"Health",    sizeof(u32),   FIELD_TEMP_COLD},
        {"Speed",     sizeof(f32),   FIELD_TEMP_COLD},
        {"Title",     TITLE_SIZE,    FIELD_TEMP_COLD},
        {"Armor",     sizeof(u64),   FIELD_TEMP_COLD},
    };
    StructLayout layout = {"Player", fieldInfo, 5};
    const c8 *types[] = {"TransformID", "u32", "f32", "c8[32]", "u64"};

    const u32 ROWS = 3;
    u32 transformCol[3] = {11, 22, 33};
    u32 healthCol[3]    = {0, 0, 0};
    f32 speedCol[3]     = {0, 0, 0};
    c8  titleCol[3][TITLE_SIZE];
    u64 armorCol[3]     = {0, 0, 0};
    memset(titleCol, 0, sizeof(titleCol));
    void *fields[] = {transformCol, healthCol, speedCol, titleCol, armorCol};
    (void)ROWS;

    // Values saved earlier: Mana was removed from the archetype since, Armor was a u32 then
    // (resized), Speed was saved as i32 (retyped, same size), Transform must never be written.
    u8 block[SCENE_FIELD_VALUES_SIZE];
    memset(block, 0, sizeof(block));
    u32 health = 250, mana = 9, armorOld = 3, transformBad = 999;
    i32 speedOld = 4;
    c8  title[TITLE_SIZE] = "Knight";
    CHECK(fieldValuesSet(block, "Health", "u32", &health, sizeof(health)));
    CHECK(fieldValuesSet(block, "Title", "c8[32]", title, sizeof(title)));
    CHECK(fieldValuesSet(block, "Mana", "u32", &mana, sizeof(mana)));
    CHECK(fieldValuesSet(block, "Armor", "u32", &armorOld, sizeof(armorOld)));
    CHECK(fieldValuesSet(block, "Speed", "i32", &speedOld, sizeof(speedOld)));
    CHECK(fieldValuesSet(block, "Transform", "", &transformBad, sizeof(transformBad)));

    u32 written = fieldValuesApplyToRow(block, &layout, fields, types, 1, "Player 1");
    printf("(expected 4 WARN above: engine field, no field Mana, Armor resized, Speed retyped)\n");
    CHECK(written == 2);                                          // Health and Title only
    CHECK(healthCol[1] == 250 && healthCol[0] == 0 && healthCol[2] == 0);
    CHECK(strcmp(titleCol[1], "Knight") == 0 && titleCol[0][0] == '\0' && titleCol[2][0] == '\0');
    CHECK(armorCol[1] == 0 && speedCol[1] == 0.0f);
    CHECK(transformCol[0] == 11 && transformCol[1] == 22 && transformCol[2] == 33);

    // Without type names (the standalone runtime) the same-size retype gets through: the
    // documented ceiling. Resized and unknown fields are still skipped.
    written = fieldValuesApplyToRow(block, &layout, fields, NULL, 2, "Player 2");
    printf("(expected 3 WARN above: engine field, no field Mana, Armor resized)\n");
    i32 speedBits = 0;
    memcpy(&speedBits, &speedCol[2], sizeof(speedBits));
    CHECK(written == 3 && healthCol[2] == 250 && speedBits == 4 && armorCol[2] == 0);
    printf("apply to row by name (renamed/removed, resized, retyped, engine field): ok\n");
}

// ---------------------------------------------------------------------------------------------
// Scene file round trip

// A cut-down scene entity: name, archetypeHash and the value block, like the editor's.
enum { SE_NAME, SE_HASH, SE_VALUES, SE_COUNT };
static FieldInfo g_sceneFields[] = {
    {"name",                  MAX_NAME_SIZE,            FIELD_TEMP_COLD},
    {"archetypeHash",         sizeof(u64),              FIELD_TEMP_COLD},
    {SCENE_FIELD_VALUES_NAME, SCENE_FIELD_VALUES_SIZE,  FIELD_TEMP_COLD},
};
static StructLayout g_sceneLayout = {"SceneEntity", g_sceneFields, SE_COUNT};
// The same without the value block: a scene written before v7.
static StructLayout g_oldSceneLayout = {"SceneEntity", g_sceneFields, SE_VALUES};

static void tempPath(c8 *out, u32 outSize, const c8 *name)
{
    snprintf(out, outSize, "%s/%s", g_tempDir, name);
}

static void makeScene(Archetype *arch, StructLayout *layout, u32 count)
{
    memset(arch, 0, sizeof(*arch));
    CHECK(createArchetype(layout, 8, arch));
    void **f = getArchetypeFields(arch, 0);
    for (u32 i = 0; i < count; i++)
    {
        snprintf((c8 *)f[SE_NAME] + (u64)MAX_NAME_SIZE * i, MAX_NAME_SIZE, "Player %u", i);
        ((u64 *)f[SE_HASH])[i] = archetypeHashFromName("Player");
    }
    arch->arena[0].count = count;
    arch->activeChunkCount = 1;
    arch->cachedEntityCount = count;
}

static b8 saveOne(const c8 *path, Archetype *arch)
{
    SceneData sd;
    memset(&sd, 0, sizeof(sd));
    sd.archetypeCount = 1;
    sd.archetypes = arch;
    strncpy(sd.archetypeNames[0], "SceneEntity", MAX_SCENE_NAME - 1);
    return saveScene(path, &sd);
}

static void freeLoaded(SceneData *sd)
{
    // ponytail: the loaded layout's names leak here (as everywhere loadScene is used); fine for a test.
    for (u32 a = 0; a < sd->archetypeCount; a++) destroyArchetype(&sd->archetypes[a]);
}

static i32 loadedField(Archetype *arch, const c8 *name)
{
    for (u32 f = 0; f < arch->layout->count; f++)
        if (strcmp(arch->layout->fields[f].name, name) == 0) return (i32)f;
    return -1;
}

static long fileSize(const c8 *path)
{
    FILE *f = fopen(path, "rb");
    CHECK(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    return size;
}

// Byte offset of entity `row`'s value block in a file written by saveOne with g_sceneLayout.
static long valueBlockOffset(u32 entityCount, u32 row)
{
    long offset = (long)sizeof(SceneFileHeader) + MAX_SCENE_NAME + (long)sizeof(u32)
                + (long)sizeof(FieldFileHeader) * SE_COUNT + (long)sizeof(u32) + 1 + (long)sizeof(u32);
    offset += (long)MAX_NAME_SIZE * entityCount + (long)sizeof(u64) * entityCount;
    return offset + (long)SCENE_FIELD_VALUES_SIZE * row;
}

static void testSceneRoundTrip(void)
{
    c8 path[512];
    tempPath(path, sizeof(path), "entity_data_check.drsc");

    Archetype arch;
    makeScene(&arch, &g_sceneLayout, 2);
    void **f = getArchetypeFields(&arch, 0);
    u8 *block0 = (u8 *)f[SE_VALUES];
    u8 *block1 = block0 + SCENE_FIELD_VALUES_SIZE;
    u32 health = 77;
    f32 speed = 3.25f;
    c8 title[TITLE_SIZE] = "Hero of the day";
    CHECK(fieldValuesSet(block0, "Health", "u32", &health, sizeof(health)));
    CHECK(fieldValuesSet(block0, "Speed", "f32", &speed, sizeof(speed)));
    CHECK(fieldValuesSet(block0, "Title", "c8[32]", title, sizeof(title)));
    health = 1;
    CHECK(fieldValuesSet(block1, "Health", "u32", &health, sizeof(health)));
    CHECK(saveOne(path, &arch));

    SceneData sd = loadScene(path);
    CHECK(sd.archetypeCount == 1);
    Archetype *loaded = &sd.archetypes[0];
    CHECK(archetypeEntityCount(loaded) == 2);
    i32 vf = loadedField(loaded, SCENE_FIELD_VALUES_NAME);
    CHECK(vf >= 0);
    u8 *loadedBlocks = (u8 *)getArchetypeFields(loaded, 0)[vf];
    CHECK(memcmp(loadedBlocks, block0, SCENE_FIELD_VALUES_SIZE * 2) == 0);
    FieldValueList list;
    c8 why[128];
    CHECK(fieldValuesParse(loadedBlocks, &list, why, sizeof(why)) && list.count == 3);
    CHECK(*(f32 *)(loadedBlocks + fieldValuesFind(&list, "Speed")->offset) == 3.25f);
    CHECK(strcmp((c8 *)loadedBlocks + fieldValuesFind(&list, "Title")->offset, "Hero of the day") == 0);
    freeLoaded(&sd);
    printf("scene save/load round trip of values (u32, f32, c8[32]): ok\n");

    // Corrupt entity 1's block in the file: it is dropped loudly, entity 0 keeps its values.
    FILE *file = fopen(path, "r+b");
    CHECK(file);
    long at = valueBlockOffset(2, 1);
    CHECK(fseek(file, at + 2, SEEK_SET) == 0);
    u8 hugeSize[2] = {0xFF, 0x7F};                 // Health's value size: 32767 bytes
    CHECK(fwrite(hugeSize, 1, 2, file) == 2);
    fclose(file);
    sd = loadScene(path);
    printf("(expected 2 ERROR above: entity 'Player 1' data dropped)\n");
    CHECK(sd.archetypeCount == 1);
    loaded = &sd.archetypes[0];
    loadedBlocks = (u8 *)getArchetypeFields(loaded, 0)[loadedField(loaded, SCENE_FIELD_VALUES_NAME)];
    CHECK(memcmp(loadedBlocks, block0, SCENE_FIELD_VALUES_SIZE) == 0);
    for (u32 i = 0; i < SCENE_FIELD_VALUES_SIZE; i++) CHECK(loadedBlocks[SCENE_FIELD_VALUES_SIZE + i] == 0);
    freeLoaded(&sd);
    printf("corrupt value block in a scene file: dropped with ERROR, others kept: ok\n");

    // Cut the file inside entity 1's block: loads, says so, no crash, and the half block
    // that is left is either valid or dropped, never read past.
    CHECK(saveOne(path, &arch));
    long cutAt = valueBlockOffset(2, 1) + 10;
    CHECK(fileSize(path) > cutAt);
    FILE *in = fopen(path, "rb");
    CHECK(in);
    u8 *bytes = (u8 *)malloc((size_t)cutAt);
    CHECK(bytes && fread(bytes, 1, (size_t)cutAt, in) == (size_t)cutAt);
    fclose(in);
    c8 cutPath[512];
    tempPath(cutPath, sizeof(cutPath), "entity_data_check_cut.drsc");
    FILE *out = fopen(cutPath, "wb");
    CHECK(out && fwrite(bytes, 1, (size_t)cutAt, out) == (size_t)cutAt);
    fclose(out);
    free(bytes);
    sd = loadScene(cutPath);
    printf("(expected ERROR above: file cut short)\n");
    if (sd.archetypeCount == 1)
    {
        loaded = &sd.archetypes[0];
        loadedBlocks = (u8 *)getArchetypeFields(loaded, 0)[loadedField(loaded, SCENE_FIELD_VALUES_NAME)];
        CHECK(memcmp(loadedBlocks, block0, SCENE_FIELD_VALUES_SIZE) == 0);
        CHECK(fieldValuesParse(loadedBlocks + SCENE_FIELD_VALUES_SIZE, &list, why, sizeof(why)));
        freeLoaded(&sd);
    }
    printf("truncated scene file: loud, no crash: ok\n");

    CHECK(destroyArchetype(&arch));
    remove(path);
    remove(cutPath);
}

static void testVersion6Scene(void)
{
    c8 path[512];
    tempPath(path, sizeof(path), "entity_data_check_v6.drsc");

    Archetype arch;
    makeScene(&arch, &g_oldSceneLayout, 2);
    CHECK(saveOne(path, &arch));
    CHECK(destroyArchetype(&arch));

    // Make it a version 6 file: the layout already has no value block, as v6 scenes have none.
    FILE *file = fopen(path, "r+b");
    CHECK(file);
    u32 version = 6;
    CHECK(fseek(file, (long)sizeof(u32), SEEK_SET) == 0);
    CHECK(fwrite(&version, sizeof(u32), 1, file) == 1);
    fclose(file);

    SceneData sd = loadScene(path);
    printf("(expected WARN above: version 6 will migrate)\n");
    CHECK(sd.archetypeCount == 1 && archetypeEntityCount(&sd.archetypes[0]) == 2);
    CHECK(loadedField(&sd.archetypes[0], SCENE_FIELD_VALUES_NAME) < 0);   // no values, nothing to check
    CHECK(loadedField(&sd.archetypes[0], "archetypeHash") >= 0);
    freeLoaded(&sd);
    remove(path);
    printf("version 6 scene loads (no values): ok\n");
}

// A scene bigger than one 128 KB chunk loads as one chunk: the editor reads arena[0].count as
// the entity count and indexes fields flat. (The value block made entities 4x bigger, so a
// split now started at a few hundred entities.)
static void testBigSceneOneChunk(void)
{
    const u32 BIG = 300;
    c8 path[512];
    tempPath(path, sizeof(path), "entity_data_check_big.drsc");

    Archetype arch;
    memset(&arch, 0, sizeof(arch));
    CHECK(createArchetype(&g_sceneLayout, BIG, &arch));
    void **f = getArchetypeFields(&arch, 0);
    for (u32 i = 0; i < BIG; i++)
        snprintf((c8 *)f[SE_NAME] + (u64)MAX_NAME_SIZE * i, MAX_NAME_SIZE, "Box %u", i);
    u32 health = 31337;
    CHECK(fieldValuesSet((u8 *)f[SE_VALUES] + (u64)SCENE_FIELD_VALUES_SIZE * (BIG - 1), "Health", "u32",
                         &health, sizeof(health)));
    arch.arena[0].count = BIG;          // the editor's way: every entity counted in chunk 0
    arch.activeChunkCount = 1;
    arch.cachedEntityCount = BIG;
    CHECK(saveOne(path, &arch));
    CHECK(destroyArchetype(&arch));

    SceneData sd = loadScene(path);
    CHECK(sd.archetypeCount == 1);
    Archetype *loaded = &sd.archetypes[0];
    CHECK(loaded->activeChunkCount == 1 && loaded->arena[0].count == BIG);
    void **lf = getArchetypeFields(loaded, 0);
    CHECK(strcmp((c8 *)lf[loadedField(loaded, "name")] + (u64)MAX_NAME_SIZE * (BIG - 1), "Box 299") == 0);
    FieldValueList list;
    c8 why[128];
    const u8 *last = (u8 *)lf[loadedField(loaded, SCENE_FIELD_VALUES_NAME)] + (u64)SCENE_FIELD_VALUES_SIZE * (BIG - 1);
    CHECK(fieldValuesParse(last, &list, why, sizeof(why)) && list.count == 1);
    CHECK(*(const u32 *)(last + list.items[0].offset) == 31337);
    freeLoaded(&sd);
    remove(path);
    printf("scene of %u entities loads as one chunk, last entity's values intact: ok\n", BIG);
}

// A header that claims more archetypes than SceneData can name must be refused, not overrun.
static void testBadArchetypeCount(void)
{
    c8 path[512];
    tempPath(path, sizeof(path), "entity_data_check_bad.drsc");
    FILE *f = fopen(path, "wb");
    CHECK(f);
    SceneFileHeader hdr = {SCENE_MAGIC, SCENE_VERSION, 100000};
    CHECK(fwrite(&hdr, sizeof(hdr), 1, f) == 1);
    fclose(f);
    SceneData sd = loadScene(path);
    printf("(expected ERROR above: 100000 archetypes)\n");
    CHECK(sd.archetypeCount == 0 && sd.archetypes == NULL);
    remove(path);
    printf("bad archetype count refused: ok\n");
}

int main(int argc, char **argv)
{
    if (argc > 1) g_tempDir = argv[1];

    testRoundTripTypes();
    testCorruptBlocks();
    testApplyToRow();
    testSceneRoundTrip();
    testVersion6Scene();
    testBigSceneOneChunk();
    testBadArchetypeCount();
    printf("ALL PASSED\n");
    return 0;
}
