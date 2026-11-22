// Per-entity values for an archetype's own fields: the "fieldValues" block of a scene entity.
// The record layout and its rules are described in druid.h, above SCENE_FIELD_VALUES_NAME.
// A block comes from a scene file, so every length is checked against the block before use.
#include "../../../include/druid.h"
#include <stdio.h>
#include <string.h>

// The fields every archetype may have that the engine fills itself.
static const c8 *ENGINE_FIELDS[] = { "Transform", "Render", "Body", "Alive" };
static const u32 ENGINE_FIELD_COUNT = (u32)(sizeof(ENGINE_FIELDS) / sizeof(ENGINE_FIELDS[0]));

// u16 stored little endian, read byte by byte so alignment and host order never matter.
static u32 readU16(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8);
}

static void writeU16(u8 *p, u32 value)
{
    p[0] = (u8)(value & 0xFFu);
    p[1] = (u8)((value >> 8) & 0xFFu);
}

// Copies `length` bytes of text into out (outSize includes the terminator). False if a byte
// is 0 or not printable ASCII: a name or type with those is corrupt, and would be unreadable
// in a log line anyway.
static b8 copyText(const u8 *src, u32 length, c8 *out, u32 outSize)
{
    if (length >= outSize) return false;
    for (u32 i = 0; i < length; i++)
    {
        if (src[i] < 0x20 || src[i] > 0x7E) return false;
        out[i] = (c8)src[i];
    }
    out[length] = '\0';
    return true;
}

// Byte length of the record list: where the first free byte is.
static u32 listEnd(const FieldValueList *list)
{
    if (list->count == 0) return 0;
    const FieldValueInfo *last = &list->items[list->count - 1];
    return last->offset + last->size;
}

// Length of a record, header included.
static u32 recordLength(const FieldValueInfo *info)
{
    return FIELD_VALUE_HEADER_SIZE + (u32)strlen(info->name) + (u32)strlen(info->type) + info->size;
}

// Fails a parse: empties the list and says why.
static b8 parseFail(FieldValueList *out, c8 *why, u32 whySize, const c8 *reason, u32 offset)
{
    out->count = 0;
    if (why && whySize > 0) snprintf(why, whySize, "%s (at byte %u)", reason, offset);
    return false;
}

DAPI b8 fieldValuesParse(const u8 *block, FieldValueList *out, c8 *why, u32 whySize)
{
    if (why && whySize > 0) why[0] = '\0';
    if (!out) return false;
    out->count = 0;
    if (!block) return parseFail(out, why, whySize, "no block", 0);

    u32 at = 0;
    while (at < SCENE_FIELD_VALUES_SIZE)
    {
        u32 nameLength = block[at];
        if (nameLength == 0) break;   // end of the list

        if (SCENE_FIELD_VALUES_SIZE - at < FIELD_VALUE_HEADER_SIZE)
            return parseFail(out, why, whySize, "record header runs past the end of the block", at);
        if (out->count >= FIELD_VALUES_MAX_COUNT)
            return parseFail(out, why, whySize, "too many records", at);

        u32 typeLength = block[at + 1];
        u32 valueSize  = readU16(block + at + 2);
        if (valueSize == 0)
            return parseFail(out, why, whySize, "record with a value of 0 bytes", at);

        // Each term is under 64 KiB, so the sum cannot wrap.
        u32 length = FIELD_VALUE_HEADER_SIZE + nameLength + typeLength + valueSize;
        if (length > SCENE_FIELD_VALUES_SIZE - at)
            return parseFail(out, why, whySize, "record runs past the end of the block", at);

        FieldValueInfo *info = &out->items[out->count];
        const u8 *text = block + at + FIELD_VALUE_HEADER_SIZE;
        if (!copyText(text, nameLength, info->name, sizeof(info->name)))
            return parseFail(out, why, whySize, "field name too long or not printable", at);
        if (!copyText(text + nameLength, typeLength, info->type, sizeof(info->type)))
            return parseFail(out, why, whySize, "type name too long or not printable", at);
        if (fieldValuesFind(out, info->name))
            return parseFail(out, why, whySize, "the same field name twice", at);

        info->size   = valueSize;
        info->offset = at + FIELD_VALUE_HEADER_SIZE + nameLength + typeLength;
        out->count++;
        at += length;
    }

    // After the list every byte is zero, so a block has one byte form per set of values.
    for (u32 i = at; i < SCENE_FIELD_VALUES_SIZE; i++)
    {
        if (block[i] != 0)
            return parseFail(out, why, whySize, "non-zero bytes after the end of the list", i);
    }
    return true;
}

DAPI const FieldValueInfo *fieldValuesFind(const FieldValueList *list, const c8 *name)
{
    if (!list || !name) return NULL;
    for (u32 i = 0; i < list->count; i++)
    {
        if (strcmp(list->items[i].name, name) == 0) return &list->items[i];
    }
    return NULL;
}

// Cuts one record out of the block: the records after it move down, the freed tail is zeroed.
static void removeRecord(u8 *block, const FieldValueList *list, const FieldValueInfo *info)
{
    u32 length = recordLength(info);
    u32 start  = info->offset - FIELD_VALUE_HEADER_SIZE - (u32)strlen(info->name) - (u32)strlen(info->type);
    u32 end    = listEnd(list);
    memmove(block + start, block + start + length, end - start - length);
    memset(block + end - length, 0, length);
}

DAPI b8 fieldValuesRemove(u8 *block, const c8 *name)
{
    FieldValueList list;
    c8 why[128];
    if (!fieldValuesParse(block, &list, why, sizeof(why))) return false;

    const FieldValueInfo *info = fieldValuesFind(&list, name);
    if (!info) return false;
    removeRecord(block, &list, info);
    return true;
}

DAPI b8 fieldValuesSet(u8 *block, const c8 *name, const c8 *type, const void *value, u32 size)
{
    if (!block || !name || !value)
    {
        ERROR("fieldValuesSet: NULL block, name or value");
        return false;
    }
    if (!type) type = "";

    u32 nameLength = (u32)strlen(name);
    u32 typeLength = (u32)strlen(type);
    if (nameLength == 0 || nameLength >= FIELD_VALUE_NAME_MAX)
    {
        ERROR("fieldValuesSet: field name '%.80s' is empty or longer than %u characters",
              name, FIELD_VALUE_NAME_MAX - 1);
        return false;
    }
    if (typeLength >= FIELD_VALUE_TYPE_MAX)
    {
        ERROR("fieldValuesSet: type name '%.80s' of '%s' is longer than %u characters",
              type, name, FIELD_VALUE_TYPE_MAX - 1);
        return false;
    }
    if (size == 0 || size > SCENE_FIELD_VALUES_SIZE)
    {
        ERROR("fieldValuesSet: '%s' has a size of %u bytes (must be 1 to %u)",
              name, size, SCENE_FIELD_VALUES_SIZE);
        return false;
    }
    // The parser refuses names and types that are not printable, so never write one.
    c8 checkName[FIELD_VALUE_NAME_MAX];
    c8 checkType[FIELD_VALUE_TYPE_MAX];
    if (!copyText((const u8 *)name, nameLength, checkName, sizeof(checkName))
        || !copyText((const u8 *)type, typeLength, checkType, sizeof(checkType)))
    {
        ERROR("fieldValuesSet: field name or type of '%.80s' has characters a scene file cannot hold", name);
        return false;
    }

    FieldValueList list;
    c8 why[128];
    if (!fieldValuesParse(block, &list, why, sizeof(why)))
    {
        ERROR("fieldValuesSet: the value block is corrupt (%s); '%s' was not stored", why, name);
        return false;
    }

    // Same name, type and size: overwrite in place, so the bytes only change where the value did.
    const FieldValueInfo *old = fieldValuesFind(&list, name);
    if (old && old->size == size && strcmp(old->type, type) == 0)
    {
        memcpy(block + old->offset, value, size);
        return true;
    }

    // Check the room before changing anything, so a failure leaves the block as it was.
    u32 length = FIELD_VALUE_HEADER_SIZE + nameLength + typeLength + size;
    u32 used   = listEnd(&list);
    if (old) used -= recordLength(old);
    if (length > SCENE_FIELD_VALUES_SIZE - used)
    {
        ERROR("fieldValuesSet: no room for '%s' (%u bytes needed, %u of %u used); "
              "the value was not stored", name, length, used, SCENE_FIELD_VALUES_SIZE);
        return false;
    }

    if (old) removeRecord(block, &list, old);

    u8 *record = block + used;
    record[0] = (u8)nameLength;
    record[1] = (u8)typeLength;
    writeU16(record + 2, size);
    memcpy(record + FIELD_VALUE_HEADER_SIZE, name, nameLength);
    memcpy(record + FIELD_VALUE_HEADER_SIZE + nameLength, type, typeLength);
    memcpy(record + FIELD_VALUE_HEADER_SIZE + nameLength + typeLength, value, size);
    return true;
}

DAPI b8 fieldValuesIsEngineField(const c8 *name)
{
    if (!name) return false;
    for (u32 i = 0; i < ENGINE_FIELD_COUNT; i++)
    {
        if (strcmp(name, ENGINE_FIELDS[i]) == 0) return true;
    }
    return false;
}

static i32 layoutFieldIndex(const StructLayout *layout, const c8 *name)
{
    for (u32 f = 0; f < layout->count; f++)
    {
        if (layout->fields[f].name && strcmp(layout->fields[f].name, name) == 0) return (i32)f;
    }
    return -1;
}

DAPI u32 fieldValuesApplyToRow(const u8 *block, const StructLayout *layout, void **fields,
                               const c8 *const *fieldTypes, u32 row, const c8 *entityName)
{
    if (!entityName) entityName = "?";
    if (!block || !layout || !fields)
    {
        ERROR("fieldValuesApplyToRow: NULL block, layout or fields for '%s'", entityName);
        return 0;
    }

    FieldValueList list;
    c8 why[128];
    if (!fieldValuesParse(block, &list, why, sizeof(why)))
    {
        ERROR("Scene entity '%s': its %s data is corrupt (%s); none of it was applied",
              entityName, layout->name ? layout->name : "archetype", why);
        return 0;
    }

    const c8 *archName = layout->name ? layout->name : "the archetype";
    u32 written = 0;
    for (u32 i = 0; i < list.count; i++)
    {
        const FieldValueInfo *info = &list.items[i];
        if (fieldValuesIsEngineField(info->name))
        {
            WARN("Scene entity '%s': value for engine field '%s' ignored", entityName, info->name);
            continue;
        }
        i32 f = layoutFieldIndex(layout, info->name);
        if (f < 0)
        {
            WARN("Scene entity '%s': %s has no field '%s'; its saved value is kept in the scene "
                 "but not applied", entityName, archName, info->name);
            continue;
        }
        u32 fieldSize = layout->fields[f].size;
        if (fieldSize != info->size)
        {
            WARN("Scene entity '%s': '%s' was saved as %u bytes but the %s field is %u bytes; "
                 "value ignored", entityName, info->name, info->size, archName, fieldSize);
            continue;
        }
        const c8 *fieldType = fieldTypes ? fieldTypes[f] : NULL;
        b8 bothTyped = fieldType && fieldType[0] != '\0' && info->type[0] != '\0';
        if (bothTyped && strcmp(fieldType, info->type) != 0)
        {
            WARN("Scene entity '%s': '%s' was saved as %s but the %s field is %s; value ignored",
                 entityName, info->name, info->type, archName, fieldType);
            continue;
        }
        if (!fields[f])
        {
            ERROR("Scene entity '%s': field '%s' of %s has no storage; value not applied",
                  entityName, info->name, archName);
            continue;
        }
        memcpy((u8 *)fields[f] + (u64)fieldSize * row, block + info->offset, fieldSize);
        written++;
    }
    return written;
}
