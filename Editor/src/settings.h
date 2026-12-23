#pragma once
#include <druid.h>

// The Settings menu in the top bar, and the Settings window it opens.
//
// Two files hold the values:
//   <project>/project.settings           shared with the built game (window size, fullscreen,
//                                        vsync, pipeline, window title). The engine reads it in
//                                        runtimeCreate (src/systems/runtime.c). Commit this one.
//   <project>/.druidmeta/editor.settings per user: viewport camera, editor vsync, which helper
//                                        drawings are on, which code editor you use.
//
// "Connect to code editor" writes the files a code editor needs for code completion
// in the game project (for VS Code: .vscode/*.json and .clangd).

// Call once after changesProjectOpened(): reads both files and applies them.
void settingsProjectOpened(void);

// Draws the "Settings" menu. Call inside the main menu bar.
void settingsDrawMenu(void);

// Draws the Settings window when it is open. Call every frame with the other panels.
void settingsDrawWindow(void);

// Width / height of the game's window, for the Game tab to copy. 0 = fill the panel.
f32 settingsGameTabAspect(void);

// Call before changesShutdown(): stores the per-user values.
void settingsShutdown(void);
