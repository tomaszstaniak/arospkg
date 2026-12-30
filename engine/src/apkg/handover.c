/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * The apkg and PkgManager of a system come with the system and change only
 * with it. A newer release is an ordinary application: the package "apkg" in
 * SYS:Packages, signed, verified and rolled back like any other. The
 * system's program looks for it when it starts and, when it is newer and
 * whole, starts it instead with the same arguments. Nothing of the system is
 * replaced, so its records stay true and its next update cannot take a newer
 * apkg away. */
#include "apkg_client.h"
#include "internal.h"
#include "pkg_fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char own_root[AK_PATH], own_version[64];
void apkg_client_own_program(const char *root, const char *version) {
    *own_version = 0;
    if (!root || !version || strlen(root) >= sizeof own_root || strlen(version) >= sizeof own_version)
        return;
    strcpy(own_root, root);
    strcpy(own_version, version);
}
int ak_own_included(const char *root, const char *name, const char *version) {
    char mine[AK_PATH];
    return *own_version && !strcmp(name, "apkg") &&
           (!strcmp(root, own_root) ||
            (!pkg_fs_canonical_dir(own_root, mine, sizeof mine) && !strcmp(root, mine))) &&
           ak_version_compare(version, own_version) <= 0;
}

int apkg_client_newer_program(const char *root, const char *leaf, const char *version, char *out, size_t size) {
    apkg_open_options options = {0};
    apkg_ctx *ctx = NULL;
    apkg_snapshot *s = NULL;
    char drawer[AK_PATH], path[AK_PATH], rel[AK_PATH], want[65] = "";
    int found = 0;
    if (!root || !leaf || !version || !out || !size)
        return 0;
    /* No package of that name, the usual case, costs one look. */
    if (ak_path(drawer, root, "apkg") || ak_exists(drawer) != 1)
        return 0;
    options.contract_version = APKG_CONTRACT_VERSION;
    options.struct_size = sizeof options;
    ak_client_store(&options, NULL);
    options.root = (apkg_text){root, strlen(root)};
    /* Any doubt, and the system's own program goes on. */
    if (apkg_open(&options, &ctx, NULL) || apkg_snapshot_read(ctx, &s, NULL) || s->view.state != APKG_ROOT_READY)
        goto done;
    for (size_t i = 0; i < s->nrows && !*want; i++) {
        ak_json files = {0};
        size_t depth = 0;
        if (strcmp(s->rows[i].name.value.data, "apkg"))
            continue;
        if (ak_version_compare(s->rows[i].version.value.data, version) <= 0)
            break;
        if (ak_entry_files(s->records[i], strlen(s->records[i]), &files))
            break;
        int list = ak_member(&files, 0, "files");
        if (list < 0)
            list = ak_member(&files, ak_member(&files, 0, "body"), "files");
        for (size_t k = list < 0 ? 0 : (size_t)list + 1; list >= 0 && k < files.tokens[list].next; k = files.tokens[k].next) {
            /* An archive may hold one drawer with everything in it. */
            const char *name;
            size_t level = 0;
            if (ak_path_string(&files, ak_member(&files, (int)k, "path"), rel, sizeof rel))
                continue;
            name = strrchr(rel, '/');
            if (strcmp(name ? name + 1 : rel, leaf) || ak_equal(&files, ak_member(&files, (int)k, "type"), "directory"))
                continue;
            /* The program is above its licence, Licenses/apkg. */
            for (const char *p = rel; *p; p++)
                level += *p == '/';
            if (*want && level >= depth)
                continue;
            depth = level;
            if (ak_string(&files, ak_member(&files, (int)k, "sha256"), want, sizeof want) || ak_path(path, drawer, rel))
                *want = 0;
        }
        ak_json_free(&files);
        break;
    }
    if (*want) {
        unsigned char *raw = NULL;
        size_t n;
        apkg_digest d;
        char have[65];
        if (!ak_read(path, &raw, &n, 64u * 1024 * 1024)) {
            ak_hash(raw, n, &d);
            ak_tohex(d.bytes, 32, have);
            found = !strcmp(have, want) && strlen(path) < size;
            free(raw);
        }
    }
    if (found)
        strcpy(out, path);
done:
    apkg_snapshot_free(s);
    apkg_close(ctx);
    return found;
}
#ifdef __AROS__
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
int apkg_client_hand_over(const char *root, const char *leaf, const char *version, int *result) {
    char path[AK_PATH], name[256];
    BPTR drawer, seg, was;
    int same = 0;
    LONG code;
    if (!apkg_client_newer_program(root, leaf, version, path, sizeof path))
        return 0;
    char *slash = strrchr(path, '/');
    *slash = 0;
    drawer = Lock((CONST_STRPTR)path, SHARED_LOCK);
    *slash = '/';
    if (!drawer)
        return 0;
    /* Never to itself, whatever the record says. */
    if (GetProgramDir())
        same = SameLock(drawer, GetProgramDir()) == LOCK_SAME;
    if (same || !GetProgramName((STRPTR)name, sizeof name) || !(seg = LoadSeg((CONST_STRPTR)path))) {
        UnLock(drawer);
        return 0;
    }
    was = SetProgramDir(drawer);
    SetProgramName((CONST_STRPTR)path);
    STRPTR words = GetArgStr();
    code = RunCommand(seg, 64 * 1024, words ? words : (STRPTR) "\n", words ? (LONG)strlen((char *)words) : 1);
    SetProgramName((CONST_STRPTR)name);
    SetProgramDir(was);
    UnLoadSeg(seg);
    UnLock(drawer);
    if (code == -1)
        return 0;
    *result = (int)code;
    return 1;
}
#endif
