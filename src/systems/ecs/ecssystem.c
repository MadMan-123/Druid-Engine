#include "../../../include/druid.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

b8 loadECSSystemDLL(const c8 *dllPath, ECSSystemDLL *out)
{
    if (!dllPath || !out) return false;
    memset(out, 0, sizeof(ECSSystemDLL));

    if (!dllLoad(dllPath, &out->dll))
    {
        ERROR("loadECSSystemDLL: failed to load %s", dllPath);
        return false;
    }

    // Try the new per-archetype naming convention first (druidGetECSSystem_<Name>)
    // Fall back to the legacy single-export name (druidGetECSSystem)
    GetECSSystemFn getSystem = NULL;
    if (out->name[0] != '\0')
    {
        c8 symbolName[256];
        snprintf(symbolName, sizeof(symbolName), "druidGetECSSystem_%s", out->name);
        getSystem = (GetECSSystemFn)dllSymbol(&out->dll, symbolName);
    }
    if (!getSystem)
        getSystem = (GetECSSystemFn)dllSymbol(&out->dll, "druidGetECSSystem");
    if (!getSystem)
    {
        ERROR("loadECSSystemDLL: missing druidGetECSSystem export in %s", dllPath);
        unloadECSSystemDLL(out);
        return false;
    }

    getSystem(&out->plugin);
    out->loaded = true;
    INFO("Loaded ECS system DLL: %s", dllPath);
    return true;
}

void unloadECSSystemDLL(ECSSystemDLL *dll)
{
    if (!dll) return;
    dllUnload(&dll->dll);
    dll->loaded = false;
}

b8 loadECSSystemFromHandle(DLLHandle *dll, const c8 *archetypeName, ECSSystemPlugin *out)
{
    if (!dll || !archetypeName || !out) return false;

    c8 symbolName[256];
    snprintf(symbolName, sizeof(symbolName), "druidGetECSSystem_%s", archetypeName);
    GetECSSystemFn getSystem = (GetECSSystemFn)dllSymbol(dll, symbolName);
    if (!getSystem)
    {
        // try legacy name
        getSystem = (GetECSSystemFn)dllSymbol(dll, "druidGetECSSystem");
    }
    if (!getSystem) return false;

    getSystem(out);
    return true;
}

//=====================================================================================================================
// Archetype code file generation

// Convert "CamelCase" or "camelCase" to "UPPER_SNAKE_CASE".
// e.g. "PositionX" → "POSITION_X", "InvMass" → "INV_MASS", "ModelID" → "MODEL_ID"
static void camelToUpperSnake(const c8 *src, c8 *dst, u32 dstSize)
{
    u32 j = 0;
    for (u32 i = 0; src[i] != '\0' && j + 2 < dstSize; i++)
    {
        c8 c    = src[i];
        c8 prev = (i > 0) ? src[i - 1] : '\0';
        c8 next = src[i + 1];

        if (isupper((unsigned char)c) && i > 0)
        {
            // insert underscore when: lowercase→UPPER or UPPER→Upper (start of new word)
            if (islower((unsigned char)prev) ||
                (isupper((unsigned char)prev) && next != '\0' && islower((unsigned char)next)))
            {
                dst[j++] = '_';
            }
        }
        dst[j++] = (c8)toupper((unsigned char)c);
    }
    dst[j] = '\0';
}

static b8 hasFieldNamed(const FieldInfo *fields, u32 fieldCount, const c8 *name)
{
    for (u32 i = 0; i < fieldCount; i++)
    {
        if (strcmp(fields[i].name, name) == 0) return true;
    }
    return false;
}

static c8 *readFileToString(const c8 *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return NULL; }
    c8 *out = (c8 *)malloc((u32)sz + 1);
    if (!out) { fclose(f); return NULL; }
    u32 nread = (u32)fread(out, 1, (u32)sz, f);
    out[nread] = '\0';
    fclose(f);
    return out;
}

// Find the existing enum name for a field by its displayName inside an existing
// FIELDS macro block. Returns true and fills enumNameOut if found.
static b8 findExistingEnumName(const c8 *existingBlock, const c8 *displayName,
                                c8 *enumNameOut, u32 enumNameSize)
{
    if (!existingBlock || !displayName) return false;
    const c8 *p = existingBlock;
    while ((p = strstr(p, "FIELD(")) != NULL)
    {
        p += 6;
        c8 eName[256] = {0};
        u32 ei = 0;
        while (*p && *p != ',' && *p != ')' && !isspace((unsigned char)*p) && ei + 1 < sizeof(eName))
            eName[ei++] = *p++;
        while (*p && *p != '"' && *p != ')' && *p != '\n') p++;
        if (*p != '"') continue;
        p++;
        c8 dName[256] = {0};
        u32 di = 0;
        while (*p && *p != '"' && di + 1 < sizeof(dName))
            dName[di++] = *p++;
        if (eName[0] != '\0' && strcmp(dName, displayName) == 0)
        {
            strncpy(enumNameOut, eName, enumNameSize - 1);
            enumNameOut[enumNameSize - 1] = '\0';
            return true;
        }
    }
    return false;
}

// Longest type name in the chunk struct, array suffix left out, so member names line up.
static u32 widestTypeName(const c8 **typeNames, u32 fieldCount, b8 isBuffered)
{
    u32 widest = isBuffered ? (u32)strlen("b8") : 0;
    for (u32 i = 0; i < fieldCount; i++)
    {
        const c8 *bracket = strchr(typeNames[i], '[');
        u32 len = bracket ? (u32)(bracket - typeNames[i]) : (u32)strlen(typeNames[i]);
        if (len > widest) widest = len;
    }
    return widest;
}

// Builds and returns (malloc'd) the sentinel-wrapped generated block for insertion
// into the .h file.  Includes DRUID_FLAGS, the capacity and flags macros, and the
// field list, in one of two forms (the editor's scanner reads both back):
//
//   C++ (cppFlavour): the <Name>Chunk struct IS the field list, one pointer per field with
//     a DRUID_HOT / DRUID_COLD tag. The .cpp builds the layout from it by reflection
//     (DRUID_ARCHETYPE_DEFINE), so the fields are written in exactly one place.
//   C: C cannot reflect, so the <NAME>_FIELDS X-macro stays the field list (it also gives
//     the field index enum and ARCH_COLUMN) and the chunk struct repeats it as plain code.
//
// existingBlock: the current content between the sentinel markers (or NULL for fresh).
static c8 *buildGenBlock(const c8 *archetypeName, const c8 *camelCaseName, const c8 *upperName,
                          const FieldInfo *fields, const c8 **typeNames, u32 fieldCount,
                          b8 isSingle, b8 isBuffered, u32 poolCapacity,
                          b8 isPhysicsBody, b8 isPersistent,
                          const c8 *existingBlock, b8 cppFlavour)
{
    (void)existingBlock;   // enum names are always derived from the field names
    u32 cap = 8192, len = 0;
    c8 *blk = (c8 *)malloc(cap);
    if (!blk) return NULL;
    blk[0] = '\0';

#define BA(fmt, ...) do { \
    c8 _t[512]; int _n = snprintf(_t, sizeof(_t), fmt, ##__VA_ARGS__); \
    if (_n > 0) { u32 _nl = (u32)_n; \
        if (len + _nl + 1 > cap) { cap = (len + _nl + 1) * 2; blk = (c8*)realloc(blk, cap); } \
        memcpy(blk + len, _t, _nl); len += _nl; blk[len] = '\0'; } \
} while(0)

    BA("// <DRUID_GEN_BEGIN %s>\n", archetypeName);

    u8 genFlags = 0;
    if (isSingle)      FLAG_SET(genFlags, ARCH_SINGLE);
    if (isPersistent)  FLAG_SET(genFlags, ARCH_PERSISTENT);
    if (isPhysicsBody) FLAG_SET(genFlags, ARCH_PHYSICS_BODY);
    if (isBuffered)    FLAG_SET(genFlags, ARCH_BUFFERED);
    BA("// DRUID_FLAGS 0x%02X\n", genFlags);
    if (isBuffered)    BA("// isBuffered\n");
    if (isSingle)      BA("// isSingle\n");
    if (isPhysicsBody) BA("// isPhysicsBody\n");
    // Per-archetype names, so two archetype headers can be included in one file
    // (the old bare POOL_CAPACITY clashed). archetypes.gen.c passes these to runtimeAddSystem.
    u32 genCapacity = (isBuffered && poolCapacity > 0) ? poolCapacity : ARCHETYPE_DEFAULT_CAPACITY;
    BA("#define %s_CAPACITY %u\n", upperName, genCapacity);
    // <UPPER>_FLAGS goes straight into Archetype.flags, so it leaves out
    // ARCH_PHYSICS_BODY: that bit only tells the editor the file has a Body field.
    // At runtime the Body field itself is the truth.
    u8 archetypeFlags = genFlags & (u8)~(1u << ARCH_PHYSICS_BODY);
    BA("#define %s_FLAGS 0x%02X\n", upperName, archetypeFlags);
    BA("\n");

    if (!cppFlavour)
    {
        u32 totalFields = (isBuffered ? 1u : 0u) + fieldCount;
        u32 entryIdx    = 0;
        BA("#define %s_FIELDS(FIELD) \\\n", upperName);

        if (isBuffered)
        {
            entryIdx++;
            BA("    FIELD(%s_ALIVE, \"Alive\", b8, COLD)%s\n", upperName,
               (entryIdx < totalFields) ? " \\" : "");
        }
        for (u32 i = 0; i < fieldCount; i++)
        {
            entryIdx++;
            c8 snake[256];
            camelToUpperSnake(fields[i].name, snake, sizeof(snake));
            c8 enumName[256];
            snprintf(enumName, sizeof(enumName), "%s_%s", upperName, snake);
            BA("    FIELD(%s, \"%s\", %s, %s)%s\n",
               enumName, fields[i].name, typeNames[i],
               (fields[i].temperature == FIELD_TEMP_HOT) ? "HOT" : "COLD",
               (entryIdx < totalFields) ? " \\" : "");
        }
        BA("\nDECLARE_ARCHETYPE(%s, %s_FIELDS)\n\n", archetypeName, upperName);
        BA("// Columns of one chunk. count is the number of entities in it.\n");
    }
    else
    {
        BA("// One pointer per field: this struct IS the archetype's field list.\n");
        BA("// Change fields in the editor, not here.\n");
    }

    // ---- The chunk struct: one typed pointer per field ----
    // An array type such as c8[256] becomes a pointer to array: `c8 (*Name)[256];`.
    // The C++ form tags every member DRUID_HOT or DRUID_COLD (nothing without reflection).
    u32 typeWidth = widestTypeName(typeNames, fieldCount, isBuffered);
#define CHUNK_MEMBER(tag, typeName, fieldName) do { \
    const c8 *_br = strchr((typeName), '['); \
    if (_br) BA("    %s%-*.*s (*%s)%s;\n", (tag), (int)typeWidth, (int)(_br - (typeName)), (typeName), (fieldName), _br); \
    else     BA("    %s%-*s *%s;\n", (tag), (int)typeWidth, (typeName), (fieldName)); \
} while(0)

    BA("typedef struct %sChunk\n{\n", archetypeName);
    if (isBuffered) CHUNK_MEMBER(cppFlavour ? "DRUID_COLD " : "", "b8", "Alive");
    for (u32 i = 0; i < fieldCount; i++)
    {
        const c8 *tag = "";
        if (cppFlavour) tag = (fields[i].temperature == FIELD_TEMP_HOT) ? "DRUID_HOT  " : "DRUID_COLD ";
        CHUNK_MEMBER(tag, typeNames[i], fields[i].name);
    }
    BA("    u32 count;      // entities in this chunk (not a field)\n");
    BA("} %sChunk;\n\n", archetypeName);
#undef CHUNK_MEMBER

    // playerChunk(arch, i) fills a chunk through archetypeFillChunk, and in C++ playerChunks(arch)
    // is the range-for helper. Both are macros in druid.h.
    if (cppFlavour)
    {
        BA("DRUID_ARCHETYPE_DECLARE(%s, %s)\n", archetypeName, camelCaseName);
    }
    else
    {
        BA("DRUID_CHUNK_FN(%s, %s)\n", archetypeName, camelCaseName);
        BA("DRUID_CHUNK_RANGE(%s, %s)\n", archetypeName, camelCaseName);
    }

    BA("// <DRUID_GEN_END %s>\n", archetypeName);

#undef BA
    return blk;
}

// Comment lines in the generated Update showing how to reach the stores for entity
// `index` ("i" in the loop, "0" for a single archetype). `chunk` is the <Name>Chunk
// in scope, in both the C and the C++ skeleton.
static void writeStoreHints(FILE *sf, const c8 *indent, b8 cpp, const c8 *index,
                            b8 storeBased, b8 isPhysicsBody)
{
    if (!storeBased) return;
    fprintf(sf, "%s// Move it through its transform id: transforms->posY[transformIndex(chunk.Transform[%s])] += dt;\n",
            indent, index);
    if (!isPhysicsBody) return;
    const c8 *upVector = cpp ? "Vec3{0.0f, 5.0f, 0.0f}" : "(Vec3){0.0f, 5.0f, 0.0f}";
    fprintf(sf, "%s// Push it through its body id: bodyApplyImpulse(chunk.Body[%s], %s);\n",
            indent, index, upVector);
    fprintf(sf, "%s// Read its velocity:           Vec3 v = bodyGetVelocity(chunk.Body[%s]);\n",
            indent, index);
}

// <name>Spawn for a store-based archetype: archetypeSpawn makes the row, gives it a
// transform, (with a Render field) a renderable and (with a Body field) a body with the
// default description, and undoes the spawn if any step fails. Prefabs do not work for
// these yet.
static void writeStoreSpawn(FILE *sf, const c8 *camelCaseName, b8 hasRender, b8 hasBody)
{
    if (hasRender)
        fprintf(sf, "void %sSpawn(Vec3 position, u32 modelID)\n{\n", camelCaseName);
    else
        fprintf(sf, "void %sSpawn(Vec3 position)\n{\n", camelCaseName);
    fprintf(sf, "    Archetype *arch = %sGetArchetype();\n", camelCaseName);
    fprintf(sf, "    if (!arch)\n    {\n");
    fprintf(sf, "        ERROR(\"%sSpawn: the archetype is not running yet\");\n", camelCaseName);
    fprintf(sf, "        return;\n    }\n");
    if (hasBody)
    {
        fprintf(sf, "    // Dynamic, 1 kg, box collider sized from the transform's scale. Change desc to taste.\n");
        fprintf(sf, "    BodyDesc desc = bodyDescDefault();\n");
    }
    // Without a Render field archetypeSpawn ignores the model id.
    const c8 *modelArg = hasRender ? "modelID" : "0";
    const c8 *bodyArg  = hasBody   ? "&desc"   : "NULL";
    fprintf(sf, "    archetypeSpawn(arch, position, %s, %s);    // logs its own ERROR on failure\n",
            modelArg, bodyArg);
    fprintf(sf, "}\n\n");
}

b8 generateArchetypeFiles(const c8 *projectDir,
                           const c8 *archetypeName,
                           const FieldInfo *fields,
                           const c8 **typeNames,
                           u32 fieldCount,
                           b8 isSingle,
                           b8 isBuffered,
                           u32 poolCapacity,
                           b8 isPersistent,
                           b8 useCpp)
{
    if (!projectDir || !archetypeName || !fields || !typeNames || fieldCount == 0)
    {
        ERROR("generateArchetypeFiles: invalid parameters");
        return false;
    }

    c8 camelCaseName[256];
    snprintf(camelCaseName, sizeof(camelCaseName), "%c%s",
             tolower((unsigned char)archetypeName[0]), archetypeName + 1);

    // <Name>Chunk (the struct) and <name>Chunk (the function) must differ, so the name
    // has to start with an uppercase letter.
    if (strcmp(archetypeName, camelCaseName) == 0)
    {
        ERROR("generateArchetypeFiles: archetype name '%s' must start with an uppercase letter", archetypeName);
        return false;
    }
    // The chunk struct has a member `count` of its own.
    if (hasFieldNamed(fields, fieldCount, "count"))
    {
        ERROR("generateArchetypeFiles: '%s' has a field named 'count', which the generated "
              "chunk struct already uses; rename the field", archetypeName);
        return false;
    }

    c8 upperName[256];
    for (u32 i = 0; archetypeName[i] != '\0' && i + 1 < sizeof(upperName); i++)
        upperName[i] = (c8)toupper((unsigned char)archetypeName[i]);
    upperName[strlen(archetypeName)] = '\0';

    // Store-based archetype: the editor passed a "Transform" (TransformID) field, usually
    // a "Render" (RenderID) one, and a "Body" (BodyID) one for a physics body. Only the
    // generated Spawn, the Update comment and the physics flag depend on this. Without a
    // Transform field the archetype is data-only: not drawn, not simulated.
    b8 storeBased    = hasFieldNamed(fields, fieldCount, "Transform");
    b8 hasRender     = storeBased && hasFieldNamed(fields, fieldCount, "Render");
    b8 isPhysicsBody = storeBased && hasFieldNamed(fields, fieldCount, "Body");

    //=========================================================================
    // .h file — splice into existing file between sentinels, or create fresh.

    c8 headerPath[MAX_PATH_LENGTH];
    snprintf(headerPath, sizeof(headerPath), "%s/src/%s.h", projectDir, archetypeName);

    c8 *existingHeader = readFileToString(headerPath);

    // Extract the existing sentinel block so buildGenBlock can preserve enum names.
    const c8 *existingBlock = NULL;
    const c8 *beginPtr = NULL, *endPtr = NULL;
    c8 beginTag[256], endTag[256];
    if (existingHeader)
    {
        snprintf(beginTag, sizeof(beginTag), "// <DRUID_GEN_BEGIN %s>", archetypeName);
        snprintf(endTag,   sizeof(endTag),   "// <DRUID_GEN_END %s>",   archetypeName);
        beginPtr = strstr(existingHeader, beginTag);
        endPtr   = strstr(existingHeader, endTag);
        if (beginPtr && endPtr && endPtr > beginPtr)
            existingBlock = beginPtr;
    }

    // C or C++ flavour. An existing source file decides, because the editor's
    // Regenerate button always passes useCpp = false: trusting it would write a
    // second <Name>.c next to an existing <Name>.cpp and the game would not link.
    c8 cSourcePath[MAX_PATH_LENGTH];
    c8 cppSourcePath[MAX_PATH_LENGTH];
    snprintf(cSourcePath,   sizeof(cSourcePath),   "%s/src/%s.c",   projectDir, archetypeName);
    snprintf(cppSourcePath, sizeof(cppSourcePath), "%s/src/%s.cpp", projectDir, archetypeName);
    b8 cppFlavour = useCpp;
    if (fileExists(cppSourcePath)) cppFlavour = true;
    else if (fileExists(cSourcePath)) cppFlavour = false;

    c8 *genBlock = buildGenBlock(archetypeName, camelCaseName, upperName, fields, typeNames, fieldCount,
                                  isSingle, isBuffered, poolCapacity,
                                  isPhysicsBody, isPersistent, existingBlock, cppFlavour);
    if (!genBlock) { free(existingHeader); return false; }

    if (existingHeader)
    {
        if (beginPtr && endPtr && endPtr > beginPtr)
        {
            // Advance past the end-tag line
            const c8 *afterEnd = endPtr + strlen(endTag);
            if (*afterEnd == '\r') afterEnd++;
            if (*afterEnd == '\n') afterEnd++;

            FILE *hf = fopen(headerPath, "w");
            if (!hf)
            {
                ERROR("generateArchetypeFiles: cannot open %s for writing", headerPath);
                free(existingHeader); free(genBlock); return false;
            }
            fwrite(existingHeader, 1, (u32)(beginPtr - existingHeader), hf);
            fputs(genBlock, hf);
            fputs(afterEnd, hf);
            fclose(hf);
        }
        else
        {
            WARN("generateArchetypeFiles: %s has no DRUID_GEN markers. "
                 "Wrap your FIELDS macro and DECLARE_ARCHETYPE with "
                 "// <DRUID_GEN_BEGIN %s> ... // <DRUID_GEN_END %s> "
                 "to enable field regeneration. Header not modified.",
                 headerPath, archetypeName, archetypeName);
        }
        free(existingHeader);
    }
    else
    {
        // First-time creation: write full skeleton with sentinel block embedded.
        FILE *hf = fopen(headerPath, "w");
        if (!hf)
        {
            ERROR("generateArchetypeFiles: cannot create %s", headerPath);
            free(genBlock); return false;
        }
        fprintf(hf, "#pragma once\n");
        fprintf(hf, "#include <druid.h>\n\n");
        fprintf(hf, "#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n");
        fputs(genBlock, hf);
        // A C++ archetype's block already declares Init, Destroy, GetArchetype and the
        // plugin function (DRUID_ARCHETYPE_DECLARE). A C one lists them here.
        fprintf(hf, "\n");
        if (!cppFlavour)
        {
            fprintf(hf, "DSAPI void %sInit(Archetype *arch);\n", camelCaseName);
            fprintf(hf, "DSAPI void %sUpdate(Archetype *arch, f32 dt);\n", camelCaseName);
            fprintf(hf, "DSAPI void %sDestroy(void);\n", camelCaseName);
            fprintf(hf, "DSAPI Archetype *%sGetArchetype(void);\n", camelCaseName);
        }
        else
            fprintf(hf, "DSAPI void %sUpdate(Archetype *arch, f32 dt);\n", camelCaseName);
        if (hasRender)
            fprintf(hf, "DSAPI void %sSpawn(Vec3 position, u32 modelID);\n\n", camelCaseName);
        else
            fprintf(hf, "DSAPI void %sSpawn(Vec3 position);\n\n", camelCaseName);
        if (!cppFlavour)
            fprintf(hf, "DSAPI void druidGetECSSystem_%s(ECSSystemPlugin *out);\n\n", archetypeName);
        fprintf(hf, "// The editor lists this archetype in src/archetypes.gen.c, which the standalone game\n");
        fprintf(hf, "// runs through runtimeAddSystem(rt, &%s_layout, %s_CAPACITY, %s_FLAGS, druidGetECSSystem_%s).\n\n",
                archetypeName, upperName, upperName, archetypeName);
        fprintf(hf, "#ifdef __cplusplus\n}\n#endif\n");
        fclose(hf);
    }

    free(genBlock);

    //=========================================================================
    // .c / .cpp file — only write if it does not already exist.

    const c8 *sourcePath = cppFlavour ? cppSourcePath : cSourcePath;

    FILE *sfCheck = fopen(sourcePath, "r");
    if (sfCheck)
    {
        fclose(sfCheck);
        INFO("generateArchetypeFiles: %s exists — source not overwritten", sourcePath);
        if (cppFlavour)
        {
            // A C++ header written before the chunk struct became the field list: its
            // .cpp still defines the layout from <NAME>_FIELDS, which no longer exists.
            c8 *sourceText = readFileToString(sourcePath);
            if (sourceText && strstr(sourceText, "DEFINE_ARCHETYPE(") != NULL)
            {
                WARN("generateArchetypeFiles: %s still has DEFINE_ARCHETYPE(%s, %s_FIELDS), and the header no "
                     "longer has %s_FIELDS. Replace that line, and the static_assert under it, with "
                     "DRUID_ARCHETYPE_DEFINE(%s)", sourcePath, archetypeName, upperName, upperName, archetypeName);
            }
            free(sourceText);
        }
        INFO("Generated archetype header: %s.h in %s/src/", archetypeName, projectDir);
        return generateArchetypeRegistry(projectDir);
    }

    FILE *sf = fopen(sourcePath, "w");
    if (!sf) { ERROR("generateArchetypeFiles: cannot create %s", sourcePath); return false; }

    // The project CMake defines DRUID_SYSTEM_EXPORT for the whole game target
    // (project_builder.cpp), so a C++ file needs no #define of its own. The C skeleton keeps
    // its guarded define as it was. ponytail: drop it the same way once C files are known to
    // build only through that CMake.
    if (!cppFlavour)
        fprintf(sf, "#ifndef DRUID_SYSTEM_EXPORT\n#define DRUID_SYSTEM_EXPORT\n#endif\n");
    if (cppFlavour) fprintf(sf, "#include <druid.hpp>\n");
    fprintf(sf, "#include \"%s.h\"\n\n", archetypeName);
    if (cppFlavour)
    {
        // The layout is built from the <Name>Chunk struct in the header by reflection (GCC
        // -freflection). Without reflection (clangd) the macro is a bare declaration.
        fprintf(sf, "DRUID_ARCHETYPE_DEFINE(%s)\n\n", archetypeName);
    }
    else
        fprintf(sf, "DEFINE_ARCHETYPE(%s, %s_FIELDS)\n\n", archetypeName, upperName);

    // Field named in the "Entity i's value is e.g. ..." comments below: the Transform
    // field, or the first field of a data-only archetype.
    const c8 *exampleField = storeBased ? "Transform" : fields[0].name;

    fprintf(sf, "void %sUpdate(Archetype *arch, f32 dt)\n{\n", camelCaseName);
    if (!isSingle)
    {
        if (cppFlavour)
        {
            fprintf(sf, "    for (%sChunk chunk : %sChunks(arch))\n    {\n", archetypeName, camelCaseName);
            fprintf(sf, "        // chunk holds one pointer per field. Entity i's value is e.g. chunk.%s[i].\n", exampleField);
        }
        else
        {
            fprintf(sf, "    for (u32 c = 0; c < arch->activeChunkCount; c++)\n    {\n");
            fprintf(sf, "        // chunk holds one pointer per field. Entity i's value is e.g. chunk.%s[i].\n", exampleField);
            fprintf(sf, "        %sChunk chunk = %sChunk(arch, c);\n", archetypeName, camelCaseName);
        }
        fprintf(sf, "        for (u32 i = 0; i < chunk.count; i++)\n        {\n");
        if (isBuffered) fprintf(sf, "            if (!chunk.Alive[i]) continue;\n");
        writeStoreHints(sf, "            ", cppFlavour, "i", storeBased, isPhysicsBody);
        fprintf(sf, "        }\n");
        fprintf(sf, "    }\n");
        fprintf(sf, "    (void)dt;\n");
    }
    else
    {
        // The single entity is always in chunk 0.
        fprintf(sf, "    %sChunk chunk = %sChunk(arch, 0);\n", archetypeName, camelCaseName);
        fprintf(sf, "    if (chunk.count == 0) return;\n");
        fprintf(sf, "    // chunk holds one pointer per field. The single entity's value is e.g. chunk.%s[0].\n", exampleField);
        writeStoreHints(sf, "    ", cppFlavour, "0", storeBased, isPhysicsBody);
        fprintf(sf, "    (void)dt;\n");
    }
    fprintf(sf, "}\n\n");

    if (storeBased)
        writeStoreSpawn(sf, camelCaseName, hasRender, isPhysicsBody);
    else
    {
        fprintf(sf, "void %sSpawn(Vec3 position)\n{\n", camelCaseName);
        fprintf(sf, "    Archetype *arch = %sGetArchetype();\n", camelCaseName);
        fprintf(sf, "    if (!arch)\n    {\n");
        fprintf(sf, "        ERROR(\"%sSpawn: the archetype is not running yet\");\n", camelCaseName);
        fprintf(sf, "        return;\n    }\n");
        fprintf(sf, "    prefabSpawn(arch, 0, position);\n");
        fprintf(sf, "}\n\n");
    }

    // Hint lines for the optional functions; the full story is in druid.h above DRUID_SYSTEM.
    fprintf(sf, "// Optional functions. Write the ones you need, then name them in DRUID_SYSTEM below,\n");
    fprintf(sf, "// e.g. DRUID_SYSTEM(%s, %s, .start = %sStart, .ready = %sReady, .render = %sRender)\n",
            archetypeName, camelCaseName, camelCaseName, camelCaseName, camelCaseName);
    fprintf(sf, "//   start:  static void %sStart(Archetype *arch)   once, archetype still empty: archetypeOnTriggerEnter(arch, onTouched);\n", camelCaseName);
    fprintf(sf, "//   ready:  static void %sReady(Archetype *arch)   once, the scene's entities are in: read them here\n", camelCaseName);
    fprintf(sf, "//   render: void %sRender(Archetype *arch, Renderer *r)   every frame, for drawing of your own\n", camelCaseName);
    fprintf(sf, "// In a callback: %sChunk e = %sEntity(info->other); if (e.count == 0) return; ... entityDespawn(info->self);\n\n",
            archetypeName, camelCaseName);

    // Init, Destroy, GetArchetype and druidGetECSSystem_<Name>. druid.h shows the
    // expansion to copy out if you need your own Init.
    fprintf(sf, "DRUID_SYSTEM(%s, %s)\n", archetypeName, camelCaseName);

    fclose(sf);

    INFO("Generated archetype files: %s.h / %s.%s in %s/src/",
         archetypeName, archetypeName, cppFlavour ? "cpp" : "c", projectDir);
    return generateArchetypeRegistry(projectDir);
}

//=====================================================================================================================
// src/archetypes.gen.c — the standalone game's list of archetype systems

// One archetype found in a header's DRUID_GEN block.
typedef struct
{
    c8  headerFile[MAX_SCENE_NAME];  // e.g. "Enemy.h" (file name only, lives in src/)
    c8  name[MAX_SCENE_NAME];        // archetype name from the DRUID_GEN_BEGIN marker
    c8  upperName[MAX_SCENE_NAME];   // as the generator writes it: plain toupper of name
    b8  hasMacros;                   // header defines <UPPER>_CAPACITY and <UPPER>_FLAGS
    u32 capacity;                    // used only when !hasMacros (headers from before the macros)
    u32 flags;                       // used only when !hasMacros
} RegistryEntry;

// The marker name goes straight into generated C code, so it must be a plain C identifier.
static b8 isIdentifier(const c8 *s)
{
    if (!s || !(isalpha((unsigned char)s[0]) || s[0] == '_')) return false;
    for (u32 i = 1; s[i] != '\0'; i++)
    {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_')) return false;
    }
    return true;
}

// Fill entry from a header's text. Returns false when the header has no DRUID_GEN block.
static b8 parseRegistryEntry(const c8 *text, const c8 *headerFile, RegistryEntry *entry)
{
    static const c8 *beginMarker = "// <DRUID_GEN_BEGIN ";
    const c8 *begin = strstr(text, beginMarker);
    if (!begin) return false;

    memset(entry, 0, sizeof(RegistryEntry));
    const c8 *nameStart = begin + strlen(beginMarker);
    u32 nameLen = 0;
    while (nameStart[nameLen] != '\0' && nameStart[nameLen] != '>' && nameStart[nameLen] != '\n')
        nameLen++;
    if (nameStart[nameLen] != '>' || nameLen == 0 || nameLen >= MAX_SCENE_NAME)
    {
        ERROR("generateArchetypeRegistry: malformed DRUID_GEN_BEGIN marker in src/%s", headerFile);
        return false;
    }
    memcpy(entry->name, nameStart, nameLen);
    entry->name[nameLen] = '\0';
    if (!isIdentifier(entry->name))
    {
        ERROR("generateArchetypeRegistry: archetype name '%s' in src/%s is not a C identifier",
              entry->name, headerFile);
        return false;
    }

    strncpy(entry->headerFile, headerFile, MAX_SCENE_NAME - 1);
    for (u32 i = 0; i <= nameLen; i++)
        entry->upperName[i] = (c8)toupper((unsigned char)entry->name[i]);

    c8 capacityDefine[MAX_SCENE_NAME + 32];
    snprintf(capacityDefine, sizeof(capacityDefine), "#define %s_CAPACITY ", entry->upperName);
    entry->hasMacros = (strstr(text, capacityDefine) != NULL);
    if (entry->hasMacros) return true;

    // Header written before the per-archetype macros: read the same values the editor scans.
    unsigned int flags = 0;
    const c8 *flagsLine = strstr(text, "// DRUID_FLAGS ");
    if (flagsLine) sscanf(flagsLine, "// DRUID_FLAGS %x", &flags);
    entry->flags = flags & 0xFFu;

    unsigned int poolCapacity = 0;
    const c8 *poolLine = strstr(text, "#define POOL_CAPACITY ");
    if (poolLine) sscanf(poolLine, "#define POOL_CAPACITY %u", &poolCapacity);
    b8 isBuffered = FLAG_CHECK(entry->flags, ARCH_BUFFERED);
    entry->capacity = (isBuffered && poolCapacity > 0) ? poolCapacity : ARCHETYPE_DEFAULT_CAPACITY;
    return true;
}

static int compareStrings(const void *a, const void *b)
{
    return strcmp(*(const c8 *const *)a, *(const c8 *const *)b);
}

static b8 writeRegistryFile(const c8 *path, const RegistryEntry *entries, u32 count)
{
    FILE *f = fopen(path, "w");
    if (!f)
    {
        ERROR("generateArchetypeRegistry: cannot open %s for writing", path);
        return false;
    }

    fprintf(f, "// GENERATED by the Druid editor. Do not edit: it is rewritten whenever an\n");
    fprintf(f, "// archetype is generated. Lists every header in src/ with a DRUID_GEN block.\n");
    fprintf(f, "// game.cpp calls druidRegisterArchetypes(runtime) after runtimeCreate.\n");
    fprintf(f, "#include <druid.h>\n");
    for (u32 i = 0; i < count; i++)
    {
        fprintf(f, "#include \"%s\"\n", entries[i].headerFile);
        // Older headers define a bare POOL_CAPACITY; undef it so two of them can be included here.
        fprintf(f, "#undef POOL_CAPACITY\n");
    }
    fprintf(f, "\n");

    for (u32 i = 0; i < count; i++)
        fprintf(f, "DSAPI void druidGetECSSystem_%s(ECSSystemPlugin *out);\n", entries[i].name);
    if (count > 0) fprintf(f, "\n");

    fprintf(f, "void druidRegisterArchetypes(GameRuntime *rt)\n{\n");
    if (count == 0)
        fprintf(f, "    (void)rt;  // no archetypes yet\n");
    for (u32 i = 0; i < count; i++)
    {
        const RegistryEntry *e = &entries[i];
        if (e->hasMacros)
            fprintf(f, "    runtimeAddSystem(rt, &%s_layout, %s_CAPACITY, %s_FLAGS, druidGetECSSystem_%s);\n",
                    e->name, e->upperName, e->upperName, e->name);
        else
            fprintf(f, "    runtimeAddSystem(rt, &%s_layout, %u, 0x%02X, druidGetECSSystem_%s);"
                       "  // values from an older header\n",
                    e->name, e->capacity, e->flags, e->name);
    }
    fprintf(f, "}\n");

    b8 writeFailed = (ferror(f) != 0);
    if (fclose(f) != 0) writeFailed = true;
    if (writeFailed)
    {
        ERROR("generateArchetypeRegistry: failed while writing %s", path);
        return false;
    }
    return true;
}

b8 generateArchetypeRegistry(const c8 *projectDir)
{
    if (!projectDir || projectDir[0] == '\0')
    {
        ERROR("generateArchetypeRegistry: no project directory");
        return false;
    }

    c8 srcDir[MAX_PATH_LENGTH];
    snprintf(srcDir, sizeof(srcDir), "%s/src", projectDir);
    normalizePath(srcDir);
    u32 srcDirLen = (u32)strlen(srcDir);

    u32 fileCount = 0;
    c8 **files = listFilesInDirectory(srcDir, &fileCount);
    if (!files)
    {
        ERROR("generateArchetypeRegistry: cannot list %s", srcDir);
        return false;
    }
    // Sorted so the generated file does not change order between runs.
    qsort(files, fileCount, sizeof(c8 *), compareStrings);

    RegistryEntry entries[MAX_ARCHETYPE_SYSTEMS];
    u32 entryCount = 0;
    b8  ok = true;
    for (u32 i = 0; i < fileCount; i++)
    {
        const c8 *path = files[i];
        u32 len = (u32)strlen(path);

        // Only headers directly in src/ — the project CMake does not compile subfolders.
        b8 isHeader = (len > 2 && strcmp(path + len - 2, ".h") == 0);
        if (!isHeader || len <= srcDirLen || strncmp(path, srcDir, srcDirLen) != 0) continue;
        const c8 *fileName = path + srcDirLen;
        while (*fileName == '/') fileName++;
        if (strchr(fileName, '/') || strlen(fileName) >= MAX_SCENE_NAME) continue;

        c8 *text = readFileToString(path);
        if (!text)
        {
            WARN("generateArchetypeRegistry: could not read src/%s (empty, unreadable or over 8 MB); "
                 "any archetype in it is left out", fileName);
            continue;
        }

        RegistryEntry entry;
        if (parseRegistryEntry(text, fileName, &entry))
        {
            if (entryCount < MAX_ARCHETYPE_SYSTEMS)
                entries[entryCount++] = entry;
            else
            {
                ERROR("generateArchetypeRegistry: more than %u archetypes; '%s' left out",
                      MAX_ARCHETYPE_SYSTEMS, entry.name);
                ok = false;
            }
        }
        free(text);
    }
    for (u32 i = 0; i < fileCount; i++) free(files[i]);
    free(files);

    c8 outPath[MAX_PATH_LENGTH];
    snprintf(outPath, sizeof(outPath), "%s/archetypes.gen.c", srcDir);
    if (!writeRegistryFile(outPath, entries, entryCount)) return false;

    INFO("Wrote %s (%u archetypes)", outPath, entryCount);
    return ok;
}

//=====================================================================================================================
// Build all archetype system DLLs

b8 buildArchetypeSystems(const c8 *projectDir, c8 *outLog, u32 logSize)
{
    if (!projectDir || !outLog) return false;
    outLog[0] = '\0';

    // the main project CMakeLists already globs src/*.c — the archetype .c
    // files are compiled into the game DLL automatically. This function
    // triggers a rebuild so the latest system code is picked up.

    c8 buildDir[MAX_PATH_LENGTH];
    snprintf(buildDir, sizeof(buildDir), "%s/build", projectDir);
    createDir(buildDir);

    c8 cmd[2048];
    snprintf(cmd, sizeof(cmd),
             "cd /d \"%s/build\" && cmake --build . 2>&1", projectDir);

    FILE *pipe = (FILE *)platformPipeOpen(cmd);
    if (!pipe)
    {
        snprintf(outLog, logSize, "Failed to run cmake build for archetype systems\n");
        return false;
    }

    u32 off = 0;
    c8 line[512];
    while (fgets(line, sizeof(line), pipe))
    {
        u32 len = (u32)strlen(line);
        if (off + len < logSize - 1) { memcpy(outLog + off, line, len); off += len; }
    }
    outLog[off] = '\0';

    i32 ret = platformPipeClose(pipe);

    return (ret == 0);
}
