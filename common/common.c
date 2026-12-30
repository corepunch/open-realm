#include "common.h"
#include "online.h"

#include "mpq.h"
#include "test.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <fcntl.h>
#include <zlib.h>
#ifndef _WIN32
#include <sys/file.h>
#endif
#if defined(__linux__)
#include <sys/ioctl.h>
#include <linux/fs.h>
#endif
#include <time.h>
#include <ctype.h>
#ifdef _WIN32
#include <windows.h>
#endif

/* Share one monotonic clock across engine and game diagnostics without wall-clock jumps. */
double Com_MonotonicMilliseconds(void) {
#ifdef _WIN32
    LARGE_INTEGER counter, frequency;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&counter) || !frequency.QuadPart)
        return 0.0;
    return (double)counter.QuadPart * 1000.0 / (double)frequency.QuadPart;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0.0;
    return (double)now.tv_sec * 1000.0 + (double)now.tv_nsec / 1000000.0;
#endif
}

#ifdef _WIN32
#include <io.h>
#include <direct.h>
#else
#include <dirent.h>
#include <strings.h>
#endif

#include <sys/stat.h>
#ifndef _WIN32
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#endif

extern void Key_Init(void);

#define MAXPRINTMSG 4096
#define MAX_FS_MAPS 4096
#define MAX_NUM_ARGVS 64
#define MAX_ARG_CHARS 1024

static int com_argc;
static cstring_t com_argv[MAX_NUM_ARGVS + 1];

const cstring_t WarcraftSheets[] = {
    "Units\\unitUI.slk",
    "Units\\AbilityData.slk",
    "Units\\UnitWeapons.slk",
    "Units\\ItemData.slk",
    "Units\\UnitMetaData.slk",
    "Units\\UnitData.slk",
    "Units\\UnitBalance.slk",
    "Units\\UnitAbilities.slk",
    "Units\\UpgradeData.slk",
    "Units\\DestructableData.slk",

    "Doodads\\Doodads.slk",

    "TerrainArt\\Weather.slk",
    "TerrainArt\\CliffTypes.slk",
    "TerrainArt\\Water.slk",
    "TerrainArt\\Terrain.slk",

    "Splats\\UberSplatData.slk",
    "Splats\\LightningData.slk",
    "Splats\\T_SpawnData.slk",
    "Splats\\SplatData.slk",
    "Splats\\T_SplatData.slk",
    "Splats\\SpawnData.slk",

    "UI\\SoundInfo\\MIDISounds.slk",
    "UI\\SoundInfo\\AnimLookups.slk",
    "UI\\SoundInfo\\EnvironmentSounds.slk",
    "UI\\SoundInfo\\PortraitAnims.slk",
    "UI\\SoundInfo\\AbilitySounds.slk",
    "UI\\SoundInfo\\UnitCombatSounds.slk",
    "UI\\SoundInfo\\EAXDefs.slk",
    "UI\\SoundInfo\\DialogSounds.slk",
    "UI\\SoundInfo\\AnimSounds.slk",
    "UI\\SoundInfo\\AmbienceSounds.slk",
    "UI\\SoundInfo\\UISounds.slk",
    "UI\\SoundInfo\\UnitAckSounds.slk",
    /* Music.slk is intentionally absent: retail never shipped it in either MPQ (Warsmash loads it optionally). */

    NULL
};

#define MAX_ARCHIVES 64
#define MAX_GAME_DIRS 16
#define MAX_MAP_ARCHIVE_SOURCES 32

static handle_t archives[MAX_ARCHIVES] = { 0 };
static PATHSTR archiveNames[MAX_ARCHIVES];
#ifdef HAVE_CASC
static handle_t archiveParents[MAX_ARCHIVES];
#endif
static PATHSTR gameDirs[MAX_GAME_DIRS];
static handle_t priority_archive; /* optional session overlay; searched before archives[] */

typedef struct {
    PATHSTR archive;
    PATHSTR manifest;
    PATHSTR virtual_prefix;
    PATHSTR archive_prefix;
} fsMapArchiveSource_t;

static fsMapArchiveSource_t map_archive_sources[MAX_MAP_ARCHIVE_SOURCES];
static uint32_t num_map_archive_sources;

static cstring_t FS_BaseName(cstring_t path);
static void FS_NormalizePath(cstring_t in, string_t out, uint32_t out_size);
static bool FS_PathHasExtension(cstring_t filename, cstring_t extension);
static bool FS_IsMapPath(cstring_t filename);
static bool FS_MapListHas(PATHSTR *maps, uint32_t count, cstring_t path);

typedef void (*fsDiskEntryFunc_t)(cstring_t name, cstring_t path, bool isDirectory, bool isFile, void *userData);

static void FS_NormalizePath(cstring_t in, string_t out, uint32_t out_size) {
    uint32_t i;

    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!in) {
        return;
    }
    snprintf(out, out_size, "%s", in);
    for (i = 0; out[i]; i++) {
        if (out[i] == '/') {
            out[i] = '\\';
        }
    }
}

static bool FS_PathHasExtension(cstring_t filename, cstring_t extension) {
    size_t filenameLen;
    size_t extensionLen;

    if (!filename || !extension) {
        return false;
    }
    filenameLen = strlen(filename);
    extensionLen = strlen(extension);
    if (filenameLen < extensionLen) {
        return false;
    }
    return !strcasecmp(filename + filenameLen - extensionLen, extension);
}

static bool FS_IsMapPath(cstring_t filename) {
#ifdef SC2
    return FS_PathHasExtension(filename, ".SC2Map") ||
           FS_PathHasExtension(filename, ".s2ma") ||
           FS_PathHasExtension(filename, ".SC2Components");
#else
    return FS_PathHasExtension(filename, ".w3m") || FS_PathHasExtension(filename, ".w3x");
#endif
}

static size_t FS_MapExtensionLength(cstring_t filename) {
#ifdef SC2
    if (FS_PathHasExtension(filename, ".SC2Components")) return strlen(".SC2Components");
    if (FS_PathHasExtension(filename, ".SC2Map")) return strlen(".SC2Map");
    if (FS_PathHasExtension(filename, ".s2ma")) return strlen(".s2ma");
#else
    if (FS_PathHasExtension(filename, ".w3m")) return strlen(".w3m");
    if (FS_PathHasExtension(filename, ".w3x")) return strlen(".w3x");
#endif
    return 0;
}

static bool FS_IsExplicitMapPath(cstring_t name) {
    return name &&
           (strchr(name, '/') ||
            strchr(name, '\\') ||
            FS_IsMapPath(name));
}

static cstring_t FS_BaseName(cstring_t path) {
    cstring_t base;

    if (!path) {
        return "";
    }
    base = path;
    for (cstring_t p = path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

void FS_RegisterArchiveMapSource(cstring_t archive, cstring_t manifest,
                                 cstring_t virtual_prefix, cstring_t archive_prefix) {
    PATHSTR normalized_virtual, normalized_archive;
    fsMapArchiveSource_t *source = NULL;
    if (!archive || !*archive || !manifest || !*manifest || !virtual_prefix || !archive_prefix) return;
    if (strlen(FS_BaseName(archive)) >= sizeof(map_archive_sources[0].archive) ||
        strlen(manifest) >= sizeof(map_archive_sources[0].manifest) ||
        strlen(virtual_prefix) >= sizeof(map_archive_sources[0].virtual_prefix) ||
        strlen(archive_prefix) >= sizeof(map_archive_sources[0].archive_prefix)) return;
    FS_NormalizePath(virtual_prefix, normalized_virtual, sizeof(normalized_virtual));
    FS_NormalizePath(archive_prefix, normalized_archive, sizeof(normalized_archive));
    FOR_LOOP(i, num_map_archive_sources) {
        fsMapArchiveSource_t *candidate = map_archive_sources + i;
        if (!strcasecmp(candidate->archive, FS_BaseName(archive)) &&
            !strcasecmp(candidate->manifest, manifest)) { source = candidate; break; }
    }
    if (!source) {
        if (num_map_archive_sources >= MAX_MAP_ARCHIVE_SOURCES) return;
        source = map_archive_sources + num_map_archive_sources++;
    }
    strlcpy(source->archive, FS_BaseName(archive), sizeof(source->archive));
    strlcpy(source->manifest, manifest, sizeof(source->manifest));
    strlcpy(source->virtual_prefix, normalized_virtual, sizeof(source->virtual_prefix));
    strlcpy(source->archive_prefix, normalized_archive, sizeof(source->archive_prefix));
}

static handle_t FS_FindMountedArchive(cstring_t archive_name) {
    if (!archive_name || !*archive_name) return NULL;
    for (int i = MAX_ARCHIVES - 1; i >= 0; i--) {
        if (archives[i] && !strcasecmp(FS_BaseName(archiveNames[i]), archive_name)) return archives[i];
    }
    return NULL;
}

static bool FS_OpenMapSourceMember(fsMapArchiveSource_t const *source, cstring_t filename,
                                  handle_t *out_file) {
    PATHSTR normalized;
    PATHSTR member;
    handle_t archive;
    size_t prefix_size;
    if (!source || !filename || !out_file) return false;
    FS_NormalizePath(filename, normalized, sizeof(normalized));
    prefix_size = strlen(source->virtual_prefix);
    if (!prefix_size || strncasecmp(normalized, source->virtual_prefix, prefix_size) ||
        !normalized[prefix_size]) return false;
    archive = FS_FindMountedArchive(source->archive);
    if (!archive || snprintf(member, sizeof(member), "%s%s", source->archive_prefix,
                             normalized + prefix_size) >= (int)sizeof(member)) return false;
    return SFileOpenFileEx(archive, member, SFILE_OPEN_FROM_MPQ, out_file);
}

static void FS_ListArchiveMapSource(fsMapArchiveSource_t const *source, PATHSTR *maps, uint32_t *count) {
    handle_t archive = source ? FS_FindMountedArchive(source->archive) : NULL;
    handle_t file = NULL;
    uint32_t size, bytes_read = 0;
    char *contents;
    if (!archive || !SFileOpenFileEx(archive, source->manifest, SFILE_OPEN_FROM_MPQ, &file)) return;
    size = SFileGetFileSize(file, NULL);
    if (!size || size > 65536) { SFileCloseFile(file); return; }
    contents = malloc((size_t)size + 1);
    if (!contents) { SFileCloseFile(file); return; }
    if (!SFileReadFile(file, contents, size, &bytes_read, NULL) || bytes_read != size) {
        free(contents); SFileCloseFile(file); return;
    }
    SFileCloseFile(file);
    contents[size] = '\0';
    for (char *line = contents; *line && *count < MAX_FS_MAPS; ) {
        char *end = strpbrk(line, "\r\n");
        char *name = line;
        char *quote;
        PATHSTR game_path;
        handle_t probe = NULL;
        if (end) { *end = '\0'; line = end + 1; while (*line == '\r' || *line == '\n') line++; }
        else line += strlen(line);
        while (*name == ' ' || *name == '\t') name++;
        if (*name == '"' && (quote = strrchr(name + 1, '"')) != NULL) { *quote = '\0'; name++; }
        if (!*name || strchr(name, '\\') || strchr(name, '/') || !FS_IsMapPath(name)) continue;
        if (snprintf(game_path, sizeof(game_path), "%s%s", source->virtual_prefix, name) >= (int)sizeof(game_path)) continue;
        if (!FS_OpenMapSourceMember(source, game_path, &probe)) continue;
        SFileCloseFile(probe);
        if (FS_MapListHas(maps, *count, game_path)) continue;
        strlcpy(maps[(*count)++], game_path, sizeof(maps[0]));
    }
    free(contents);
}

static bool FS_MapBaseEquals(cstring_t path, cstring_t name) {
    cstring_t base = FS_BaseName(path);
    size_t nameLen = strlen(name ? name : "");
    size_t baseLen = strlen(base);
    size_t extLen = FS_MapExtensionLength(base);

    if (!name || !*name || extLen == 0 || baseLen <= extLen) {
        return false;
    }
    baseLen -= extLen;
    return nameLen == baseLen && !strncasecmp(base, name, baseLen);
}

static int FS_CompareMapPaths(void const *a, void const *b) {
    PATHSTR const *pa = a;
    PATHSTR const *pb = b;

    return strcasecmp(*pa, *pb);
}

static bool FS_MapListHas(PATHSTR *maps, uint32_t count, cstring_t path) {
    FOR_LOOP(i, count) {
        if (!strcasecmp(maps[i], path)) {
            return true;
        }
    }
    return false;
}

#ifdef SC2
static cstring_t FS_FindSC2MapExtension(cstring_t path) {
    static cstring_t const ext = ".SC2Map";
    size_t extLen = strlen(ext);

    if (!path) {
        return NULL;
    }
    for (cstring_t p = path; *p; p++) {
        if (!strncasecmp(p, ext, extLen) &&
            (p[extLen] == '\0' || p[extLen] == '/' || p[extLen] == '\\')) {
            return p;
        }
    }
    return NULL;
}

static bool FS_CollapseSC2MapPath(cstring_t path, string_t out, uint32_t out_size) {
    cstring_t map_ext;
    size_t len;

    if (!path || !out || out_size == 0) {
        return false;
    }
    map_ext = FS_FindSC2MapExtension(path);
    if (!map_ext) {
        return false;
    }
    len = (size_t)(map_ext - path) + strlen(".SC2Map");
    if (len >= out_size) {
        return false;
    }
    memcpy(out, path, len);
    out[len] = '\0';
    return true;
}
#endif

static handle_t FS_AddArchiveView(cstring_t filename, handle_t parent) {
    if (!filename || !*filename) {
        return NULL;
    }
    FOR_LOOP(i, MAX_ARCHIVES) {
#ifdef HAVE_CASC
        if (archiveParents[i] != parent) continue;
#endif
        if (archives[i] && !strcasecmp(archiveNames[i], filename)) {
            return archives[i];
        }
    }
    FOR_LOOP(i, MAX_ARCHIVES) {
        if (archives[i])
            continue;
#ifdef HAVE_CASC
        if (parent) SFileOpenArchiveView(parent, filename, &archives[i]);
        else
#endif
            SFileOpenArchive(filename, 0, 0, &archives[i]);
        if (!archives[i]) {
            fprintf(stderr, "Can't add archive %s\n", filename);
        } else {
#ifdef HAVE_CASC
            archiveParents[i] = parent;
#endif
            snprintf(archiveNames[i], sizeof(archiveNames[i]), "%s", filename);
            fprintf(stderr, "Added archive '%s'.\n", filename);
        }
        return archives[i];
    }
    return NULL;
}

handle_t FS_AddArchive(cstring_t filename) {
    return FS_AddArchiveView(filename, NULL);
}

bool FS_IsArchiveMounted(cstring_t archive_name) {
    if (!archive_name || !*archive_name) return false;
    FOR_LOOP(i, MAX_ARCHIVES) {
        if (archives[i] && !strcasecmp(FS_BaseName(archiveNames[i]), FS_BaseName(archive_name)))
            return true;
    }
    return false;
}

void FS_SetPriorityArchive(handle_t archive) {
    priority_archive = archive;
}

handle_t FS_GetPriorityArchive(void) {
    return priority_archive;
}

static bool FS_StatPath(cstring_t filename, bool *isDirectory, bool *isFile) {
#ifdef _WIN32
    struct _stat st;

    if (!filename || !*filename) {
        return false;
    }
    if (_stat(filename, &st) != 0) {
        return false;
    }
#else
    struct stat st;

    if (!filename || !*filename) {
        return false;
    }
    if (stat(filename, &st) != 0) {
        return false;
    }
#endif
    if (isDirectory) {
#ifdef _WIN32
        *isDirectory = (st.st_mode & _S_IFDIR) != 0;
#else
        *isDirectory = S_ISDIR(st.st_mode);
#endif
    }
    if (isFile) {
#ifdef _WIN32
        *isFile = (st.st_mode & _S_IFREG) != 0;
#else
        *isFile = S_ISREG(st.st_mode);
#endif
    }
    return true;
}

static bool FS_FileModifiedTime(cstring_t filename, time_t *modified) {
#ifdef _WIN32
    struct _stat st;

    if (!filename || !*filename || !modified || _stat(filename, &st) != 0)
        return false;
#else
    struct stat st;

    if (!filename || !*filename || !modified || stat(filename, &st) != 0)
        return false;
#endif
    *modified = st.st_mtime;
    return true;
}

static bool FS_DirectoryExists(cstring_t filename) {
    bool isDirectory = false;

    return FS_StatPath(filename, &isDirectory, NULL) && isDirectory;
}

static bool FS_FileOnDiskExists(cstring_t filename) {
    bool isFile = false;

    return FS_StatPath(filename, NULL, &isFile) && isFile;
}

/* Read-only base share/ directory (engine fonts + per-game <game>/ defaults).
 * Resolved by main() to the executable's location; falls back to a CWD-relative
 * "share" for in-tree dev builds, where make already runs from the repo root. */
static PATHSTR fs_share_dir = { 0 };

/* Writable per-user game-data directory. Empty when the platform data root is
 * absent or not writable, in which case FS_UserPath falls back to share/<game>/. */
static PATHSTR fs_home_dir = { 0 };
static PATHSTR fs_save_dir = { 0 };
static char fs_script_session[33]; // 32 hex digits plus NUL for the session's random 128-bit token.

/* Create every component of a user path because ~/.local/share/<game> may not exist on first launch. */
static bool FS_CreateDirectoryPath(cstring_t dir) {
    PATHSTR path;
    string_t p;

    if (!dir || !*dir || strlen(dir) >= sizeof(path)) {
        return false;
    }
    snprintf(path, sizeof(path), "%s", dir);
    for (p = path + 1; *p; p++) {
        if (*p != '/') {
            continue;
        }
        *p = '\0';
#ifdef _WIN32
        _mkdir(path);
#else
        mkdir(path, 0755);
#endif
        *p = '/';
    }
#ifdef _WIN32
    _mkdir(path);
    return _access(path, 2) == 0;
#else
    mkdir(path, 0755);
    return access(path, W_OK) == 0;
#endif
}

void FS_SetShareDirectory(cstring_t dir) {
    /* First-match-wins: main() probes candidates in priority order (flat exe
     * dir, then the FHS build tree, then CWD); once resolved, later fallbacks
     * must not clobber a better absolute path. */
    if (fs_share_dir[0] || !dir || !*dir || !FS_DirectoryExists(dir)) {
        return;
    }
    snprintf(fs_share_dir, sizeof(fs_share_dir), "%s", dir);
}

/* Create and adopt the per-user directory only if it ends up writable, so a
 * read-only $HOME (handheld/SD-card deploy) transparently falls back to the
 * base share dir instead of failing every config write. */
void FS_SetHomeDirectory(cstring_t dir) {
    if (!dir || !*dir) {
        return;
    }
    if (!FS_CreateDirectoryPath(dir)) {
        return;
    }
    /* Clean the old playthrough while its original save root is valid. */
    FS_ResetScriptSaveScope();
    snprintf(fs_home_dir, sizeof(fs_home_dir), "%s", dir);
    /* Save paths are cached after first use. */
    fs_save_dir[0] = '\0';
}

cstring_t FS_BasePath(void) {
    return fs_share_dir[0] ? fs_share_dir : "share";
}

cstring_t FS_HomePath(void) {
    return fs_home_dir;
}

/* Resolve a writable per-game file that is not assigned to a dedicated subdirectory. */
void FS_UserPath(cstring_t rel, string_t out, uint32_t out_size) {
    if (fs_home_dir[0]) {
        snprintf(out, out_size, "%s/%s", fs_home_dir, rel);
    } else {
        snprintf(out, out_size, "%s/%s/%s", FS_BasePath(), BZ_GAME, rel);
    }
}

/* Resolve a writable per-game configuration file beside autoexec.cfg. */
void FS_ConfigPath(cstring_t rel, string_t out, uint32_t out_size) {
    if (fs_home_dir[0]) {
        snprintf(out, out_size, "%s/%s", fs_home_dir, rel);
    } else {
        snprintf(out, out_size, "%s/%s/%s", FS_BasePath(), BZ_GAME, rel);
    }
}

static bool FS_EnsureSaveDirectory(void) {
    PATHSTR game_dir;

    if (fs_save_dir[0]) return true;
    if (fs_home_dir[0]) {
        snprintf(game_dir, sizeof(game_dir), "%s", fs_home_dir);
#ifdef _WIN32
        strlcpy(fs_save_dir, game_dir, sizeof(fs_save_dir));
        strlcat(fs_save_dir, "/saves", sizeof(fs_save_dir));
        _mkdir(fs_save_dir);
        if (_access(fs_save_dir, 2) != 0) fs_save_dir[0] = '\0';
#else
        strlcpy(fs_save_dir, game_dir, sizeof(fs_save_dir));
        strlcat(fs_save_dir, "/saves", sizeof(fs_save_dir));
        mkdir(fs_save_dir, 0755);
        if (access(fs_save_dir, W_OK) != 0) fs_save_dir[0] = '\0';
#endif
    }
    if (!fs_save_dir[0]) {
        /* HACK: Portable builds lack a configured per-user directory; keep saves writable beside the data tree. */
        fprintf(stderr, "FS_EnsureSaveDirectory: no writable home path, using the portable game directory\n");
        snprintf(fs_save_dir, sizeof(fs_save_dir), "%s/%s/saves", FS_BasePath(), BZ_GAME);
#ifdef _WIN32
        _mkdir(fs_save_dir);
#else
        mkdir(fs_save_dir, 0755);
#endif
    }
    return fs_save_dir[0] != '\0';
}

/* Resolve a writable save file under the platform's per-user data directory;
 * this keeps gameplay saves separate from configuration files. */
void FS_SavePath(cstring_t rel, string_t out, uint32_t out_size) {
    cstring_t extension;

    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!rel || !FS_EnsureSaveDirectory()) return;
    extension = FS_PathHasExtension(rel, ".sav") ? "" : ".sav";
    snprintf(out, out_size, "%s/%s%s", fs_save_dir, rel, extension);
}

#include "script_save_impl.inc"
#include "script_scope_checkpoint.inc"
#include "script_scope_binding.inc"

/* Delete one resolved save slot without exposing unrestricted filesystem removal to game modules. */
bool FS_DeleteSave(cstring_t rel) {
    PATHSTR path;

    if (!rel || !*rel || !strcmp(rel, ".") || !strcmp(rel, "..") || strpbrk(rel, "/\\")) {
        fprintf(stderr, "FS_DeleteSave: invalid save basename\n");
        return false;
    }
    FS_SavePath(rel, path, sizeof(path));
    if (!path[0]) return false;
    if (remove(path) == 0) {
        PATHSTR groups;
        size_t path_length = strlen(path);
        /* A manual save owns its local-control companion. */
        if (path_length + sizeof(".groups") <= sizeof(groups)) {
            memcpy(groups, path, path_length);
            memcpy(groups + path_length, ".groups", sizeof(".groups"));
            remove(groups);
        }
        FS_UnbindScriptSaveScope(rel);
        return true;
    }
    fprintf(stderr, "FS_DeleteSave: cannot remove %s: %s\n", path, strerror(errno));
    return false;
}

static bool FS_HasExtension(cstring_t filename, cstring_t extension) {
    size_t filenameLen;
    size_t extensionLen;

    if (!filename || !extension) {
        return false;
    }
    filenameLen = strlen(filename);
    extensionLen = strlen(extension);
    if (filenameLen < extensionLen) {
        return false;
    }
    return !strcasecmp(filename + filenameLen - extensionLen, extension);
}

static bool FS_IsArchiveExtensionAt(cstring_t path, size_t dot) {
#ifdef SC2
    static cstring_t const extensions[] = {
        ".mpq",
        ".SC2Map",
        ".s2ma",
        ".SC2Assets",
        ".SC2Data",
        ".SC2Maps",
        NULL
    };
#else
    static cstring_t const extensions[] = { ".mpq", ".w3m", ".w3x", NULL };
#endif

    if (!path || path[dot] != '.') {
        return false;
    }
    for (uint32_t i = 0; extensions[i]; i++) {
        size_t len = strlen(extensions[i]);

        if (strncasecmp(path + dot, extensions[i], len)) {
            continue;
        }
        return path[dot + len] == '/' || path[dot + len] == '\\';
    }
    return false;
}

static bool FS_SplitNestedArchivePath(cstring_t filename,
                                      string_t outer,
                                      uint32_t outer_size,
                                      cstring_t *inner) {
    if (!filename || !outer || outer_size == 0 || !inner) {
        return false;
    }
    for (size_t i = 0; filename[i]; i++) {
        size_t outerLen;
        size_t extLen;

        if (!FS_IsArchiveExtensionAt(filename, i)) {
            continue;
        }
        extLen = strcspn(filename + i, "/\\");
        outerLen = i + extLen;
        if (outerLen >= outer_size) {
            return false;
        }
        memcpy(outer, filename, outerLen);
        outer[outerLen] = '\0';
        *inner = filename + outerLen + 1;
        while (**inner == '/' || **inner == '\\') {
            (*inner)++;
        }
        return **inner != '\0';
    }
    return false;
}

static void FS_MakeDiskPath(cstring_t root, cstring_t filename, string_t out, uint32_t out_size) {
    uint32_t len;

    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!root || !filename) {
        return;
    }
    snprintf(out, out_size, "%s/%s", root, filename);
    len = (uint32_t)strlen(root);
    for (string_t p = out + len; *p; p++) {
        if (*p == '\\') {
            *p = '/';
        }
    }
}

static void FS_ForEachDiskEntry(cstring_t dirname, fsDiskEntryFunc_t func, void *userData) {
    if (!dirname || !*dirname || !func) {
        return;
    }

#ifdef _WIN32
    char pattern[MAX_PATHLEN * 2];
    struct _finddata_t entry;
    intptr_t handle;

    snprintf(pattern, sizeof(pattern), "%s/*", dirname);
    handle = _findfirst(pattern, &entry);
    if (handle == -1) {
        return;
    }
    do {
        char path[MAX_PATHLEN * 2];
        bool isDirectory;

        if (!strcmp(entry.name, ".") || !strcmp(entry.name, "..")) {
            continue;
        }
        FS_MakeDiskPath(dirname, entry.name, path, sizeof(path));
        isDirectory = (entry.attrib & _A_SUBDIR) != 0;
        func(entry.name, path, isDirectory, !isDirectory, userData);
    } while (_findnext(handle, &entry) == 0);
    _findclose(handle);
#else
    DIR *dir = opendir(dirname);
    struct dirent *entry;

    if (!dir) {
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        char path[MAX_PATHLEN * 2];
        bool isDirectory = false;
        bool isFile = false;

        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            continue;
        }
        FS_MakeDiskPath(dirname, entry->d_name, path, sizeof(path));
        if (!FS_StatPath(path, &isDirectory, &isFile)) {
            continue;
        }
        func(entry->d_name, path, isDirectory, isFile, userData);
    }
    closedir(dir);
#endif
}

typedef struct {
    PATHSTR name;
    time_t modified;
} fsSaveListEntry_t;

typedef struct {
    fsSaveListEntry_t *entries;
    uint32_t count;
} fsSaveListCollect_t;

/* FS_EnumerateDiskDirectory owns this five-argument callback ABI, so it cannot use a local parameter struct. */
static void FS_CollectSaveEntry(cstring_t name, cstring_t path, bool isDirectory, bool isFile, void *userData) {
    fsSaveListCollect_t *collect = userData;
    fsSaveListEntry_t *next;
    size_t len;

    (void)isDirectory;
    if (!collect || !name || !path || !isFile || !FS_HasExtension(name, ".sav")) return;
    len = strlen(name);
    if (len <= 4) return;
    next = realloc(collect->entries, (collect->count + 1) * sizeof(*next));
    if (!next) {
        fprintf(stderr, "FS_ListSaves: cannot grow save-entry list for %s\n", name);
        return;
    }
    collect->entries = next;
    snprintf(collect->entries[collect->count].name, sizeof(PATHSTR),
             "%.*s", (int)(len - 4), name);
    collect->entries[collect->count].modified = 0;
    FS_FileModifiedTime(path, &collect->entries[collect->count].modified);
    collect->count++;
}

static int FS_CompareSaveEntries(void const *a, void const *b) {
    fsSaveListEntry_t const *left = a;
    fsSaveListEntry_t const *right = b;

    if (left->modified > right->modified) return -1;
    if (left->modified < right->modified) return 1;
    return strcasecmp(left->name, right->name);
}

/* Newest first; equal mtimes use a deterministic case-insensitive sort. */
uint32_t FS_VisitSaveNames(fsMapListFunc_t visit, void *context) {
    fsSaveListCollect_t collect = { 0 };
    if (!FS_EnsureSaveDirectory()) return 0;
    FS_ForEachDiskEntry(fs_save_dir, FS_CollectSaveEntry, &collect);
    if (collect.count > 1)
        qsort(collect.entries, collect.count, sizeof(*collect.entries), FS_CompareSaveEntries);
    if (visit) {
        FOR_LOOP(i, collect.count) visit(collect.entries[i].name, context);
    }
    free(collect.entries);
    return collect.count;
}

typedef struct {
    string_t out;
    uint32_t size, used, written;
    bool full;
} fsSaveNameBuffer_t;

static void FS_AppendSaveName(cstring_t name, void *context) {
    fsSaveNameBuffer_t *buffer = context;
    uint32_t len = (uint32_t)strlen(name) + 1;
    if (buffer->full || len >= buffer->size - buffer->used) {
        buffer->full = true;
        return;
    }
    memcpy(buffer->out + buffer->used, name, len);
    buffer->used += len;
    buffer->written++;
    buffer->out[buffer->used] = '\0';
}

/* The menu's legacy buffer adapter is separate from the game import API. */
uint32_t FS_ListSaves(string_t out, uint32_t out_size) {
    if (!out || !out_size) return 0;
    out[0] = '\0';
    fsSaveNameBuffer_t buffer = { .out = out, .size = out_size };
    FS_VisitSaveNames(FS_AppendSaveName, &buffer);
    return buffer.written;
}

static void FS_AddGameDirectory(cstring_t dirname) {
    if (!dirname || !*dirname) {
        return;
    }
    FOR_LOOP(i, MAX_GAME_DIRS) {
        if (gameDirs[i][0] && !strcasecmp(gameDirs[i], dirname)) {
            return;
        }
    }
    FOR_LOOP(i, MAX_GAME_DIRS) {
        if (gameDirs[i][0]) {
            continue;
        }
        snprintf(gameDirs[i], sizeof(gameDirs[i]), "%s", dirname);
        fprintf(stderr, "Added game directory '%s'.\n", dirname);
        return;
    }
}

static int FS_ComparePaths(void const *a, void const *b) {
    PATHSTR const *pa = a;
    PATHSTR const *pb = b;
    cstring_t abase = FS_BaseName(*pa);
    cstring_t bbase = FS_BaseName(*pb);
    int cmp = strcasecmp(abase, bbase);

    return cmp ? cmp : strcasecmp(*pa, *pb);
}

typedef struct {
    PATHSTR *paths;
    uint32_t maxPaths;
    uint32_t count;
} fsArchiveScan_t;

static void FS_AddArchiveScanDirectoryEntry(cstring_t name,
                                            cstring_t path,
                                            bool isDirectory,
                                            bool isFile,
                                            void *userData);

static void FS_AddArchiveScanEntry(cstring_t name, cstring_t path, bool isDirectory, bool isFile, void *userData) {
    fsArchiveScan_t *scan = userData;

    if (!scan) {
        return;
    }
    (void)isDirectory;
    if (isFile && scan->count < scan->maxPaths &&
#ifdef SC2
        (FS_HasExtension(name, ".mpq") ||
         FS_HasExtension(name, ".SC2Assets") ||
         FS_HasExtension(name, ".SC2Data") ||
         FS_HasExtension(name, ".SC2Maps"))
#else
        FS_HasExtension(name, ".mpq")
#endif
        ) {
        snprintf(scan->paths[scan->count++], sizeof(PATHSTR), "%s", path);
    }
}

static void FS_AddArchiveScanDirectory(cstring_t dirname, fsArchiveScan_t *scan) {
    if (!dirname || !scan || scan->count >= scan->maxPaths) {
        return;
    }
    FS_ForEachDiskEntry(dirname, FS_AddArchiveScanEntry, scan);
    FS_ForEachDiskEntry(dirname, FS_AddArchiveScanDirectoryEntry, scan);
}

static void FS_AddArchiveScanDirectoryEntry(cstring_t name,
                                            cstring_t path,
                                            bool isDirectory,
                                            bool isFile,
                                            void *userData) {
    (void)name;
    (void)isFile;
    if (isDirectory) {
        FS_AddArchiveScanDirectory(path, userData);
    }
}

bool FS_AddDataDirectory(cstring_t dirname) {
    PATHSTR archivePaths[MAX_ARCHIVES];
    fsArchiveScan_t scan = { archivePaths, MAX_ARCHIVES, 0 };
    uint32_t mountedCount = 0;

    if (!FS_DirectoryExists(dirname)) {
        return false;
    }

    FS_AddGameDirectory(dirname);
#ifdef HAVE_CASC
    PATHSTR info;
    snprintf(info, sizeof(info), "%s/.build.info", dirname);
    if (FS_FileOnDiskExists(info)) {
        handle_t storage = FS_AddArchive(dirname);
        if (!storage) return false;
#ifdef CASC_MOUNT_PREFIXES
        static cstring_t const prefixes[] = { CASC_MOUNT_PREFIXES };
        FOR_LOOP(i, sizeof(prefixes) / sizeof(*prefixes)) {
            if (!FS_AddArchiveView(prefixes[i], storage)) return false;
        }
#endif
        return true;
    }
#endif
    FS_AddArchiveScanDirectory(dirname, &scan);

    qsort(archivePaths, scan.count, sizeof(archivePaths[0]), FS_ComparePaths);
    FOR_LOOP(i, scan.count) {
        if (FS_AddArchive(archivePaths[i])) {
            mountedCount++;
        }
    }
    (void)mountedCount;
    return true;
}

static bool FS_IsFontPath(cstring_t filename) {
    filename += strspn(filename, "/\\");
    return !strncasecmp(filename, "Fonts", 5) &&
           (filename[5] == '\\' || filename[5] == '/');
}

static bool FS_IsLocalizedExpansionArchive(cstring_t archive) {
    return !strcasecmp(FS_BaseName(archive), "War3xLocal.mpq");
}

/* Optional expansion archive families remain mounted so front ends can switch
 * editions without closing archives underneath live renderer/UI resources. */
/* War3Local from patched installs can carry TFT race AI; ROC must use the matching scripts from War3.mpq. */
bool FS_ArchiveFileVisible(cstring_t archive, cstring_t filename) {
    cstring_t base;
    cstring_t expansion_prefix;

    if (!archive || !filename)
        return true;
    base = FS_BaseName(archive);
    if (!Cvar_Integer("fs_expansion", 0)) {
        expansion_prefix = Cvar_String("fs_expansion_archive_prefix", "");
        if (expansion_prefix && *expansion_prefix &&
            !strncasecmp(base, expansion_prefix, strlen(expansion_prefix))) {
            /* Polish 1.29 RoC needs the localized font shipped in War3xLocal. */
            return FS_IsLocalizedExpansionArchive(archive) && FS_IsFontPath(filename);
        }
    } else {
        return true;
    }
    return strcasecmp(base, "War3Local.mpq") || strncasecmp(filename, "Scripts\\", 8) ||
           !FS_HasExtension(filename, ".ai");
}

#if 0
static void ExtractStarCraft2(void) {
    handle_t archive;
    SFileOpenArchive("/Users/igor/Documents/SC2Install/Installer Tome 1.MPQ", 0, 0, &archive);
//    SFileOpenArchive("/Users/igor/Desktop/terrain.MPQ", 0, 0, &archive);
//    SFileOpenArchive("/Users/igor/Documents/StarCraft2/Campaigns/Liberty.SC2Campaign/base.SC2Assets", 0, 0, &archive);
//    SFileOpenArchive("/Users/igor/Documents/StarCraft2/Mods/Liberty.SC2Mod/base.SC2Assets", 0, 0, &archive);
//    SFileOpenArchive("/Users/igor/Documents/StarCraft2/Mods/Liberty.SC2Mod/base.SC2Data", 0, 0, &archive);
//    SFileOpenArchive("/Users/igor/Downloads/War3-1.27-Installer-enUS-TFT/Installer Tome.mpq", 0, 0, &archive);
//    SFileExtractFile(archive, "Assets\\Units\\Terran\\MarineTychus\\MarineTychus.m3", "/Users/igor/Desktop/MarineTychus.m3", 0);
//    SFileExtractFile(archive, "Assets\\Textures\\SpecialOps_Dropship_Diffuse.dds", "/Users/igor/Desktop/SpecialOps_Dropship_Diffuse.dds", 0);
    
    sfileFindData_t findData;
    handle_t handle = SFileFindFirstFile(archive, "*", &findData, 0);
    if (handle) {
        cstring_t skip[] = { NULL };// ".m3", ".ogg", ".ogv", ".fx", ".bls", ".gfx", ".wav", ".dds", ".tga", "\\Cache\\", NULL };
        do {
            for (cstring_t *s = skip; *s; s++) {
                if (strstr(findData.cFileName, *s))
                    goto skip_print;
            }
            if (strstr(findData.cFileName, ".galaxy")) {
//                printf("%s\n", findData.cFileName);
            }
            if (strstr(findData.cFileName, "MapScript.galaxy")) {
                handle_t file;
                SFileOpenFileEx(archive, findData.cFileName, SFILE_OPEN_FROM_MPQ, &file);
                char ch;
                while (SFileReadFile(file, &ch, 1, NULL, NULL)) {
                    printf("%c", ch);
                }
                SFileCloseFile(file);
                printf("\n");
            }

        skip_print:;
        } while (SFileFindNextFile(handle, &findData));
        SFileFindClose(handle);
    }

//    LoadModel(archive, "Assets\\Cliffs\\CliffMade0\\CliffMade0_ABAB_01.m3");
//    SFileExtractFile(archive, "Repack-MPQ\\fileset.base#Campaigns#Liberty.SC2Campaign#Base.SC2Maps\\Maps\\Campaign\\TRaynor01.SC2Map\\t3Terrain.xml", "/Users/igor/Desktop/t3Terrain.xml", 0);

    exit(0);
}
#endif

static bool filelock = false;
void PF_Sleep(uint32_t msec);

typedef struct fsFind_s {
    uint32_t archiveIndex;
    handle_t current;
    PATHSTR mask;
    PATHSTR *looseFiles;
    uint32_t looseCount;
    uint32_t looseIndex;
} fsFind_t;

static bool FS_FindFilenameMatches(cstring_t filename, cstring_t mask) {
    PATHSTR normalizedFilename;
    PATHSTR normalizedMask;
    size_t mask_len;

    if (!mask || !mask[0] || !strcmp(mask, "*")) {
        return true;
    }
    FS_NormalizePath(filename, normalizedFilename, sizeof(normalizedFilename));
    FS_NormalizePath(mask, normalizedMask, sizeof(normalizedMask));
    mask_len = strlen(normalizedMask);
    if (mask_len > 0 && normalizedMask[mask_len - 1] == '*') {
        return !strncasecmp(normalizedFilename, normalizedMask, mask_len - 1);
    }
    return !strcasecmp(normalizedFilename, normalizedMask);
}

static bool FS_FindAppendLoose(fsFind_t *find, cstring_t name) {
    PATHSTR *next;

    if (!find || !name || !*name) {
        return false;
    }
    next = realloc(find->looseFiles, (find->looseCount + 1) * sizeof(*next));
    if (!next) {
        return false;
    }
    find->looseFiles = next;
    snprintf(find->looseFiles[find->looseCount++], sizeof(PATHSTR), "%s", name);
    return true;
}

typedef struct {
    fsFind_t *find;
    cstring_t root;
    cstring_t rel;
} fsLooseCollect_t;

static void FS_FindCollectLooseDir(fsFind_t *find, cstring_t root, cstring_t rel);

static void FS_FindCollectLooseEntry(cstring_t name, cstring_t path, bool isDirectory, bool isFile, void *userData) {
    fsLooseCollect_t *collect = userData;
    char childRel[MAX_PATHLEN * 2];

    (void)path;
    if (!collect || !collect->find || !name || !*name) {
        return;
    }
    snprintf(childRel,
             sizeof(childRel),
             "%s%s%s",
             collect->rel,
             *collect->rel ? "\\" : "",
             name);
    if (isDirectory) {
        if (FS_IsMapPath(childRel)) {
            FS_FindAppendLoose(collect->find, childRel);
        }
        FS_FindCollectLooseDir(collect->find, collect->root, childRel);
    } else if (isFile && FS_FindFilenameMatches(childRel, collect->find->mask)) {
        FS_FindAppendLoose(collect->find, childRel);
    }
}

static void FS_FindCollectLooseDir(fsFind_t *find, cstring_t root, cstring_t rel) {
    char path[MAX_PATHLEN * 2];
    fsLooseCollect_t collect = { find, root, rel };

    if (!find || !root || !rel) {
        return;
    }
    FS_MakeDiskPath(root, rel, path, sizeof(path));
    FS_ForEachDiskEntry(path, FS_FindCollectLooseEntry, &collect);
}

static handle_t FS_OpenNestedLooseFile(cstring_t filename);

handle_t FS_OpenFile(cstring_t fileName) {
    while (filelock) {
        PF_Sleep(10);
    }
    filelock = true;
    if (!fileName || !*fileName) {
        filelock = false;
        return NULL;
    }
    if (priority_archive) {
        handle_t file;
        if (SFileOpenFileEx(priority_archive, fileName, SFILE_OPEN_FROM_MPQ, &file))
            return file;
    }
    for (int i = MAX_ARCHIVES - 1; i >= 0; i--) {
        handle_t file;
        if (!archives[i]) {
            continue;
        }
        if (!FS_ArchiveFileVisible(archiveNames[i], fileName))
            continue;
        if (SFileOpenFileEx(archives[i], fileName, SFILE_OPEN_FROM_MPQ, &file)) {
            if (FS_IsFontPath(fileName) && FS_IsLocalizedExpansionArchive(archiveNames[i]) &&
                !Cvar_Integer("fs_expansion", 0)) {
                /* Keep patched fonts ahead of the RoC localization exception. */
                handle_t patch = FS_FindMountedArchive("War3Patch.mpq");
                handle_t patchedFont;
                if (patch && SFileOpenFileEx(patch, fileName, SFILE_OPEN_FROM_MPQ, &patchedFont)) {
                    SFileCloseFile(file);
                    return patchedFont;
                }
            }
            return file;
        }
    }
    /* The edition filter exists for data and scripts. Maps also name icons that only the expansion
     * archive ships, so a texture missing from the active edition may still come from there. */
    if (FS_HasExtension(fileName, ".blp")) {
        for (int i = MAX_ARCHIVES - 1; i >= 0; i--) {
            handle_t file;
            if (archives[i] && SFileOpenFileEx(archives[i], fileName, SFILE_OPEN_FROM_MPQ, &file)) {
                filelock = false;
                return file;
            }
        }
    }
    FOR_LOOP(i, num_map_archive_sources) {
        handle_t file;
        if (FS_OpenMapSourceMember(map_archive_sources + i, fileName, &file)) return file;
    }
    handle_t looseNestedFile = FS_OpenNestedLooseFile(fileName);
    if (looseNestedFile) {
        return looseNestedFile;
    }
    filelock = false;
    return NULL;
}

bool FS_ResolveLoosePath(cstring_t fileName, string_t out, uint32_t out_size) {
    if (out && out_size) out[0] = '\0';
    if (!fileName || !*fileName || !out || !out_size) return false;
    FOR_LOOP(i, MAX_GAME_DIRS) {
        char path[MAX_PATHLEN * 2];

        if (!gameDirs[i][0]) continue;
        FS_MakeDiskPath(gameDirs[i], fileName, path, sizeof(path));
        if (!FS_FileOnDiskExists(path)) continue;
        snprintf(out, out_size, "%s", path);
        return true;
    }
    /* ISO 9660 discs commonly store media basenames in uppercase. */
    FOR_LOOP(i, MAX_GAME_DIRS) {
        char path[MAX_PATHLEN * 2];
        if (!gameDirs[i][0]) continue;
        FS_MakeDiskPath(gameDirs[i], fileName, path, sizeof(path));
        char *base = strrchr(path, '/');
        if (!base) continue;
        for (char *p = base + 1; *p; ++p) *p = (char)toupper((unsigned char)*p);
        if (!FS_FileOnDiskExists(path)) continue;
        snprintf(out, out_size, "%s", path);
        return true;
    }
    return false;
}

bool FS_FileExists(cstring_t fileName) {
    handle_t file = FS_OpenFile(fileName);
    if (file) {
        FS_CloseFile(file);
        return true;
    }
#ifdef SC2
    /* .SC2Map is a directory — it has no file entry of its own in MPQ archives.
     * Probe its canonical MapInfo child instead. */
    if (FS_PathHasExtension(fileName, ".SC2Map")) {
        char mapInfoPath[MAX_PATHLEN + 16];
        snprintf(mapInfoPath, sizeof(mapInfoPath), "%s/MapInfo", fileName);
        handle_t h = FS_OpenFile(mapInfoPath);
        if (h) { FS_CloseFile(h); return true; }
    }
#endif
    FOR_LOOP(i, MAX_GAME_DIRS) {
        char path[MAX_PATHLEN * 2];

        if (!gameDirs[i][0]) {
            continue;
        }
        FS_MakeDiskPath(gameDirs[i], fileName, path, sizeof(path));
        if (FS_FileOnDiskExists(path)) {
            return true;
        }
#ifdef SC2
        if (FS_PathHasExtension(fileName, ".SC2Components") && FS_DirectoryExists(path)) {
            return true;
        }
#endif
    }
    return false;
}

handle_t FS_ReadLooseFile(cstring_t filename, uint32_t *size, uint32_t extraBytes) {
    if (size) *size = 0;
    FOR_LOOP(i, MAX_GAME_DIRS) {
        char path[MAX_PATHLEN * 2];
        FILE *file;
        long fileSize;
        uint64_t allocationSize;
        uint8_t *buffer;

        if (!gameDirs[i][0]) {
            continue;
        }
        FS_MakeDiskPath(gameDirs[i], filename, path, sizeof(path));
        if (!FS_FileOnDiskExists(path)) continue;
        file = fopen(path, "rb");
        if (!file) {
            continue;
        }
        if (fseek(file, 0, SEEK_END) != 0) {
            fclose(file);
            continue;
        }
        fileSize = ftell(file);
        if (fileSize < 0 || (uint64_t)fileSize > UINT32_MAX ||
            fseek(file, 0, SEEK_SET) != 0) {
            fclose(file);
            continue;
        }
        allocationSize = (uint64_t)fileSize + extraBytes;
        if (allocationSize > (uint64_t)LONG_MAX || allocationSize > (uint64_t)SIZE_MAX) {
            fclose(file);
            continue;
        }
        buffer = malloc(allocationSize ? (size_t)allocationSize : 1);
        if (!buffer) {
            fclose(file);
            return NULL;
        }
        if (fileSize > 0 && fread(buffer, 1, fileSize, file) != (size_t)fileSize) {
            MemFree(buffer);
            fclose(file);
            return NULL;
        }
        fclose(file);
        if (extraBytes > 0) {
            memset(buffer + fileSize, 0, extraBytes);
        }
        if (size) {
            *size = (uint32_t)fileSize;
        }
        return buffer;
    }
    return NULL;
}

static handle_t FS_OpenNestedLooseFile(cstring_t filename) {
    char outer[MAX_PATHLEN * 2];
    cstring_t inner;
    uint32_t outerSize = 0;
    uint8_t *outerData;
    handle_t file;

    if (!FS_SplitNestedArchivePath(filename, outer, sizeof(outer), &inner)) {
        return NULL;
    }

    outerData = FS_ReadLooseFile(outer, &outerSize, 0);
    if (!outerData || outerSize == 0) {
        SAFE_DELETE(outerData, MemFree);
        return NULL;
    }

    if (SFileOpenFileFromArchiveMemory(outerData, outerSize, inner, SFILE_OPEN_FROM_MPQ, &file)) {
        return file;
    }

    MemFree(outerData);
    return NULL;
}

void FS_CloseFile(handle_t file) {
    SFileCloseFile(file);
    filelock = false;
}

// Quake 3-style FS_ReadFile: returns size, allocates buffer via buf pointer
int FS_ReadFileQ3(cstring_t filename, void **buf) {
    if (!buf) {
        return -1;
    }
    uint32_t size = 0;
    *buf = FS_ReadFile(filename, &size);
    if (!*buf) {
        return -1;
    }
    return (int)size;
}

/* Read a file only from the mounted map archive. Empty entries (protectors leave them as
 * placeholders) count as absent. */
handle_t FS_ReadPriorityFile(cstring_t filename, uint32_t *size) {
    handle_t fp = NULL;
    uint32_t read_size = 0;
    string_t buffer;
    if (!priority_archive || !SFileOpenFileEx(priority_archive, filename, SFILE_OPEN_FROM_MPQ, &fp)) return NULL;
    *size = SFileGetFileSize(fp, NULL);
    if (!*size) { SFileCloseFile(fp); return NULL; }
    buffer = MemAlloc(*size + 1);
    if (!SFileReadFile(fp, buffer, *size, &read_size, NULL) || read_size != *size) {
        MemFree(buffer); SFileCloseFile(fp); *size = 0;
        return NULL;
    }
    buffer[*size] = '\0';
    SFileCloseFile(fp);
    return buffer;
}

handle_t FS_ReadFile(cstring_t filename, uint32_t *size) {
    handle_t fp = FS_OpenFile(filename);
    uint32_t read_size = 0;
    if (!fp) {
        return FS_ReadLooseFile(filename, size, 0);
    }
    *size = SFileGetFileSize(fp, NULL);
    if (!*size && priority_archive) {
        /* An empty map placeholder must not hide the stock file underneath it. */
        handle_t const overlay = priority_archive;
        handle_t buffer;
        FS_CloseFile(fp);
        priority_archive = NULL;
        buffer = FS_ReadFile(filename, size);
        priority_archive = overlay;
        return buffer;
    }
    string_t buffer = MemAlloc(*size + 1);
    if (!SFileReadFile(fp, buffer, *size, &read_size, NULL) || read_size != *size) {
        fprintf(stderr, "FS_ReadFile: incomplete MPQ read for %s (%u/%u bytes)\n", filename, read_size, *size);
        MemFree(buffer); FS_CloseFile(fp); *size = 0;
        return NULL;
    }
    buffer[*size] = '\0';
    FS_CloseFile(fp);
    return buffer;
}

void FS_FreeFile(void *buf) {
    MemFree(buf);
}

/* FS_MmapFile: map a loose disk file read-only. Falls back to FS_ReadLooseFile
 * if mmap is unavailable (Windows) or the file only exists in an MPQ archive.
 * The returned pointer must be released with FS_MunmapFile, NOT FS_FreeFile.
 * Header layout: [size:uint32_t][fd:int][flags:uint32_t][padding][data...] so that
 * FS_MunmapFile can munmap/close without a side-channel. */
#ifndef _WIN32
#define MMAP_HDR_SIZE  16   /* must be >= 4+4+4 and page-aligned-friendly */
void *FS_MmapFile(cstring_t filename, uint32_t *out_size) {
    FOR_LOOP(i, MAX_GAME_DIRS) {
        char path[MAX_PATHLEN * 2];
        int fd;
        struct stat st;
        void *base;
        uint8_t *hdr;

        if (!gameDirs[i][0]) continue;
        FS_MakeDiskPath(gameDirs[i], filename, path, sizeof(path));
        fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        if (fstat(fd, &st) != 0 || st.st_size <= 0) { close(fd); continue; }

        base = mmap(NULL, (size_t)st.st_size + MMAP_HDR_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) { close(fd); continue; }

        /* mmap the actual file data into the region just after the header */
        hdr = (uint8_t *)base;
        if (mmap(hdr + MMAP_HDR_SIZE, (size_t)st.st_size, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, 0) == MAP_FAILED) {
            munmap(base, (size_t)st.st_size + MMAP_HDR_SIZE);
            close(fd);
            continue;
        }
        close(fd);
        *(uint32_t *)(hdr + 0) = (uint32_t)st.st_size;
        *(int *)  (hdr + 4) = -1;   /* fd already closed */
        *(uint32_t *)(hdr + 8) = 1;    /* mmap flag */
        if (out_size) *out_size = (uint32_t)st.st_size;
        return hdr + MMAP_HDR_SIZE;
    }
    /* File not found loose — fall back to heap read (e.g. from MPQ) */
    return FS_ReadLooseFile(filename, out_size, 0);
}

void FS_MunmapFile(void *ptr) {
    uint8_t *hdr;
    uint32_t sz;
    uint32_t flags;

    if (!ptr) return;
    hdr = (uint8_t *)ptr - MMAP_HDR_SIZE;
    sz    = *(uint32_t *)(hdr + 0);
    flags = *(uint32_t *)(hdr + 8);
    if (flags & 1)
        munmap(hdr, (size_t)sz + MMAP_HDR_SIZE);
    else
        MemFree(ptr);
}
#else
/* Windows stub — fall through to heap read */
void *FS_MmapFile(cstring_t filename, uint32_t *out_size) {
    return FS_ReadLooseFile(filename, out_size, 0);
}
void FS_MunmapFile(void *ptr) { MemFree(ptr); }
#endif

/* Read every copy of 'filename' across all loaded archives, lowest priority
 * first (so later calls override earlier ones when merging key=value data).
 * The optional priority archive is invoked last. callback receives a
 * NUL-terminated buffer + its byte length; it must NOT free the buffer — the
 * caller owns it and frees after the callback returns. */
void FS_ReadFileAll(cstring_t filename, void (*callback)(handle_t buf, uint32_t size, void *ud), void *ud) {
    if (!filename || !*filename || !callback) return;
    for (int i = 0; i < MAX_ARCHIVES; i++) {
        handle_t file;
        if (!archives[i]) continue;
        if (!FS_ArchiveFileVisible(archiveNames[i], filename)) continue;
        if (!SFileOpenFileEx(archives[i], filename, SFILE_OPEN_FROM_MPQ, &file)) continue;
        uint32_t sz = SFileGetFileSize(file, NULL);
        string_t buf = MemAlloc(sz + 1);
        SFileReadFile(file, buf, sz, NULL, NULL);
        buf[sz] = '\0';
        SFileCloseFile(file);
        callback(buf, sz, ud);
        MemFree(buf);
    }
    if (priority_archive) {
        handle_t file;
        if (SFileOpenFileEx(priority_archive, filename, SFILE_OPEN_FROM_MPQ, &file)) {
            uint32_t sz = SFileGetFileSize(file, NULL);
            string_t buf = MemAlloc(sz + 1);
            SFileReadFile(file, buf, sz, NULL, NULL);
            buf[sz] = '\0';
            SFileCloseFile(file);
            callback(buf, sz, ud);
            MemFree(buf);
        }
    }
}

static bool FS_FindAdvance(fsFind_t *find, sfileFindData_t *findData) {
    if (find && findData && find->looseIndex < find->looseCount) {
        cstring_t name = find->looseFiles[find->looseIndex++];

        memset(findData, 0, sizeof(*findData));
        snprintf(findData->cFileName, sizeof(findData->cFileName), "%s", name);
        findData->szPlainName = findData->cFileName;
        return true;
    }
    while (find && find->archiveIndex < MAX_ARCHIVES) {
        while (find->current && SFileFindNextFile(find->current, findData)) {
            if (FS_ArchiveFileVisible(archiveNames[find->archiveIndex], findData->cFileName)) {
                return true;
            }
        }
        if (find->current) {
            SFileFindClose(find->current);
            find->current = NULL;
        }
        find->archiveIndex++;
        while (find->archiveIndex < MAX_ARCHIVES && !archives[find->archiveIndex]) {
            find->archiveIndex++;
        }
        if (find->archiveIndex < MAX_ARCHIVES) {
            find->current = SFileFindFirstFile(archives[find->archiveIndex], find->mask, findData, NULL);
            if (find->current &&
                FS_ArchiveFileVisible(archiveNames[find->archiveIndex], findData->cFileName)) {
                return true;
            }
        }
    }
    return false;
}

handle_t FS_FindFirstFile(cstring_t mask, sfileFindData_t *findData) {
    fsFind_t *find;

    while (filelock) {
        PF_Sleep(10);
    }
    filelock = true;
    if (!mask || !*mask || !findData) {
        filelock = false;
        return NULL;
    }

    find = calloc(1, sizeof(*find));
    if (!find) {
        filelock = false;
        return NULL;
    }
    snprintf(find->mask, sizeof(find->mask), "%s", mask);
    cstring_t looseRoot = (!strncasecmp(mask, "Maps\\", 5) || !strncasecmp(mask, "Maps/", 5)) ? "Maps" : "";
    FOR_LOOP(i, MAX_GAME_DIRS) {
        if (gameDirs[i][0]) {
            FS_FindCollectLooseDir(find, gameDirs[i], looseRoot);
        }
    }
    find->archiveIndex = 0;
    while (find->archiveIndex < MAX_ARCHIVES && !archives[find->archiveIndex]) {
        find->archiveIndex++;
    }
    if (find->archiveIndex < MAX_ARCHIVES) {
        find->current = SFileFindFirstFile(archives[find->archiveIndex], find->mask, findData, NULL);
        if (find->current &&
            FS_ArchiveFileVisible(archiveNames[find->archiveIndex], findData->cFileName)) {
            return find;
        }
    }
    if (FS_FindAdvance(find, findData)) {
        return find;
    }
    free(find);
    filelock = false;
    return NULL;
}

bool FS_FindNextFile(handle_t handle, sfileFindData_t *findData) {
    return FS_FindAdvance(handle, findData);
}

bool FS_FindClose(handle_t handle) {
    fsFind_t *find = handle;

    if (find) {
        if (find->current) {
            SFileFindClose(find->current);
        }
        free(find->looseFiles);
        free(find);
    }
    filelock = false;
    return true;
}

uint32_t FS_ListMaps(fsMapListFunc_t func, void *userData) {
    PATHSTR *maps;
    sfileFindData_t findData;
    handle_t handle;
    uint32_t count = 0;

    maps = calloc(MAX_FS_MAPS, sizeof(*maps));
    if (!maps) {
        return 0;
    }
    handle = FS_FindFirstFile("Maps\\*", &findData);
    while (handle && count < MAX_FS_MAPS) {
        PATHSTR path;
#ifdef SC2
        PATHSTR mapPath;
#endif

        FS_NormalizePath(findData.cFileName, path, sizeof(path));
#ifdef SC2
        if (FS_CollapseSC2MapPath(path, mapPath, sizeof(mapPath))) {
            snprintf(path, sizeof(path), "%s", mapPath);
        }
#endif
        if (FS_IsMapPath(path) && !FS_MapListHas(maps, count, path)) {
            snprintf(maps[count++], sizeof(maps[count]), "%s", path);
        }
        if (!FS_FindNextFile(handle, &findData)) {
            break;
        }
    }
    if (handle) {
        FS_FindClose(handle);
    }
    FOR_LOOP(i, num_map_archive_sources) {
        if (count < MAX_FS_MAPS) FS_ListArchiveMapSource(map_archive_sources + i, maps, &count);
    }
    qsort(maps, count, sizeof(maps[0]), FS_CompareMapPaths);
    if (func) {
        FOR_LOOP(i, count) {
            func(maps[i], userData);
        }
    }
    free(maps);
    return count;
}

typedef struct {
    cstring_t name;
    string_t out;
    uint32_t out_size;
    uint32_t matches;
} fsMapResolveState_t;

static void FS_ResolveMapPathCallback(cstring_t path, void *userData) {
    fsMapResolveState_t *resolve = userData;

    if (!resolve || !FS_MapBaseEquals(path, resolve->name)) {
        return;
    }
    if (resolve->matches == 0 && resolve->out && resolve->out_size > 0) {
        snprintf(resolve->out, resolve->out_size, "%s", path);
    }
    resolve->matches++;
}

fsMapResolve_t FS_ResolveMapPath(cstring_t name, string_t out, uint32_t out_size) {
    fsMapResolveState_t resolve;
    PATHSTR normalized;

    if (out && out_size > 0) {
        out[0] = '\0';
    }
    if (!name || !*name) {
        return FS_MAP_RESOLVE_NOT_FOUND;
    }
    if (FS_IsExplicitMapPath(name)) {
        FS_NormalizePath(name, normalized, sizeof(normalized));
        if (out && out_size > 0) {
            snprintf(out, out_size, "%s", normalized);
        }
        return FS_FileExists(normalized) ? FS_MAP_RESOLVE_OK : FS_MAP_RESOLVE_NOT_FOUND;
    }

    memset(&resolve, 0, sizeof(resolve));
    resolve.name = name;
    resolve.out = out;
    resolve.out_size = out_size;
    FS_ListMaps(FS_ResolveMapPathCallback, &resolve);
    if (resolve.matches == 1) {
        return FS_MAP_RESOLVE_OK;
    }
    if (resolve.matches > 1) {
        return FS_MAP_RESOLVE_AMBIGUOUS;
    }
    return FS_MAP_RESOLVE_NOT_FOUND;
}

bool FS_ExtractFile(cstring_t toExtract, cstring_t extracted) {
    FOR_LOOP(i, MAX_ARCHIVES) {
        if (SFileExtractFile(archives[i], toExtract, extracted, 0))
            return true;
    }
    return false;
}

void FS_Init(void) {
    PATHSTR gameDir;

    /* Project-owned loose assets stay separate from authoritative game
     * archives.  Per-game defaults (share/<game>/) take precedence over the
     * engine-wide share/ root, mirroring ioquake3's fs_basepath/fs_game. */
    snprintf(gameDir, sizeof(gameDir), "%s/%s", FS_BasePath(), BZ_GAME);
    FS_AddGameDirectory(gameDir);
    FS_AddGameDirectory(FS_BasePath());
//    ExtractStarCraft2();
    
//    FS_AddArchive("/Users/igor/Documents/Warcraft III Demo/war3.mpq");
//    FS_AddArchive("/Users/igor/Documents/StarCraft2/Campaigns/Liberty.SC2Campaign/base.SC2Assets");

//    FS_ExtractFile("Scripts\\common.j", "/Users/igor/Desktop/common.j");
//    FS_ExtractFile("Units\\UnitAbilities.slk", "/Users/igor/Desktop/UnitAbilities.slk");
//    FS_ExtractFile("Units\\UnitData.slk", "/Users/igor/Desktop/UnitData.slk");
//    FS_ExtractFile("Units\\UnitUI.slk", "/Users/igor/Desktop/UnitUI.slk");
//    FS_ExtractFile("Units\\UnitMetaData.slk", "/Users/igor/Desktop/UnitMetaData.slk");
//    FS_ExtractFile("Units\\UnitBalance.slk", "/Users/igor/Desktop/UnitBalance.slk");
//    FS_ExtractFile("Units\\UnitWeapons.slk", "/Users/igor/Desktop/UnitWeapons.slk");
//    FS_ExtractFile("Units\\AbilityData.slk", "/Users/igor/Desktop/AbilityData.slk");
//    FS_ExtractFile("Units\\ItemData.slk", "/Users/igor/Desktop/ItemData.slk");
//    FS_ExtractFile("Splats\\SplatData.slk", "/Users/igor/Desktop/SplatData.slk");
//    FS_ExtractFile("Splats\\UberSplatData.slk", "/Users/igor/Desktop/UberSplatData.slk");
//    FS_ExtractFile("Units\\MiscData.txt", "/Users/igor/Desktop/MiscData.txt");
//    FS_ExtractFile("Abilities\\Weapons\\FireBallMissile\\FireBallMissile.mdx", "/Users/igor/Desktop/FireBallMissile.mdx");
//    FS_ExtractFile("UI\\FrameDef\\GlobalStrings.fdf", "/Users/igor/Desktop/GlobalStrings.fdf");
//    FS_ExtractFile("UI\\FrameDef\\UI\\ConsoleUI.fdf", "/Users/igor/Desktop/ConsoleUI.fdf");

#if 0
    sfileFindData_t findData;
    handle_t handle = SFileFindFirstFile(archives[0], "*", &findData, 0);
    if (handle) {
         do {
//             if(strstr(findData.cFileName, ".fdf")) {
//                 printf("%s\n", findData.cFileName);
//             }
#if 1
//             if (strstr(findData.cFileName, "EscMenuTemplates")||strstr(findData.cFileName, "QuestDialog")){
//             if (strstr(findData.cFileName, "Blizzard.j")) {
//             if (strstr(findData.cFileName, "EscMenuTemplates") ||
//                strstr(findData.cFileName, "CinematicPanel")) {
              if (strstr(findData.cFileName, ".txt")){
                 handle_t file;
                 SFileOpenFileEx(archives[0], findData.cFileName, SFILE_OPEN_FROM_MPQ, &file);
                 char ch;
                 while (SFileReadFile(file, &ch, 1, NULL, NULL)) {
                     printf("%c", ch);
                 }
                 SFileCloseFile(file);
                 printf("\n");
             }
#endif
         } while (SFileFindNextFile(handle, &findData));
         SFileFindClose(handle);
     }
#endif
//    for (cstring_t* s = WarcraftSheets; *s; s++) {
//        printf("%s\n", *s);
//        FS_ReadSheet(*s);
//    }

//    void FPrintSheetStructs(cstring_t *fileNames);
//    FPrintSheetStructs(WarcraftSheets);
}

void FS_Shutdown(void) {
    priority_archive = NULL;
    memset(map_archive_sources, 0, sizeof(map_archive_sources));
    num_map_archive_sources = 0;
    FOR_LOOP(i, MAX_ARCHIVES) {
        SFileCloseArchive(archives[i]);
        archives[i] = NULL;
#ifdef HAVE_CASC
        archiveParents[i] = NULL;
#endif
        archiveNames[i][0] = '\0';
    }
    FOR_LOOP(i, MAX_GAME_DIRS) {
        gameDirs[i][0] = '\0';
    }
}

BOMStatus PF_TextRemoveBom(string_t buffer) {
    unsigned char utf8_bom[] = { 0xEF, 0xBB, 0xBF };
    unsigned char utf16le_bom[] = { 0xFF, 0xFE };
    unsigned char utf16be_bom[] = { 0xFE, 0xFF };

    if (!buffer) {
        return INVALID_BOM;
    }
    size_t len = strlen(buffer);
    if (len >= 3 && memcmp(buffer, utf8_bom, 3) == 0) {
        memmove(buffer, buffer + 3, len - 3 + 1);
        return UTF8_BOM_FOUND;
    } else if (len >= 2 && memcmp(buffer, utf16le_bom, 2) == 0) {
        memmove(buffer, buffer + 2, len - 2 + 1);
        return UTF16LE_BOM_FOUND;
    } else if (len >= 2 && memcmp(buffer, utf16be_bom, 2) == 0) {
        memmove(buffer, buffer + 2, len - 2 + 1);
        return UTF16BE_BOM_FOUND;
    }
    return NO_BOM;
}

handle_t MemAlloc(long size) {
    handle_t mem = malloc(size);
//    printf("Alloc (%d) %llx\n", size, mem);
    memset(mem, 0, size);
    return mem;
}

void MemFree(handle_t mem) {
//    printf("Free %llx\n", mem);
    free(mem);
}

void Com_Quit(void) {
    Com_ServerWorkerShutdown();
    if (!Cvar_Integer("dedicated", 0)) {
        /* Frame-limited runs are diagnostics; writing them would persist command-line cvars into the user config. */
        if (Cvar_Integer("com_frame_limit", 0) <= 0)
            Cvar_WriteConfig(Cvar_String("config", ""));
        CL_Shutdown();
    }
    SV_Shutdown();
    NET_Shutdown();
    FS_Shutdown();
    Sys_Quit();
}

void COM_InitArgv(int argc, cstring_t *argv) {
    int i;

    if (argc > MAX_NUM_ARGVS) {
        Com_Error(ERR_FATAL, "argc > MAX_NUM_ARGVS");
    }
    com_argc = argc;
    for (i = 0; i < argc; i++) {
        if (!argv[i] || strlen(argv[i]) >= MAX_ARG_CHARS) {
            com_argv[i] = "";
        } else {
            com_argv[i] = argv[i];
        }
    }
}

int COM_Argc(void) {
    return com_argc;
}

cstring_t COM_Argv(int arg) {
    if (arg < 0 || arg >= com_argc || !com_argv[arg]) {
        return "";
    }
    return com_argv[arg];
}

void COM_ClearArgv(int arg) {
    if (arg < 0 || arg >= com_argc || !com_argv[arg]) {
        return;
    }
    com_argv[arg] = "";
}

typedef struct {
    cstring_t name;
    uint32_t count;
} comMapMatchPrint_t;

static void Com_PrintMapCallback(cstring_t path, void *userData) {
    uint32_t *count = userData;

    fprintf(stderr, "%s\n", path);
    if (count) {
        (*count)++;
    }
}

static void Com_PrintMapMatchCallback(cstring_t path, void *userData) {
    comMapMatchPrint_t *matches = userData;

    if (!matches || !FS_MapBaseEquals(path, matches->name)) {
        return;
    }
    fprintf(stderr, "  %s\n", path);
    matches->count++;
}

#ifdef WOW
#include "stb_dbc.h"

/* AzerothCore supplies numeric map IDs; the client Map.dbc owns their MPQ directory names. */
static bool Com_WowMapPathForId(uint32_t map_id, string_t out, uint32_t out_size) {
    stbDbc_t h;
    uint8_t *data;
    uint32_t size = 0;

    if (!out || !out_size)
        return false;
    out[0] = '\0';
    data = FS_ReadFile("DBFilesClient\\Map.dbc", &size);
    if (!Stb_DbcValid(data, size, &h) || h.fields < 2) {
        SAFE_DELETE(data, FS_FreeFile);
        return false;
    }
    {
        uint8_t const *record = Stb_DbcFindID(data, &h, map_id);
        if (record) {
            cstring_t dir = Stb_DbcString(Stb_DbcStrings(data, &h), h.string_size, Stb_DbcField(&h, record, 1));
            if (dir && *dir) {
                int written = snprintf(out, out_size, "World/Maps/%s/%s.wdt", dir, dir);
                FS_FreeFile(data);
                return written > 0 && (uint32_t)written < out_size;
            }
        }
    }
    FS_FreeFile(data);
    return false;
}
#endif

bool Com_ResolveMapArgument(cstring_t arg, string_t out, uint32_t out_size) {
    fsMapResolve_t status;

#ifdef WOW
    if (arg && !strcmp(arg, "preview")) {
        /* UI sandbox: no real WDT — renderer shows black background. */
        snprintf(out, out_size, "%s", arg);
        return true;
    }
    if (arg && !strcmp(arg, "playercreate")) {
        uint32_t map_id = SV_PlayerCreateMap();

        if (map_id != ~0u && Com_WowMapPathForId(map_id, out, out_size))
            return true;
        fprintf(stderr, "Can't resolve selected character spawn map from playercreateinfo and Map.dbc\n");
        return false;
    }
    if (arg && *arg) {
        uint32_t map_id = 0;
        cstring_t p = arg;

        while (*p >= '0' && *p <= '9') {
            uint32_t digit = (uint32_t)(*p++ - '0');
            if (map_id > (~0u - digit) / 10)
                break;
            map_id = map_id * 10 + digit;
        }
        /* WoW server spawn data names maps by ID; Map.dbc owns the archive directory name. */
        if (!*p && Com_WowMapPathForId(map_id, out, out_size))
            return true;
    }
#endif
    status = FS_ResolveMapPath(arg, out, out_size);
    if (status == FS_MAP_RESOLVE_OK) {
        return true;
    }
    if (status == FS_MAP_RESOLVE_AMBIGUOUS) {
        comMapMatchPrint_t matches = { arg, 0 };

        fprintf(stderr, "Map name \"%s\" is ambiguous:\n", arg);
        FS_ListMaps(Com_PrintMapMatchCallback, &matches);
        return false;
    }
    fprintf(stderr, "Can't find map %s\n", arg ? arg : "");
    fprintf(stderr, "Run \"maps\" to list available maps.\n");
    return false;
}


static void Com_Maps_f(void) {
    uint32_t count = 0;

    FS_ListMaps(Com_PrintMapCallback, &count);
    fprintf(stderr, "%u maps\n", count);
}

static void Com_Path_f(void) {
    fprintf(stderr, "Current search path:\n");
    FOR_LOOP(i, MAX_GAME_DIRS) {
        if (gameDirs[i][0]) {
            fprintf(stderr, "%s\n", gameDirs[i]);
        }
    }
    FOR_LOOP(i, MAX_ARCHIVES) {
        if (archives[i]) {
            fprintf(stderr, "%s\n", archiveNames[i]);
        }
    }
}

static bool Com_DirExtensionMatches(cstring_t path, cstring_t extension) {
    char dotted[64];

    if (!extension || !*extension) {
        return true;
    }
    if (*extension == '.') {
        return FS_PathHasExtension(path, extension);
    }
    snprintf(dotted, sizeof(dotted), ".%s", extension);
    return FS_PathHasExtension(path, dotted);
}

static void Com_Dir_f(void) {
    cstring_t path = Cmd_Argc() > 1 ? Cmd_Argv(1) : "*";
    cstring_t extension = Cmd_Argc() > 2 ? Cmd_Argv(2) : NULL;
    char mask[MAX_PATHLEN * 2];
    sfileFindData_t findData;
    handle_t handle;
    uint32_t count = 0;

    if (strchr(path, '*')) {
        snprintf(mask, sizeof(mask), "%s", path);
    } else {
        snprintf(mask, sizeof(mask), "%s\\*", path);
    }
    handle = FS_FindFirstFile(mask, &findData);
    while (handle) {
        PATHSTR normalized;

        FS_NormalizePath(findData.cFileName, normalized, sizeof(normalized));
        if (Com_DirExtensionMatches(normalized, extension)) {
            fprintf(stderr, "%s\n", normalized);
            count++;
        }
        if (!FS_FindNextFile(handle, &findData)) {
            break;
        }
    }
    if (handle) {
        FS_FindClose(handle);
    }
    fprintf(stderr, "%u files\n", count);
}

static void Com_Map_f(void) {
    PATHSTR map;
    if (Cmd_Argc() < 2) { fprintf(stderr, "Usage: map <map>\n"); return; }
    if (!Com_ResolveMapArgument(Cmd_ArgsFrom(1), map, sizeof(map))) return;
    if (!Cvar_Integer("dedicated", 0)) {
        CL_SetGameplayBindings();
        CL_BeginLoadingMap(map);
    }
    SV_Map(map);
}

static void Com_LoadGame_f(void) {
    PATHSTR map;
    if (Cmd_Argc() != 2) { fprintf(stderr, "usage: load <name>\n"); return; }
    if (!SV_GetSaveMap(Cmd_Argv(1), map, sizeof(map))) return;
    if (!Cvar_Integer("dedicated", 0)) {
        CL_SetGameplayBindings();
        /* Q2 CL_Changing_f: plaque + ca_connected. Do not CL_Connect; Q2 SV_Map
         * ends with reconnect, and an already-connected client only sends "new". */
        CL_BeginLoadingMap(map);
    }
    /* Q2: ReadServerFile/ReadGame, then SV_Map(..., loadgame) which SpawnEntities,
     * ClearWorld, ReadLevel, then reconnect. SV_LoadGame maps so JASS main()
     * rebuilds registries, then ReadGame immediately — before PrepRefresh/begin.
     * SV_Map already sent loopback client_connect (the reconnect). */
    if (SV_LoadGame(Cmd_Argv(1), map) && !Cvar_Integer("dedicated", 0))
        CL_ControlGroupsLoad(Cmd_Argv(1));
}

/* Run the in-engine test registry and exit with the failure count.  Tests are
 * compiled into the game module only when it is built with -DBZ_TESTS; in a
 * production build the registry is empty and this reports zero tests. */
static void Com_Test_f(void) {
    /* Tests execute commands too; Cmd_Argv storage changes while the registry is running. */
    static char pattern[1024];
    cstring_t arg = Cmd_Argc() > 1 ? Cmd_Argv(1) : "*";
    snprintf(pattern, sizeof(pattern), "%s", arg);
    int failures = Test_Run(pattern);
    Sys_Exit(failures ? 1 : 0);
}

void Com_Init(int argc, cstring_t *argv) {
    COM_InitArgv(argc, argv);
    Cbuf_Init();
    Cvar_Init();
    FS_SetSheetHost(&MAKE(sheetHost_t,
        .ReadFile = FS_ReadFile,
        .FreeFile = FS_FreeFile,
        .MemAlloc = MemAlloc,
        .MemFree = MemFree,
    ));
    Key_Init();
    Cmd_AddCommand("map", Com_Map_f);
    Cmd_AddCommand("load", Com_LoadGame_f);
    Cmd_AddCommand("maps", Com_Maps_f);
    Cmd_AddCommand("path", Com_Path_f);
    Cmd_AddCommand("dir", Com_Dir_f);
    Cmd_AddCommand("test", Com_Test_f);
#if defined(BZ_EOS) && defined(BZ_TESTS)
    Cmd_AddCommand("online_acceptance", Online_Acceptance_f);
#endif
    Cvar_ApplyConfigCommandLine(argc, argv);
    Cbuf_AddEarlyCommands(false);
    Cbuf_Execute();
    FS_Init();
    {
        PATHSTR cfg;
        /* Shipped game defaults (bindings, per-game cvars): share/<game>/config.cfg. */
        snprintf(cfg, sizeof(cfg), "%s/%s/config.cfg", FS_BasePath(), BZ_GAME);
        Cvar_LoadConfig(cfg);
    }
    Cbuf_Execute();
    /* Writable user config (~/.local/share/<game>/config.cfg, or the
     * share/<game>/ copy when no writable home is available). */
    Cvar_LoadConfig(Cvar_String("config", ""));
    Cbuf_Execute();
    {
        PATHSTR cfg;
        FS_UserPath("autoexec.cfg", cfg, sizeof(cfg));
        Cvar_LoadConfig(cfg);
    }
    Cbuf_Execute();
    Cvar_Set("map", "");
    Cvar_Set("connect", "");
    Cvar_ApplyCommandLine(argc, argv);
    Cbuf_AddEarlyCommands(true);
    Cbuf_Execute();
    Cvar_EndConfig();
    /* Leave generic +commands queued until client/UI modules register commands. */
}

void Com_Error(errorCode_t code, cstring_t fmt, ...) {
    va_list argptr;
    static char msg[MAXPRINTMSG];
    static bool recursive;

    if (recursive) {
        fprintf(stderr, "recursive error after: %s", msg);
    }
    
    recursive = true;

    va_start(argptr,fmt);
    vsnprintf(msg,sizeof(msg),fmt,argptr);
    va_end(argptr);
    
    switch (code) {
        case ERR_QUIT:
//            CL_Drop ();
            recursive = false;
//            longjmp (abortframe, -1);
            break;
        case ERR_DROP:
            break;
        default:
            break;
    }
    
    fprintf(stderr, "%s", msg);
}
