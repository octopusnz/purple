/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: resource.h
    Description: Resource file location and discovery
========================================================================= */

#ifndef RESOURCE_H
#define RESOURCE_H

// Find a resource file within the resources directory
// Searches multiple possible locations for the resources folder
// Returns a path to the resource file (caller should not free), or "" if
// the full path wouldn't fit in the path buffer (never a truncated path,
// which could name a different file)
const char* FindResourceFile(const char *resourceSubpath);

// Find the font file specifically
// Returns a path to the Orbitron font (caller should not free)
const char* FindFontPath(void);

// Find the resources directory by searching parent directories
// Returns a path to the resources directory (caller should not free)
const char* FindResourceDirectory(void);

// Test-only: clear FindResourceDirectory's cached result so the next call
// re-scans from the current directory. Never called by the game itself.
void ResetResourceDirectoryCacheForTesting(void);

#endif // RESOURCE_H
