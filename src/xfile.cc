#include "xfile.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

#include "file_find.h"

namespace fallout {

typedef enum XFileEnumerationEntryType {
    XFILE_ENUMERATION_ENTRY_TYPE_FILE,
    XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY,
    XFILE_ENUMERATION_ENTRY_TYPE_DFILE,
} XFileEnumerationEntryType;

typedef struct XListEnumerationContext {
    char name[COMPAT_MAX_PATH];
    unsigned char type;
    XList* xlist;
} XListEnumerationContext;

typedef bool(XListEnumerationHandler)(XListEnumerationContext* context);

static bool xlistEnumerate(const char* pattern, XListEnumerationHandler* handler, XList* xlist);
static int xlistCompareFileNames(const void* left, const void* right);
static void xlistSortRange(XList* xlist, int start);
static int xbaseMakeDirectory(const char* path);
static void xbaseCloseAll();
static void xbaseExitHandler(void);
static bool xlistEnumerateHandler(XListEnumerationContext* context);

static bool xfileFindSoundFileInDirectory(const char* basePath, const char* categoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount, char* dest, size_t destSize);
static bool xfileFindSoundFileInDBase(DBase* dbase, const char* categoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount, char* dest, size_t destSize);

// 0x6B24D0
static XBase* gXbaseHead;

// 0x6B24D4
static bool gXbaseExitHandlerRegistered;

// 0x4DED6C
int xfileClose(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 112

    int rc;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        rc = dfileClose(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        rc = gzclose(stream->gzfile);
        break;
    default:
        rc = fclose(stream->file);
        break;
    }

    memset(stream, 0, sizeof(*stream));

    free(stream);

    return rc;
}

// 0x4DEE2C
XFile* xfileOpen(const char* filePath, const char* mode)
{
    assert(filePath); // "filename", "xfile.c", 162
    assert(mode); // "mode", "xfile.c", 163

    XFile* stream = (XFile*)malloc(sizeof(*stream));
    if (stream == nullptr) {
        return nullptr;
    }

    memset(stream, 0, sizeof(*stream));

    // NOTE: Compiled code uses different lengths.
    char drive[COMPAT_MAX_DRIVE];
    char dir[COMPAT_MAX_DIR];
    compat_splitpath(filePath, drive, dir, nullptr, nullptr);

    char path[COMPAT_MAX_PATH];
    if (drive[0] != '\0' || dir[0] == '\\' || dir[0] == '/' || dir[0] == '.') {
        // [filePath] is an absolute path. Attempt to open as plain stream.
        stream->file = compat_fopen(filePath, mode);
        if (stream->file == nullptr) {
            free(stream);
            return nullptr;
        }

        stream->type = XFILE_TYPE_FILE;
        snprintf(path, sizeof(path), "%s", filePath);
    } else {
        // [filePath] is a relative path. Loop thru open xbases and attempt to
        // open [filePath] from appropriate xbase.
        XBase* curr = gXbaseHead;
        while (curr != nullptr) {
            if (curr->isDbase) {
                // Attempt to open dfile stream from dbase.
                stream->dfile = dfileOpen(curr->dbase, filePath, mode);
                if (stream->dfile != nullptr) {
                    stream->type = XFILE_TYPE_DFILE;
                    snprintf(path, sizeof(path), "%s", filePath);
                    break;
                }
            } else {
                // Build path relative to directory-based xbase.
                snprintf(path, sizeof(path), "%s\\%s", curr->path, filePath);

                // Attempt to open plain stream.
                stream->file = compat_fopen(path, mode);
                if (stream->file != nullptr) {
                    stream->type = XFILE_TYPE_FILE;
                    break;
                }
            }
            curr = curr->next;
        }

        if (stream->file == nullptr) {
            // File was not opened during the loop above. Attempt to open file
            // relative to the current working directory.
            stream->file = compat_fopen(filePath, mode);
            if (stream->file == nullptr) {
                free(stream);
                return nullptr;
            }

            stream->type = XFILE_TYPE_FILE;
            snprintf(path, sizeof(path), "%s", filePath);
        }
    }

    if (stream->type == XFILE_TYPE_FILE) {
        // Opened file is a plain stream, which might be gzipped. In this case
        // first two bytes will contain magic numbers.
        int ch1 = fgetc(stream->file);
        int ch2 = fgetc(stream->file);
        if (ch1 == 0x1F && ch2 == 0x8B) {
            // File is gzipped. Close plain stream and reopen this file as
            // gzipped stream.
            fclose(stream->file);

            stream->type = XFILE_TYPE_GZFILE;
            stream->gzfile = compat_gzopen(path, mode);
        } else {
            // File is not gzipped.
            rewind(stream->file);
        }
    }

    return stream;
}

// Finds a sound file in mounted sources - the root folder is checked before its immediate subfolders.
bool xfileFindSoundFile(char* dest, size_t destSize, const char* categoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount)
{
    assert(dest);
    assert(destSize > 0);
    assert(categoryPath);
    assert(fileName);
    assert(extensions);
    assert(extensionsCount > 0);

    dest[0] = '\0';

    for (XBase* xbase = gXbaseHead; xbase != nullptr; xbase = xbase->next) {
        bool found;
        if (xbase->isDbase) {
            found = xfileFindSoundFileInDBase(xbase->dbase, categoryPath, fileName, alternateFileName, extensions, extensionsCount, dest, destSize);
        } else {
            found = xfileFindSoundFileInDirectory(xbase->path, categoryPath, fileName, alternateFileName, extensions, extensionsCount, dest, destSize);
        }

        if (found) {
            return true;
        }
    }

    // xfileOpen checks the current working directory after mounted sorces.
    return xfileFindSoundFileInDirectory(".", categoryPath, fileName, alternateFileName, extensions, extensionsCount, dest, destSize);
}

// Searches the fission.cfg declared sound folder and its immediate subfolders.
bool xfileFindSoundFileInPath(char* dest, size_t destSize, const char* directoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount)
{
    assert(directoryPath);
    return xfileFindSoundFileInDirectory(directoryPath, "", fileName, alternateFileName, extensions, extensionsCount, dest, destSize);
}

static bool xfileFindSoundFileInDirectory(const char* basePath, const char* categoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount, char* dest, size_t destSize)
{
    char category[COMPAT_MAX_PATH];
    char pattern[COMPAT_MAX_PATH];
    DirectoryFileFindData findData;

    if (snprintf(category, sizeof(category), "%s", categoryPath) >= (int)sizeof(category)) {
        return false;
    }

    for (char* p = category; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\\';
        }
    }
    size_t categoryLength = strlen(category);
    while (categoryLength > 0 && category[categoryLength - 1] == '\\') {
        category[--categoryLength] = '\0';
    }

    // Check files directly inside the category folder first.
    for (int extIndex = 0; extIndex < extensionsCount; extIndex++) {
        for (int nameIndex = 0; nameIndex < (alternateFileName != nullptr && compat_stricmp(fileName, alternateFileName) != 0 ? 2 : 1); nameIndex++) {
            const char* name = nameIndex == 0 ? fileName : alternateFileName;
            char candidate[COMPAT_MAX_FNAME + COMPAT_MAX_EXT + 2];
            char path[COMPAT_MAX_PATH];
            int pathLength;

            snprintf(candidate, sizeof(candidate), "%s%s", name, extensions[extIndex]);
            if (category[0] != '\0') {
                pathLength = snprintf(path, sizeof(path), "%s\\%s\\%s", basePath, category, candidate);
            } else {
                pathLength = snprintf(path, sizeof(path), "%s\\%s", basePath, candidate);
            }
            if (pathLength < 0 || pathLength >= (int)sizeof(path)) {
                continue;
            }

            FILE* stream = compat_fopen(path, "rb");
            if (stream == nullptr) {
                continue;
            }
            fclose(stream);

            // Make relative paths explicit so xfileOpen does not search other sources again.
            bool hasDrive = path[1] == ':';
            int destLength;
            if (path[0] != '/' && path[0] != '\\' && path[0] != '.' && !hasDrive) {
                destLength = snprintf(dest, destSize, "./%s", path);
            } else {
                destLength = snprintf(dest, destSize, "%s", path);
            }
            if (destLength < 0 || (size_t)destLength >= destSize) {
                dest[0] = '\0';
                continue;
            }
            return true;
        }
    }

    // Then check files directly inside each immediate subfolder.
    if (category[0] != '\0') {
        int patternLength = snprintf(pattern, sizeof(pattern), "%s\\%s\\*", basePath, category);
        if (patternLength < 0 || patternLength >= (int)sizeof(pattern)) {
            return false;
        }
    } else {
        int patternLength = snprintf(pattern, sizeof(pattern), "%s\\*", basePath);
        if (patternLength < 0 || patternLength >= (int)sizeof(pattern)) {
            return false;
        }
    }
    compat_windows_path_to_native(pattern);

    if (fileFindFirst(pattern, &findData)) {
        do {
            if (!fileFindIsDirectory(&findData)) {
                continue;
            }

            char* directoryName = fileFindGetName(&findData);
            if (strcmp(directoryName, ".") == 0 || strcmp(directoryName, "..") == 0) {
                continue;
            }

            char childCategory[COMPAT_MAX_PATH];
            int childLength;
            if (category[0] != '\0') {
                childLength = snprintf(childCategory, sizeof(childCategory), "%s\\%s", category, directoryName);
            } else {
                childLength = snprintf(childCategory, sizeof(childCategory), "%s", directoryName);
            }
            if (childLength < 0 || childLength >= (int)sizeof(childCategory)) {
                continue;
            }

            for (int extIndex = 0; extIndex < extensionsCount; extIndex++) {
                for (int nameIndex = 0; nameIndex < (alternateFileName != nullptr && compat_stricmp(fileName, alternateFileName) != 0 ? 2 : 1); nameIndex++) {
                    const char* name = nameIndex == 0 ? fileName : alternateFileName;
                    char candidate[COMPAT_MAX_FNAME + COMPAT_MAX_EXT + 2];
                    char path[COMPAT_MAX_PATH];
                    snprintf(candidate, sizeof(candidate), "%s%s", name, extensions[extIndex]);

                    int pathLength = snprintf(path, sizeof(path), "%s\\%s\\%s", basePath, childCategory, candidate);
                    if (pathLength < 0 || pathLength >= (int)sizeof(path)) {
                        continue;
                    }

                    FILE* stream = compat_fopen(path, "rb");
                    if (stream == nullptr) {
                        continue;
                    }
                    fclose(stream);

                    bool hasDrive = path[1] == ':';
                    int destLength;
                    if (path[0] != '/' && path[0] != '\\' && path[0] != '.' && !hasDrive) {
                        destLength = snprintf(dest, destSize, "./%s", path);
                    } else {
                        destLength = snprintf(dest, destSize, "%s", path);
                    }
                    if (destLength < 0 || (size_t)destLength >= destSize) {
                        dest[0] = '\0';
                        continue;
                    }

                    findFindClose(&findData);
                    return true;
                }
            }
        } while (fileFindNext(&findData));
    }

    findFindClose(&findData);
    return false;
}

static bool xfileFindSoundFileInDBase(DBase* dbase, const char* categoryPath, const char* fileName, const char* alternateFileName, const char* const* extensions, int extensionsCount, char* dest, size_t destSize)
{
    char category[COMPAT_MAX_PATH];
    char prefix[COMPAT_MAX_PATH];

    if (snprintf(category, sizeof(category), "%s", categoryPath) >= (int)sizeof(category)) {
        return false;
    }
    for (char* p = category; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\\';
        }
    }
    size_t categoryLength = strlen(category);
    while (categoryLength > 0 && category[categoryLength - 1] == '\\') {
        category[--categoryLength] = '\0';
    }
    if (snprintf(prefix, sizeof(prefix), "%s\\", category) >= (int)sizeof(prefix)) {
        return false;
    }

    // Check the category root before looking at any subfolders.
    for (int extIndex = 0; extIndex < extensionsCount; extIndex++) {
        for (int nameIndex = 0; nameIndex < (alternateFileName != nullptr && compat_stricmp(fileName, alternateFileName) != 0 ? 2 : 1); nameIndex++) {
            const char* name = nameIndex == 0 ? fileName : alternateFileName;
            char candidatePath[COMPAT_MAX_PATH];
            int pathLength = snprintf(candidatePath, sizeof(candidatePath), "%s%s%s", prefix, name, extensions[extIndex]);
            if (pathLength < 0 || pathLength >= (int)sizeof(candidatePath)) {
                continue;
            }

            DFile* stream = dfileOpen(dbase, candidatePath, "rb");
            if (stream == nullptr) {
                continue;
            }
            dfileClose(stream);

            int destLength = snprintf(dest, destSize, "%s", candidatePath);
            if (destLength < 0 || (size_t)destLength >= destSize) {
                dest[0] = '\0';
                return false;
            }
            return true;
        }
    }

    // DAT entries are sorted, each immediate child folder is encountered together.
    char previousFolder[COMPAT_MAX_FNAME] = "";
    size_t prefixLength = strlen(prefix);
    for (int entryIndex = 0; entryIndex < dbase->entriesLength; entryIndex++) {
        char entryPath[COMPAT_MAX_PATH];
        snprintf(entryPath, sizeof(entryPath), "%s", dbase->entries[entryIndex].path);
        for (char* p = entryPath; *p != '\0'; p++) {
            if (*p == '/') {
                *p = '\\';
            }
        }

        bool matchesPrefix = true;
        for (size_t index = 0; index < prefixLength; index++) {
            if (entryPath[index] == '\0' || tolower((unsigned char)entryPath[index]) != tolower((unsigned char)prefix[index])) {
                matchesPrefix = false;
                break;
            }
        }
        if (!matchesPrefix) {
            continue;
        }

        const char* remainder = entryPath + prefixLength;
        const char* separator = strchr(remainder, '\\');
        if (separator == nullptr || separator == remainder) {
            continue;
        }

        size_t folderLength = (size_t)(separator - remainder);
        if (folderLength >= sizeof(previousFolder)) {
            continue;
        }

        char folderName[COMPAT_MAX_FNAME];
        memcpy(folderName, remainder, folderLength);
        folderName[folderLength] = '\0';
        if (compat_stricmp(folderName, previousFolder) == 0) {
            continue;
        }
        snprintf(previousFolder, sizeof(previousFolder), "%s", folderName);

        for (int extIndex = 0; extIndex < extensionsCount; extIndex++) {
            for (int nameIndex = 0; nameIndex < (alternateFileName != nullptr && compat_stricmp(fileName, alternateFileName) != 0 ? 2 : 1); nameIndex++) {
                const char* name = nameIndex == 0 ? fileName : alternateFileName;
                char candidatePath[COMPAT_MAX_PATH];
                int pathLength = snprintf(candidatePath, sizeof(candidatePath), "%s%s\\%s%s", prefix, folderName, name, extensions[extIndex]);
                if (pathLength < 0 || pathLength >= (int)sizeof(candidatePath)) {
                    continue;
                }

                DFile* stream = dfileOpen(dbase, candidatePath, "rb");
                if (stream == nullptr) {
                    continue;
                }
                dfileClose(stream);

                int destLength = snprintf(dest, destSize, "%s", candidatePath);
                if (destLength < 0 || (size_t)destLength >= destSize) {
                    dest[0] = '\0';
                    return false;
                }
                return true;
            }
        }
    }

    return false;
}

// 0x4DF11C
int xfilePrintFormatted(XFile* stream, const char* format, ...)
{
    assert(format); // "format", "xfile.c", 305

    va_list args;
    va_start(args, format);

    int rc = xfilePrintFormattedArgs(stream, format, args);

    va_end(args);

    return rc;
}

// [vfprintf].
//
// 0x4DF1AC
int xfilePrintFormattedArgs(XFile* stream, const char* format, va_list args)
{
    assert(stream); // "stream", "xfile.c", 332
    assert(format); // "format", "xfile.c", 333

    int rc;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        rc = dfilePrintFormattedArgs(stream->dfile, format, args);
        break;
    case XFILE_TYPE_GZFILE:
        rc = gzvprintf(stream->gzfile, format, args);
        break;
    default:
        rc = vfprintf(stream->file, format, args);
        break;
    }

    return rc;
}

// 0x4DF22C
int xfileReadChar(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 354

    int ch;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        ch = dfileReadChar(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        ch = gzgetc(stream->gzfile);
        break;
    default:
        ch = fgetc(stream->file);
        break;
    }

    return ch;
}

// 0x4DF280
char* xfileReadString(char* string, int size, XFile* stream)
{
    assert(string); // "s", "xfile.c", 375
    assert(size); // "n", "xfile.c", 376
    assert(stream); // "stream", "xfile.c", 377

    char* result;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        result = dfileReadString(string, size, stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        result = compat_gzgets(stream->gzfile, string, size);
        break;
    default:
        result = compat_fgets(string, size, stream->file);
        break;
    }

    return result;
}

// 0x4DF320
int xfileWriteChar(int ch, XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 399

    int rc;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        rc = dfileWriteChar(ch, stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        rc = gzputc(stream->gzfile, ch);
        break;
    default:
        rc = fputc(ch, stream->file);
        break;
    }

    return rc;
}

// 0x4DF380
int xfileWriteString(const char* string, XFile* stream)
{
    assert(string); // "s", "xfile.c", 421
    assert(stream); // "stream", "xfile.c", 422

    int rc;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        rc = dfileWriteString(string, stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        rc = gzputs(stream->gzfile, string);
        break;
    default:
        rc = fputs(string, stream->file);
        break;
    }

    return rc;
}

// 0x4DF44C
size_t xfileRead(void* ptr, size_t size, size_t count, XFile* stream)
{
    assert(ptr); // "ptr", "xfile.c", 421
    assert(stream); // "stream", "xfile.c", 422

    size_t elementsRead;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        elementsRead = dfileRead(ptr, size, count, stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        // FIXME: There is a bug in the return value. Both [dfileRead] and
        // [fread] returns number of elements read, but [gzwrite] have no such
        // concept, it works with bytes, and returns number of bytes read.
        // Depending on the [size] and [count] parameters this function can
        // return wrong result.
        elementsRead = gzread(stream->gzfile, ptr, size * count);
        break;
    default:
        elementsRead = fread(ptr, size, count, stream->file);
        break;
    }

    return elementsRead;
}

// 0x4DF4E8
size_t xfileWrite(const void* ptr, size_t size, size_t count, XFile* stream)
{
    assert(ptr); // "ptr", "xfile.c", 504
    assert(stream); // "stream", "xfile.c", 505

    size_t elementsWritten;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        elementsWritten = dfileWrite(ptr, size, count, stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        // FIXME: There is a bug in the return value. [fwrite] returns number
        // of elements written (while [dfileWrite] does not support writing at
        // all), but [gzwrite] have no such concept, it works with bytes, and
        // returns number of bytes written. Depending on the [size] and [count]
        // parameters this function can return wrong result.
        elementsWritten = gzwrite(stream->gzfile, ptr, size * count);
        break;
    default:
        elementsWritten = fwrite(ptr, size, count, stream->file);
        break;
    }

    return elementsWritten;
}

// 0x4DF5D8
int xfileSeek(XFile* stream, long offset, int origin)
{
    assert(stream); // "stream", "xfile.c", 547

    int result;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        result = dfileSeek(stream->dfile, offset, origin);
        break;
    case XFILE_TYPE_GZFILE:
        result = gzseek(stream->gzfile, offset, origin);
        break;
    default:
        result = fseek(stream->file, offset, origin);
        break;
    }

    return result;
}

// 0x4DF690
long xfileTell(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 588

    long pos;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        pos = dfileTell(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        pos = gztell(stream->gzfile);
        break;
    default:
        pos = ftell(stream->file);
        break;
    }

    return pos;
}

// 0x4DF6E4
void xfileRewind(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 608

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        dfileRewind(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        gzrewind(stream->gzfile);
        break;
    default:
        rewind(stream->file);
        break;
    }
}

// 0x4DF780
int xfileEof(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 648

    int rc;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        rc = dfileEof(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        rc = gzeof(stream->gzfile);
        break;
    default:
        rc = feof(stream->file);
        break;
    }

    return rc;
}

// 0x4DF828
long xfileGetSize(XFile* stream)
{
    assert(stream); // "stream", "xfile.c", 690

    long fileSize;

    switch (stream->type) {
    case XFILE_TYPE_DFILE:
        fileSize = dfileGetSize(stream->dfile);
        break;
    case XFILE_TYPE_GZFILE:
        fileSize = 0;
        break;
    default:
        fileSize = getFileSize(stream->file);
        break;
    }

    return fileSize;
}

// Closes all open xbases and opens a set of xbases specified by [paths].
//
// [paths] is a set of paths separated by semicolon. Can be NULL, in this case
// all open xbases are simply closed.
//
// 0x4DF878
bool xbaseReopenAll(char* paths)
{
    // NOTE: Uninline.
    xbaseCloseAll();

    if (paths != nullptr) {
        char* tok = strtok(paths, ";");
        while (tok != nullptr) {
            if (!xbaseOpen(tok)) {
                return false;
            }
            tok = strtok(nullptr, ";");
        }
    }

    return true;
}

// 0x4DF938
bool xbaseOpen(const char* path)
{
    assert(path); // "path", "xfile.c", 747

    // Register atexit handler so that underlying dbase (if any) can be
    // gracefully closed.
    if (!gXbaseExitHandlerRegistered) {
        atexit(xbaseExitHandler);
        gXbaseExitHandlerRegistered = true;
    }

    XBase* curr = gXbaseHead;
    XBase* prev = nullptr;
    while (curr != nullptr) {
        if (compat_stricmp(path, curr->path) == 0) {
            break;
        }

        prev = curr;
        curr = curr->next;
    }

    if (curr != nullptr) {
        if (prev != nullptr) {
            // Move found xbase to the top.
            prev->next = curr->next;
            curr->next = gXbaseHead;
            gXbaseHead = curr;
        }
        return true;
    }

    XBase* xbase = (XBase*)malloc(sizeof(*xbase));
    if (xbase == nullptr) {
        return false;
    }

    memset(xbase, 0, sizeof(*xbase));

    xbase->path = compat_strdup(path);
    if (xbase->path == nullptr) {
        free(xbase);
        return false;
    }

    DBase* dbase = dbaseOpen(path);
    if (dbase != nullptr) {
        xbase->isDbase = true;
        xbase->dbase = dbase;
        xbase->next = gXbaseHead;
        gXbaseHead = xbase;
        return true;
    }

    char workingDirectory[COMPAT_MAX_PATH];
    if (getcwd(workingDirectory, COMPAT_MAX_PATH) == nullptr) {
        free(xbase->path);
        free(xbase);
        return false;
    }

    if (chdir(path) == 0) {
        chdir(workingDirectory);
        xbase->next = gXbaseHead;
        gXbaseHead = xbase;
        return true;
    }

    // Cleanup if chdir(path) failed
    free(xbase->path);
    free(xbase);
    return false; // return false to trigger messages on game load
}

// 0x4DFB3C
static bool xlistEnumerate(const char* pattern, XListEnumerationHandler* handler, XList* xlist)
{
    assert(pattern); // "filespec", "xfile.c", 845
    assert(handler); // "enumfunc", "xfile.c", 846

    DirectoryFileFindData directoryFileFindData;
    XListEnumerationContext context;

    context.xlist = xlist;

    char nativePattern[COMPAT_MAX_PATH];
    strcpy(nativePattern, pattern);
    compat_windows_path_to_native(nativePattern);

    char drive[COMPAT_MAX_DRIVE];
    char dir[COMPAT_MAX_DIR];
    char fileName[COMPAT_MAX_FNAME];
    char extension[COMPAT_MAX_EXT];
    compat_splitpath(nativePattern, drive, dir, fileName, extension);
    if (drive[0] != '\0' || dir[0] == '\\' || dir[0] == '/' || dir[0] == '.') {
        if (fileFindFirst(nativePattern, &directoryFileFindData)) {
            do {
                bool isDirectory = fileFindIsDirectory(&directoryFileFindData);
                char* entryName = fileFindGetName(&directoryFileFindData);

                if (isDirectory) {
                    if (strcmp(entryName, "..") == 0 || strcmp(entryName, ".") == 0) {
                        continue;
                    }

                    context.type = XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY;
                } else {
                    context.type = XFILE_ENUMERATION_ENTRY_TYPE_FILE;
                }

                compat_makepath(context.name, drive, dir, entryName, nullptr);

                if (!handler(&context)) {
                    break;
                }
            } while (fileFindNext(&directoryFileFindData));
        }
        return findFindClose(&directoryFileFindData);
    }

    XBase* xbase = gXbaseHead;
    while (xbase != nullptr) {
        if (xbase->isDbase) {
            DFileFindData dbaseFindData;
            if (dbaseFindFirstEntry(xbase->dbase, &dbaseFindData, pattern)) {
                context.type = XFILE_ENUMERATION_ENTRY_TYPE_DFILE;

                do {
                    strcpy(context.name, dbaseFindData.fileName);
                    if (!handler(&context)) {
                        return dbaseFindClose(xbase->dbase, &dbaseFindData);
                    }
                } while (dbaseFindNextEntry(xbase->dbase, &dbaseFindData));

                dbaseFindClose(xbase->dbase, &dbaseFindData);
            }
        } else {
            char path[COMPAT_MAX_PATH];
            snprintf(path, sizeof(path), "%s\\%s", xbase->path, pattern);
            compat_windows_path_to_native(path);

            if (fileFindFirst(path, &directoryFileFindData)) {
                do {
                    bool isDirectory = fileFindIsDirectory(&directoryFileFindData);
                    char* entryName = fileFindGetName(&directoryFileFindData);

                    if (isDirectory) {
                        if (strcmp(entryName, "..") == 0 || strcmp(entryName, ".") == 0) {
                            continue;
                        }

                        context.type = XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY;
                    } else {
                        context.type = XFILE_ENUMERATION_ENTRY_TYPE_FILE;
                    }

                    compat_makepath(context.name, drive, dir, entryName, nullptr);

                    if (!handler(&context)) {
                        break;
                    }
                } while (fileFindNext(&directoryFileFindData));
            }
            findFindClose(&directoryFileFindData);
        }
        xbase = xbase->next;
    }

    compat_splitpath(nativePattern, drive, dir, fileName, extension);
    if (fileFindFirst(nativePattern, &directoryFileFindData)) {
        do {
            bool isDirectory = fileFindIsDirectory(&directoryFileFindData);
            char* entryName = fileFindGetName(&directoryFileFindData);

            if (isDirectory) {
                if (strcmp(entryName, "..") == 0 || strcmp(entryName, ".") == 0) {
                    continue;
                }

                context.type = XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY;
            } else {
                context.type = XFILE_ENUMERATION_ENTRY_TYPE_FILE;
            }

            compat_makepath(context.name, drive, dir, entryName, nullptr);

            if (!handler(&context)) {
                break;
            }
        } while (fileFindNext(&directoryFileFindData));
    }
    return findFindClose(&directoryFileFindData);
}

static int xlistCompareFileNames(const void* left, const void* right)
{
    return compat_stricmp(*(const char**)left, *(const char**)right);
}

// Keep entries within one source deterministic without sorting across source
// boundaries, where the order is the mod precedence order.
static void xlistSortRange(XList* xlist, int start)
{
    int count = xlist->fileNamesLength - start;
    if (count > 1) {
        qsort(xlist->fileNames + start, count, sizeof(*xlist->fileNames), xlistCompareFileNames);
    }
}

// Enumerate files in the order in which their mounted sources should be
// applied: the working directory first, then mounted sources from lowest to
// highest priority. The normal xlistInit() remains highest-to-lowest for
// callers that only need an ordinary file listing.
static bool xlistEnumerateInLoadOrder(const char* pattern, XListEnumerationHandler* handler, XList* xlist)
{
    assert(pattern);
    assert(handler);

    char nativePattern[COMPAT_MAX_PATH];
    strcpy(nativePattern, pattern);
    compat_windows_path_to_native(nativePattern);

    char drive[COMPAT_MAX_DRIVE];
    char dir[COMPAT_MAX_DIR];
    char fileName[COMPAT_MAX_FNAME];
    char extension[COMPAT_MAX_EXT];
    compat_splitpath(nativePattern, drive, dir, fileName, extension);

    // Absolute and explicitly relative paths are direct filesystem paths in
    // xfileOpen() too, so retain the existing enumeration behaviour for them.
    if (drive[0] != '\0' || dir[0] == '\\' || dir[0] == '/' || dir[0] == '.') {
        return xlistEnumerate(pattern, handler, xlist);
    }

    XListEnumerationContext context;
    context.xlist = xlist;

    DirectoryFileFindData directoryFileFindData;

    // xfileOpen() searches mounted sources first and the working directory
    // last. Apply that lowest-priority working-directory copy first.
    int sourceStart = xlist->fileNamesLength;
    if (fileFindFirst(nativePattern, &directoryFileFindData)) {
        do {
            bool isDirectory = fileFindIsDirectory(&directoryFileFindData);
            char* entryName = fileFindGetName(&directoryFileFindData);

            if (isDirectory) {
                if (strcmp(entryName, "..") == 0 || strcmp(entryName, ".") == 0) {
                    continue;
                }
                context.type = XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY;
            } else {
                context.type = XFILE_ENUMERATION_ENTRY_TYPE_FILE;
            }

            compat_makepath(context.name, drive, dir, entryName, nullptr);
            if (!handler(&context)) {
                findFindClose(&directoryFileFindData);
                return false;
            }
        } while (fileFindNext(&directoryFileFindData));
        findFindClose(&directoryFileFindData);
    }
    xlistSortRange(xlist, sourceStart);

    // gXbaseHead is highest-priority first. Capture the chain, then walk it
    // backwards so later mods are applied after earlier mods.
    int xbaseCount = 0;
    for (XBase* xbase = gXbaseHead; xbase != nullptr; xbase = xbase->next) {
        xbaseCount++;
    }

    XBase** xbases = nullptr;
    if (xbaseCount > 0) {
        xbases = (XBase**)malloc(sizeof(*xbases) * xbaseCount);
        if (xbases == nullptr) {
            xlistFree(xlist);
            xlist->fileNamesLength = -1;
            return false;
        }

        int index = 0;
        for (XBase* xbase = gXbaseHead; xbase != nullptr; xbase = xbase->next) {
            xbases[index++] = xbase;
        }
    }

    for (int baseIndex = xbaseCount - 1; baseIndex >= 0; baseIndex--) {
        sourceStart = xlist->fileNamesLength;
        XBase* xbase = xbases[baseIndex];
        if (xbase->isDbase) {
            DFileFindData dbaseFindData;
            if (dbaseFindFirstEntry(xbase->dbase, &dbaseFindData, pattern)) {
                context.type = XFILE_ENUMERATION_ENTRY_TYPE_DFILE;
                do {
                    strcpy(context.name, dbaseFindData.fileName);
                    if (!handler(&context)) {
                        dbaseFindClose(xbase->dbase, &dbaseFindData);
                        free(xbases);
                        return false;
                    }
                } while (dbaseFindNextEntry(xbase->dbase, &dbaseFindData));
                dbaseFindClose(xbase->dbase, &dbaseFindData);
            }
        } else {
            char path[COMPAT_MAX_PATH];
            snprintf(path, sizeof(path), "%s\\%s", xbase->path, pattern);
            compat_windows_path_to_native(path);

            if (fileFindFirst(path, &directoryFileFindData)) {
                do {
                    bool isDirectory = fileFindIsDirectory(&directoryFileFindData);
                    char* entryName = fileFindGetName(&directoryFileFindData);

                    if (isDirectory) {
                        if (strcmp(entryName, "..") == 0 || strcmp(entryName, ".") == 0) {
                            continue;
                        }
                        context.type = XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY;
                    } else {
                        context.type = XFILE_ENUMERATION_ENTRY_TYPE_FILE;
                    }

                    compat_makepath(context.name, drive, dir, entryName, nullptr);
                    if (!handler(&context)) {
                        findFindClose(&directoryFileFindData);
                        free(xbases);
                        return false;
                    }
                } while (fileFindNext(&directoryFileFindData));
                findFindClose(&directoryFileFindData);
            }
        }
        xlistSortRange(xlist, sourceStart);
    }

    free(xbases);
    return xlist->fileNamesLength != -1;
}

// 0x4DFF28
bool xlistInit(const char* pattern, XList* xlist)
{
    xlistEnumerate(pattern, xlistEnumerateHandler, xlist);
    return xlist->fileNamesLength != -1;
}

bool xlistInitInLoadOrder(const char* pattern, XList* xlist)
{
    xlistEnumerateInLoadOrder(pattern, xlistEnumerateHandler, xlist);
    return xlist->fileNamesLength != -1;
}

// 0x4DFF48
void xlistFree(XList* xlist)
{
    assert(xlist); // "list", "xfile.c", 949

    for (int index = 0; index < xlist->fileNamesLength; index++) {
        if (xlist->fileNames[index] != nullptr) {
            free(xlist->fileNames[index]);
        }
    }

    free(xlist->fileNames);

    memset(xlist, 0, sizeof(*xlist));
}

// Recursively creates specified file path.
//
// 0x4DFFAC
static int xbaseMakeDirectory(const char* filePath)
{
    char workingDirectory[COMPAT_MAX_PATH];
    if (getcwd(workingDirectory, COMPAT_MAX_PATH) == nullptr) {
        return -1;
    }

    char drive[COMPAT_MAX_DRIVE];
    char dir[COMPAT_MAX_DIR];
    compat_splitpath(filePath, drive, dir, nullptr, nullptr);

    char path[COMPAT_MAX_PATH];
    if (drive[0] != '\0' || dir[0] == '\\' || dir[0] == '/' || dir[0] == '.') {
        // [filePath] is an absolute path.
        strcpy(path, filePath);
    } else {
        // Find first directory-based xbase.
        XBase* curr = gXbaseHead;
        while (curr != nullptr) {
            if (!curr->isDbase) {
                snprintf(path, sizeof(path), "%s\\%s", curr->path, filePath);
                break;
            }
            curr = curr->next;
        }

        if (curr == nullptr) {
            // Either there are no directory-based xbase, or there are no open
            // xbases at all - resolve path against current working directory.
            snprintf(path, sizeof(path), "%s\\%s", workingDirectory, filePath);
        }
    }

    char* pch = path;

    if (*pch == '\\' || *pch == '/') {
        pch++;
    }

    while (*pch != '\0') {
        if (*pch == '\\' || *pch == '/') {
            char temp = *pch;
            *pch = '\0';

            if (chdir(path) != 0) {
                if (compat_mkdir(path) != 0) {
                    chdir(workingDirectory);
                    return -1;
                }
            } else {
                chdir(workingDirectory);
            }

            *pch = temp;
        }
        pch++;
    }

    // Last path component.
    compat_mkdir(path);

    chdir(workingDirectory);

    return 0;
}

// Closes all xbases.
//
// NOTE: Inlined.
//
// 0x4E01F8
static void xbaseCloseAll()
{
    XBase* curr = gXbaseHead;
    gXbaseHead = nullptr;

    while (curr != nullptr) {
        XBase* next = curr->next;

        if (curr->isDbase) {
            dbaseClose(curr->dbase);
        }

        free(curr->path);
        free(curr);

        curr = next;
    }
}

// xbase atexit
static void xbaseExitHandler(void)
{
    // NOTE: Uninline.
    xbaseCloseAll();
}

// 0x4E0278
static bool xlistEnumerateHandler(XListEnumerationContext* context)
{
    if (context->type == XFILE_ENUMERATION_ENTRY_TYPE_DIRECTORY) {
        return true;
    }

    XList* xlist = context->xlist;

    char** fileNames = (char**)realloc(xlist->fileNames, sizeof(*fileNames) * (xlist->fileNamesLength + 1));
    if (fileNames == nullptr) {
        xlistFree(xlist);
        xlist->fileNamesLength = -1;
        return false;
    }

    xlist->fileNames = fileNames;

    fileNames[xlist->fileNamesLength] = compat_strdup(context->name);
    if (fileNames[xlist->fileNamesLength] == nullptr) {
        xlistFree(xlist);
        xlist->fileNamesLength = -1;
        return false;
    }

    xlist->fileNamesLength++;

    return true;
}

} // namespace fallout
