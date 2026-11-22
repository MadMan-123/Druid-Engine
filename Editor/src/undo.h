#pragma once

// Scene undo / redo for the editor.
//
// A change is stored as a whole-scene snapshot: every field of every live scene
// entity, plus the selection. The scene is one archetype of a few hundred rows
// at most, so a snapshot is small (about 500 bytes per entity) and restoring one
// is a plain memcpy per field. That is simpler and harder to get wrong than
// recording each edit's old and new value by hand at every widget.
//
// Nothing here knows about ImGui or the editor globals. The caller fills an
// UndoScene (a view of the live scene) and calls these functions; the unit
// test in testbed/src/undo_meta_check.cpp does the same with its own arrays.
//
// The history lives in memory only. It is not saved to disk.

#include <druid.h>

#define UNDO_MAX_ENTRIES 25     // both the undo history and the redo buffer hold this many
#define UNDO_LABEL_SIZE  96

// A copy of the scene at one moment.
typedef struct
{
    u32 entityCount;
    u32 selectedEntity;
    i32 inspectorState;
    u32 fieldCount;      // layout it was taken with, checked before restoring
    u32 rowBytes;        // sum of all field sizes
    u8 *data;            // field 0 rows, then field 1 rows, ... (entityCount rows each); NULL when empty
} UndoSnapshot;

// One step: the scene as it was before a change, and what the change was.
typedef struct
{
    UndoSnapshot before;
    c8 label[UNDO_LABEL_SIZE];
} UndoEntry;

typedef struct
{
    UndoEntry history[UNDO_MAX_ENTRIES];   // [historyCount - 1] is the newest change
    u32 historyCount;
    UndoEntry redo[UNDO_MAX_ENTRIES];      // [redoCount - 1] is the next change Redo puts back
    u32 redoCount;
    UndoSnapshot current;                  // the scene as last recorded; the live scene is compared against it
    b8 started;
} UndoHistory;

// A view of the live scene. Filled by the caller before each call; the undo
// functions read the fields through it and, on undo / redo, write the restored
// entity count and selection back into it for the caller to apply.
typedef struct
{
    const StructLayout *layout;
    void **fields;          // one array per layout field, `capacity` rows each
    u32 capacity;
    u32 entityCount;
    u32 selectedEntity;
    i32 inspectorState;     // InspectorState value; UNDO_INSPECTOR_EMPTY when nothing is selected
} UndoScene;

// Must match InspectorState::EMPTY_VIEW / ENTITY_VIEW in editor.h. Restores use
// them to clamp the selection when the restored scene has fewer entities.
#define UNDO_INSPECTOR_EMPTY  (-1)
#define UNDO_INSPECTOR_ENTITY 0

// Forgets every entry and takes the scene as the new starting point.
// Returns false (with an ERROR) if the snapshot could not be made.
b8 undoReset(UndoHistory *h, const UndoScene *scene);

// Takes the scene as the new current state without recording a change and
// without touching the history. Used after the play-mode restore.
b8 undoRebase(UndoHistory *h, const UndoScene *scene);

// Compares the live scene with the last recorded state. If it differs, records
// one entry (labelled from what changed), clears the redo buffer, and returns
// true. If it is the same, only the remembered selection is updated, so an
// undo puts back the selection from just before the change.
// The first call on a fresh history only starts it (like undoReset).
b8 undoRecordIfChanged(UndoHistory *h, const UndoScene *scene);

// Undo: puts the scene back to the state before the newest change. Writes the
// field data and fills scene->entityCount / selectedEntity / inspectorState.
// Returns false if there is nothing to undo or the snapshot does not fit the
// scene (ERROR logged, scene untouched).
b8 undoStepBack(UndoHistory *h, UndoScene *scene);

// Redo: the opposite of undoStepBack.
b8 undoStepForward(UndoHistory *h, UndoScene *scene);

// Several steps at once, for clicking an entry in the Changes panel: negative
// undoes that many changes, positive redoes that many. Stops at the first step
// that fails and returns false then.
b8 undoJump(UndoHistory *h, UndoScene *scene, i32 steps);

// True if the live scene holds exactly the data of the snapshot (every byte of
// every field, and the same entity count). Used by tests.
b8 undoSceneEquals(const UndoSnapshot *snap, const UndoScene *scene);

// True if the live scene differs from the snapshot in any field the history
// tracks (the same test undoRecordIfChanged uses; ecsSlotID and archetypeHash
// are ignored, names and tags compare as C strings). Also true when the
// snapshot does not fit the scene. Used for the "unsaved changes" check.
b8 undoSceneDiffers(const UndoSnapshot *snap, const UndoScene *scene);

// Makes a snapshot of the scene. Caller frees it with undoSnapshotFree.
b8 undoSnapshotTake(UndoSnapshot *out, const UndoScene *scene);
void undoSnapshotFree(UndoSnapshot *snap);

// Bytes held by all snapshots (history, redo and current).
u64 undoMemoryBytes(const UndoHistory *h);

void undoFree(UndoHistory *h);
