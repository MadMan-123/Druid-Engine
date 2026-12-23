#include "druidmeta.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
// For the file time in 100 ns steps: std::filesystem in this toolchain only
// gives whole seconds, and two saves in one second must not look the same.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX   // libstdc++ already sets it; other compilers may not
#endif
#define NOGDI   // wingdi.h defines ERROR, which would hide the engine's ERROR macro
#include <windows.h>
#endif

namespace fs = std::filesystem;

// First line of each file. Bump the number when the format changes.
static const c8 *MANIFEST_HEADER = "druidmeta-files 1";
static const c8 *SETTINGS_HEADER = "druidmeta-settings 1";
static const c8 *TEMP_SUFFIX     = ".tmp";

static const c8 *TRACKED_FOLDERS[]     = { "src", "res", "scenes", "prefabs" };
static const MetaFileKind FOLDER_KINDS[] = { META_KIND_CODE, META_KIND_ASSET, META_KIND_SCENE, META_KIND_PREFAB };
static const c8 *SKIPPED_FOLDERS[]     = { "build", "bin", "deps", "export", ".cache", ".git", META_DIR_NAME };
static const c8 *ROOT_SETTINGS_FILES[] = { "CMakeLists.txt", ".clangd", "startup_scene.txt", "project.settings" };
static const c8 *SKIPPED_FILES[]       = { "__play_snapshot__.drsc" };
static const c8 *SETTINGS_EXTENSIONS[] = { ".conf", ".meta" };

#define COUNT_OF(array) ((u32)(sizeof(array) / sizeof((array)[0])))

static const u32 LINE_BUFFER_SIZE = 2048;          // longer manifest lines are rejected
static const u32 HASH_BUFFER_SIZE = 64 * 1024;
static const u64 FNV_OFFSET_BASIS = 1469598103934665603ull;
static const u64 FNV_PRIME        = 1099511628211ull;
static const u32 HASH_HEX_DIGITS  = 16;

//---------------------------------------------------------------------------------------------------------------------
// Small helpers

static b8 nameInList(const c8 *name, const c8 *const *list, u32 count)
{
    for (u32 i = 0; i < count; i++)
    {
        if (strcmp(name, list[i]) == 0) return true;
    }
    return false;
}

static b8 endsWith(const c8 *text, const c8 *suffix)
{
    size_t textLen = strlen(text);
    size_t suffixLen = strlen(suffix);
    if (suffixLen > textLen) return false;
    return strcmp(text + textLen - suffixLen, suffix) == 0;
}

static b8 hasSettingsExtension(const c8 *path)
{
    for (u32 i = 0; i < COUNT_OF(SETTINGS_EXTENSIONS); i++)
    {
        if (endsWith(path, SETTINGS_EXTENSIONS[i])) return true;
    }
    return false;
}

// Removes a trailing "\n" or "\r\n".
static void stripLineEnd(c8 *line)
{
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
    {
        line[len - 1] = '\0';
        len--;
    }
}

static c8 *trimSpaces(c8 *text)
{
    while (*text == ' ' || *text == '\t') text++;
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\t'))
    {
        text[len - 1] = '\0';
        len--;
    }
    return text;
}

// Parses a whole decimal number; false if anything else is in the text.
static b8 parseU64(const c8 *text, u64 *out)
{
    if (text[0] < '0' || text[0] > '9') return false;
    c8 *end = NULL;
    unsigned long long value = strtoull(text, &end, 10);
    if (*end != '\0') return false;
    *out = (u64)value;
    return true;
}

static b8 parseHash(const c8 *text, u64 *out)
{
    if (strlen(text) != HASH_HEX_DIGITS) return false;
    for (u32 i = 0; i < HASH_HEX_DIGITS; i++)
    {
        c8 c = text[i];
        b8 isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!isHex) return false;
    }
    *out = (u64)strtoull(text, NULL, 16);
    return true;
}

static b8 metaFileLess(const MetaFile &a, const MetaFile &b)
{
    return strcmp(a.path, b.path) < 0;
}

//---------------------------------------------------------------------------------------------------------------------
// Paths

b8 metaPathIsSafe(const c8 *relPath)
{
    if (!relPath || relPath[0] == '\0') return false;
    if (strlen(relPath) >= META_PATH_SIZE) return false;
    if (relPath[0] == '/') return false;

    for (const c8 *p = relPath; *p != '\0'; p++)
    {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7f) return false;   // tabs, newlines and other control characters
        if (c == '\\' || c == ':') return false;   // other separators and drive letters
    }

    // Every part between slashes must be a real name: not empty, not "." or "..".
    const c8 *part = relPath;
    while (true)
    {
        const c8 *slash = strchr(part, '/');
        size_t len = slash ? (size_t)(slash - part) : strlen(part);
        if (len == 0) return false;
        if (len == 1 && part[0] == '.') return false;
        if (len == 2 && part[0] == '.' && part[1] == '.') return false;
        if (!slash) break;
        part = slash + 1;
    }
    return true;
}

MetaFileKind metaKindOfPath(const c8 *relPath)
{
    if (hasSettingsExtension(relPath)) return META_KIND_SETTINGS;

    const c8 *slash = strchr(relPath, '/');
    if (!slash)
    {
        if (nameInList(relPath, ROOT_SETTINGS_FILES, COUNT_OF(ROOT_SETTINGS_FILES))) return META_KIND_SETTINGS;
        return META_KIND_NONE;
    }

    size_t folderLen = (size_t)(slash - relPath);
    for (u32 i = 0; i < COUNT_OF(TRACKED_FOLDERS); i++)
    {
        if (strlen(TRACKED_FOLDERS[i]) == folderLen && strncmp(relPath, TRACKED_FOLDERS[i], folderLen) == 0)
            return FOLDER_KINDS[i];
    }
    return META_KIND_NONE;
}

const c8 *metaKindName(MetaFileKind kind)
{
    switch (kind)
    {
    case META_KIND_CODE:     return "Code";
    case META_KIND_ASSET:    return "Assets";
    case META_KIND_SCENE:    return "Scenes";
    case META_KIND_PREFAB:   return "Prefabs";
    case META_KIND_SETTINGS: return "Settings";
    default:                 return "Other";
    }
}

static void metaFilePath(const c8 *root, const c8 *fileName, c8 *out, u32 outSize)
{
    snprintf(out, outSize, "%s/%s/%s", root, META_DIR_NAME, fileName);
}

static b8 ensureMetaDir(const c8 *root)
{
    c8 dir[META_PATH_SIZE + 32];
    snprintf(dir, sizeof(dir), "%s/%s", root, META_DIR_NAME);
    std::error_code ec;
    fs::create_directory(fs::path(dir), ec);
    if (ec)
    {
        ERROR("druidmeta: cannot create folder %s: %s", dir, ec.message().c_str());
        return false;
    }
    return true;
}

// Writes `text` to <root>/.druidmeta/<fileName> through a temporary file, so the
// target is either the old file or the complete new one.
static b8 writeMetaFileAtomic(const c8 *root, const c8 *fileName, const std::string &text)
{
    if (!ensureMetaDir(root)) return false;

    c8 target[META_PATH_SIZE + 64];
    c8 temp[META_PATH_SIZE + 72];
    metaFilePath(root, fileName, target, sizeof(target));
    snprintf(temp, sizeof(temp), "%s%s", target, TEMP_SUFFIX);

    FILE *f = fopen(temp, "wb");
    if (!f)
    {
        ERROR("druidmeta: cannot open %s for writing", temp);
        return false;
    }
    size_t written = fwrite(text.data(), 1, text.size(), f);
    b8 flushed = (fflush(f) == 0);
    b8 closed  = (fclose(f) == 0);
    if (written != text.size() || !flushed || !closed)
    {
        ERROR("druidmeta: writing %s failed (%zu of %zu bytes)", temp, written, text.size());
        remove(temp);   // our own temporary file; the target is untouched
        return false;
    }

    std::error_code ec;
    fs::rename(fs::path(temp), fs::path(target), ec);
    if (ec)
    {
        ERROR("druidmeta: cannot replace %s: %s", target, ec.message().c_str());
        remove(temp);
        return false;
    }
    return true;
}

//---------------------------------------------------------------------------------------------------------------------
// Disk scan

// Last write time as a plain number, only ever compared for equality.
static b8 fileModifiedTicks(const fs::path &fullPath, u64 *out)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(fullPath.c_str(), GetFileExInfoStandard, &data)) return false;
    *out = ((u64)data.ftLastWriteTime.dwHighDateTime << 32) | (u64)data.ftLastWriteTime.dwLowDateTime;
    return true;
#else
    std::error_code ec;
    fs::file_time_type modified = fs::last_write_time(fullPath, ec);
    if (ec) return false;
    *out = (u64)modified.time_since_epoch().count();
    return true;
#endif
}

static b8 addDiskFile(const fs::path &fullPath, const std::string &relPath, std::vector<MetaFile> *out)
{
    if (!metaPathIsSafe(relPath.c_str()) || metaKindOfPath(relPath.c_str()) == META_KIND_NONE)
    {
        WARN("druidmeta: file name cannot be tracked, skipped: %s", relPath.c_str());
        return true;
    }

    std::error_code ec;
    u64 size = (u64)fs::file_size(fullPath, ec);
    if (ec)
    {
        ERROR("druidmeta: cannot read the size of %s: %s", relPath.c_str(), ec.message().c_str());
        return false;
    }
    u64 mtime = 0;
    if (!fileModifiedTicks(fullPath, &mtime))
    {
        ERROR("druidmeta: cannot read the modified time of %s", relPath.c_str());
        return false;
    }

    MetaFile file;
    memset(&file, 0, sizeof(file));
    snprintf(file.path, sizeof(file.path), "%s", relPath.c_str());
    file.size  = size;
    file.mtime = mtime;
    out->push_back(file);
    return true;
}

// Every tracked file under one top-level folder. A missing folder is normal.
static b8 scanFolder(const fs::path &rootPath, const c8 *folder, std::vector<MetaFile> *out)
{
    fs::path dir = rootPath / folder;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return true;
    if (fs::is_symlink(dir, ec))
    {
        WARN("druidmeta: %s is a link, not followed", folder);
        return true;
    }

    // directory_options::none: links to folders are listed but never entered.
    // ponytail: Windows junctions may not count as links here; a junction inside
    // a tracked folder would be walked. Check with GetFileAttributes if that matters.
    fs::recursive_directory_iterator it(dir, fs::directory_options::none, ec);
    if (ec)
    {
        ERROR("druidmeta: cannot list %s: %s", dir.u8string().c_str(), ec.message().c_str());
        return false;
    }

    b8 ok = true;
    fs::recursive_directory_iterator end;
    while (it != end)
    {
        const fs::directory_entry &entry = *it;
        std::string name = entry.path().filename().u8string();

        if (entry.is_symlink(ec))
        {
            WARN("druidmeta: link not followed: %s", entry.path().lexically_relative(rootPath).generic_u8string().c_str());
        }
        else if (entry.is_directory(ec))
        {
            if (nameInList(name.c_str(), SKIPPED_FOLDERS, COUNT_OF(SKIPPED_FOLDERS)))
                it.disable_recursion_pending();
        }
        else if (entry.is_regular_file(ec))
        {
            b8 skipped = nameInList(name.c_str(), SKIPPED_FILES, COUNT_OF(SKIPPED_FILES))
                      || endsWith(name.c_str(), TEMP_SUFFIX);
            if (!skipped)
            {
                std::string relPath = entry.path().lexically_relative(rootPath).generic_u8string();
                if (!addDiskFile(entry.path(), relPath, out)) ok = false;
            }
        }

        it.increment(ec);
        if (ec)
        {
            ERROR("druidmeta: listing %s stopped: %s", dir.u8string().c_str(), ec.message().c_str());
            return false;
        }
    }
    return ok;
}

// Settings files directly in the project root.
static b8 scanRootFiles(const fs::path &rootPath, std::vector<MetaFile> *out)
{
    std::error_code ec;
    fs::directory_iterator it(rootPath, ec);
    if (ec)
    {
        ERROR("druidmeta: cannot list project root %s: %s", rootPath.u8string().c_str(), ec.message().c_str());
        return false;
    }

    b8 ok = true;
    fs::directory_iterator end;
    while (it != end)
    {
        const fs::directory_entry &entry = *it;
        if (!entry.is_symlink(ec) && entry.is_regular_file(ec))
        {
            std::string name = entry.path().filename().u8string();
            if (metaKindOfPath(name.c_str()) == META_KIND_SETTINGS)
            {
                if (!addDiskFile(entry.path(), name, out)) ok = false;
            }
        }
        it.increment(ec);
        if (ec)
        {
            ERROR("druidmeta: listing project root stopped: %s", ec.message().c_str());
            return false;
        }
    }
    return ok;
}

b8 metaScanDisk(const c8 *root, std::vector<MetaFile> *out)
{
    out->clear();
    // ponytail: the root is the editor's narrow (ANSI) path; a project folder
    // with non-ASCII characters in its own name may not open. File names inside
    // it are handled as UTF-8.
    fs::path rootPath(root);
    b8 ok = true;
    try
    {
        if (!scanRootFiles(rootPath, out)) ok = false;
        for (u32 i = 0; i < COUNT_OF(TRACKED_FOLDERS); i++)
        {
            if (!scanFolder(rootPath, TRACKED_FOLDERS[i], out)) ok = false;
        }
    }
    catch (const std::exception &e)
    {
        ERROR("druidmeta: scanning %s failed: %s", root, e.what());
        ok = false;
    }
    std::sort(out->begin(), out->end(), metaFileLess);
    return ok;
}

//---------------------------------------------------------------------------------------------------------------------
// Hashing

// FNV-1a 64 of the file's bytes. Not a security hash; it only has to notice edits.
static b8 hashFile(const c8 *root, const c8 *relPath, u64 *outHash)
{
    fs::path fullPath = fs::path(root) / fs::u8path(relPath);
    std::ifstream in(fullPath, std::ios::binary);
    if (!in)
    {
        ERROR("druidmeta: cannot open %s to hash it", relPath);
        return false;
    }

    std::vector<c8> buffer(HASH_BUFFER_SIZE);
    u64 hash = FNV_OFFSET_BASIS;
    while (in)
    {
        in.read(buffer.data(), (std::streamsize)buffer.size());
        std::streamsize got = in.gcount();
        for (std::streamsize i = 0; i < got; i++)
        {
            hash ^= (u8)buffer[(size_t)i];
            hash *= FNV_PRIME;
        }
    }
    if (in.bad())
    {
        ERROR("druidmeta: reading %s failed", relPath);
        return false;
    }
    *outHash = hash;
    return true;
}

//---------------------------------------------------------------------------------------------------------------------
// Manifest

// Splits one manifest line into its four tab-separated columns, in place.
static b8 splitManifestLine(c8 *line, c8 *columns[4])
{
    c8 *cursor = line;
    for (u32 i = 0; i < 4; i++)
    {
        columns[i] = cursor;
        c8 *tab = strchr(cursor, '\t');
        if (i < 3)
        {
            if (!tab) return false;
            *tab = '\0';
            cursor = tab + 1;
        }
        else if (tab)
        {
            return false;   // more than four columns
        }
    }
    return true;
}

MetaManifestStatus metaLoadManifest(const c8 *root, std::vector<MetaFile> *out)
{
    out->clear();
    c8 path[META_PATH_SIZE + 64];
    metaFilePath(root, META_MANIFEST_NAME, path, sizeof(path));

    std::error_code ec;
    if (!fs::exists(fs::path(path), ec)) return META_MANIFEST_MISSING;

    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ERROR("druidmeta: cannot open %s", path);
        return META_MANIFEST_BAD;
    }

    c8 line[LINE_BUFFER_SIZE];
    if (!fgets(line, sizeof(line), f))
    {
        ERROR("druidmeta: %s is empty or unreadable", path);
        fclose(f);
        return META_MANIFEST_BAD;
    }
    stripLineEnd(line);
    if (strcmp(line, MANIFEST_HEADER) != 0)
    {
        ERROR("druidmeta: %s does not start with '%s' (found '%.40s')", path, MANIFEST_HEADER, line);
        fclose(f);
        return META_MANIFEST_BAD;
    }

    u32 lineNumber = 1;
    while (fgets(line, sizeof(line), f))
    {
        lineNumber++;
        size_t len = strlen(line);
        b8 complete = (len > 0 && line[len - 1] == '\n') || feof(f);
        if (!complete)
        {
            ERROR("druidmeta: %s line %u is too long, file ignored from here", path, lineNumber);
            fclose(f);
            std::sort(out->begin(), out->end(), metaFileLess);
            return META_MANIFEST_BAD;
        }
        stripLineEnd(line);
        if (line[0] == '\0' || line[0] == '#') continue;

        c8 *columns[4];
        MetaFile file;
        memset(&file, 0, sizeof(file));
        if (!splitManifestLine(line, columns))
        {
            ERROR("druidmeta: %s line %u: expected 4 tab-separated columns, line ignored", path, lineNumber);
            continue;
        }
        // The path is data from a file: it is checked before it is ever used.
        if (!metaPathIsSafe(columns[0]) || metaKindOfPath(columns[0]) == META_KIND_NONE)
        {
            ERROR("druidmeta: %s line %u: path '%.80s' is not a safe tracked path, line ignored",
                  path, lineNumber, columns[0]);
            continue;
        }
        if (!parseU64(columns[1], &file.size) || !parseU64(columns[2], &file.mtime) || !parseHash(columns[3], &file.hash))
        {
            ERROR("druidmeta: %s line %u: bad size, time or hash for '%.80s', line ignored", path, lineNumber, columns[0]);
            continue;
        }
        snprintf(file.path, sizeof(file.path), "%s", columns[0]);
        file.hashKnown = true;
        out->push_back(file);
    }

    b8 readError = (ferror(f) != 0);
    fclose(f);
    if (readError)
    {
        ERROR("druidmeta: reading %s failed", path);
        return META_MANIFEST_BAD;
    }

    std::sort(out->begin(), out->end(), metaFileLess);
    // Two lines for one path: keep the first, report the rest.
    std::vector<MetaFile> unique;
    for (size_t i = 0; i < out->size(); i++)
    {
        if (!unique.empty() && strcmp(unique.back().path, (*out)[i].path) == 0)
        {
            ERROR("druidmeta: %s lists '%s' twice, the second line ignored", path, (*out)[i].path);
            continue;
        }
        unique.push_back((*out)[i]);
    }
    *out = unique;
    return META_MANIFEST_OK;
}

b8 metaWriteManifest(const c8 *root, std::vector<MetaFile> *files)
{
    std::string text = MANIFEST_HEADER;
    text += "\n# path<TAB>size in bytes<TAB>modified time (file system ticks, 100 ns on Windows)<TAB>FNV-1a 64 content hash\n";

    b8 ok = true;
    c8 line[META_PATH_SIZE + 96];
    for (size_t i = 0; i < files->size(); i++)
    {
        MetaFile *file = &(*files)[i];
        if (!file->hashKnown)
        {
            file->hashKnown = hashFile(root, file->path, &file->hash);
            if (!file->hashKnown)
            {
                ok = false;   // ERROR logged; the file is left out, so it shows as Added next time
                continue;
            }
        }
        snprintf(line, sizeof(line), "%s\t%llu\t%llu\t%016llx\n", file->path,
                 (unsigned long long)file->size, (unsigned long long)file->mtime, (unsigned long long)file->hash);
        text += line;
    }

    if (!writeMetaFileAtomic(root, META_MANIFEST_NAME, text)) return false;
    return ok;
}

void metaCompare(const c8 *root, const std::vector<MetaFile> &seen, std::vector<MetaFile> *disk,
                 std::vector<MetaChange> *out)
{
    out->clear();
    size_t s = 0;
    size_t d = 0;
    while (s < seen.size() || d < disk->size())
    {
        i32 order = 0;
        if (s >= seen.size())       order = 1;    // only on disk
        else if (d >= disk->size()) order = -1;   // only in the manifest
        else                        order = strcmp(seen[s].path, (*disk)[d].path);

        MetaChange change;
        memset(&change, 0, sizeof(change));

        if (order < 0)
        {
            snprintf(change.path, sizeof(change.path), "%s", seen[s].path);
            change.type = META_REMOVED;
            change.kind = metaKindOfPath(change.path);
            out->push_back(change);
            s++;
            continue;
        }
        if (order > 0)
        {
            snprintf(change.path, sizeof(change.path), "%s", (*disk)[d].path);
            change.type = META_ADDED;
            change.kind = metaKindOfPath(change.path);
            out->push_back(change);
            d++;
            continue;
        }

        const MetaFile *old = &seen[s];
        MetaFile *now = &(*disk)[d];
        b8 modified = false;
        if (now->size == old->size && now->mtime == old->mtime)
        {
            now->hash = old->hash;            // fast check: same size and time, same file
            now->hashKnown = old->hashKnown;
        }
        else if (now->size != old->size)
        {
            modified = true;
        }
        else
        {
            // Same size, new time: only the content decides (a touch is not a change).
            if (!now->hashKnown) now->hashKnown = hashFile(root, now->path, &now->hash);
            modified = !now->hashKnown || !old->hashKnown || now->hash != old->hash;
        }
        if (modified)
        {
            snprintf(change.path, sizeof(change.path), "%s", now->path);
            change.type = META_MODIFIED;
            change.kind = metaKindOfPath(change.path);
            out->push_back(change);
        }
        s++;
        d++;
    }
}

b8 metaOpenProject(MetaProject *project, const c8 *root)
{
    snprintf(project->root, sizeof(project->root), "%s", root);
    project->open = true;
    project->changes.clear();
    project->status = metaLoadManifest(root, &project->seen);

    std::vector<MetaFile> disk;
    b8 scanned = metaScanDisk(root, &disk);

    if (project->status == META_MANIFEST_MISSING)
    {
        // First run: what is there now is the starting point, nothing is "changed".
        if (!metaWriteManifest(root, &disk)) return false;
        project->seen = disk;
        project->status = META_MANIFEST_OK;
        INFO("druidmeta: created %s/%s/%s (%zu files)", root, META_DIR_NAME, META_MANIFEST_NAME, disk.size());
        return scanned;
    }
    if (project->status == META_MANIFEST_BAD)
        return false;   // ERROR logged; "Mark all as seen" rewrites it

    metaCompare(root, project->seen, &disk, &project->changes);
    return scanned;
}

b8 metaRescan(MetaProject *project)
{
    if (!project->open)
    {
        ERROR("druidmeta: rescan with no project open");
        return false;
    }
    c8 root[META_PATH_SIZE];
    snprintf(root, sizeof(root), "%s", project->root);
    return metaOpenProject(project, root);
}

b8 metaMarkAllSeen(MetaProject *project)
{
    if (!project->open)
    {
        ERROR("druidmeta: mark as seen with no project open");
        return false;
    }

    std::vector<MetaFile> disk;
    if (!metaScanDisk(project->root, &disk)) return false;

    // Reuse the known hashes of unchanged files instead of reading them again.
    std::vector<MetaChange> ignored;
    if (project->status == META_MANIFEST_OK)
        metaCompare(project->root, project->seen, &disk, &ignored);

    if (!metaWriteManifest(project->root, &disk)) return false;
    project->seen = disk;
    project->changes.clear();
    project->status = META_MANIFEST_OK;
    return true;
}

//---------------------------------------------------------------------------------------------------------------------
// Editor settings

static b8 settingKeyIsValid(const c8 *key)
{
    size_t len = strlen(key);
    if (len == 0 || len >= META_SETTING_KEY_SIZE) return false;
    for (size_t i = 0; i < len; i++)
    {
        c8 c = key[i];
        b8 ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
             || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

static b8 settingValueIsValid(const c8 *value)
{
    if (strlen(value) >= META_SETTING_VALUE_SIZE) return false;
    for (const c8 *p = value; *p != '\0'; p++)
    {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 && c != '\t') return false;   // a newline would split the line
    }
    return true;
}

const c8 *metaSettingsGet(const MetaSettings *settings, const c8 *key)
{
    for (size_t i = 0; i < settings->items.size(); i++)
    {
        if (strcmp(settings->items[i].key, key) == 0) return settings->items[i].value;
    }
    return NULL;
}

b8 metaSettingsSet(MetaSettings *settings, const c8 *key, const c8 *value)
{
    if (!settingKeyIsValid(key) || !settingValueIsValid(value))
    {
        ERROR("druidmeta: setting '%.40s' cannot be stored (bad characters or too long)", key);
        return false;
    }
    for (size_t i = 0; i < settings->items.size(); i++)
    {
        if (strcmp(settings->items[i].key, key) == 0)
        {
            snprintf(settings->items[i].value, sizeof(settings->items[i].value), "%s", value);
            return true;
        }
    }
    MetaSetting item;
    memset(&item, 0, sizeof(item));
    snprintf(item.key, sizeof(item.key), "%s", key);
    snprintf(item.value, sizeof(item.value), "%s", value);
    settings->items.push_back(item);
    return true;
}

b8 metaSettingsLoad(const c8 *root, MetaSettings *out)
{
    out->items.clear();
    c8 path[META_PATH_SIZE + 64];
    metaFilePath(root, META_SETTINGS_NAME, path, sizeof(path));

    std::error_code ec;
    if (!fs::exists(fs::path(path), ec)) return true;   // first run: no settings yet

    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ERROR("druidmeta: cannot open %s", path);
        return false;
    }

    c8 line[LINE_BUFFER_SIZE];
    if (!fgets(line, sizeof(line), f))
    {
        ERROR("druidmeta: %s is empty or unreadable", path);
        fclose(f);
        return false;
    }
    stripLineEnd(line);
    if (strcmp(line, SETTINGS_HEADER) != 0)
    {
        // Not ours, or damaged: say so and do not overwrite it (the caller must not save).
        ERROR("druidmeta: %s does not start with '%s'; it is left alone", path, SETTINGS_HEADER);
        fclose(f);
        return false;
    }

    u32 lineNumber = 1;
    while (fgets(line, sizeof(line), f))
    {
        lineNumber++;
        stripLineEnd(line);
        c8 *text = trimSpaces(line);
        if (text[0] == '\0' || text[0] == '#') continue;

        c8 *equals = strchr(text, '=');
        if (!equals)
        {
            WARN("druidmeta: %s line %u has no '=', ignored (it is dropped on the next save)", path, lineNumber);
            continue;
        }
        *equals = '\0';
        c8 *key = trimSpaces(text);
        c8 *value = trimSpaces(equals + 1);
        if (!settingKeyIsValid(key) || !settingValueIsValid(value))
        {
            WARN("druidmeta: %s line %u: bad key or value, ignored (it is dropped on the next save)", path, lineNumber);
            continue;
        }
        metaSettingsSet(out, key, value);
    }

    b8 readError = (ferror(f) != 0);
    fclose(f);
    if (readError)
    {
        ERROR("druidmeta: reading %s failed", path);
        return false;
    }
    return true;
}

b8 metaSettingsSave(const c8 *root, const MetaSettings *settings)
{
    std::string text = SETTINGS_HEADER;
    text += "\n";
    for (size_t i = 0; i < settings->items.size(); i++)
    {
        text += settings->items[i].key;
        text += " = ";
        text += settings->items[i].value;
        text += "\n";
    }
    return writeMetaFileAtomic(root, META_SETTINGS_NAME, text);
}
