/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_memstream.h
    Description: Read-only FILE streams over fuzzer input, for the parser
                 targets

    The parsers read from a stream, so the fuzzers hand them the input
    straight from memory: no temp file, so a target never waits on the
    disk (a filesystem stall once held an fopen for 31 s and was reported
    as a parser timeout), leaves nothing behind in /tmp, and runs several
    times faster.

    Include after defining _POSIX_C_SOURCE 200809L (for fmemopen).
========================================================================= */

#ifndef FUZZ_MEMSTREAM_H
#define FUZZ_MEMSTREAM_H

#include <stdint.h>
#include <stdio.h>

// A read-only stream over data[0..size), positioned at its start, or NULL
// if one couldn't be opened (the caller skips that input). Close it with
// fclose.
static FILE *OpenBytes(const uint8_t *data, size_t size)
{
    // POSIX lets fmemopen refuse a zero-length buffer, so an empty input is
    // a one-byte stream whose byte is read off first: the parser then sees
    // exactly what an empty file gives it, immediate end of file.
    static char emptyByte[1];
    // A read-only ("r") stream never writes, so casting away const is safe.
    FILE *fp = (size == 0) ? fmemopen(emptyByte, 1, "r")
                           : fmemopen((void *)(uintptr_t)data, size, "r");
    if (fp && size == 0) (void)fgetc(fp);
    return fp;
}

#endif // FUZZ_MEMSTREAM_H
