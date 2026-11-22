#pragma once

// The project's .druidmeta folder: a record of the tracked project files, so the
// editor can say what changed on disk since the user last looked, and the
// editor settings that should survive a restart.
//
// One folder at the project root, not one per directory:
//   <project>/.druidmeta/files.manifest   every tracked file: path, size, modified time, content hash
//   <project>/.druidmeta/editor.settings  key = value lines (camera speed, last scene, unknown keys kept)
//
// Tracked: everything under src/ (code), res/ (assets), scenes/, prefabs/, and
// the settings files: CMakeLists.txt, .clangd and startup_scene.txt in the root,
// plus any *.conf or *.meta file. Skipped at any depth: build/ bin/ deps/
// export/ .cache/ .git/ .druidmeta/, links, *.tmp and __play_snapshot__.drsc.
//
// Nothing here writes outside <project>/.druidmeta/, and every write goes to a
// temporary file that is then renamed over the target, so a crash cannot leave
// a half-written manifest. No ImGui; the unit test drives it directly.

#include <druid.h>
#include <vector>

#define META_DIR_NAME           ".druidmeta"
#define META_MANIFEST_NAME      "files.manifest"
#define META_SETTINGS_NAME      "editor.settings"
#define META_PATH_SIZE          512
#define META_SETTING_KEY_SIZE   64
#define META_SETTING_VALUE_SIZE 512

typedef enum
{
    META_KIND_CODE = 0,
    META_KIND_ASSET,
    META_KIND_SCENE,
    META_KIND_PREFAB,
    META_KIND_SETTINGS,
    META_KIND_COUNT,
    META_KIND_NONE = META_KIND_COUNT   // not a tracked file
} MetaFileKind;

typedef struct
{
    c8  path[META_PATH_SIZE];   // relative to the project root, '/' separators
    u64 size;                   // bytes
    u64 mtime;                  // file system ticks (100 ns on Windows); only ever compared for equality
    u64 hash;                   // FNV-1a 64 of the content, valid when hashKnown
    b8  hashKnown;
} MetaFile;

typedef enum
{
    META_ADDED = 0,
    META_MODIFIED,
    META_REMOVED
} MetaChangeType;

typedef struct
{
    c8 path[META_PATH_SIZE];
    MetaChangeType type;
    MetaFileKind kind;
} MetaChange;

typedef enum
{
    META_MANIFEST_OK = 0,
    META_MANIFEST_MISSING,   // no manifest yet (first run)
    META_MANIFEST_BAD        // unreadable or wrong header; ERROR logged
} MetaManifestStatus;

// Everything the Changes panel shows about the project files.
typedef struct
{
    c8 root[META_PATH_SIZE];
    std::vector<MetaFile> seen;        // as recorded in the manifest
    std::vector<MetaChange> changes;   // disk compared with `seen`, sorted by path
    MetaManifestStatus status;
    b8 open;                           // a project root is set
} MetaProject;

// --- paths ---

// True if a relative path from the manifest is safe to join to the project
// root: no '..' or '.' parts, no drive or leading slash, no backslash, no
// control characters, not too long.
b8 metaPathIsSafe(const c8 *relPath);

// Which kind of tracked file a relative path is, or META_KIND_NONE.
MetaFileKind metaKindOfPath(const c8 *relPath);
const c8 *metaKindName(MetaFileKind kind);

// --- files ---

// Lists the tracked files on disk, sorted by path. Hashes are not computed.
b8 metaScanDisk(const c8 *root, std::vector<MetaFile> *out);

// Reads the manifest, sorted by path. A bad line is reported and skipped.
MetaManifestStatus metaLoadManifest(const c8 *root, std::vector<MetaFile> *out);

// Writes the manifest (temp file + rename). Computes any hash not yet known.
b8 metaWriteManifest(const c8 *root, std::vector<MetaFile> *files);

// Compares disk with the manifest. Same size and time: unchanged. Otherwise the
// content hash decides, so a file that was only touched is not reported.
void metaCompare(const c8 *root, const std::vector<MetaFile> &seen, std::vector<MetaFile> *disk,
                 std::vector<MetaChange> *out);

// Project open: reads the manifest and compares. With no manifest it creates
// one quietly and reports nothing changed. Returns false on an I/O error.
b8 metaOpenProject(MetaProject *project, const c8 *root);

// Compares disk with the manifest again.
b8 metaRescan(MetaProject *project);

// Rewrites the manifest to what is on disk now; the change list becomes empty.
b8 metaMarkAllSeen(MetaProject *project);

// --- editor settings ---

typedef struct
{
    c8 key[META_SETTING_KEY_SIZE];
    c8 value[META_SETTING_VALUE_SIZE];
} MetaSetting;

typedef struct
{
    std::vector<MetaSetting> items;   // file order; unknown keys are kept and written back
} MetaSettings;

// A missing file gives empty settings and returns true. Lines that do not
// parse are reported and dropped.
b8 metaSettingsLoad(const c8 *root, MetaSettings *out);
b8 metaSettingsSave(const c8 *root, const MetaSettings *settings);

// NULL if the key is not set.
const c8 *metaSettingsGet(const MetaSettings *settings, const c8 *key);

// Returns false (ERROR) if the key or value cannot be stored (bad characters, too long).
b8 metaSettingsSet(MetaSettings *settings, const c8 *key, const c8 *value);
