/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * The drawer of the archive that a package is installed without.
 *
 * A signed descriptor lists an archive as its author packed it: one drawer,
 * usually with that drawer's icon beside it (iGame/..., iGame.info). The
 * author's manifest names that drawer (`subdir`), and what is inside it is
 * installed as ROOT/<name>/..., as arospkg 0.8 did. The state entry says so:
 *
 *     "placement": {"drawer": "iGame"}
 *
 * apkg 1.0 installed the whole list instead, as ROOT/<name>/iGame/... Such a
 * package has no placement and stays where it is, through updates as well.
 *
 * The author's decision is read from the signed list: the builder puts the
 * manifest into the drawer `subdir` names, as Package.arospkg.toml, a name it
 * reserves. A package without it is installed whole, whatever its drawers.
 *
 * The signed descriptor stays in the entry byte for byte; its signature and
 * digest are always those of the original. Everything that compares or
 * writes files uses the view made here, with the drawer's name taken off
 * each path. The drawer's own icon is not in the view: beside the drawer it
 * is ROOT/<name>.info, which the user may have moved or replaced. */
#include "internal.h"
#include "pkg_fs.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int files_of(const ak_json *j) {
    return ak_member(j, ak_member(j, 0, "body"), "files");
}
/* The one drawer that holds the whole list, or 0. */
int ak_drawer_only(const ak_json *descriptor, char out[AK_PATH]) {
    int list = files_of(descriptor);
    char path[AK_PATH], icon[AK_PATH] = "";
    *out = 0;
    if (list < 0)
        return 0;
    for (size_t i = (size_t)list + 1; i < descriptor->tokens[list].next;
         i = descriptor->tokens[i].next) {
        if (ak_path_string(descriptor, ak_member(descriptor, (int)i, "path"), path,
                      sizeof path))
            return 0;
        char *slash = strchr(path, '/');
        if (!slash && !ak_equal(descriptor,
                                ak_member(descriptor, (int)i, "type"),
                                "directory")) {
            if (*icon)
                return 0;
            strcpy(icon, path);
            continue;
        }
        if (slash)
            *slash = 0;
        if (*out && strcmp(out, path))
            return 0;
        strcpy(out, path);
    }
    if (!*out)
        return 0;
    size_t n = strlen(out);
    return !*icon || (!strncmp(icon, out, n) && !strcmp(icon + n, ".info"));
}
/* The drawer the author's `subdir` names, or 0. */
int ak_drawer_declared(const ak_json *descriptor, char out[AK_PATH]) {
    static const char manifest[] = "/Package.arospkg.toml";
    int list = files_of(descriptor);
    char path[AK_PATH], drawer[AK_PATH] = "";
    *out = 0;
    if (list < 0)
        return 0;
    for (size_t i = (size_t)list + 1; i < descriptor->tokens[list].next;
         i = descriptor->tokens[i].next) {
        if (ak_path_string(descriptor, ak_member(descriptor, (int)i, "path"),
                           path, sizeof path))
            return 0;
        char *slash = strchr(path, '/');
        if (!slash || strcmp(slash, manifest) ||
            !ak_equal(descriptor, ak_member(descriptor, (int)i, "type"), "file"))
            continue;
        if (*drawer)
            return 0;
        *slash = 0;
        strcpy(drawer, path);
    }
    /* Nothing of the package may lie beside it but its icon. */
    size_t n = strlen(drawer);
    for (size_t i = (size_t)list + 1; n && i < descriptor->tokens[list].next;
         i = descriptor->tokens[i].next) {
        ak_path_string(descriptor, ak_member(descriptor, (int)i, "path"), path,
                       sizeof path);
        if (strncmp(path, drawer, n) ||
            (path[n] && path[n] != '/' && strcmp(path + n, ".info")))
            return 0;
    }
    strcpy(out, drawer);
    return n != 0;
}
/* Files in a drawer of that name. A file called like it is a program: a
 * drawer Synchr with the program Synchr in it is the usual form. */
static int has_drawer(const ak_json *j, const char *name) {
    int list = files_of(j);
    size_t n = strlen(name);
    char path[AK_PATH];
    if (list < 0)
        return 0;
    for (size_t i = (size_t)list + 1; i < j->tokens[list].next;
         i = j->tokens[i].next)
        if (!ak_path_string(j, ak_member(j, (int)i, "path"), path, sizeof path) &&
            !strncmp(path, name, n) &&
            (path[n] == '/' ||
             (!path[n] && ak_equal(j, ak_member(j, (int)i, "type"), "directory"))))
            return 1;
    return 0;
}
/* The drawer a new build of an installed package is taken from: only for a
 * package that already lives without it. A 0.8 package may have been the
 * whole archive, drawer included; such a one is left as it is. */
int ak_drawer_kept(const apkg_package *old, const apkg_package *nw,
                   char out[AK_PATH]) {
    *out = 0;
    if (!old || (ak_package_unsigned(nw) && !ak_package_archive(nw)) || ak_package_system(nw) ||
        (!old->drawer && !ak_package_unsigned(old)) ||
        (!ak_drawer_declared(&nw->json, out) && !ak_drawer_only(&nw->json, out)))
        return 0;
    if (!old->drawer && has_drawer(&old->json, out))
        *out = 0;
    return *out != 0;
}
/* The drawer a package that is not installed is placed without. When one of
 * apkg 1.0 was removed here and left files of the user in ROOT/<name>/Drawer,
 * the program comes back to them: the list is installed whole again. */
int ak_drawer_fresh(const char *root, const apkg_package *nw, char out[AK_PATH]) {
    char dir[AK_PATH], old[AK_PATH], inner[AK_PATH];
    struct stat st;
    /* Nobody declared the drawer of an archive without a manifest: it is the
     * one that holds everything. */
    int archive = ak_package_archive(nw);
    if ((ak_package_unsigned(nw) && !archive) || ak_package_system(nw) ||
        !(archive ? ak_drawer_only(&nw->json, out)
                  : ak_drawer_declared(&nw->json, out)))
        return 0;
    if (snprintf(inner, sizeof inner, "%s/%s", out, out) < (int)sizeof inner &&
        !has_drawer(&nw->json, inner) && !ak_path(dir, root, nw->name) &&
        !ak_path(old, dir, out) && !pkg_fs_lstat(old, &st) &&
        S_ISDIR(st.st_mode))
        *out = 0;
    return *out != 0;
}
/* The descriptor with `drawer` taken off every path; NULL with errno. */
static char *view(const ak_json *j, const char *drawer) {
    int list = files_of(j), rows = 0;
    size_t n = strlen(drawer);
    ak_buf b = {0};
    char path[AK_PATH];
    b.max = AK_MAX;
    if (list < 0) {
        errno = EINVAL;
        return NULL;
    }
    const ak_token *a = &j->tokens[list];
    /* AROS printf may scan to the end even for a short precision.
       Copy each JSON span once, including on large manifests. */
    ak_buf_put(&b, j->text, a->start);
    ak_buf_put(&b, "[", 1);
    for (size_t i = (size_t)list + 1; i < a->next && !b.bad;
         i = j->tokens[i].next) {
        int t = ak_member(j, (int)i, "path");
        if (ak_string(j, t, path, sizeof path)) {
            b.bad = APKG_INVALID;
            break;
        }
        if (strncmp(path, drawer, n)) {
            b.bad = APKG_INVALID;
            break;
        }
        if (path[n] != '/') { /* the drawer itself, or its icon */
            if (path[n] && strcmp(path + n, ".info"))
                b.bad = APKG_INVALID;
            continue;
        }
        const ak_token *row = &j->tokens[i], *p = &j->tokens[t];
        if (rows++)
            ak_buf_put(&b, ",", 1);
        ak_buf_put(&b, j->text + row->start, p->start - row->start);
        ak_buf_path(&b, path + n + 1);
        ak_buf_put(&b, j->text + p->end, row->end - p->end);
    }
    ak_buf_put(&b, "]", 1);
    ak_buf_put(&b, j->text + a->end, j->size - a->end);
    if (b.bad) {
        free(b.data);
        errno = b.bad == APKG_NOMEM ? ENOMEM : EINVAL;
        return NULL;
    }
    return b.data;
}
/* `drawer` as a state entry names it. */
int ak_drawer_valid(const ak_json *j, int placement) {
    char name[AK_PATH];
    return ak_fields(j, placement, (const char *const[]){"drawer"}, 1) &&
           !ak_path_string(j, ak_member(j, placement, "drawer"), name,
                      sizeof name) &&
           ak_valid_path(name) && !strchr(name, '/');
}
/* Apply an entry's drawer to its package: p->json becomes the view, p->raw
 * stays what was signed. */
apkg_status ak_drawer_apply(apkg_package *p, const char *drawer) {
    ak_json placed = {0};
    char *text = view(&p->json, drawer);
    if (!text)
        return errno == ENOMEM ? APKG_NOMEM : APKG_INVALID;
    int parsed = ak_json_parse(text, strlen(text), &placed);
    free(text);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    if (!(p->drawer = ak_copy(drawer, strlen(drawer)))) {
        ak_json_free(&placed);
        return APKG_NOMEM;
    }
    ak_json_free(&p->json);
    p->json = placed;
    return APKG_OK;
}
/* The file list of one state entry as it lies in the package's drawer. */
apkg_status ak_entry_files(const char *record, size_t size, ak_json *out) {
    ak_json j = {0};
    char drawer[AK_PATH] = "", *text;
    int parsed = ak_json_parse(record, size, &j);
    memset(out, 0, sizeof *out);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    int name = ak_member(&j, ak_member(&j, 0, "placement"), "drawer");
    text = ak_slice(&j, ak_member(&j, 0, "descriptor"));
    if (name >= 0 && ak_path_string(&j, name, drawer, sizeof drawer)) {
        free(text);
        ak_json_free(&j);
        return APKG_INVALID;
    }
    ak_json_free(&j);
    if (!text)
        return APKG_NOMEM;
    parsed = ak_json_parse(text, strlen(text), out);
    free(text);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    if (!*drawer)
        return APKG_OK;
    text = view(out, drawer);
    ak_json_free(out);
    if (!text)
        return errno == ENOMEM ? APKG_NOMEM : APKG_INVALID;
    parsed = ak_json_parse(text, strlen(text), out);
    free(text);
    return !parsed ? APKG_OK : parsed == -2 ? APKG_NOMEM : APKG_INVALID;
}
/* Whether `nw` may take the place of the installed `old`: a newer build of
 * the same publisher, or the signed build of a package that came from
 * arospkg 0.8 without a signature. That one has no publisher to compare;
 * the plan names the new one and the user approves it. An archive of AROS
 * Archives is followed by a later one of that source only, and follows
 * nothing else: to change the source the user removes the application first.
 * Where the versions have no order, the later upload is the later one. */
int ak_supersedes(const apkg_package *old, const apkg_package *nw) {
    int order = ak_version_compare(old->version, nw->version);
    int archive = ak_package_archive(old);
    if (archive != ak_package_archive(nw))
        return 0;
    if (archive)
        return order == -1 || (order != 1 && nw->revision > old->revision);
    if (ak_package_unsigned(old) && !ak_package_unsigned(nw))
        return order == -1 || order == 2 ||
               (order == 0 && nw->revision >= old->revision);
    return !strcmp(old->authority, nw->authority) &&
           (order == -1 || (order == 0 && nw->revision > old->revision));
}
