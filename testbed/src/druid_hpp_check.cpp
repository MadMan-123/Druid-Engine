// Self-check for include/druid.hpp. Build line is in the comment at the bottom.
#define DRUID_SYSTEM_EXPORT
#include <druid.hpp>
#include <cassert>
#include <cstdio>
#include <cstring>

struct Enemy
{
    b8 Alive;
    [[=druid::hot]] f32 PositionX;
    [[=druid::hot]] f32 PositionY;
    [[=druid::hot]] f32 PositionZ;
    Vec4 Rotation;
    Vec3 Scale;
    u32  ModelID;
    f32  Health;
    c8   Name[32];
};
DRUID_ARCHETYPE(Enemy)

static_assert(druid::hasAliveFirst<Enemy>());

// The same archetype written the C way, to prove both tables agree.
#define ENEMYC_FIELDS(FIELD) \
    FIELD(ENEMYC_ALIVE, "Alive", b8, COLD) \
    FIELD(ENEMYC_POSITION_X, "PositionX", f32, HOT) \
    FIELD(ENEMYC_POSITION_Y, "PositionY", f32, HOT) \
    FIELD(ENEMYC_POSITION_Z, "PositionZ", f32, HOT) \
    FIELD(ENEMYC_ROTATION, "Rotation", Vec4, COLD) \
    FIELD(ENEMYC_SCALE, "Scale", Vec3, COLD) \
    FIELD(ENEMYC_MODEL_ID, "ModelID", u32, COLD) \
    FIELD(ENEMYC_HEALTH, "Health", f32, COLD) \
    FIELD(ENEMYC_NAME, "Name", c8[32], COLD)
extern "C" {
DECLARE_ARCHETYPE(EnemyC, ENEMYC_FIELDS)
DEFINE_ARCHETYPE(EnemyC, ENEMYC_FIELDS)
}

// What the generator writes for an archetype: a struct of column pointers and a function
// that fills it. Only Health here, by hand, so the check needs no generated files.
struct EnemyHealthChunk
{
    f32 *Health;
    u32  count;
};

static EnemyHealthChunk enemyHealthChunk(Archetype *arch, u32 chunkIndex)
{
    EnemyHealthChunk chunk;
    memset(&chunk, 0, sizeof(chunk));
    if (!arch || chunkIndex >= arch->arenaCount) return chunk;
    chunk.Health = (f32 *)arch->arena[chunkIndex].fields[ENEMYC_HEALTH];
    chunk.count  = arch->arena[chunkIndex].count;
    return chunk;
}

// A generated C++ archetype: the chunk struct is the only field list. Buffered (Alive first),
// hot and cold tags, and a 256-byte text column.
typedef struct ScoutChunk
{
    DRUID_COLD b8          *Alive;
    DRUID_HOT  TransformID *Transform;
    DRUID_HOT  RenderID    *Render;
    DRUID_COLD c8          (*Title)[256];
    DRUID_HOT  Vec3        *Velocity;
    DRUID_COLD f32         *Health;
    u32 count;      // entities in this chunk (not a field)
} ScoutChunk;
DRUID_ARCHETYPE_DEFINE(Scout)
DRUID_CHUNK_FN(Scout, scout)
DRUID_CHUNK_RANGE(Scout, scout)

// The same archetype written the C way.
#define SCOUTC_FIELDS(FIELD) \
    FIELD(SCOUTC_ALIVE,     "Alive",     b8,          COLD) \
    FIELD(SCOUTC_TRANSFORM, "Transform", TransformID, HOT) \
    FIELD(SCOUTC_RENDER,    "Render",    RenderID,    HOT) \
    FIELD(SCOUTC_TITLE,     "Title",     c8[256],     COLD) \
    FIELD(SCOUTC_VELOCITY,  "Velocity",  Vec3,        HOT) \
    FIELD(SCOUTC_HEALTH,    "Health",    f32,         COLD)
extern "C" {
DECLARE_ARCHETYPE(ScoutC, SCOUTC_FIELDS)
DEFINE_ARCHETYPE(ScoutC, SCOUTC_FIELDS)
}

static_assert(druid::chunkFieldCount<ScoutChunk>() == 6);
static_assert(druid::chunkEndsWithCount<ScoutChunk>());
static_assert(druid::chunkColumnsArePointers<ScoutChunk>());
static_assert(druid::chunkAliveIsFirstIfPresent<ScoutChunk>());

static void checkChunkStructLayout()
{
    // A chunk struct builds the same layout as the X-macro: name, order, sizes, temperatures.
    assert(strcmp(Scout_layout.name, "Scout") == 0);
    assert(Scout_layout.count == ScoutC_layout.count);
    for (u32 i = 0; i < Scout_layout.count; i++)
    {
        assert(strcmp(Scout_layout.fields[i].name, ScoutC_layout.fields[i].name) == 0);
        assert(Scout_layout.fields[i].size == ScoutC_layout.fields[i].size);
        assert(Scout_layout.fields[i].temperature == ScoutC_layout.fields[i].temperature);
    }
    assert(Scout_layout.fields[3].size == 256);                       // c8 (*Title)[256]
    assert(Scout_layout.fields[0].size == 1);                         // Alive
    assert(Scout_layout.fields[4].temperature == FIELD_TEMP_HOT);     // DRUID_HOT
    assert(Scout_layout.fields[5].temperature == FIELD_TEMP_COLD);    // DRUID_COLD

    // Fill a chunk without per-field code, through the layout built from the struct.
    Archetype arch = {};
    FLAG_SET(arch.flags, ARCH_BUFFERED);
    arch.poolCapacity = 8;
    assert(createArchetype(&Scout_layout, 8, &arch));
    ArchetypeSpawnData s = archetypeSpawnIn(&arch);
    assert(s.fields);

    ScoutChunk chunk = scoutChunk(&arch, s.chunkIdx);
    assert(chunk.count >= 1);
    assert(chunk.Alive == (b8 *)s.fields[SCOUTC_ALIVE] && chunk.Alive[s.localIdx]);
    assert(chunk.Title == (c8 (*)[256])s.fields[SCOUTC_TITLE]);
    assert(chunk.Velocity == (Vec3 *)s.fields[SCOUTC_VELOCITY]);
    strcpy(chunk.Title[s.localIdx], "scout");
    chunk.Health[s.localIdx] = 5.0f;
    assert(strcmp(((c8 (*)[256])s.fields[SCOUTC_TITLE])[s.localIdx], "scout") == 0);

    u32 visited = 0;
    f32 healthSum = 0.0f;
    for (ScoutChunk c : scoutChunks(&arch))
    {
        visited++;
        for (u32 i = 0; i < c.count; i++) healthSum += c.Health[i];
    }
    assert(visited == arch.activeChunkCount && healthSum == 5.0f);
    assert(destroyArchetype(&arch));
    printf("chunk struct layout: ok (%u fields)\n", Scout_layout.count);
}

int main()
{
    // 1. operators
    Vec3 a = {1, 2, 3}, b = {4, 5, 6};
    Vec3 c = a + b * 2.0f;
    assert((c == Vec3{9, 12, 15}));
    c -= a;
    assert((c == Vec3{8, 10, 12}));
    Mat4 m = mat4Identity() * mat4Identity();
    Vec4 v = m * Vec4{1, 2, 3, 1};
    assert((v == Vec4{1, 2, 3, 1}));

    // 2. reflected layout equals the C macro layout
    assert(Enemy_layout.count == EnemyC_layout.count);
    for (u32 i = 0; i < Enemy_layout.count; i++)
    {
        assert(strcmp(Enemy_layout.fields[i].name, EnemyC_layout.fields[i].name) == 0);
        assert(Enemy_layout.fields[i].size == EnemyC_layout.fields[i].size);
        assert(Enemy_layout.fields[i].temperature == EnemyC_layout.fields[i].temperature);
    }

    // 3. real archetype round trip through the engine
    MemoryConfig memCfg = memDefaultConfig();
    assert(memorySystemInit(&memCfg));
    Archetype arch = {};
    FLAG_SET(arch.flags, ARCH_BUFFERED);
    assert(createArchetype(&Enemy_layout, 64, &arch));
    ArchetypeSpawnData s = archetypeSpawnIn(&arch);
    assert(s.fields);

    druid::Columns<Enemy> e = druid::columns<Enemy>(&arch, s.chunkIdx);
    e.Health[s.localIdx]    = 42.0f;
    e.PositionY[s.localIdx] = 3.0f;
    e.Scale[s.localIdx]     = Vec3{1, 1, 1} * 2.0f;
    strcpy(e.Name[s.localIdx], "rat");

    void **raw = getArchetypeFields(&arch, s.chunkIdx);
    assert(((f32 *)raw[ENEMYC_HEALTH])[s.localIdx] == 42.0f);
    assert(((f32 *)raw[ENEMYC_POSITION_Y])[s.localIdx] == 3.0f);
    assert(((Vec3 *)raw[ENEMYC_SCALE])[s.localIdx].x == 2.0f);
    assert(e.Alive[s.localIdx]);
    assert(strcmp(((c8 (*)[32])raw[ENEMYC_NAME])[s.localIdx], "rat") == 0);

    druid::Columns<Enemy> none = druid::columns<Enemy>(&arch, 9999);
    assert(none.Health == nullptr);

    // 4. ChunkRange: the range-for the generated <name>Chunks(arch) functions hand out.
    u32 visitedChunks = 0;
    f32 healthSum     = 0.0f;
    for (EnemyHealthChunk chunk : druid::ChunkRange<EnemyHealthChunk>{&arch, enemyHealthChunk})
    {
        visitedChunks++;
        for (u32 i = 0; i < chunk.count; i++) healthSum += chunk.Health[i];
    }
    assert(visitedChunks == arch.activeChunkCount);
    assert(healthSum == 42.0f);
    druid::ChunkRange<EnemyHealthChunk> noArch{nullptr, enemyHealthChunk};
    for (EnemyHealthChunk chunk : noArch) { (void)chunk; assert(false); }   // NULL archetype: zero chunks

    // 5. a chunk struct builds a layout equal to the X-macro one, and fills without per-field code
    checkChunkStructLayout();

    printf("druid.hpp self-check passed (%u fields)\n", Enemy_layout.count);
    return 0;
}

// Build and run from A:/Dev/Druid in Git Bash (bin/ first on PATH so its libdruid.dll wins):
//   g++ -std=c++26 -freflection -Wall -Wextra -Iinclude -Iinclude/GL -Iinclude/SDL3 testbed/src/druid_hpp_check.cpp bin/libdruid.dll.a -o <out>/druid_hpp_check.exe
//   PATH="/a/Dev/Druid/bin:/c/msys64/ucrt64/bin:$PATH" <out>/druid_hpp_check.exe
