/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: fileio.c
    Description: Shared text-file helpers: line reading, strict integer and
                 field parsing, the per-user data directory, and atomic
                 (crash-safe) file replacement
========================================================================= */

// fileno and fsync are POSIX, not C99: glibc hides them under -std=c99
// unless asked. Must come before any system header. (A standard
// feature-test macro, so clang-tidy's reserved-identifier check doesn't apply.)
#define _POSIX_C_SOURCE 200809L  // NOLINT(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)

#include "fileio.h"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
// Only this file needs the Win32 API (for MoveFileExA), and it includes no
// raylib header, so windows.h can't clash with raylib's names here.
#define WIN32_LEAN_AND_MEAN
#include <direct.h>   // _mkdir
#include <io.h>       // _commit, _fileno
#include <windows.h>  // MoveFileExA
#else
#include <unistd.h>
#endif

int ReadLine(FILE *fp, char *line, size_t size)
{
    if (!fp || !line || size < 2 || size > INT_MAX) return READLINE_EOF;
    if (!fgets(line, (int)size, fp)) return READLINE_EOF;

    size_t len = strlen(line);
    int sawNewline = (len > 0 && line[len - 1] == '\n');
    if (!sawNewline && len == size - 1) {
        // Buffer filled before a newline. If the very next char ends the
        // line, the line fit exactly; otherwise it's too long, so discard
        // the remainder and the next read starts on the following line.
        int c = fgetc(fp);
        // A CRLF line that exactly fills the buffer leaves "\r\n" unread;
        // its line break is "\r\n" (or "\r" at end of file), so it fits.
        if (c == '\r') {
            c = fgetc(fp);
            if (c == EOF) c = '\n';
        }
        if (c != '\n' && c != EOF) {
            while ((c = fgetc(fp)) != EOF && c != '\n') {}
            line[0] = '\0';
            return READLINE_TOO_LONG;
        }
    }

    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
    return READLINE_OK;
}

int ReadMarker(FILE *fp, char *line, size_t size, const char *marker)
{
    if (ReadLine(fp, line, size) != READLINE_OK) return 0;
    return strcmp(line, marker) == 0;
}

static int IsBlank(char c)
{
    return c == ' ' || c == '\t';
}

int ParseWholeInt(const char *s, int *out)
{
    if (!s || !out) return 0;
    while (IsBlank(*s)) ++s;
    // strtol also accepts leading newlines/other whitespace and a '+'; only
    // a plain optional '-' followed by a digit is valid here.
    const char *digits = (*s == '-') ? s + 1 : s;
    if (*digits < '0' || *digits > '9') return 0;

    char *end = NULL;
    errno = 0;
    long value = strtol(s, &end, 10);
    if (errno == ERANGE || value < INT_MIN || value > INT_MAX) return 0;
    while (IsBlank(*end)) ++end;
    if (*end != '\0') return 0;

    *out = (int)value;
    return 1;
}

int ParseKeyedInt(const char *line, const char *keyword, int *out)
{
    if (!line || !keyword) return 0;
    size_t len = strlen(keyword);
    if (strncmp(line, keyword, len) != 0) return 0;
    if (!IsBlank(line[len])) return 0;
    return ParseWholeInt(line + len, out);
}

int SplitFields(char *line, char delim, char **fields, int count)
{
    if (!line || !fields || count <= 0) return 0;
    int n = 0;
    char *start = line;
    for (char *p = line; ; ++p) {
        if (*p == delim || *p == '\0') {
            if (n >= count) return 0;
            int atEnd = (*p == '\0');
            *p = '\0';
            fields[n++] = start;
            if (atEnd) break;
            start = p + 1;
        }
    }
    return n == count;
}

int CopyBoundedString(char *dst, size_t size, const char *src)
{
    if (!dst || !src || size == 0) return 0;
    size_t len = strlen(src);
    if (len == 0 || len >= size) return 0;
    memcpy(dst, src, len + 1);
    return 1;
}

const char *GetDataDir(void)
{
    static char dir[512];
#ifdef _WIN32
    // Windows keeps per-user app data under %APPDATA% (HOME is usually
    // unset there); forward slashes are fine in Windows paths.
    const char *appData = getenv("APPDATA");
    if (appData && appData[0] != '\0') {
        snprintf(dir, sizeof(dir), "%s/purple", appData);
        return dir;
    }
#endif
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(dir, sizeof(dir), "%s/.purple", home);
    } else {
        snprintf(dir, sizeof(dir), ".");
    }
    return dir;
}

const char *GetDataFilePath(char *out, size_t size, const char *filename)
{
    const char *dir = GetDataDir();
    if (strcmp(dir, ".") == 0) {
        snprintf(out, size, "%s", filename);
    } else {
        snprintf(out, size, "%s/%s", dir, filename);
    }
    return out;
}

void EnsureDataDirExists(void)
{
    const char *dir = GetDataDir();
    struct stat st;
    if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) return;
#ifdef _WIN32
    (void)_mkdir(dir);  // best effort; a failure surfaces at fopen
#else
    (void)mkdir(dir, 0700);  // best effort; a failure surfaces at fopen
#endif
}

FILE *BeginAtomicWrite(const char *path, char *tmpPath, size_t tmpSize)
{
    if (!path || !tmpPath || tmpSize == 0) return NULL;
    // Measured, then copied: a path too long for "<path>.tmp" is refused
    // up front, so nothing is ever truncated (an snprintf here would be,
    // as far as the compiler can tell).
    static const char suffix[] = ".tmp";
    size_t len = strlen(path);
    if (len >= tmpSize || tmpSize - len < sizeof(suffix)) return NULL;
    // Terminated by the suffix copy on the next line, which includes '\0'.
    memcpy(tmpPath, path, len);  // NOLINT(bugprone-not-null-terminated-result)
    memcpy(tmpPath + len, suffix, sizeof(suffix));
    return fopen(tmpPath, "w");
}

int CommitAtomicWrite(FILE *fp, const char *tmpPath, const char *path)
{
    if (!fp) return 0;
    // Flush and sync before the rename: without fsync, a power loss or OS
    // crash can persist the rename before the data, leaving an empty file
    // where the previous save used to be.
#ifdef _WIN32
    int failed = ferror(fp) || fflush(fp) != 0 || _commit(_fileno(fp)) != 0;
    if (fclose(fp) != 0) failed = 1;
    // Windows' rename() refuses to replace an existing file, so every save
    // after the first would fail; MoveFileExA can replace it, and
    // WRITE_THROUGH returns only once the move is on disk.
    if (!failed && MoveFileExA(tmpPath, path,
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return 1;
    }
#else
    int failed = ferror(fp) || fflush(fp) != 0 || fsync(fileno(fp)) != 0;
    if (fclose(fp) != 0) failed = 1;
    if (!failed && rename(tmpPath, path) == 0) return 1;
#endif
    (void)remove(tmpPath);
    return 0;
}
