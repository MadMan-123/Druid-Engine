#pragma once
// druid.hpp — optional C++ sugar over druid.h.
//
// The engine stays C. Nothing in here owns data or adds a new way to store it.
// It gives you four things:
//
//   1. Operators on the maths types (any C++ standard).
//        Vec3 p = a + b * 2.0f;      Mat4 mvp = proj * view * model;
//
//   2. Archetype layouts from a plain struct (needs -std=c++26 -freflection).
//        struct Enemy { b8 Alive; f32 PositionX, PositionY, PositionZ; f32 Health; };
//        DRUID_ARCHETYPE(Enemy)
//
//      One struct member = one SoA column, same name, same order. That is the
//      whole mapping. The struct is never stored as a struct: reflection turns
//      it into the same StructLayout table a C game writes by hand, and into
//      druid::Columns<Enemy>, a struct holding one typed pointer per column:
//
//        druid::Columns<Enemy> e = druid::columns<Enemy>(arch, chunk);
//        e.Health[i] -= 1.0f;        // (f32 *)fields[ENEMY_HEALTH] in C
//
//   3. A generated C++ archetype's chunk struct IS its field list (needs -freflection):
//        typedef struct PlayerChunk { DRUID_HOT TransformID *Transform; f32 *Health; u32 count; } PlayerChunk;
//        DRUID_ARCHETYPE_DEFINE(Player)      // in Player.cpp: builds Player_layout from the struct
//      ChunkRange (the range-for over a generated archetype's chunks) and DRUID_HOT /
//      DRUID_COLD live in druid.h, so a generated header needs no include but druid.h.
//
//   4. Store ids: == and != on TransformID / RenderID / BodyID, and short overloads
//      (druid::position(id), druid::velocity(id), druid::valid(id)...).

#include "druid.h"

//=====================================================================================================================
// Maths operators. Written out inline so they cost nothing and read like the C.

// ---- Vec2 ----
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator-(Vec2 a)         { return {-a.x, -a.y}; }
inline Vec2 operator*(Vec2 a, f32 s)  { return {a.x * s, a.y * s}; }
inline Vec2 operator*(f32 s, Vec2 a)  { return {a.x * s, a.y * s}; }
inline Vec2 operator/(Vec2 a, f32 s)  { return {a.x / s, a.y / s}; }
inline Vec2 &operator+=(Vec2 &a, Vec2 b) { a = a + b; return a; }
inline Vec2 &operator-=(Vec2 &a, Vec2 b) { a = a - b; return a; }
inline Vec2 &operator*=(Vec2 &a, f32 s)  { a = a * s; return a; }
inline Vec2 &operator/=(Vec2 &a, f32 s)  { a = a / s; return a; }
inline bool operator==(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(Vec2 a, Vec2 b) { return !(a == b); }
// Vec2 * Vec2 multiplies part by part, the same as v2Mul. For the dot product use v2Dot.
inline Vec2 operator*(Vec2 a, Vec2 b)     { return {a.x * b.x, a.y * b.y}; }
inline Vec2 &operator*=(Vec2 &a, Vec2 b)  { a = a * b; return a; }

// ---- Vec3 ----
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a)         { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, f32 s)  { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(f32 s, Vec3 a)  { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator/(Vec3 a, f32 s)  { return {a.x / s, a.y / s, a.z / s}; }
inline Vec3 &operator+=(Vec3 &a, Vec3 b) { a = a + b; return a; }
inline Vec3 &operator-=(Vec3 &a, Vec3 b) { a = a - b; return a; }
inline Vec3 &operator*=(Vec3 &a, f32 s)  { a = a * s; return a; }
inline Vec3 &operator/=(Vec3 &a, f32 s)  { a = a / s; return a; }
inline bool operator==(Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
inline bool operator!=(Vec3 a, Vec3 b) { return !(a == b); }
// Vec3 * Vec3 multiplies part by part, the same as v3Mul: (2,1,2) * scale stretches x and z.
// It is NOT the dot or cross product: use v3Dot and v3Cross for those.
inline Vec3 operator*(Vec3 a, Vec3 b)     { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 &operator*=(Vec3 &a, Vec3 b)  { a = a * b; return a; }

// ---- Vec4 ----
// No Vec4 * Vec4: a Vec4 is also a quaternion here, and component-wise multiply
// is the wrong answer for those. Use quatMul() and say what you mean.
inline Vec4 operator+(Vec4 a, Vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline Vec4 operator-(Vec4 a, Vec4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline Vec4 operator-(Vec4 a)         { return {-a.x, -a.y, -a.z, -a.w}; }
inline Vec4 operator*(Vec4 a, f32 s)  { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline Vec4 operator*(f32 s, Vec4 a)  { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline Vec4 operator/(Vec4 a, f32 s)  { return {a.x / s, a.y / s, a.z / s, a.w / s}; }
inline Vec4 &operator+=(Vec4 &a, Vec4 b) { a = a + b; return a; }
inline Vec4 &operator-=(Vec4 &a, Vec4 b) { a = a - b; return a; }
inline Vec4 &operator*=(Vec4 &a, f32 s)  { a = a * s; return a; }
inline bool operator==(Vec4 a, Vec4 b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
inline bool operator!=(Vec4 a, Vec4 b) { return !(a == b); }
inline Vec4 &operator/=(Vec4 &a, f32 s)  { a = a / s; return a; }

// ---- Mat4 ----
inline Mat4 operator*(Mat4 a, Mat4 b)  { return mat4Mul(a, b); }
inline Vec4 operator*(Mat4 m, Vec4 v)  { return mat4TransformVec4(m, v); }
inline Mat4 &operator*=(Mat4 &a, Mat4 b) { a = mat4Mul(a, b); return a; }
// Element by element, the same as mat4Add, mat4Sub and mat4ScaleVal.
inline Mat4 operator+(Mat4 a, Mat4 b)  { return mat4Add(a, b); }
inline Mat4 operator-(Mat4 a, Mat4 b)  { return mat4Sub(a, b); }
inline Mat4 operator*(Mat4 a, f32 s)   { return mat4ScaleVal(a, s); }
inline Mat4 operator*(f32 s, Mat4 a)   { return mat4ScaleVal(a, s); }
inline Mat4 &operator+=(Mat4 &a, Mat4 b) { a = mat4Add(a, b); return a; }
inline Mat4 &operator-=(Mat4 &a, Mat4 b) { a = mat4Sub(a, b); return a; }
inline Mat4 &operator*=(Mat4 &a, f32 s)  { a = mat4ScaleVal(a, s); return a; }

//=====================================================================================================================
// Store ids (TransformID, RenderID, BodyID are one-member structs in druid.h).
//
// Comparison, so `if (hits[i].body != self)` reads like it did when ids were plain numbers.
// These are global, not in namespace druid: the id types are global, and the compiler only
// finds an operator in the namespace of its operands.
inline bool operator==(TransformID a, TransformID b) { return transformIDEqual(a, b); }
inline bool operator!=(TransformID a, TransformID b) { return !transformIDEqual(a, b); }
inline bool operator==(RenderID a, RenderID b)       { return renderableIDEqual(a, b); }
inline bool operator!=(RenderID a, RenderID b)       { return !renderableIDEqual(a, b); }
inline bool operator==(BodyID a, BodyID b)           { return bodyIDEqual(a, b); }
inline bool operator!=(BodyID a, BodyID b)           { return !bodyIDEqual(a, b); }

// Short names, picked by the id's type: druid::position(transformId), druid::velocity(bodyId).
// Each is one forward to the checked C function (a stale id logs an ERROR there). They live
// in namespace druid because game code often has locals called position, scale, velocity...
namespace druid
{
    inline Vec3 position(TransformID id)                 { return transformGetPosition(id); }
    inline void setPosition(TransformID id, Vec3 value)  { transformSetPosition(id, value); }
    inline Vec4 rotation(TransformID id)                 { return transformGetRotation(id); }
    inline void setRotation(TransformID id, Vec4 value)  { transformSetRotation(id, value); }
    inline Vec3 scale(TransformID id)                    { return transformGetScale(id); }
    inline void setScale(TransformID id, Vec3 value)     { transformSetScale(id, value); }

    inline Vec3 velocity(BodyID id)                      { return bodyGetVelocity(id); }
    inline void setVelocity(BodyID id, Vec3 value)       { bodySetVelocity(id, value); }
    inline f32  mass(BodyID id)                          { return bodyGetMass(id); }

    // True if the id is live in its store (not just "not INVALID").
    inline bool valid(TransformID id)                    { return transformIsValid(id); }
    inline bool valid(RenderID id)                       { return renderableIsValid(id); }
    inline bool valid(BodyID id)                         { return bodyIsValid(id); }
}

//=====================================================================================================================
// Reflection: struct -> StructLayout and struct -> Columns.
// Needs -std=c++26 -freflection. A generated C++ archetype's .cpp uses it through
// DRUID_ARCHETYPE_DEFINE; druid::Columns<T> stays for archetypes written by hand.

#if defined(__cpp_impl_reflection)

#include <array>
#include <meta>
#include <vector>

namespace druid
{
    // Put [[=druid::hot]] (DRUID_HOT) on a member the engine should keep in the hot block
    // (touched every frame in inner loops). Unmarked members are cold, so
    // [[=druid::cold]] (DRUID_COLD) only says so out loud. HotTag and ColdTag are in druid.h.

    // Every data member of T, in declaration order. Each one becomes a column.
    consteval std::vector<std::meta::info> membersOf(std::meta::info type)
    {
        return std::meta::nonstatic_data_members_of(type, std::meta::access_context::unchecked());
    }

    template <typename T>
    consteval u32 fieldCount()
    {
        return (u32)membersOf(^^T).size();
    }

    consteval bool isMarkedHot(std::meta::info member)
    {
        return !std::meta::annotations_of_with_type(member, ^^HotTag).empty();
    }

    // The same FieldInfo table the C macros (FIELD / DEFINE_ARCHETYPE) build.
    template <typename T>
    consteval std::array<FieldInfo, fieldCount<T>()> buildFields()
    {
        std::array<FieldInfo, fieldCount<T>()> out{};
        u32 i = 0;
        for (std::meta::info member : membersOf(^^T))
        {
            out[i].name        = std::define_static_string(std::meta::identifier_of(member));
            out[i].size        = (u32)std::meta::size_of(member);
            out[i].temperature = isMarkedHot(member) ? FIELD_TEMP_HOT : FIELD_TEMP_COLD;
            i++;
        }
        return out;
    }

    // Not const: StructLayout.fields is a plain FieldInfo* on the C side.
    template <typename T>
    inline constinit std::array<FieldInfo, fieldCount<T>()> fieldsOf = buildFields<T>();

    // True when the first member is `b8 Alive`, which ARCH_BUFFERED pools require.
    template <typename T>
    consteval bool hasAliveFirst()
    {
        std::vector<std::meta::info> members = membersOf(^^T);
        if (members.empty()) return false;
        return std::meta::identifier_of(members[0]) == "Alive" &&
               std::meta::dealias(std::meta::type_of(members[0])) == ^^bool;   // b8 is a typedef of bool
    }

    // Columns<T>: one pointer per member of T, same names. Completed per type by
    // DRUID_ARCHETYPE (declarations can only be generated from a consteval block).
    template <typename T>
    struct Columns;

    consteval void defineColumns(std::meta::info rowType, std::meta::info columnsType)
    {
        std::vector<std::meta::info> specs;
        for (std::meta::info member : membersOf(rowType))
        {
            std::meta::info pointerType = std::meta::add_pointer(std::meta::type_of(member));
            specs.push_back(std::meta::data_member_spec(pointerType, {.name = std::meta::identifier_of(member)}));
        }
        std::meta::define_aggregate(columnsType, specs);
    }

    // Typed column pointers for one chunk. Every pointer is NULL if the chunk
    // index is out of range. Row count for the chunk is arch->arena[chunk].count.
    // Only valid for an archetype created from T's own layout: columns are
    // matched by position, which is what makes this free at runtime.
    template <typename T>
    inline Columns<T> columns(Archetype *arch, u32 chunk)
    {
        Columns<T> out{};
        void **fields = getArchetypeFields(arch, chunk);
        if (!fields) return out;

        u32 i = 0;
        template for (constexpr std::meta::info column : std::define_static_array(membersOf(^^Columns<T>)))
        {
            out.[:column:] = static_cast<typename [:std::meta::type_of(column):]>(fields[i]);
            i++;
        }
        return out;
    }
}

// Declares druid::Columns<Name> for a struct. Use at namespace scope, after the struct.
#define DRUID_COLUMNS(Name) \
    consteval { druid::defineColumns(^^Name, ^^druid::Columns<Name>); }

// Defines the exported `Name_layout` the engine and editor look for, built from
// the struct. This replaces DEFINE_ARCHETYPE(Name, NAME_FIELDS) in a .cpp file.
#define DRUID_DEFINE_LAYOUT(Name) \
    extern "C" { DSAPI StructLayout Name##_layout = {#Name, druid::fieldsOf<Name>.data(), druid::fieldCount<Name>()}; }

// Struct -> archetype in one line: Columns<Name> plus Name_layout.
#define DRUID_ARCHETYPE(Name) \
    DRUID_COLUMNS(Name)       \
    DRUID_DEFINE_LAYOUT(Name)

//=====================================================================================================================
// Chunk struct -> StructLayout (generated C++ archetypes)
//
// The generated header holds one struct per archetype and nothing else about its fields:
//
//   typedef struct PlayerChunk { DRUID_HOT TransformID *Transform; f32 *Health; u32 count; } PlayerChunk;
//
// Every member but the last is a pointer to a column's element type (a text column is
// `c8 (*Name)[256]`); the last is `u32 count`. Member order is field order, the size of
// the pointed-to type is the field size, DRUID_HOT / DRUID_COLD is the temperature.

namespace druid
{
    // Members of a chunk struct that are columns: all but the last.
    template <typename Chunk>
    consteval u32 chunkFieldCount()
    {
        u32 members = (u32)membersOf(^^Chunk).size();
        if (members == 0) return 0;
        return members - 1;
    }

    template <typename Chunk>
    consteval bool chunkEndsWithCount()
    {
        std::vector<std::meta::info> members = membersOf(^^Chunk);
        if (members.empty()) return false;
        std::meta::info last = members.back();
        return std::meta::identifier_of(last) == "count" &&
               std::meta::dealias(std::meta::type_of(last)) == std::meta::dealias(^^u32);
    }

    template <typename Chunk>
    consteval bool chunkColumnsArePointers()
    {
        std::vector<std::meta::info> members = membersOf(^^Chunk);
        u32 columns = chunkFieldCount<Chunk>();
        for (u32 i = 0; i < columns; i++)
        {
            if (!std::meta::is_pointer_type(std::meta::type_of(members[i]))) return false;
        }
        return true;
    }

    // A column named Alive must be the first one and a `b8 *` (the pool's alive flags).
    template <typename Chunk>
    consteval bool chunkAliveIsFirstIfPresent()
    {
        std::vector<std::meta::info> members = membersOf(^^Chunk);
        u32 columns = chunkFieldCount<Chunk>();
        for (u32 i = 0; i < columns; i++)
        {
            if (std::meta::identifier_of(members[i]) != "Alive") continue;
            if (i != 0) return false;
            std::meta::info pointee = std::meta::remove_pointer(std::meta::type_of(members[i]));
            return std::meta::dealias(pointee) == ^^bool;     // b8 is a typedef of bool
        }
        return true;
    }

    // The same FieldInfo table the C macros (FIELD / DEFINE_ARCHETYPE) build.
    template <typename Chunk>
    consteval std::array<FieldInfo, chunkFieldCount<Chunk>()> buildChunkFields()
    {
        std::array<FieldInfo, chunkFieldCount<Chunk>()> out{};
        std::vector<std::meta::info> members = membersOf(^^Chunk);
        for (u32 i = 0; i < out.size(); i++)
        {
            std::meta::info pointee = std::meta::remove_pointer(std::meta::type_of(members[i]));
            out[i].name        = std::define_static_string(std::meta::identifier_of(members[i]));
            out[i].size        = (u32)std::meta::size_of(pointee);
            out[i].temperature = isMarkedHot(members[i]) ? FIELD_TEMP_HOT : FIELD_TEMP_COLD;
        }
        return out;
    }

    // Not const: StructLayout.fields is a plain FieldInfo* on the C side.
    template <typename Chunk>
    inline constinit std::array<FieldInfo, chunkFieldCount<Chunk>()> chunkFieldsOf = buildChunkFields<Chunk>();
}

// DRUID_ARCHETYPE_DEFINE(Player), in Player.cpp: checks PlayerChunk and defines the exported
// Player_layout from it (layout name "Player": scene files match archetypes by its hash).
// Replaces DEFINE_ARCHETYPE(Player, PLAYER_FIELDS) of a C archetype.
#define DRUID_ARCHETYPE_DEFINE(Name)                                                                 \
    static_assert(druid::chunkColumnsArePointers<Name##Chunk>(),                                     \
                  #Name "Chunk: every member except the last must be a pointer (one column each)");  \
    static_assert(druid::chunkEndsWithCount<Name##Chunk>(),                                          \
                  #Name "Chunk: the last member must be `u32 count`");                               \
    static_assert(druid::chunkAliveIsFirstIfPresent<Name##Chunk>(),                                  \
                  #Name "Chunk: a column named Alive must be the first member, and a `b8 *`");       \
    extern "C" { DSAPI StructLayout Name##_layout =                                                  \
        {#Name, druid::chunkFieldsOf<Name##Chunk>.data(), druid::chunkFieldCount<Name##Chunk>()}; }

#else  // no reflection (clangd, other compilers)

// Declaration only, so the file parses cleanly. A build without reflection cannot make the
// layout and fails to link on Name_layout, which is loud.
#define DRUID_ARCHETYPE_DEFINE(Name) extern "C" DSAPI StructLayout Name##_layout;

#endif // __cpp_impl_reflection
