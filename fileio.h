/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: fileio.h
    Description: Shared text-file helpers: line reading, strict integer and
                 field parsing, the per-user data directory, and atomic
                 (crash-safe) file replacement
========================================================================= */

#ifndef FILEIO_H
#define FILEIO_H

#include <stddef.h>
#include <stdio.h>

// ReadLine results.
#define READLINE_EOF 0
#define READLINE_OK 1
#define READLINE_TOO_LONG (-1)

// Read one line into line[size], stripping a trailing \n and/or \r.
// Returns READLINE_OK, READLINE_EOF (nothing left to read), or
// READLINE_TOO_LONG if the line didn't fit: the rest of that line is then
// consumed and discarded, so an overlong line can never be misread as
// several shorter ones.
int ReadLine(FILE *fp, char *line, size_t size);

// Read one line and return 1 only if it is exactly `marker`.
int ReadMarker(FILE *fp, char *line, size_t size, const char *marker);

// Parse s as one whole base-10 int, allowing surrounding spaces/tabs.
// Rejects empty input, non-numeric text, trailing garbage, and values
// outside int's range (no undefined behaviour on overflow, unlike
// sscanf("%d")). Returns 1 and writes *out on success; *out is untouched
// on failure.
int ParseWholeInt(const char *s, int *out);

// Parse "<keyword><space or tab><int>" (e.g. "WIDTH 10") as a whole line.
int ParseKeyedInt(const char *line, const char *keyword, int *out);

// Split line in place on `delim` into exactly `count` fields, storing a
// pointer to each in fields[]. Returns 1 only if the line has exactly
// `count` fields (count - 1 delimiters).
int SplitFields(char *line, char delim, char **fields, int count);

// Copy src into dst[size] only if it fits without truncation and is
// non-empty. Returns 1 on success; dst is untouched on failure.
int CopyBoundedString(char *dst, size_t size, const char *src);

// The per-user data directory: "$HOME/.purple" ("%APPDATA%/purple" on
// Windows), or "." when neither is set
// or empty. Returns a static buffer.
const char *GetDataDir(void);

// Full path of `filename` inside GetDataDir() (just `filename` when the
// directory is "."). Writes into out[size]; returns out.
const char *GetDataFilePath(char *out, size_t size, const char *filename);

// Create GetDataDir() if it doesn't exist (best effort).
void EnsureDataDirExists(void);

// Atomic file replacement: write to "<path>.tmp", then rename over path on
// success, so a crash or full disk mid-write leaves the previous file
// intact instead of a truncated one. The data is flushed and fsync'd
// before the rename, so the new file's contents can't be lost to a power
// loss or OS crash. (The rename itself isn't synced -- that would need an
// fsync of the directory -- so after a crash either the old or the new
// file may be in place, but never a truncated one.)
// BeginAtomicWrite returns the temp file (or NULL); tmpPath[tmpSize]
// receives its name. CommitAtomicWrite closes it, checks for write errors,
// and renames it into place, returning 1 on success; on any failure it
// removes the temp file and returns 0.
FILE *BeginAtomicWrite(const char *path, char *tmpPath, size_t tmpSize);
int CommitAtomicWrite(FILE *fp, const char *tmpPath, const char *path);

#endif // FILEIO_H
