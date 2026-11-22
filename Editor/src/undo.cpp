#include "undo.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

// Fields that are not the user's edits, so a difference in them alone is not a
// change worth an undo step. They are still saved in every snapshot and put
// back on undo, so nothing is lost.
//  - ecsSlotID: runtime slot of the entity while the game runs.
//  - archetypeHash: derived from archetypeID (syncSceneArchetypeHashesFromIDs);
//    archetypeID itself is compared.
static const c8 *UNTRACKED_FIELDS[] = { "ecsSlotID", "archetypeHash" };

// Text fields: compared as C strings, because a text box can leave old
// characters after the terminator, and those must not count as a change.
static const c8 *TEXT_FIELDS[] = { "name", "tag" };

static const u32 NO_FIELD = (u32)-1;
static const u32 LABEL_NAME_CHARS = 40;   // longest entity name shown in a label

static b8 nameInList(const c8 *name, const c8 *const *list, u32 count)
{
    if (!name) return false;
    for (u32 i = 0; i < count; i++)
    {
        if (strcmp(name, list[i]) == 0) return true;
    }
    return false;
}

static b8 fieldIsTracked(const StructLayout *layout, u32 f)
{
    u32 count = (u32)(sizeof(UNTRACKED_FIELDS) / sizeof(UNTRACKED_FIELDS[0]));
    return !nameInList(layout->fields[f].name, UNTRACKED_FIELDS, count);
}

static b8 fieldIsText(const StructLayout *layout, u32 f)
{
    u32 count = (u32)(sizeof(TEXT_FIELDS) / sizeof(TEXT_FIELDS[0]));
    return nameInList(layout->fields[f].name, TEXT_FIELDS, count);
}

static u32 findField(const StructLayout *layout, const c8 *name)
{
    for (u32 f = 0; f < layout->count; f++)
    {
        if (layout->fields[f].name && strcmp(layout->fields[f].name, name) == 0) return f;
    }
    return NO_FIELD;
}

static u32 layoutRowBytes(const StructLayout *layout)
{
    u32 total = 0;
    for (u32 f = 0; f < layout->count; f++) total += layout->fields[f].size;
    return total;
}

// Where field f's rows start inside a snapshot's data block.
static u64 snapshotFieldOffset(const StructLayout *layout, u32 entityCount, u32 f)
{
    u64 offset = 0;
    for (u32 k = 0; k < f; k++) offset += (u64)layout->fields[k].size * entityCount;
    return offset;
}

static const u8 *snapshotRow(const UndoSnapshot *snap, const StructLayout *layout, u32 f, u32 row)
{
    return snap->data + snapshotFieldOffset(layout, snap->entityCount, f) + (u64)layout->fields[f].size * row;
}

static const u8 *sceneRow(const UndoScene *scene, u32 f, u32 row)
{
    return (const u8 *)scene->fields[f] + (u64)scene->layout->fields[f].size * row;
}

static b8 bytesDiffer(const StructLayout *layout, u32 f, const u8 *a, const u8 *b)
{
    u32 size = layout->fields[f].size;
    if (fieldIsText(layout, f)) return strncmp((const c8 *)a, (const c8 *)b, size) != 0;
    return memcmp(a, b, size) != 0;
}

// Does any tracked field of one row differ? Both sides must have that row.
static b8 rowDiffers(const UndoSnapshot *snap, const UndoScene *scene, u32 row, u32 *outField)
{
    const StructLayout *layout = scene->layout;
    for (u32 f = 0; f < layout->count; f++)
    {
        if (!fieldIsTracked(layout, f)) continue;
        if (bytesDiffer(layout, f, snapshotRow(snap, layout, f, row), sceneRow(scene, f, row)))
        {
            if (outField) *outField = f;
            return true;
        }
    }
    return false;
}

// Same layout as when the snapshot was taken? (A loaded scene with another
// layout clears the history, so a mismatch here is a bug, not user error.)
static b8 snapshotFitsScene(const UndoSnapshot *snap, const UndoScene *scene)
{
    if (snap->fieldCount != scene->layout->count) return false;
    if (snap->rowBytes != layoutRowBytes(scene->layout)) return false;
    if (snap->entityCount > scene->capacity) return false;
    return true;
}

static b8 sceneDiffersFrom(const UndoSnapshot *snap, const UndoScene *scene)
{
    if (!snapshotFitsScene(snap, scene)) return true;
    if (snap->entityCount != scene->entityCount) return true;

    const StructLayout *layout = scene->layout;
    for (u32 f = 0; f < layout->count; f++)
    {
        if (!fieldIsTracked(layout, f)) continue;
        u32 size = layout->fields[f].size;
        const u8 *saved = snapshotRow(snap, layout, f, 0);
        const u8 *live  = sceneRow(scene, f, 0);
        if (!fieldIsText(layout, f))
        {
            if (memcmp(saved, live, (size_t)size * scene->entityCount) != 0) return true;
            continue;
        }
        for (u32 row = 0; row < scene->entityCount; row++)
        {
            if (strncmp((const c8 *)saved + (u64)size * row, (const c8 *)live + (u64)size * row, size) != 0)
                return true;
        }
    }
    return false;
}

void undoSnapshotFree(UndoSnapshot *snap)
{
    free(snap->data);
    memset(snap, 0, sizeof(*snap));
}

b8 undoSnapshotTake(UndoSnapshot *out, const UndoScene *scene)
{
    memset(out, 0, sizeof(*out));
    if (!scene->layout || !scene->fields)
    {
        ERROR("undo: no scene to take a snapshot of");
        return false;
    }

    const StructLayout *layout = scene->layout;
    out->entityCount    = scene->entityCount;
    out->selectedEntity = scene->selectedEntity;
    out->inspectorState = scene->inspectorState;
    out->fieldCount     = layout->count;
    out->rowBytes       = layoutRowBytes(layout);

    u64 total = (u64)out->rowBytes * scene->entityCount;
    if (total == 0) return true;   // empty scene: nothing to copy

    out->data = (u8 *)malloc((size_t)total);
    if (!out->data)
    {
        ERROR("undo: out of memory for a %llu byte snapshot", (unsigned long long)total);
        return false;
    }

    u8 *dst = out->data;
    for (u32 f = 0; f < layout->count; f++)
    {
        u64 bytes = (u64)layout->fields[f].size * scene->entityCount;
        memcpy(dst, scene->fields[f], (size_t)bytes);
        dst += bytes;
    }
    return true;
}

b8 undoSceneEquals(const UndoSnapshot *snap, const UndoScene *scene)
{
    if (!snapshotFitsScene(snap, scene)) return false;
    if (snap->entityCount != scene->entityCount) return false;

    const StructLayout *layout = scene->layout;
    for (u32 f = 0; f < layout->count; f++)
    {
        u64 bytes = (u64)layout->fields[f].size * scene->entityCount;
        if (bytes == 0) continue;
        if (memcmp(snapshotRow(snap, layout, f, 0), scene->fields[f], (size_t)bytes) != 0) return false;
    }
    return true;
}

// Writes a snapshot into the live scene. Checked first, so a bad snapshot
// leaves the scene untouched.
static b8 snapshotRestore(const UndoSnapshot *snap, UndoScene *scene)
{
    if (!snapshotFitsScene(snap, scene))
    {
        ERROR("undo: snapshot does not fit the scene (fields %u/%u, row bytes %u/%u, entities %u, capacity %u)",
              snap->fieldCount, scene->layout->count, snap->rowBytes, layoutRowBytes(scene->layout),
              snap->entityCount, scene->capacity);
        return false;
    }

    const StructLayout *layout = scene->layout;
    const u8 *src = snap->data;
    for (u32 f = 0; f < layout->count; f++)
    {
        u64 bytes = (u64)layout->fields[f].size * snap->entityCount;
        if (bytes > 0) memcpy(scene->fields[f], src, (size_t)bytes);
        src += bytes;
    }

    scene->entityCount    = snap->entityCount;
    scene->selectedEntity = snap->selectedEntity;
    scene->inspectorState = snap->inspectorState;

    // The selection must point at an entity that exists in the restored scene.
    if (scene->inspectorState == UNDO_INSPECTOR_ENTITY)
    {
        if (scene->entityCount == 0)
        {
            scene->inspectorState = UNDO_INSPECTOR_EMPTY;
            scene->selectedEntity = 0;
        }
        else if (scene->selectedEntity >= scene->entityCount)
        {
            scene->selectedEntity = scene->entityCount - 1;
        }
    }
    return true;
}

// Entity name for a label, from a snapshot or the live scene.
static void entityNameFromSnapshot(const UndoSnapshot *snap, const StructLayout *layout, u32 row, c8 *out, u32 outSize)
{
    u32 nameField = findField(layout, "name");
    if (nameField == NO_FIELD || row >= snap->entityCount)
    {
        snprintf(out, outSize, "entity %u", row);
        return;
    }
    const c8 *name = (const c8 *)snapshotRow(snap, layout, nameField, row);
    u32 maxChars = layout->fields[nameField].size;
    if (maxChars > LABEL_NAME_CHARS) maxChars = LABEL_NAME_CHARS;
    snprintf(out, outSize, "%.*s", (int)maxChars, name);
    if (out[0] == '\0') snprintf(out, outSize, "entity %u", row);
}

static void entityNameFromScene(const UndoScene *scene, u32 row, c8 *out, u32 outSize)
{
    u32 nameField = findField(scene->layout, "name");
    if (nameField == NO_FIELD || row >= scene->entityCount)
    {
        snprintf(out, outSize, "entity %u", row);
        return;
    }
    const c8 *name = (const c8 *)sceneRow(scene, nameField, row);
    u32 maxChars = scene->layout->fields[nameField].size;
    if (maxChars > LABEL_NAME_CHARS) maxChars = LABEL_NAME_CHARS;
    snprintf(out, outSize, "%.*s", (int)maxChars, name);
    if (out[0] == '\0') snprintf(out, outSize, "entity %u", row);
}

// What a change to this field is called in a label. (A name change has its own
// label, "Rename <old> to <new>", in describeChange.)
static const c8 *verbForField(const c8 *fieldName)
{
    if (!fieldName)                         return "Edit";
    if (strcmp(fieldName, "position") == 0) return "Move";
    if (strcmp(fieldName, "rotation") == 0) return "Rotate";
    if (strcmp(fieldName, "scale") == 0)    return "Scale";
    if (strcmp(fieldName, "isActive") == 0) return "Toggle active on";
    if (strcmp(fieldName, SCENE_FIELD_VALUES_NAME) == 0) return "Edit data of";
    return NULL;   // no short verb: the label names the field
}

// A short description of the change from `before` to the live scene, such as
// "Move Player 1", "Add Box 2" or "Delete Floor 0".
static void describeChange(const UndoSnapshot *before, const UndoScene *scene, c8 *out, u32 outSize)
{
    const StructLayout *layout = scene->layout;
    c8 name[LABEL_NAME_CHARS + 16];

    if (!snapshotFitsScene(before, scene))
    {
        snprintf(out, outSize, "Change scene");
        return;
    }

    if (scene->entityCount > before->entityCount)
    {
        u32 added = scene->entityCount - before->entityCount;
        if (added == 1)
        {
            entityNameFromScene(scene, scene->entityCount - 1, name, sizeof(name));
            snprintf(out, outSize, "Add %s", name);
            return;
        }
        snprintf(out, outSize, "Add %u entities", added);
        return;
    }

    if (scene->entityCount < before->entityCount)
    {
        u32 removed = before->entityCount - scene->entityCount;
        if (removed > 1)
        {
            snprintf(out, outSize, "Delete %u entities", removed);
            return;
        }
        // Deleting moves the last entity into the freed slot, so the deleted one
        // is the first row that no longer matches (or the old last row).
        u32 deleted = scene->entityCount;
        for (u32 row = 0; row < scene->entityCount; row++)
        {
            if (rowDiffers(before, scene, row, NULL))
            {
                deleted = row;
                break;
            }
        }
        entityNameFromSnapshot(before, layout, deleted, name, sizeof(name));
        snprintf(out, outSize, "Delete %s", name);
        return;
    }

    // Same count: name the first entity and field that changed.
    u32 firstRow = NO_FIELD;
    u32 firstField = NO_FIELD;
    u32 changedRows = 0;
    for (u32 row = 0; row < scene->entityCount; row++)
    {
        u32 field = NO_FIELD;
        if (!rowDiffers(before, scene, row, &field)) continue;
        changedRows++;
        if (firstRow == NO_FIELD)
        {
            firstRow = row;
            firstField = field;
        }
    }
    if (firstRow == NO_FIELD)
    {
        snprintf(out, outSize, "Change scene");
        return;
    }

    entityNameFromScene(scene, firstRow, name, sizeof(name));
    const c8 *fieldName = layout->fields[firstField].name;
    const c8 *verb = verbForField(fieldName);
    c8 more[32] = "";
    if (changedRows > 1) snprintf(more, sizeof(more), " (+%u more)", changedRows - 1);

    if (fieldName && strcmp(fieldName, "name") == 0)
    {
        c8 oldName[LABEL_NAME_CHARS + 16];
        entityNameFromSnapshot(before, layout, firstRow, oldName, sizeof(oldName));
        snprintf(out, outSize, "Rename %s to %s%s", oldName, name, more);
    }
    else if (verb)
        snprintf(out, outSize, "%s %s%s", verb, name, more);
    else
        snprintf(out, outSize, "Edit %s of %s%s", fieldName ? fieldName : "?", name, more);
}

// Adds an entry on top of a stack, dropping the oldest one when it is full.
// Takes ownership of entry->before.
static void stackPush(UndoEntry *stack, u32 *count, const UndoEntry *entry)
{
    if (*count == UNDO_MAX_ENTRIES)
    {
        undoSnapshotFree(&stack[0].before);
        memmove(&stack[0], &stack[1], sizeof(UndoEntry) * (UNDO_MAX_ENTRIES - 1));
        *count = UNDO_MAX_ENTRIES - 1;
    }
    stack[*count] = *entry;
    (*count)++;
}

static void stackClear(UndoEntry *stack, u32 *count)
{
    for (u32 i = 0; i < *count; i++) undoSnapshotFree(&stack[i].before);
    *count = 0;
}

void undoFree(UndoHistory *h)
{
    stackClear(h->history, &h->historyCount);
    stackClear(h->redo, &h->redoCount);
    undoSnapshotFree(&h->current);
    h->started = false;
}

b8 undoReset(UndoHistory *h, const UndoScene *scene)
{
    undoFree(h);
    if (!undoSnapshotTake(&h->current, scene)) return false;
    h->started = true;
    return true;
}

b8 undoRebase(UndoHistory *h, const UndoScene *scene)
{
    UndoSnapshot fresh;
    if (!undoSnapshotTake(&fresh, scene)) return false;
    undoSnapshotFree(&h->current);
    h->current = fresh;
    h->started = true;
    return true;
}

b8 undoRecordIfChanged(UndoHistory *h, const UndoScene *scene)
{
    if (!h->started)
    {
        undoReset(h, scene);
        return false;
    }

    // A scene with another layout or a smaller capacity cannot take the old
    // snapshots back. Loading or creating a scene resets the history before
    // this can happen, so say so loudly if it ever does.
    if (!snapshotFitsScene(&h->current, scene))
    {
        WARN("undo: the scene layout changed, so the undo history was cleared");
        undoReset(h, scene);
        return false;
    }

    if (!sceneDiffersFrom(&h->current, scene))
    {
        // No change. Remember the selection, so an undo of the next change puts
        // back the selection from just before it.
        h->current.selectedEntity = scene->selectedEntity;
        h->current.inspectorState = scene->inspectorState;
        return false;
    }

    UndoSnapshot after;
    if (!undoSnapshotTake(&after, scene)) return false;   // ERROR already logged; try again next call

    UndoEntry entry;
    memset(&entry, 0, sizeof(entry));
    describeChange(&h->current, scene, entry.label, sizeof(entry.label));
    entry.before = h->current;

    stackPush(h->history, &h->historyCount, &entry);
    stackClear(h->redo, &h->redoCount);
    h->current = after;
    return true;
}

// Moves one step from `from` to `to`: the scene goes back to the top entry of
// `from`, and the state it leaves is pushed on `to` under the same label.
static b8 stepBetween(UndoHistory *h, UndoEntry *from, u32 *fromCount, UndoEntry *to, u32 *toCount, UndoScene *scene)
{
    if (*fromCount == 0) return false;

    UndoEntry *top = &from[*fromCount - 1];
    if (!snapshotRestore(&top->before, scene)) return false;

    UndoEntry leaving;
    memset(&leaving, 0, sizeof(leaving));
    memcpy(leaving.label, top->label, sizeof(leaving.label));
    leaving.before = h->current;

    h->current = top->before;
    // Keep the clamped selection, so the next comparison sees what the scene shows.
    h->current.selectedEntity = scene->selectedEntity;
    h->current.inspectorState = scene->inspectorState;
    memset(top, 0, sizeof(*top));
    (*fromCount)--;

    stackPush(to, toCount, &leaving);
    return true;
}

b8 undoStepBack(UndoHistory *h, UndoScene *scene)
{
    return stepBetween(h, h->history, &h->historyCount, h->redo, &h->redoCount, scene);
}

b8 undoStepForward(UndoHistory *h, UndoScene *scene)
{
    return stepBetween(h, h->redo, &h->redoCount, h->history, &h->historyCount, scene);
}

b8 undoJump(UndoHistory *h, UndoScene *scene, i32 steps)
{
    while (steps < 0)
    {
        if (!undoStepBack(h, scene)) return false;
        steps++;
    }
    while (steps > 0)
    {
        if (!undoStepForward(h, scene)) return false;
        steps--;
    }
    return true;
}

u64 undoMemoryBytes(const UndoHistory *h)
{
    u64 total = (u64)h->current.rowBytes * h->current.entityCount;
    for (u32 i = 0; i < h->historyCount; i++)
        total += (u64)h->history[i].before.rowBytes * h->history[i].before.entityCount;
    for (u32 i = 0; i < h->redoCount; i++)
        total += (u64)h->redo[i].before.rowBytes * h->redo[i].before.entityCount;
    return total;
}
