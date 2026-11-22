#pragma once
#include <druid.h>
#include <stdio.h>

// The editor's one log panel ("Output"). It holds engine, game, editor and
// build lines together, and filters them by where they came from and by level.
//
// Lines arrive through consoleLogSink (set as the engine's log sink in main.cpp)
// and through consoleAddBuildLog (after a project build).

// Allocate / free the line storage. Call once at start and once at exit.
void consoleInit(void);
void consoleShutdown(void);

// The engine's log sink: every INFO / WARN / ERROR ... line lands here.
void consoleLogSink(LogSource source, LogLevel level, const c8 *message);

// Adds the compiler / CMake output of a build, one console line per text line.
// Lines that mention an error or a warning get that level, so the level
// filters work on build output too.
void consoleAddBuildLog(const c8 *buildLog);

// Turns the Build filter on and brings the panel to the front. Called when a
// build starts, so its output is never hidden by the current filters.
void consoleShowBuild(void);

// Draws the "Output" panel.
void consoleDraw(void);

// Writes every stored line (ignoring filters) to an open file, one per line.
void consoleWriteAll(FILE *file);
