#pragma once
#include <druid.h>

// Reads the field list back out of a generated archetype header.
//
// A C++ archetype has no FIELDS macro: its <Name>Chunk struct is the field list, written
// by the generator (src/systems/ecs/ecssystem.c, buildGenBlock) in one fixed shape:
//
//   typedef struct PlayerChunk
//   {
//       DRUID_HOT  TransformID *Transform;
//       DRUID_COLD c8          (*Title)[256];
//       u32 count;      // entities in this chunk (not a field)
//   } PlayerChunk;
//
// This is a line parser for exactly that shape, not a C++ parser. The C form and older
// headers still use the <NAME>_FIELDS X-macro, which editor.cpp reads itself.

#define ARCH_HEADER_MAX_FIELDS 64
#define ARCH_HEADER_NAME_MAX   128
#define ARCH_HEADER_TYPE_MAX   64

typedef struct
{
    c8               name[ARCH_HEADER_NAME_MAX];
    c8               typeName[ARCH_HEADER_TYPE_MAX];   // "f32", or "c8[256]" for a text column
    u32              size;                             // bytes per entity, as the layout stores it
    FieldTemperature temperature;                      // DRUID_HOT -> hot, anything else -> cold
} HeaderField;

typedef enum
{
    CHUNK_STRUCT_NOT_FOUND,   // the header has no <Name>Chunk struct (nothing logged)
    CHUNK_STRUCT_OK,          // outFields[0 .. outCount) are filled
    CHUNK_STRUCT_BAD          // a member line did not fit; an ERROR named the file and line
} ChunkStructResult;

// Size in bytes of one element of a field type the Archetype Designer offers ("f32",
// "Vec3", "BodyID", ...). 0 for a name it does not know.
u32 headerTypeSize(const c8 *typeName);

// Fills outFields from archName's chunk struct in text. fileName is only for messages.
// Members come back in struct order, `u32 count` is not one of them. outCount is 0 unless OK.
ChunkStructResult parseChunkStruct(const c8 *text, const c8 *fileName, const c8 *archName,
                                   HeaderField *outFields, u32 maxFields, u32 *outCount);
