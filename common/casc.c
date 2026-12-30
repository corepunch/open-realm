/* Read-only engine archive API backed by one local CascLib storage. */
#ifdef HAVE_CASC
#ifndef CASC_SEPARATE_BACKEND

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <CascLib.h>

#include "mpq.h"

enum { CASC_ARCHIVE_MAGIC = 0x43415243u, CASC_FILE_MAGIC = 0x4346494cu, CASC_FIND_MAGIC = 0x4346494eu };

typedef struct {
    HANDLE storage;
    uint32_t references;
} cascStorage_t;

typedef struct {
    uint32_t magic;
    cascStorage_t *owner;
    char *prefix;
} cascArchive_t;

typedef struct {
    uint32_t magic;
    cascStorage_t *owner;
    HANDLE file;
} cascFile_t;

typedef struct {
    uint32_t magic;
    cascStorage_t *owner;
    HANDLE find;
    char *prefix;
} cascFind_t;

static cascArchive_t *CASC_Archive(handle_t handle) {
    cascArchive_t *archive = (cascArchive_t *)handle;
    return archive && archive->magic == CASC_ARCHIVE_MAGIC ? archive : NULL;
}

static cascFile_t *CASC_File(handle_t handle) {
    cascFile_t *file = (cascFile_t *)handle;
    return file && file->magic == CASC_FILE_MAGIC ? file : NULL;
}

static cascFind_t *CASC_Find(handle_t handle) {
    cascFind_t *find = (cascFind_t *)handle;
    return find && find->magic == CASC_FIND_MAGIC ? find : NULL;
}

static void CASC_Retain(cascStorage_t *owner) {
    if (owner) owner->references++;
}

static char *CASC_Duplicate(cstring_t text) {
    size_t length = text ? strlen(text) : 0;
    char *copy = (char *)malloc(length + 1);
    if (copy) memcpy(copy, text ? text : "", length + 1);
    return copy;
}

static bool CASC_Release(cascStorage_t *owner) {
    bool result = true;
    if (!owner || !owner->references) return false;
    if (--owner->references == 0) {
        result = CascCloseStorage(owner->storage);
        free(owner);
    }
    return result;
}

/* Engine paths and archive prefixes use both slash styles; CascLib paths use backslashes. */
static bool CASC_AppendPathPart(char *out, size_t capacity, size_t *length, cstring_t part) {
    bool separator = *length > 0 && out[*length - 1] == '\\';
    if (!part) return true;
    for (size_t i = 0; part[i]; i++) {
        char ch = part[i];
        if (ch == '/' || ch == '\\') {
            if (*length && !separator) {
                if (*length + 1 >= capacity) return false;
                out[(*length)++] = '\\';
            }
            separator = true;
        } else {
            if (*length + 1 >= capacity) return false;
            out[(*length)++] = ch;
            separator = false;
        }
    }
    return true;
}

/* Output is bounded by the CascLib/MAX_PATH contract and has no per-lookup allocation. */
static bool CASC_JoinPath(char *out, size_t capacity, cstring_t prefix, cstring_t path) {
    size_t length = 0;
    if (!out || !capacity) return false;
    out[0] = '\0';
    if (!CASC_AppendPathPart(out, capacity, &length, prefix)) return false;
    if (length && path && *path) {
        if (length + 1 >= capacity) return false;
        out[length++] = '\\';
    }
    if (!CASC_AppendPathPart(out, capacity, &length, path)) return false;
    out[length] = '\0';
    return true;
}

static void CASC_CopyFindData(sfileFindData_t *out, CASC_FIND_DATA const *in, cstring_t prefix) {
    char name[MAX_PATH];
    size_t prefix_size = prefix ? strlen(prefix) : 0;
    if (!out || !in) return;
    snprintf(name, sizeof(name), "%s", in->szFileName);
    for (char *p = name; *p; p++) if (*p == '/') *p = '\\';
    if (prefix_size && !strncasecmp(name, prefix, prefix_size) &&
        (name[prefix_size] == '\\' || name[prefix_size] == '\0')) {
        char *relative = name + prefix_size;
        while (*relative == '\\') relative++;
        memmove(name, relative, strlen(relative) + 1);
    }
    memset(out, 0, sizeof(*out));
    snprintf(out->cFileName, sizeof(out->cFileName), "%s", name);
    out->szPlainName = out->cFileName;
    out->dwFileSize = (uint32_t)in->FileSize;
}

bool SFileOpenArchive(cstring_t filename, uint32_t priority, uint32_t flags, handle_t *archive) {
    CASC_OPEN_STORAGE_ARGS args = {};
    cascStorage_t *owner;
    cascArchive_t *root;
    (void)priority;
    (void)flags;
    if (!filename || !*filename || !archive) return false;
    *archive = NULL;
    owner = (cascStorage_t *)calloc(1, sizeof(*owner));
    if (!owner) return false;
    args.Size = sizeof(args);
    args.szLocalPath = filename;
    if (!CascOpenStorageEx(NULL, &args, false, &owner->storage)) {
        free(owner);
        return false;
    }
    root = (cascArchive_t *)calloc(1, sizeof(*root));
    if (!root) {
        CascCloseStorage(owner->storage);
        free(owner);
        return false;
    }
    owner->references = 1;
    root->magic = CASC_ARCHIVE_MAGIC;
    root->owner = owner;
    *archive = root;
    return true;
}

bool SFileOpenArchiveView(handle_t storage_handle, cstring_t prefix, handle_t *archive) {
    cascArchive_t *base = CASC_Archive(storage_handle);
    cascArchive_t *view;
    char normalized[MAX_PATH];
    if (!base || !archive || !prefix) return false;
    *archive = NULL;
    if (!CASC_JoinPath(normalized, sizeof(normalized), base->prefix, prefix)) return false;
    view = (cascArchive_t *)calloc(1, sizeof(*view));
    if (!view) return false;
    view->prefix = CASC_Duplicate(normalized);
    if (!view->prefix) { free(view); return false; }
    view->magic = CASC_ARCHIVE_MAGIC;
    view->owner = base->owner;
    CASC_Retain(view->owner);
    *archive = view;
    return true;
}

bool SFileOpenArchiveFromMemory(void const *data, uint32_t size, uint32_t flags, handle_t *archive) {
    (void)data; (void)size; (void)flags; (void)archive;
    return false;
}

bool SFileCloseArchive(handle_t handle) {
    cascArchive_t *archive = CASC_Archive(handle);
    bool result;
    if (!archive) return false;
    archive->magic = 0;
    result = CASC_Release(archive->owner);
    free(archive->prefix);
    free(archive);
    return result;
}

bool SFileCreateArchive(cstring_t filename, uint32_t flags, uint32_t maxFiles, handle_t *archive) {
    (void)filename; (void)flags; (void)maxFiles; (void)archive;
    return false;
}

bool SFileAddFile(handle_t archive, cstring_t sourceFile, cstring_t archivedName) {
    (void)archive; (void)sourceFile; (void)archivedName;
    return false;
}

bool SFileAddFileFromBuffer(handle_t archive, cstring_t archivedName, void const *data, uint32_t size) {
    (void)archive; (void)archivedName; (void)data; (void)size;
    return false;
}

bool SFileOpenFileEx(handle_t archive_handle, cstring_t fileName, uint32_t searchScope, handle_t *file) {
    cascArchive_t *archive = CASC_Archive(archive_handle);
    cascFile_t *opened;
    HANDLE casc_file = NULL;
    char path[MAX_PATH];
    (void)searchScope;
    if (!archive || !fileName || !file) return false;
    *file = NULL;
    if (!CASC_JoinPath(path, sizeof(path), archive->prefix, fileName) || !*path) return false;
    if (!CascOpenFile(archive->owner->storage, path, 0, CASC_OPEN_BY_NAME, &casc_file)) return false;
    opened = (cascFile_t *)calloc(1, sizeof(*opened));
    if (!opened) { CascCloseFile(casc_file); return false; }
    opened->file = casc_file;
    opened->magic = CASC_FILE_MAGIC;
    opened->owner = archive->owner;
    CASC_Retain(opened->owner);
    *file = opened;
    return true;
}

bool SFileOpenFileFromArchiveMemory(uint8_t *data, uint32_t size, cstring_t fileName, uint32_t searchScope, handle_t *file) {
    (void)data; (void)size; (void)fileName; (void)searchScope; (void)file;
    return false;
}

bool SFileCloseFile(handle_t handle) {
    cascFile_t *file = CASC_File(handle);
    bool result;
    if (!file) return false;
    file->magic = 0;
    result = CascCloseFile(file->file);
    CASC_Release(file->owner);
    free(file);
    return result;
}

bool SFileReadFile(handle_t handle, void *buffer, uint32_t toRead, uint32_t *bytesRead, void *overlapped) {
    cascFile_t *file = CASC_File(handle);
    DWORD read = 0;
    bool result;
    (void)overlapped;
    if (bytesRead) *bytesRead = 0;
    if (!file) return false;
    result = CascReadFile(file->file, buffer, toRead, &read);
    if (bytesRead) *bytesRead = read;
    return result;
}

uint32_t SFileGetFileSize(handle_t handle, uint32_t *highSize) {
    cascFile_t *file = CASC_File(handle);
    ULONGLONG size = 0;
    if (highSize) *highSize = 0;
    if (!file || !CascGetFileSize64(file->file, &size)) return 0;
    /* This API's UINT32_MAX value is also its invalid-position sentinel. */
    if ((uint32_t)size == SFILE_INVALID_POS || (!highSize && size > UINT32_MAX)) {
        if (highSize) *highSize = 0;
        return 0;
    }
    if (highSize) *highSize = (uint32_t)(size >> 32);
    return (uint32_t)size;
}

uint32_t SFileSetFilePointer(handle_t handle, int32_t distance, int32_t *distanceHigh, uint32_t moveMethod) {
    cascFile_t *file = CASC_File(handle);
    LONGLONG move = distance;
    ULONGLONG position = 0;
    if (!file) return SFILE_INVALID_POS;
    if (distanceHigh) {
        uint64_t bits = ((uint64_t)(uint32_t)*distanceHigh << 32) | (uint32_t)distance;
        memcpy(&move, &bits, sizeof(move));
    }
    if (!CascSetFilePointer64(file->file, move, &position, moveMethod)) return SFILE_INVALID_POS;
    if (distanceHigh) *distanceHigh = (int32_t)(position >> 32);
    return (uint32_t)position;
}

bool SFileExtractFile(handle_t archive, cstring_t toExtract, cstring_t extracted, uint32_t flags) {
    handle_t file = NULL;
    FILE *out;
    uint8_t buf[65536];
    bool ok = true;
    (void)flags;
    if (!SFileOpenFileEx(archive, toExtract, SFILE_OPEN_FROM_MPQ, &file)) return false;
    out = fopen(extracted, "wb");
    if (!out) {
        SFileCloseFile(file);
        return false;
    }
    for (;;) {
        uint32_t read = 0;
        if (!SFileReadFile(file, buf, sizeof(buf), &read, NULL)) { ok = false; break; }
        if (!read) break;
        if (fwrite(buf, 1, read, out) != read) { ok = false; break; }
    }
    if (fclose(out) != 0) ok = false;
    if (!SFileCloseFile(file)) ok = false;
    return ok;
}

handle_t SFileFindFirstFile(handle_t archive_handle, cstring_t mask, sfileFindData_t *findData, cstring_t listFile) {
    cascArchive_t *archive = CASC_Archive(archive_handle);
    cascFind_t *find;
    CASC_FIND_DATA data = {};
    HANDLE casc_find;
    char full_mask[MAX_PATH];
    (void)listFile;
    if (!archive || !mask || !findData) return NULL;
    if (!CASC_JoinPath(full_mask, sizeof(full_mask), archive->prefix, mask) || !*full_mask) return NULL;
    casc_find = CascFindFirstFile(archive->owner->storage, full_mask, &data, NULL);
    if (!casc_find) return NULL;
    find = (cascFind_t *)calloc(1, sizeof(*find));
    if (!find) { CascFindClose(casc_find); return NULL; }
    find->find = casc_find;
    find->prefix = CASC_Duplicate(archive->prefix ? archive->prefix : "");
    if (!find->prefix) {
        CascFindClose(find->find);
        free(find);
        return NULL;
    }
    find->magic = CASC_FIND_MAGIC;
    find->owner = archive->owner;
    CASC_Retain(find->owner);
    CASC_CopyFindData(findData, &data, find->prefix);
    return find;
}

bool SFileFindNextFile(handle_t handle, sfileFindData_t *findData) {
    cascFind_t *find = CASC_Find(handle);
    CASC_FIND_DATA data = {};
    if (!find || !findData || !CascFindNextFile(find->find, &data)) return false;
    CASC_CopyFindData(findData, &data, find->prefix);
    return true;
}

bool SFileFindClose(handle_t handle) {
    cascFind_t *find = CASC_Find(handle);
    bool result;
    if (!find) return false;
    find->magic = 0;
    result = CascFindClose(find->find);
    CASC_Release(find->owner);
    free(find->prefix);
    free(find);
    return result;
}

#endif /* !CASC_SEPARATE_BACKEND */
#endif /* HAVE_CASC */
