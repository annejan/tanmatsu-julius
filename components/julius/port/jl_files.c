// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius' platform/file_manager.h for the Tanmatsu. ESP-IDF has no working
// directory, and Julius opens every file by a name relative to the game
// folder: the folder goes in front here, and only here. The engine never
// sees the long path (sound/system.c keeps names in 32 bytes).
//
// The FAT file system ignores the case of names, so no case correction.
// The messages name their videos "smk\name.smk": a backslash is a slash.

#include "platform/file_manager.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "jl_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_profiler.h"

#define PATH_SIZE 300

static char base_path[128] = JL_GAME_DIR;

// The path as the card knows it, in out.
static const char* full_path(const char* name, char* out) {
    size_t n = 0;
    if (name == NULL || name[0] == '\0' || (name[0] == '.' && name[1] == '\0')) {
        strlcpy(out, base_path, PATH_SIZE);
        return out;
    }
    while (name[0] == '.' && (name[1] == '/' || name[1] == '\\')) {
        name += 2;
    }
    if (name[0] != '/') {
        n        = strlcpy(out, base_path, PATH_SIZE);
        out[n++] = '/';
    }
    for (; *name != '\0' && n < PATH_SIZE - 1; name++) {
        const char c = *name == '\\' ? '/' : *name;
        if (c == '/' && n > 0 && out[n - 1] == '/') {
            continue;  // "smk\\name"
        }
        out[n++] = c;
    }
    while (n > 1 && out[n - 1] == '/') {
        n--;
    }
    out[n] = '\0';
    return out;
}

int platform_file_manager_set_base_path(const char* path) {
    if (path == NULL) {
        return 0;
    }
    strlcpy(base_path, path, sizeof(base_path));
    return 1;
}

int platform_file_manager_list_directory_contents(const char* dir, int type, const char* extension,
                                                  int (*callback)(const char*)) {
    char path[PATH_SIZE];
    DIR* d = opendir(full_path(dir, path));
    if (d == NULL) {
        return LIST_ERROR;
    }
    int            match = LIST_NO_MATCH;
    struct dirent* entry;
    while ((entry = readdir(d)) != NULL) {
        const char* name   = entry->d_name;
        const bool  is_dir = entry->d_type == DT_DIR;
        if (is_dir) {
            if (!(type & TYPE_DIR) || name[0] == '.') {
                continue;
            }
        } else {
            if (!(type & TYPE_FILE)) {
                continue;
            }
            if (extension != NULL && extension[0] != '\0') {
                const char* dot = strrchr(name, '.');
                if (dot == NULL || strcasecmp(dot + 1, extension) != 0) {
                    continue;
                }
            }
        }
        match = callback(name);
        if (match == LIST_MATCH) {
            break;
        }
    }
    closedir(d);
    return match;
}

int platform_file_manager_should_case_correct_file(void) {
    return 0;
}

int platform_file_manager_compare_filename(const char* a, const char* b) {
    return strcasecmp(a, b);
}

int platform_file_manager_compare_filename_prefix(const char* filename, const char* prefix, int prefix_len) {
    return strncasecmp(filename, prefix, prefix_len);
}

FILE* platform_file_manager_open_file(const char* filename, const char* mode) {
    char path[PATH_SIZE];
    // "rt" and "wt" are "r" and "w" here.
    char   plain[4];
    size_t m = 0;
    for (const char* c = mode; *c != '\0' && m < sizeof(plain) - 1; c++) {
        if (*c != 't') {
            plain[m++] = *c;
        }
    }
    plain[m] = '\0';
    // A long load opens files without an event poll: each open is progress
    // for the stall detector.
    tpk_crashlog_progress();
    tpk_profiler_io = TPK_PROFILER_IO_OPEN;
    FILE* f         = fopen(full_path(filename, path), plain);
    tpk_profiler_io = TPK_PROFILER_IO_NONE;
    return f;
}

int platform_file_manager_close_file(FILE* stream) {
    return fclose(stream);
}

int platform_file_manager_remove_file(const char* filename) {
    char path[PATH_SIZE];
    return remove(full_path(filename, path)) == 0;
}
