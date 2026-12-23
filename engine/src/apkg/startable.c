/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * Which installed packages can be started, for a list that offers Run only
 * where it works. The rules are those of the start itself (client_ops.c
 * finds the drawer, bundle.c checks its application.json and program); only
 * the program is not read to its end. */
#include "apkg_client.h"
#include "internal.h"
#include "pkg_application.h"
#include <stdlib.h>
#include <string.h>

/* A field of a line: no tab, no line break. */
static void field(ak_buf *b, const char *s, size_t n) {
    char c[2] = {0, 0};
    for (size_t i = 0; s && i < n && s[i]; i++) {
        c[0] = (unsigned char)s[i] < 32 ? ' ' : s[i];
        ak_buf_add(b, "%s", c);
    }
}
static void reason(ak_buf *b, apkg_status code, const apkg_error *e) {
    const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
    if (v && v->message.size)
        field(b, v->message.data, v->message.size);
    else if (code == APKG_TARGET)
        ak_buf_add(b, "it is built for another system");
    else
        ak_buf_add(b, "its program or application.json cannot be read");
}
static int is_system(const char *record) {
    ak_json d = {0};
    int yes = 0;
    if (!ak_entry_files(record, strlen(record), &d))
        yes = ak_equal(&d, ak_member(&d, ak_member(&d, 0, "body"), "kind"),
                       "system");
    ak_json_free(&d);
    return yes;
}
static apkg_status line(ak_buf *b, const apkg_ctx *c, const apkg_snapshot *s,
                        size_t row, int probe) {
    const char *name = s->rows[row].name.value.data;
    struct pkg_application app;
    char container[AK_PATH], canonical[AK_PATH], program[AK_PATH] = "",
        working[AK_PATH], detail[160];
    char *folder = NULL;
    apkg_error *e = NULL;
    apkg_status code = APKG_OK;
    memset(&app, 0, sizeof app);
    ak_buf_add(b, "%s\t", name);
    if (is_system(s->records[row])) {
        ak_buf_add(b, "none\t\t\tit is part of the system\n");
        return b->bad;
    }
    if (ak_path(container, c->root, name))
        return APKG_LIMIT;
    code = ak_launch_folder(s, name, container, &folder, &e);
    if (code == APKG_NOMEM)
        goto done;
    if (code) {
        ak_buf_add(b, "%s\t\t\t", code == APKG_NOT_FOUND ? "none" : "broken");
        reason(b, code, e);
        ak_buf_add(b, "\n");
        code = APKG_OK;
        goto done;
    }
    code = ak_bundle_inspect(folder, s->target, 1, &app, canonical, program,
                             working, &e);
    if (code == APKG_NOMEM)
        goto done;
    int missing = 0;
    for (size_t i = 0; !code && probe && !missing && i < app.nrequirements; i++)
        missing = ak_requirement_now(app.requirements[i].type,
                                     app.requirements[i].id,
                                     app.requirements[i].min_version,
                                     detail) == 1
                      ? (int)i + 1
                      : 0;
    ak_buf_add(b, "%s\t", code || missing ? "broken" : "ready");
    if (strcmp(app.name, app.id)) /* the reader fills in the id */
        field(b, app.name, sizeof app.name);
    ak_buf_add(b, "\t");
    field(b, program, sizeof program);
    ak_buf_add(b, "\t");
    if (code)
        reason(b, code, e);
    else if (missing) {
        ak_buf_add(b, "it needs %s: ", app.requirements[missing - 1].id);
        field(b, detail, sizeof detail);
    }
    ak_buf_add(b, "\n");
    code = APKG_OK;
done:
    apkg_error_free(e);
    free(folder);
    return code ? code : (apkg_status)b->bad;
}
apkg_status apkg_client_startable(const char *root, const char *name,
                                  char **text, apkg_error **error) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    ak_buf b = {0};
    size_t found = 0;
    apkg_status code;
    if (error)
        *error = NULL;
    if (!root || !text)
        return APKG_INVALID;
    *text = NULL;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.root = (apkg_text){root, strlen(root)};
    b.max = AK_MAX;
    ak_buf_add(&b, "%s", "");
    code = apkg_open(&o, &c, error);
    if (!code)
        code = apkg_snapshot_read(c, &s, error);
    if (!code && s->view.state != APKG_ROOT_READY)
        code = s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED
                                                  : APKG_POLICY;
    for (size_t i = 0; !code && i < s->nrows; i++) {
        if (name && strcmp(name, s->rows[i].name.value.data))
            continue;
        found++;
        code = line(&b, c, s, i, name != NULL);
    }
    if (!code && name && !found)
        code = APKG_NOT_FOUND;
    if (!code)
        code = (apkg_status)b.bad;
    if (!code && !b.data && !(b.data = calloc(1, 1)))
        code = APKG_NOMEM;
    if (!code) {
        *text = b.data;
        b.data = NULL;
    }
    free(b.data);
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
