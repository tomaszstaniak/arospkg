/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * The texts behind the everyday commands (everyday.h). */
#include "everyday.h"
#include "internal.h"
#include "pkg_target.h"
#include "../../components/arospkg/src/libpkg/app.h"
#include "../../components/arospkg/src/libpkg/json.h"
#include "../../components/arospkg/src/libpkg/news.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define INDEX_MAX (16u * 1024u * 1024u)
#define LEGACY_RECORDS ".apkg-legacy/db/installed"

/* As app_stage of 0.8's ops.c, from the record it kept. */
char *ak_day_describe(const char *record) {
    char id[PKG_MAXID] = "", version[64] = "", arch[16] = "", abi[8] = "", why[160], *out = NULL;
    req_ent reqs[MAXREQ];
    pkg_launch launch;
    int nreq = 0;
    js_tok *t;
    int n = js_parse_alloc(record, strlen(record), &t, PKG_JSON_MAXTOK);
    if (n <= 0)
        return NULL;
    if (launch_from_object(record, t, n, js_member(record, t, n, 0, "launch"), &launch, why, sizeof why) == 1 &&
        !js_str(record, t, js_member(record, t, n, 0, "name"), id, sizeof id) &&
        !js_str(record, t, js_member(record, t, n, 0, "version"), version, sizeof version) &&
        !js_str(record, t, js_member(record, t, n, 0, "arch"), arch, sizeof arch) &&
        !js_str(record, t, js_member(record, t, n, 0, "abi"), abi, sizeof abi)) {
        if (req_parse(record, t, n, 0, reqs, MAXREQ, &nreq, why, sizeof why))
            nreq = 0;
        out = app_text(id, version, js_long(record, t, js_member(record, t, n, 0, "revision"), 0), arch, abi,
                       reqs, nreq, &launch);
    }
    free(t);
    return out;
}

/* ---- writing ------------------------------------------------------------ */

/* A string for readers that leave escapes as they are: no quotes, no
 * backslashes and no control characters are put in, so none need one. */
static void text_n(ak_buf *b, const char *s, size_t n) {
    ak_buf_add(b, "\"");
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char put = (char)(c == '"' ? '\'' : c == '\\' ? '/' : c < 32 ? ' ' : c);
        ak_buf_put(b, &put, 1);
    }
    ak_buf_add(b, "\"");
}
static void text(ak_buf *b, const char *s) { text_n(b, s, strlen(s)); }
static void member(ak_buf *b, const char *key, const char *value) {
    ak_buf_add(b, ", \"%s\": ", key);
    text(b, value);
}
static void member_t(ak_buf *b, const char *key, apkg_text v) {
    ak_buf_add(b, ", \"%s\": ", key);
    text_n(b, v.data ? v.data : "", v.size);
}
static void field(ak_buf *b, const char *key, apkg_bytes presentation, const char *name, int always) {
    char *v = NULL;
    if (!apkg_presentation_field(presentation, name, &v, NULL) && v)
        member(b, key, v);
    else if (always)
        member(b, key, "");
    apkg_client_text_free(v);
}
/* One family of a descriptor's relations in 0.8's form: "folio >= 0.6". */
static void family(ak_buf *b, const ak_json *j, int relations, const char *name, int objects) {
    int a = ak_member(j, relations, name), n = 0;
    ak_buf_add(b, ",\n  \"%s\": [", name);
    for (size_t i = (size_t)a + 1; a >= 0 && i < j->tokens[a].next; i = j->tokens[i].next) {
        char id[256], version[256] = "", both[520];
        if (ak_string(j, ak_member(j, (int)i, "name"), id, sizeof id))
            continue;
        ak_string(j, ak_member(j, (int)i, "min_version"), version, sizeof version);
        ak_buf_add(b, n++ ? ", " : "");
        if (objects) {
            ak_buf_add(b, "{ \"id\": \"%s\"", id);
            if (*version)
                member(b, "min_version", version);
            ak_buf_add(b, ", \"reason\": \"\" }");
            continue;
        }
        /* A version 0.8 cannot order would make the entry unreadable to it. */
        if (*version && !strcmp(name, "depends") && !ak_version_compare(version, version))
            snprintf(both, sizeof both, "%s >= %s", id, version);
        else
            snprintf(both, sizeof both, "%s", id);
        text(b, both);
    }
    ak_buf_add(b, "]");
}
static void requirements(ak_buf *b, const ak_json *j, int body) {
    int a = ak_member(j, body, "requires_system"), n = 0;
    ak_buf_add(b, ",\n  \"requires_system\": [");
    for (size_t i = (size_t)a + 1; a >= 0 && i < j->tokens[a].next; i = j->tokens[i].next) {
        char type[32] = "", id[80] = "";
        uint64_t least = 0;
        ak_string(j, ak_member(j, (int)i, "type"), type, sizeof type);
        ak_string(j, ak_member(j, (int)i, "id"), id, sizeof id);
        ak_u64(j, ak_member(j, (int)i, "min_version"), &least);
        ak_buf_add(b, "%s{ \"type\": \"%s\", \"id\": \"%s\"", n++ ? ", " : "", type, id);
        if (least)
            ak_buf_add(b, ", \"min_version\": %" PRIu64, least);
        ak_buf_add(b, " }");
    }
    ak_buf_add(b, "]");
}
static const char *kind_word(const ak_json *j, int body) {
    return ak_equal(j, ak_member(j, body, "kind"), "application") ? "app"
           : ak_equal(j, ak_member(j, body, "kind"), "system")    ? "system"
                                                                  : "data";
}

/* ---- the unsigned catalogue --------------------------------------------- */

typedef struct {
    char *raw;
    size_t size;
    js_tok *t;
    int n, packages;
} loose;
static void loose_free(loose *x) {
    free(x->raw);
    free(x->t);
    memset(x, 0, sizeof *x);
}
static int loose_read(const char *path, loose *x) {
    unsigned char *raw = NULL;
    memset(x, 0, sizeof *x);
    if (!*path || ak_read(path, &raw, &x->size, INDEX_MAX))
        return -1;
    x->raw = (char *)raw;
    x->n = js_parse_alloc(x->raw, x->size, &x->t, PKG_JSON_MAXTOK);
    x->packages = x->n > 0 ? js_member(x->raw, x->t, x->n, 0, "packages") : -1;
    if (x->packages < 0 || x->t[x->packages].type != JS_ARR) {
        loose_free(x);
        return -1;
    }
    return 0;
}
static void loose_text(const loose *x, int el, const char *key, char *out, size_t n) {
    if (js_str(x->raw, x->t, js_member(x->raw, x->t, x->n, el, key), out, n))
        out[0] = 0;
}
static int loose_find(const loose *x, const char *id, const char *arch, const char *abi) {
    if (!x->raw)
        return -1;
    for (int el = js_child(x->t, x->n, x->packages); el >= 0; el = js_sibling(x->t, x->n, el)) {
        char a[256], b[32], c[16];
        loose_text(x, el, "id", a, sizeof a);
        if (strcmp(a, id))
            continue;
        loose_text(x, el, "arch", b, sizeof b);
        loose_text(x, el, "abi", c, sizeof c);
        if (!strcmp(b, arch) && !strcmp(c, abi))
            return el;
    }
    return -1;
}
static void loose_copy(ak_buf *b, const loose *x, int el, const char *key) {
    int v = js_member(x->raw, x->t, x->n, el, key);
    if (v < 0)
        return;
    int from = x->t[v].start, to = x->t[v].end, quoted = x->t[v].type == JS_STR;
    ak_buf_add(b, ", \"%s\": %s", key, quoted ? "\"" : "");
    ak_buf_put(b, x->raw + from, (size_t)(to - from));
    if (quoted)
        ak_buf_put(b, "\"", 1);
}
void ak_day_unsigned_path(const char *root, int create, char *out, size_t size) {
    char folder[AK_PATH], path[AK_PATH];
    out[0] = 0;
    if (!apkg_client_root_data(root, "pkgmanager", create, folder, sizeof folder) &&
        !ak_path(path, folder, "index-v3.json") && strlen(path) < size)
        strcpy(out, path);
}

/* A revision the catalogue never stated: 0.8 shows none for it, and the
 * signed form has to say 1. */
static long long stated(const loose *x, int el, const char *version, uint64_t revision) {
    char v[256];
    if (el < 0 || revision != 1)
        return (long long)revision;
    loose_text(x, el, "version", v, sizeof v);
    return !strcmp(v, version) && js_member(x->raw, x->t, x->n, el, "revision") < 0 ? 0 : 1;
}

/* ---- a root of this engine ---------------------------------------------- */

/* A target as the views have it, which need not end with a zero. */
static int target_parse(apkg_text text, struct pkg_target *t) {
    char copy[PKG_TARGET_MAX + 1], why[160];
    if (!text.data || text.size >= sizeof copy)
        return -1;
    memcpy(copy, text.data, text.size);
    copy[text.size] = 0;
    return pkg_target_parse(copy, t, why, sizeof why);
}
static apkg_status offer(ak_buf *b, const ak_offer *o, const loose *x, int first) {
    const apkg_channel_entry_view *r = o->row;
    struct pkg_target t;
    char sha[65], name[256], version[256], theirs[256];
    ak_json j = {0};
    if (target_parse(r->target, &t))
        return APKG_TARGET;
    int parsed = ak_json_parse(r->descriptor.data, r->descriptor.size, &j);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    int body = ak_member(&j, 0, "body"), relations = ak_member(&j, body, "relations");
    snprintf(name, sizeof name, "%.*s", (int)r->name.size, r->name.data);
    snprintf(version, sizeof version, "%.*s", (int)r->version.size, r->version.data);
    int el = loose_find(x, name, t.cpu, t.abi), same = 0;
    if (el >= 0) {
        long long rev = js_long(x->raw, x->t, js_member(x->raw, x->t, x->n, el, "revision"), 1);
        loose_text(x, el, "version", theirs, sizeof theirs);
        same = !strcmp(theirs, version) && rev == (long long)r->revision;
    }
    ak_tohex(r->archive_digest.bytes, 32, sha);
    ak_buf_add(b, "%s\n { \"id\": \"%s\"", first ? "" : ",", name);
    member(b, "version", version);
    ak_buf_add(b, ", \"revision\": %lld", stated(x, el, version, r->revision));
    field(b, "summary", r->presentation, "summary", 1);
    field(b, "category", r->presentation, "category", 1);
    ak_buf_add(b, ", \"arch\": \"%s\", \"abi\": \"%s\"", t.cpu, t.abi);
    ak_buf_add(b, ", \"size\": %" PRIu64 ", \"sha256\": \"%s\", \"url\": \"%s/archives/%s.pkg\"", r->archive_bytes, sha,
               o->source->endpoint, sha);
    field(b, "license", r->presentation, "license", 0);
    if (el >= 0 && js_member(x->raw, x->t, x->n, el, "source") >= 0)
        loose_copy(b, x, el, "source");
    else
        field(b, "source", r->presentation, "repository", 0);
    if (r->first_added.size)
        member_t(b, "first_added", r->first_added);
    if (r->app_first_added.size)
        member_t(b, "app_first_added", r->app_first_added);
    if (el >= 0 && js_member(x->raw, x->t, x->n, el, "kind") >= 0)
        loose_copy(b, x, el, "kind");
    else
        member(b, "kind", kind_word(&j, body));
    family(b, &j, relations, "depends", 0);
    family(b, &j, relations, "conflicts", 0);
    family(b, &j, relations, "replaces", 0);
    if (el >= 0 && js_member(x->raw, x->t, x->n, el, "recommends") >= 0)
        loose_copy(b, x, el, "recommends"); /* with the reasons in words */
    else
        family(b, &j, relations, "recommends", 1);
    requirements(b, &j, body);
    if (el >= 0) {
        loose_copy(b, x, el, "name");
        loose_copy(b, x, el, "subdir");
        loose_copy(b, x, el, "launch");
        loose_copy(b, x, el, "post_install_notes");
        if (same) { /* said of that very build */
            loose_copy(b, x, el, "review");
            loose_copy(b, x, el, "runtime_tests");
            loose_copy(b, x, el, "updated");
        }
    }
    ak_buf_add(b, " }");
    ak_json_free(&j);
    return APKG_OK;
}
static apkg_status add_offer(ak_day *d, const ak_offer *o) {
    ak_day_offer *v = &d->offers[d->noffers];
    if (!(v->name = ak_copy(o->row->name.data, o->row->name.size)))
        return APKG_NOMEM;
    snprintf(v->state, sizeof v->state, "%s", o->state);
    snprintf(v->source, sizeof v->source, "%s", o->source->name);
    d->noffers++;
    return APKG_OK;
}
static apkg_status catalogue(const char *root, ak_day *d, const loose *x, apkg_error **e) {
    ak_offers o;
    ak_buf b = {0};
    struct pkg_target own;
    char why[160];
    size_t used = 0;
    apkg_status code = ak_offers_open(root, &o, e);
    if (code)
        return code;
    b.max = INDEX_MAX;
    ak_buf_add(&b, "{ \"schema\": 3, \"packages\": [");
    if (!(d->offers = calloc(o.n ? o.n : 1, sizeof *d->offers)))
        code = APKG_NOMEM;
    for (size_t i = 0; !code && i < o.n; i++) {
        /* A system package is the system's to update, never a row here. */
        if (!strcmp(o.v[i].state, "system"))
            continue;
        code = add_offer(d, &o.v[i]);
        if (!code)
            code = offer(&b, &o.v[i], x, !used++);
    }
    /* Builds for other systems: only the unsigned catalogue lists them. */
    if (!code && x->raw && !pkg_target_parse(d->target, &own, why, sizeof why))
        for (int el = js_child(x->t, x->n, x->packages); el >= 0; el = js_sibling(x->t, x->n, el)) {
            char arch[32], abi[16];
            loose_text(x, el, "arch", arch, sizeof arch);
            loose_text(x, el, "abi", abi, sizeof abi);
            if (!strcmp(arch, own.cpu) && !strcmp(abi, own.abi))
                continue;
            ak_buf_add(&b, "%s\n ", used++ ? "," : "");
            ak_buf_put(&b, x->raw + x->t[el].start, (size_t)(x->t[el].end - x->t[el].start));
        }
    ak_buf_add(&b, "\n] }\n");
    if (!code && b.bad)
        code = (apkg_status)b.bad;
    if (!code && o.kept) {
        d->index = b.data;
        d->index_size = b.size;
        b.data = NULL;
        d->index_time = o.fetched;
        strcpy(d->digest, o.digest);
        for (size_t k = 0; k < o.nsources; k++)
            if (o.channels[k]) {
                size_t n = strlen(d->catalogue);
                snprintf(d->catalogue + n, sizeof d->catalogue - n, "%s%s", n ? ", " : "", o.sources[k].endpoint);
            }
    }
    free(b.data);
    ak_offers_close(&o);
    return code;
}

/* What 0.8 recorded about the same build before the import. */
static int before_import(const char *root, const char *name, const char *version, loose *x) {
    char folder[AK_PATH], leaf[300], path[AK_PATH], theirs[256];
    unsigned char *raw = NULL;
    memset(x, 0, sizeof *x);
    snprintf(leaf, sizeof leaf, "%s.json", name);
    if (ak_path(folder, root, LEGACY_RECORDS) || ak_path(path, folder, leaf) || ak_read(path, &raw, &x->size, AK_MAX))
        return -1;
    x->raw = (char *)raw;
    x->n = js_parse_alloc(x->raw, x->size, &x->t, PKG_JSON_MAXTOK);
    if (x->n > 0) {
        loose_text(x, 0, "version", theirs, sizeof theirs);
        /* The import writes "02/2024" as "02-2024". */
        for (char *c = theirs; *c; c++)
            if (*c == '/')
                *c = '-';
        if (!strcmp(theirs, version))
            return 0;
    }
    loose_free(x);
    return -1;
}
static apkg_status record(const char *root, const apkg_snapshot *s, size_t i, unsigned want, const loose *x,
                          ak_day_record *out, apkg_error **e) {
    apkg_inspection *in = NULL;
    ak_json j = {0};
    ak_buf b = {0};
    struct pkg_target t;
    char name[256], version[256];
    loose old;
    apkg_status code = apkg_snapshot_inspect(s, i, &in, e);
    if (code)
        return code;
    const apkg_inspection_view *v = apkg_inspection_get(in);
    b.max = INDEX_MAX;
    snprintf(name, sizeof name, "%.*s", (int)v->name.size, v->name.data);
    snprintf(version, sizeof version, "%.*s", (int)v->version.size, v->version.data);
    if (target_parse(v->target, &t))
        code = APKG_TARGET;
    if (!code)
        code = ak_entry_files(s->records[i], strlen(s->records[i]), &j);
    if (code)
        goto done;
    int body = ak_member(&j, 0, "body");
    int had = !before_import(root, name, version, &old);
    long long revision = stated(x, loose_find(x, name, t.cpu, t.abi), version, v->revision);
    if (had && v->revision == 1 && js_long(old.raw, old.t, js_member(old.raw, old.t, old.n, 0, "revision"), 0) == 0)
        revision = 0;
    ak_buf_add(&b, "{\n  \"schema\": 1");
    ak_buf_add(&b, ",\n  \"name\": \"%s\", \"id\": \"%s\"", name, name);
    member(&b, "version", version);
    ak_buf_add(&b, ", \"revision\": %lld, \"arch\": \"%s\", \"abi\": \"%s\"", revision, t.cpu, t.abi);
    member(&b, "kind", kind_word(&j, body));
    field(&b, "summary", v->presentation, "summary", 1);
    field(&b, "category", v->presentation, "category", 1);
    ak_buf_add(&b, ",\n  \"dir\": \"%s\"", name);
    if (had) {
        loose_copy(&b, &old, 0, "subdir");
        loose_copy(&b, &old, 0, "installed");
        loose_copy(&b, &old, 0, "origin");
        loose_copy(&b, &old, 0, "archive_sha256");
        loose_copy(&b, &old, 0, "archive_size");
        loose_copy(&b, &old, 0, "post_install_notes");
    } else if (want & AK_DAY_CONTENTS) {
        char when[32];
        ak_day_installed_when(root, name, when, sizeof when);
        member(&b, "installed", when);
    }
    ak_buf_add(&b, ",\n  \"reason\": \"%s\", \"relations_schema\": 1",
               v->reason == APKG_REASON_DEPENDENCY || v->reason == APKG_REASON_RECOMMENDATION ? "dependency" : "explicit");
    if (!had) { /* the author's words, as the catalogue has them */
        int el = loose_find(x, name, t.cpu, t.abi);
        if (el >= 0)
            loose_copy(&b, x, el, "post_install_notes");
    }
    int relations = ak_member(&j, body, "relations");
    family(&b, &j, relations, "depends", 0);
    family(&b, &j, relations, "conflicts", 0);
    family(&b, &j, relations, "replaces", 0);
    requirements(&b, &j, body);
    ak_buf_add(&b, ",\n  \"authority\": ");
    text_n(&b, v->authority.data ? v->authority.data : "", v->authority.size);
    ak_buf_add(&b, ", \"signature\": \"%s\", \"signature_scope\": \"descriptor\", \"authortrust\": \"%s\"",
               v->signature == APKG_SIGNATURE_VALID ? "verified" : v->signature == APKG_SIGNATURE_ABSENT ? "none" : "invalid",
               v->author_trust == APKG_TRUST_ACCEPTED ? "accepted" : v->author_trust == APKG_TRUST_UNKNOWN ? "unknown" : "rejected");
    if (want & AK_DAY_CONTENTS) {
        int files = ak_member(&j, body, "files"), n = 0;
        ak_buf_add(&b, ",\n  \"contents\": [");
        for (size_t k = (size_t)files + 1; files >= 0 && k < j.tokens[files].next; k = j.tokens[k].next) {
            char path[AK_PATH], sha[65];
            uint64_t size = 0;
            if (!ak_equal(&j, ak_member(&j, (int)k, "type"), "file") ||
                ak_path_string(&j, ak_member(&j, (int)k, "path"), path, sizeof path) ||
                ak_string(&j, ak_member(&j, (int)k, "sha256"), sha, sizeof sha))
                continue;
            ak_u64(&j, ak_member(&j, (int)k, "size"), &size);
            ak_buf_add(&b, "%s\n    { \"path\": ", n++ ? "," : "");
            text(&b, path);
            ak_buf_add(&b, ", \"sha256\": \"%s\", \"size\": %" PRIu64 " }", sha, size);
        }
        ak_buf_add(&b, "\n  ]");
    }
    ak_buf_add(&b, "\n}\n");
    if (had)
        loose_free(&old);
    if (b.bad)
        code = (apkg_status)b.bad;
    else if (!(out->name = ak_copy(name, strlen(name))))
        code = APKG_NOMEM;
    else {
        out->text = b.data;
        b.data = NULL;
    }
done:
    free(b.data);
    ak_json_free(&j);
    apkg_inspection_free(in);
    return code;
}
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int by_name(const void *a, const void *b) {
    const char *x = ((const ak_day_record *)a)->name, *y = ((const ak_day_record *)b)->name;
    for (; *x && lower((unsigned char)*x) == lower((unsigned char)*y); x++, y++)
        ;
    return lower((unsigned char)*x) - lower((unsigned char)*y);
}
static apkg_status own_records(const char *root, unsigned want, const loose *x, ak_day *d, apkg_error **e) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.root = (apkg_text){root, strlen(root)};
    apkg_status code = apkg_open(&o, &c, e);
    if (!code)
        code = apkg_snapshot_read(c, &s, e);
    if (!code && !(d->records = calloc(s->nrows ? s->nrows : 1, sizeof *d->records)))
        code = APKG_NOMEM;
    for (size_t i = 0; !code && i < s->nrows; i++) {
        code = record(root, s, i, want, x, &d->records[d->nrecords], e);
        if (!code)
            d->nrecords++;
    }
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}

/* ---- a root of arospkg 0.8 ---------------------------------------------- */

static int ends(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a > b && !strcmp(s + a - b, tail);
}
static apkg_status their_records(const char *root, ak_day *d) {
    char folder[AK_PATH], path[AK_PATH];
    struct dirent *f;
    size_t room = 0;
    DIR *dir;
    if (ak_path(folder, root, "db/installed"))
        return APKG_LIMIT;
    if (!(dir = opendir(folder)))
        return errno == ENOENT ? APKG_OK : APKG_IO;
    while ((f = readdir(dir))) {
        unsigned char *raw = NULL;
        size_t n;
        if (!ends(f->d_name, ".json") || ak_path(path, folder, f->d_name) || ak_read(path, &raw, &n, AK_MAX))
            continue;
        if (d->nrecords == room) {
            ak_day_record *more = realloc(d->records, (room = room ? room * 2 : 32) * sizeof *more);
            if (!more) {
                free(raw);
                closedir(dir);
                return APKG_NOMEM;
            }
            d->records = more;
        }
        char *name = ak_copy(f->d_name, strlen(f->d_name) - 5);
        if (!name) {
            free(raw);
            closedir(dir);
            return APKG_NOMEM;
        }
        d->records[d->nrecords++] = (ak_day_record){name, (char *)raw};
    }
    closedir(dir);
    return APKG_OK;
}
/* Journals of 0.8 without its commit marker. */
static int their_pending(const char *root) {
    char folder[AK_PATH], path[AK_PATH], mark[AK_PATH];
    struct dirent *f;
    int n = 0;
    DIR *dir;
    if (ak_path(folder, root, "db/transactions") || !(dir = opendir(folder)))
        return 0;
    while ((f = readdir(dir)))
        if (f->d_name[0] != '.' && !ak_path(path, folder, f->d_name) && !ak_path(mark, path, "005-commit") &&
            ak_exists(mark) == 0)
            n++;
    closedir(dir);
    return n;
}
static void sha_text(const void *data, size_t n, char out[65]) {
    apkg_digest h;
    ak_hash(data, n, &h);
    ak_tohex(h.bytes, 32, out);
}
static void their_address(const char *root, char *out, size_t size) {
    char path[AK_PATH];
    unsigned char *raw = NULL;
    size_t n;
    pkg_news nw;
    out[0] = 0;
    if (ak_path(path, root, "db/news.json") || ak_read(path, &raw, &n, AK_MAX))
        return;
    if (!news_from_json((char *)raw, n, &nw))
        snprintf(out, size, "%s", nw.catalogue);
    pkg_news_free(&nw);
    free(raw);
}
static apkg_status their_catalogue(const char *root, ak_day *d) {
    char path[AK_PATH];
    unsigned char *raw = NULL;
    struct stat st;
    if (ak_path(path, root, "db/index.json"))
        return APKG_LIMIT;
    if (ak_read(path, &raw, &d->index_size, INDEX_MAX))
        return APKG_OK;
    d->index = (char *)raw;
    if (!pkg_fs_stat(path, &st))
        d->index_time = (long long)st.st_mtime;
    sha_text(raw, d->index_size, d->digest);
    their_address(root, d->catalogue, sizeof d->catalogue);
    return APKG_OK;
}

/* ---- */

int ak_day_legacy(const char *root) {
    char *state = NULL, mark[AK_PATH];
    int legacy = 0;
    if (!apkg_client_root_status(root, 0, &state, NULL))
        legacy = !strncmp(state, "legacy", 6);
    apkg_client_text_free(state);
    /* An import that was agreed to and cut off is not 0.8's root any more. */
    return legacy && !ak_path(mark, root, ".apkg-legacy/takeover") && ak_exists(mark) != 1;
}
apkg_status ak_day_read(const char *root, unsigned want, ak_day *d, apkg_error **e) {
    char *state = NULL, *target, unsigned_[AK_PATH];
    loose x = {0};
    memset(d, 0, sizeof *d);
    d->index_time = -1;
    if (e)
        *e = NULL;
    apkg_status code = apkg_client_root_status(root, 0, &state, e);
    if (code)
        return code;
    target = strchr(state, '\t');
    if (target++ && *target != '-')
        snprintf(d->target, sizeof d->target, "%.*s", (int)strcspn(target, "\t\n"), target);
    int ready = !strncmp(state, "ready", 5), pending = !strncmp(state, "pending", 7);
    d->absent = !strncmp(state, "absent", 6);
    apkg_client_text_free(state);
    if (!*d->target)
        ak_running_target(d->target);
    if (ak_day_legacy(root)) {
        d->legacy = 1;
        d->pending = their_pending(root);
        code = their_records(root, d);
        if (!code && (want & AK_DAY_INDEX))
            code = their_catalogue(root, d);
    } else if (ready) {
        ak_day_unsigned_path(root, 0, unsigned_, sizeof unsigned_);
        loose_read(unsigned_, &x);
        if (want & AK_DAY_INDEX)
            code = catalogue(root, d, &x, e);
        if (!code)
            code = own_records(root, want, &x, d, e);
        loose_free(&x);
    } else if (pending)
        code = ak_fail(e, APKG_RECOVERY_REQUIRED, "an operation on this drawer did not finish; recover it first", root);
    else if (!d->absent && ak_legacy_db(root) == 1)
        code = ak_fail(e, APKG_CONFLICT,
                       "arospkg 0.8 was used in this drawer again after its applications were imported, and keeps records of its own there; "
                       "with that older apkg, remove what it installed, then replace it with this one", root);
    else if (!d->absent)
        code = ak_fail(e, APKG_POLICY, "this drawer cannot be read as an apkg root", root);
    if (!code && d->nrecords > 1)
        qsort(d->records, d->nrecords, sizeof *d->records, by_name);
    if (code) {
        if (e && !*e)
            ak_fail(e, code, "the drawer's records cannot be read", root);
        ak_day_free(d);
    }
    return code;
}
void ak_day_free(ak_day *d) {
    for (size_t i = 0; i < d->nrecords; i++) {
        free(d->records[i].name);
        free(d->records[i].text);
    }
    for (size_t i = 0; i < d->noffers; i++)
        free(d->offers[i].name);
    free(d->records);
    free(d->offers);
    free(d->index);
    memset(d, 0, sizeof *d);
}

/* The newest finished operation whose new state has another entry for the
 * name than its old state had. The state lists each entry once, so its text
 * between two names is compared, not the whole. */
static char *entry_of(const char *state, const char *name) {
    ak_json j = {0};
    char *found = NULL;
    if (ak_json_parse(state, strlen(state), &j))
        return NULL;
    int a = ak_member(&j, ak_member(&j, 0, "body"), "installed");
    for (size_t i = (size_t)a + 1; a >= 0 && i < j.tokens[a].next; i = j.tokens[i].next)
        if (ak_equal(&j, ak_member(&j, ak_member(&j, ak_member(&j, (int)i, "descriptor"), "body"), "name"), name))
            found = ak_slice(&j, (int)i);
    ak_json_free(&j);
    return found;
}
void ak_day_installed_when(const char *root, const char *name, char *out, size_t size) {
    char folder[AK_PATH], op[AK_PATH], path[AK_PATH];
    struct dirent *f;
    time_t best = 0;
    DIR *dir;
    out[0] = 0;
    if (ak_root_data_path(root, "history", folder, 0) || !(dir = opendir(folder)))
        return;
    while ((f = readdir(dir))) {
        unsigned char *before = NULL, *after = NULL;
        struct stat st;
        size_t n;
        if (f->d_name[0] == '.' || ak_path(op, folder, f->d_name) || ak_path(path, op, "decision") || pkg_fs_stat(path, &st) ||
            st.st_mtime <= best || ak_path(path, op, "new-state") || ak_read(path, &after, &n, INDEX_MAX))
            continue;
        if (ak_path(path, op, "old-state") || ak_read(path, &before, &n, INDEX_MAX))
            before = NULL;
        char *is = entry_of((char *)after, name), *was = before ? entry_of((char *)before, name) : NULL;
        if (is && (!was || strcmp(is, was)))
            best = st.st_mtime;
        free(is);
        free(was);
        free(before);
        free(after);
    }
    closedir(dir);
    struct tm *g = best ? gmtime(&best) : NULL;
    if (g)
        strftime(out, size, "%Y-%m-%dT%H:%M:%SZ", g);
}

/* ---- what a refresh brought ---------------------------------------------- */

static int day_text(long long when, const char *format, char *out, size_t size) {
    time_t t = (time_t)when;
#ifdef __AROS__
    struct tm *g = gmtime(&t); /* the system's clock is local already */
#else
    struct tm *g = localtime(&t);
#endif
    out[0] = 0;
    return when > 0 && g ? strftime(out, size, format, g) > 0 : 0;
}
static int news_file(const char *root, int legacy, int create, char *out) {
    char folder[AK_PATH];
    if (legacy)
        return ak_path(out, root, "db/news.json");
    return apkg_client_root_data(root, "pkgmanager", create, folder, sizeof folder) || ak_path(out, folder, "news.json");
}
static int replace_file(const char *path, const char *data, size_t n) {
    char fresh[AK_PATH];
    if (snprintf(fresh, sizeof fresh, "%s.new", path) >= (int)sizeof fresh)
        return -1;
    unlink(fresh);
    if (ak_write(fresh, data, n, 0))
        return -1;
    if (rename(fresh, path)) {
        unlink(path); /* a DOS rename does not replace */
        if (rename(fresh, path))
            return -1;
    }
    return 0;
}
static void remember(const char *root, const ak_day *was, const ak_day *now) {
    struct pkg_target t;
    char why[160], day[11], path[AK_PATH], *js;
    pkg_news nw;
    if (!now->index || pkg_target_parse(now->target, &t, why, sizeof why))
        return;
    day_text(was->index_time, "%Y-%m-%d", day, sizeof day);
    if (news_compare(was->index, was->index_size, now->index, now->index_size, t.cpu, t.abi, day, &nw))
        return;
    snprintf(nw.catalogue_sha256, sizeof nw.catalogue_sha256, "%s", now->digest);
    snprintf(nw.catalogue, sizeof nw.catalogue, "%s", now->catalogue);
    if (!nw.first)
        day_text(was->index_time, "%Y-%m-%d %H:%M", nw.previous, sizeof nw.previous);
    day_text(now->index_time > 0 ? now->index_time : (long long)time(NULL), "%Y-%m-%d %H:%M", nw.when, sizeof nw.when);
    js = pkg_news_json(&nw, "last-update", 0);
    pkg_news_free(&nw);
    if (js && !news_file(root, now->legacy, 1, path))
        replace_file(path, js, strlen(js));
    free(js);
}
static int same_bytes(const char *a, const char *b) {
    unsigned char *x = NULL, *y = NULL;
    size_t n = 0, m = 0;
    int same = !ak_read(a, &x, &n, INDEX_MAX) && !ak_read(b, &y, &m, INDEX_MAX) && n == m && !memcmp(x, y, n);
    free(x);
    free(y);
    return same;
}
/* The server's tag of the list kept at path, in PATH.etag with the SHA-256 of
 * that list. It is sent only when the list still has this digest, so a list
 * damaged here is downloaded again. */
static int tag_digest(const char *path, char hex[65]) {
    unsigned char *raw = NULL;
    size_t n = 0;
    apkg_digest d;
    if (ak_read(path, &raw, &n, INDEX_MAX))
        return -1;
    ak_hash(raw, n, &d);
    free(raw);
    ak_tohex(d.bytes, 32, hex);
    return 0;
}
static void tag_read(const char *path, char tag[200]) {
    char file[AK_PATH + 8], hex[65];
    unsigned char *raw = NULL;
    size_t n = 0, length;
    tag[0] = 0;
    snprintf(file, sizeof file, "%s.etag", path);
    if (ak_read(file, &raw, &n, 300))
        return;
    length = n > 66 ? n - 66 : 0; /* digest, space, tag, line end */
    if (length && length < 200 && raw[64] == ' ' && raw[n - 1] == '\n' && !tag_digest(path, hex) &&
        !memcmp(raw, hex, 64)) {
        size_t i = 0;
        while (i < length && raw[65 + i] > 32 && raw[65 + i] < 127)
            i++;
        if (i == length) {
            memcpy(tag, raw + 65, length);
            tag[length] = 0;
        }
    }
    free(raw);
}
static void tag_write(const char *path, const char *tag) {
    char file[AK_PATH + 8], text[300], hex[65];
    snprintf(file, sizeof file, "%s.etag", path);
    unlink(file);
    if (!*tag || strchr(tag, ' ') || tag_digest(path, hex))
        return;
    int n = snprintf(text, sizeof text, "%s %s\n", hex, tag);
    if (n > 0 && (size_t)n < sizeof text)
        replace_file(file, text, (size_t)n);
}
/* AROS Packages has more to say than its signed channels carry. 1: the list
 * is another one now. */
static int fetch_unsigned(const char *root) {
    char *list = NULL, path[AK_PATH], fresh[AK_PATH + 8];
    const char *home = apkg_client_packages_address();
    loose x;
    int listed = !apkg_client_source_list(root, &list, NULL) && home && strstr(list, home), changed = 0;
    apkg_client_text_free(list);
    if (!listed)
        return 0;
    ak_day_unsigned_path(root, 1, path, sizeof path);
    if (!*path)
        return 0;
    snprintf(fresh, sizeof fresh, "%s.new", path);
    unlink(fresh);
    struct pkg_net_condition condition;
    tag_read(path, condition.known);
    condition.now[0] = 0;
    condition.same = 0;
    pkg_net_condition = &condition;
    apkg_status code = apkg_client_fetch(AK_DAY_UNSIGNED, fresh, NULL, INDEX_MAX, NULL, NULL, NULL);
    pkg_net_condition = NULL;
    if (code)
        return 0; /* what was fetched before still stands, or is still the newest */
    if (same_bytes(fresh, path))
        unlink(fresh);
    else if (!loose_read(fresh, &x)) {
        loose_free(&x);
        changed = 1;
        if (rename(fresh, path)) {
            unlink(path);
            if (rename(fresh, path))
                unlink(fresh);
        }
    } else {
        unlink(fresh);
        return 0;
    }
    tag_write(path, condition.now);
    return changed;
}
apkg_status ak_day_refresh(const char *root, const char *name, int json, const apkg_observer *observer, ak_day *held,
                           int *same, char **report, apkg_error **e) {
    ak_day read, now, *was = held && held->index && !held->legacy ? held : NULL;
    int changed = 1;
    *same = 0;
    /* First, so that both sides of the comparison have what it adds: a list
     * fetched in between makes every package it describes look updated. */
    int fetched = fetch_unsigned(root);
    if ((!was || fetched) && ak_day_read(root, AK_DAY_INDEX, was = &read, NULL))
        was = NULL;
    apkg_status code = ak_sources_refresh(root, name, json, observer, report, &changed, e);
    /* A source that could not be read keeps its last index: what the others
     * brought is still news. A cancelled refresh is none. */
    if (was && !changed) {
        now = *was; /* the same catalogue, read again now */
        now.index_time = (long long)time(NULL);
        remember(root, was, &now);
        if (was == held) {
            held->index_time = now.index_time;
            *same = 1;
        }
    } else if (was && code != APKG_CANCELLED && report && *report) {
        if (!ak_day_read(root, AK_DAY_INDEX, &now, NULL)) {
            remember(root, was, &now);
            ak_day_free(&now);
        }
    }
    if (was == &read)
        ak_day_free(&read);
    return code;
}
apkg_status apkg_client_refresh(const char *root, const char *name, int json, const apkg_observer *observer,
                                char **report, apkg_error **e) {
    int same;
    return ak_day_refresh(root, name, json, observer, NULL, &same, report, e);
}
apkg_status apkg_client_last_update(const char *root, char **json, apkg_error **e) {
    char path[AK_PATH];
    unsigned char *raw = NULL;
    size_t n;
    if (e)
        *e = NULL;
    if (!root || !json)
        return APKG_INVALID;
    *json = NULL;
    if (news_file(root, ak_day_legacy(root), 0, path) || ak_exists(path) != 1)
        return ak_fail(e, APKG_NOT_FOUND, "no refresh has been recorded yet", root);
    if (ak_read(path, &raw, &n, AK_MAX))
        return ak_fail(e, APKG_IO, "the record of the last refresh cannot be read", path);
    *json = (char *)raw;
    return APKG_OK;
}
apkg_status ak_day_legacy_refresh(const char *root, const char *url, apkg_error **e) {
    char path[AK_PATH], fresh[AK_PATH + 8];
    ak_day was, now;
    loose x;
    apkg_status code = ak_day_read(root, AK_DAY_INDEX, &was, e);
    if (code)
        return code;
    if (!url)
        url = AK_DAY_UNSIGNED;
    if (ak_path(path, root, "db/index.json"))
        code = APKG_LIMIT;
    if (!code) {
        snprintf(fresh, sizeof fresh, "%s.part", path);
        unlink(fresh);
        code = apkg_client_fetch(url, fresh, NULL, INDEX_MAX, NULL, NULL, e);
    }
    if (!code) {
        if (loose_read(fresh, &x)) {
            unlink(fresh);
            code = ak_fail(e, APKG_INTEGRITY, "the downloaded index is not a valid index. The one you had is untouched", url);
        } else {
            loose_free(&x);
            if (rename(fresh, path) && (unlink(path), rename(fresh, path)))
                code = ak_fail(e, APKG_IO, "cannot install the downloaded index", path);
        }
    }
    if (!code && !ak_day_read(root, AK_DAY_INDEX, &now, NULL)) {
        /* 0.8's rule: another catalogue altogether is not compared with. */
        if (*was.catalogue && strcmp(was.catalogue, url)) {
            free(was.index);
            was.index = NULL;
        }
        snprintf(now.catalogue, sizeof now.catalogue, "%s", url);
        remember(root, &was, &now);
        ak_day_free(&now);
    }
    ak_day_free(&was);
    return code;
}

#define LATER ".apkg-import-later"
int apkg_client_import_postponed(const char *root) {
    char path[AK_PATH];
    return root && !ak_path(path, root, LATER) && ak_exists(path) == 1;
}
apkg_status apkg_client_import_postpone(const char *root, int on, apkg_error **e) {
    static const char text[] = "The applications in this drawer stay with arospkg 0.8 until they are\n"
                               "imported: apkg import, or Import in PkgManager.\n";
    char path[AK_PATH];
    if (e)
        *e = NULL;
    if (!root || ak_path(path, root, LATER))
        return APKG_INVALID;
    if (!on)
        return ak_exists(path) == 1 && unlink(path) ? ak_fail(e, APKG_IO, "cannot delete the note about the import", path) : APKG_OK;
    /* Never in a drawer that is not 0.8's: there it would mean nothing. */
    if (!ak_day_legacy(root))
        return ak_fail(e, APKG_CONFLICT, "arospkg 0.8 does not manage this drawer", root);
    return ak_exists(path) == 1 || !ak_write(path, text, sizeof text - 1, 1) ? APKG_OK
                                                                          : ak_fail(e, APKG_IO, "cannot note that the import waits", path);
}
