#include "archetype_header.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Mirrors the Archetype Designer's type list (editor.cpp, drawArchetypesWindow), by element.
struct TypeSize
{
    const c8 *name;
    u32       size;
};

static const TypeSize TYPE_TABLE[] = {
    {"f32", 4}, {"i32", 4}, {"u32", 4}, {"b8", 1}, {"c8", 1}, {"Vec2", 8}, {"Vec3", 12},
    {"Vec4", 16}, {"Mat4", 64}, {"u64", 8}, {"TransformID", 4}, {"RenderID", 4}, {"BodyID", 4},
};
static const u32 TYPE_TABLE_COUNT = (u32)(sizeof(TYPE_TABLE) / sizeof(TYPE_TABLE[0]));

static u32 elementTypeSize(const c8 *name)
{
    for (u32 i = 0; i < TYPE_TABLE_COUNT; i++)
    {
        if (strcmp(name, TYPE_TABLE[i].name) == 0) return TYPE_TABLE[i].size;
    }
    return 0;
}

u32 headerTypeSize(const c8 *typeName)
{
    if (!typeName) return 0;

    // "c8[256]" is 256 elements of c8.
    const c8 *bracket = strchr(typeName, '[');
    if (!bracket) return elementTypeSize(typeName);

    c8 base[ARCH_HEADER_TYPE_MAX];
    u32 baseLen = (u32)(bracket - typeName);
    if (baseLen == 0 || baseLen >= sizeof(base)) return 0;
    memcpy(base, typeName, baseLen);
    base[baseLen] = '\0';

    c8 *end = NULL;
    unsigned long elementCount = strtoul(bracket + 1, &end, 10);
    if (end == bracket + 1 || strcmp(end, "]") != 0 || elementCount == 0) return 0;
    return elementTypeSize(base) * (u32)elementCount;
}

//---------------------------------------------------------------------------------------------------------------------
// Line parser

static const c8 *skipSpaces(const c8 *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static b8 isIdentifierChar(c8 c)
{
    return isalnum((unsigned char)c) || c == '_';
}

// Reads an identifier at *p into out and moves *p past it. False if there is none.
static b8 readIdentifier(const c8 **p, c8 *out, u32 outSize)
{
    const c8 *start = *p;
    if (!(isalpha((unsigned char)*start) || *start == '_')) return false;
    const c8 *end = start;
    while (isIdentifierChar(*end)) end++;
    u32 len = (u32)(end - start);
    if (len >= outSize) return false;
    memcpy(out, start, len);
    out[len] = '\0';
    *p = end;
    return true;
}

// True if p starts with word and the word ends there (not inside a longer identifier).
static b8 startsWithWord(const c8 *p, const c8 *word)
{
    u32 len = (u32)strlen(word);
    if (strncmp(p, word, len) != 0) return false;
    return !isIdentifierChar(p[len]);
}

// One line of the struct body, comment and surrounding spaces removed, copied into out.
static void cleanLine(const c8 *start, const c8 *end, c8 *out, u32 outSize)
{
    u32 len = (u32)(end - start);
    if (len >= outSize) len = outSize - 1;
    memcpy(out, start, len);
    out[len] = '\0';

    c8 *comment = strstr(out, "//");
    if (comment) *comment = '\0';

    u32 n = (u32)strlen(out);
    while (n > 0 && isspace((unsigned char)out[n - 1])) out[--n] = '\0';
}

// Reads "Type *Name;" or "Type (*Name)[N];" (after the optional tag) into baseType, name and
// arrayLength (0 = not an array). False if the line has any other shape. Logs nothing.
static b8 readDeclarator(const c8 *p, c8 *baseType, u32 baseTypeSize,
                         c8 *name, u32 nameSize, u32 *arrayLength)
{
    *arrayLength = 0;
    if (!readIdentifier(&p, baseType, baseTypeSize)) return false;
    p = skipSpaces(p);

    if (*p == '*')
    {
        p = skipSpaces(p + 1);
        if (!readIdentifier(&p, name, nameSize)) return false;
        p = skipSpaces(p);
    }
    else if (*p == '(')
    {
        // c8 (*Name)[256];
        p = skipSpaces(p + 1);
        if (*p != '*') return false;
        p = skipSpaces(p + 1);
        if (!readIdentifier(&p, name, nameSize)) return false;
        p = skipSpaces(p);
        if (*p != ')') return false;
        p = skipSpaces(p + 1);
        if (*p != '[') return false;
        c8 *end = NULL;
        unsigned long length = strtoul(p + 1, &end, 10);
        if (end == p + 1 || *end != ']' || length == 0 || length > 65536) return false;
        *arrayLength = (u32)length;
        p = skipSpaces(end + 1);
    }
    else
        return false;

    if (*p != ';') return false;
    return *skipSpaces(p + 1) == '\0';
}

static b8 parseMember(const c8 *line, const c8 *fileName, u32 lineNo, HeaderField *out)
{
    memset(out, 0, sizeof(*out));
    const c8 *p = skipSpaces(line);

    out->temperature = FIELD_TEMP_COLD;       // untagged means cold, as in druid.hpp
    if (startsWithWord(p, "DRUID_HOT"))
    {
        out->temperature = FIELD_TEMP_HOT;
        p = skipSpaces(p + strlen("DRUID_HOT"));
    }
    else if (startsWithWord(p, "DRUID_COLD"))
    {
        p = skipSpaces(p + strlen("DRUID_COLD"));
    }

    c8  baseType[ARCH_HEADER_TYPE_MAX];
    u32 arrayLength = 0;
    if (!readDeclarator(p, baseType, sizeof(baseType), out->name, sizeof(out->name), &arrayLength))
    {
        ERROR("%s:%u: cannot read the chunk member '%s'. Expected 'Type *Name;' or "
              "'Type (*Name)[N];', optionally after DRUID_HOT or DRUID_COLD. "
              "Regenerate the archetype in the editor.", fileName, lineNo, line);
        return false;
    }

    if (arrayLength > 0)
        snprintf(out->typeName, sizeof(out->typeName), "%s[%u]", baseType, arrayLength);
    else
        snprintf(out->typeName, sizeof(out->typeName), "%s", baseType);

    out->size = headerTypeSize(out->typeName);
    if (out->size == 0)
    {
        ERROR("%s:%u: chunk member '%s' has the type '%s', which is not one of the types the "
              "Archetype Designer offers", fileName, lineNo, out->name, out->typeName);
        return false;
    }
    return true;
}

ChunkStructResult parseChunkStruct(const c8 *text, const c8 *fileName, const c8 *archName,
                                   HeaderField *outFields, u32 maxFields, u32 *outCount)
{
    if (!text || !fileName || !archName || !outFields || !outCount)
    {
        ERROR("parseChunkStruct: invalid parameters");
        return CHUNK_STRUCT_BAD;
    }
    *outCount = 0;

    c8 structName[ARCH_HEADER_NAME_MAX + 8];
    snprintf(structName, sizeof(structName), "%sChunk", archName);

    enum State { SEARCHING, WANT_BRACE, MEMBERS };
    State state = SEARCHING;
    u32 count = 0;
    u32 lineNo = 0;
    u32 openedAtLine = 0;

    const c8 *lineStart = text;
    while (*lineStart != '\0')
    {
        const c8 *lineEnd = strchr(lineStart, '\n');
        if (!lineEnd) lineEnd = lineStart + strlen(lineStart);
        lineNo++;

        c8 line[512];
        cleanLine(lineStart, lineEnd, line, sizeof(line));
        const c8 *trimmed = skipSpaces(line);
        lineStart = (*lineEnd == '\n') ? lineEnd + 1 : lineEnd;

        if (state == SEARCHING)
        {
            if (!startsWithWord(trimmed, "typedef")) continue;
            const c8 *p = skipSpaces(trimmed + strlen("typedef"));
            if (!startsWithWord(p, "struct")) continue;
            p = skipSpaces(p + strlen("struct"));
            if (!startsWithWord(p, structName)) continue;
            p = skipSpaces(p + strlen(structName));
            openedAtLine = lineNo;
            state = (*p == '{') ? MEMBERS : WANT_BRACE;
            continue;
        }

        if (*trimmed == '\0') continue;

        if (state == WANT_BRACE)
        {
            if (strcmp(trimmed, "{") != 0)
            {
                ERROR("%s:%u: expected '{' after 'typedef struct %s'", fileName, lineNo, structName);
                return CHUNK_STRUCT_BAD;
            }
            state = MEMBERS;
            continue;
        }

        // state == MEMBERS
        if (startsWithWord(trimmed, "u32") && strcmp(skipSpaces(trimmed + 3), "count;") == 0)
        {
            *outCount = count;
            return CHUNK_STRUCT_OK;
        }
        if (*trimmed == '}')
        {
            ERROR("%s:%u: struct %s ends without a 'u32 count;' member", fileName, lineNo, structName);
            return CHUNK_STRUCT_BAD;
        }
        if (count >= maxFields)
        {
            ERROR("%s:%u: struct %s has more than %u fields", fileName, lineNo, structName, maxFields);
            return CHUNK_STRUCT_BAD;
        }
        if (!parseMember(trimmed, fileName, lineNo, &outFields[count])) return CHUNK_STRUCT_BAD;
        count++;
    }

    if (state == SEARCHING) return CHUNK_STRUCT_NOT_FOUND;

    ERROR("%s:%u: struct %s is never closed with a 'u32 count;' member", fileName, openedAtLine, structName);
    return CHUNK_STRUCT_BAD;
}
