/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * A system's own C:apkg, replaced by the self-update of arospkg 0.8 (it does
 * not know system packages), goes back to what the system installed. The
 * replaced file still lies beside it as FILE.old; that alone proves nothing,
 * so each of these has to hold, and otherwise nothing is touched:
 *
 *   - a system package lists FILE, and no operation of that system is open;
 *   - FILE.old is, byte for byte, what that package installed;
 *   - FILE is, byte for byte, a program that update brought here: one of the
 *     files the caller names, from the installation the copy was updated
 *     with. A file changed by anyone since is not.
 *
 * Two renames and no journal: FILE to FILE.update, FILE.old to FILE. What a
 * cut leaves between them says for itself where it stopped, and the same
 * call finishes it after proving the same things again. */
#define _POSIX_C_SOURCE 200809L
#include "apkg_client.h"
#include "internal.h"
#include "pkg_fs.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROGRAM_MAX (64u * 1024 * 1024)

/* 1 with its hash, 0 absent, -1 not a file that can be read. */
static int hash_of(const char *path, char hex[65]) {
    unsigned char *raw = NULL;
    apkg_digest d;
    struct stat st;
    size_t n;
    hex[0] = 0;
    if (pkg_fs_lstat(path, &st))
        return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode) || ak_read(path, &raw, &n, PROGRAM_MAX))
        return -1;
    ak_hash(raw, n, &d);
    ak_tohex(d.bytes, 32, hex);
    free(raw);
    return 1;
}
static int is_given(const char *hex, const char *const *given, size_t n) {
    char one[65];
    for (size_t i = 0; i < n; i++)
        if (given[i] && hash_of(given[i], one) == 1 && !strcmp(one, hex))
            return 1;
    return 0;
}
static apkg_status say(char **report, const char *word, const char *file, const apkg_file_owner *o) {
    ak_buf b = {0};
    b.max = AK_MAX;
    ak_buf_add(&b, "%s\t%s\t%s", word, file, o->package);
    if (b.bad) {
        free(b.data);
        return APKG_NOMEM;
    }
    *report = b.data;
    return APKG_OK;
}
apkg_status apkg_client_program_restore(const char *file, const char *const *given, size_t count, int apply,
                                        char **report, apkg_error **e) {
    char old[AK_PATH], aside[AK_PATH], live_sha[65], old_sha[65], aside_sha[65], dir[AK_PATH], *state = NULL;
    apkg_file_owner o;
    apkg_status code;
    if (e)
        *e = NULL;
    if (!file || !report || (count && !given))
        return APKG_INVALID;
    *report = NULL;
    if (snprintf(old, sizeof old, "%s.old", file) >= (int)sizeof old ||
        snprintf(aside, sizeof aside, "%s.update", file) >= (int)sizeof aside || ak_parent(file, dir))
        return APKG_LIMIT;
    if ((code = apkg_client_owners(&file, 1, &o, e)))
        return code;
    if (!*o.package)
        return say(report, "free", file, &o);
    if (!o.system || !*o.sha256)
        return say(report, "other", file, &o);
    /* owners() refuses a pending root; an open transaction of the system
     * that has not reached its journal still holds the root's lock. */
    if ((code = apkg_client_root_status(o.root, 0, &state, e)))
        return code;
    int ready = !strncmp(state, "ready", 5);
    apkg_client_text_free(state);
    if (!ready)
        return ak_fail(e, APKG_RECOVERY_REQUIRED, "an operation on this system was interrupted; finish it first", o.root);
    int live = hash_of(file, live_sha), was = hash_of(old, old_sha), moved = hash_of(aside, aside_sha);
    if (live < 0 || was < 0 || moved < 0)
        return ak_fail(e, APKG_IO, "it cannot be read", live < 0 ? file : was < 0 ? old : aside);
    if (moved && !is_given(aside_sha, given, count))
        return ak_fail(e, APKG_CONFLICT, "a file of this name is in the way and is not from the update of apkg", aside);
    if (live && !strcmp(live_sha, o.sha256)) {
        /* Whole. What a cut left beside it is the update's, as proved. */
        if (moved && apply && unlink(aside))
            return ak_fail(e, APKG_IO, "cannot delete what is left of the update", aside);
        return say(report, "whole", file, &o);
    }
    if (live && !is_given(live_sha, given, count))
        return ak_fail(e, APKG_CONFLICT,
                       "it is not the system's file and not a program the update of apkg brought, so somebody else changed it",
                       file);
    if (!live && !moved)
        return ak_fail(e, APKG_NOT_FOUND, "it is missing, and nothing shows that the update of apkg removed it", file);
    if (!was)
        return ak_fail(e, APKG_NOT_FOUND, "the system's own file is not beside it any more", old);
    if (strcmp(old_sha, o.sha256))
        return ak_fail(e, APKG_INTEGRITY, "the file beside it is not the one the system installed", old);
    if (!apply)
        return say(report, "replaced", file, &o);
    if (ak_fault(1401))
        return ak_fail(e, APKG_IO, "cannot move the update's program aside", file);
    if (live) {
        if (moved && unlink(aside))
            return ak_fail(e, APKG_IO, "cannot delete what is left of the update", aside);
        if (ak_publish(file, aside))
            return ak_fail(e, APKG_IO, "cannot move the update's program aside (is it in use?)", file);
    }
    if (ak_fault(1402) || ak_publish(old, file) || hash_of(file, live_sha) != 1 || strcmp(live_sha, o.sha256)) {
        /* Back to how it was found, or to where the next call goes on. */
        if (ak_exists(file) == 0)
            ak_publish(aside, file);
        return ak_fail(e, APKG_IO, "cannot put the system's file back; nothing was changed", file);
    }
    ak_sync_dir(dir);
    if (ak_fault(1403))
        return ak_fail(e, APKG_IO, "cannot delete what is left of the update", aside);
    if (unlink(aside) && errno != ENOENT)
        return ak_fail(e, APKG_IO, "the system's file is back, but what is left of the update cannot be deleted", aside);
    ak_sync_dir(dir);
    return say(report, "restored", file, &o);
}
