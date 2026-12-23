#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include <GL/glew.h>

#include <assimp/material.h>

// Forward declarations for Assimp structures
struct aiScene;
struct aiMaterial;

//=====================================================================================================================
// Unsigned int types.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

// Signed int types.
typedef signed char i8;
typedef signed short i16;
typedef signed int i32;
typedef signed long long i64;

// Character types
typedef char c8;

// Floating point types
typedef float f32;
typedef double f64;

// Boolean types
typedef int b32;
typedef bool b8;

// Compile-time assertion macro
#ifdef __cplusplus
#define STATIC_ASSERT(COND, MSG) static_assert(COND, MSG)
#else
#define STATIC_ASSERT(COND, MSG) _Static_assert(COND, MSG)
#endif

// Ensure all types are of the correct size.
STATIC_ASSERT(sizeof(u8) == 1, "Expected u8 to be 1 byte.");
STATIC_ASSERT(sizeof(u16) == 2, "Expected u16 to be 2 bytes.");
STATIC_ASSERT(sizeof(u32) == 4, "Expected u32 to be 4 bytes.");
STATIC_ASSERT(sizeof(u64) == 8, "Expected u64 to be 8 bytes.");

STATIC_ASSERT(sizeof(i8) == 1, "Expected i8 to be 1 byte.");
STATIC_ASSERT(sizeof(i16) == 2, "Expected i16 to be 2 bytes.");
STATIC_ASSERT(sizeof(i32) == 4, "Expected i32 to be 4 bytes.");
STATIC_ASSERT(sizeof(i64) == 8, "Expected i64 to be 8 bytes.");

STATIC_ASSERT(sizeof(f32) == 4, "Expected f32 to be 4 bytes.");
STATIC_ASSERT(sizeof(f64) == 8, "Expected f64 to be 8 bytes.");

// Platform detection
#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__)
#define PLATFORM_WINDOWS 1
#ifndef _WIN32
#error "64-bit is required on Windows!"
#endif
#elif defined(__linux__) || defined(__gnu_linux__)
// Linux OS
#define PLATFORM_LINUX 1
#if defined(__ANDROID__)
#define PLATFORM_ANDROID 1
#endif
#elif defined(__unix__)
// Catch anything not caught by the above.
#define PLATFORM_UNIX 1
#elif defined(_POSIX_VERSION)
// Posix
#define PLATFORM_POSIX 1
#elif __APPLE__
// Apple platforms
#define PLATFORM_APPLE 1
#include <TargetConditionals.h>
#if TARGET_IPHONE_SIMULATOR
// iOS Simulator
#define PLATFORM_IOS 1
#define PLATFORM_IOS_SIMULATOR 1
#elif TARGET_OS_IPHONE
#define PLATFORM_IOS 1
// iOS device
#elif TARGET_OS_MAC
// Other kinds of Mac OS
#else
#error "Unknown Apple platform"
#endif
#else
#error "Unknown platform!"
#endif

#ifdef _WIN32
#ifdef DRUID_EXPORT
#define DAPI __declspec(dllexport)
#else
#define DAPI __declspec(dllimport)
#endif
#else
#ifdef DRUID_EXPORT
#define DAPI __attribute__((visibility("default")))
#else
#define DAPI
#endif
#endif

// System DLL export macro — used by generated archetype code.
// All archetype .c/.cpp files in a project link into ONE "game" DLL, so
// DRUID_SYSTEM_EXPORT must be set for the whole game target (CMake:
// target_compile_definitions(game PRIVATE DRUID_SYSTEM_EXPORT)) rather than
// per-file — otherwise a system that #includes another archetype's header
// resolves DSAPI to dllimport for a symbol that actually lives in the same
// DLL, which fails to link. game_standalone / other binaries that only
// consume the DLL from outside should leave DRUID_SYSTEM_EXPORT undefined
// so they correctly dllimport instead.
#ifdef DRUID_SYSTEM_EXPORT
  #ifdef _WIN32
    #define DSAPI __declspec(dllexport)
  #else
    #define DSAPI __attribute__((visibility("default")))
  #endif
#else
  #ifdef _WIN32
    #define DSAPI __declspec(dllimport)
  #else
    #define DSAPI
  #endif
#endif

#ifndef RELEASE_BUILD
#define RELEASE_BUILD 0
#endif

#ifndef DEBUG_RESOURCES
#define DEBUG_RESOURCES 0
#endif


#ifdef __cplusplus
extern "C"
{
#endif

//=====================================================================================================================
// Logging system
#define LOG_BUFFER_SIZE 1024
#define LOG_INFO_ENABLED 1
#define LOG_WARNING_ENABLED 1
#define LOG_ERROR_ENABLED 1
#define LOG_DEBUG_ENABLED 1
#define LOG_TRACE_ENABLED 1

#if RELEASE_BUILD == 1
#define LOG_DEBUG_ENABLED 0
#define LOG_TRACE_ENABLED 0
#endif

    typedef enum LogLevel
    {
        LOG_FATAL = 0,
        LOG_ERROR,
        LOG_WARNING,
        LOG_INFO,
        LOG_DEBUG,
        LOG_TRACE,
        LOG_MAX
    } LogLevel;

    b8 initLogging();
    void shutdownLogging();

    // Where a log line came from. The editor's Output panel filters on this, so
    // game messages are not buried under engine internals (and the other way round).
    typedef enum LogSource
    {
        LOG_SRC_ENGINE = 0,     // code compiled into libdruid.dll
        LOG_SRC_GAME,           // code compiled into a game project
        LOG_SRC_APP,            // the host program: the editor, a test, a standalone main
        LOG_SRC_BUILD,          // compiler output; only the editor adds these
        LOG_SRC_MAX
    } LogSource;

    // The source is decided at compile time by which module the file belongs to,
    // so INFO / WARN / ERROR need no extra argument. The engine build defines
    // DRUID_EXPORT; a game project defines GAME_EXPORT. (DRUID_SYSTEM_EXPORT
    // cannot be used for this: the editor defines it too.)
#if defined(DRUID_EXPORT)
#define DRUID_LOG_SOURCE LOG_SRC_ENGINE
#elif defined(GAME_EXPORT)
#define DRUID_LOG_SOURCE LOG_SRC_GAME
#else
#define DRUID_LOG_SOURCE LOG_SRC_APP
#endif

    // Optional extra sinks, used when useCustomOutputSrc is true. Lines still go
    // to the terminal as well. logOutputSrcEx also receives the source; if both
    // are set, only logOutputSrcEx is called.
    DAPI extern void (*logOutputSrc)(LogLevel level, const c8 *msg);
    DAPI extern void (*logOutputSrcEx)(LogSource source, LogLevel level, const c8 *msg);
    DAPI extern b8 useCustomOutputSrc;

    DAPI void logOutputFrom(LogSource source, LogLevel level, const c8 *message, ...);
    // Kept for code built against an older header. Its lines count as LOG_SRC_APP.
    DAPI void logOutput(LogLevel level, const c8 *message, ...);

#define FATAL(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_FATAL, message, ##__VA_ARGS__)
#define ERROR(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_ERROR, message, ##__VA_ARGS__)
#define WARN(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_WARNING, message, ##__VA_ARGS__)
#define INFO(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_INFO, message, ##__VA_ARGS__)
#define DEBUG(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_DEBUG, message, ##__VA_ARGS__)
#define TRACE(message, ...) logOutputFrom(DRUID_LOG_SOURCE, LOG_TRACE, message, ##__VA_ARGS__)

    //=====================================================================================================================
    // Bitwise flag utilities
    #define FLAG_SET(value,flagIndex) ((value) |= (1 << (flagIndex)))
    #define FLAG_CLEAR(value,flagIndex) ((value) &= ~(1 << (flagIndex)))
    #define FLAG_CHECK(value,flagIndex) (((value) >> (flagIndex)) & 1)



    //=====================================================================================================================
    // MATHS
    typedef struct
    {
        i32 x, y;
    } Vec2i;

    typedef struct
    {
        i32 x, y, z;
    } Vec3i;

    typedef struct
    {
        f32 x, y;
    } Vec2;

    typedef struct
    {
        f32 x, y, z;
    } Vec3;

    typedef struct
    {
        f32 x, y, z, w;
    } Vec4;

    typedef struct
    {
        f32 m[4][4];
    } Mat4;

    typedef struct
    {
        f32 m[3][3];
    } Mat3;

    // 2D vector methods
    DAPI Vec2 v2Add(Vec2 a, Vec2 b);
    DAPI Vec2 v2Sub(Vec2 a, Vec2 b);
    DAPI Vec2 v2Scale(Vec2 a, f32 b);
    DAPI Vec2 v2Mul(Vec2 a, Vec2 b);
    DAPI f32 v2Mag(Vec2 a);
    DAPI f32 v2Dis(Vec2 a, Vec2 b);
    DAPI Vec2i v2Tov2i(Vec2 a);
    DAPI Vec2 v2iTov2(Vec2i a);
    DAPI Vec2 v2Div(Vec2 a, f32 b);
    DAPI f32 v2Dot(Vec2 a, Vec2 b);

    DAPI b8 v2Equal(Vec2 a, Vec2 b);

    // 3D vector methods

    DAPI Vec3 v3Add(Vec3 a, Vec3 b);
    DAPI Vec3 v3Sub(Vec3 a, Vec3 b);
    DAPI Vec3 v3Scale(Vec3 a, f32 b);
    DAPI Vec3 v3Mul(Vec3 a, Vec3 b);
    DAPI f32 v3Mag(Vec3 a);
    DAPI f32 v3Dis(Vec3 a, Vec3 b);
    DAPI Vec3i v3Tov3i(Vec3 a);
    DAPI Vec3 v3iTov3(Vec3i a);
    DAPI Vec3 v3Div(Vec3 a, f32 b);
    DAPI Vec3 v3Norm(Vec3 a);
    DAPI Vec3 v3Cross(Vec3 a, Vec3 b);
    DAPI b8 v3Equal(Vec3 a, Vec3 b);
    DAPI f32 v3Dot(Vec3 a, Vec3 b);

    // Quaternions
    // Quaternion operations
    DAPI Vec4 quatIdentity();
    DAPI Vec4 quatFromAxisAngle(Vec3 axis, f32 angle);
    DAPI Vec4 quatMul(Vec4 q1, Vec4 q2);
    DAPI Vec4 quatNormalize(Vec4 q);
    DAPI Vec3 quatRotateVec3(Vec4 q, Vec3 v);
    DAPI Mat4 quatToRotationMatrix(Vec4 q);
    DAPI Vec3 quatTransform(Vec4 q, Vec3 v);

    DAPI Vec4 quatConjugate(const Vec4 q);
    DAPI Vec4 quatFromEuler(const Vec3 axis);
    DAPI Vec3 eulerFromQuat(Vec4 quat);
    // How far q turns about the up (Y) axis, in radians, from -PI to PI. Any tilt is ignored.
    // The opposite of quatFromAxisAngle(v3Up, angle): quatYaw of that gives angle back.
    DAPI f32  quatYaw(Vec4 q);
    DAPI Vec4 quatSlerp(Vec4 q0, Vec4 q1, f32 t);

    // Matrix methods
    DAPI void matAdd(f32 **a, f32 **b, Vec2i aSize);
    DAPI void matSub(f32 **a, f32 **b, Vec2i aSize);
    DAPI void matDiv(f32 **a, f32 **b, Vec2i aSize);
    DAPI void matMul(f32 **a, f32 **b, Vec2i aSize);
    DAPI void matScale(f32 **a, f32 b, Vec2i aSize);

    // creates a heap allocated matrix, try avoid using this
    // TODO: refactor this
    DAPI f32 **matCreate(Vec2i size);
    DAPI void freeMat(f32 **mat, Vec2i size);

    DAPI Mat4 mat4LookAt(Vec3 eye, Vec3 target, Vec3 up);

    DAPI Mat4 mat4Perspective(f32 fovRadians, f32 aspect, f32 nearZ, f32 farZ);
    DAPI Mat4 mat4Ortho(f32 left, f32 right, f32 bottom, f32 top, f32 nearClip, f32 farClip);
    // Identity and Zero
    DAPI Mat4 mat4Identity(void);
    DAPI Mat4 mat4Zero(void);

    // Transformation matrices
    DAPI Mat4 mat4Translate(Mat4 in, Vec3 translation);
    DAPI Mat4 mat4Scale(f32 scale);
    DAPI Mat4 mat4ScaleVec(Vec3 scale);
    DAPI Mat4 mat4ScaleVal(Mat4 a, f32 scale);
    DAPI Mat4 mat4RotateX(f32 angleRadians);
    DAPI Mat4 mat4RotateY(f32 angleRadians);
    DAPI Mat4 mat4Rotate(f32 angleRadians, Vec3 axis);

    // Matrix math
    DAPI Mat4 mat4Mul(Mat4 a, Mat4 b);
    DAPI Mat4 mat4Add(Mat4 a, Mat4 b);
    DAPI Mat4 mat4Sub(Mat4 a, Mat4 b);
    DAPI Mat4 mat4ScaleMatrix(Mat4 a, f32 scale);

    // Vector transformation
    DAPI Vec4 mat4TransformVec4(Mat4 m, Vec4 v);
    DAPI Vec3 mat4TransformPoint(Mat4 m, Vec3 p);
    DAPI Vec3 mat4TransformDirection(Mat4 m, Vec3 d);

    // Determinant and Inverse
    DAPI f32 mat4Determinant(Mat4 m);
    DAPI Mat4 mat4Inverse(Mat4 m);

    DAPI Mat4 mat4Perspective(f32 fovRadians, f32 aspect, f32 nearZ, f32 farZ);
    DAPI Mat4 mat4Ortho(f32 left, f32 right, f32 bottom, f32 top, f32 nearClip, f32 farClip);
    DAPI Mat3 mat4ToMat3(const Mat4 m4);
    DAPI Mat4 mat3ToMat4(const Mat3 m3);
    // helper tools
    DAPI f32 clamp(f32 value, f32 minVal, f32 maxVal);
    DAPI f32 degrees(f32 radians);
    DAPI f32 radians(f32 degrees);

    DAPI f32 lerp(f32 a, f32 b, f32 t);
    // Straight-line blend between two vectors: t = 0 gives a, t = 1 gives b,
    // 0.5 is half way. t is not clamped, so values outside 0..1 go past the ends.
    DAPI Vec2 v2Lerp(Vec2 a, Vec2 b, f32 t);
    DAPI Vec3 v3Lerp(Vec3 a, Vec3 b, f32 t);
    DAPI Vec4 v4Lerp(Vec4 a, Vec4 b, f32 t);    // for colours; use quatSlerp for rotations
    // constants
    #define PI 3.14159265358979323846f
    #define PI_HALFRES 3.14159265f
    #define PI_QUATERRES 3.14f
    static const Vec3 v3Zero = {0.0f, 0.0f, 0.0f};
    static const Vec3 v3One = {1.0f, 1.0f, 1.0f};

    static const Vec3 v3Up = {0.0f, 1.0f, 0.0f};
    static const Vec3 v3Down = {0.0f, -1.0f, 0.0f};

    static const Vec3 v3Right = {1.0f, 0.0f, 0.0f};
    static const Vec3 v3Left = {-1.0f, 0.0f, 0.0f};

    static const Vec3 v3Forward = {0.0f, 0.0f, -1.0f};
    static const Vec3 v3Back = {0.0f, 0.0f, 1.0f};

    //=====================================================================================================================
    // SIMD — generic SoA f32 array operations. Out may alias in. SSE2 internally.

    DAPI void simdAdd(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdSub(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdMul(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdDiv(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdMadd(const f32 *a, const f32 *b, const f32 *c, f32 *out, u32 count);
    DAPI void simdNeg(const f32 *a, f32 *out, u32 count);
    DAPI void simdAbs(const f32 *a, f32 *out, u32 count);
    DAPI void simdMin(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdMax(const f32 *a, const f32 *b, f32 *out, u32 count);
    DAPI void simdSqrt(const f32 *a, f32 *out, u32 count);
    DAPI void simdRsqrt(const f32 *a, f32 *out, u32 count);
    DAPI void simdRcp(const f32 *a, f32 *out, u32 count);

    DAPI void simdAddScalar(const f32 *a, f32 s, f32 *out, u32 count);
    DAPI void simdMulScalar(const f32 *a, f32 s, f32 *out, u32 count);
    DAPI void simdClampScalar(const f32 *a, f32 lo, f32 hi, f32 *out, u32 count);
    DAPI void simdLerp(const f32 *a, const f32 *b, f32 t, f32 *out, u32 count);

    DAPI void simdDot3(const f32 *ax, const f32 *ay, const f32 *az,
                       const f32 *bx, const f32 *by, const f32 *bz, f32 *out, u32 count);
    DAPI void simdCross3(const f32 *ax, const f32 *ay, const f32 *az,
                         const f32 *bx, const f32 *by, const f32 *bz,
                         f32 *outX, f32 *outY, f32 *outZ, u32 count);
    DAPI void simdNormalize3(const f32 *inX, const f32 *inY, const f32 *inZ,
                             f32 *outX, f32 *outY, f32 *outZ, u32 count);
    DAPI void simdLengthSq3(const f32 *ax, const f32 *ay, const f32 *az, f32 *out, u32 count);
    DAPI void simdLength3(const f32 *ax, const f32 *ay, const f32 *az, f32 *out, u32 count);

    DAPI f32 simdSum(const f32 *a, u32 count);
    DAPI f32 simdMinReduce(const f32 *a, u32 count);
    DAPI f32 simdMaxReduce(const f32 *a, u32 count);

    //=====================================================================================================================
    // File IO
    #define MAX_PATH_LENGTH 512
    typedef struct{
    c8 path[MAX_PATH_LENGTH];
    u8 *data;
    u32 size;
    } FileData;

    DAPI FileData* loadFile(const c8 *filePath);
    DAPI void freeFileData(FileData* fileData);
    DAPI b8 writeFile(const c8 *filePath, const u8 *data, u32 size);
    DAPI b8 fileExists(const c8 *filePath);
    DAPI c8** listFilesInDirectory(const c8 *directory, u32 *outCount);
    DAPI void normalizePath(c8 *path);

    // Returns true if the given path is an existing directory.
    DAPI b8 dirExists(const c8 *path);
    // Creates a directory and all intermediate parents (like mkdir -p).
    // Returns true on success or if the directory already exists.
    DAPI b8 createDir(const c8 *path);
   
    //=====================================================================================================================
    // Platform OS layer
    // Wraps Windows / Linux specific calls so the rest of the engine stays clean.

    // shared library (DLL / .so)
    DAPI void *platformLibraryLoad(const c8 *path);
    DAPI void  platformLibraryFree(void *handle);
    DAPI void *platformLibrarySymbol(void *handle, const c8 *name);

    // file operations that need OS calls
    DAPI b8   platformFileCopy(const c8 *src, const c8 *dst);
    DAPI b8   platformFileDelete(const c8 *path);
    DAPI void platformDirCopyRecursive(const c8 *src, const c8 *dst);

    // process / pipe
    DAPI void *platformPipeOpen(const c8 *command);
    DAPI i32   platformPipeClose(void *pipe);

    // executable info
    DAPI void platformGetExePath(c8 *out, u32 size);

    //=====================================================================================================================
    // DLL loader — unified API
    // One set of functions for loading any Druid DLL (game plugins, ECS systems,
    // etc.). Handles the temp-copy trick so the original file isn't locked.

    typedef struct
    {
        void *handle;                   // OS library handle
        c8    loadedPath[MAX_PATH_LENGTH]; // temp-copy path for cleanup
        b8    loaded;
    } DLLHandle;

    // load a shared library into handle, copying it to a temp file first
    DAPI b8   dllLoad(const c8 *dllPath, DLLHandle *out);
    // look up an exported symbol by name
    DAPI void *dllSymbol(DLLHandle *handle, const c8 *name);
    // unload and clean up the temp copy
    DAPI void  dllUnload(DLLHandle *handle);



    //=====================================================================================================================
    // Arenas

    typedef struct
    {
        void *data;
        u64 size;
        u64 used;
    } Arena;

    DAPI b8 arenaCreate(Arena *arena, u64 maxSize);
    DAPI void *aalloc(Arena *arena, u64 size);
    DAPI void arenaDestroy(Arena *arena);

    //=====================================================================================================================
    // Memory System
    //
    // Single OS allocation (VirtualAlloc/mmap) at startup, split into arenas.
    // Each subsystem gets its own bump arena carved from the one block.
    // Per-tag byte tracking for editor visibility.

    typedef enum
    {
        MEM_TAG_UNKNOWN,
        MEM_TAG_ARRAY,
        MEM_TAG_ARENA,
        MEM_TAG_BUFFER,
        MEM_TAG_STRING,
        MEM_TAG_ECS,
        MEM_TAG_ARCHETYPE,
        MEM_TAG_SCENE,
        MEM_TAG_RENDERER,
        MEM_TAG_TEXTURE,
        MEM_TAG_MESH,
        MEM_TAG_SHADER,
        MEM_TAG_MATERIAL,
        MEM_TAG_PHYSICS,
        MEM_TAG_TEMP,
        MEM_TAG_EDITOR,
        MEM_TAG_GAME,
        MEM_TAG_MODEL,
        MEM_TAG_GEOMETRY_BUFFER,
        MEM_TAG_AUDIO,
        MEM_TAG_APPLICATION,
        MEM_TAG_MAX
    } MemTag;

    // Top-level arena identifiers — each is a bump region in the single mmap
    typedef enum
    {
        MEM_ARENA_GENERAL,    // unknown, array, arena, buffer, string, temp, editor, game
        MEM_ARENA_ECS,        // ecs, archetype, scene
        MEM_ARENA_RENDERER,   // renderer, texture, mesh, shader, material
        MEM_ARENA_PHYSICS,    // physics
        MEM_ARENA_FRAME,      // scratch — reset every frame
        MEM_ARENA_COUNT
    } MemArenaID;

    #define MEM_ALIGNMENT 16

    // Configurable arena sizes — saved/loaded from project config
    typedef struct
    {
        u64 totalMB;
        u64 arenaMB[MEM_ARENA_COUNT];
    } MemoryConfig;

    typedef struct
    {
        u64    totalSize;          // total OS allocation
        void  *block;              // base pointer (VirtualAlloc/mmap)
        Arena  arenas[MEM_ARENA_COUNT];

        // Per-tag stats
        u64 taggedAllocs[MEM_TAG_MAX];
        u64 taggedAllocsFrame[MEM_TAG_MAX];
        u64 taggedFreesFrame[MEM_TAG_MAX];
        u64 totalAllocated;
        u32 allocCount;
    } MemorySystem;

    // Lifecycle
    DAPI MemoryConfig memDefaultConfig(void);
    DAPI b8   memorySystemInit(MemoryConfig *config);
    DAPI void memorySystemShutdown(void);
    DAPI void memorySystemReset(void);            // zero all arenas — all prior pointers become invalid
    DAPI void memArenaReset(MemArenaID arena);    // zero one arena's bump pointer (all prior pointers in that arena become invalid)

    // Allocator — routes to the arena mapped by tag
    DAPI void *dalloc(u64 size, MemTag tag);
    DAPI void  dfree(void *block, u64 size, MemTag tag);

    // Frame allocator (linear bump, reset per frame)
    DAPI void *frameAlloc(u64 size);
    DAPI void  frameReset(void);

    // Convenience macros
    #define DALLOC_TYPE(type, tag)             (type *)dalloc(sizeof(type), tag)
    #define DFREE_TYPE(ptr, type, tag)         dfree(ptr, sizeof(type), tag)
    #define DALLOC_ARRAY(type, count, tag)     (type *)dalloc(sizeof(type) * (count), tag)
    #define DFREE_ARRAY(ptr, type, count, tag) dfree(ptr, sizeof(type) * (count), tag)

    // Stats / editor queries
    DAPI const c8 *memGetTagName(MemTag tag);
    DAPI const c8 *memGetArenaName(MemArenaID arena);
    DAPI u64  memGetTagUsage(MemTag tag);
    DAPI u64  memGetArenaUsed(MemArenaID arena);
    DAPI u64  memGetArenaSize(MemArenaID arena);
    DAPI u64  memGetTotalUsed(void);
    DAPI u64  memGetTotalSize(void);
    DAPI u32  memGetAllocCount(void);
    DAPI void memResetFrameStats(void);

    // Config file (simple key=value text)
    DAPI b8 memSaveConfig(const c8 *path, const MemoryConfig *cfg);
    DAPI b8 memLoadConfig(const c8 *path, MemoryConfig *cfg);

    DAPI extern MemorySystem *g_memory;

    //=====================================================================================================================
    // Hash Map

    // Thank you Jacob Sorber for your video on hash tables in C

#define MAX__NAME 256

    typedef struct
    {
        void *key;     // pointer to key data
        void *value;   // pointer to value data
        b8 occupied; // whether this slot is in use
    } Pair;

    typedef struct
    {
        u32 capacity;
        u32 count;
        Pair *pairs;
        u32 keySize;
        u32 valueSize;
        Arena *arena;

        u32 (*hashFunc)(const void *key, u32 capacity);
        b8 (*equalsFunc)(const void *keyA, const void *keyB);
    } HashMap;

    DAPI b8 createMap(HashMap *map, u32 capacity, u32 keySize, u32 valueSize,
                        u32 (*hashFunc)(const void *, u32),
                        b8 (*equalsFunc)(const void *, const void *));
    DAPI u32 hash(c8 *name, u32 mapSize);
    DAPI void printMap(HashMap *map);
    DAPI b8 insertMap(HashMap *map, const void *key, const void *value);
    DAPI void destroyMap(HashMap *map);

    DAPI b8 findInMap(HashMap *map, const void *key, void *outValue);

    //=====================================================================================================================
    // SOA ECS
    typedef enum
    {
        FIELD_TEMP_COLD = 0,   // default — not accessed in hot loops
        FIELD_TEMP_HOT  = 1,   // accessed every frame in inner loops (physics, transforms)
    } FieldTemperature;

    typedef struct
    {
        const c8 *name;
        u32 size;
        FieldTemperature temperature;   // hot/cold classification for cache-aware layout
    } FieldInfo;

    typedef struct
    {
        const c8 *name;
        FieldInfo *fields;
        u32 count;
    } StructLayout;

    typedef struct
    {
        u32 count;
        u32 entityCount;
        u32 entitySize;     // cached entity size to avoid layout dependency on destroy
        u32 fieldCount;     // cached layout->count so freeEntityArenaChunk doesn't need layout
        StructLayout *layout;
        void *data;
        void **fields;
        b8   ownsData;      // false when chunk is a view into archetype block
    } EntityArena;

    // Chunk system constants
    #define CHUNK_SIMD_ALIGN 4
    #define CHUNK_DEFAULT_SIZE (128 * 1024)  // 128 KB default chunk size

    // Chunked entity arena functions
    DAPI EntityArena createEntityArenaChunk(StructLayout *layout, u32 chunkCapacity);
    DAPI void freeEntityArenaChunk(EntityArena *chunk);

    // create Entity Arena
    DAPI EntityArena *createEntityArena(StructLayout *layout, u32 entityCount,
                                        u32 *outArenas);

    DAPI void printEntityArena(EntityArena *arena);

    // free the arena
    DAPI b8 freeEntityArena(EntityArena *arena, u32 arenaCount);
    DAPI u32 createEntity(EntityArena *arena);

    // Low-level arena API: remove entity at index from an arena. Returns true
    // on success.
    DAPI b8 removeEntityFromArena(EntityArena *arena, u32 index);

    // calculate Entity Size based of a struct layout
    DAPI u32 getEntitySize(StructLayout *layout);

    // Entity handle packing macro (archetype_id | chunk_id | local_index)
    #define ENTITY_PACK(archId, chunkId, idx) \
        (((u64)(archId) << 32) | ((u64)(chunkId) << 16) | (u64)(idx))

#define FIELD_OF(Type, field)                                                  \
    {                                                                          \
        #field, sizeof(((Type *)0)->field), FIELD_TEMP_COLD                    \
    }

#define FIELD(type, name)                                                      \
    {                                                                          \
        #name, sizeof(type), FIELD_TEMP_COLD                                   \
    }

// Hot/cold explicit macros - use HOT for fields accessed in inner loops
#define FIELD_HOT(type, name)                                                  \
    {                                                                          \
        #name, sizeof(type), FIELD_TEMP_HOT                                    \
    }

#define FIELD_COLD(type, name)                                                 \
    {                                                                          \
        #name, sizeof(type), FIELD_TEMP_COLD                                   \
    }

#define VEC3_FIELDS(name)                                                      \
    {#name "X", sizeof(f32), FIELD_TEMP_COLD},                                 \
    {#name "Y", sizeof(f32), FIELD_TEMP_COLD},                                 \
    {#name "Z", sizeof(f32), FIELD_TEMP_COLD}

#define VEC3_FIELDS_HOT(name)                                                  \
    {#name "X", sizeof(f32), FIELD_TEMP_HOT},                                  \
    {#name "Y", sizeof(f32), FIELD_TEMP_HOT},                                  \
    {#name "Z", sizeof(f32), FIELD_TEMP_HOT}

#define VEC4_FIELDS(name)                                                      \
    {#name "X", sizeof(f32), FIELD_TEMP_COLD},                                 \
    {#name "Y", sizeof(f32), FIELD_TEMP_COLD},                                 \
    {#name "Z", sizeof(f32), FIELD_TEMP_COLD},                                 \
    {#name "W", sizeof(f32), FIELD_TEMP_COLD}

#define VEC4_FIELDS_HOT(name)                                                  \
    {#name "X", sizeof(f32), FIELD_TEMP_HOT},                                  \
    {#name "Y", sizeof(f32), FIELD_TEMP_HOT},                                  \
    {#name "Z", sizeof(f32), FIELD_TEMP_HOT},                                  \
    {#name "W", sizeof(f32), FIELD_TEMP_HOT}

// X-macro helpers — not for direct use
#define _ARCH_ENUM_ENTRY(ename, fname, ftype, ftemp)  ename,
#define _ARCH_FIELD_ENTRY(ename, fname, ftype, ftemp) { fname, sizeof(ftype), FIELD_TEMP_##ftemp },

// DECLARE_ARCHETYPE — goes in .h files
// Generates: field index enum, extern field array, extern layout
// Each field entry: F(ENUM_NAME, "field_name", ctype, HOT|COLD)
#define DECLARE_ARCHETYPE(name, FIELDS)                  \
    enum { FIELDS(_ARCH_ENUM_ENTRY) name##_FIELD_COUNT };\
    extern DSAPI FieldInfo    name##_fields[];            \
    extern DSAPI StructLayout name##_layout;

// DEFINE_ARCHETYPE — goes in .c files
// Generates: FieldInfo array + StructLayout (enum comes from the header)
#define DEFINE_ARCHETYPE(name, FIELDS)                                               \
    DSAPI FieldInfo name##_fields[] = { FIELDS(_ARCH_FIELD_ENTRY) };                \
    DSAPI StructLayout name##_layout = { #name, name##_fields,                       \
                                          (u32)(sizeof(name##_fields) / sizeof(FieldInfo)) };

    //=====================================================================================================================
    // Archetypes

    typedef struct PhysicsWorld PhysicsWorld;

    // Forward declaration for ContactInfo — needed by ContactCallback before Archetype is defined
    struct ContactInfo_s;
    typedef void (*ContactCallback)(struct ContactInfo_s *info);

    typedef struct
    {
        ContactCallback onCollideEnter;
        ContactCallback onCollideExit;
        ContactCallback onTriggerEnter;
        ContactCallback onTriggerExit;
    } CollisionCallbacks;

    // Archetype flags (stored in Archetype.flags as a b8 bitfield)
    #define ARCH_SINGLE       0  // holds exactly one entity (e.g. Player)
    #define ARCH_PERSISTENT   1  // survives scene switches
    // File / editor flag only: the archetype was generated with a "Body" field. It is
    // written to DRUID_FLAGS but kept out of <NAME>_FLAGS. At runtime the Body field
    // itself (Archetype.bodyField) is the truth.
    #define ARCH_PHYSICS_BODY 2
    #define ARCH_BUFFERED     3  // pool semantics, Alive field at index 0
    #define ARCH_NO_SPLIT     4  // all fields in one contiguous block (no hot/cold separation)

    typedef struct
    {
        StructLayout     *layout;
        EntityArena      *arena;
        void             *hotData;      // contiguous block for all hot field data
        void             *coldData;     // contiguous block for all cold field data
        u32 id;
        u32 arenaCount;
        u32 hotEntitySize;          // bytes per entity for hot fields
        u32 coldEntitySize;         // bytes per entity for cold fields
        u32 capacity;
        u32 poolCapacity;           // 0 = unlimited growth
        u32 activeChunkCount;
        u32 chunkCapacity;          // entities per chunk (SIMD-aligned)
        u32 chunkSizeBytes;
        u32 *deadIndices;           // BUFFERED only: dead index stack
        u32 deadCount;
        u32 cachedEntityCount;
        u8  flags;
        b8  isTrigger;             // its bodies skip impulse resolution; fires onTrigger* callbacks
        CollisionCallbacks cbs;    // per-archetype collision event callbacks
        // Index of the 4-byte field named exactly "Transform" (a TransformID),
        // "Render" (a RenderID) and "Body" (a BodyID), or -1. Found once in
        // createArchetype so nothing else has to look fields up by name. The row
        // owns all three ids: despawn and destroyArchetype free them.
        i32 transformField;
        i32 renderField;
        i32 bodyField;
    } Archetype;

    // EntityRef — stable identity for one entity: archetype pointer + pool index
    // poolIdx = chunkIdx * arch->chunkCapacity + localIdx
    typedef struct
    {
        Archetype *arch;
        u32        poolIdx;
    } EntityRef;

    // Ids into the three engine stores (TransformID, RenderID, BodyID) are each their own
    // one-member struct, so passing a BodyID where a TransformID is expected is a compile
    // error (in C and C++), at no cost: sizeof is still 4 and the layout is a plain u32.
    // The value packs a slot (low 24 bits) and a generation (high 8 bits). Only the store
    // code reads `.value`; everyone else compares with the *IDEqual / *IDIsInvalid helpers
    // next to each type (C has no == for structs; C++ gets operator== from druid.hpp).
    #define STORE_ID_INVALID_VALUE 0xFFFFFFFFu   // all ones: what an unowned row's id field holds

    // TRANSFORM_INVALID, RENDER_INVALID and BODY_INVALID are expressions in both languages:
    // a compound literal in C11, a braced temporary in C++. A compound literal is not a
    // constant, so a static-storage initialiser in C writes { STORE_ID_INVALID_VALUE } instead
    // (GCC and clang accept the literal there as an extension; MSVC's C mode may not).
    #ifdef __cplusplus
        #define STORE_ID_LITERAL(Type, v) (Type{v})
    #else
        #define STORE_ID_LITERAL(Type, v) ((Type){v})
    #endif

    // Id of a physics body in the body store (see "Body store" in the physics section).
    // Declared here because ContactInfo carries two.
    typedef struct BodyID { u32 value; } BodyID;

    // ContactInfo — passed to every collision/trigger callback
    // 'self' is the archetype that owns this callback; 'other' is the counterpart.
    // A body that belongs to no archetype (a static scene collider) has other.arch == NULL.
    typedef struct ContactInfo_s
    {
        EntityRef self;
        EntityRef other;
        BodyID    selfBody;
        BodyID    otherBody;
        Vec3      normal;   // points from other toward self
        Vec3      point;    // world-space contact point
        f32       depth;
    } ContactInfo;

    typedef struct
    {
        void **fields;   // NULL on failure
        u32 chunkIdx;
        u32 localIdx;
        u32 poolIdx;
    } ArchetypeSpawnData;

    typedef void (*ArchetypeInitCallback)(ArchetypeSpawnData *result, void *userdata);

    // Archetype API (declarations only) - implementations live in systems/ecs
    DAPI b8 createArchetype(StructLayout *layout, u32 capacity,
                            Archetype *outArchetype);
    DAPI b8 destroyArchetype(Archetype *arch);

    // Create an entity in the given archetype. Returns a packed u64 handle
    // (arch id + index) via outEntity. Returns true on success.
    DAPI u8 createEntityInArchetype(Archetype *arch, u64 *outEntity);

    // Remove an entity at (arenaIndex, index) from the archetype.
    DAPI b8 removeEntityFromArchetype(Archetype *arch, u32 arenaIndex,
                                      u32 index);

    // Get the archetype soa field pointers for the given arena index.
    DAPI void **getArchetypeFields(Archetype *arch, u32 arenaIndex);

    // One column of one chunk, typed. Checks that elemSize matches the field's size in
    // the layout. Returns NULL (after an ERROR) on a bad archetype, chunk, field or size.
    DAPI void *archetypeColumn(Archetype *arch, u32 chunkIndex, u32 field, u32 elemSize);

    // ARCH_COLUMN(arch, chunkIndex, PLAYER_HEALTH, f32) -> f32 *, for one column and no struct.
    // The size check catches a Type that does not match the field. For all columns of a
    // chunk at once use the generated <name>Chunk(arch, chunkIndex) instead. Not for
    // array fields such as c8[256]: a pointer-to-array cannot be written as Type *.
    // Only for archetypes with a <NAME>_FIELDS list (C archetypes and older headers). A C++
    // archetype has no PLAYER_BODY-style index enum: its chunk struct is the field list,
    // so use playerChunk(arch, chunkIndex).Body there.
    #define ARCH_COLUMN(arch, chunkIndex, FIELD_ENUM, Type) \
        ((Type *)archetypeColumn((arch), (chunkIndex), (u32)(FIELD_ENUM), (u32)sizeof(Type)))

    // Fills a generated <Name>Chunk struct (one column pointer per field, then `u32 count`)
    // for chunk chunkIndex, with no per-field code: the struct is just the layout's
    // column pointers in order, followed by the entity count.
    //   chunkOut / chunkSize: the struct and sizeof(it). chunkSize must equal
    //   layout->count pointers plus the u32, padded the way the compiler pads the
    //   struct; anything else means the struct and the layout disagree, so it logs an
    //   ERROR, zeroes the struct and returns false.
    //   A chunk that does not exist yet (no entity spawned) is not an error: the struct
    //   is zeroed (NULL columns, count 0) and the result is false.
    // Returns true only when the struct was filled from a real chunk.
    DAPI b8 archetypeFillChunk(Archetype *arch, u32 chunkIndex, void *chunkOut, u32 chunkSize);

    // The same chunk struct for ONE entity: every column pointer is moved to row `row`
    // (poolIdx = chunkIdx * chunkCapacity + localIdx, as in EntityRef) and count is 1, so
    // *chunk.Score and chunk.Score[0] are that entity's value.
    // A row that is not there is a normal answer, not an error: arch NULL, an archetype
    // that is not created, a row out of range, or (pooled) a row that is not alive all
    // give a zeroed struct (NULL columns, count 0) and false, silently.
    // A NULL output or a chunkSize that does not match the layout is a bug: ERROR, zeroed
    // struct, false. Use the generated <name>Entity(ref) instead of calling this directly.
    DAPI b8 archetypeFillRow(Archetype *arch, u32 row, void *chunkOut, u32 chunkSize);

    // Pool API for buffered archetypes (isBuffered == true).
    // Alive field is always at index 0; indices are stable (no swap-remove).
    DAPI u32  archetypePoolSpawn(Archetype *arch);
    DAPI void archetypePoolDespawn(Archetype *arch, u32 index);
    DAPI b8   archetypePoolIsAlive(Archetype *arch, u32 index);
    // Spawn a pooled entity and immediately return its local index and field pointers.
    // Combines archetypePoolSpawn + getArchetypeFields into one call.
    // outPoolIdx  — stable pool index (pass to archetypePoolDespawn to kill)
    // outLocalIdx — index within the chunk's SoA arrays (use as i in fields[F][i])
    // outFields   — field pointer array for the entity's chunk
    DAPI b8   archetypePoolSpawnFields(Archetype *arch, u32 *outPoolIdx, u32 *outLocalIdx, void ***outFields);
    DAPI ArchetypeSpawnData archetypeSpawnIn(Archetype *arch);
    DAPI ArchetypeSpawnData archetypeSpawnInWithCallback(Archetype *arch,
                                                         ArchetypeInitCallback callback,
                                                         void *userdata);

    // Chunk query helpers
    DAPI u32 archetypeEntityCount(Archetype *arch);
    DAPI u32 archetypeChunkCount(Archetype *arch);
    DAPI void archetypeSetChunkSize(Archetype *arch, u32 sizeBytes);

    // Hot/Cold contiguous data accessors
    DAPI void *archetypeGetHotData(Archetype *arch);
    DAPI void *archetypeGetColdData(Archetype *arch);
    DAPI u32   archetypeGetHotEntitySize(Archetype *arch);
    DAPI u32   archetypeGetColdEntitySize(Archetype *arch);

    // Collision callbacks
    DAPI void archetypeSetTrigger(Archetype *arch, b8 isTrigger);
    DAPI void archetypeSetCollisionCallbacks(Archetype *arch, CollisionCallbacks cbs);

    // One callback at a time; the other three are left alone. Call them from nameStart
    // (DRUID_SYSTEM .start), where the archetype exists and the callbacks live as long
    // as it does. NULL clears that callback. A NULL arch is an ERROR.
    // The two Trigger ones also turn the trigger flag on (a trigger archetype's bodies
    // detect overlaps but are not pushed apart); passing NULL leaves the flag alone.
    DAPI void archetypeOnTriggerEnter(Archetype *arch, ContactCallback cb);
    DAPI void archetypeOnTriggerExit(Archetype *arch, ContactCallback cb);
    DAPI void archetypeOnCollideEnter(Archetype *arch, ContactCallback cb);
    DAPI void archetypeOnCollideExit(Archetype *arch, ContactCallback cb);

    // Remove one entity, safe to call from anywhere, including inside a collision or trigger
    // callback (where archetypePoolDespawn would free a body that physics is still using).
    // The removal is queued and applied by the engine at the end of every physics step
    // (and once more when the step call ends), so the entity is still there for the
    // rest of the callbacks of the current step, and gone before the next one.
    //   Pooled archetype: archetypePoolDespawn. Normal archetype: removeEntityFromArchetype
    //   (swap-remove: the last row of that chunk takes the removed row's place).
    // The row's body, renderable and transform are freed as with those calls.
    // A ref that is stale when applied (archetype destroyed, row out of range, pooled row
    // no longer alive) is dropped quietly; the same ref twice in one frame removes once.
    // A full queue (ENTITY_DESPAWN_QUEUE_MAX) is an ERROR and the ref is not queued.
    #define ENTITY_DESPAWN_QUEUE_MAX 4096
    DAPI void entityDespawn(EntityRef ref);

    // Applies the queue now. The physics step calls this for you in both the standalone
    // runtime and the editor's play mode; call it yourself only if you run no physics.
    DAPI void entityApplyDespawns(void);

    // Optional: told about every removal entityApplyDespawns makes (the editor keeps its
    // scene-to-row table in step with it). removedRow is the row that went away;
    // movedFromRow is the row whose entity moved into removedRow (swap-remove), or
    // ARCHETYPE_NO_ROW when nothing moved. One observer; NULL clears it.
    typedef void (*EntityDespawnObserver)(Archetype *arch, u32 removedRow, u32 movedFromRow);
    DAPI void entitySetDespawnObserver(EntityDespawnObserver observer);

    //=====================================================================================================================

    typedef void (*SystemFn)(Archetype, f32);

    //=====================================================================================================================
    // ECS System DLL
    // Each archetype can have systems compiled as DLLs. The editor generates
    // a .h and .c file pair per archetype, compiles them into a shared library
    // and hot-reloads the system functions.

    #ifndef MAX_SCENE_NAME
    #define MAX_SCENE_NAME 128
    #endif

    // Called once when the system starts, before any scene entity is added.
    // arch is the system's archetype: keep the pointer so Spawn works even
    // while the archetype is still empty.
    typedef void (*ECSSystemInitFn)(Archetype *arch);
    typedef void (*ECSSystemUpdateFn)(Archetype *arch, f32 dt);
    typedef struct Renderer Renderer;  // forward declaration
    typedef void (*ECSSystemRenderFn)(Archetype *arch, Renderer *r);
    typedef void (*ECSSystemDestroyFn)(void);
    // Called once, after the scene's entities are in every archetype and just before the
    // first update. The first place a system can read its rows (and other archetypes' rows).
    typedef void (*ECSSystemReadyFn)(Archetype *arch);

    typedef struct
    {
        ECSSystemInitFn     init;
        ECSSystemUpdateFn   update;
        ECSSystemRenderFn   render;   // optional — NULL means no custom rendering
        ECSSystemDestroyFn  destroy;
        // optional — NULL means nothing to do. Kept last: whoever calls GetECSSystemFn zeroes
        // the struct first, so a game DLL built before this field existed leaves it NULL.
        ECSSystemReadyFn    ready;
    } ECSSystemPlugin;

    // the DLL must export this
    typedef void (*GetECSSystemFn)(ECSSystemPlugin *out);

    // DRUID_SYSTEM is the one macro every archetype system ends with.
    //
    //   DRUID_SYSTEM(Player, player)
    //       playerUpdate only. It is always used; the generated header declares it.
    //   DRUID_SYSTEM(Player, player, .ready = playerReady)
    //   DRUID_SYSTEM(Player, player, .start = playerStart, .render = playerRender)
    //       add the optional functions you wrote, by name. Leave out the ones you do not have.
    //       In C++ keep them in this order: .start, .ready, .render.
    //
    // The optional functions, and when each runs (on every Play and every standalone start):
    //   1. .start   void playerStart(Archetype *arch)   once. The archetype exists but is
    //        EMPTY: the scene's entities are not in yet. Register things on the archetype
    //        here, e.g. archetypeOnTriggerEnter(arch, onTouched). Do not spawn or read rows.
    //   2. the scene's entities are copied into every archetype
    //   3. .ready   void playerReady(Archetype *arch)   once, just before the first update.
    //        Every archetype has its scene entities, so this is where to read them: remember
    //        which way the player faces, find the nearest door, count the pickups.
    //   4. playerUpdate(arch, dt) every frame
    //      .render  void playerRender(Archetype *arch, Renderer *r)   every frame, for
    //        drawing of your own. Models on a Render field are drawn without it.
    //
    // Every Play loads the game DLL again and runs all of this again, so nothing is stale.
    // Define the functions above the macro; they can be static.
    //
    // No macro at all: this is what it writes. Copy it into your .c / .cpp and edit it.
    //
    //   static Archetype *s_arch = NULL;
    //   void playerInit(Archetype *arch)    { s_arch = arch; playerStart(arch); }
    //   void playerDestroy(void)            { s_arch = NULL; }
    //   Archetype *playerGetArchetype(void) { return s_arch; }
    //   void druidGetECSSystem_Player(ECSSystemPlugin *out)
    //   {
    //       out->init    = playerInit;      // s_arch is set here, before any Spawn
    //       out->update  = playerUpdate;
    //       out->render  = NULL;            // or playerRender
    //       out->destroy = playerDestroy;
    //       out->ready   = NULL;            // or playerReady
    //   }

    // The optional functions DRUID_SYSTEM takes by name. NULL means "I do not have one".
    typedef struct
    {
        ECSSystemInitFn   start;
        ECSSystemReadyFn  ready;
        ECSSystemRenderFn render;
    } DruidSystemHooks;

    #define DRUID_SYSTEM(Name, name, ...)                                    \
        static Archetype *s_arch = NULL;                                     \
        /* Leaving a function out is the point, so it is not worth a warning. */ \
        _Pragma("GCC diagnostic push")                                       \
        _Pragma("GCC diagnostic ignored \"-Wmissing-field-initializers\"")   \
        static const DruidSystemHooks s_hooks = { __VA_ARGS__ };             \
        _Pragma("GCC diagnostic pop")                                        \
        void name##Init(Archetype *arch)                                     \
        {                                                                    \
            s_arch = arch;                                                   \
            if (s_hooks.start) s_hooks.start(arch);                          \
        }                                                                    \
        void name##Destroy(void) { s_arch = NULL; }                          \
        Archetype *name##GetArchetype(void) { return s_arch; }               \
        void druidGetECSSystem_##Name(ECSSystemPlugin *out)                  \
        {                                                                    \
            out->init    = name##Init;                                       \
            out->update  = name##Update;                                     \
            out->render  = s_hooks.render;                                   \
            out->destroy = name##Destroy;                                    \
            out->ready   = s_hooks.ready;                                    \
        }

    //=====================================================================================================================
    // Chunk structs, as the generated archetype headers write them
    //
    // A <Name>Chunk is one pointer per field of one chunk, then `u32 count` (the number of
    // entities in it). playerChunk(arch, i) fills one; in C++ `for (PlayerChunk chunk :
    // playerChunks(arch))` walks them all.

    // DRUID_HOT / DRUID_COLD mark a C++ archetype's chunk members as hot or cold. With C++26
    // reflection (GCC -freflection) they are annotations the layout is built from; in C and
    // everywhere else (clangd) they expand to nothing, so the header stays plain code.
    #if defined(__cplusplus) && defined(__cpp_impl_reflection)
    extern "C++"
    {
        namespace druid
        {
            struct HotTag {};
            struct ColdTag {};
            inline constexpr HotTag  hot{};
            inline constexpr ColdTag cold{};
        }
    }
    #define DRUID_HOT  [[=druid::hot]]
    #define DRUID_COLD [[=druid::cold]]
    #else
    #define DRUID_HOT
    #define DRUID_COLD
    #endif

    // DRUID_CHUNK_FN(Player, player) writes two static inline functions. It needs the
    // PlayerChunk struct and Player_layout (DECLARE_ARCHETYPE / DRUID_ARCHETYPE_DECLARE /
    // DRUID_ARCHETYPE_DEFINE) declared first.
    //   PlayerChunk playerChunk(Archetype *arch, u32 chunkIndex)
    //       one chunk: a column pointer per field, count = entities in it.
    //   PlayerChunk playerEntity(EntityRef ref)
    //       ONE entity: the same struct with every pointer moved to its row and count == 1,
    //       so *chunk.Score is its value. count == 0 (all pointers NULL) when ref is not a
    //       live Player: ref.arch NULL (a scene collider), another archetype, a row out of
    //       range, or a pooled row that is not alive. That is a normal answer and is silent.
    // "Is a Player" means ref.arch->layout is Player_layout. The game DLL, the standalone
    // runtime and the editor's play mode all create the archetype from that one layout, so
    // it is the same check in all three; the archetype's address is not (the editor keeps
    // its archetypes in its own array).
    #define DRUID_CHUNK_FN(Name, name)                                                    \
        static inline Name##Chunk name##Chunk(Archetype *arch, u32 chunkIndex)            \
        {                                                                                 \
            Name##Chunk chunk;                                                            \
            archetypeFillChunk(arch, chunkIndex, &chunk, (u32)sizeof(chunk));             \
            return chunk;                                                                 \
        }                                                                                 \
        static inline Name##Chunk name##Entity(EntityRef ref)                             \
        {                                                                                 \
            Name##Chunk chunk;                                                            \
            if (ref.arch == NULL || ref.arch->layout != &Name##_layout)                   \
            {                                                                             \
                memset(&chunk, 0, sizeof(chunk));                                         \
                return chunk;                                                             \
            }                                                                             \
            archetypeFillRow(ref.arch, ref.poolIdx, &chunk, (u32)sizeof(chunk));          \
            return chunk;                                                                 \
        }

    // DRUID_CHUNK_RANGE(Player, player): C++ only, playerChunks(arch) for the range-for.
    // extern "C++" because a template cannot have the header's C linkage.
    #ifdef __cplusplus
    extern "C++"
    {
        namespace druid
        {
            template <typename Chunk>
            struct ChunkRange
            {
                Archetype *arch;
                Chunk    (*chunkAt)(Archetype *arch, u32 chunkIndex);

                struct Iterator
                {
                    Archetype *arch;
                    Chunk    (*chunkAt)(Archetype *arch, u32 chunkIndex);
                    u32        index;

                    Chunk     operator*() const { return chunkAt(arch, index); }
                    Iterator &operator++()      { index++; return *this; }
                    bool      operator!=(const Iterator &other) const { return index != other.index; }
                };

                Iterator begin() const { return Iterator{arch, chunkAt, 0}; }
                // Read once when the loop starts: chunks added during the loop are not visited.
                Iterator end() const   { return Iterator{arch, chunkAt, arch ? arch->activeChunkCount : 0}; }
            };
        }
    }
    #define DRUID_CHUNK_RANGE(Name, name)                                                 \
        extern "C++" inline druid::ChunkRange<Name##Chunk> name##Chunks(Archetype *arch)  \
        {                                                                                 \
            return druid::ChunkRange<Name##Chunk>{arch, name##Chunk};                     \
        }
    #else
    #define DRUID_CHUNK_RANGE(Name, name)
    #endif

    // DRUID_ARCHETYPE_DECLARE(Player, player) goes in a C++ archetype's header, after the
    // PlayerChunk struct. It declares Player_layout (defined in the .cpp by
    // DRUID_ARCHETYPE_DEFINE(Player), from the struct), the system functions DRUID_SYSTEM
    // defines, playerChunk() and, in C++, playerChunks().
    // playerUpdate is yours: declare it in the header after this.
    #define DRUID_ARCHETYPE_DECLARE(Name, name)                                           \
        extern DSAPI StructLayout Name##_layout;                                          \
        DSAPI void name##Init(Archetype *arch);                                           \
        DSAPI void name##Destroy(void);                                                   \
        DSAPI Archetype *name##GetArchetype(void);                                        \
        DSAPI void druidGetECSSystem_##Name(ECSSystemPlugin *out);                        \
        DRUID_CHUNK_FN(Name, name)                                                        \
        DRUID_CHUNK_RANGE(Name, name)

    typedef struct
    {
        DLLHandle       dll;      // unified DLL handle
        ECSSystemPlugin plugin;
        b8              loaded;
        c8              name[MAX_SCENE_NAME]; // archetype name this system belongs to
    } ECSSystemDLL;

    // load / unload an ECS system DLL
    DAPI b8   loadECSSystemDLL(const c8 *dllPath, ECSSystemDLL *out);
    DAPI void unloadECSSystemDLL(ECSSystemDLL *dll);

    // Look up a specific archetype's ECS system entry point from an already-
    // loaded DLL handle (e.g. the game DLL). Tries the per-archetype naming
    // convention first (druidGetECSSystem_<name>), then the legacy single
    // export. Returns true and fills *out on success.
    DAPI b8 loadECSSystemFromHandle(DLLHandle *dll, const c8 *archetypeName,
                                     ECSSystemPlugin *out);

    //=====================================================================================================================
    // Archetype code file tracking
    // The editor writes a .h and .c file per archetype into the project's src/
    // folder. This struct tracks the on-disk paths so we can regenerate or
    // recompile them.

    #define MAX_ARCHETYPE_SYSTEMS 32
    // Capacity written into generated headers (<NAME>_CAPACITY) for archetypes that are not buffered.
    #define ARCHETYPE_DEFAULT_CAPACITY 256

    // ArchetypeFileEntry flags (stored in ArchetypeFileEntry.flags)
    // Reuses ARCH_SINGLE(0), ARCH_PERSISTENT(1), ARCH_PHYSICS_BODY(2), ARCH_BUFFERED(3)

    typedef struct
    {
        c8 name[MAX_SCENE_NAME];           // archetype name (e.g. "Enemy")
        c8 headerPath[MAX_PATH_LENGTH];    // project-relative .h path
        c8 sourcePath[MAX_PATH_LENGTH];    // project-relative .c path
        StructLayout layout;               // field layout
        u32 poolCapacity;                  // max pool size for buffered archetypes (0 = unlimited)
        u8  flags;                         // ARCH_SINGLE | ARCH_PERSISTENT | ARCH_BUFFERED | ARCH_PHYSICS_BODY
    } ArchetypeFileEntry;

    typedef struct
    {
        ArchetypeFileEntry entries[MAX_ARCHETYPE_SYSTEMS];
        u32 count;
    } ArchetypeRegistry;

    // write the .h / .c (or .cpp) files for a given archetype into the project.
    // typeNames is a parallel array of C type strings (e.g. "Vec3", "f32").
    // The caller passes every field, including the store id fields: "Transform"
    // (drawn / simulated position), "Render" (drawn) and "Body" (simulated). A "Body"
    // field is what makes it a physics body; the generated Spawn then attaches one.
    // When isBuffered is true, an automatic "Alive" field is added for instance pooling.
    // When useCpp is true, generates a .cpp file instead of .c (default is false for C files).
    DAPI b8 generateArchetypeFiles(const c8 *projectDir,
                                    const c8 *archetypeName,
                                    const FieldInfo *fields,
                                    const c8 **typeNames,
                                    u32 fieldCount,
                                    b8 isSingle,
                                    b8 isBuffered,
                                    u32 poolCapacity,
                                    b8 isPersistent,
                                    b8 useCpp);

    // Rewrite <projectDir>/src/archetypes.gen.c: one druidRegisterArchetypes(GameRuntime *)
    // that calls runtimeAddSystem for every header in src/ holding a DRUID_GEN_BEGIN block.
    // generateArchetypeFiles calls this itself. Returns false (and logs) on any I/O failure.
    DAPI b8 generateArchetypeRegistry(const c8 *projectDir);

    // compile all archetype system DLLs in the project
    DAPI b8 buildArchetypeSystems(const c8 *projectDir, c8 *outLog, u32 logSize);

    //=====================================================================================================================
    // Prefab system
    // Prefabs are named presets of archetype field values stored in binary .prefab files.
    // The engine auto-loads all *.prefab files from <projectDir>/prefabs/ at startup.
    // Game code spawns a prefab entity with: prefabSpawn(&g_enemyArch, prefabIdx, pos)

    #define PREFAB_MAGIC          0x46505244u  // "DRPF"
    #define PREFAB_VERSION        1u
    #define PREFAB_MAX_FIELDS     48           // stored fields per prefab
    #define PREFAB_MAX_PER_ARCH    8           // prefabs per archetype bucket
    #define PREFAB_MAX_BUCKETS    16           // total archetype buckets
    #define PREFAB_FIELD_NAME_MAX 32           // max field name length in file
    #define PREFAB_DATA_POOL_SIZE 768          // bytes of field value storage per prefab (48 * 16)

    typedef struct {
        c8  name[PREFAB_FIELD_NAME_MAX];  // field name (e.g. "ModelID")
        u32 size;                          // field size in bytes
        u32 dataOffset;                    // byte offset into Prefab.data[]
    } PrefabField;

    typedef struct {
        c8         name[MAX_SCENE_NAME];
        PrefabField fields[PREFAB_MAX_FIELDS];
        u32        fieldCount;
        u8         data[PREFAB_DATA_POOL_SIZE];
    } Prefab;

    typedef struct {
        c8        archName[MAX_SCENE_NAME];
        Archetype *archRuntime;             // NULL until first prefabSpawn — resolved lazily
        Prefab    prefabs[PREFAB_MAX_PER_ARCH];
        u32       prefabCount;
    } PrefabBucket;

    typedef struct {
        PrefabBucket buckets[PREFAB_MAX_BUCKETS];
        u32          bucketCount;
    } PrefabRegistry;

    DAPI extern PrefabRegistry *prefabRegistry;

    // Lifecycle — called automatically by runtimeCreate/runtimeDestroy
    DAPI b8    prefabRegistryCreate(void);
    DAPI void  prefabRegistryDestroy(void);

    // Load all *.prefab files from the given directory.
    // Called automatically by runtimeCreate on "<projectDir>/prefabs/".
    DAPI u32   prefabLoadDirectory(const c8 *dir);

    // Load / save a single prefab file
    DAPI b8    prefabLoad(const c8 *path);
    DAPI b8    prefabSave(const c8 *path, const c8 *archName, const c8 *prefabName,
                          const c8 (*fieldNames)[PREFAB_FIELD_NAME_MAX],
                          const void **fieldValues, const u32 *fieldSizes, u32 fieldCount);

    // Runtime spawn: stamp prefab[prefabIdx] onto a new pooled entity and set its position.
    // Returns poolIdx on success, (u32)-1 on failure.
    DAPI u32   prefabSpawn(Archetype *arch, u32 prefabIdx, Vec3 pos);

    // Number of prefabs registered for this archetype
    DAPI u32   prefabCount(Archetype *arch);

    // Direct bucket access (e.g. for editor inspection)
    DAPI PrefabBucket *prefabGetBucket(Archetype *arch);

    // Entity manager
    typedef struct
    {
        u32 archetypeCount;
        Archetype *archetypes;
        SystemFn *systems;
        HashMap indexMap;
    } EntityManager;

    //=====================================================================================================================
    // Scenes

#define MAX_SCENE_ARCHETYPES 32
#define MAX_FIELD_NAME 64
#define SCENE_MAGIC 0x43535244 // "DRSC"
// v7: the scene entity archetype may carry a "fieldValues" field (see SCENE_FIELD_VALUES_NAME);
// loadScene checks every entity's block in it. Older files simply have no values.
#define SCENE_VERSION 7
// Texture slots per material in the v6 name block, in this order: albedo, normal, metallic, roughness
#define SCENE_MATERIAL_TEX_SLOTS 4

// Define an editor-visible name size constant if not present elsewhere
#ifndef MAX_NAME_SIZE
#define MAX_NAME_SIZE 256
#endif

    typedef struct
    {
        EntityManager manager;
    } Scene;

    // Forward-declared so SceneData can hold a pointer
    typedef struct Material Material;

    // One material texture slot as named in a scene file (v6+).
    typedef struct
    {
        c8  name[MAX_NAME_SIZE]; // texture file name, "" = the file named no texture here
        u32 loadedHandle;        // the slot's handle right after the last name resolve; not saved
    } SceneTexRef;

    typedef struct
    {
        u32 archetypeCount;
        c8 archetypeNames[MAX_SCENE_ARCHETYPES][MAX_SCENE_NAME];
        Archetype *archetypes;
        // Material data (shared across the scene)
        u32 materialCount;
        Material *materials;
        // Optional per-entity model name refs (archetype 0, chunk-linear order)
        // Used to remap modelID indices when resource load order differs.
        u32 modelRefCount;
        c8 (*modelRefs)[MAX_NAME_SIZE];
        // Optional texture names for each material slot (v6+), materialCount * SCENE_MATERIAL_TEX_SLOTS
        // entries, material-major. GL handles only mean something in the process that made them,
        // so handles are re-resolved from these names (sceneResolveMaterialTextures).
        u32 texRefCount;
        SceneTexRef *texRefs;
    } SceneData;

    typedef struct
    {
        u32 magic;   // SCENE_MAGIC
        u32 version; // SCENE_VERSION
        u32 archetypeCount;
    } SceneFileHeader;

    typedef struct
    {
        c8 name[MAX_FIELD_NAME];
        u32 size;
    } FieldFileHeader;

    //=====================================================================================================================
    // Per-entity values for an archetype's own fields (scene format v7)
    //
    // A scene entity assigned to an archetype (e.g. Player) keeps a value for each of that
    // archetype's own fields (Health, Speed, ...) in its "fieldValues" scene field: a fixed
    // block of SCENE_FIELD_VALUES_SIZE bytes holding records keyed by FIELD NAME. Keyed by name
    // so the values survive the user adding, removing, reordering or retyping fields.
    // When play starts the values are written into the entity's archetype row by name
    // (fieldValuesApplyToRow), by the editor and by the standalone runtime alike.
    //
    // Record layout, packed, little endian:
    //   u8  nameLength   1 .. FIELD_VALUE_NAME_MAX-1; a 0 here ends the list
    //   u8  typeLength   0 .. FIELD_VALUE_TYPE_MAX-1; 0 = type not known
    //   u16 valueSize    1 .. what is left of the block
    //   c8  name[nameLength], c8 type[typeLength], u8 value[valueSize]
    // Every byte after the end of the list is zero, so one set of values has exactly one byte
    // form (undo compares bytes). A block that breaks any of these rules is corrupt.
#define SCENE_FIELD_VALUES_NAME "fieldValues"
    // ponytail: a fixed budget per scene entity, paid in memory, undo snapshots and the file.
    // 512 holds one c8[256] text field (the Archetype Designer's text type) plus a dozen
    // numbers. Raise it if archetypes need more data per entity. Old scenes with the old size
    // then lose their values on migration (it copies fields of equal size only).
#define SCENE_FIELD_VALUES_SIZE 512
#define FIELD_VALUE_NAME_MAX    MAX_FIELD_NAME   // with the terminator
#define FIELD_VALUE_TYPE_MAX    32               // with the terminator, "c8[256]" fits
#define FIELD_VALUE_HEADER_SIZE 4
    // Smallest record: header, a 1-character name, no type, a 1-byte value.
#define FIELD_VALUES_MAX_COUNT  (SCENE_FIELD_VALUES_SIZE / (FIELD_VALUE_HEADER_SIZE + 2))

    // One record of a block, decoded. The value stays in the block at `offset`.
    typedef struct
    {
        c8  name[FIELD_VALUE_NAME_MAX];
        c8  type[FIELD_VALUE_TYPE_MAX];   // "" when the type is not known
        u32 size;
        u32 offset;                       // first value byte, from the start of the block
    } FieldValueInfo;

    typedef struct
    {
        u32            count;
        FieldValueInfo items[FIELD_VALUES_MAX_COUNT];
    } FieldValueList;

    // Decode a block (SCENE_FIELD_VALUES_SIZE bytes). False when it is corrupt; then `why`
    // says what is wrong and `out` is empty. Never reads outside the block. Logs nothing:
    // the caller knows which entity it is and logs.
    DAPI b8 fieldValuesParse(const u8 *block, FieldValueList *out, c8 *why, u32 whySize);

    // The record named `name` (exact match), or NULL.
    DAPI const FieldValueInfo *fieldValuesFind(const FieldValueList *list, const c8 *name);

    // Store a value. A record with the same name, type and size is overwritten in place;
    // any other record of that name is replaced. False (and an ERROR) when the block is
    // corrupt, the name or type is too long, or the value does not fit.
    DAPI b8 fieldValuesSet(u8 *block, const c8 *name, const c8 *type, const void *value, u32 size);

    // Remove the record named `name`. False when there is none (or the block is corrupt).
    DAPI b8 fieldValuesRemove(u8 *block, const c8 *name);

    // True for the fields the engine owns in every archetype (Transform, Render, Body, Alive).
    // They are never given per-entity values.
    DAPI b8 fieldValuesIsEngineField(const c8 *name);

    // Write the values in `block` into row `row` of an archetype chunk (`fields` from
    // getArchetypeFields), matching each value to a layout field by exact name.
    // fieldTypes is NULL or a type name per layout field ("" = unknown); when both the value
    // and the field know their type they must be equal. A value for an engine field, for a
    // field the layout does not have, or whose size or type differs is skipped with a WARN
    // naming entityName; nothing is ever written outside the field's own bytes.
    // Returns the number of values written (0 and an ERROR when the block is corrupt).
    DAPI u32 fieldValuesApplyToRow(const u8 *block, const StructLayout *layout, void **fields,
                                   const c8 *const *fieldTypes, u32 row, const c8 *entityName);

#define MATERIAL_MAGIC   0x544D5244  // "DRMT"
#define MATERIAL_VERSION 2

    typedef struct
    {
        u32 magic;
        u32 version;
    } MaterialFileHeader;

    typedef struct
    {
        Arena *data;
        SceneData *scenes;
        Scene *currentScene;
        u32 sceneCount;    // number of scenes currently stored
        u32 sceneCapacity; // allocated capacity
    } SceneManager;

    DAPI extern SceneManager *sceneManager;

    //=====================================================================================================================
    // SceneRuntime — engine-managed active scene for standalone play.
    //
    // Call sceneRuntimeInit(projectDir) once in your game's init function.
    // The engine finds the startup scene (startup_scene.txt or first .drsc
    // in scenes/), loads it, extracts all standard field pointers, applies
    // materials and the scene camera.  Game code reads from sceneRuntime->*
    // directly — no manual loadScene / field extraction needed.

    typedef struct
    {
        SceneData  data;              // loaded SceneData (archetypes + materials)
        // Standard SceneEntity field pointers (NULL if field absent in scene)
        Vec3 *positions;              // "position"
        Vec4 *rotations;              // "rotation"
        Vec3 *scales;                 // "scale"
        b8   *isActive;               // "isActive"
        u32  *modelIDs;               // "modelID"
        u32  *shaderHandles;          // "shaderHandle"
        u32  *materialIDs;            // "materialID"
        b8   *sceneCameraFlags;       // "isSceneCamera"
        u32  *archetypeIDs;           // "archetypeID"
        u32  *ecsSlotIDs;             // "ecsSlotID"
        u64  *archetypeHashes;        // "archetypeHash" — archetypeHashFromName(name), 0 = none
        u32   entityCount;
        b8    loaded;
    } SceneRuntime;

    DAPI extern SceneRuntime *sceneRuntime;

    // Load and activate the startup scene for projectDir.
    // Populates sceneRuntime, applies materials to ResourceManager,
    // and syncs the active renderer camera to the scene-camera entity.
    DAPI b8   sceneRuntimeInit(const c8 *projectDir);
    // Stable ID of an archetype name, stored per entity in the scene's "archetypeHash" field.
    // 64-bit FNV-1a over the lower-cased name; 0 for NULL or "". Editor and runtime both use it.
    DAPI u64  archetypeHashFromName(const c8 *name);
    // Replace the currently loaded scene with the one at filePath.
    // Re-extracts all standard field pointers and applies materials.
    // Call this to switch scenes at runtime (e.g. level transitions).
    DAPI b8   sceneRuntimeLoad(const c8 *filePath);
    // Free all runtime scene data and set sceneRuntime to NULL.
    DAPI void sceneRuntimeDestroy(void);
    // Get the current SceneRuntime pointer (NULL if not initialised).
    DAPI SceneRuntime *sceneRuntimeGetData(void);

    // Scene transition callback — invoked around scene loads/switches.
    typedef void (*SceneTransitionFn)(void *userData);

    // Register callbacks invoked before unloading / after loading a scene.
    // Pass NULL for any callback you don't need.
    DAPI void sceneRuntimeSetCallbacks(SceneTransitionFn onBeforeUnload,
                                       SceneTransitionFn onAfterLoad,
                                       void *userData);
    //=====================================================================================================================

    // Scene manager API
    DAPI SceneManager *createSceneManager(u32 sceneCapacity);
    DAPI void destroySceneManager(SceneManager *manager);
    DAPI u32 addScene(SceneManager *manager, SceneData *sceneData);
    DAPI void removeScene(SceneManager *manager, u32 sceneIndex);
    DAPI void switchScene(SceneManager *manager, u32 sceneIndex);

    // Persist/load SceneData to disk (binary format)
    DAPI b8 saveScene(const c8 *filePath, SceneData *data);
    DAPI SceneData loadScene(const c8 *filePath);
    // Remap SceneEntity modelID values from saved modelRefs using ResourceManager.modelIDs.
    // Returns number of entities whose modelID changed.
    DAPI u32 sceneRemapModelIDs(SceneData *data);
    // Set each material texture handle from the name saved for it (data->texRefs, v6+).
    // A name that is not loaded leaves its handle alone and is named in a WARN.
    // Call again after more textures load. Returns number of slots whose handle changed.
    DAPI u32 sceneResolveMaterialTextures(SceneData *data);
    DAPI SceneData bakeScene(Scene *scene);
    //=====================================================================================================================

    //=====================================================================================================================

    typedef struct
    {
        u32 v;  // vertex index
        u32 vt; // uv index or 0xFFFFFFFF if none
        u32 vn; // normal index or 0xFFFFFFFF if none
    } OBJKey;

    // obj index structure
    typedef struct
    {
        u32 vertexIndex;
        u32 uvIndex;
        u32 normalIndex;
    } OBJIndex;

    // indexed model
    typedef struct
    {
        Vec3 *positions;
        Vec2 *texCoords;
        Vec3 *normals;
        u32 *indices;

        u32 positionsCount;
        u32 texCoordsCount;
        u32 normalsCount;
        u32 indicesCount;

        u32 positionsCapacity;
        u32 texCoordsCapacity;
        u32 normalsCapacity;
        u32 indicesCapacity;
    } IndexedModel;

    // obj model
    typedef struct
    {
        OBJIndex *objIndices;
        Vec3 *vertices;
        Vec2 *uvs;
        Vec3 *normals;
        b8 hasUVs;
        b8 hasNormals;

        u32 objIndicesCount;
        u32 verticesCount;
        u32 uvsCount;
        u32 normalsCount;

        u32 objIndicesCapacity;
        u32 verticesCapacity;
        u32 uvsCapacity;
        u32 normalsCapacity;
    } OBJModel;

    DAPI void indexedModelCalcNormals(IndexedModel *model);
    DAPI OBJModel *objModelCreate(const c8 *fileName);
    DAPI void objModelDestroy(OBJModel *model);
    DAPI IndexedModel *objModelToIndexedModel(OBJModel *objModel);

    // helpers
    DAPI void objModelCreateFace(OBJModel *model, const c8 *line);
    DAPI OBJIndex objModelParseOBJIndex(const c8 *token, b8 *hasUVs,
                                        b8 *hasNormals);
    DAPI Vec2 objModelParseVec2(const c8 *line);
    DAPI Vec3 objModelParseVec3(const c8 *line);
    DAPI u32 FindNextChar(u32 start, const c8 *str, u32 length, c8 token);
    DAPI u32 parseOBJIndexValue(const c8 *token, u32 start, u32 end);
    DAPI f32 parseOBJFloatValue(const c8 *token, u32 start, u32 end);
    DAPI c8 **SplitString(const c8 *s, c8 delim, u32 *count);
    DAPI u32 CompareOBJIndexPtr(const void *a, const void *b);
    //=====================================================================================================================
    // transform

    typedef struct
    {
        Vec3 pos;
        Vec4 rot;
        Vec3 scale;
    } Transform;

    //=====================================================================================================================
    // Transform store
    // One engine-owned SoA of position / rotation / scale (src/systems/ecs/transformstore.c).
    // An entity stores a TransformID instead of carrying transform fields. Physics
    // writes the slot, the renderer reads the same slot, nothing is copied.
    //
    //   TransformID id = transformCreate(pos, quatIdentity(), v3One);
    //   transforms->posY[transformIndex(id)] += 1.0f;      // hot loops: index straight in
    //   Vec3 p = transformGetPosition(id);                 // elsewhere: checked access

    typedef struct TransformID { u32 value; } TransformID;   // value: low 24 bits slot index, high 8 bits generation

    #define TRANSFORM_INDEX_BITS       24
    #define TRANSFORM_INDEX_MASK       0x00FFFFFFu
    #define TRANSFORM_MAX_CAPACITY     TRANSFORM_INDEX_MASK    // the all-ones index is kept for TRANSFORM_INVALID
    #define TRANSFORM_INVALID          STORE_ID_LITERAL(TransformID, STORE_ID_INVALID_VALUE)

    // Plain comparisons. transformIDIsInvalid only checks for the TRANSFORM_INVALID value
    // ("no transform"); transformIsValid below also asks the store whether the id is live.
    static inline b8 transformIDEqual(TransformID a, TransformID b) { return a.value == b.value; }
    static inline b8 transformIDIsInvalid(TransformID id)           { return id.value == STORE_ID_INVALID_VALUE; }
    #define TRANSFORM_DEFAULT_CAPACITY 65536u                  // about 3 MB

    typedef struct
    {
        f32  *posX;         // position, one array per axis (SIMD friendly)
        f32  *posY;
        f32  *posZ;
        Vec4 *rotation;     // quaternion
        Vec3 *scale;
        u8   *generation;   // bumped when a slot is freed; an id with an old value is stale
        b8   *alive;        // slot is in use
        u32  *freeSlots;    // stack of freed slot indices
        u32   freeCount;
        u32   highWater;    // slots [0, highWater) have been handed out at least once
        u32   liveCount;
        u32   capacity;     // fixed, so the pointers above never move
    } TransformStore;

    DAPI extern TransformStore *transforms;     // NULL until transformStoreCreate

    DAPI b8   transformStoreCreate(u32 capacity);
    DAPI void transformStoreDestroy(void);

    // Returns TRANSFORM_INVALID (and logs an ERROR) if the store is full.
    DAPI TransformID transformCreate(Vec3 position, Vec4 rotation, Vec3 scale);
    // Frees the slot. Every copy of the id is stale afterwards.
    DAPI void transformDestroy(TransformID id);
    DAPI b8   transformIsValid(TransformID id);

    // Slot index for direct SoA access. Does not check the id: use it in loops
    // over ids you own, and transformIsValid or the getters everywhere else.
    static inline u32 transformIndex(TransformID id) { return id.value & TRANSFORM_INDEX_MASK; }

    // Checked access. A stale id logs an ERROR and reads as zero / identity.
    DAPI Vec3      transformGetPosition(TransformID id);
    DAPI void      transformSetPosition(TransformID id, Vec3 position);
    DAPI Transform transformGet(TransformID id);
    // A stale id logs an ERROR; getters read identity rotation / unit scale.
    DAPI Vec4      transformGetRotation(TransformID id);
    DAPI void      transformSetRotation(TransformID id, Vec4 rotation);
    DAPI Vec3      transformGetScale(TransformID id);
    DAPI void      transformSetScale(TransformID id, Vec3 scale);
    DAPI void      transformSet(TransformID id, Transform transform);   // position, rotation and scale at once

    // Bulk loops. Both arrays come from the per-frame allocator (frameAlloc): valid until
    // the end of the frame, never freed by the caller. One Vec3 per id, same order.
    // An invalid id gives v3Zero. NULL (after an ERROR) if out of frame memory or ids is
    // NULL; NULL without an error for count 0. One ERROR per call, not per id, says how
    // many ids were invalid.
    DAPI Vec3 *transformsGatherPositions(const TransformID *ids, u32 count);
    // Writes the positions back, one per id. Invalid ids are skipped (one ERROR per call).
    DAPI void  transformsScatterPositions(const TransformID *ids, const Vec3 *positions, u32 count);

    // Give archetype row `row` (pool index: chunk * chunkCapacity + local index) a new
    // transform and store its id in the row's Transform field. ERROR and
    // TRANSFORM_INVALID if the archetype has no Transform field or the row already
    // has one. The row owns it: despawn / remove / destroyArchetype free it.
    DAPI TransformID archetypeAttachTransform(Archetype *arch, u32 row, Vec3 position,
                                              Vec4 rotation, Vec3 scale);

    DAPI Mat4 getModel(const Transform *transform);

    // Camera
    typedef struct
    {
        Mat4 projection;
        Vec3 pos;
        Vec4 orientation;
        f32  fovDeg;
        f32  aspect;
        f32  nearClip;
        f32  farClip;
    } Camera;

    DAPI Mat4 getViewProjection(const Camera *camera);

    DAPI void initCamera(Camera *camera, const Vec3 pos, f32 fov, f32 aspect,
                         f32 nearClip, f32 farClip);

    DAPI void moveForward(Camera *camera, f32 amt);

    DAPI void moveRight(Camera *camera, f32 amt);

    DAPI void pitch(Camera *camera, f32 angle);

    DAPI void rotateY(Camera *camera, f32 angle);

    DAPI Mat4 getView(const Camera *camera, b8 removeTranslation);

    DAPI void cameraSetPerspective(Camera *cam, f32 fovDeg, f32 aspect, f32 nearClip, f32 farClip);
    DAPI void cameraSetFov(Camera *cam, f32 fovDeg);
    DAPI void cameraSetOrthographic(Camera *cam, f32 left, f32 right, f32 bottom, f32 top, f32 nearClip, f32 farClip);

    //=====================================================================================================================
    // Buffer
    // Generic slot-based object buffer. Heap-allocates an array of `elemSize`

    typedef struct
    {
        void *data;          // heap array (capacity * elemSize bytes)
        b8   *occupied;      // per-slot occupancy flags
        u32   elemSize;      // sizeof one element
        u32   capacity;      // total slots allocated
        u32   count;         // slots currently in use
        u32  *freeStack;     // stack of free indices
        u32   freeCount;     // top-of-stack pointer (number of free slots)
    } Buffer;

    // Create a buffer with `capacity` slots of `elemSize` bytes each
    DAPI b8   bufferCreate(Buffer *buf, u32 elemSize, u32 capacity);
    // Find the first free slot, mark it occupied, zero the element, return its index.
    // Returns (u32)-1 when the buffer is full.
    DAPI u32  bufferAcquire(Buffer *buf);
    // Release a slot back to the buffer and zero its memory
    DAPI void bufferRelease(Buffer *buf, u32 index);
    // Get a pointer to the element at `index` (NULL if out of range)
    DAPI void *bufferGet(Buffer *buf, u32 index);
    // Check if a slot is occupied
    DAPI b8   bufferIsOccupied(Buffer *buf, u32 index);
    // Destroy the buffer and free heap memory
    DAPI void bufferDestroy(Buffer *buf);

    //=====================================================================================================================
    // ModelSSBO — persistently mapped per-draw model matrix SSBO (binding point 2)

    typedef struct
    {
        Mat4 *data;
        u32   buffer;
        u32   capacity;
        u32   count;
    } ModelSSBO;

    DAPI ModelSSBO *modelSSBOCreate(u32 capacity);
    DAPI void       modelSSBODestroy(ModelSSBO *ssbo);
    DAPI void       modelSSBOBeginFrame(ModelSSBO *ssbo);
    DAPI u32        modelSSBOWrite(ModelSSBO *ssbo, const Transform *t); // returns slot index for u_modelIndex
    DAPI void       modelSSBOUpload(ModelSSBO *ssbo);
    DAPI void       modelSSBOEndFrame(ModelSSBO *ssbo);  // Flushes buffered writes (GL_MAP_FLUSH_EXPLICIT_BIT)
    DAPI void       modelSSBOBind(ModelSSBO *ssbo, u32 bindingPoint);

    //=====================================================================================================================
    // Display — SDL window + OpenGL context wrapper (owned by Renderer)

    typedef struct
    {
        // open gl context (using SDL)
        SDL_GLContext glContext;
        // window handle
        SDL_Window *sdlWindow;
        // size dimensions
        f32 screenWidth;
        f32 screenHeight;
    } Display;

    // Global display singleton — set by initDisplay, consumed by createRenderer.
    DAPI extern Display *display;

    // Display functions
    // initDisplay allocates and populates the global display singleton.
    DAPI void initDisplay(const c8 *title, f32 width, f32 height);
    DAPI void swapBuffer(const Display *display);
    DAPI void clearDisplay(f32 r, f32 g, f32 b, f32 a);
    DAPI void returnError(const c8 *errorString);
    DAPI void onDestroy(Display *display);
    // VSync: 0 = off, 1 = on, -1 = adaptive (if supported)
    DAPI void setVSync(i32 interval);

    //=====================================================================================================================
    // Renderer
    // Global rendering context that owns Buffer-based collections of cameras,
    // instance buffers and GBuffers.  Pass desired capacities to createRenderer;
    // individual slots are acquired/released through the convenience helpers
    // below, which delegate to the underlying Buffer.

    //=====================================================================================================================
    // IndirectBuffer — multi-draw indirect rendering (glMultiDrawElementsIndirect)
    //
    // Pre-built command buffer containing all draw commands. Reduces GPU submission overhead
    // from N individual draw calls to 1 indirect dispatch.
    //
    // GL indirect command layout (5 u32s per command, 20 bytes total):
    //   count:         indices per draw (typically vertices * 3 for triangles)
    //   instanceCount: number of instances per draw (typically 1, but can be >1)
    //   firstIndex:    byte offset into the index buffer
    //   baseVertex:    vertex array offset (signed i32)
    //   baseInstance:  gl_BaseInstance for model matrix SSBO indexing
    //
    // Usage: Build commands incrementally, upload to GPU, dispatch once per frame.
    // This single glMultiDrawElementsIndirect call replaces N individual glDrawElements calls.

    typedef struct
    {
        u32 count;
        u32 instanceCount;
        u32 firstIndex;
        i32 baseVertex;
        u32 baseInstance;
    } IndirectCommand;

    typedef struct
    {
        u32 buffer;            // GL buffer object for indirect commands
        IndirectCommand *commands;  // CPU-side command staging area
        u32 commandCount;      // number of commands built this frame
        u32 maxCommands;       // allocated capacity
    } IndirectBuffer;

    #define RENDERER_MAX_INSTANCE  1048576   // 1M entities @ 64B each = 64 MB SSBO

    // Frustum culling — Gribb-Hartmann plane extraction (cached per frame)
    typedef struct { f32 a, b, c, d; } FrustumPlane;
    typedef struct { FrustumPlane p[6]; } Frustum;

    // Pictures the lighting pass can draw instead of the lit frame. The numbers are sent to
    // the lighting shader (u_debugView), so keep them in step with deferred_lighting.frag.
    typedef enum DebugView
    {
        DEBUG_VIEW_LIT = 0,
        DEBUG_VIEW_ALBEDO,
        DEBUG_VIEW_NORMALS,
        DEBUG_VIEW_DEPTH,            // distance from the camera, white = near
        DEBUG_VIEW_ROUGH_METAL,      // red = roughness, green = metallic
        DEBUG_VIEW_LIGHT_COUNT,      // heat map: lights that reach the pixel
        DEBUG_VIEW_OVERDRAW,         // heat map: fragments drawn on the pixel by the geometry pass
        DEBUG_VIEW_COUNT
    } DebugView;

    // Both heat maps run from 0 to this many (colour ramp below), and stay at the top colour above it.
    #define DEBUG_HEAT_MAX 8

    typedef struct Renderer
    {
        // pointers (8-byte aligned)
        Display     *display;
        ModelSSBO   *modelSSBO;
        IndirectBuffer *indirectBuffer;

        // Buffers (8-byte aligned, 32 bytes each)
        Buffer cameras;
        Buffer instanceBuffers;
        Buffer gBuffers;

        // Cached frustum (extracted once per frame in rendererBeginFrame)
        Frustum frustum;
        b8      hasFrustum;

        // 4-byte fields (packed tightly)
        u32 activeCamera;
        u32 activeGBuffer;      // slot index in gBuffers, or (u32)-1 for forward
        u32 defaultIBuffer;     // slot index of default instance buffer
        u32 coreUBO;
        u32 defaultShader;
        u32 envMapTex;
        f32 time;

        // lights SSBO
        u32 lightSSBO;
        u32 lightCount;

        // Which picture the lighting pass draws (a DebugView value). Lit is the normal frame.
        u32 debugView;

        // 1-byte fields
        b8  useDeferredRendering;
    } Renderer;

    DAPI extern Renderer *renderer;

    // create the global renderer (called once after display is alive)
    // maxCameras / maxIBuffers / maxGBuffers control buffer sizes (heap-allocated)
    DAPI Renderer *createRenderer(Display *display, f32 fov, f32 nearClip, f32 farClip,
                                  u32 maxCameras, u32 maxIBuffers, u32 maxGBuffers);
    // per-frame: push active camera + time into the core UBO
    DAPI void rendererBeginFrame(Renderer *r, f32 dt);
    // per-frame: flush instanced draws from a specific instance buffer
    DAPI void rendererFlushInstances(Renderer *r, u32 ibufferIndex, u32 shaderProgram);
    DAPI void destroyRenderer(Renderer *r);

    // Direct instanced mesh submission — use for models you know will be drawn many times
    // (particles, asteroids, foliage, etc.) without needing a full archetype.
    //
    //   rendererSubmitInstance(r, modelID, &transform);   // call once per entity
    //   rendererFlushInstancedModels(r);                  // call once per frame to issue draw
    //
    // Internally groups submissions by modelID and issues one glDrawElementsInstanced
    // per unique model, so order of submission doesn't matter.
    DAPI void rendererSubmitInstance(Renderer *r, u32 modelID, const Transform *t);
    DAPI void rendererFlushInstancedModels(Renderer *r);

    // Renderable store
    // One engine-owned SoA of "draw this model at this transform"
    // (src/systems/Rendering/renderables.c). An entity stores a RenderID instead of
    // carrying ModelID / transform fields; rendererDrawRenderables draws them all.
    // Same id scheme as TransformID: low 24 bits slot, high 8 bits generation.
    //
    //   RenderID r = renderableCreate(transformID, modelID);
    //   renderableSetVisible(r, false);

    typedef struct RenderID { u32 value; } RenderID;

    #define RENDER_INDEX_MASK          TRANSFORM_INDEX_MASK
    #define RENDER_MAX_CAPACITY        TRANSFORM_MAX_CAPACITY
    #define RENDER_INVALID             STORE_ID_LITERAL(RenderID, STORE_ID_INVALID_VALUE)

    // Plain comparisons, like transformIDEqual / transformIDIsInvalid.
    static inline b8 renderableIDEqual(RenderID a, RenderID b) { return a.value == b.value; }
    static inline b8 renderableIDIsInvalid(RenderID id)        { return id.value == STORE_ID_INVALID_VALUE; }
    #define RENDER_DEFAULT_CAPACITY    65536u          // about 1 MB
    #define RENDER_MATERIAL_FROM_MODEL ((u32)0xFFFFFFFFu) // materialID meaning "use the model's own materials"

    typedef struct
    {
        TransformID *transform;   // where to draw
        u32  *modelID;            // index into resources->modelBuffer
        u32  *materialID;         // RENDER_MATERIAL_FROM_MODEL, or one material for every mesh
        b8   *visible;
        u8   *generation;         // bumped when a slot is freed; an id with an old value is stale
        b8   *alive;
        u32  *freeSlots;          // stack of freed slot indices
        u32   freeCount;
        u32   highWater;          // slots [0, highWater) have been handed out at least once
        u32   liveCount;
        u32   capacity;           // fixed, so the pointers above never move
    } RenderableStore;

    DAPI extern RenderableStore *renderables;   // NULL until renderableStoreCreate

    DAPI b8   renderableStoreCreate(u32 capacity);
    DAPI void renderableStoreDestroy(void);

    // ERROR and RENDER_INVALID if the transform is not valid or the store is full.
    // Starts visible, with the model's own materials.
    DAPI RenderID renderableCreate(TransformID transform, u32 modelID);
    DAPI void     renderableDestroy(RenderID id);
    DAPI b8       renderableIsValid(RenderID id);
    DAPI void     renderableSetModel(RenderID id, u32 modelID);
    DAPI void     renderableSetMaterial(RenderID id, u32 materialID);   // RENDER_MATERIAL_FROM_MODEL to reset
    DAPI void     renderableSetVisible(RenderID id, b8 visible);
    // A stale id logs an ERROR and reads as model 0 / TRANSFORM_INVALID.
    DAPI u32         renderableGetModel(RenderID id);
    DAPI TransformID renderableGetTransform(RenderID id);

    static inline u32 renderableIndex(RenderID id) { return id.value & RENDER_INDEX_MASK; }

    // Give archetype row `row` a renderable using the row's transform, stored in the
    // row's Render field. ERROR and RENDER_INVALID if the archetype has no Render
    // field, the row has no valid transform, or the row already has a renderable.
    DAPI RenderID archetypeAttachRenderable(Archetype *arch, u32 row, u32 modelID);

    // Draws every live, visible renderable with r->defaultShader, culled against the
    // frustum and instanced per (model, material). Call once per frame inside the
    // scene pass.
    DAPI void rendererDrawRenderables(Renderer *r);

    // convenience acquire / release wrappers
    // Each returns an index into the buffer, or (u32)-1 on failure.

    // cameras
    DAPI u32  rendererAcquireCamera(Renderer *r, Vec3 pos, f32 fov, f32 aspect,
                                     f32 nearClip, f32 farClip);
    DAPI void rendererReleaseCamera(Renderer *r, u32 index);

    // instance buffers
    DAPI u32  rendererAcquireInstanceBuffer(Renderer *r, u32 capacity);
    DAPI void rendererReleaseInstanceBuffer(Renderer *r, u32 index);

    // GBuffers
    DAPI u32  rendererAcquireGBuffer(Renderer *r, u32 width, u32 height);
    DAPI void rendererReleaseGBuffer(Renderer *r, u32 index);

    // deferred rendering
    DAPI b8   rendererEnableDeferred(Renderer *r, u32 width, u32 height);
    DAPI void rendererDisableDeferred(Renderer *r);
    DAPI void rendererBeginDeferredPass(Renderer *r);
    DAPI void rendererEndDeferredPass(Renderer *r);
    DAPI void rendererLightingPass(Renderer *r, u32 lightingShader);

    // Debug views (see DebugView). The name is for menus and logs; the "from name" lookup
    // accepts that name or the number, ignoring case, and returns false when it is neither.
    DAPI const c8 *debugViewName(u32 view);
    DAPI b8        debugViewFromName(const c8 *text, u32 *outView);
    // Heat map colour for 0..1 (blue, cyan, green, yellow, red). The lighting shader has the same ramp.
    DAPI Vec3      debugHeatColour(f32 t);

    // convenience: set which camera rendererBeginFrame uploads to the UBO
    DAPI void rendererSetActiveCamera(Renderer *r, u32 index);

    DAPI Camera *rendererGetCamera(Renderer *r, u32 index);
    DAPI u32     rendererGetActiveCamera(Renderer *r);
    // Upload this camera to the core UBO and cull with it. For drawing one frame from
    // several cameras: call after rendererBeginFrame, once before each picture.
    DAPI void    rendererUseCamera(Renderer *r, const Camera *cam);

    // ---- Lights ----

    #define LIGHT_TYPE_POINT       0
    #define LIGHT_TYPE_DIRECTIONAL 1
    #define LIGHT_TYPE_SPOT        2
    #define MAX_LIGHTS             128

    typedef struct
    {
        f32 posX, posY, posZ;
        f32 range;
        f32 colorR, colorG, colorB;
        f32 intensity;
        f32 dirX, dirY, dirZ;
        f32 innerCone;
        f32 outerCone;
        u32 type;
        f32 _pad[2];
    } GPULight;

    DAPI void  rendererUploadLights(Renderer *r, const GPULight *lights, u32 count);
    DAPI u32   rendererGetLightSSBO(Renderer *r);

    //=====================================================================================================================
    // Shaders
    DAPI u32 initShader(const c8 *filename);

    // takes the code of a shader and creates said shader
    DAPI u32 createShader(const c8 *text, u32 type);
    DAPI u32 createProgram(u32 shader);

    // creates a program with two shaders, a vertex and fragment shader used to
    // render meshes with open gl
    DAPI u32 createGraphicsProgram(const c8 *vertPath, const c8 *fragPath);

    // creates a program with three shaders, a vertex , geometry and fragment
    // shader used to render meshes with open gl but with a geometry shader in
    // between to control the primitives
    DAPI u32 createGraphicsProgramWithGeometry(const c8 *vertPath,
                                               const c8 *geomPath,
                                               const c8 *fragPath);
    // craetes a compute shader program
    DAPI u32 createComputeProgram(const c8 *computePath);
    // error tool
    DAPI void checkShaderError(u32 shader, u32 flag, b8 isProgram,
                               const c8 *errorMessage);
    DAPI void freeShader(u32 shader);

    DAPI void updateShaderMVP(const u32 shader, const Transform transform,
                              const Camera camera);
    // New optimized functions for UBO rendering
    DAPI void updateShaderModel(u32 shaderProgram, const Transform transform);  
    //=====================================================================================================================
    // Uniform Buffer Object
    DAPI u32  createUBO(u32 size, const void *data, GLenum usage);
    DAPI void updateUBO(u32 ubo, u32 offset, u32 size, const void *data);
    DAPI void bindUBOBase(u32 ubo, u32 bindingPoint);
    DAPI void freeUBO(u32 ubo);
    DAPI u32  createCoreShaderUBO(void);
    DAPI void updateCoreShaderUBO(f32 timeSeconds, const Vec3 *camPos, const Mat4 *view, const Mat4 *projection);

    //=====================================================================================================================
    // Shader Storage Buffer Object
    DAPI u32  createSSBO(u32 size, const void *data, GLenum usage);
    DAPI void updateSSBO(u32 ssbo, u32 offset, u32 size, const void *data);
    DAPI void bindSSBOBase(u32 ssbo, u32 bindingPoint);
    DAPI void destroySSBO(u32 ssbo);

    // Textures
    // 32 textures MAX
    DAPI void bindTexture(u32 texture, u32 unit, GLenum type);
    // return the texture handle
    DAPI u32 initTexture(const c8 *fileName);
    // free texture from memory
    DAPI void freeTexture(u32 texture);
    // reset internal texture caches (call before memorySystemShutdown)
    DAPI void textureSystemReset(void);

    DAPI u32 createCubeMapTexture(const c8 **faces, u32 count);
    // Terrain stuff

    typedef struct
    {
        f32 *heights;
        i32 width;
        i32 height;
    } HeightMap;

    //====================================================================================================================
    // Materials
    #define RES_FOLDER "res/"
    // Engine pipeline shaders (G-buffer, deferred lighting, skybox) copied into every project
    // by the editor's copyEngineFiles. readResources skips this folder; runtime.c loads it by path.
    #define ENGINE_RES_SUBDIR "engine/"
    #define ENGINE_RES_FOLDER RES_FOLDER ENGINE_RES_SUBDIR
    #define MODEL_FOLDER "res/models/"
    #define TEXTURE_FOLDER "res/textures/"

    typedef struct
    {
        u32 albedoTex;
        u32 normalTex;
        u32 metallicTex;
        u32 roughnessTex;
        u32 roughness;
        u32 metallic;
        u32 transparency;
        u32 colour;
        u32 emissive;
        u32 alphaThreshold;
    } MaterialUniforms;

    typedef struct Material
    {
        u32 albedoTex;
        u32 normalTex;
        u32 metallicTex;
        u32 roughnessTex;
        f32 roughness;
        f32 metallic;
        f32 transparency;
        Vec3 colour;
        f32 emissive;
    } Material;

    //=====================================================================================================================
    //vertices and meshes
    typedef struct
    {
        Vec3 *positions; 
        Vec3 *normals;
        Vec2 *texCoords;
        //32 bytes per vertex
        u32 ammount;
    } Vertices;

    Vertices createVertices(const Vec3 pos, const Vec2 texCoord);

    typedef enum
    {
        POSITION_VERTEXBUFFER,
        TEXCOORD_VB,
        NORMAL_VB,
        INDEX_VB,
        TEXID_VB,
        NUM_BUFFERS
    } MeshType;

    typedef struct
    {
        // vertex array object (0 when buffered — uses GeometryBuffer's VAO)
        u32 vao;
        // interleaved vertex buffer object (0 when buffered)
        u32 vbo;
        // index buffer object (0 when buffered)
        u32 ebo;

        u32 subMeshCount;
        u32 drawCount;    // index count (or vertex count for non-indexed)

        // GeometryBuffer fields — only valid when buffered == true
        u32 baseVertex;   // first vertex in the global GeometryBuffer
        u32 firstIndex;   // first index  in the global GeometryBuffer
        b8  buffered;     // true = GPU data lives in resources->geoBuffer
    } Mesh;

    DAPI u32 loadMaterialTexture(struct aiMaterial *mat,
                                 enum aiTextureType type);

    DAPI void readMaterial(Material *out, struct aiMaterial *mat);
    DAPI MaterialUniforms getMaterialUniforms(u32 shader);
    DAPI Mesh *loadMeshFromAssimp(const c8 *filename, u32 *meshCount);
    DAPI Mesh *loadMeshFromAssimpScene(const struct aiScene *scene,
                                       u32 *meshCount);
    DAPI Material *loadMaterialFromAssimp(struct aiScene *scene, u32 *count);

    DAPI void updateMaterial(Material *material,
                             const MaterialUniforms *uniforms);

    // Save a material to a .drmt preset file.  Texture handles are converted
    // to names so the file is portable across sessions.
    DAPI b8 saveMaterial(const c8 *filePath, const c8 *name, const Material *mat);

    // Load a material from a .drmt preset file.  Texture names are resolved
    // back to GL handles via the current ResourceManager.
    // outName receives the stored preset name (may be NULL).  nameSize is the
    // buffer capacity for outName.  Returns a zeroed Material on failure.
    DAPI Material loadMaterial(const c8 *filePath, c8 *outName, u32 nameSize);
    // draws a given mesh
    DAPI void drawMesh(Mesh *mesh);
    // creates a mesh from vertices and indices
    DAPI b8 createMesh(Mesh *mesh, const Vertices *vertices, u32 numVertices,
                         const u32 *indices, u32 numIndices);
    // loads a mesh from a mesh file

    // DAPI Mesh* loadMesh(const char* filename, u32* outMeshCount);

    DAPI void initMeshFromModel(Mesh *mesh, const IndexedModel model);
    // free the mesh from memory
    DAPI void freeMesh(Mesh *mesh);

    // creates a plane essentially
    DAPI Mesh *createTerrainMeshWithHeight(u32 cellsX, u32 cellsZ, f32 cellSize,
                                           f32 heightScale,
                                           const c8 *computeShaderPath,
                                           HeightMap *output);
    DAPI Mesh *createTerrainMesh(u32 cellsX, u32 cellsZ,
                                 f32 cellSize);
    DAPI Mesh *createBoxMesh();
    DAPI Mesh *createPlaneMesh();
    DAPI Mesh *createSphereMesh();
    DAPI Mesh *createSkyboxMesh();
    DAPI Mesh *createQuadMesh();


    // Double-buffered instance SSBO: CPU writes to one buffer while GPU reads
    // from the other.  glFenceSync prevents overwriting data the GPU still needs.
    #define INST_BUF_COUNT 2
    typedef struct
    {
        Mat4 *data;      // points to maps[writeIdx] — write here each frame
        u32   buffer[INST_BUF_COUNT];   // two GL buffer objects
        Mat4 *maps[INST_BUF_COUNT];     // persistent mappings per buffer
        void *fences[INST_BUF_COUNT];   // GLsync fences (void* to avoid GL header here)
        u32   capacity;  // fixed at creation (MAX_ENTITY)
        u32   count;     // instances written this frame; reset to 0 before writing
        u32   writeIdx;  // 0 or 1: which buffer the CPU writes to this frame
        b8    ready;
    } InstanceBuffer;

    DAPI void instanceBufferCreate    (InstanceBuffer* buf, u32 capacity);
    DAPI void instanceBufferDestroy   (InstanceBuffer* buf);
    DAPI void instanceBufferFlushRange(InstanceBuffer* buf, u32 offset, u32 count);
    DAPI void instanceBufferAdvance   (InstanceBuffer* buf);  // rotate to next buffer + wait on fence

    //=====================================================================================================================
    // Indirect rendering API — continued from struct definition above (see IndirectBuffer near Renderer)
    //=====================================================================================================================

    DAPI IndirectBuffer *indirectBufferCreate(u32 maxCommands);
    DAPI void           indirectBufferDestroy(IndirectBuffer *buf);
    DAPI void           indirectBufferReset(IndirectBuffer *buf);  // clear for next frame
    DAPI b8             indirectBufferAddCommand(IndirectBuffer *buf, u32 modelID,
                                                  u32 firstIndex, u32 indexCount,
                                                  u32 baseVertex, u32 baseInstance);
    DAPI void           indirectBufferUpload(IndirectBuffer *buf);  // push CPU data to GPU
    DAPI void           indirectBufferDispatch(IndirectBuffer *buf, u32 shaderProgram);  // issue draw

    //=====================================================================================================================
    // GeometryBuffer — single GPU VBO+EBO mega-buffer for all static mesh geometry
    //
    // All mesh vertex and index data is packed into one large allocation on the GPU.
    // Each Mesh records its baseVertex / firstIndex offsets so drawMesh() can issue
    // glDrawElementsBaseVertex without switching buffers.
    //
    // Vertex layout (interleaved, 32 bytes per vertex):
    //   [0..11]  Vec3 position
    //   [12..19] Vec2 texCoord
    //   [20..31] Vec3 normal
    //
    // Usage:
    //   resources->geoBuffer is created automatically in initSystems().
    //   When the buffer is non-NULL, initMeshFromModel() uploads into it
    //   instead of creating standalone VAO/VBO/EBO objects.

    #define GEO_VERTEX_STRIDE 32u   // sizeof(Vec3)+sizeof(Vec2)+sizeof(Vec3)

    typedef struct
    {
        u32  vao;           // single global VAO — shared by all buffered meshes
        u32  vbo;           // vertex buffer (all mesh vertices, interleaved)
        u32  ebo;           // index  buffer (all mesh indices, u32)
        u32  maxVertices;   // capacity in vertex count
        u32  maxIndices;    // capacity in index  count
        u32  vertexCount;   // vertices uploaded so far
        u32  indexCount;    // indices  uploaded so far
    } GeometryBuffer;

    // Create the geometry buffer with room for maxVertices vertices and maxIndices indices.
    // Must be called AFTER the OpenGL context is alive (i.e. after initDisplay).
    DAPI GeometryBuffer *geometryBufferCreate(u32 maxVertices, u32 maxIndices);
    DAPI void            geometryBufferDestroy(GeometryBuffer *buf);

    // Upload one mesh's geometry into the buffer.
    // Fills mesh->baseVertex, mesh->firstIndex, mesh->drawCount, mesh->buffered.
    // Returns false if the buffer is full.
    DAPI b8 geometryBufferUpload(GeometryBuffer *buf, Mesh *mesh,
                                  const void *interleavedVertices, u32 vertexCount,
                                  const u32  *indices,             u32 indexCount);

    // framebuffer
    typedef struct Framebuffer
    {
        u32 fbo;
        u32 texture;
        u32 rbo;
        u32 width;
        u32 height;
        GLenum internalFormat;
        b8 hasDepth;
        c8 name[32];       // for GPU captures and the render target list; see framebufferSetName

    } Framebuffer;

    DAPI Framebuffer createFramebuffer(u32 width, u32 height,
                                       GLenum internalFormat, b8 hasDepth);
    DAPI void resizeFramebuffer(Framebuffer *fb, u32 width, u32 height);
    DAPI void bindFramebuffer(Framebuffer *fb);
    DAPI void unbindFramebuffer(void);
    DAPI void destroyFramebuffer(Framebuffer *fb);
   
    typedef struct GBuffer {
        u32 fbo;
        u32 positionTex;
        u32 normalTex;
        u32 albedoSpecTex;
        u32 depthTex;
        u32 width;
        u32 height;
    } GBuffer;
  
    DAPI GBuffer createGBuffer(u32 width, u32 height);
    DAPI void    destroyGBuffer(GBuffer *gb);
    // Names the framebuffer, its image and its depth buffer for GPU captures and the
    // render target list. createFramebuffer names them "Framebuffer <id>" until this is called.
    DAPI void    framebufferSetName(Framebuffer *fb, const c8 *name);

    typedef struct
    {
        c8 *name;           // the name of the model
        u32 *meshIndices;     // buffer of indices that point to the meshes
        u32 *materialIndices; // materials to use for the mesh
        u32 meshCount;        // how many meshes are in the buffer
        u32 materialCount;    // how many materials are in the buffer
        f32 boundingRadius;   // bounding sphere radius at scale=1 (for frustum culling)
    } Model;
    DAPI void draw(Model *model, u32 shader, b8 shouldUpdateMaterials);


    // audio clip — decoded PCM owned by the resource manager
    typedef struct
    {
        c8            name[256];
        u8           *pcm;
        u32           byteLen;
        SDL_AudioSpec spec;
    } AudioClip;

    // resource manager
    typedef struct
    {
        Material *materialBuffer;
        Mesh *meshBuffer;
        Model *modelBuffer;
        u32 *textureHandles;
        u32 *shaderHandles;
        u8 *textureFlags;  // texture metadata: bit 0 = isTransparent
        f32 *textureAlphaThresholds;  // per-texture alpha cutoff threshold (0-1)
        u32 *textureWrapModes;  // GL wrap mode: GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT
        u32 *textureFilterModes;  // GL filter mode: GL_LINEAR, GL_NEAREST
        AudioClip *audioBuffer;

        // Global geometry pool — owned by the resource manager
        GeometryBuffer *geoBuffer;
        HashMap textureIDs;
        HashMap shaderIDs;
        HashMap mesheIDs;
        HashMap modelIDs;
        HashMap materialIDs;
        HashMap audioIDs;
        // TODO: create seperate meta data struct
        //  meta data
        u32 materialCount;
        u32 meshCount;
        u32 modelCount;
        u32 textureCount;
        u32 shaderCount;
        u32 audioCount;

        u32 materialUsed;
        u32 meshUsed;
        u32 modelUsed;
        u32 textureUsed;
        u32 shaderUsed;
        u32 audioUsed;
    } ResourceManager;

    DAPI extern ResourceManager *resources;

    DAPI ResourceManager *createResourceManager(u32 materialCount,
                                                u32 textureCount, u32 meshCount,
                                                u32 modelCount, u32 shaderCount,
                                                u32 audioCount);
    void cleanUpResourceManager(ResourceManager *manager);
    DAPI void readResources(ResourceManager *manager, const c8 *filename);
    // After readResources(), overlay any saved .drmt presets on top of the
    // Assimp-generated materials.  For each entry in materialIDs, checks
    // <projectDir>/materials/<matName>.drmt and overwrites if found.
    DAPI void applyMaterialPresets(ResourceManager *manager, const c8 *projectDir);
    
    // Texture metadata persistence (alpha cutoff flags and thresholds)
    DAPI void saveTextureMetadata(const c8 *filePath);
    DAPI void loadTextureMetadata(const c8 *filePath);

    // typed resource getters
    // Bounds-checked access into the resource manager buffers.
    // Return NULL / 0 when the index is out of range.
    DAPI Mesh     *resGetMesh(u32 index);
    DAPI Model    *resGetModel(u32 index);
    DAPI Material *resGetMaterial(u32 index);
    DAPI u32       resGetTexture(u32 index);
    DAPI u32       resGetShader(u32 index);

    // Name-based lookup: resolves the name through the hash map, then returns
    // the buffer element.  Returns NULL / 0 when not found.
    DAPI Mesh     *resGetMeshByName(const c8 *name);
    DAPI Model    *resGetModelByName(const c8 *name);
    DAPI Material *resGetMaterialByName(const c8 *name);
    DAPI u32       resGetTextureByName(const c8 *name);
    DAPI u32       resGetShaderByName(const c8 *name);

    // shader


    DAPI void loadModelFromAssimp(ResourceManager *manager,
                                  const c8 *filename);
    DAPI void resRegisterPrimitive(ResourceManager *manager,
                                   const c8 *name, Mesh *mesh);
    // Register the built-in "Box", "Plane" and "Sphere" models. Scenes refer to them by
    // these names. Safe to call twice: names already registered are skipped.
    DAPI void resRegisterBuiltinPrimitives(ResourceManager *manager);

    // audio lookup helpers
    DAPI i32       resFindAudio(const c8 *name);
    DAPI AudioClip *resGetAudio(u32 index);

    //=====================================================================================================================
    // Audio system
    //=====================================================================================================================

#define AUDIO_MAX_VOICES 32

    typedef struct
    {
        SDL_AudioStream *stream;
        b8               active;
    } AudioVoice;

    typedef struct
    {
        SDL_AudioDeviceID device;
        SDL_AudioStream  *musicStream;
        AudioVoice        voices[AUDIO_MAX_VOICES];
        b8                musicLoop;
        u32               musicClipIdx;  // index into resources->audioBuffer, U32_MAX = none
        u32               musicCursor;   // byte offset into pcm for looping
        f32               masterVol;
        f32               sfxVol;
        f32               musicVol;
    } AudioSystem;

    DAPI extern AudioSystem *audio;

    DAPI b8   audioInit(void);
    DAPI void audioShutdown(void);
    DAPI void audioPump(void);          // call once per frame to refill music, reap finished voices

    DAPI i32  playSound(const c8 *name, f32 volume);
    DAPI i32  playSoundID(u32 audioIdx, f32 volume);
    DAPI void stopSound(i32 voice);

    DAPI void playMusic(const c8 *name, b8 loop);
    DAPI void stopMusic(void);
    DAPI void pauseMusic(b8 paused);

    DAPI void setMasterVolume(f32 v);
    DAPI void setSfxVolume(f32 v);
    DAPI void setMusicVolume(f32 v);

    // keys
    // keyboard keys enum
    typedef enum
    {
        // alphabetical keys
        KEY_A = SDL_SCANCODE_A,
        KEY_B = SDL_SCANCODE_B,
        KEY_C = SDL_SCANCODE_C,
        KEY_D = SDL_SCANCODE_D,
        KEY_E = SDL_SCANCODE_E,
        KEY_F = SDL_SCANCODE_F,
        KEY_G = SDL_SCANCODE_G,
        KEY_H = SDL_SCANCODE_H,
        KEY_I = SDL_SCANCODE_I,
        KEY_J = SDL_SCANCODE_J,
        KEY_K = SDL_SCANCODE_K,
        KEY_L = SDL_SCANCODE_L,
        KEY_M = SDL_SCANCODE_M,
        KEY_N = SDL_SCANCODE_N,
        KEY_O = SDL_SCANCODE_O,
        KEY_P = SDL_SCANCODE_P,
        KEY_Q = SDL_SCANCODE_Q,
        KEY_R = SDL_SCANCODE_R,
        KEY_S = SDL_SCANCODE_S,
        KEY_T = SDL_SCANCODE_T,
        KEY_U = SDL_SCANCODE_U,
        KEY_V = SDL_SCANCODE_V,
        KEY_W = SDL_SCANCODE_W,
        KEY_X = SDL_SCANCODE_X,
        KEY_Y = SDL_SCANCODE_Y,
        KEY_Z = SDL_SCANCODE_Z,

        // Number keys
        KEY_1 = SDL_SCANCODE_1,
        KEY_2 = SDL_SCANCODE_2,
        KEY_3 = SDL_SCANCODE_3,
        KEY_4 = SDL_SCANCODE_4,
        KEY_5 = SDL_SCANCODE_5,
        KEY_6 = SDL_SCANCODE_6,
        KEY_7 = SDL_SCANCODE_7,
        KEY_8 = SDL_SCANCODE_8,
        KEY_9 = SDL_SCANCODE_9,
        KEY_0 = SDL_SCANCODE_0,

        // Function keys
        KEY_F1 = SDL_SCANCODE_F1,
        KEY_F2 = SDL_SCANCODE_F2,
        KEY_F3 = SDL_SCANCODE_F3,
        KEY_F4 = SDL_SCANCODE_F4,
        KEY_F5 = SDL_SCANCODE_F5,
        KEY_F6 = SDL_SCANCODE_F6,
        KEY_F7 = SDL_SCANCODE_F7,
        KEY_F8 = SDL_SCANCODE_F8,
        KEY_F9 = SDL_SCANCODE_F9,
        KEY_F10 = SDL_SCANCODE_F10,
        KEY_F11 = SDL_SCANCODE_F11,
        KEY_F12 = SDL_SCANCODE_F12,
        KEY_F13 = SDL_SCANCODE_F13,
        KEY_F14 = SDL_SCANCODE_F14,
        KEY_F15 = SDL_SCANCODE_F15,
        KEY_F16 = SDL_SCANCODE_F16,
        KEY_F17 = SDL_SCANCODE_F17,
        KEY_F18 = SDL_SCANCODE_F18,
        KEY_F19 = SDL_SCANCODE_F19,
        KEY_F20 = SDL_SCANCODE_F20,
        KEY_F21 = SDL_SCANCODE_F21,
        KEY_F22 = SDL_SCANCODE_F22,
        KEY_F23 = SDL_SCANCODE_F23,
        KEY_F24 = SDL_SCANCODE_F24,

        // Special keys
        KEY_ESCAPE = SDL_SCANCODE_ESCAPE,
        KEY_TAB = SDL_SCANCODE_TAB,
        KEY_CAPSLOCK = SDL_SCANCODE_CAPSLOCK,
        KEY_LSHIFT = SDL_SCANCODE_LSHIFT,
        KEY_RSHIFT = SDL_SCANCODE_RSHIFT,
        KEY_LCTRL = SDL_SCANCODE_LCTRL,
        KEY_RCTRL = SDL_SCANCODE_RCTRL,
        KEY_LALT = SDL_SCANCODE_LALT,
        KEY_RALT = SDL_SCANCODE_RALT,
        KEY_LGUI = SDL_SCANCODE_LGUI, // Windows/Command key
        KEY_RGUI = SDL_SCANCODE_RGUI, // Windows/Command key
        KEY_SPACE = SDL_SCANCODE_SPACE,
        KEY_RETURN = SDL_SCANCODE_RETURN,
        KEY_BACKSPACE = SDL_SCANCODE_BACKSPACE,
        KEY_INSERT = SDL_SCANCODE_INSERT,
        KEY_DELETE = SDL_SCANCODE_DELETE,
        KEY_HOME = SDL_SCANCODE_HOME,
        KEY_END = SDL_SCANCODE_END,
        KEY_PAGEUP = SDL_SCANCODE_PAGEUP,
        KEY_PAGEDOWN = SDL_SCANCODE_PAGEDOWN,

        // Arrow keys
        KEY_RIGHT = SDL_SCANCODE_RIGHT,
        KEY_LEFT = SDL_SCANCODE_LEFT,
        KEY_DOWN = SDL_SCANCODE_DOWN,
        KEY_UP = SDL_SCANCODE_UP,

        // Numpad
        KEY_NUMLOCK = SDL_SCANCODE_NUMLOCKCLEAR,
        KEY_NUMPAD_DIVIDE = SDL_SCANCODE_KP_DIVIDE,
        KEY_NUMPAD_MULTIPLY = SDL_SCANCODE_KP_MULTIPLY,
        KEY_NUMPAD_MINUS = SDL_SCANCODE_KP_MINUS,
        KEY_NUMPAD_PLUS = SDL_SCANCODE_KP_PLUS,
        KEY_NUMPAD_ENTER = SDL_SCANCODE_KP_ENTER,
        KEY_NUMPAD_1 = SDL_SCANCODE_KP_1,
        KEY_NUMPAD_2 = SDL_SCANCODE_KP_2,
        KEY_NUMPAD_3 = SDL_SCANCODE_KP_3,
        KEY_NUMPAD_4 = SDL_SCANCODE_KP_4,
        KEY_NUMPAD_5 = SDL_SCANCODE_KP_5,
        KEY_NUMPAD_6 = SDL_SCANCODE_KP_6,
        KEY_NUMPAD_7 = SDL_SCANCODE_KP_7,
        KEY_NUMPAD_8 = SDL_SCANCODE_KP_8,
        KEY_NUMPAD_9 = SDL_SCANCODE_KP_9,
        KEY_NUMPAD_0 = SDL_SCANCODE_KP_0,
        KEY_NUMPAD_PERIOD = SDL_SCANCODE_KP_PERIOD,

        // Additional keys
        KEY_GRAVE = SDL_SCANCODE_GRAVE, // ` key
        KEY_MINUS = SDL_SCANCODE_MINUS,
        KEY_EQUALS = SDL_SCANCODE_EQUALS,
        KEY_LEFTBRACKET = SDL_SCANCODE_LEFTBRACKET,
        KEY_RIGHTBRACKET = SDL_SCANCODE_RIGHTBRACKET,
        KEY_BACKSLASH = SDL_SCANCODE_BACKSLASH,
        KEY_SEMICOLON = SDL_SCANCODE_SEMICOLON,
        KEY_APOSTROPHE = SDL_SCANCODE_APOSTROPHE,
        KEY_COMMA = SDL_SCANCODE_COMMA,
        KEY_PERIOD = SDL_SCANCODE_PERIOD,
        KEY_SLASH = SDL_SCANCODE_SLASH,

        // Media and application keys
        KEY_PRINTSCREEN = SDL_SCANCODE_PRINTSCREEN,
        KEY_SCROLLLOCK = SDL_SCANCODE_SCROLLLOCK,
        KEY_PAUSE = SDL_SCANCODE_PAUSE,
        KEY_MENU = SDL_SCANCODE_MENU,
        KEY_MUTE = SDL_SCANCODE_MUTE,
        KEY_VOLUMEUP = SDL_SCANCODE_VOLUMEUP,
        KEY_VOLUMEDOWN = SDL_SCANCODE_VOLUMEDOWN,

        // Last key indicator (useful for array sizes)
        KEY_COUNT = SDL_SCANCODE_COUNT,

    } KeyCode;

    typedef enum
    {
        // joystick and gamepad inputs
        BUTTON_X = SDL_GAMEPAD_BUTTON_WEST,
        BUTTON_Y = SDL_GAMEPAD_BUTTON_NORTH,
        BUTTON_A = SDL_GAMEPAD_BUTTON_SOUTH,
        BUTTON_B = SDL_GAMEPAD_BUTTON_EAST,
        BUTTON_SQUARE = SDL_GAMEPAD_BUTTON_WEST,
        BUTTON_CIRCLE = SDL_GAMEPAD_BUTTON_EAST,
        BUTTON_TRIANGLE = SDL_GAMEPAD_BUTTON_NORTH,
        BUTTON_CROSS = SDL_GAMEPAD_BUTTON_SOUTH,

        BUTTON_BACK = SDL_GAMEPAD_BUTTON_BACK,
        BUTTON_GUIDE = SDL_GAMEPAD_BUTTON_GUIDE,
        BUTTON_START = SDL_GAMEPAD_BUTTON_START,
        BUTTON_LEFTSTICK = SDL_GAMEPAD_BUTTON_LEFT_STICK,
        BUTTON_RIGHTSTICK = SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        BUTTON_LEFTSHOULDER = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
        BUTTON_RIGHTSHOULDER = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        // D-pad buttons
        BUTTON_DPAD_UP = SDL_GAMEPAD_BUTTON_DPAD_UP,
        BUTTON_DPAD_DOWN = SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        BUTTON_DPAD_LEFT = SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        BUTTON_DPAD_RIGHT = SDL_GAMEPAD_BUTTON_DPAD_RIGHT
    } ControllerCode;

    typedef enum
    {
        JOYSTICK_LEFT_X = SDL_GAMEPAD_AXIS_LEFTX,
        JOYSTICK_RIGHT_X = SDL_GAMEPAD_AXIS_RIGHTX,
        JOYSTICK_LEFT_Y = SDL_GAMEPAD_AXIS_LEFTY,
        JOYSTICK_RIGHT_Y = SDL_GAMEPAD_AXIS_RIGHTY,
        JOYSTICK_TRIGGER_LEFT = SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
        JOYSTICK_TRIGGER_RIGHT = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER
    } JoystickCode;

    // Mouse buttons enum
    enum MouseButton
    {
        MOUSE_LEFT = 0,
        MOUSE_RIGHT = 1,
        MOUSE_MIDDLE = 2,
        MOUSE_X1 = 3,
        MOUSE_X2 = 4,
        MOUSE_BUTTON_COUNT = 5
    };

    // APPLICATION

    enum ApplicationState
    {
        RUN,
        EXIT
    };

    //=====================================================================================================================
    // Profiler — per-frame scoped timing, GPU timing, draw/geometry/state counters
    //
    // Usage:
    //   PROFILE_SCOPE("label");           // auto-timed scope (cleanup attribute)
    //   PROFILE_CYCLES_BEGIN(var);         // manual cycle range start
    //   PROFILE_CYCLES_END(var, out);      // manual cycle range end
    //
    // Enabled when DRUID_PROFILE is defined (-DDRUID_PROFILE in CMake).
    //=====================================================================================================================

#define PROFILE_MAX_ENTRIES 128

    // Inline RDTSC — ~5 cycles, no function call overhead
    static inline u64 profileRDTSC_(void)
    {
    #if defined(_MSC_VER)
        return __rdtsc();
    #elif defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        u32 lo, hi;
        __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
        return ((u64)hi << 32) | lo;
    #else
        return SDL_GetPerformanceCounter();
    #endif
    }

    // GPU passes that get their own timer. One fixed list: the profiler panel, the debug
    // groups in a RenderDoc capture and the per-pass counters all use these names.
    typedef enum GpuPass
    {
        GPU_PASS_GEOMETRY = 0,   // G-buffer fill (or the forward draw when deferred is off)
        GPU_PASS_LIGHTING,       // full-screen lighting + the depth blit after it
        GPU_PASS_SKYBOX,
        GPU_PASS_POST,           // post-processing / blit into the picture the UI shows
        GPU_PASS_GIZMOS,
        GPU_PASS_UI,             // Dear ImGui
        GPU_PASS_OTHER,          // anything else that wants a name (picking, previews)
        GPU_PASS_COUNT
    } GpuPass;

    typedef struct
    {
        const c8 *name;
        u64       cycles;
        f64       elapsed_us;
    } ProfileEntry;

    typedef struct
    {
        // scoped timing entries
        ProfileEntry entries[PROFILE_MAX_ENTRIES];
        u32          count;

        // CPU frame timing (RDTSC)
        u64          frameCycles;
        f64          frameTime_us;

        // GPU frame timing (GL_TIME_ELAPSED, double-buffered)
        f64          gpuFrameTime_us;

        // draw call / geometry counters
        u32          drawCalls;
        u32          triangles;
        u32          vertices;
        u32          entityCount;

        // GL state change counters (per frame)
        u32          shaderBinds;       // glUseProgram calls
        u32          textureBinds;      // glBindTexture calls
        u32          vaoBinds;          // glBindVertexArray calls
        u32          bufferBinds;       // glBindBuffer calls (VBO/EBO/SSBO)
        u32          uniformUploads;    // uniform set calls (glUniform*)
        u32          fboBinds;          // glBindFramebuffer calls

        // buffer upload stats
        u32          bufferUploadsCount;    // number of glBufferSubData / glBufferData calls
        u64          bufferUploadBytes;     // total bytes uploaded to GPU this frame

        // memory allocation tracking (malloc/free)
        u64          heapAllocBytes;    // total bytes allocated this frame
        u32          heapAllocCount;    // number of malloc calls this frame
        u64          heapFreeCount;     // number of free calls this frame
        u64          heapLiveBytes;     // running total of live heap (alloc - free)

        // GPU pipeline queries (GL_PRIMITIVES_GENERATED)
        u64          primitivesGenerated;

        // Cache analysis (computed per-test, constant for a given entity count + layout)
        u64          cacheWorkingSetBytes;    // total bytes accessed per frame (hot path)
        u64          cacheLinesAccessed;      // unique 64B cache lines touched
        u64          cacheUsefulBytes;        // bytes actually read/written from those lines
        u64          cacheWastedBytes;        // bytes loaded but not used (pollution)
        f64          cacheUtilisation;        // useful / fetched as 0-100%
        u64          estL1Misses;             // estimated L1 misses (working set > L1)
        u64          estL2Misses;             // estimated L2 misses (working set > L2)
        u64          estL3Misses;             // estimated L3 misses → RAM accesses

        // Per-pass GPU time (microseconds), from timestamp queries (see profileGpuPassBegin).
        // Nested passes are timed exclusively, so the passes add up without double counting.
        // Like gpuFrameTime_us this is read back one or two frames late.
        f64          gpuPassTime_us[GPU_PASS_COUNT];
        f64          gpuPassSum_us;           // all passes added up; the rest of gpuFrameTime_us is unattributed

        // More draw counters (drawCalls and triangles above include these draws too)
        u32          instancedDraws;          // glDraw*Instanced calls
        u32          indirectDraws;           // glMultiDrawElementsIndirect calls
        u32          indirectCommands;        // draw commands inside those calls
    } ProfileFrame;

    //=====================================================================================================================
    // Cache topology — detected at startup via OS API (Windows: GetLogicalProcessorInformation)
    //=====================================================================================================================
    typedef struct
    {
        u32 l1dSize;       // L1 data cache size in bytes
        u32 l2Size;        // L2 cache size in bytes
        u32 l3Size;        // L3 cache size in bytes
        u32 lineSize;      // cache line size in bytes (typically 64)
    } CacheInfo;

    // Detect CPU cache topology at startup. Fills CacheInfo with L1/L2/L3 sizes.
    DAPI void profileDetectCaches(CacheInfo *out);

    // Get the detected cache info (call profileDetectCaches first)
    DAPI const CacheInfo *profileGetCacheInfo(void);

    // Estimate cache performance for a known access pattern.
    // entityCount: number of entities iterated
    // bytesPerEntity: total bytes fetched per entity (e.g. sizeof(SpaceBodyAoS) = 116)
    // usefulBytesPerEntity: bytes actually used per entity (e.g. 56 for physics hot fields)
    // numArrays: number of separate contiguous arrays (SoA = 14, AoS = 1)
    // Results written into the current ProfileFrame cache fields.
    DAPI void profileEstimateCache(u32 entityCount, u32 bytesPerEntity,
                                   u32 usefulBytesPerEntity, u32 numArrays);

    typedef struct { const c8 *name; u64 startCycles; } ProfileScope_;

    DAPI void profileScopeEnd_(ProfileScope_ *s);

    DAPI void               profileCalibrate(void);
    DAPI void               profileBeginFrame(void);
    DAPI void               profileEndFrame(void);
    DAPI void               profileRecordEntry(const c8 *name, u64 cycles, f64 elapsed_us);
    DAPI const ProfileFrame *profileGetCurrentFrame(void);

    // geometry counters (called from drawMesh, etc.)
    DAPI void               profileAddTriangles(u32 count);
    DAPI void               profileAddVertices(u32 count);
    DAPI void               profileAddEntities(u32 count);

    // GL state change tracking (call from wrappers or manually)
    DAPI void               profileCountShaderBind(void);
    DAPI void               profileCountTextureBind(void);
    DAPI void               profileCountVAOBind(void);
    DAPI void               profileCountBufferBind(void);
    DAPI void               profileCountUniformUpload(void);
    DAPI void               profileCountFBOBind(void);
    DAPI void               profileCountBufferUpload(u64 bytes);
    DAPI void               profileCountInstancedDraw(void);
    DAPI void               profileCountIndirectDraw(u32 commands, u32 triangles);

    // ---- GPU pass timers ----
    //
    // profileGpuPassBegin(GPU_PASS_LIGHTING); ...GL calls...; profileGpuPassEnd();
    //
    // Also opens/closes a debug group of the same name (see gpuPushGroup), so a RenderDoc
    // capture shows the same passes. Passes may nest: the outer pass stops its clock while the
    // inner one runs. Beginning the pass that is already innermost is allowed (it just counts
    // up), so a function that is a pass by itself can be called from inside that pass.
    // Call only between profileBeginFrame and profileEndFrame (outside, only the debug group
    // is made). Every Begin needs an End.
    DAPI void               profileGpuPassBegin(GpuPass pass);
    DAPI void               profileGpuPassEnd(void);
    DAPI const c8          *profileGpuPassName(GpuPass pass);

    // ---- Render target list ----
    //
    // Every colour/depth image the engine renders into registers here (G-buffer, framebuffers).
    // The size is width * height * bytes per pixel of the format: no mip levels, no driver
    // padding or compression, so treat it as approximate.
    typedef enum GpuTargetKind { GPU_TARGET_TEXTURE = 0, GPU_TARGET_RENDERBUFFER } GpuTargetKind;

    typedef struct GpuRenderTarget
    {
        c8   name[48];
        c8   format[16];      // "RGBA16F", or "0x1234" for a format the profiler does not know
        u32  width;
        u32  height;
        u64  bytes;           // approximate
    } GpuRenderTarget;

    // Add a target, or update it when (kind, glName) is already registered.
    DAPI void profileRenderTargetSet(GpuTargetKind kind, u32 glName, const c8 *name,
                                     u32 width, u32 height, GLenum internalFormat);
    DAPI void profileRenderTargetRemove(GpuTargetKind kind, u32 glName);
    // Number of targets; *out points at an array of that many (valid until the next Set/Remove).
    // Drops entries whose GL object no longer exists, so a target freed behind the engine's
    // back does not stay in the list.
    DAPI u32  profileRenderTargetList(const GpuRenderTarget **out);

    //=====================================================================================================================
    // GPU debug: object labels, debug groups and driver messages (KHR_debug, GL 4.3)
    //
    // Labels and groups make a RenderDoc / Nsight capture read as named passes and named
    // resources. Driver messages (errors, performance warnings) go to the engine log.
    // All of it quietly does nothing when the context has no KHR_debug.

    typedef enum GpuDebugMode
    {
        GPU_DEBUG_MESSAGES_OFF = 0,   // no driver messages
        GPU_DEBUG_MESSAGES_ON,        // default: errors, performance, portability... not notifications
        GPU_DEBUG_MESSAGES_VERBOSE,   // ON plus the driver's notifications (very noisy on NVIDIA)
        GPU_DEBUG_MESSAGES_SYNC       // ON, but called inside the offending GL call, so a debugger
                                      // breakpoint in the callback shows who made it. Slower.
    } GpuDebugMode;

    // Called by initDisplay once glewInit has worked. Reads DRUID_GL_DEBUG = off|on|verbose|sync.
    DAPI void gpuDebugInit(void);
    DAPI b8   gpuDebugAvailable(void);
    DAPI void gpuDebugSetMessages(GpuDebugMode mode);
    DAPI GpuDebugMode gpuDebugGetMessages(void);
    // Moves queued driver messages into the log. Call on the main thread; profileBeginFrame does.
    DAPI void gpuDebugDrainMessages(void);

    // identifier is GL_BUFFER, GL_SHADER, GL_PROGRAM, GL_VERTEX_ARRAY, GL_FRAMEBUFFER,
    // GL_RENDERBUFFER or GL_TEXTURE. The object must exist (generated AND bound once, for buffers).
    DAPI void gpuLabel(GLenum identifier, u32 name, const c8 *label);
#if defined(__GNUC__)
    #define GPU_PRINTF_CHECK __attribute__((format(printf, 3, 4)))   // MSVC has no such attribute
#else
    #define GPU_PRINTF_CHECK
#endif
    DAPI void gpuLabelf(GLenum identifier, u32 name, const c8 *fmt, ...) GPU_PRINTF_CHECK;
    // Reads a label back (for tests). False when there is none or KHR_debug is missing.
    DAPI b8   gpuGetLabel(GLenum identifier, u32 name, c8 *out, u32 outSize);
    DAPI void gpuPushGroup(const c8 *name);
    DAPI void gpuPopGroup(void);

    // memory tracking
    DAPI void               profileCountAlloc(u64 bytes);
    DAPI void               profileCountFree(u64 bytes);

    DAPI extern u32 g_drawCalls;
    DAPI extern u32 g_triangles;
    DAPI extern u32 g_vertices;

#ifdef DRUID_PROFILE
#define PROFILE_SCOPE(label) \
    ProfileScope_ _pscope_##__LINE__ __attribute__((cleanup(profileScopeEnd_))) = \
        { (label), profileRDTSC_() }
#define PROFILE_CYCLES_BEGIN(var) u64 var = profileRDTSC_()
#define PROFILE_CYCLES_END(var, out) (out) = profileRDTSC_() - (var)
#else
#define PROFILE_SCOPE(label) ((void)0)
#define PROFILE_CYCLES_BEGIN(var) ((void)0)
#define PROFILE_CYCLES_END(var, out) ((void)0)
#endif

    //=====================================================================================================================

    extern double FPS;
    typedef struct
    {
        void (*init)();
        void (*update)(f32);
        void (*render)(f32);
        void (*destroy)();
        // Each app is expected to pump SDL itself (SDL_PumpEvents + SDL_PollEvent
        // loop) inside its own inputProcess — see hubProcessInput / editorProcessInput.
        // Don't route this through druid.dll's processInput() via a callback; that
        // was found to trigger an NVIDIA-driver-level hang. See inputUpdate() in
        // application.c for details.
        void (*inputProcess)(void *);
        c8   title[MAX_PATH_LENGTH];
        enum ApplicationState state;
        f32  width;
        f32  height;
        f64  fps;
    } Application;

    // function pointer typedef
    typedef void (*FncPtrFloat)(f32);
    typedef void (*FncPtr)();

    DAPI Application *createApplication(const c8* title,FncPtr init, FncPtrFloat update,
                                        FncPtrFloat render, FncPtr destroy);
    DAPI void run(Application *app);
    DAPI void destroyApplication(Application *app);

    // methods to make the application run
    DAPI void initSystems(const Application *app);
    DAPI void startApplication(Application *app);

    DAPI void applicationRenderStep(Application *app, f32 dt);

    //=====================================================================================================================
    // Game Runtime — owns scene/physics/shaders lifecycle for both standalone and editor-play.
    //
    // Standalone flow (main.cpp creates renderer, then plugin.init calls runtimeCreate):
    //   runtimeCreate(".", cfg)  → inits physics, loads scene, loads pipeline shaders, loads skybox
    //   runtimeUpdate(rt, dt)    → physWorldStep + rendererBeginFrame (call at END of gameUpdate)
    //   runtimeBeginScenePass    → binds G-buffer, draws sceneRuntime entities
    //   runtimeEndScenePass      → lighting pass + skybox
    //   runtimeDestroy(rt)       → physShutdown + scene cleanup + shader/mesh frees
    //
    // Editor-play flow (editor owns renderer/physics/scene):
    //   runtimeCreate(projectDir, cfg)  → no-op for physics/scene/renderer (editor owns them)
    //   runtimeBeginScenePass / EndScenePass → no-ops (editor handles scene render)
    //
    // Archetype systems (standalone only):
    //   druidRegisterArchetypes(rt) in the generated src/archetypes.gen.c calls runtimeAddSystem
    //   once per archetype. The runtime then owns each archetype: fills it from scene entities
    //   (transform, renderable and body ids), calls the system's update in runtimeUpdate and its
    //   render, if it has one, in the scene pass. Renderables draw in one pass after that.
    //
    // Scene colliders (standalone): every scene entity with a collider that no running archetype
    // claims becomes a static body owned by the runtime (sceneBodiesCreate). They are made just
    // before the first physics step after a scene load (so every runtimeAddSystem has claimed its
    // entities by then), remade when the claims change, and freed in runtimeDestroy.

#define RUNTIME_MAX_SYSTEMS MAX_ARCHETYPE_SYSTEMS

    // One archetype system owned by the runtime in standalone mode.
    typedef struct
    {
        Archetype       arch;      // created and filled by runtimeAddSystem
        ECSSystemPlugin plugin;    // init/update/render/destroy from the game code
        u64             nameHash;  // archetypeHashFromName(layout->name), matches scene "archetypeHash"
        b8              readyCalled; // plugin.ready has run (runtimeUpdate calls it before the first update)
    } RuntimeSystem;

    typedef struct
    {
        Vec3 gravity;
        f32  physicsTimestep;
        f32  camFov;
        f32  camNear;
        f32  camFar;
        Vec3 camStartPos;
        f32  camAspect;
    } RuntimeConfig;

    typedef struct
    {
        c8    projectDir[MAX_PATH_LENGTH];
        RuntimeConfig config;
        b8    standaloneMode;

        // Core engine system references (all read-only for game code)
        Renderer     *renderer;    // global renderer (owned in standalone, borrowed in editor)
        PhysicsWorld *world;       // global physicsWorld (owned in standalone)
        SceneRuntime *scene;       // active scene — positions, rotations, modelIDs, etc.
        Camera       *camera;      // active camera — move this to control the view

        // Skybox (auto-loaded from res/Textures/Skybox/ in standalone)
        Mesh *skyboxMesh;
        u32   skyboxTex;
        u32   skyboxShader;

        // Deferred pipeline shaders (standalone)
        u32   gbufferShader;
        u32   lightingShader;
        u32   forwardShader;       // the "default" shader (res/shader.*), used when deferred is off

        // Archetype systems added with runtimeAddSystem (standalone only)
        RuntimeSystem systems[RUNTIME_MAX_SYSTEMS];
        u32           systemCount;

        // The scene's static collider bodies need rebuilding: the scene or the set of
        // archetypes claiming its entities changed since they were made.
        b8            sceneBodiesDirty;
    } GameRuntime;

    DAPI extern GameRuntime *runtime;

    // <project>/project.settings: what the built game must agree with the editor on.
    // The editor's Settings menu writes it. A built game reads it twice at start:
    // initSystems makes the window from it, runtimeCreate picks the pipeline.
    typedef struct
    {
        i32 windowWidth;     // pixels; 0 = keep the size main.cpp asked for
        i32 windowHeight;
        b8  fullscreen;
        b8  vsync;
        b8  forwardPipeline; // false = deferred (the default)
        b8  found;           // the file exists; without it nothing is changed
        c8  windowTitle[128];// empty = keep the title main.cpp gave
    } ProjectSettings;

    // Reads projectDir/project.settings. A missing file gives found = false. A bad value
    // is a WARN and keeps the default for that key.
    DAPI ProjectSettings projectSettingsRead(const c8 *projectDir);

    DAPI RuntimeConfig  runtimeDefaultConfig(void);
    // Create the runtime. In standalone mode ("." projectDir): inits physics, loads scene
    // (its colliders become static bodies before the first physics step), loads deferred
    // shaders, auto-loads skybox.
    // In editor mode: tracks the editor's renderer and scene only.
    DAPI GameRuntime   *runtimeCreate(const c8 *projectDir, RuntimeConfig cfg);
    // Standalone: create an archetype from layout with these flags (ARCH_* bits, e.g. ENEMY_FLAGS),
    // fill it with the scene entities assigned to an archetype of the same name (a Transform,
    // Render and Body field each get their id from the scene entity), and run its system
    // (getSystem) every frame.
    // capacity is the pool size for buffered archetypes, else a minimum (scene count wins if larger).
    // Editor play mode: does nothing and returns NULL — the editor drives archetypes itself.
    // Returns the runtime-owned archetype, or NULL on failure (logged).
    DAPI Archetype     *runtimeAddSystem(GameRuntime *rt, StructLayout *layout, u32 capacity,
                                         u8 flags, GetECSSystemFn getSystem);
    // Per-frame: archetype system updates + physWorldStep + rendererBeginFrame (standalone only).
    // Call at the END of your gameUpdate so the camera is already moved before the UBO upload.
    DAPI void           runtimeUpdate(GameRuntime *rt, f32 dt);
    // Begin the scene geometry pass: standalone binds G-buffer and draws sceneRuntime entities.
    // Call your archetype renders between BeginScenePass and EndScenePass.
    DAPI void           runtimeBeginScenePass(GameRuntime *rt, f32 dt);
    // End the scene geometry pass: standalone runs lighting pass + skybox.
    DAPI void           runtimeEndScenePass(GameRuntime *rt);
    // Free all owned resources (physics, scene data, shaders, skybox mesh/tex).
    DAPI void           runtimeDestroy(GameRuntime *rt);
    // Load a scene by name (e.g. "level2.drsc") — resolves to projectDir/scenes/<name>.
    // Replaces the scene's static collider bodies with the new scene's. Safe to call mid-game.
    DAPI b8             changeScene(GameRuntime *rt, const c8 *sceneName);
    // Refresh rt->camera after the renderer's active camera slot changes.
    DAPI Camera        *getActiveCamera(GameRuntime *rt);

    // Input

    void initInput();
    void destroyInput();

    DAPI void processInput(Application *app);

    DAPI b8 isKeyDown(KeyCode key);
    DAPI b8 isKeyUp(KeyCode key);

    DAPI b8 isButtonDown(u32 controllerID, ControllerCode button);
    DAPI b8 isButtonUp(u32 controllerID, ControllerCode button);

    DAPI b8 isMouseDown(u32 button);

    DAPI void getMouseDelta(f32 *x, f32 *y);

    // Absolute mouse position in window pixel coordinates (top-left origin, Y-down).
    DAPI Vec2 getMousePosition(void);

#define GAMEPAD_MAX 4
    DAPI extern SDL_Gamepad *gamepads[GAMEPAD_MAX];

    DAPI void checkForGamepadConnection(SDL_Event *event);
    DAPI void checkForGamepadRemoved(SDL_Event *event);

    DAPI Vec2 getKeyboardAxis();
    DAPI Vec2 getJoystickAxis(u32 controllerID, JoystickCode axis1,
                              JoystickCode axis2);
        DAPI void updateInputAxes(void);
        DAPI Vec2 getInputAxis(void);
        DAPI Vec2 getLookAxis(void);
        DAPI f32  getInputAxisX(void);
        DAPI f32  getInputAxisY(void);
        DAPI f32  getLookAxisX(void);
        DAPI f32  getLookAxisY(void);
        DAPI void setInputCaptureState(b8 captured);
        // Editor play mode: while true, the game-facing reads (isKeyDown, isKeyUp,
        // isMouseDown, getMouseDelta, gamepad buttons and the axis getters) report
        // nothing. The editor sets it around game code when its Game panel lacks input.
        DAPI void setGameInputBlocked(b8 blocked);
        DAPI void setMouseCaptured(b8 captured);
        DAPI b8   isMouseCaptured(void);

    DAPI extern f32 xInputAxis;
    DAPI extern f32 yInputAxis;
        DAPI extern f32 xLookAxis;
        DAPI extern f32 yLookAxis;

    //=====================================================================================================================
    // Colliders

    typedef enum
    {
        COLLIDER_CIRCLE   = 0,
        COLLIDER_BOX_2D   = 1,
        COLLIDER_SPHERE   = 2,
        COLLIDER_BOX      = 3,
        COLLIDER_CYLINDER = 4,
        COLLIDER_MESH     = 5
    } ColliderType;

    typedef struct { Vec3 min; Vec3 max; } AABB;

    typedef struct
    {
        void *state;
        void (*response)(u32 self, u32 other);
        void (*onTrigger)(u32 self, u32 other);
        ColliderType type;
        i32 layer;
        b8 isColliding;
        b8 isTrigger;
    } Collider;

    // Legacy 2D
    DAPI Collider *createCircleCollider(f32 radius);
    DAPI Collider *createBoxCollider(Vec2 scale);
    DAPI b8 isCircleColliding(Vec2 posA, f32 radA, Vec2 posB, f32 radB);
    DAPI b8 isBoxColliding(Vec2 posA, Vec2 scaleA, Vec2 posB, Vec2 scaleB);

    // 3D creation
    DAPI Collider *createSphereCollider(f32 radius);
    DAPI Collider *createCubeCollider(Vec3 halfExtents);
    DAPI Collider *createCylinderCollider(f32 radius, f32 halfHeight);
    DAPI Collider *createMeshCollider3D(const Vec3 *vertices, const u32 *indices,
                                        u32 vertexCount, u32 indexCount);
    DAPI Collider *createMeshCollider(Mesh *mesh, Transform *transform);

    // Utilities
    DAPI b8   cleanCollider(Collider *col);
    DAPI f32  getRadius(Collider *col);
    DAPI Vec2 getScale(Collider *col);
    DAPI Vec3 getHalfExtents(Collider *col);
    DAPI b8   setBoxScale(Collider *col, Vec2 scale);
    DAPI AABB colliderComputeAABB(Collider *col, Vec3 pos);
    DAPI b8   isAABBOverlapping(AABB a, AABB b);

    // 3D collision detection
    DAPI b8 isSphereVsSphere(Vec3 posA, f32 radA, Vec3 posB, f32 radB);
    DAPI b8 isBoxVsBox(Vec3 posA, Vec3 halfA, Vec3 posB, Vec3 halfB);
    DAPI b8 isSphereVsBox(Vec3 spherePos, f32 radius, Vec3 boxPos, Vec3 boxHalf);
    DAPI b8 isSphereVsCylinder(Vec3 spherePos, f32 sphereRad,
                                Vec3 cylPos, f32 cylRad, f32 cylHalfH);
    DAPI b8 isCylinderVsCylinder(Vec3 posA, f32 radA, f32 halfHA,
                                  Vec3 posB, f32 radB, f32 halfHB);
    DAPI b8 isBoxVsCylinder(Vec3 boxPos, Vec3 boxHalf,
                             Vec3 cylPos, f32 cylRad, f32 cylHalfH);
    DAPI b8 isMeshVsSphere(Collider *meshCol, Vec3 meshPos,
                            Vec3 spherePos, f32 sphereRad);
    DAPI b8 isMeshVsBox(Collider *meshCol, Vec3 meshPos,
                         Vec3 boxPos, Vec3 boxHalf);

    // Generic dispatch
    DAPI b8 collidersOverlap(Collider *a, Vec3 posA, Collider *b, Vec3 posB);

    //=====================================================================================================================
    // Physics Engine

    typedef enum { PHYS_BODY_STATIC = 0, PHYS_BODY_DYNAMIC = 1, PHYS_BODY_KINEMATIC = 2 } PhysBodyType;

    // Collider shapes (same numbers as the scene entity "colliderShape" field: 0 = none)
    #define PSHAPE_SPHERE 1u
    #define PSHAPE_BOX    2u

    // normalImpulse/tangentImpulse are solver scratch: the running accumulated
    // impulse across solver iterations, clamped so a contact can only ever push
    // (never pull). Without accumulation the solver re-derives the impulse from
    // scratch each iteration and never converges for stacks/racks.
    typedef struct { Vec3 point; Vec3 normal; f32 depth; f32 normalImpulse; f32 tangentImpulse; } ContactPoint;

#define MAX_CONTACT_POINTS 4

    typedef struct
    {
        u32          bodyA;     // index of the collision pair this manifold came from
        u32          bodyB;
        ContactPoint points[MAX_CONTACT_POINTS];
        u32          pointCount;
    } ContactManifold;

    //=====================================================================================================================
    // Body store
    // One engine-owned SoA of physics bodies (src/systems/Physics/bodies.c). An entity
    // stores a BodyID; the body points at the entity's TransformID, and physics writes
    // the position straight into that transform slot. The renderer reads the same slot.
    // Same id scheme as TransformID: low 24 bits slot, high 8 bits generation.
    //
    //   BodyDesc desc = bodyDescDefault();       // dynamic, 1 kg, box sized from the scale
    //   desc.shape = PSHAPE_SPHERE;
    //   BodyID b = bodyCreate(transformID, &desc);
    //   bodyApplyImpulse(b, (Vec3){0.0f, 5.0f, 0.0f});

    #define BODY_INDEX_MASK       TRANSFORM_INDEX_MASK
    #define BODY_INVALID          STORE_ID_LITERAL(BodyID, STORE_ID_INVALID_VALUE)
    #define BODY_DEFAULT_CAPACITY 65536u     // about 6 MB
    // The step keeps per-body scratch arrays of this size, so it is a compile-time limit.
    #define BODY_MAX_CAPACITY     1048576u

    typedef struct
    {
        TransformID *transform;   // where the body is; physics moves it
        Vec3 *velocity;           // linear velocity, m/s
        Vec3 *force;              // summed this step, cleared after integration
        u8   *type;               // PhysBodyType
        f32  *mass;
        f32  *invMass;            // 1 / mass for dynamic bodies with mass > 0, else 0
        f32  *restitution;        // bounciness 0..1; a contact uses the lower of the two
        f32  *damping;            // linear damping per second
        u8   *shape;              // PSHAPE_SPHERE or PSHAPE_BOX
        f32  *radius;             // sphere radius
        Vec3 *halfExtents;        // box half extents (axis aligned, rotation is ignored)
        Vec3 *offset;             // collider centre minus transform position
        b8   *ccd;                // swept test so a fast body cannot pass through a thin one
        EntityRef *owner;         // archetype row that owns it; arch == NULL for none
        u8   *generation;         // bumped when a slot is freed; an id with an old value is stale
        b8   *alive;
        u32  *freeSlots;          // stack of freed slot indices
        u32   freeCount;
        u32   highWater;          // slots [0, highWater) have been handed out at least once
        u32   liveCount;
        u32   capacity;           // fixed, so the pointers above never move
    } BodyStore;

    // What a new body looks like. Start from bodyDescDefault() and change what you need.
    typedef struct
    {
        PhysBodyType type;        // dynamic falls and is pushed; static and kinematic never move by physics
        f32  mass;                // kg, dynamic only; 0 means it never moves (logged)
        u32  shape;               // PSHAPE_SPHERE or PSHAPE_BOX
        // A size of 0 is taken from the transform's scale, matching the built-in Box /
        // Sphere / Plane meshes, which span -1..1.
        f32  radius;              // sphere; 0 = the largest axis of the transform's scale
        Vec3 halfExtents;         // box; all 0 = the transform's scale
        Vec3 offset;              // collider centre relative to the transform position
        f32  restitution;
        f32  linearDamping;
        b8   ccd;
    } BodyDesc;

    DAPI extern BodyStore *bodies;          // NULL until bodyStoreCreate

    DAPI b8   bodyStoreCreate(u32 capacity);
    DAPI void bodyStoreDestroy(void);

    // Dynamic, 1 kg, box sized from the transform's scale, restitution 0.3, damping 0.01.
    DAPI BodyDesc bodyDescDefault(void);
    // ERROR and BODY_INVALID if the transform is not valid, the description is bad or
    // the store is full. The body does not own the transform: free the body first.
    DAPI BodyID bodyCreate(TransformID transform, const BodyDesc *desc);
    DAPI void   bodyDestroy(BodyID id);
    DAPI b8     bodyIsValid(BodyID id);

    static inline u32 bodyIndex(BodyID id) { return id.value & BODY_INDEX_MASK; }
    // Plain comparisons, like transformIDEqual / transformIDIsInvalid.
    static inline b8 bodyIDEqual(BodyID a, BodyID b) { return a.value == b.value; }
    static inline b8 bodyIDIsInvalid(BodyID id)      { return id.value == STORE_ID_INVALID_VALUE; }
    // The current id of a live slot, for loops over the store's arrays.
    static inline BodyID bodyIDFromSlot(u32 slot)
    {
        BodyID id;
        id.value = ((u32)bodies->generation[slot] << TRANSFORM_INDEX_BITS) | slot;
        return id;
    }

    // Checked access. A stale id logs an ERROR and does nothing (or reads as zero).
    DAPI void bodySetVelocity(BodyID id, Vec3 velocity);
    DAPI Vec3 bodyGetVelocity(BodyID id);
    DAPI void bodyApplyImpulse(BodyID id, Vec3 impulse);   // velocity += impulse / mass, now
    DAPI void bodyApplyForce(BodyID id, Vec3 force);       // added up and applied in the next step

    // bodySetMass keeps invMass in step, by the rule bodyCreate uses: a dynamic body with
    // mass <= 0 gets 1 kg (and a warning); other body types keep the mass and invMass 0.
    // On a stale id every function logs an ERROR; getters read 0 (TRANSFORM_INVALID for
    // bodyGetTransform). Set functions given a negative or NaN size also log an ERROR
    // and change nothing.
    DAPI f32         bodyGetMass(BodyID id);
    DAPI void        bodySetMass(BodyID id, f32 mass);
    DAPI TransformID bodyGetTransform(BodyID id);
    DAPI Vec3        bodyGetHalfExtents(BodyID id);
    DAPI void        bodySetHalfExtents(BodyID id, Vec3 halfExtents);
    DAPI f32         bodyGetRadius(BodyID id);
    DAPI void        bodySetRadius(BodyID id, f32 radius);

    // Bulk loops, same rules as transformsGatherPositions: the array comes from frameAlloc
    // (valid until the end of the frame, never freed), invalid ids give v3Zero, scatter
    // skips invalid ids.
    DAPI Vec3 *bodiesGatherVelocities(const BodyID *ids, u32 count);
    DAPI void  bodiesScatterVelocities(const BodyID *ids, const Vec3 *velocities, u32 count);

    // Give archetype row `row` a body on the row's transform, stored in the row's Body
    // field, with the row as the body's owner (so collision callbacks report it). ERROR
    // and BODY_INVALID if the archetype has no Body field, the row has no valid
    // transform, or the row already has a body.
    DAPI BodyID archetypeAttachBody(Archetype *arch, u32 row, const BodyDesc *desc);

    #define ARCHETYPE_NO_ROW ((u32)-1)
    // Creates one entity and attaches a transform, then a renderable if the archetype has a
    // Render field, then a body if it has a Body field and bodyDesc is not NULL.
    // Returns the entity's row, or ARCHETYPE_NO_ROW (after logging an ERROR) on failure.
    // On a failure part way through, the row is removed again: nothing half-made is left.
    DAPI u32 archetypeSpawn(Archetype *arch, Vec3 position, u32 modelID, const BodyDesc *bodyDesc);

    // The body a scene entity describes: physicsBodyType, mass, colliderShape, sphereRadius,
    // colliderHalfX/Y/Z and ColliderOffsetX/Y/Z, with bodyDescDefault() for what the scene
    // does not set. *outHasCollider says whether the entity has a collider (a shape, a
    // radius or half extents). sceneEntities is the scene's entity archetype.
    DAPI BodyDesc sceneEntityBodyDesc(Archetype *sceneEntities, u32 entity, b8 *outHasCollider);

    // Make a static body (and its transform) for every active scene entity with a collider
    // that is not claimed[entity] by a running archetype (claimed may be NULL: none are).
    // Replaces the bodies of the previous call. Returns how many were made.
    DAPI u32  sceneBodiesCreate(Archetype *sceneEntities, const b8 *claimed);
    // Free the bodies and transforms sceneBodiesCreate made.
    DAPI void sceneBodiesDestroy(void);

    typedef struct { Vec3 origin; Vec3 direction; f32 maxDistance; } PhysRay;
    // body is the hit body and owner the archetype row it belongs to (owner.arch is
    // NULL for a static scene collider), ready for bodyApplyImpulse or a lookup.
    typedef struct { Vec3 point; Vec3 normal; f32 distance; BodyID body; EntityRef owner; b8 hit; } PhysRayHit;

    // Build a world-space ray from a camera through a screen-space point
    // (pixels, origin top-left, Y-down — e.g. straight from an SDL mouse
    // event) for mouse picking / raycasting against the scene. Ray origin
    // sits on the camera's near plane; maxDistance covers the camera's full
    // near..far range.
    DAPI PhysRay cameraScreenPointToRay(const Camera *camera, Vec2 screenPos,
                                        f32 screenWidth, f32 screenHeight);

    // Physics DLL plugin
    typedef void (*PhysicsInitFn)(PhysicsWorld *world);
    typedef void (*PhysicsStepFn)(PhysicsWorld *world, f32 dt);
    typedef void (*PhysicsShutdownFn)(PhysicsWorld *world);

    typedef struct
    {
        PhysicsInitFn     init;
        PhysicsStepFn     step;
        PhysicsShutdownFn shutdown;
    } PhysicsPlugin;

    typedef void (*GetPhysicsPluginFn)(PhysicsPlugin *out);

    typedef struct
    {
        DLLHandle     dll;
        PhysicsPlugin plugin;
        b8            loaded;
    } PhysicsDLL;

    // World: gravity, fixed timestep and the solver. It simulates every live body in
    // the body store; there is nothing to register.

    // Calls fn once per live body with its world-space collider centre, half extents
    // (box), bounding radius and shape (PSHAPE_SPHERE or PSHAPE_BOX).
    typedef void (*PhysDebugBodyFn)(Vec3 center, Vec3 half, f32 radius, u32 shape, void *userdata);
    DAPI void          bodyDebugDraw(PhysDebugBodyFn fn, void *userdata);

    DAPI PhysicsWorld *physWorldCreate(Vec3 gravity, f32 timestep);
    DAPI void          physWorldDestroy(PhysicsWorld *world);
    DAPI void          physWorldStep(PhysicsWorld *world, f32 dt);
    DAPI void          physWorldSetGravity(PhysicsWorld *world, Vec3 gravity);
    DAPI void          physWorldSetIterations(PhysicsWorld *world, u32 iterations);
    DAPI void          physWorldSetSubsteps(PhysicsWorld *world, u32 substeps);

    // Raycasting against every live body. physRaycast returns the nearest hit in front of
    // the origin; physRaycastAll returns up to maxHits hits in no particular order.
    DAPI PhysRayHit physRaycast(PhysRay ray);
    DAPI u32        physRaycastAll(PhysRay ray, PhysRayHit *hits, u32 maxHits);

    // Physics DLL
    DAPI b8   loadPhysicsDLL(const c8 *dllPath, PhysicsDLL *out);
    DAPI void unloadPhysicsDLL(PhysicsDLL *dll);

    // Global physics world (like renderer — created once, accessible everywhere)
    DAPI extern PhysicsWorld *physicsWorld;

    // Engine-side physics lifecycle — call from your app/editor loop
    DAPI PhysicsWorld *physInit(Vec3 gravity, f32 timestep);
    DAPI void          physShutdown(void);
    DAPI void          physTick(f32 dt);

    //=====================================================================================================================
    // Debug Gizmos — immediate-mode debug drawing

    typedef struct { f32 r, g, b, a; } GizmoColor;

    #define GIZMO_RED    (GizmoColor){1, 0, 0, 1}
    #define GIZMO_GREEN  (GizmoColor){0, 1, 0, 1}
    #define GIZMO_BLUE   (GizmoColor){0, 0, 1, 1}
    #define GIZMO_YELLOW (GizmoColor){1, 1, 0, 1}
    #define GIZMO_CYAN   (GizmoColor){0, 1, 1, 1}
    #define GIZMO_WHITE  (GizmoColor){1, 1, 1, 1}

    DAPI void gizmoInit(void);
    DAPI void gizmoShutdown(void);
    DAPI void gizmoBeginFrame(void);
    DAPI void gizmoEndFrame(Mat4 viewProj);

    // Primitives
    DAPI void gizmoDrawLine(Vec3 from, Vec3 to, GizmoColor color);
    DAPI void gizmoDrawRay(Vec3 origin, Vec3 direction, f32 length, GizmoColor color);
    DAPI void gizmoDrawArrow(Vec3 from, Vec3 to, f32 headSize, GizmoColor color);

    // Shapes
    DAPI void gizmoDrawSphere(Vec3 center, f32 radius, GizmoColor color);
    DAPI void gizmoDrawBox(Vec3 center, Vec3 halfExtents, GizmoColor color);
    DAPI void gizmoDrawCylinder(Vec3 center, f32 radius, f32 halfHeight, GizmoColor color);
    DAPI void gizmoDrawAABB(AABB box, GizmoColor color);
    DAPI void gizmoDrawCircle(Vec3 center, Vec3 normal, f32 radius, GizmoColor color);

    // Grids & axes
    DAPI void gizmoDrawGrid(Vec3 center, f32 size, u32 divisions, GizmoColor color);
    DAPI void gizmoDrawAxes(Vec3 origin, f32 length);
    DAPI void gizmoDrawTransform(Transform *t, f32 length);

    // Physics debug
    DAPI void gizmoDrawCollider(Collider *col, Vec3 pos, GizmoColor color);
    DAPI void gizmoDrawContactManifold(const ContactManifold *manifold, GizmoColor color);

#ifdef __cplusplus
}
#endif
