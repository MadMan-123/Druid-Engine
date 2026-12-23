#pragma once

// The editor side of undo / redo (undo.h) and the .druidmeta folder
// (druidmeta.h): the hooks editor.cpp and main.cpp call, the Edit menu and
// the "Changes" panel.
//
// How a change is noticed: once per frame, after every panel has drawn,
// changesFrameEnd() compares the scene with the last recorded state. While an
// ImGui widget is held (a drag, a text box being typed in) or a gizmo is being
// dragged, it waits; when the widget is let go the whole edit becomes one
// entry. So no Inspector widget needs its own undo call, and a new widget is
// covered without anyone remembering to hook it.
//
// New Scene and Load Scene clear the history: its snapshots belong to the old
// scene (another file, maybe another capacity), and undoing across a load
// would quietly replace the file that was just opened. Play mode does not
// touch the history: undo is off while the game runs, and the scene put back
// on Stop is taken as the current state without an entry.

#include <druid.h>
#include "undo.h"

extern b8 showChangesPanel;

// Self-test only: treated like a held widget, so a change spread over several
// frames can be checked to become one entry.
extern b8 g_changesSelfTestBusy;

// End of init(): reads .druidmeta (settings, last scene, file list) and starts the history.
void changesProjectOpened(void);

// After New Scene or Load Scene replaced the scene: clears the history.
void changesSceneReplaced(void);

// Unsaved changes. The scene "as saved" is remembered separately from the undo
// history: a snapshot of the scene entities and of the material list (both are
// written into the scene file). It is taken when a scene is loaded or created
// (changesSceneReplaced) and after every successful save (changesMarkSaved).
// Not covered: editor settings, skybox settings, material presets (.drmt files),
// resources on disk.
void changesMarkSaved(void);

// Does the scene differ from the last saved or loaded state? Looks at the live
// scene, so an edit still in progress (a held widget) counts, and undoing back
// to the saved state gives false. While the game runs the live scene is the play
// state, so the answer from before Play is returned. Fails towards "yes" if the
// saved state could not be remembered.
b8 changesHasUnsavedChanges(void);

// Once per frame, after all panels and modals: records changes, handles
// Ctrl+Z / Ctrl+Y, saves changed editor settings.
void changesFrameEnd(void);

// The "Edit" menu, drawn inside the main menu bar.
void changesDrawEditMenu(void);

// The "Changes" panel; does nothing while it is hidden.
void changesDrawPanel(void);

// destroy(): saves the editor settings and frees the history.
void changesShutdown(void);

// One value in .druidmeta/editor.settings (per user, not shared with the game).
// Get returns NULL when the key is not set. Set is saved with the other settings.
const c8 *changesSettingGet(const c8 *key);
void changesSettingSet(const c8 *key, const c8 *value);

// The same actions as Ctrl+Z, Ctrl+Y and clicking an entry in the panel.
// steps < 0 undoes that many changes, steps > 0 redoes. Return false if nothing was done.
b8 changesUndo(void);
b8 changesRedo(void);
b8 changesJump(i32 steps);

// For the self-test: the live scene as the undo code sees it, and the history.
UndoScene changesLiveScene(void);
const UndoHistory *changesHistory(void);
