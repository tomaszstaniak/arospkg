/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * What a package needs, as one JSON object for a client that shows it before
 * anything is planned: the packages it names in its relations, and its system
 * requirements with what this machine has now. It decides nothing; the plan
 * checks the same facts again. */
#include "apkg_client.h"
#include "internal.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static void text_member(ak_buf *b, const ak_json *j, int object,
                        const char *key) {
    char v[256];
    if (ak_string(j, ak_member(j, object, key), v, sizeof v))
        v[0] = 0;
    ak_buf_add(b, "\"%s\":", key);
    ak_put_text(b, v, strlen(v));
}
static void family(ak_buf *b, const ak_json *j, int relations,
                   const char *name) {
    int a = relations < 0 ? -1 : ak_member(j, relations, name), n = 0;
    ak_buf_add(b, "\"%s\":[", name);
    if (a >= 0)
        for (size_t i = (size_t)a + 1; i < j->tokens[a].next;
             i = j->tokens[i].next) {
            ak_buf_add(b, "%s{", n++ ? "," : "");
            text_member(b, j, (int)i, "min_version");
            ak_buf_add(b, ",");
            text_member(b, j, (int)i, "name");
            ak_buf_add(b, "}");
        }
    ak_buf_add(b, "],");
}
/* The installed packages whose dependencies name `name`. */
static void needed_by(ak_buf *b, const apkg_snapshot *s, const char *name) {
    int n = 0;
    ak_buf_add(b, "\"needed_by\":[");
    for (size_t r = 0; r < s->nrows; r++) {
        ak_json d = {0};
        if (!ak_entry_files(s->records[r], strlen(s->records[r]), &d)) {
            int a = ak_member(&d, ak_member(&d, ak_member(&d, 0, "body"), "relations"), "depends");
            for (size_t i = (size_t)a + 1; a >= 0 && i < d.tokens[a].next; i = d.tokens[i].next)
                if (ak_equal(&d, ak_member(&d, (int)i, "name"), name)) {
                    const apkg_text *who = &s->rows[r].name.value;
                    ak_buf_add(b, "%s", n++ ? "," : "");
                    ak_put_text(b, who->data, who->size);
                    break;
                }
        }
        ak_json_free(&d);
    }
    ak_buf_add(b, "],");
}
/* The array `a` of requirements, each looked up on this system now. */
static void system_now(ak_buf *b, const ak_json *j, int a) {
    static const char *const states[] = {"satisfied", "missing",
                                         "undetermined"};
    int n = 0;
    ak_buf_add(b, "[");
    if (a >= 0)
        for (size_t i = (size_t)a + 1; i < j->tokens[a].next;
             i = j->tokens[i].next) {
            char type[24], id[64], detail[160];
            uint64_t min = 0;
            int state = 2;
            if (ak_string(j, ak_member(j, (int)i, "type"), type, sizeof type) ||
                ak_string(j, ak_member(j, (int)i, "id"), id, sizeof id) ||
                ak_u64(j, ak_member(j, (int)i, "min_version"), &min))
                continue;
            state = ak_requirement_now(type, id, min, detail);
            ak_buf_add(b, "%s{\"detail\":", n++ ? "," : "");
            ak_put_text(b, detail, strlen(detail));
            ak_buf_add(b, ",");
            text_member(b, j, (int)i, "id");
            ak_buf_add(b, ",\"min_version\":\"%" PRIu64 "\",\"state\":\"%s\",",
                       min, states[state]);
            text_member(b, j, (int)i, "type");
            ak_buf_add(b, "}");
        }
    ak_buf_add(b, "]");
}
/* `j` is a descriptor; `s` and `name` are given for an installed one. */
static void needs(ak_buf *b, const ak_json *j, const apkg_snapshot *s, const char *name) {
    int body = ak_member(j, 0, "body"),
        relations = ak_member(j, body, "relations"),
        a = ak_member(j, body, "requires_system");
    ak_buf_add(b, "{");
    family(b, j, relations, "conflicts");
    family(b, j, relations, "depends");
    if (s)
        needed_by(b, s, name);
    family(b, j, relations, "recommends");
    family(b, j, relations, "replaces");
    ak_buf_add(b, "\"requires_system\":");
    system_now(b, j, a);
    ak_buf_add(b, "}");
}
void ak_needs_json(ak_buf *b, const ak_json *j) { needs(b, j, NULL, NULL); }
/* For search: what the offered build requires, not looked up; nothing when
 * it requires nothing. */
void ak_requires_json(ak_buf *b, const void *descriptor, size_t size) {
    ak_json j = {0};
    if (!ak_json_parse(descriptor, size, &j)) {
        int a = ak_member(&j, ak_member(&j, 0, "body"), "requires_system"), n = 0;
        for (size_t i = (size_t)a + 1; a >= 0 && i < j.tokens[a].next;
             i = j.tokens[i].next) {
            ak_buf_add(b, "%s{", n++ ? "," : ",\"requires_system\":[");
            text_member(b, &j, (int)i, "id");
            ak_buf_add(b, ",");
            text_member(b, &j, (int)i, "min_version");
            ak_buf_add(b, ",");
            text_member(b, &j, (int)i, "type");
            ak_buf_add(b, "}");
        }
        if (n)
            ak_buf_add(b, "]");
    }
    ak_json_free(&j);
}
apkg_status apkg_client_requires_now(const char *requires, char **json,
                                     apkg_error **error) {
    ak_json j = {0};
    ak_buf b = {0};
    apkg_status code;
    if (error)
        *error = NULL;
    if (!requires || !json)
        return APKG_INVALID;
    *json = NULL;
    b.max = AK_MAX;
    code = ak_json_parse(requires, strlen(requires), &j);
    if (!code) {
        ak_buf_add(&b, "{\"requires_system\":");
        system_now(&b, &j, 0);
        ak_buf_add(&b, "}");
        code = (apkg_status)b.bad;
    }
    if (!code) {
        *json = b.data;
        b.data = NULL;
    }
    free(b.data);
    ak_json_free(&j);
    return code;
}
apkg_status apkg_client_installed_needs(const char *root, const char *name,
                                        char **json, apkg_error **error) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    ak_json d = {0};
    ak_buf b = {0};
    size_t i = 0;
    apkg_status code;
    if (error)
        *error = NULL;
    if (!root || !name || !json)
        return APKG_INVALID;
    *json = NULL;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.root = (apkg_text){root, strlen(root)};
    b.max = AK_MAX;
    code = apkg_open(&o, &c, error);
    if (!code)
        code = apkg_snapshot_read(c, &s, error);
    if (!code && s->view.state != APKG_ROOT_READY)
        code = s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED
                                                  : APKG_POLICY;
    if (!code) {
        while (i < s->nrows && strcmp(s->rows[i].name.value.data, name))
            i++;
        code = i < s->nrows
                   ? ak_entry_files(s->records[i], strlen(s->records[i]), &d)
                   : APKG_NOT_FOUND;
    }
    if (!code) {
        needs(&b, &d, s, name);
        code = (apkg_status)b.bad;
    }
    if (!code) {
        *json = b.data;
        b.data = NULL;
    }
    free(b.data);
    ak_json_free(&d);
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
