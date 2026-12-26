/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * root-export (docs/fusion/layout.md): what another volume needs to set a
 * root of layout 2 up again, written into the data home of that volume:
 * the root's state, its binding, its sources, and the store objects of the
 * files its installed packages list, each checked against its digest
 * (system packages excepted: their files are the system, copied as files). The
 * bytes of an object come from the root's store, or, when the store does
 * not hold them (a pruned or lost store), from the installed file if that
 * still has the digest. Nothing of the root's own use goes along: no
 * history, journal, draft, archive, PkgManager cache or identity record.
 * The source root is not changed. */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "pkg_fs.h"
#include "pkg_sha256.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PART_PREFIX ".export."

/* Copies FROM to TO (which must not exist) through a temporary file beside
 * it. With WANTED, the bytes must have that SHA-256 or nothing is left. */
static apkg_status copy_checked(const char *from, const char *to,
                                const unsigned char *wanted) {
    char temp[AK_PATH];
    unsigned char buffer[16384], digest[32];
    struct pkg_sha256 hash;
    struct stat st;
    int in = -1, out = -1;
    apkg_status code = APKG_OK;
    if (snprintf(temp, sizeof temp, "%s.part", to) >= (int)sizeof temp)
        return APKG_LIMIT;
    if (pkg_fs_path_is_link(from) != 0)
        return APKG_NOT_FOUND;
    in = open(from, O_RDONLY);
    if (in < 0)
        return errno == ENOENT ? APKG_NOT_FOUND : APKG_IO;
    if (fstat(in, &st) || !S_ISREG(st.st_mode)) {
        close(in);
        return APKG_NOT_FOUND;
    }
    unlink(temp);
    out = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (out < 0) {
        close(in);
        return APKG_IO;
    }
    pkg_sha256_init(&hash);
    for (;;) {
        ssize_t n = read(in, buffer, sizeof buffer);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            code = APKG_IO;
            break;
        }
        if (n == 0)
            break;
        pkg_sha256_update(&hash, buffer, (size_t)n);
        for (ssize_t done = 0; done < n;) {
            ssize_t w = write(out, buffer + done, (size_t)(n - done));
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0) {
                code = APKG_IO;
                break;
            }
            done += w;
        }
        if (code)
            break;
    }
    close(in);
    if (!code && fsync(out))
        code = APKG_IO;
    if (close(out) && !code)
        code = APKG_IO;
    if (!code && wanted) {
        pkg_sha256_final(&hash, digest);
        if (memcmp(digest, wanted, 32))
            code = APKG_INTEGRITY;
    }
    if (!code && ak_publish(temp, to))
        code = APKG_IO;
    if (code) {
        int failure = errno;
        unlink(temp);
        errno = failure;
    }
    return code;
}

static apkg_status copy_drawer(const char *from, const char *to) {
    DIR *d;
    struct dirent *entry;
    apkg_status code = APKG_OK;
    if (mkdir(to, 0755) && errno != EEXIST)
        return APKG_IO;
    d = opendir(from);
    if (!d)
        return errno == ENOMEM ? APKG_NOMEM : APKG_IO;
    while (!code && (entry = readdir(d)) != NULL) {
        char a[AK_PATH], b[AK_PATH];
        struct stat st;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (ak_path(a, from, entry->d_name) || ak_path(b, to, entry->d_name))
            code = APKG_LIMIT;
        else if (pkg_fs_lstat(a, &st))
            code = APKG_IO;
        else if (S_ISDIR(st.st_mode))
            code = copy_drawer(a, b);
        else if (S_ISREG(st.st_mode))
            code = copy_checked(a, b, NULL);
    }
    closedir(d);
    return code;
}

/* Removes a drawer this command made (a part cut off earlier). */
static int remove_drawer(const char *path) {
    DIR *d = opendir(path);
    struct dirent *entry;
    int failed = 0;
    if (!d)
        return errno == ENOENT ? 0 : -1;
    /* Names first: a DOS directory scan does not survive deletions. */
    char (*names)[1025] = NULL;
    size_t count = 0, capacity = 0;
    while ((entry = readdir(d)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (count == capacity) {
            size_t grown = capacity ? capacity * 2 : 64;
            char (*next)[1025] = realloc(names, grown * 1025);
            if (!next) {
                failed = 1;
                break;
            }
            names = next;
            capacity = grown;
        }
        snprintf(names[count++], 1025, "%s", entry->d_name);
    }
    closedir(d);
    for (size_t i = 0; i < count && !failed; i++) {
        char p[AK_PATH];
        struct stat st;
        if (ak_path(p, path, names[i]) || pkg_fs_lstat(p, &st))
            failed = 1;
        else if (S_ISDIR(st.st_mode))
            failed = remove_drawer(p) != 0;
        else
            failed = unlink(p) != 0;
    }
    free(names);
    if (!failed && rmdir(path))
        failed = 1;
    return failed ? -1 : 0;
}

/* Every file an installed descriptor lists: its digest, and where the
 * installed file is (ROOT/NAME/PATH). Caller holds the mutation lock. */
static apkg_status export_objects(apkg_ctx *c, const apkg_snapshot *s,
                                  const char *objects, uint64_t *count,
                                  uint64_t *bytes, apkg_error **e) {
    char store[AK_PATH];
    ak_json j = {0};
    int rows, parsed;
    apkg_status code = APKG_OK;
    if (ak_store_path(c, "objects", store))
        return ak_layout_errno_status(APKG_LIMIT);
    parsed = ak_json_parse(s->raw, s->view.source_record.size, &j);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    rows = ak_member(&j, ak_member(&j, 0, "body"), "installed");
    if (rows < 0) {
        ak_json_free(&j);
        return APKG_INVALID;
    }
    for (size_t r = (size_t)rows + 1; r < j.tokens[rows].next && !code;
         r = j.tokens[r].next) {
        int body = ak_member(&j, ak_member(&j, (int)r, "descriptor"), "body");
        int files = ak_member(&j, body, "files");
        char name[256];
        if (files < 0 || ak_string(&j, ak_member(&j, body, "name"), name, sizeof name)) {
            code = APKG_INVALID;
            break;
        }
        /* A system package's files are the system itself, which the other
         * volume gets as files (an installer copies it); its state records
         * them, and verify checks them there. Only the packages in drawers
         * of their own are set up again from objects. */
        if (ak_equal(&j, ak_member(&j, body, "kind"), "system"))
            continue;
        for (size_t f = (size_t)files + 1; f < j.tokens[files].next && !code;
             f = j.tokens[f].next) {
            char sha[65], rel[AK_PATH], from[AK_PATH], to[AK_PATH], drawer[AK_PATH];
            apkg_digest want;
            struct stat st;
            if (!ak_equal(&j, ak_member(&j, (int)f, "type"), "file"))
                continue;
            if (ak_string(&j, ak_member(&j, (int)f, "sha256"), sha, sizeof sha) ||
                strlen(sha) != 64 || ak_hex(sha, want.bytes, 32) ||
                ak_path_string(&j, ak_member(&j, (int)f, "path"), rel, sizeof rel)) {
                code = APKG_INVALID;
                break;
            }
            if (ak_path(to, objects, sha)) {
                code = APKG_LIMIT;
                break;
            }
            if (!pkg_fs_lstat(to, &st))
                continue; /* the same bytes for another file */
            code = APKG_NOT_FOUND;
            if (!ak_path(from, store, sha))
                code = copy_checked(from, to, want.bytes);
            if (code == APKG_NOT_FOUND || code == APKG_INTEGRITY) {
                /* Not in the store (pruned, lost) or damaged there: the
                 * installed file, if it still has the digest. */
                int own = ak_member(&j, ak_member(&j, (int)r, "placement"),
                                    "drawer");
                size_t skip = own < 0 || ak_path_string(&j, own, drawer,
                                                        sizeof drawer)
                                  ? 0
                                  : strlen(drawer) + 1;
                /* The icon of a drawer taken off is beside ROOT/NAME. */
                int beside = skip && !strcmp(rel + skip - 1, ".info");
                if (skip >= strlen(rel) || (skip && rel[skip - 1] != '/'))
                    skip = 0;
                if (snprintf(from, sizeof from, "%s.info", name) < 0 ||
                    ak_path(drawer, c->root, beside ? from : name) ||
                    (beside ? (strcpy(from, drawer), 0)
                            : ak_path(from, drawer, rel + skip)))
                    code = APKG_LIMIT;
                else
                    code = copy_checked(from, to, want.bytes);
                if (code == APKG_NOT_FOUND || code == APKG_INTEGRITY) {
                    char subject[2 * AK_PATH + 600];
                    snprintf(subject, sizeof subject, "%s (package %s)", from, name);
                    ak_fail(e, APKG_INTEGRITY,
                            "neither the store nor the installed file holds "
                            "the signed bytes of this file",
                            subject);
                    code = APKG_INTEGRITY;
                }
            }
            if (code == APKG_IO) {
                int failure = errno;
                ak_fail(e, code,
                        failure == ENOSPC
                            ? "too little free space on the destination for "
                              "the applications' files"
                            : "a file of an installed package cannot be copied",
                        rel);
            }
            if (!code) {
                ++*count;
                if (!pkg_fs_lstat(to, &st))
                    *bytes += (uint64_t)st.st_size;
            }
        }
    }
    ak_json_free(&j);
    return code;
}

/* Caller holds the mutation lock of c->root. */
apkg_status ak_root_export(apkg_ctx *c, const char *home, const char *state_out,
                           uint64_t *objects, uint64_t *bytes, apkg_error **e) {
    apkg_snapshot *s = NULL;
    ak_layout L;
    char roots[AK_PATH], dest[AK_PATH], part[AK_PATH] = "", leaf[64], from[AK_PATH],
        to[AK_PATH], marker[AK_PATH], store[AK_PATH], current[AK_PATH];
    static const char marker_text[] = "apkg-layout-2\n";
    apkg_status code;
    *objects = *bytes = 0;
    code = ak_snapshot(c, &s, e);
    if (code)
        return code;
    if (s->view.state != APKG_ROOT_READY) {
        code = s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED : APKG_POLICY;
        ak_fail(e, code,
                code == APKG_RECOVERY_REQUIRED
                    ? "this root has an interrupted change; finish it first "
                      "(apkg recover)"
                    : "this root is not ready",
                c->root);
        goto done;
    }
    code = ak_layout_resolve(c->root, &L);
    if (code)
        goto done;
    if (L.version != 2 || !*L.id) {
        code = APKG_UNSUPPORTED;
        ak_fail(e, code,
                "this root keeps its data beside it (the earlier layout); "
                "root-export needs a root of layout 2",
                c->root);
        goto done;
    }
    if (L.copy || *L.adopt) {
        code = APKG_STALE;
        ak_fail(e, code,
                "this drawer is a copy of another root or its renewal was cut "
                "off; give it an identity of its own first (apkg root-renew)",
                c->root);
        goto done;
    }
    if (ak_path(roots, home, "roots") || ak_path(dest, roots, L.id) ||
        ak_path(marker, home, "layout") ||
        snprintf(leaf, sizeof leaf, "%s%s", PART_PREFIX, L.id) >= (int)sizeof leaf ||
        ak_path(part, roots, leaf)) {
        code = APKG_LIMIT;
        goto done;
    }
    if (ak_exists(state_out) != 0) {
        code = APKG_CONFLICT;
        ak_fail(e, code, "the destination state file already exists", state_out);
        goto done;
    }
    if (ak_exists(dest) != 0) {
        code = APKG_CONFLICT;
        ak_fail(e, code, "the destination already holds this root's data", dest);
        goto done;
    }
    if ((mkdir(home, 0755) && errno != EEXIST) ||
        (mkdir(roots, 0755) && errno != EEXIST)) {
        code = ak_layout_errno_status(APKG_IO);
        ak_fail(e, code, "the destination drawer cannot be created", home);
        goto done;
    }
    /* A part left by an export cut off earlier is this command's own. */
    if (remove_drawer(part)) {
        code = APKG_IO;
        ak_fail(e, code, "an unfinished export cannot be removed", part);
        goto done;
    }
    if (mkdir(part, 0755) || ak_path(store, part, "objects") || mkdir(store, 0755)) {
        code = ak_layout_errno_status(APKG_IO);
        ak_fail(e, code, "the destination drawer cannot be created", part);
        goto done;
    }
    if (ak_exists(marker) == 0 &&
        ak_write(marker, marker_text, sizeof marker_text - 1, 1)) {
        code = ak_layout_errno_status(APKG_IO);
        ak_fail(e, code, "the layout marker cannot be written", marker);
        goto done;
    }
    /* The binding: the same path below the anchor on the other volume. */
    if (ak_path(from, L.data, "root") || ak_path(to, part, "root")) {
        code = APKG_LIMIT;
        goto done;
    }
    code = copy_checked(from, to, NULL);
    if (!code && ak_path(from, L.data, "sources"))
        code = APKG_LIMIT;
    if (!code && ak_exists(from) == 1) {
        if (ak_path(to, part, "sources"))
            code = APKG_LIMIT;
        else
            code = copy_drawer(from, to);
    }
    if (code) {
        if (!(e && *e))
            ak_fail(e, code, "the root's binding or sources cannot be copied", L.data);
        goto done;
    }
    code = export_objects(c, s, store, objects, bytes, e);
    if (code) {
        if (!(e && *e))
            ak_fail(e, code, "the store objects cannot be exported", c->root);
        goto done;
    }
    /* The state last: the export is whole once it is there. */
    if (ak_path(current, c->root, ".apkg/state")) {
        code = APKG_LIMIT;
        goto done;
    }
    code = copy_checked(current, state_out, NULL);
    if (code) {
        ak_fail(e, code, "the state cannot be written", state_out);
        goto done;
    }
    if (ak_sync_dir(part) || rename(part, dest) || ak_sync_dir(roots)) {
        code = APKG_IO;
        unlink(state_out);
        ak_fail(e, code, "the export cannot be named", dest);
        goto done;
    }
done:
    if (code && *part)
        remove_drawer(part);
    apkg_snapshot_free(s);
    return code;
}
