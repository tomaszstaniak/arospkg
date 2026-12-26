/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * The icon of an application's drawer, as arospkg 0.8 made it.
 *
 * An archive carries one drawer and that drawer's icon (iGame/...,
 * iGame.info). Wanderer looks for the icon of ROOT/<name> beside it, so
 * ROOT/<name>.info is made from the package's own: from the root's store, or
 * from ROOT/<name>/iGame.info where apkg 1.0 installed the whole list. It
 * belongs to no descriptor: the rules are those of 0.8.
 *
 * An icon that was there before is the user's, even with the same bytes: it
 * is not replaced and not removed. One made here is written down with its
 * SHA-256 in the root's data ("icons/<name>"). While it still has those bytes
 * it follows the package's updates and goes with the drawer; a changed one
 * (Wanderer keeps the drawer's window in it) stays. One the user deleted is
 * not made again. Nothing here can fail the operation that has just ended. */
#include "internal.h"
#include "pkg_fs.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ICON_MAX (1024u * 1024u)

static int hash_of(const char *path, char sha[65]) {
    unsigned char head[64];
    size_t n = 0;
    uint64_t size;
    return ak_stream_hash(path, &size, sha, head, &n) == APKG_OK;
}
static int leaf_path(char out[AK_PATH], const char *dir, const char *name,
                     const char *end) {
    char leaf[AK_PATH];
    int k = snprintf(leaf, sizeof leaf, "%s%s", name, end);
    return k < 0 || (size_t)k >= sizeof leaf || ak_path(out, dir, leaf);
}
/* The package's own icon for its drawer; 0 when it brings none, or was taken
 * over from 0.8, whose icon is there or was deleted by the user. */
static int own_icon(apkg_ctx *c, const char *name, const char *record,
                    char out[AK_PATH]) {
    ak_json entry = {0};
    char drawer[AK_PATH], dir[AK_PATH], icon[AK_PATH], path[AK_PATH], sha[65];
    int ok = 0;
    if (ak_json_parse(record, strlen(record), &entry))
        return 0;
    int body = ak_member(&entry, ak_member(&entry, 0, "descriptor"), "body");
    int files = ak_member(&entry, body, "files");
    int placed = ak_member(&entry, ak_member(&entry, 0, "placement"), "drawer");
    int archive = ak_entry_archive(&entry, 0);
    if (files < 0 || (ak_entry_unsigned(&entry, 0) && !archive) ||
        ak_equal(&entry, ak_member(&entry, body, "kind"), "system") ||
        (placed >= 0 && !archive && ak_member(&entry, 0, "adoption") >= 0))
        goto done;
    if (placed < 0) {
        ak_json d = {0};
        ok = !ak_entry_files(record, strlen(record), &d) &&
             ak_drawer_only(&d, drawer) && !ak_path(dir, c->root, name) &&
             !leaf_path(out, dir, drawer, ".info") &&
             pkg_fs_path_is_link(out) == 0 && ak_exists(out) == 1;
        ak_json_free(&d);
        goto done;
    }
    if (ak_path_string(&entry, placed, drawer, sizeof drawer) ||
        snprintf(icon, sizeof icon, "%s.info", drawer) >= (int)sizeof icon ||
        ak_store_path(c, "objects", dir))
        goto done;
    for (size_t i = (size_t)files + 1; i < entry.tokens[files].next && !ok;
         i = entry.tokens[i].next)
        ok = !ak_path_string(&entry, ak_member(&entry, (int)i, "path"), path,
                             sizeof path) &&
             !strcmp(path, icon) &&
             !ak_string(&entry, ak_member(&entry, (int)i, "sha256"), sha,
                        sizeof sha) &&
             !ak_path(out, dir, sha) && ak_exists(out) == 1;
done:
    ak_json_free(&entry);
    return ok;
}
static void put(const char *root, const char *icons, const char *name,
                const char *from, const char *icon, const char *record) {
    char sha[65], written[65], fresh[AK_PATH];
    unsigned char *raw = NULL;
    size_t n = 0;
    if (ak_read(from, &raw, &n, ICON_MAX))
        return;
    if ((ak_exists(icons) == 1 || !mkdir(icons, 0755)) &&
        !leaf_path(fresh, icons, name, ".new")) {
        unlink(fresh);
        if (!ak_write(fresh, raw, n, 0) && hash_of(from, sha) &&
            hash_of(fresh, written) && !strcmp(sha, written)) {
            /* The record first: an icon without one would be the user's. */
            chmod(fresh, 0644);
            unlink(record);
            if (!ak_write(record, sha, 64, 0)) {
                unlink(icon); /* absent, or ours and unchanged */
                if (!rename(fresh, icon))
                    ak_sync_dir(root);
            }
        }
        unlink(fresh);
    }
    free(raw);
}
static int same_row(const apkg_snapshot *a, size_t i, const apkg_snapshot *b,
                    size_t k) {
    return !strcmp(a->records[i], b->records[k]);
}
static size_t row_of(const apkg_snapshot *s, const char *name) {
    size_t i;
    for (i = 0; i < s->nrows; i++)
        if (!strcmp(s->rows[i].name.value.data, name))
            break;
    return i;
}
/* After a committed change; `before` is what the root held before it, or
 * NULL after a recovery, when every package without a record is looked at.
 * Called with the root's mutation lock held. */
void ak_drawer_icons(apkg_ctx *c, const apkg_snapshot *before) {
    apkg_snapshot *now = NULL;
    char icons[AK_PATH], icon[AK_PATH], record[AK_PATH], from[AK_PATH],
        sha[65];
    if (apkg_snapshot_read(c, &now, NULL) ||
        now->view.state != APKG_ROOT_READY ||
        ak_root_data_path(c->root, "icons", icons, 0))
        goto done;
    for (size_t i = 0; i < now->nrows; i++) {
        const char *name = now->rows[i].name.value.data;
        size_t k = before ? row_of(before, name) : 0;
        if (before && k < before->nrows && same_row(now, i, before, k))
            continue;
        if (leaf_path(icon, c->root, name, ".info") ||
            leaf_path(record, icons, name, "") ||
            !own_icon(c, name, now->records[i], from))
            continue;
        unsigned char *raw = NULL;
        size_t n = 0;
        int there = ak_exists(icon);
        if (ak_exists(record) == 0) {
            if (there == 0)
                put(c->root, icons, name, from, icon, record);
        } else if (there == 1 && pkg_fs_path_is_link(icon) == 0 &&
                   !ak_read(record, &raw, &n, 64) && n == 64 &&
                   hash_of(icon, sha) && !memcmp(raw, sha, 64) &&
                   hash_of(from, sha) && memcmp(raw, sha, 64))
            put(c->root, icons, name, from, icon, record);
        free(raw);
    }
    for (size_t k = 0; before && k < before->nrows; k++) {
        const char *name = before->rows[k].name.value.data;
        unsigned char *raw = NULL;
        size_t n = 0;
        if (row_of(now, name) < now->nrows ||
            leaf_path(icon, c->root, name, ".info") ||
            leaf_path(record, icons, name, "") || ak_exists(record) != 1)
            continue;
        /* The user's files keep the drawer, and the drawer its icon. */
        if (ak_path(from, c->root, name) || ak_exists(from) != 0)
            continue;
        if (!ak_read(record, &raw, &n, 64) && n == 64 &&
            pkg_fs_path_is_link(icon) == 0 && ak_exists(icon) == 1 &&
            hash_of(icon, sha) && !memcmp(raw, sha, 64) && !unlink(icon))
            ak_sync_dir(c->root);
        unlink(record);
        free(raw);
    }
done:
    apkg_snapshot_free(now);
}
