/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * From a root of the classic client (arospkg 0.8) to one of this engine:
 * inspect it, copy it, register a copy's packages without a signature, and
 * "move", which does the whole change and can be undone. The original root
 * is only read; move renames it at the very end. */
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "apkg_client.h"
#include "pkg_fs.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#define MG_CHUNK 65536u
#define MG_PACKAGES 4096u
#define MG_RELATIONS 16u
#define MG_FORMAT "apkg-legacy-inspection-1"
#define MG_ARCHIVE ".apkg-legacy"

/* ---- JSON as the classic client writes it: whitespace, numbers, any key
 * order. The engine's own reader accepts canonical documents only. ---- */
typedef struct mj mj;
struct mj {
    char type; /* { [ " 0 t f n */
    char *key, *text;
    mj *child, *next;
};
typedef struct {
    const char *s;
    size_t n, p, nodes;
    int nomem;
} mj_reader;
static void mj_free(mj *v) {
    while (v) {
        mj *next = v->next;
        mj_free(v->child);
        free(v->key);
        free(v->text);
        free(v);
        v = next;
    }
}
static void mj_space(mj_reader *r) {
    while (r->p < r->n && (r->s[r->p] == ' ' || r->s[r->p] == '\n' ||
                           r->s[r->p] == '\r' || r->s[r->p] == '\t'))
        r->p++;
}
static int mj_hex4(mj_reader *r, unsigned *out) {
    unsigned v = 0;
    if (r->n - r->p < 4)
        return -1;
    for (int i = 0; i < 4; i++) {
        char c = r->s[r->p++];
        unsigned d = c >= '0' && c <= '9'   ? (unsigned)(c - '0')
                     : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                     : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10)
                                            : 16u;
        if (d > 15)
            return -1;
        v = v * 16 + d;
    }
    *out = v;
    return 0;
}
static char *mj_string(mj_reader *r) {
    size_t at = 0;
    char *out;
    if (r->p >= r->n || r->s[r->p] != '"')
        return NULL;
    r->p++;
    out = malloc(r->n - r->p + 1);
    if (!out) {
        r->nomem = 1;
        return NULL;
    }
    while (r->p < r->n) {
        unsigned char c = (unsigned char)r->s[r->p++];
        if (c == '"') {
            out[at] = 0;
            return out;
        }
        if (c < 32)
            break;
        if (c != '\\') {
            out[at++] = (char)c;
            continue;
        }
        if (r->p >= r->n)
            break;
        c = (unsigned char)r->s[r->p++];
        if (c == 'u') {
            unsigned u, low;
            if (mj_hex4(r, &u))
                break;
            if (u >= 0xd800 && u < 0xdc00) {
                if (r->n - r->p < 6 || r->s[r->p] != '\\' ||
                    r->s[r->p + 1] != 'u')
                    break;
                r->p += 2;
                if (mj_hex4(r, &low) || low < 0xdc00 || low > 0xdfff)
                    break;
                u = 0x10000 + ((u - 0xd800) << 10) + (low - 0xdc00);
            } else if (u >= 0xdc00 && u <= 0xdfff)
                break;
            if (!u)
                break;
            if (u < 0x80)
                out[at++] = (char)u;
            else if (u < 0x800) {
                out[at++] = (char)(0xc0 | (u >> 6));
                out[at++] = (char)(0x80 | (u & 63));
            } else if (u < 0x10000) {
                out[at++] = (char)(0xe0 | (u >> 12));
                out[at++] = (char)(0x80 | ((u >> 6) & 63));
                out[at++] = (char)(0x80 | (u & 63));
            } else {
                out[at++] = (char)(0xf0 | (u >> 18));
                out[at++] = (char)(0x80 | ((u >> 12) & 63));
                out[at++] = (char)(0x80 | ((u >> 6) & 63));
                out[at++] = (char)(0x80 | (u & 63));
            }
            continue;
        }
        const char *from = "\"\\/bfnrt", *to = "\"\\/\b\f\n\r\t";
        const char *hit = strchr(from, (int)c);
        if (!hit || !c)
            break;
        out[at++] = to[hit - from];
    }
    free(out);
    return NULL;
}
static mj *mj_value(mj_reader *r, unsigned depth) {
    mj *v;
    mj_space(r);
    if (depth > 32 || r->p >= r->n || ++r->nodes > AK_TOKENS)
        return NULL;
    v = calloc(1, sizeof *v);
    if (!v) {
        r->nomem = 1;
        return NULL;
    }
    char c = r->s[r->p];
    if (c == '"') {
        v->type = '"';
        v->text = mj_string(r);
        if (!v->text)
            goto bad;
    } else if (c == '{' || c == '[') {
        char end = c == '{' ? '}' : ']';
        mj **tail = &v->child;
        v->type = c;
        r->p++;
        mj_space(r);
        if (r->p < r->n && r->s[r->p] == end) {
            r->p++;
            return v;
        }
        for (;;) {
            char *key = NULL;
            mj *item;
            if (c == '{') {
                mj_space(r);
                key = mj_string(r);
                if (!key)
                    goto bad;
                for (mj *seen = v->child; seen; seen = seen->next)
                    if (!strcmp(seen->key, key)) { /* a duplicate key */
                        free(key);
                        goto bad;
                    }
                mj_space(r);
                if (r->p >= r->n || r->s[r->p++] != ':') {
                    free(key);
                    goto bad;
                }
            }
            item = mj_value(r, depth + 1);
            if (!item) {
                free(key);
                goto bad;
            }
            item->key = key;
            *tail = item;
            tail = &item->next;
            mj_space(r);
            if (r->p >= r->n)
                goto bad;
            if (r->s[r->p] == end) {
                r->p++;
                return v;
            }
            if (r->s[r->p++] != ',')
                goto bad;
        }
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        size_t a = r->p;
        if (c == '-')
            r->p++;
        size_t digits = r->p;
        while (r->p < r->n && r->s[r->p] >= '0' && r->s[r->p] <= '9')
            r->p++;
        if (r->p == digits || (r->s[digits] == '0' && r->p - digits > 1))
            goto bad;
        /* A fraction or an exponent is no integer; the record has none. */
        if (r->p < r->n &&
            (r->s[r->p] == '.' || r->s[r->p] == 'e' || r->s[r->p] == 'E'))
            goto bad;
        v->type = '0';
        v->text = ak_copy(r->s + a, r->p - a);
        if (!v->text) {
            r->nomem = 1;
            goto bad;
        }
    } else {
        static const char *const words[] = {"true", "false", "null"};
        int found = 0;
        for (int i = 0; i < 3 && !found; i++) {
            size_t n = strlen(words[i]);
            if (r->n - r->p >= n && !memcmp(r->s + r->p, words[i], n)) {
                v->type = words[i][0];
                r->p += n;
                found = 1;
            }
        }
        if (!found)
            goto bad;
    }
    return v;
bad:
    mj_free(v);
    return NULL;
}
/* 0, -1 unreadable, -2 out of memory. */
static int mj_parse(const void *data, size_t n, mj **out) {
    mj_reader r = {data, n, 0, 0, 0};
    *out = mj_value(&r, 1);
    if (*out) {
        mj_space(&r);
        if (r.p == n)
            return 0;
        mj_free(*out);
        *out = NULL;
    }
    return r.nomem ? -2 : -1;
}
static const mj *mj_get(const mj *object, const char *key) {
    if (!object || object->type != '{')
        return NULL;
    for (const mj *v = object->child; v; v = v->next)
        if (!strcmp(v->key, key))
            return v;
    return NULL;
}
static const char *mj_text(const mj *v) {
    return v && v->type == '"' ? v->text : NULL;
}
/* A non-negative integer; a negative one or another type fails. */
static int mj_u64(const mj *v, uint64_t *out) {
    uint64_t n = 0;
    if (!v || v->type != '0' || v->text[0] == '-')
        return -1;
    for (const char *s = v->text; *s; s++) {
        unsigned d = (unsigned)(*s - '0');
        if (n > (UINT64_MAX - d) / 10)
            return -1;
        n = n * 10 + d;
    }
    *out = n;
    return 0;
}
static size_t mj_count(const mj *list) {
    size_t n = 0;
    for (const mj *v = list ? list->child : NULL; v; v = v->next)
        n++;
    return n;
}
static int mj_only(const mj *object, const char *const *allowed, size_t n) {
    for (const mj *v = object->child; v; v = v->next) {
        size_t i = 0;
        while (i < n && strcmp(v->key, allowed[i]))
            i++;
        if (i == n)
            return 0;
    }
    return 1;
}

/* ---- What an installed record states. ---- */
typedef struct {
    char *path, sha[65];
    uint64_t size;
    int seen;
} mg_file;
typedef struct {
    char name[256], version[256], arch[64], abi[64], reason[16];
    char icon_state[16], icon_sha[65], icon_now[65], record_sha[65];
    char *registry, *archive; /* previous-version references, or NULL */
    char depends[MG_RELATIONS][64], excludes[2 * MG_RELATIONS][64];
    size_t ndepends, nexcludes, nfiles;
    int has_revision, has_abi, icon_found;
    uint64_t revision, unchanged, changed, unrecorded;
    mg_file *files;
} mg_package;
typedef struct {
    apkg_status code;
    char why[AK_PATH + 320];
    char source[AK_PATH], destination[AK_PATH], selfupdate[AK_PATH];
    const char *envarc, *env;
    int quiescent, json;
    int agreed; /* back: the listed differences are accepted */
    void (*left_out)(void *, const char *, const char *); /* see mg_walk */
    void *left_user;
    mg_package *packages;
    size_t count;
} mg;
static apkg_status refuse(mg *m, apkg_status code, const char *why,
                          const char *subject) {
    if (!m->code) {
        m->code = code;
        snprintf(m->why, sizeof m->why, "%s%s%s", why,
                 subject && *subject ? ": " : "", subject ? subject : "");
    }
    return code;
}
static int fold(int c) { return ak_fold(c); }
static int fold_compare(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = fold((unsigned char)*a), y = fold((unsigned char)*b);
        if (x != y || !x)
            return x - y;
    }
}
static int fold_prefix(const char *text, const char *prefix, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (fold((unsigned char)text[i]) != fold((unsigned char)prefix[i]))
            return 0;
    return 1;
}
static int files_order(const void *a, const void *b) {
    return fold_compare(((const mg_file *)a)->path, ((const mg_file *)b)->path);
}
static int packages_order(const void *a, const void *b) {
    return strcmp(((const mg_package *)a)->name,
                  ((const mg_package *)b)->name);
}
static int names_order(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}
static int sha_valid(const char *s) {
    if (!s || strlen(s) != 64)
        return 0;
    for (; *s; s++)
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f')))
            return 0;
    return 1;
}
/* [0-9]{1,9}(\.[0-9]{1,9}){0,7}: arospkg's dotted version. */
static int dotted(const char *s) {
    for (unsigned parts = 0;; parts++) {
        unsigned digits = 0;
        while (*s >= '0' && *s <= '9') {
            s++;
            digits++;
        }
        if (!digits || digits > 9 || parts > 7)
            return 0;
        if (!*s)
            return 1;
        if (*s++ != '.')
            return 0;
    }
}
/* arospkg's relation: an id, and with `minimum` an optional " >= version". */
static int relation(const char *s, int minimum, char id[64]) {
    size_t n = 0;
    if (!(*s >= 'a' && *s <= 'z'))
        return 0;
    while ((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') ||
           (s[n] && strchr("._-", s[n])))
        n++;
    if (n > 64 - 1)
        return 0;
    memcpy(id, s, n);
    id[n] = 0;
    if (!s[n])
        return 1;
    return minimum && !strncmp(s + n, " >= ", 4) && dotted(s + n + 4);
}
static int requirement_type(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 23)
        return 0;
    for (; *s; s++)
        if (!(*s >= 'a' && *s <= 'z'))
            return 0;
    return 1;
}
static int requirement_id(const char *s) {
    size_t n = strlen(s);
    if (!n || n > 63 || !((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
                          (*s >= '0' && *s <= '9')))
        return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
              (*s >= '0' && *s <= '9') || strchr("._+-", *s)))
            return 0;
    return 1;
}
static void package_free(mg_package *p) {
    for (size_t i = 0; i < p->nfiles; i++)
        free(p->files[i].path);
    free(p->files);
    free(p->registry);
    free(p->archive);
}
static int copy_text(char *out, size_t n, const char *text) {
    if (!text || strlen(text) >= n)
        return -1;
    strcpy(out, text);
    return 0;
}
/* NULL when the record is one this reader interprets, else what is wrong. */
static const char *record_read(const mj *r, mg_package *p, int *nomem) {
    static const char *const allowed[] = {
        "schema", "name", "version", "revision", "arch", "abi", "subdir",
        "installed", "origin", "archive_sha256", "archive_size", "reason",
        "relations_schema", "dir", "requires_system", "icon", "previous",
        "launch", "contents", "post_install_notes", "depends", "recommends",
        "conflicts", "replaces"};
    uint64_t number;
    const mj *v;
    const char *text;
    if (!r || r->type != '{')
        return "the record is not an object";
    if (!mj_only(r, allowed, sizeof allowed / sizeof *allowed))
        return "the record has fields this reader does not know";
    if (mj_u64(mj_get(r, "schema"), &number) || number != 1)
        return "unsupported record schema";
    text = mj_text(mj_get(r, "name"));
    if (!text || !ak_valid_name(text) || copy_text(p->name, sizeof p->name, text) ||
        !mj_text(mj_get(r, "dir")) || strcmp(mj_text(mj_get(r, "dir")), text))
        return "the package name and its drawer do not identify one package";
    text = mj_text(mj_get(r, "version"));
    if (!text || !*text || copy_text(p->version, sizeof p->version, text))
        return "no version recorded";
    if ((v = mj_get(r, "revision"))) {
        if (mj_u64(v, &p->revision))
            return "invalid revision";
        p->has_revision = 1;
    }
    text = (v = mj_get(r, "reason")) ? mj_text(v) : "unrecorded";
    if (!text || (strcmp(text, "explicit") && strcmp(text, "dependency") &&
                  strcmp(text, "unrecorded")))
        return "unknown installation reason";
    strcpy(p->reason, text);
    if ((v = mj_get(r, "relations_schema")) &&
        (mj_u64(v, &number) || number != 1))
        return "unsupported relation schema";
    text = mj_text(mj_get(r, "arch"));
    if (!text || !*text || copy_text(p->arch, sizeof p->arch, text))
        return "no CPU recorded";
    if ((v = mj_get(r, "abi"))) {
        if (copy_text(p->abi, sizeof p->abi, mj_text(v)))
            return "invalid ABI fact";
        p->has_abi = *p->abi != 0;
    }
    if (!sha_valid(mj_text(mj_get(r, "archive_sha256"))) ||
        mj_u64(mj_get(r, "archive_size"), &number))
        return "invalid identity of the original archive";
    if (!mj_text(mj_get(r, "origin")) || !mj_text(mj_get(r, "installed")))
        return "origin or installation time is not text";
    if ((v = mj_get(r, "subdir")) && !mj_text(v))
        return "invalid subdir";
    /* System requirements: the outcome of the installation-time probe stays
     * in the retained record. */
    if ((v = mj_get(r, "requires_system"))) {
        static const char *const fields[] = {"type", "id", "min_version",
                                             "state", "found_version",
                                             "checked"};
        if (v->type != '[' || mj_count(v) > MG_RELATIONS)
            return "invalid system requirement list";
        for (const mj *e = v->child; e; e = e->next) {
            const mj *f;
            if (e->type != '{' || !mj_only(e, fields, 6) ||
                !mj_text(mj_get(e, "type")) ||
                !requirement_type(mj_text(mj_get(e, "type"))) ||
                !mj_text(mj_get(e, "id")) ||
                !requirement_id(mj_text(mj_get(e, "id"))))
                return "unreadable system requirement";
            if ((f = mj_get(e, "min_version")) &&
                (mj_u64(f, &number) || number > 65535))
                return "unreadable system requirement";
            if ((f = mj_get(e, "state")) &&
                (!mj_text(f) || (strcmp(f->text, "satisfied") &&
                                 strcmp(f->text, "missing") &&
                                 strcmp(f->text, "undetermined"))))
                return "unreadable system requirement";
            if (((f = mj_get(e, "found_version")) && f->type != '0') ||
                ((f = mj_get(e, "checked")) && !mj_text(f)))
                return "unreadable system requirement";
            for (const mj *o = v->child; o != e; o = o->next)
                if (!strcmp(mj_text(mj_get(o, "type")),
                            mj_text(mj_get(e, "type"))) &&
                    !strcmp(mj_text(mj_get(o, "id")), mj_text(mj_get(e, "id"))))
                    return "duplicate system requirement";
        }
    }
    static const char *const families[] = {"depends", "conflicts", "replaces"};
    for (int k = 0; k < 3; k++) {
        if (!(v = mj_get(r, families[k])))
            continue;
        if (v->type != '[' || mj_count(v) > MG_RELATIONS)
            return "invalid relation list";
        for (const mj *e = v->child; e; e = e->next) {
            char id[64];
            if (!mj_text(e) || !relation(e->text, k == 0, id))
                return "unreadable relation";
            if (!strcmp(id, p->name))
                return "a relation names its own package";
            for (const mj *o = v->child; o != e; o = o->next)
                if (!strcmp(o->text, e->text))
                    return "duplicate relation";
            strcpy(k ? p->excludes[p->nexcludes++] : p->depends[p->ndepends++],
                   id);
        }
    }
    if ((v = mj_get(r, "recommends"))) {
        static const char *const fields[] = {"id", "min_version", "reason"};
        if (v->type != '[' || mj_count(v) > MG_RELATIONS)
            return "invalid relation list";
        for (const mj *e = v->child; e; e = e->next) {
            char id[64];
            const mj *f;
            if (e->type != '{' || !mj_only(e, fields, 3) ||
                !mj_text(mj_get(e, "id")) ||
                !relation(mj_text(mj_get(e, "id")), 0, id) ||
                ((f = mj_get(e, "reason")) && !mj_text(f)) ||
                ((f = mj_get(e, "min_version")) &&
                 (!mj_text(f) || !dotted(f->text))))
                return "unreadable recommendation";
            for (const mj *o = v->child; o != e; o = o->next)
                if (!strcmp(mj_text(mj_get(o, "id")), mj_text(mj_get(e, "id"))))
                    return "duplicate recommendation";
        }
    }
    strcpy(p->icon_state, "none");
    if ((v = mj_get(r, "icon"))) {
        const mj *f;
        if (v->type != '{')
            return "unknown drawer icon state";
        if ((f = mj_get(v, "state"))) {
            if (!mj_text(f) || (strcmp(f->text, "none") &&
                                strcmp(f->text, "kept-existing") &&
                                strcmp(f->text, "installed")))
                return "unknown drawer icon state";
            strcpy(p->icon_state, f->text);
        }
        if (sha_valid(mj_text(mj_get(v, "sha256"))))
            strcpy(p->icon_sha, mj_text(mj_get(v, "sha256")));
    }
    if ((v = mj_get(r, "previous"))) {
        const mj *f;
        if (v->type != '{')
            return "invalid references to the previous version";
        if ((f = mj_get(v, "registry")) &&
            (!mj_text(f) || !(p->registry = ak_copy(f->text, strlen(f->text)))))
            return mj_text(f) ? (*nomem = 1, "out of memory")
                              : "invalid references to the previous version";
        if ((f = mj_get(v, "archive")) &&
            (!mj_text(f) || !(p->archive = ak_copy(f->text, strlen(f->text)))))
            return mj_text(f) ? (*nomem = 1, "out of memory")
                              : "invalid references to the previous version";
    }
    v = mj_get(r, "contents");
    if (!v || v->type != '[')
        return "the record has no file baseline";
    size_t n = mj_count(v);
    p->files = calloc(n ? n : 1, sizeof *p->files);
    if (!p->files) {
        *nomem = 1;
        return "out of memory";
    }
    for (const mj *e = v->child; e; e = e->next) {
        static const char *const fields[] = {"path", "sha256", "size"};
        mg_file *f = &p->files[p->nfiles];
        text = e->type == '{' ? mj_text(mj_get(e, "path")) : NULL;
        if (!text || mj_count(e) != 3 || !mj_only(e, fields, 3) ||
            !ak_valid_path(text) || !sha_valid(mj_text(mj_get(e, "sha256"))) ||
            mj_u64(mj_get(e, "size"), &f->size))
            return "invalid file baseline";
        f->path = ak_copy(text, strlen(text));
        if (!f->path) {
            *nomem = 1;
            return "out of memory";
        }
        strcpy(f->sha, mj_text(mj_get(e, "sha256")));
        p->nfiles++;
    }
    if (p->nfiles > 1)
        qsort(p->files, p->nfiles, sizeof *p->files, files_order);
    for (size_t i = 1; i < p->nfiles; i++)
        if (!fold_compare(p->files[i - 1].path, p->files[i].path))
            return "the file baseline names one file twice";
    return NULL;
}

/* ---- Directories. ---- */
static void names_free(char **names, size_t n) {
    for (size_t i = 0; i < n; i++)
        free(names[i]);
    free(names);
}
/* Sorted entry names; APKG_NOT_FOUND when there is no such directory. */
static apkg_status names_read(const char *path, char ***out, size_t *count) {
    char **list = NULL;
    size_t n = 0, capacity = 0;
    apkg_status code = APKG_OK;
    struct dirent *e;
    DIR *d = opendir(path);
    *out = NULL;
    *count = 0;
    if (!d)
        return errno == ENOENT ? APKG_NOT_FOUND : APKG_IO;
    errno = 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (n == capacity) {
            size_t wider = capacity ? capacity * 2 : 32;
            char **next = wider > AK_TOKENS ? NULL : malloc(wider * sizeof *next);
            if (!next) {
                code = wider > AK_TOKENS ? APKG_LIMIT : APKG_NOMEM;
                break;
            }
            if (n)
                memcpy(next, list, n * sizeof *next);
            free(list);
            list = next;
            capacity = wider;
        }
        if (!(list[n] = ak_copy(e->d_name, strlen(e->d_name)))) {
            code = APKG_NOMEM;
            break;
        }
        n++;
        errno = 0;
    }
    if (!code && errno)
        code = APKG_IO;
    closedir(d);
    if (code) {
        names_free(list, n);
        return code;
    }
    if (n > 1)
        qsort(list, n, sizeof *list, names_order);
    *out = list;
    *count = n;
    return APKG_OK;
}
static int is_directory(const char *path) {
    struct stat st;
    return pkg_fs_lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---- One walk serves inspection, copying and the check of the copy. The
 * inventory digest covers every node's type, mode, size, content hash,
 * Amiga attributes and path, in sorted order. ---- */
typedef struct {
    mg *m;
    const char *from, *to; /* to == NULL reads only */
    int classify;
    void (*left_out)(void *, const char *, const char *); /* NULL: refuse */
    void *left_user;
    struct pkg_sha256 inventory;
    uint64_t files, directories, bytes;
    unsigned dates_lost;
    unsigned char *buffer;
} mg_walk;
static void line(mg_walk *w, char type, unsigned mode, uint64_t size,
                 const char *sha, const char *attributes, const char *rel) {
    char head[128];
    int n = snprintf(head, sizeof head, "%c %o %" PRIu64 " %s ", type, mode,
                     size, sha);
    pkg_sha256_update(&w->inventory, head, (size_t)n);
    if (attributes)
        pkg_sha256_update(&w->inventory, attributes, strlen(attributes));
    pkg_sha256_update(&w->inventory, " ", 1);
    pkg_sha256_update(&w->inventory, rel, strlen(rel) + 1);
}
static void classify(mg *m, const char *rel, const char *sha, uint64_t size) {
    const char *slash = strchr(rel, '/'), *base = strrchr(rel, '/');
    size_t n = slash ? (size_t)(slash - rel) : strlen(rel);
    base = base ? base + 1 : rel;
    if (!strcmp(base, "self-update.json") && !*m->selfupdate)
        strcpy(m->selfupdate, rel);
    if (!slash) { /* <root>/<id>.info is the drawer icon of package <id> */
        if (n <= 5 || fold_compare(rel + n - 5, ".info"))
            return;
        n -= 5;
    }
    for (size_t i = 0; i < m->count; i++) {
        mg_package *p = &m->packages[i];
        if (strlen(p->name) != n || !fold_prefix(rel, p->name, n))
            continue;
        if (!slash) {
            p->icon_found = 1;
            strcpy(p->icon_now, sha);
            return;
        }
        mg_file key, *hit;
        key.path = (char *)(slash + 1);
        hit = p->nfiles ? bsearch(&key, p->files, p->nfiles, sizeof key,
                                  files_order)
                        : NULL;
        if (!hit || hit->seen)
            p->unrecorded++;
        else {
            hit->seen = 1;
            if (hit->size == size && !strcmp(hit->sha, sha))
                p->unchanged++;
            else
                p->changed++;
        }
        return;
    }
}
static apkg_status file_node(mg_walk *w, const char *rel, const char *from,
                             const char *to, char sha[65], uint64_t *size) {
    struct stat before, after;
    struct pkg_sha256 hash;
    unsigned char digest[32];
    uint64_t total = 0;
    apkg_status code = APKG_OK;
    int flags = O_RDONLY, in, out = -1;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    in = open(from, flags);
    if (in < 0)
        return refuse(w->m, APKG_IO, "cannot read", rel);
    if (fstat(in, &before) || !S_ISREG(before.st_mode)) {
        close(in);
        return refuse(w->m, APKG_IO, "cannot read", rel);
    }
    if (to && (out = open(to, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0) {
        close(in);
        return refuse(w->m, APKG_IO, "cannot create the copy of", rel);
    }
    pkg_sha256_init(&hash);
    while (!code) {
        ssize_t n = read(in, w->buffer, MG_CHUNK);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            code = refuse(w->m, APKG_IO, "cannot read", rel);
        if (n <= 0)
            break;
        pkg_sha256_update(&hash, w->buffer, (size_t)n);
        total += (uint64_t)n;
        for (size_t done = 0; out >= 0 && !code && done < (size_t)n;) {
            ssize_t k = write(out, w->buffer + done, (size_t)n - done);
            if (k < 0 && errno == EINTR)
                continue;
            if (k <= 0)
                code = refuse(w->m, APKG_IO,
                              "cannot write the copy (is the volume full?) of",
                              rel);
            else
                done += (size_t)k;
        }
    }
    if (!code && (fstat(in, &after) || after.st_size != before.st_size ||
                  after.st_mtime != before.st_mtime ||
                  (uint64_t)after.st_size != total))
        code = refuse(w->m, APKG_STALE, "a file changed while it was read", rel);
    close(in);
    if (out >= 0) {
#ifndef __AROS__ /* there the whole volume is flushed once, at the end */
        if (!code && fsync(out))
            code = refuse(w->m, APKG_IO, "cannot write the copy of", rel);
#endif
        if (close(out) && !code)
            code = refuse(w->m, APKG_IO, "cannot write the copy of", rel);
    }
    pkg_sha256_final(&hash, digest);
    ak_tohex(digest, 32, sha);
    *size = total;
    return code;
}
/* Dates first: a protection that forbids writing would refuse them. */
static apkg_status finish_node(mg_walk *w, const char *rel, const char *to,
                               const struct stat *st, const char *attributes) {
    struct utimbuf times;
    unsigned mode = (unsigned)(st->st_mode & 0777);
    times.actime = st->st_atime;
    times.modtime = st->st_mtime;
    if (utime(to, &times))
        w->dates_lost++;
    if (chmod(to, (mode_t)mode))
        return refuse(w->m, APKG_IO, "cannot set the protection of the copy of",
                      rel);
    apkg_status code = ak_attributes_write(to, attributes, mode);
    return code ? refuse(w->m, code,
                         "cannot set the Amiga attributes of the copy of", rel)
                : APKG_OK;
}
static apkg_status walk_in(mg_walk *w, const char *rel, unsigned depth,
                           char *from, char *sub, char *to) {
    char **names = NULL, *directory = from + AK_PATH;
    size_t n = 0;
    apkg_status code;
    if (depth > 32)
        return refuse(w->m, APKG_LIMIT, "drawers nested deeper than 32 levels",
                      rel);
    if (*rel ? ak_path(directory, w->from, rel)
             : (strcpy(directory, w->from), 0))
        return refuse(w->m, APKG_LIMIT, "path too long", rel);
    code = names_read(directory, &names, &n);
    if (code)
        return refuse(w->m, code == APKG_NOT_FOUND ? APKG_STALE : code,
                      "cannot list the drawer", *rel ? rel : w->from);
    for (size_t i = 0; i < n && !code; i++) {
        struct stat st;
        char *attributes = NULL, sha[65] = "-";
        uint64_t size = 0;
        unsigned mode;
        int joined = *rel ? snprintf(sub, AK_PATH, "%s/%s", rel, names[i])
                          : snprintf(sub, AK_PATH, "%s", names[i]);
        if (joined < 0 || joined >= AK_PATH || ak_path(from, w->from, sub) ||
            (w->to && ak_path(to, w->to, sub))) {
            code = refuse(w->m, APKG_LIMIT, "path too long", names[i]);
            break;
        }
        if (w->left_out && !ak_valid_path(sub)) {
            line(w, 'X', 0, 0, "-", NULL, sub);
            w->left_out(w->left_user, sub, ak_path_problem(sub));
            continue;
        }
        if (!ak_valid_path(sub)) {
            code = refuse(w->m, APKG_UNSUPPORTED,
                          "a name the common engine cannot represent (it "
                          "holds \\ : \" or a control character)",
                          sub);
            break;
        }
        if (pkg_fs_lstat(from, &st)) {
            code = refuse(w->m, APKG_STALE, "an entry vanished while it was read",
                          sub);
            break;
        }
        if (w->left_out && !S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) {
            line(w, 'X', 0, 0, "-", NULL, sub);
            w->left_out(w->left_user, sub, "it is a link or special file");
            continue;
        }
        if (!S_ISDIR(st.st_mode) && !(S_ISREG(st.st_mode) && st.st_nlink == 1)) {
            code = refuse(w->m, APKG_UNSUPPORTED,
                          "a link or special file cannot be migrated", sub);
            break;
        }
        if (!ak_metadata_supported(from, &st)) {
            code = refuse(w->m, APKG_UNSUPPORTED,
                          "ownership or attributes that cannot be preserved",
                          sub);
            break;
        }
        mode = (unsigned)(st.st_mode & 0777);
        code = ak_attributes_read(from, mode, &attributes);
        if (code) {
            refuse(w->m, code, "cannot read the Amiga attributes of", sub);
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            /* The buffers are reused below this level; keep the name. */
            char *kept = ak_copy(sub, strlen(sub));
            if (!kept)
                code = refuse(w->m, APKG_NOMEM, "out of memory", "");
            else if (w->to && mkdir(to, 0700))
                code = refuse(w->m, APKG_IO, "cannot create the copy of", sub);
            if (!code) {
                char *deeper = malloc(3 * (size_t)AK_PATH + AK_PATH);
                w->directories++;
                line(w, 'D', mode, 0, "-", attributes, kept);
                if (!deeper)
                    code = refuse(w->m, APKG_NOMEM, "out of memory", "");
                else
                    code = walk_in(w, kept, depth + 1, deeper,
                                   deeper + 2 * AK_PATH, deeper + 3 * AK_PATH);
                free(deeper);
            }
            if (!code && w->to) {
                if (ak_path(to, w->to, kept))
                    code = refuse(w->m, APKG_LIMIT, "path too long", kept);
                else
                    code = finish_node(w, kept, to, &st, attributes);
            }
            free(kept);
        } else {
            code = file_node(w, sub, from, w->to ? to : NULL, sha, &size);
            if (!code) {
                w->files++;
                w->bytes += size;
                line(w, 'F', mode, size, sha, attributes, sub);
                if (w->classify)
                    classify(w->m, sub, sha, size);
                if (w->to)
                    code = finish_node(w, sub, to, &st, attributes);
            }
        }
        free(attributes);
    }
    names_free(names, n);
    return code;
}
/* The digest of `from`; with `to`, a copy made on the way. */
static apkg_status walk(mg *m, const char *from, const char *to, int classify_,
                        mg_walk *w, char digest[65]) {
    struct stat st;
    unsigned char raw[32];
    char *attributes = NULL, *paths;
    apkg_status code;
    memset(w, 0, sizeof *w);
    w->left_out = m->left_out;
    w->left_user = m->left_user;
    w->m = m;
    w->from = from;
    w->to = to;
    w->classify = classify_;
    pkg_sha256_init(&w->inventory);
    if (pkg_fs_lstat(from, &st) || !S_ISDIR(st.st_mode))
        return refuse(m, APKG_UNSUPPORTED, "not a physical directory", from);
    if (!ak_metadata_supported(from, &st))
        return refuse(m, APKG_UNSUPPORTED,
                      "ownership or attributes that cannot be preserved", from);
    code = ak_attributes_read(from, (uint64_t)(st.st_mode & 0777), &attributes);
    if (code)
        return refuse(m, code, "cannot read the Amiga attributes of", from);
    /* An exclusive claim: a destination that exists is never written into. */
    if (to && mkdir(to, 0700)) {
        free(attributes);
        return refuse(m, errno == EEXIST ? APKG_CONFLICT : APKG_IO,
                      "cannot create the destination", to);
    }
    w->buffer = malloc(MG_CHUNK);
    paths = malloc(3 * (size_t)AK_PATH + AK_PATH);
    if (!w->buffer || !paths)
        code = refuse(m, APKG_NOMEM, "out of memory", "");
    w->directories = 1;
    line(w, 'D', (unsigned)(st.st_mode & 0777), 0, "-", attributes, ".");
    if (!code)
        code = walk_in(w, "", 0, paths, paths + 2 * AK_PATH, paths + 3 * AK_PATH);
    if (!code && to)
        code = finish_node(w, ".", to, &st, attributes);
    free(paths);
    free(w->buffer);
    w->buffer = NULL;
    free(attributes);
    pkg_sha256_final(&w->inventory, raw);
    ak_tohex(raw, 32, digest);
    return code;
}

/* ---- The classic registry. ---- */
/* Whether it is a classic root nobody is working on. */
static apkg_status registry_quiet(mg *m, int was_taken) {
    static const char *const converted[] = {".pkg", ".apkg", MG_ARCHIVE};
    char path[AK_PATH], **names = NULL;
    size_t n = 0;
    apkg_status code;
    for (int i = 0; i < 3 - was_taken; i++)
        if (ak_path(path, m->source, converted[i]) || ak_exists(path))
            return refuse(m, APKG_POLICY,
                          "the root is mixed or already converted; it has",
                          converted[i]);
    if (ak_path(path, m->source, "db/lock.owner") || ak_exists(path))
        return refuse(m, APKG_BUSY,
                      "the classic client holds, or left, its lock "
                      "(db/lock.owner). Let it finish. If none runs, its "
                      "last run was cut off: type apkg unlock with that "
                      "client, then try again",
                      path);
    if (ak_path(path, m->source, "db/transactions"))
        return refuse(m, APKG_LIMIT, "path too long", m->source);
    code = names_read(path, &names, &n);
    names_free(names, n);
    if (code && code != APKG_NOT_FOUND)
        return refuse(m, code, "cannot list the drawer", "db/transactions");
    if (!code && n)
        return refuse(m, APKG_RECOVERY_REQUIRED,
                      "an operation of the classic client is unfinished "
                      "(db/transactions); run its doctor command first",
                      "");
    if (ak_path(path, m->source, "db/replace.json") || ak_exists(path))
        return refuse(m, APKG_RECOVERY_REQUIRED,
                      "a replacement by the classic client is unfinished "
                      "(db/replace.json); any writing command of that client "
                      "finishes or reports it",
                      "");
    return APKG_OK;
}
static apkg_status registry_read(mg *m) {
    char path[AK_PATH], **names = NULL;
    size_t n = 0;
    apkg_status code = registry_quiet(m, 0);
    if (code)
        return code;
    if (ak_path(path, m->source, "db/installed"))
        return refuse(m, APKG_LIMIT, "path too long", m->source);
    code = names_read(path, &names, &n);
    if (code)
        return refuse(m, code,
                      "this is not a root of the classic client: no registry "
                      "of installed packages (db/installed)",
                      m->source);
    if (!n || n > MG_PACKAGES) {
        names_free(names, n);
        return n ? refuse(m, APKG_LIMIT, "more installed packages than supported",
                          "")
                 : refuse(m, APKG_NOT_FOUND,
                          "no package is installed; there is nothing to migrate",
                          "");
    }
    m->packages = calloc(n, sizeof *m->packages);
    if (!m->packages)
        code = refuse(m, APKG_NOMEM, "out of memory", "");
    for (size_t i = 0; i < n && !code; i++) {
        mg_package *p = &m->packages[m->count];
        unsigned char *raw = NULL;
        size_t size = 0, length = strlen(names[i]);
        mj *record = NULL;
        int nomem = 0, parsed;
        const char *wrong;
        char file[AK_PATH];
        if (snprintf(file, sizeof file, "db/installed/%s", names[i]) >=
                (int)sizeof file ||
            ak_path(path, m->source, file)) {
            code = refuse(m, APKG_LIMIT, "path too long", names[i]);
            break;
        }
        if (ak_read(path, &raw, &size, AK_MAX)) {
            code = refuse(m, APKG_IO, "cannot read the installed record", file);
            break;
        }
        m->count++; /* owned from here, so cleanup frees what it holds */
        pkg_sha256_hex(raw, size, p->record_sha);
        parsed = mj_parse(raw, size, &record);
        free(raw);
        if (parsed) {
            code = refuse(m, parsed == -2 ? APKG_NOMEM : APKG_INVALID,
                          "the installed record is not readable JSON", file);
            break;
        }
        wrong = record_read(record, p, &nomem);
        mj_free(record);
        if (wrong) {
            code = refuse(m, nomem ? APKG_NOMEM : APKG_UNSUPPORTED, wrong, file);
            break;
        }
        if (length != strlen(p->name) + 5 ||
            strncmp(names[i], p->name, length - 5) ||
            strcmp(names[i] + length - 5, ".json")) {
            code = refuse(m, APKG_INVALID,
                          "the record's file name is not its package name", file);
            break;
        }
        if (ak_path(path, m->source, p->name) || !is_directory(path))
            code = refuse(m, APKG_INTEGRITY,
                          "the drawer of an installed package is missing",
                          p->name);
    }
    names_free(names, n);
    if (code)
        return code;
    qsort(m->packages, m->count, sizeof *m->packages, packages_order);
    /* The recorded set must be consistent on its own. */
    for (size_t i = 0; i < m->count; i++) {
        const mg_package *p = &m->packages[i];
        for (size_t k = 0; k < p->ndepends + p->nexcludes; k++) {
            const char *other = k < p->ndepends
                                    ? p->depends[k]
                                    : p->excludes[k - p->ndepends];
            int installed = 0;
            char pair[600];
            for (size_t x = 0; x < m->count; x++)
                if (!strcmp(m->packages[x].name, other))
                    installed = 1;
            snprintf(pair, sizeof pair, "%s, %s", p->name, other);
            if (k < p->ndepends && !installed)
                return refuse(m, APKG_DEPENDENCY,
                              "a recorded dependency is not installed", pair);
            if (k >= p->ndepends && installed)
                return refuse(m, APKG_CONFLICT,
                              "a recorded conflict or replacement names an "
                              "installed package",
                              pair);
        }
    }
    return APKG_OK;
}

/* ---- Output. ---- */
static void text(ak_buf *b, const char *s) {
    ak_buf_add(b, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            ak_buf_add(b, "\\%c", c);
        else if (c < 32)
            ak_buf_add(b, "\\u%04x", c);
#ifdef __AROS__ /* names there are ISO 8859-1 */
        else if (c >= 128)
            ak_buf_add(b, "%c%c", 0xc0 | (c >> 6), 0x80 | (c & 63));
#endif
        else
            ak_buf_add(b, "%c", c);
    }
    ak_buf_add(b, "\"");
}
static const char *icon_fact(const mg_package *p) {
    if (strcmp(p->icon_state, "installed"))
        return p->icon_state;
    if (!p->icon_found)
        return "installed-missing";
    if (!*p->icon_sha)
        return "installed-hash-unrecorded";
    return strcmp(p->icon_sha, p->icon_now) ? "installed-changed"
                                            : "installed-delivered";
}
static uint64_t missing(const mg_package *p) {
    uint64_t n = 0;
    for (size_t i = 0; i < p->nfiles; i++)
        n += !p->files[i].seen;
    return n;
}
static void stamp(char out[32]) {
    time_t now = time(NULL);
    struct tm *utc = gmtime(&now);
    if (!utc || !strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", utc))
        strcpy(out, "unknown");
}
/* One drawer of the classic client's environment (arospkg selfup.h): the
 * self-update journal and the copies record in ENVARC:arospkg, the lock in
 * ENV:arospkg. `given` is a copy the operator handed over. */
static apkg_status environment_drawer(mg *m, const char *path, int envarc,
                                      int given, ak_buf *b, int *inspected) {
    const char *label = envarc ? "ENVARC:arospkg" : "ENV:arospkg";
    char **names = NULL, when[32], held[AK_PATH] = "";
    size_t n = 0;
    int copies = 0, result = 0;
    apkg_status code;
    *inspected = 0;
    if (!path) {
        ak_buf_add(b, "{\"state\":\"not-inspected\"}");
        return APKG_OK;
    }
    code = names_read(path, &names, &n);
    if (code == APKG_NOT_FOUND && !given)
        code = APKG_OK; /* the client never wrote there */
    else if (code || !is_directory(path)) {
        names_free(names, n);
        return refuse(m, code ? code : APKG_UNSUPPORTED,
                      "the copy of the classic client's drawer is not a "
                      "physical directory",
                      path);
    }
    for (size_t i = 0; i < n && !code; i++) {
        size_t length = strlen(names[i]);
        if (length > 4 && !strcmp(names[i] + length - 4, ".new"))
            code = refuse(m, APKG_RECOVERY_REQUIRED,
                          "a partial write of the classic client needs its "
                          "recovery first",
                          names[i]);
        else if (envarc && !strcmp(names[i], "self-update.json"))
            code = refuse(m, APKG_RECOVERY_REQUIRED,
                          "a self-update of the classic client is unfinished "
                          "(ENVARC:arospkg/self-update.json); start that "
                          "client once to finish or undo it",
                          "");
        else if (envarc && !strcmp(names[i], "copies.json"))
            copies = 1;
        else if (!envarc && !strcmp(names[i], "self-update-result.json"))
            result = 1;
        else if (!envarc && !strncmp(names[i], "self-update.", 12) && !*held)
            snprintf(held, sizeof held, "%s", names[i]);
    }
    names_free(names, n);
    if (!code && *held)
        code = refuse(m, APKG_BUSY,
                      "a self-update of the classic client holds its lock in "
                      "ENV:arospkg; let it finish or restart, then try again",
                      held);
    if (code)
        return code;
    stamp(when);
    ak_buf_add(b, "{\"checked\":[%s]",
               envarc ? "\"self-update.json\",\"*.new\",\"copies.json\""
                      : "\"self-update.lock\",\"self-update.<nonce>\","
                        "\"*.new\",\"self-update-result.json\"");
    if (envarc && copies) {
        /* Where apkg copies such as C:apkg are: kept, not converted. */
        char file[AK_PATH];
        unsigned char *raw = NULL;
        size_t size = 0;
        mj *parsed = NULL;
        if (ak_path(file, path, "copies.json") ||
            ak_read(file, &raw, &size, 65536) || mj_parse(raw, size, &parsed)) {
            free(raw);
            return refuse(m, APKG_INVALID,
                          "the record of apkg copies is not readable",
                          "ENVARC:arospkg/copies.json");
        }
        mj_free(parsed);
        ak_buf_add(b, ",\"copies\":\"retained-not-converted\",\"copies_record\":\"");
        for (size_t i = 0; i < size; i++)
            ak_buf_add(b, "%02x", raw[i]);
        ak_buf_add(b, "\"");
        free(raw);
    } else if (envarc)
        ak_buf_add(b, ",\"copies\":\"none\"");
    ak_buf_add(b, ",\"drawer\":\"%s\",\"inspected_at\":\"%s\",\"source\":\"%s\","
                  "\"state\":\"inspected\"",
               label, when, given ? "copy" : "this-system");
    if (!envarc)
        ak_buf_add(b, ",\"unread_result\":%s", result ? "true" : "false");
    ak_buf_add(b, "}");
    *inspected = 1;
    return APKG_OK;
}
static apkg_status environment(mg *m, ak_buf *b, const char **state) {
    const char *envarc = m->envarc, *env = m->env;
    int given_envarc = envarc != NULL, given_env = env != NULL, a = 0, c = 0;
    apkg_status code;
#ifdef __AROS__ /* on the system itself the drawers are read where they are */
    if (!envarc)
        envarc = "ENVARC:arospkg";
    if (!env)
        env = "ENV:arospkg";
#endif
    ak_buf_add(b, "{\"env\":");
    code = environment_drawer(m, env, 0, given_env, b, &c);
    if (code)
        return code;
    ak_buf_add(b, ",\"envarc\":");
    code = environment_drawer(m, envarc, 1, given_envarc, b, &a);
    if (code)
        return code;
    *state = a && c ? "inspected" : a || c ? "partial" : "not-inspected";
    ak_buf_add(b,
               ",\"meaning\":\"what the drawers held when they were read; it "
               "does not show that no self-update runs now\",\"state\":\"%s\"}",
               *state);
    return APKG_OK;
}
static void document(const mg *m, const mg_walk *w, const char *digest,
                     const char *environment_json, ak_buf *b) {
    ak_buf_add(b, "{\"body\":{\"destination\":");
    if (*m->destination)
        text(b, m->destination);
    else
        ak_buf_add(b, "null");
    ak_buf_add(b,
               ",\"environment\":%s,\"inventory\":{\"bytes\":\"%" PRIu64
               "\",\"directories\":\"%" PRIu64 "\",\"files\":\"%" PRIu64
               "\",\"sha256\":\"%s\"},\"packages\":[",
               environment_json, w->bytes, w->directories, w->files, digest);
    for (size_t i = 0; i < m->count; i++) {
        const mg_package *p = &m->packages[i];
        ak_buf_add(b, "%s{\"abi\":", i ? "," : "");
        if (p->has_abi)
            text(b, p->abi);
        else
            ak_buf_add(b, "null");
        ak_buf_add(b, ",\"arch\":");
        text(b, p->arch);
        ak_buf_add(b,
                   ",\"authentication\":\"none-recorded\",\"files\":{\"changed\":"
                   "\"%" PRIu64 "\",\"missing\":\"%" PRIu64
                   "\",\"recorded\":\"%" PRIu64 "\",\"unchanged\":\"%" PRIu64
                   "\",\"unrecorded\":\"%" PRIu64
                   "\"},\"icon\":\"%s\",\"name\":\"%s\",\"previous\":{\"archive\":",
                   p->changed, missing(p), (uint64_t)p->nfiles, p->unchanged,
                   p->unrecorded, icon_fact(p), p->name);
        if (p->archive && *p->archive)
            text(b, p->archive);
        else
            ak_buf_add(b, "null");
        ak_buf_add(b, ",\"registry\":");
        if (p->registry && *p->registry)
            text(b, p->registry);
        else
            ak_buf_add(b, "null");
        ak_buf_add(b, "},\"reason\":\"%s\",\"record_sha256\":\"%s\",\"revision\":",
                   p->reason, p->record_sha);
        if (p->has_revision)
            ak_buf_add(b, "\"%" PRIu64 "\"", p->revision);
        else
            ak_buf_add(b, "null");
        ak_buf_add(b, ",\"version\":");
        text(b, p->version);
        ak_buf_add(b, "}");
    }
    ak_buf_add(b, "],\"quiescent_operator_assertion\":%s,\"source\":",
               m->quiescent ? "true" : "false");
    text(b, m->source);
    ak_buf_add(b, "},\"format\":\"" MG_FORMAT "\"}");
}
static void summary(const mg *m, const mg_walk *w, const char *digest,
                    const char *environment_state) {
    printf("Classic root: %s\n", m->source);
    for (size_t i = 0; i < m->count; i++) {
        const mg_package *p = &m->packages[i];
        const char *icon = icon_fact(p);
        printf("  %s %s", p->name, p->version);
        if (p->has_revision)
            printf(" revision %" PRIu64, p->revision);
        printf(" (%s%s%s, %s): files recorded %" PRIu64 ": %" PRIu64
               " unchanged, %" PRIu64 " changed, %" PRIu64
               " missing; other files in the drawer: %" PRIu64,
               p->arch, p->has_abi ? " " : "", p->abi,
               !strcmp(p->reason, "explicit")     ? "installed on request"
               : !strcmp(p->reason, "dependency") ? "installed as a dependency"
                                                  : "reason not recorded",
               (uint64_t)p->nfiles, p->unchanged, p->changed, missing(p),
               p->unrecorded);
        if (strcmp(icon, "none"))
            printf("; drawer icon: %s",
                   !strcmp(icon, "installed-delivered") ? "as delivered"
                   : !strcmp(icon, "installed-changed") ? "changed since installation"
                   : !strcmp(icon, "installed-missing") ? "missing"
                   : !strcmp(icon, "kept-existing")
                       ? "the user's own, kept at installation"
                       : "installed, delivered bytes not recorded");
        putchar('\n');
    }
    printf("Classic client's own state (ENVARC:arospkg, ENV:arospkg): %s\n",
           environment_state);
    printf("Inventory: %" PRIu64 " files in %" PRIu64 " drawers, %" PRIu64
           " bytes, SHA-256 %s\n",
           w->files, w->directories, w->bytes, digest);
}

/* ---- Paths. ---- */
static int same_path(const char *a, const char *b) {
#ifdef __AROS__
    return !fold_compare(a, b);
#else
    return !strcmp(a, b);
#endif
}
static int inside(const char *path, const char *directory) {
    size_t n = strlen(directory);
    if (strlen(path) <= n)
        return 0;
#ifdef __AROS__
    if (!fold_prefix(path, directory, n))
        return 0;
#else
    if (strncmp(path, directory, n))
        return 0;
#endif
    return path[n] == '/' || (n && (directory[n - 1] == '/' ||
                                    directory[n - 1] == ':'));
}
/* The destination must not exist; its parent must. */
static apkg_status destination_path(mg *m, const char *typed) {
    char parent[AK_PATH], canonical[AK_PATH], trimmed[AK_PATH];
    const char *leaf;
    size_t n = strlen(typed);
    if (!n || n >= AK_PATH)
        return refuse(m, APKG_INVALID, "invalid destination", typed);
    strcpy(trimmed, typed);
    while (n > 1 && trimmed[n - 1] == '/')
        trimmed[--n] = 0;
    leaf = strrchr(trimmed, '/');
    if (!leaf)
        leaf = strrchr(trimmed, ':');
    if (leaf) {
        size_t head = (size_t)(leaf - trimmed) + (*leaf == ':' || leaf == trimmed);
        memcpy(parent, trimmed, head);
        parent[head] = 0;
        leaf++;
    } else {
        strcpy(parent, ".");
        leaf = trimmed;
    }
    if (!*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") || !ak_valid_path(leaf))
        return refuse(m, APKG_INVALID, "invalid destination name", typed);
    if (pkg_fs_canonical_dir(parent, canonical, sizeof canonical))
        return refuse(m, APKG_NOT_FOUND,
                      "the drawer that is to hold the copy does not exist",
                      parent);
    if (ak_path(m->destination, canonical, leaf))
        return refuse(m, APKG_LIMIT, "path too long", typed);
    if (ak_exists(m->destination))
        return refuse(m, APKG_CONFLICT,
                      "the destination exists; a copy is only made into a new "
                      "drawer",
                      m->destination);
    if (same_path(m->destination, m->source) ||
        inside(m->destination, m->source) || inside(m->source, m->destination))
        return refuse(m, APKG_INVALID,
                      "the copy cannot be inside the root it is made from",
                      m->destination);
    return APKG_OK;
}

static apkg_status run(mg *m, const char *source, const char *destination) {
    char digest[65], copied[65], check[65], path[AK_PATH], other[AK_PATH];
    const char *environment_state = "not-inspected";
    ak_buf env = {0}, record = {0};
    mg_walk seen, made, verified;
    apkg_status code;
    env.max = 1048576;
    record.max = AK_MAX;
    if (pkg_fs_path_is_link(source) != 0 ||
        pkg_fs_canonical_dir(source, m->source, sizeof m->source))
        return refuse(m, APKG_NOT_FOUND, "no such physical directory", source);
    if (destination && (code = destination_path(m, destination)))
        return code;
    if ((code = registry_read(m)) || (code = environment(m, &env, &environment_state)))
        goto done;
    if (env.bad) {
        code = refuse(m, (apkg_status)env.bad, "out of memory", "");
        goto done;
    }
    if ((code = walk(m, m->source, NULL, 1, &seen, digest)))
        goto done;
    if (*m->selfupdate) {
        code = refuse(m, APKG_RECOVERY_REQUIRED,
                      "self-update state of the classic client lies in the "
                      "root; start that client once to finish or undo it",
                      m->selfupdate);
        goto done;
    }
    if (!destination) {
        if (m->json) {
            document(m, &seen, digest, env.data, &record);
            if (record.bad)
                code = refuse(m, (apkg_status)record.bad, "out of memory", "");
            else
                puts(record.data);
        } else {
            summary(m, &seen, digest, environment_state);
            puts("Nothing was changed.");
        }
        goto done;
    }
    /* Copy, hashing what is read: equal digests show that the bytes copied
     * are the bytes inspected. Then read the copy back. */
    if ((code = walk(m, m->source, m->destination, 0, &made, copied)))
        goto partial;
    if (strcmp(copied, digest)) {
        code = refuse(m, APKG_STALE,
                      "the root changed while it was copied; no classic client "
                      "may run during migration",
                      m->source);
        goto partial;
    }
    if (ak_sync_dir(m->destination)) {
        code = refuse(m, APKG_IO, "cannot flush the copy", m->destination);
        goto partial;
    }
    if ((code = walk(m, m->destination, NULL, 0, &verified, check)))
        goto partial;
    if (strcmp(check, digest)) {
        code = refuse(m, APKG_INTEGRITY, "the copy differs from the original",
                      m->destination);
        goto partial;
    }
    /* The classic registry leaves the place a classic client looks in. */
    if (ak_path(path, m->destination, MG_ARCHIVE) || mkdir(path, 0700) ||
        ak_path(path, m->destination, "db") ||
        ak_path(other, m->destination, MG_ARCHIVE "/db") || rename(path, other)) {
        code = refuse(m, APKG_IO, "cannot set the classic registry aside in",
                      m->destination);
        goto partial;
    }
    document(m, &seen, digest, env.data, &record);
    if (record.bad) {
        code = refuse(m, (apkg_status)record.bad, "out of memory", "");
        goto partial;
    }
    if (ak_path(path, m->destination, MG_ARCHIVE "/inspection.json") ||
        ak_write(path, record.data, record.size, 1) ||
        ak_sync_dir(m->destination)) {
        code = refuse(m, APKG_IO, "cannot write the inspection record in",
                      m->destination);
        goto partial;
    }
    pkg_sha256_hex(record.data, record.size, check);
    if (m->json) {
        ak_buf answer = {0};
        answer.max = 2 * AK_PATH;
        ak_buf_add(&answer, "{\"destination\":");
        text(&answer, m->destination);
        ak_buf_add(&answer, ",\"inspection_sha256\":\"%s\",\"status\":\"copied\"}",
                   check);
        if (!answer.bad)
            puts(answer.data);
        free(answer.data);
    } else {
        summary(m, &seen, digest, environment_state);
        printf("Copied to: %s\n"
               "The classic registry is kept in: %s/" MG_ARCHIVE "/db\n"
               "Inspection record: %s/" MG_ARCHIVE "/inspection.json\n"
               "SHA-256 of that record: %s\n",
               m->destination, m->destination, m->destination, check);
        if (made.dates_lost)
            printf("Note: %u dates of files or drawers could not be kept.\n",
                   made.dates_lost);
        puts("The original root was only read. The copy is not yet registered "
             "with the common engine.");
    }
    goto done;
partial:
    fprintf(stderr,
            "An unfinished copy remains at %s. It is never reused: delete it "
            "before trying again.\n",
            m->destination);
done:
    free(env.data);
    free(record.data);
    return code;
}
/* ---- Registration: the copy's packages as unsigned entries. ---- */
/* Builds the adoption set that registers the packages of a copied root with
 * the common engine. Each row carries a descriptor made from the record the
 * classic client wrote (reserved authority, files named by hash, no bytes)
 * and that record as evidence. Nothing is run and no launch data is chosen:
 * the record stays in the evidence, application.json stays in the drawer. */
static int strcmp_files(const void *a, const void *b) {
    return strcmp(((const mg_file *)a)->path, ((const mg_file *)b)->path);
}
typedef struct {
    char name[64], minimum[64];
} mg_need;
static int needs_order(const void *a, const void *b) {
    return strcmp(((const mg_need *)a)->name, ((const mg_need *)b)->name);
}
static const char *launch_text(const mj *object, const char *key) {
    const mj *launch = object ? mj_get(object, "launch") : NULL;
    const char *t = launch && launch->type == '{' ? mj_text(mj_get(launch, key))
                                                  : NULL;
    return t ? t : "";
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
static void note(FILE *out, const char *format, ...) {
    va_list args;
    if (!out) /* started without a console */
        return;
    va_start(args, format);
    vfprintf(out, format, args);
    va_end(args);
}
static apkg_status register_row(mg *m, const char *root, const char *target,
                                const char *registry, int in_place,
                                const char *file, char **set, size_t nset,
                                ak_buf *rows, FILE *notes) {
    char path[AK_PATH], drawer[AK_PATH];
    unsigned char *raw = NULL, *app = NULL;
    size_t size = 0, app_size = 0, nneeds = 0;
    mj *record = NULL, *application = NULL;
    mg_package p = {0};
    mg_need needs[MG_RELATIONS];
    mg_file *paths = NULL;
    size_t npaths = 0;
    int nomem = 0, parsed;
    const char *wrong;
    const mj *v;
    apkg_status code = APKG_OK;
    ak_buf d = {0}, e = {0};
    char prefix[160];
    d.max = e.max = AK_MAX;
    char relative[AK_PATH];
    if (snprintf(relative, sizeof relative, "%s/%s", registry, file) >= (int)sizeof relative ||
        ak_path(path, root, relative))
        return refuse(m, APKG_LIMIT, "path too long", file);
    if (ak_read(path, &raw, &size, AK_MAX))
        return refuse(m, APKG_IO, "cannot read the retained record", file);
    parsed = mj_parse(raw, size, &record);
    if (parsed) {
        code = refuse(m, parsed == -2 ? APKG_NOMEM : APKG_INVALID,
                      "the retained record is not readable JSON", file);
        goto done;
    }
    wrong = record_read(record, &p, &nomem);
    if (wrong) {
        code = refuse(m, nomem ? APKG_NOMEM : APKG_UNSUPPORTED, wrong, file);
        goto done;
    }
    if (strlen(file) != strlen(p.name) + 5 ||
        strncmp(file, p.name, strlen(p.name))) {
        code = refuse(m, APKG_INVALID,
                      "the record's file name is not its package name", file);
        goto done;
    }
    if ((v = mj_get(record, "dir")) &&
        (!mj_text(v) || strcmp(v->text, p.name))) {
        code = refuse(m, APKG_UNSUPPORTED,
                      "the package's drawer is not named after the package",
                      p.name);
        goto done;
    }
    /* The classic client took any text as a version ("02/2024"). Taken over
     * in place, such a package keeps being managed under the nearest text
     * this engine holds; the record itself stays in the evidence. */
    for (char *c = p.version; in_place && *c; c++)
        if (!isalnum((unsigned char)*c) && !strchr("._-+", *c))
            *c = '-';
    for (const char *c = p.version; *c; c++)
        if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') ||
              (*c >= 'A' && *c <= 'Z') || strchr("._-+", *c))) {
            code = refuse(m, APKG_UNSUPPORTED,
                          "the recorded version has characters the common "
                          "engine does not accept",
                          p.name);
            goto done;
        }
    /* The record must be for the system this root is for. */
    snprintf(prefix, sizeof prefix, "%s-aros-%s-", p.arch,
             p.has_abi ? p.abi : "");
    if (p.has_abi ? strncmp(target, prefix, strlen(prefix)) != 0
                  : (strncmp(target, p.arch, strlen(p.arch)) != 0 ||
                     target[strlen(p.arch)] != '-')) {
        code = refuse(m, APKG_TARGET,
                      "the package was recorded for another system than this "
                      "root's target",
                      p.name);
        goto done;
    }
    if (ak_path(drawer, root, p.name) || !is_directory(drawer)) {
        code = refuse(m, APKG_INTEGRITY, "the package's drawer is missing",
                      p.name);
        goto done;
    }
    /* Dependencies among the migrated packages keep protecting removal. A
     * recorded conflict, replacement or recommendation stays in the evidence:
     * under the reserved authority it could never match a signed package. */
    if ((v = mj_get(record, "depends")))
        for (const mj *item = v->child; item; item = item->next) {
            const char *t = mj_text(item), *min;
            if (!t || nneeds == MG_RELATIONS ||
                !relation(t, 1, needs[nneeds].name)) {
                code = refuse(m, APKG_UNSUPPORTED, "unreadable dependency",
                              p.name);
                goto done;
            }
            /* "migrate move" registers only the packages no source offers.
             * A dependency on one of the others stays in the evidence. */
            int here = 0;
            for (size_t i = 0; i < nset; i++) {
                size_t l = strlen(needs[nneeds].name);
                here |= !strncmp(set[i], needs[nneeds].name, l) &&
                        !strcmp(set[i] + l, ".json");
            }
            if (!here)
                continue;
            min = strstr(t, " >= ");
            snprintf(needs[nneeds].minimum, sizeof needs[nneeds].minimum, "%s",
                     min ? min + 4 : "");
            nneeds++;
        }
    if (nneeds > 1)
        qsort(needs, nneeds, sizeof *needs, needs_order);
    if (p.nfiles > 1)
        qsort(p.files, p.nfiles, sizeof *p.files, strcmp_files);
    /* Launch data: check what the record names, choose nothing. */
    v = mj_get(record, "launch");
    if (v) {
        const char *exe = launch_text(record, "executable");
        struct stat st;
        char full[AK_PATH];
        if (v->type != '{' || !*exe || !ak_valid_path(exe) ||
            ak_path(full, drawer, exe)) {
            code = refuse(m, APKG_INVALID,
                          "the recorded launch data names no valid program "
                          "inside the drawer",
                          p.name);
            goto done;
        }
        if (pkg_fs_lstat(full, &st) || !S_ISREG(st.st_mode))
            note(notes,
                    "note: %s: the recorded program \"%s\" is not in the "
                    "drawer\n",
                    p.name, exe);
        if (!ak_path(full, drawer, "application.json") &&
            !ak_read(full, &app, &app_size, AK_MAX)) {
            if (mj_parse(app, app_size, &application))
                note(notes,
                        "note: %s: application.json in the drawer is not "
                        "readable; the record's launch data is kept as "
                        "evidence\n",
                        p.name);
            else if (strcmp(exe, launch_text(application, "executable")) ||
                     strcmp(launch_text(record, "mode"),
                            launch_text(application, "mode")))
                note(notes,
                        "note: %s: launch data disagrees. Record: program "
                        "\"%s\", mode \"%s\". application.json: program "
                        "\"%s\", mode \"%s\". Neither is chosen; both are "
                        "kept.\n",
                        p.name, exe, launch_text(record, "mode"),
                        launch_text(application, "executable"),
                        launch_text(application, "mode"));
        }
    }
    /* Evidence. */
    ak_buf_add(&e, "{\"body\":{\"baseline\":[");
    for (size_t i = 0; i < p.nfiles; i++) {
        ak_buf_add(&e, "%s{\"path\":", i ? "," : "");
        ak_buf_path(&e, p.files[i].path);
        ak_buf_add(&e, ",\"sha256\":\"%s\",\"size\":\"%" PRIu64 "\"}",
                   p.files[i].sha, p.files[i].size);
    }
    ak_buf_add(&e, "],\"reason\":\"%s\",\"record\":\"",
               !strcmp(p.reason, "explicit") || !strcmp(p.reason, "dependency")
                   ? p.reason
                   : "unrecorded");
    for (size_t i = 0; i < size; i++)
        ak_buf_add(&e, "%02x", raw[i]);
    ak_buf_add(&e, "\",\"source\":\"arospkg-v1\"},\"format\":\"apkg-json-1\","
                   "\"requires\":[],\"schema\":\"1\",\"type\":\"adoption\"}");
    /* Descriptor. */
    ak_buf_add(&d, "{\"body\":{\"authority\":\"" AK_UNSIGNED_AUTHORITY
                   "\",\"files\":[");
    /* A descriptor names every drawer its files are in, in path order. */
    for (size_t i = 0; i < p.nfiles; i++)
        for (const char *c = p.files[i].path; (c = strchr(c, '/')); c++)
            npaths++;
    paths = calloc(p.nfiles + npaths + 1, sizeof *paths);
    if (!paths) {
        code = refuse(m, APKG_NOMEM, "out of memory", p.name);
        goto done;
    }
    npaths = 0;
    for (size_t i = 0; i < p.nfiles; i++) {
        paths[npaths++] = p.files[i];
        for (const char *c = p.files[i].path; (c = strchr(c, '/')); c++) {
            char *folder = ak_copy(p.files[i].path,
                                   (size_t)(c - p.files[i].path));
            if (!folder) {
                code = refuse(m, APKG_NOMEM, "out of memory", p.name);
                goto done;
            }
            paths[npaths++].path = folder; /* no sha: a drawer */
        }
    }
    qsort(paths, npaths, sizeof *paths, strcmp_files);
    for (size_t i = 0, rows_in = 0; i < npaths; i++) {
        struct stat st;
        char full[AK_PATH];
        /* Every file names the drawers above it: each is looked at once. */
        if (i && !strcmp(paths[i].path, paths[i - 1].path))
            continue;
        int folder = !*paths[i].sha,
            there = !ak_path(full, drawer, paths[i].path) && !pkg_fs_lstat(full, &st);
        unsigned mode = folder ? 0755 : 0644;
        if (there && (folder ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)))
            mode = (unsigned)(st.st_mode & 0777) | (folder ? 0500 : 0400);
        ak_buf_add(&d, "%s{", rows_in++ ? "," : "");
        if (!folder)
            ak_buf_add(&d, "\"blob\":\"%s\",", paths[i].sha);
        ak_buf_add(&d, "\"mode\":\"%u\",\"path\":", mode);
        ak_buf_path(&d, paths[i].path);
        if (folder)
            ak_buf_add(&d, ",\"type\":\"directory\"}");
        else
            ak_buf_add(&d,
                       ",\"sha256\":\"%s\",\"size\":\"%" PRIu64
                       "\",\"type\":\"file\"}",
                       paths[i].sha, paths[i].size);
    }
    ak_buf_add(&d, "],\"kind\":\"%s\",\"name\":\"%s\",\"relations\":{"
                   "\"conflicts\":[],\"depends\":[",
               v ? "application" : "data", p.name);
    for (size_t i = 0; i < nneeds; i++)
        ak_buf_add(&d,
                   "%s{\"authority\":\"" AK_UNSIGNED_AUTHORITY
                   "\",\"min_revision\":\"0\",\"min_version\":\"%s\","
                   "\"name\":\"%s\",\"target\":\"%s\"}",
                   i ? "," : "", needs[i].minimum, needs[i].name, target);
    ak_buf_add(&d,
               "],\"recommends\":[],\"replaces\":[]},\"revision\":\"%" PRIu64
               "\",\"target\":\"%s\",\"version\":\"%s\"},\"format\":"
               "\"apkg-json-1\",\"requires\":[],\"schema\":\"1\",\"type\":"
               "\"descriptor\"}",
               p.has_revision && p.revision ? p.revision : (uint64_t)in_place, target, p.version);
    if (d.bad || e.bad) {
        code = refuse(m, d.bad == APKG_NOMEM || e.bad == APKG_NOMEM
                             ? APKG_NOMEM
                             : APKG_LIMIT,
                      "the record is too large to register", p.name);
        goto done;
    }
    ak_buf_add(rows, "%s{\"descriptor\":%s,\"evidence\":%s}",
               rows->size > 30 ? "," : "", d.data, e.data);
done:
    for (size_t i = 0; paths && i < npaths; i++)
        if (!*paths[i].sha)
            free(paths[i].path);
    free(paths);
    free(d.data);
    free(e.data);
    free(raw);
    free(app);
    mj_free(record);
    mj_free(application);
    package_free(&p);
    return code;
}
/* Writes ROOT/.apkg-legacy/adoption-set.json and returns its path. */
int ak_migrate_manifest(const char *root, char *manifest, size_t manifest_size) {
    mg *m = calloc(1, sizeof *m);
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    char path[AK_PATH], target[64] = "", **names = NULL;
    size_t n = 0;
    ak_buf rows = {0};
    apkg_status code;
    if (!m)
        return APKG_NOMEM;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_READ;
    o.root.data = root;
    o.root.size = strlen(root);
    code = apkg_open(&o, &c, NULL);
    if (!code)
        code = apkg_snapshot_read(c, &s, NULL);
    if (!code && (s->view.state != APKG_ROOT_READY || !s->target ||
                  strlen(s->target) >= sizeof target))
        code = APKG_POLICY;
    if (!code)
        strcpy(target, s->target);
    apkg_snapshot_free(s);
    apkg_close(c);
    if (code) {
        refuse(m, code,
               "the copy is not an initialized root of the common engine; "
               "run \"apkg init\" on it first",
               root);
        goto done;
    }
    if (ak_path(path, root, MG_ARCHIVE "/db/installed")) {
        code = refuse(m, APKG_LIMIT, "path too long", root);
        goto done;
    }
    code = names_read(path, &names, &n);
    if (code || !n) {
        code = refuse(m, code ? code : APKG_NOT_FOUND,
                      "this drawer holds no registry set aside by \"apkg "
                      "migrate copy\"",
                      root);
        goto done;
    }
    if (n > 128) {
        code = refuse(m, APKG_LIMIT,
                      "more than 128 packages; one registration cannot hold "
                      "them yet",
                      root);
        goto done;
    }
    rows.max = AK_MAX;
    ak_buf_add(&rows, "{\"body\":{\"packages\":[");
    for (size_t i = 0; i < n && !code; i++)
        code = register_row(m, root, target, MG_ARCHIVE "/db/installed", 0,
                            names[i], names, n, &rows, stderr);
    if (code)
        goto done;
    ak_buf_add(&rows, "]},\"format\":\"apkg-json-1\",\"requires\":[],"
                      "\"schema\":\"1\",\"type\":\"adoption-set\"}");
    if (rows.bad) {
        code = refuse(m, rows.bad, "the adoption set is too large", root);
        goto done;
    }
    if (manifest_size < AK_PATH ||
        ak_path(manifest, root, MG_ARCHIVE "/adoption-set.json")) {
        code = refuse(m, APKG_LIMIT, "path too long", root);
        goto done;
    }
    if (ak_write(manifest, rows.data, rows.size, 0))
        code = refuse(m, APKG_IO, "cannot write the adoption set", manifest);
done:
    if (code)
        fprintf(stderr, "registration refused: %s\n",
                *m->why ? m->why : "internal error");
    names_free(names, n);
    free(rows.data);
    free(m);
    return (int)code;
}
/* ---- Move: a classic root becomes a root of the common engine. ---- */
/* The two clients place the same package differently: the classic one at
 * ROOT/<id>/<file>, the signed descriptor at ROOT/<id>/<Drawer>/<file>. So
 * nothing is taken over in place. The new root is built beside the old one
 * as ROOT.new: every package the source offers is installed from its signed
 * archive, the others are copied and registered without a signature, and the
 * user's own files follow into the drawers they belong to. Only then do two
 * renames put it in place: ROOT -> ROOT.old, ROOT.new -> ROOT. The old root is
 * only read before that and never deleted, so "undo" is the same two renames
 * backwards. Every step can be repeated: a run that was cut off is continued
 * by the same command. */
#define MV_LEFT 64
typedef struct {
    mg *m;
    char next[AK_PATH], old[AK_PATH];
    const char *policy, *address, *target;
    const char *look[8]; /* where paths of the old drawers may be written */
    size_t nlook;
    int yes;
    char *offered; /* what the sources offer, one row for each package */
    unsigned left, moved, beside, mentions;
    mg_walk copy; /* the buffer and hash of file_node */
} mover;
typedef enum { MV_SIGNED, MV_PRESENT, MV_UNSIGNED, MV_APKG } mv_way;
typedef struct {
    mv_way way;
    char version[256], why[200];
    uint64_t revision;
    int same; /* the source offers the very build that is installed */
} mv_choice;

static int mv_yes(void *user, const apkg_plan *plan, const char *text) {
    (void)user, (void)plan, (void)text;
    return 1;
}
static void mv_left(void *user, const char *path, const char *why) {
    mover *v = user;
    /* Files outside the package drawers' own data are the client's. */
    if (v->left++ < MV_LEFT)
        printf("  not carried over: %s (%s)\n", path, why);
}
static void mv_quiet(void *user, const char *path, const char *why) {
    (void)user, (void)path, (void)why;
}
static apkg_status mv_fail(mover *v, apkg_status code, apkg_error *e,
                           const char *what, const char *subject) {
    char why[AK_PATH];
    const apkg_error_view *view = e ? apkg_error_get(e) : NULL;
    if (view && view->message.size)
        snprintf(why, sizeof why, "%s %s: %.*s", what, subject,
                 (int)view->message.size, view->message.data);
    else
        snprintf(why, sizeof why, "%s %s (status %d)", what, subject,
                 (int)code);
    apkg_error_free(e);
    return refuse(v->m, code, why, "");
}
static int mv_sibling(char *out, const char *root, const char *suffix) {
    return snprintf(out, AK_PATH, "%s%s", root, suffix) >= AK_PATH;
}
static int mv_has(const char *root, const char *leaf) {
    char path[AK_PATH];
    return !ak_path(path, root, leaf) && ak_exists(path) == 1;
}
static uint64_t mv_revision(int recorded, uint64_t revision) {
    return recorded && revision ? revision : 1; /* the channel counts from 1 */
}

/* The drawer of its archive that an entry is installed without. */
static void mv_placement(const ak_json *j, char drawer[AK_PATH]) {
    *drawer = 0;
    int name = ak_member(j, ak_member(j, 0, "placement"), "drawer");
    if (name >= 0 && ak_path_string(j, name, drawer, AK_PATH))
        *drawer = 0;
}
/* The installed descriptor of `name` in the new root, parsed; the one drawer
 * its files are installed in below ROOT/<name>, if any, goes to `drawer`.
 * APKG_NOT_FOUND when it is not installed. */
static apkg_status mv_descriptor(const char *root, const char *name,
                                 ak_json *j, char drawer[AK_PATH]) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_status code;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_READ;
    o.root.data = root;
    o.root.size = strlen(root);
    code = apkg_open(&o, &c, NULL);
    if (!code)
        code = apkg_snapshot_read(c, &s, NULL);
    if (!code)
        code = APKG_NOT_FOUND;
    for (size_t i = 0; s && code == APKG_NOT_FOUND && i < s->nrows; i++) {
        if (strcmp(s->rows[i].name.value.data, name))
            continue;
        int parsed = ak_json_parse(s->records[i], strlen(s->records[i]), j);
        code = parsed == -2 ? APKG_NOMEM : parsed ? APKG_INVALID : APKG_OK;
    }
    apkg_snapshot_free(s);
    apkg_close(c);
    if (code || !drawer)
        return code;
    mv_placement(j, drawer);
    if (*drawer) {
        *drawer = 0; /* installed without it */
        return APKG_OK;
    }
    int files = ak_member(j, ak_member(j, ak_member(j, 0, "descriptor"), "body"),
                          "files");
    for (size_t i = files + 1; files >= 0 && i < j->tokens[files].next;
         i = j->tokens[i].next) {
        char path[AK_PATH], *slash;
        if (ak_path_string(j, ak_member(j, i, "path"), path, sizeof path))
            continue;
        slash = strchr(path, '/');
        if (!slash)
            continue;
        *slash = 0;
        if (*drawer && fold_compare(drawer, path)) {
            *drawer = 0; /* several drawers: files belong below <id> itself */
            break;
        }
        strcpy(drawer, path);
    }
    return APKG_OK;
}
/* The descriptor's entry for `path` as installed, in any case; *config: the author marked
 * it as the user's to change. */
static int mv_delivered(const ak_json *j, const char *path, int *config) {
    int files = ak_member(j, ak_member(j, ak_member(j, 0, "descriptor"), "body"),
                          "files");
    char own[AK_PATH], drawer[AK_PATH];
    mv_placement(j, drawer);
    size_t n = strlen(drawer), skip = n ? n + 1 : 0;
    for (size_t i = files + 1; files >= 0 && i < j->tokens[files].next;
         i = j->tokens[i].next)
        if (!ak_path_string(j, ak_member(j, i, "path"), own, sizeof own) &&
            (!n || (!strncmp(own, drawer, n) && own[n] == '/')) &&
            !fold_compare(own + skip, path)) {
            *config = ak_member(j, i, "config") >= 0;
            return 1;
        }
    return 0;
}
static apkg_status mv_drawers(mover *v, const char *root, const char *rel) {
    char path[AK_PATH], part[AK_PATH];
    for (const char *slash = strchr(rel, '/'); slash;
         slash = strchr(slash + 1, '/')) {
        memcpy(part, rel, (size_t)(slash - rel));
        part[slash - rel] = 0;
        if (ak_path(path, root, part) ||
            (!is_directory(path) && mkdir(path, 0755)))
            return refuse(v->m, APKG_IO, "cannot create the drawer", part);
    }
    return APKG_OK;
}
/* One file of the old root to its place below the new one. The new root is
 * not in use yet, so what is there is replaced. */
static apkg_status mv_file(mover *v, const char *from, const char *rel) {
    char to[AK_PATH], fresh[AK_PATH], sha[65], *attributes = NULL;
    struct stat st;
    uint64_t size;
    apkg_status code = mv_drawers(v, v->next, rel);
    if (code)
        return code;
    if (ak_path(to, v->next, rel) || mv_sibling(fresh, to, ".apkg-new") ||
        pkg_fs_lstat(from, &st))
        return refuse(v->m, APKG_IO, "cannot copy", from);
    if (ak_exists(fresh) == 1 && unlink(fresh))
        return refuse(v->m, APKG_IO, "cannot replace", fresh);
    code = ak_attributes_read(from, (uint64_t)(st.st_mode & 0777), &attributes);
    if (code)
        return refuse(v->m, code, "cannot read the Amiga attributes of", from);
    code = file_node(&v->copy, rel, from, fresh, sha, &size);
    if (!code)
        code = finish_node(&v->copy, rel, fresh, &st, attributes);
    free(attributes);
    if (!code && pkg_fs_replace(fresh, to))
        code = refuse(v->m, APKG_IO, "cannot put the file in place", to);
    return code;
}
/* What the user added to or changed in OLD/<id>, below `rel`. */
static apkg_status mv_personal(mover *v, mg_package *p, const mv_choice *c,
                               const ak_json *j, const char *drawer,
                               const char *rel, unsigned depth) {
    struct {
        char folder[AK_PATH], sub[AK_PATH], from[AK_PATH], to[AK_PATH],
            whole[AK_PATH];
    } *paths = malloc(sizeof *paths); /* not on the stack: this recurses */
    char **names = NULL, *folder, *sub, *from, *to, *whole;
    size_t n = 0;
    apkg_status code;
    if (!paths)
        return refuse(v->m, APKG_NOMEM, "out of memory", "");
    folder = paths->folder;
    sub = paths->sub;
    from = paths->from;
    to = paths->to;
    whole = paths->whole;
    if (depth > 32 || snprintf(sub, AK_PATH, "%s%s%s", p->name, *rel ? "/" : "",
                               rel) >= AK_PATH ||
        ak_path(folder, v->m->source, sub)) {
        free(paths);
        return refuse(v->m, APKG_LIMIT, "path too long", p->name);
    }
    code = names_read(folder, &names, &n);
    if (code)
        refuse(v->m, code, "cannot list the drawer", sub);
    for (size_t i = 0; i < n && !code; i++) {
        struct stat st;
        if (snprintf(sub, AK_PATH, "%s%s%s", rel, *rel ? "/" : "", names[i]) >=
                AK_PATH ||
            ak_path(from, folder, names[i]) ||
            snprintf(whole, AK_PATH, "%s/%s", p->name, sub) >= AK_PATH) {
            code = refuse(v->m, APKG_LIMIT, "path too long", names[i]);
            break;
        }
        if (pkg_fs_lstat(from, &st)) {
            code = refuse(v->m, APKG_IO, "cannot read", whole);
            break;
        }
        if (!ak_valid_path(sub) ||
            (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) {
            mv_left(v, whole,
                    ak_valid_path(sub) ? "it is a link or special file"
                                       : ak_path_problem(sub));
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            code = mv_personal(v, p, c, j, drawer, sub, depth + 1);
            continue;
        }
        mg_file key, *hit;
        char sha[65];
        uint64_t size;
        int config = 0, delivered, changed;
        key.path = sub;
        hit = p->nfiles ? bsearch(&key, p->files, p->nfiles, sizeof key,
                                  files_order)
                        : NULL;
        code = file_node(&v->copy, whole, from, NULL, sha, &size);
        if (code)
            break;
        changed = hit && (hit->size != size || strcmp(hit->sha, sha));
        if (hit && !changed)
            continue; /* the package's own file: the new build has its own */
        if (snprintf(to, AK_PATH, "%s%s%s", drawer, *drawer ? "/" : "", sub) >=
            AK_PATH) {
            code = refuse(v->m, APKG_LIMIT, "path too long", sub);
            break;
        }
        delivered = mv_delivered(j, to, &config);
        /* A changed file takes its place when that is what the change was
         * made to: the same build, a setting, an icon. In a newer build, or
         * where the user's file and a new one share a name, it goes beside. */
        size_t l = strlen(sub);
        int icon = l > 5 && !fold_compare(sub + l - 5, ".info");
        int beside = delivered && !config && !icon && !(changed && c->same);
        if (snprintf(whole, AK_PATH, "%s/%s%s", p->name, to,
                     beside ? ".from-0.8" : "") >= AK_PATH) {
            code = refuse(v->m, APKG_LIMIT, "path too long", sub);
            break;
        }
        code = mv_file(v, from, whole);
        if (!code) {
            printf("  %s file: %s\n", changed ? "changed" : "own", whole);
            v->moved++;
            v->beside += beside;
        }
    }
    names_free(names, n);
    free(paths);
    return code;
}
/* The drawer icon and everything at the top of the old root that is neither
 * a package nor the classic client's. */
static apkg_status mv_top(mover *v, const mv_choice *choices) {
    static const char *const own[] = {"db", "cache", "tmp", "media"};
    char **names = NULL, from[AK_PATH], to[AK_PATH];
    size_t n = 0;
    apkg_status code = names_read(v->m->source, &names, &n);
    if (code)
        refuse(v->m, code, "cannot list the drawer", v->m->source);
    for (size_t i = 0; i < n && !code; i++) {
        struct stat st;
        size_t l = strlen(names[i]);
        int skip = 0;
        for (size_t k = 0; k < sizeof own / sizeof *own; k++)
            skip |= !fold_compare(names[i], own[k]);
        for (size_t k = 0; k < v->m->count; k++) {
            const mg_package *p = &v->m->packages[k];
            size_t pl = strlen(p->name);
            skip |= !fold_compare(names[i], p->name);
            /* apkg's own package is not carried over, nor is its icon. */
            if (choices[k].way == MV_APKG && l == pl + 5 &&
                fold_prefix(names[i], p->name, pl) &&
                !fold_compare(names[i] + pl, ".info"))
                skip = 1;
        }
        if (skip)
            continue;
        if (ak_path(from, v->m->source, names[i]) || pkg_fs_lstat(from, &st)) {
            code = refuse(v->m, APKG_IO, "cannot read", names[i]);
            break;
        }
        if (!ak_valid_path(names[i]) ||
            (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) {
            mv_left(v, names[i],
                    ak_valid_path(names[i]) ? "it is a link or special file"
                                            : ak_path_problem(names[i]));
            continue;
        }
        if (S_ISREG(st.st_mode)) {
            code = mv_file(v, from, names[i]);
            continue;
        }
        char digest[65];
        mg_walk w;
        if (ak_path(to, v->next, names[i]) ||
            (ak_exists(to) == 1 && ak_remove_tree(to)))
            code = refuse(v->m, APKG_IO, "cannot replace the copy of", names[i]);
        else {
            code = walk(v->m, from, to, 0, &w, digest);
            printf("  own drawer: %s\n", names[i]);
        }
    }
    names_free(names, n);
    return code;
}

/* What will become of one package, from the source's kept catalogue. */
static apkg_status mv_choose(mover *v, const mg_package *p, mv_choice *c) {
    char *row;
    size_t l = strlen(p->name);
    memset(c, 0, sizeof *c);
    if (!strcmp(p->name, "arospkg")) {
        c->way = MV_APKG;
        return APKG_OK;
    }
    if (!v->offered) {
        /* All rows at once: reading the catalogue takes seconds. */
        apkg_error *e = NULL;
        apkg_status code =
            apkg_client_source_search(v->next, "", 0, &v->offered, &e);
        if (!code && !*v->offered) {
            /* The search reads kept indexes. A run cut off between the
             * source's entry and its first index left none: taking that for
             * an empty catalogue would copy every package without updates. */
            char *report = NULL;
            apkg_client_text_free(v->offered);
            v->offered = NULL;
            code = apkg_client_source_refresh(v->next, NULL, 0, NULL, &report,
                                              &e);
            apkg_client_text_free(report);
            if (!code)
                code = apkg_client_source_search(v->next, "", 0, &v->offered,
                                                 &e);
            if (!code && !*v->offered)
                return refuse(v->m, APKG_NOT_FOUND,
                              "the catalogue of AROS Packages is empty",
                              v->next);
        }
        if (code)
            return mv_fail(v, code, e, "cannot read the catalogue in", v->next);
    }
    c->way = MV_UNSIGNED;
    strcpy(c->why, "no source offers it");
    for (row = v->offered; row && *row;
         row = strchr(row, '\n'), row += row != NULL) {
        char line[1024], *tab, *rev, *state, *end = strchr(row, '\n');
        if (strncmp(row, p->name, l) || row[l] != '\t')
            continue;
        /* name, version-rN, source, state, others, summary */
        row += l + 1;
        l = end ? (size_t)(end - row) : strlen(row);
        if (l >= sizeof line)
            l = sizeof line - 1; /* only the summary is long */
        memcpy(line, row, l);
        line[l] = 0;
        tab = strchr(line, '\t');
        if (!tab)
            break;
        *tab = 0;
        state = strchr(tab + 1, '\t');
        rev = strrchr(line, '-');
        if (!state || !rev || rev[1] != 'r')
            break;
        state++;
        *rev = 0;
        c->revision = strtoull(rev + 2, NULL, 10);
        if (snprintf(c->version, sizeof c->version, "%s", line) >=
            (int)sizeof c->version)
            break;
        int order = ak_version_compare(c->version, p->version);
        uint64_t had = mv_revision(p->has_revision, p->revision);
        if (!order)
            order = c->revision > had ? 1 : c->revision < had ? -1 : 0;
        c->same = !order;
        if (!strncmp(state, "current", 7) || !strncmp(state, "upgrade", 7))
            c->way = MV_PRESENT;
        else if (strncmp(state, "install", 7))
            strcpy(c->why, "its source does not offer it for this system");
        else if (order == -1 || order == 2)
            strcpy(c->why, "the source has an older build");
        else
            c->way = MV_SIGNED;
        break;
    }
    if (c->way == MV_UNSIGNED && mv_descriptor(v->next, p->name, &(ak_json){0},
                                               NULL) == APKG_OK)
        c->way = MV_PRESENT; /* registered by an earlier, cut-off run */
    return APKG_OK;
}
static apkg_status mv_unsigned(mover *v, const mg_package *p) {
    char from[AK_PATH], to[AK_PATH], file[AK_PATH], digest[65];
    mg_walk w;
    apkg_status code;
    if (ak_path(from, v->m->source, p->name) || ak_path(to, v->next, p->name) ||
        (ak_exists(to) == 1 && ak_remove_tree(to)))
        return refuse(v->m, APKG_IO, "cannot replace the copy of", p->name);
    code = walk(v->m, from, to, 0, &w, digest);
    if (code)
        return code;
    if (snprintf(file, sizeof file, MG_ARCHIVE "/db/installed/%s.json",
                 p->name) >= (int)sizeof file)
        return refuse(v->m, APKG_LIMIT, "path too long", p->name);
    if (snprintf(from, sizeof from, "%s/db/installed/%s.json", v->m->source,
                 p->name) >= (int)sizeof from)
        return refuse(v->m, APKG_LIMIT, "path too long", p->name);
    return mv_file(v, from, file);
}

/* Text that names a program at its old place, such as a line of
 * S:User-Startup or an icon in WBStartup. Reported, never changed. */
static void mv_mentions_in(mover *v, const mv_choice *choices, const char *path,
                           const char *leaf, unsigned depth) {
    struct stat st;
    unsigned char *raw = NULL;
    size_t size = 0;
    if (pkg_fs_stat(path, &st))
        return;
    if (S_ISDIR(st.st_mode)) {
        char **names = NULL, *next = malloc(AK_PATH);
        size_t n = 0;
        if (next && depth < 5 && !names_read(path, &names, &n))
            for (size_t i = 0; i < n; i++) {
                size_t l = strlen(path);
                if (snprintf(next, AK_PATH, "%s%s%s", path,
                             l && path[l - 1] == ':' ? "" : "/",
                             names[i]) < AK_PATH)
                    mv_mentions_in(v, choices, next, leaf, depth + 1);
            }
        names_free(names, n);
        free(next);
        return;
    }
    if (!S_ISREG(st.st_mode) || st.st_size > 1048576 ||
        ak_read(path, &raw, &size, 1048576))
        return;
    for (size_t k = 0; k < v->m->count; k++) {
        const mg_package *p = &v->m->packages[k];
        char needle[AK_PATH];
        size_t l;
        if (choices[k].way == MV_UNSIGNED)
            continue; /* stays at its path */
        l = (size_t)snprintf(needle, sizeof needle, "%s/%s", leaf, p->name);
        for (size_t at = 0; at + l <= size; at++)
            if (fold_prefix((const char *)raw + at, needle, l) &&
                (at + l == size || !isalnum(raw[at + l]))) {
                char drawer[AK_PATH] = "";
                ak_json j = {0};
                mv_descriptor(v->next, p->name, &j, drawer);
                ak_json_free(&j);
                if (choices[k].way == MV_APKG)
                    printf("  %s names %s: apkg now comes from its own archive\n",
                           path, needle);
                else if (*drawer)
                    printf("  %s names %s: the program is now in %s/%s\n",
                           path, needle, needle, drawer);
                else
                    break; /* the program is where it was */
                v->mentions++;
                break;
            }
    }
    free(raw);
}
static const char *mv_leaf(const char *root) {
    const char *leaf = strrchr(root, '/');
    if (!leaf)
        leaf = strrchr(root, ':');
    return leaf ? leaf + 1 : root;
}

static apkg_status mv_switch(mover *v) {
    if (rename(v->m->source, v->old))
        return refuse(v->m, APKG_IO,
                      "the old drawer cannot be renamed (is a window or a "
                      "program of it open?); nothing was changed",
                      v->m->source);
    if (rename(v->next, v->m->source)) {
        if (rename(v->old, v->m->source))
            return refuse(v->m, APKG_RECOVERY_REQUIRED,
                          "the drawers are renamed only in part; run the same "
                          "command again to finish",
                          v->m->source);
        return refuse(v->m, APKG_IO,
                      "the new drawer cannot be put in place; nothing was "
                      "changed",
                      v->next);
    }
    return APKG_OK;
}
static int mv_pending(const char *root) {
    char *state = NULL;
    int pending = !apkg_client_root_status(root, 0, &state, NULL) && state && !strncmp(state, "pending", 7);
    apkg_client_text_free(state);
    return pending;
}
static apkg_status mv_build(mover *v, const char *digest) {
    mg *m = v->m;
    mv_choice *choices = calloc(m->count, sizeof *choices);
    apkg_error *e = NULL;
    apkg_result *r = NULL;
    apkg_status code;
    unsigned registered = 0;
    char now[65], path[AK_PATH];
    mg_walk w;
    if (!choices)
        return refuse(m, APKG_NOMEM, "out of memory", "");
    /* A change of the new root that was cut off is finished first; also its
     * very first one, which is recorded before the drawer has an .apkg. */
    if (mv_pending(v->next) || mv_has(v->next, ".apkg")) {
        code = apkg_client_apply(APKG_CLIENT_RECOVER, v->next, "", NULL,
                                 mv_yes, NULL, NULL, &r, &e);
        apkg_result_free(r);
        r = NULL;
        if (code && code != APKG_NOT_FOUND) {
            code = mv_fail(v, code, e, "cannot finish the interrupted work in",
                           v->next);
            goto done;
        }
        apkg_error_free(e);
        e = NULL;
    }
    code = apkg_client_packages_setup(v->next, v->target, v->policy, v->address,
                                      mv_yes, NULL, NULL, &r, &e);
    apkg_result_free(r);
    if (code) {
        code = mv_fail(v, code, e, "cannot set up", v->next);
        goto done;
    }
    printf("Packages of %s:\n", m->source);
    for (size_t i = 0; i < m->count && !code; i++) {
        const mg_package *p = &m->packages[i];
        mv_choice *c = &choices[i];
        code = mv_choose(v, p, c);
        if (code)
            break;
        printf("  %s %s: ", p->name, p->version);
        if (c->way == MV_APKG)
            puts("not carried over, this apkg replaces it");
        else if (c->way == MV_SIGNED && c->same)
            puts("installed again from its signed archive");
        else if (c->way == MV_SIGNED)
            printf("installed as %s-r%" PRIu64 " from its signed archive\n",
                   c->version, c->revision);
        else if (c->way == MV_PRESENT)
            puts("already in the new drawer");
        else
            printf("copied as it is, without updates from now on: %s\n", c->why);
        if (p->changed || p->unrecorded)
            printf("    your files: %" PRIu64 " changed, %" PRIu64 " added\n",
                   p->changed, p->unrecorded);
    }
    if (code)
        goto done;
    if (!v->yes) {
        printf("Nothing in %s was changed. The catalogue was read into %s.\n"
               "To go on, repeat the command with --yes.\n",
               m->source, v->next);
        code = APKG_CANCELLED;
        goto done;
    }
    /* What was asked for first: a package installed only for another one is
     * then usually there already, recorded as such. */
    for (int pass = 0; pass < 2 && !code; pass++)
        for (size_t i = 0; i < m->count && !code; i++) {
            const mg_package *p = &m->packages[i];
            mv_choice *c = &choices[i];
            apkg_client_request q = {0};
            if (c->way != MV_SIGNED ||
                pass != !strcmp(p->reason, "dependency"))
                continue;
            if (mv_descriptor(v->next, p->name, &(ak_json){0}, NULL) == APKG_OK)
                continue;
            printf("Installing %s %s\n", p->name, c->version);
            fflush(stdout);
            q.contract_version = APKG_CONTRACT_VERSION;
            q.struct_size = sizeof q;
            q.action = APKG_CLIENT_SOURCE_INSTALL;
            q.root = v->next;
            q.argument = p->name;
            q.confirm = mv_yes;
            r = NULL;
            e = NULL;
            code = apkg_client_request_apply(&q, &r, &e);
            apkg_result_free(r);
            /* Only a refusal that a later try would repeat makes the package
             * a copy without updates. Anything else ends this run; the next
             * one goes on from here. */
            if (code && code != APKG_DEPENDENCY && code != APKG_TARGET &&
                code != APKG_POLICY && code != APKG_CONFLICT &&
                code != APKG_UNSUPPORTED && code != APKG_NOT_FOUND &&
                code != APKG_REQUIREMENT && code != APKG_TRUST &&
                code != APKG_SIGNATURE && code != APKG_LIMIT)
                code = mv_fail(v, code, e, "cannot install", p->name);
            else if (code) {
                /* This build will not go in here; the one the user has does. */
                const apkg_error_view *view = e ? apkg_error_get(e) : NULL;
                printf("  not possible (%.*s); the installed copy is kept\n",
                       view ? (int)view->message.size : 7,
                       view && view->message.data ? view->message.data
                                                  : "refused");
                apkg_error_free(e);
                c->way = MV_UNSIGNED;
                code = APKG_OK;
            }
        }
    for (size_t i = 0; i < m->count && !code; i++)
        if (choices[i].way == MV_UNSIGNED) {
            code = mv_unsigned(v, &m->packages[i]);
            registered++;
        }
    if (!code && registered) {
        char *manifest = malloc(AK_PATH);
        code = manifest ? (apkg_status)ak_migrate_manifest(v->next, manifest,
                                                           AK_PATH)
                        : APKG_NOMEM;
        r = NULL;
        e = NULL;
        if (!code)
            code = apkg_client_apply(APKG_CLIENT_ADOPT_SET, v->next, manifest,
                                     NULL, mv_yes, NULL, NULL, &r, &e);
        apkg_result_free(r);
        free(manifest);
        if (code)
            code = mv_fail(v, code, e, "cannot register the copied packages in",
                           v->next);
    }
    if (code)
        goto done;
    puts("Your files:");
    v->left = 0;
    for (size_t i = 0; i < m->count && !code; i++) {
        ak_json j = {0};
        char drawer[AK_PATH];
        if (choices[i].way != MV_SIGNED && choices[i].way != MV_PRESENT)
            continue;
        code = mv_descriptor(v->next, m->packages[i].name, &j, drawer);
        if (code)
            refuse(m, code, "the package is not in the new drawer",
                   m->packages[i].name);
        else if (!ak_equal(&j,
                           ak_member(&j, ak_member(&j, ak_member(&j, 0,
                                                                 "descriptor"),
                                                   "body"),
                                     "authority"),
                           AK_UNSIGNED_AUTHORITY)) /* that one is a full copy */
            code = mv_personal(v, &m->packages[i], &choices[i], &j, drawer, "",
                               0);
        ak_json_free(&j);
    }
    if (!code)
        code = mv_top(v, choices);
    if (code)
        goto done;
    if (!v->moved)
        puts("  none in the package drawers");
    if (v->left > MV_LEFT)
        printf("  and %u more not carried over\n", v->left - MV_LEFT);
    /* The old root must still be what was read. */
    m->left_out = mv_quiet;
    code = walk(m, m->source, NULL, 0, &w, now);
    if (!code && strcmp(now, digest))
        code = refuse(m, APKG_STALE,
                      "a program changed files in the old drawer meanwhile; "
                      "close it and run the same command again",
                      m->source);
    if (!code && (ak_path(path, v->next, "") || ak_sync_dir(v->next)))
        code = refuse(m, APKG_IO, "cannot flush the new drawer", v->next);
    if (!code) {
        puts("Paths that changed:");
        for (size_t i = 0; i < v->nlook; i++)
            mv_mentions_in(v, choices, v->look[i], mv_leaf(m->source), 0);
        if (!v->mentions)
            puts("  no start-up file or icon names a moved program");
        code = mv_switch(v);
    }
done:
    free(choices);
    return code;
}
static void mv_done(const mover *v) {
    printf("%s is now managed by this apkg.\n"
           "The old drawer is kept, unchanged: %s\n"
           "To go back: apkg migrate undo %s\n",
           v->m->source, v->old, v->m->source);
    if (v->beside)
        puts("Files ending in .from-0.8 are yours; a file of the package has "
             "their old name now.");
}
/* The canonical path of a root that may be renamed away at the moment. */
static apkg_status mv_root(mover *v, const char *typed) {
    mg *m = v->m;
    char parent[AK_PATH], name[AK_PATH];
    if (!pkg_fs_path_is_link(typed) &&
        !pkg_fs_canonical_dir(typed, m->source, sizeof m->source))
        ;
    else if (snprintf(name, sizeof name, "%s", typed) >= (int)sizeof name ||
             ak_parent(name, parent) ||
             pkg_fs_canonical_dir(parent, name, sizeof name) ||
             ak_path(m->source, name, mv_leaf(typed)))
        return refuse(m, APKG_NOT_FOUND, "no such physical directory", typed);
    if (!*mv_leaf(m->source))
        return refuse(m, APKG_INVALID, "a volume cannot be moved", typed);
    return mv_sibling(v->next, m->source, ".new") ||
                   mv_sibling(v->old, m->source, ".old")
               ? refuse(m, APKG_LIMIT, "path too long", typed)
               : APKG_OK;
}
static apkg_status mv_move(mover *v, const char *typed) {
    mg *m = v->m;
    char digest[65];
    const char *state = "";
    ak_buf env = {0};
    mg_walk seen;
    unsigned long long room = 0, unit = 0;
    apkg_status code = mv_root(v, typed);
    if (code)
        return code;
    if (ak_exists(m->source) == 0 && mv_has(v->old, "db/installed") &&
        mv_has(v->next, ".apkg/state")) {
        if (rename(v->next, m->source))
            return refuse(m, APKG_IO, "the new drawer cannot be put in place",
                          v->next);
        puts("The renaming that was cut off is finished.");
        mv_done(v);
        return APKG_OK;
    }
    if (mv_has(m->source, ".apkg/state") && mv_has(v->old, "db/installed"))
        return refuse(m, APKG_POLICY, "this drawer was moved already",
                      m->source);
    if (ak_exists(v->old))
        return refuse(m, APKG_CONFLICT,
                      "the old drawer would be kept under a name that is "
                      "taken; rename or delete that one first",
                      v->old);
    env.max = 1048576;
    code = registry_read(m);
    if (!code)
        code = environment(m, &env, &state);
    free(env.data);
    m->left_out = mv_quiet;
    m->left_user = v;
    if (!code)
        code = walk(m, m->source, NULL, 1, &seen, digest);
    if (!code && *m->selfupdate)
        code = refuse(m, APKG_RECOVERY_REQUIRED,
                      "self-update state of the classic client lies in the "
                      "root; start that client once to finish or undo it",
                      m->selfupdate);
    if (code)
        return code;
    if (!pkg_fs_free_bytes(m->source, &room, &unit) && room < 3 * seen.bytes)
        printf("Note: %llu MB are free on this volume. The new drawer may need "
               "up to %llu MB beside the old one; if the volume fills up, "
               "nothing in the old drawer is changed.\n",
               room >> 20, (3 * (unsigned long long)seen.bytes >> 20) + 1);
    v->copy.m = m;
    v->copy.buffer = malloc(MG_CHUNK);
    code = v->copy.buffer ? mv_build(v, digest)
                          : refuse(m, APKG_NOMEM, "out of memory", "");
    free(v->copy.buffer);
    if (!code)
        mv_done(v);
    else if (code != APKG_CANCELLED && code != APKG_RECOVERY_REQUIRED)
        fprintf(stderr,
                "%s is unchanged and works as before. What is ready of the new "
                "drawer stays in %s; the same command goes on from there.\n",
                m->source, v->next);
    return code;
}
/* Files of the moved root that its packages do not deliver as they are: what
 * the user would look for after going back. */
static void mv_changed_since(const char *root) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_READ;
    o.root.data = root;
    o.root.size = strlen(root);
    if (!apkg_open(&o, &c, NULL) && !apkg_snapshot_read(c, &s, NULL))
        for (size_t i = 0; i < s->nrows; i++) {
            apkg_verify_summary sum = {0};
            char *report = NULL;
            if (!apkg_client_verify_summary(root, s->rows[i].name.value.data,
                                            NULL, &report, &sum, NULL) &&
                sum.changed + sum.edited + sum.unknown)
                printf("  %s: %" PRIu64 " files of yours\n",
                       s->rows[i].name.value.data,
                       sum.changed + sum.edited + sum.unknown);
            apkg_client_text_free(report);
        }
    apkg_snapshot_free(s);
    apkg_close(c);
}
static apkg_status mv_undo(mover *v, const char *typed) {
    mg *m = v->m;
    char aside[AK_PATH], suffix[24];
    unsigned n = 1;
    apkg_status code = mv_root(v, typed);
    if (code)
        return code;
    if (!mv_has(v->old, "db/installed"))
        return refuse(m, APKG_NOT_FOUND,
                      "there is no drawer of arospkg 0.8 to go back to",
                      v->old);
    if (ak_exists(m->source) == 0) {
        if (mv_has(v->next, ".apkg/state"))
            printf("The new drawer, not put in place yet, stays in %s.\n",
                   v->next);
    } else {
        if (!mv_has(m->source, ".apkg/state") || ak_legacy_db(m->source))
            return refuse(m, APKG_POLICY,
                          "this drawer is not one that was moved", m->source);
        do {
            snprintf(suffix, sizeof suffix, n > 1 ? ".undone-%u" : ".undone",
                     n);
            if (mv_sibling(aside, m->source, suffix))
                return refuse(m, APKG_LIMIT, "path too long", typed);
        } while (ak_exists(aside) && n++ < 100);
        if (rename(m->source, aside))
            return refuse(m, APKG_IO,
                          "the drawer cannot be renamed (is a window or a "
                          "program of it open?); nothing was changed",
                          m->source);
        printf("The drawer of this apkg is kept in %s.\n", aside);
        mv_changed_since(aside);
    }
    if (rename(v->old, m->source))
        return refuse(m, APKG_RECOVERY_REQUIRED,
                      "the drawers are renamed only in part; run the same "
                      "command again to finish",
                      v->old);
    printf("%s is again the drawer of arospkg 0.8, as it was before the move.\n",
           m->source);
    return APKG_OK;
}
/* ---- Taking a classic root over where it is. ---- */
/* What happens when the programs of arospkg 0.8 were updated to these and
 * the drawer they manage is still 0.8's. No program is moved, copied or
 * downloaded: the old registry is set aside inside the root and each
 * package is registered where it lies, without a signature. A later update
 * brings the signed build to the same place (drawer.c).
 *
 * Everything that can be refused is checked before the first change. Then
 *   1. ROOT/.apkg-legacy/takeover is written: a takeover is under way;
 *   2. ROOT/db is renamed to ROOT/.apkg-legacy/db;
 *   3. the root is set up and the packages are registered;
 *   4. the mark of step 1 goes.
 * A run cut off anywhere is finished by the next call. "back" returns to the
 * old registry; it holds what 0.8 knew, so changes made since are not in it. */
#define TK_MARK MG_ARCHIVE "/takeover"
static int tk_registered(const char *root, const char *name) {
    ak_json j = {0};
    int is = mv_descriptor(root, name, &j, NULL) == APKG_OK;
    ak_json_free(&j);
    return is;
}
/* The packages that can be managed, as an adoption set; the others, each
 * with its reason, go to the report. */
static apkg_status tk_rows(mg *m, const char *root, const char *target,
                           const char *registry, ak_buf *rows, size_t *count,
                           ak_buf *report) {
    char path[AK_PATH], **names = NULL, **good;
    size_t n = 0, kept = 0;
    apkg_status code;
    *count = 0;
    if (ak_path(path, root, registry))
        return refuse(m, APKG_LIMIT, "path too long", root);
    code = names_read(path, &names, &n);
    if (code == APKG_NOT_FOUND)
        return APKG_OK; /* the old client never installed anything */
    if (code)
        return refuse(m, code, "cannot list the old registry", path);
    /* The names stay until the end: each package is checked against all. */
    if (!(good = malloc((n + 1) * sizeof *good))) {
        names_free(names, n);
        return refuse(m, APKG_NOMEM, "out of memory", root);
    }
    for (size_t i = 0; i < n && !code; i++) {
        ak_buf one = {0};
        char *tree = NULL, name[AK_PATH];
        ak_identity identity;
        size_t length = strlen(names[i]);
        one.max = AK_MAX;
        if (length < 6 || strcmp(names[i] + length - 5, ".json") ||
            length - 5 >= sizeof name)
            continue;
        snprintf(name, sizeof name, "%.*s", (int)(length - 5), names[i]);
        /* The package manager is not one of its own applications any more:
         * its drawer stays, and it updates itself. */
        if (!strcmp(name, "arospkg"))
            continue;
        m->code = 0;
        *m->why = 0;
        apkg_status can = register_row(m, root, target, registry, 1, names[i],
                                       names, n, &one, NULL);
        free(one.data);
        if (!can) {
            can = ak_path(path, root, name)
                      ? APKG_LIMIT
                      : ak_tree_read(path, AK_MAX / 2, &tree, &identity);
            if (can)
                refuse(m, can,
                       "its drawer holds a name or a kind of file apkg cannot "
                       "keep track of",
                       name);
            free(tree);
        }
        if (can == APKG_NOMEM)
            code = can;
        if (can)
            ak_buf_add(report, "left %s %s\n", name, m->why);
        else
            good[kept++] = names[i];
    }
    m->code = 0;
    *m->why = 0;
    if (!code && kept > 128)
        code = refuse(m, APKG_LIMIT, "more than 128 installed packages", root);
    rows->max = AK_MAX;
    ak_buf_add(rows, "{\"body\":{\"packages\":[");
    /* Dependencies are recorded only between packages that are kept. */
    for (size_t i = 0; i < kept && !code; i++) {
        code = register_row(m, root, target, registry, 1, good[i], good,
                            kept, rows, NULL);
        if (!code)
            ak_buf_add(report, "kept %.*s\n", (int)(strlen(good[i]) - 5),
                       good[i]);
    }
    ak_buf_add(rows, "]},\"format\":\"apkg-json-1\",\"requires\":[],"
                     "\"schema\":\"1\",\"type\":\"adoption-set\"}");
    if (!code && (rows->bad || report->bad))
        code = refuse(m, rows->bad ? rows->bad : report->bad,
                      "the list of installed packages is too large", root);
    *count = kept;
    free(good);
    names_free(names, n);
    return code;
}
/* arospkg 0.8 put a drawer icon beside each application, ROOT/<name>.info.
 * It is no part of the package here. When the drawer goes with a removal,
 * the icon 0.8 made and nobody changed goes to ROOT/.apkg-legacy/icons; when
 * a rollback brings the drawer back, so does this. Neither can fail the
 * operation that has just ended well. */
#define TK_ICONS MG_ARCHIVE "/icons"
void ak_legacy_icon_away(const char *root, const char *name) {
    char record[AK_PATH], leaf[AK_PATH], icon[AK_PATH], drawer[AK_PATH],
        icons[AK_PATH], to[AK_PATH], sha[65];
    unsigned char *raw = NULL, head[64];
    size_t n, hn = 0;
    uint64_t size;
    mj *r = NULL;
    const mj *i;
    const char *state, *digest;
    int k = snprintf(leaf, sizeof leaf, "%s.info", name);
    if (k < 0 || (size_t)k >= sizeof leaf || ak_path(drawer, root, name) ||
        ak_exists(drawer) != 0 || ak_path(icon, root, leaf) ||
        ak_exists(icon) != 1 || ak_path(icons, root, TK_ICONS) ||
        ak_path(to, icons, leaf))
        return;
    k = snprintf(leaf, sizeof leaf, MG_ARCHIVE "/db/installed/%s.json", name);
    if (k < 0 || (size_t)k >= sizeof leaf || ak_path(record, root, leaf))
        return;
    if (ak_read(record, &raw, &n, AK_MAX))
        return;
    if (!mj_parse(raw, n, &r) && (i = mj_get(r, "icon")) &&
        (state = mj_text(mj_get(i, "state"))) && !strcmp(state, "installed") &&
        (digest = mj_text(mj_get(i, "sha256"))) &&
        !ak_stream_hash(icon, &size, sha, head, &hn) && !strcmp(sha, digest)) {
        mkdir(icons, 0700);
        unlink(to);
        if (!rename(icon, to))
            ak_sync_dir(root);
    }
    mj_free(r);
    free(raw);
}
void ak_legacy_icons_back(const char *root) {
    char icons[AK_PATH], from[AK_PATH], to[AK_PATH], drawer[AK_PATH],
        **names = NULL;
    size_t n = 0;
    if (ak_path(icons, root, TK_ICONS) || ak_exists(icons) != 1 ||
        names_read(icons, &names, &n))
        return;
    for (size_t i = 0; i < n; i++) {
        size_t k = strlen(names[i]);
        if (k < 6 || strcmp(names[i] + k - 5, ".info") ||
            ak_path(from, icons, names[i]) || ak_path(to, root, names[i]) ||
            ak_exists(to) != 0)
            continue;
        snprintf(drawer, sizeof drawer, "%.*s", (int)(strlen(to) - 5), to);
        if (ak_exists(drawer) == 1 && !rename(from, to))
            ak_sync_dir(root);
    }
    names_free(names, n);
}
/* ---- The previous version arospkg 0.8 kept. ---- */
/* An upgrade by 0.8 left the record of the version before and its archive
 * (db/previous, cache/previous). After the import they are still there, and
 * a package nobody changed since goes back to that version from them: its
 * files, out of the archive its record names, become objects of the store,
 * and the record is registered as the import registers one. */
static int evidence_is(const ak_json *entry, const unsigned char *raw, size_t n) {
    static const char hex[] = "0123456789abcdef";
    int record = ak_member(entry, ak_member(entry, ak_member(entry, ak_member(entry, 0, "adoption"), "evidence"),
                                            "body"), "record");
    if (record < 0 || entry->tokens[record].end - entry->tokens[record].start != 2 * n + 2)
        return 0;
    const char *at = entry->text + entry->tokens[record].start + 1;
    for (size_t i = 0; i < n; i++)
        if (at[2 * i] != hex[raw[i] >> 4] || at[2 * i + 1] != hex[raw[i] & 15])
            return 0;
    return 1;
}
static mj *record_file(const char *root, const char *folder, const char *name, unsigned char **raw, size_t *n,
                       apkg_status *code) {
    char leaf[AK_PATH], path[AK_PATH];
    mj *record = NULL;
    *code = APKG_NOT_FOUND;
    if (snprintf(leaf, sizeof leaf, MG_ARCHIVE "/db/%s/%s.json", folder, name) >= (int)sizeof leaf ||
        ak_path(path, root, leaf) || ak_exists(path) != 1)
        return NULL;
    if (ak_read(path, raw, n, AK_MAX)) {
        *code = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
        return NULL;
    }
    int parsed = mj_parse(*raw, *n, &record);
    *code = parsed == -2 ? APKG_NOMEM : parsed ? APKG_INVALID : APKG_OK;
    return parsed ? NULL : record;
}
char *(*ak_legacy_describe)(const char *record);
apkg_status ak_legacy_previous(apkg_ctx *c, const apkg_snapshot *s, size_t row, char version[256],
                               char **record, const char **why) {
    const char *name = s->rows[row].name.value.data, *text_, *leaf;
    char archive[AK_PATH] = "", path[AK_PATH], draft[AK_PATH] = "", from[AK_PATH], subdir[AK_PATH] = "", id[33],
         sha[65], want[65], file[300];
    unsigned char *now_raw = NULL, *old_raw = NULL, head[64], random[16];
    size_t now_n = 0, old_n = 0, head_n = 0, nset = 0;
    mj *now = NULL, *old = NULL;
    mg *m = NULL;
    char **set = NULL;
    ak_json entry = {0}, made = {0};
    ak_buf rows = {0}, out = {0};
    ak_blob_batch batch;
    uint64_t size;
    apkg_status code;
    *why = NULL;
    int parsed = ak_json_parse(s->records[row], strlen(s->records[row]), &entry);
    if (parsed)
        return parsed == -2 ? APKG_NOMEM : APKG_INVALID;
    code = APKG_NOT_FOUND;
    if (!ak_entry_unsigned(&entry, 0))
        goto done;
    now = record_file(c->root, "installed", name, &now_raw, &now_n, &code);
    if (!now)
        goto done;
    /* Only the version the import registered, not one that came later. */
    code = APKG_NOT_FOUND;
    if (!evidence_is(&entry, now_raw, now_n) || !(text_ = mj_text(mj_get(mj_get(now, "previous"), "archive"))) ||
        !*text_)
        goto done;
    old = record_file(c->root, "previous", name, &old_raw, &old_n, &code);
    if (!old)
        goto done;
    code = APKG_INVALID;
    if (!mj_text(mj_get(old, "version")) || copy_text(version, 256, mj_text(mj_get(old, "version"))) ||
        !sha_valid(mj_text(mj_get(old, "archive_sha256"))) ||
        (mj_get(old, "subdir") && copy_text(subdir, sizeof subdir, mj_text(mj_get(old, "subdir")))) ||
        (*subdir && !ak_valid_path(subdir))) {
        *why = "the record of the earlier version is damaged";
        goto done;
    }
    strcpy(want, mj_text(mj_get(old, "archive_sha256")));
    /* The archive by the path 0.8 wrote, or by its name in this drawer when
     * the volume has another name now. */
    leaf = strrchr(text_, '/');
    if (!leaf)
        leaf = strrchr(text_, ':');
    leaf = leaf ? leaf + 1 : text_;
    code = APKG_NOT_FOUND;
    if (strlen(leaf) >= 256 || snprintf(path, sizeof path, "cache/previous/%s", leaf) >= (int)sizeof path ||
        ak_path(archive, c->root, path))
        goto done;
    if (ak_exists(archive) != 1) {
        if (strlen(text_) >= sizeof archive || ak_exists(text_) != 1) {
            *why = "the archive of the earlier version is not there any more";
            goto done;
        }
        strcpy(archive, text_);
    }
    code = APKG_OK;
    if (!record)
        goto done;
    apkg_unpack_fn unpack = ak_client_unpacker();
    if (!unpack) {
        code = APKG_UNSUPPORTED;
        *why = "this program cannot read the archive of the earlier version";
        goto done;
    }
    if (ak_stream_hash(archive, &size, sha, head, &head_n) || strcmp(sha, want)) {
        code = APKG_INTEGRITY;
        *why = "the archive of the earlier version does not match its record";
        goto done;
    }
    /* Below a draft's name, which a prune removes when this is cut off. */
    {
        char at[48];
        ak_layout L;
        if (pkg_fs_random(random, sizeof random) || ak_layout_resolve(c->root, &L)) {
            code = APKG_IO;
            goto done;
        }
        ak_tohex(random, sizeof random, id);
        snprintf(at, sizeof at, "prepare.%s", id);
        if (ak_layout_path(&L, at, draft) || mkdir(draft, 0700)) {
            *draft = 0;
            code = APKG_IO;
            goto done;
        }
    }
    char reason[160] = "";
    if (unpack(archive, draft, reason)) {
        code = APKG_INVALID;
        *why = "the archive of the earlier version cannot be unpacked";
        goto done;
    }
    m = calloc(1, sizeof *m);
    set = calloc(s->nrows, sizeof *set);
    code = m && set ? APKG_OK : APKG_NOMEM;
    /* 0.8 wrote it at installation where the archive had none. Its hash is
     * checked with the others below. */
    if (!code && !(*subdir ? ak_path(path, draft, subdir) || ak_path(from, path, "application.json")
                           : ak_path(from, draft, "application.json")) &&
        !ak_exists(from) && ak_legacy_describe) {
        char *text = ak_legacy_describe((const char *)old_raw);
        if (text && ak_write(from, text, strlen(text), 0))
            code = APKG_IO;
        free(text);
    }
    for (; !code && nset < s->nrows; nset++) {
        const char *other = s->rows[nset].name.value.data;
        set[nset] = malloc(strlen(other) + 6);
        if (!set[nset])
            code = APKG_NOMEM;
        else
            sprintf(set[nset], "%s.json", other);
    }
    if (code)
        goto done;
    rows.max = out.max = AK_MAX;
    snprintf(file, sizeof file, "%s.json", name);
    code = register_row(m, c->root, s->target, MG_ARCHIVE "/db/previous", 1, file, set, nset, &rows, NULL);
    if (code) {
        *why = "the record of the earlier version cannot be used";
        goto done;
    }
    if (rows.bad || (parsed = ak_json_parse(rows.data, rows.size, &made))) {
        code = rows.bad ? (apkg_status)rows.bad : parsed == -2 ? APKG_NOMEM : APKG_INVALID;
        goto done;
    }
    int files = ak_member(&made, ak_member(&made, ak_member(&made, 0, "descriptor"), "body"), "files");
    ak_blob_batch_begin(c, &batch);
    for (size_t i = (size_t)files + 1; !code && i < made.tokens[files].next; i = made.tokens[i].next) {
        char inside[AK_PATH];
        int blob = ak_member(&made, (int)i, "blob");
        if (blob < 0)
            continue;
        if (ak_string(&made, blob, sha, sizeof sha) || ak_u64(&made, ak_member(&made, (int)i, "size"), &size) ||
            ak_path_string(&made, ak_member(&made, (int)i, "path"), inside, sizeof inside) ||
            ak_path(path, draft, *subdir ? subdir : inside) || (*subdir && ak_path(from, path, inside)))
            code = APKG_INVALID;
        else
            code = ak_blob_retain(c, sha, size, *subdir ? from : path);
        if (code) {
            static char said[400];
            snprintf(said, sizeof said, "%.300s of the earlier version cannot be taken from its archive (%s)",
                     code == APKG_INVALID ? "a file" : inside,
                     code == APKG_IO ? strerror(errno) : "it does not match its record");
            *why = said;
        }
    }
    code = ak_blob_batch_end(c, code);
    if (code) {
        if (!*why)
            *why = "the files of the earlier version could not be stored";
        goto done;
    }
    {
        int adoption = ak_member(&entry, 0, "adoption");
        char *preserve = ak_slice(&entry, ak_member(&entry, adoption, "preserve")),
             *unowned = ak_slice(&entry, ak_member(&entry, adoption, "unowned")),
             *because = ak_slice(&entry, ak_member(&entry, 0, "reason")),
             *evidence = ak_slice(&made, ak_member(&made, 0, "evidence")),
             *descriptor = ak_slice(&made, ak_member(&made, 0, "descriptor"));
        if (!preserve || !unowned || !because || !evidence || !descriptor)
            code = APKG_NOMEM;
        else
            ak_buf_add(&out, "{\"adoption\":{\"evidence\":%s,\"preserve\":%s,\"unowned\":%s},\"descriptor\":%s,"
                             "\"reason\":%s,\"signature\":null}", evidence, preserve, unowned, descriptor, because);
        free(preserve);
        free(unowned);
        free(because);
        free(evidence);
        free(descriptor);
        if (!code)
            code = (apkg_status)out.bad;
    }
    if (!code) {
        *record = out.data;
        out.data = NULL;
    }
done:
    if (*draft)
        (void)ak_remove_tree(draft);
    for (size_t i = 0; set && i < nset; i++)
        free(set[i]);
    free(set);
    free(m);
    free(rows.data);
    free(out.data);
    free(now_raw);
    free(old_raw);
    mj_free(now);
    mj_free(old);
    ak_json_free(&entry);
    ak_json_free(&made);
    return code;
}
static apkg_status tk_register(mg *m, const char *root, const ak_buf *rows,
                               const apkg_observer *observer, apkg_error **e) {
    char manifest[AK_PATH];
    apkg_result *r = NULL;
    apkg_status code;
    if (ak_path(manifest, root, MG_ARCHIVE "/adoption-set.json"))
        return refuse(m, APKG_LIMIT, "path too long", root);
    unlink(manifest); /* of a run that was cut off */
    if (ak_write(manifest, rows->data, rows->size, 0))
        return refuse(m, APKG_IO, "cannot write", manifest);
    code = apkg_client_apply(APKG_CLIENT_ADOPT_SET, root, manifest, NULL,
                             mv_yes, NULL, observer, &r, e);
    apkg_result_free(r);
    unlink(manifest);
    return code;
}
/* arospkg 0.8, started once more after a takeover, makes itself an empty
 * registry. One that names no package and holds no work under way is set
 * aside. 1 done, 0 it holds something, -1 it could not be moved. */
static int tk_empty_away(const char *root) {
    char path[AK_PATH], leaf[64], db[AK_PATH];
    if (ak_legacy_db(root) || ak_path(path, root, "db/lock.owner") || ak_exists(path))
        return 0;
    if (ak_path(db, root, "db"))
        return -1;
    for (unsigned i = 1; i < 1000; i++) {
        snprintf(leaf, sizeof leaf, MG_ARCHIVE "/empty-db-%u", i);
        if (ak_path(path, root, leaf))
            return -1;
        if (!ak_exists(path))
            return rename(db, path) || ak_sync_dir(root) ? -1 : 1;
    }
    return -1;
}
static apkg_status tk_back(mg *m, const char *typed, int quiet);
static apkg_status takeover(mg *m, const char *root, const char *target,
                            const apkg_observer *observer, char **text,
                            apkg_error **e) {
    char mark[AK_PATH], db[AK_PATH], archive[AK_PATH], old[AK_PATH], own[64];
    ak_buf rows = {0}, report = {0};
    size_t count = 0;
    apkg_status code = APKG_OK;
    apkg_result *r = NULL;
    report.max = 1048576;
    ak_buf_add(&report, "%s", "");
    if (ak_path(mark, root, TK_MARK) || ak_path(db, root, "db") ||
        ak_path(archive, root, MG_ARCHIVE) ||
        ak_path(old, root, MG_ARCHIVE "/db"))
        return refuse(m, APKG_LIMIT, "path too long", root);
    int begun = ak_exists(mark) == 1, moved = ak_exists(old) == 1, made = 0;
    if (moved && ak_exists(db) == 1 && tk_empty_away(root) < 0)
        return refuse(m, APKG_IO, "cannot set aside", db);
    if (!begun && ak_exists(db) != 1)
        goto done; /* nothing of 0.8 here */
    if (!target) {
        ak_running_target(own);
        target = own;
    }
    if (!moved) {
        strcpy(m->source, root);
        code = registry_quiet(m, 1);
        if (!code)
            code = tk_rows(m, root, target, "db/installed", &rows, &count,
                           &report);
        if (code)
            goto done;
        if (ak_exists(archive) != 1 && mkdir(archive, 0700)) {
            code = refuse(m, APKG_IO, "cannot create", archive);
            goto done;
        }
        if (!begun && ak_write(mark, "1\n", 2, 0)) {
            code = refuse(m, APKG_IO, "cannot write", mark);
            goto done;
        }
        if (ak_sync_dir(archive) || rename(db, old)) {
            unlink(mark);
            rmdir(archive);
            code = refuse(m, APKG_IO,
                          "the old registry cannot be set aside; nothing was "
                          "changed",
                          db);
            goto done;
        }
        if (ak_sync_dir(root)) {
            code = refuse(m, APKG_IO, "cannot flush", root);
            goto done;
        }
    } else {
        if (ak_exists(db)) {
            code = refuse(m, APKG_CONFLICT,
                          "this drawer was taken over before, and has a new "
                          "registry of arospkg 0.8 again; one of the two has "
                          "to go",
                          db);
            goto done;
        }
        {
            /* The journal of an unfinished set-up is beside the root, not in it:
             * asked for whether the root has .apkg already or not. First of all,
             * because it may still hold a program's drawer. */
            code = apkg_client_apply(APKG_CLIENT_RECOVER, root, "", NULL, mv_yes,
                                     NULL, observer, &r, e);
            apkg_result_free(r);
            if (code && code != APKG_NOT_FOUND)
                goto done;
            if (code && e) {
                apkg_error_free(*e);
                *e = NULL;
            }
        }
        code = tk_rows(m, root, target, MG_ARCHIVE "/db/installed", &rows,
                       &count, &report);
        if (code)
            goto done;
    }
    if (ak_fault(60)) {
        code = refuse(m, APKG_IO, "stopped by a test", root);
        goto done;
    }
    if (!mv_has(root, ".apkg/state")) {
        code = ak_root_setup(root, target, ak_packages_policy,
                             strlen(ak_packages_policy), mv_yes, NULL,
                             observer, e);
        made = 1;
        if (code)
            goto refused;
    }
    code = APKG_OK;
    if (count) {
        /* All of them are registered by one change, or none. */
        ak_json j = {0};
        char name[256];
        int parsed = ak_json_parse(rows.data, rows.size, &j), first;
        if (parsed) {
            code = refuse(m, APKG_INVALID, "the list is not valid", root);
            goto done;
        }
        first = ak_member(&j, ak_member(&j, 0, "body"), "packages") + 1;
        int body = ak_member(&j, ak_member(&j, first, "descriptor"), "body");
        if (ak_string(&j, ak_member(&j, body, "name"), name, sizeof name))
            *name = 0;
        ak_json_free(&j);
        if (!tk_registered(root, name))
            code = tk_register(m, root, &rows, observer, e);
    }
    if (code)
        goto refused;
    /* AROS Packages is added next, by apkg_client_packages_setup. Without a
     * network that waits for a later start; this says that it is owed. */
    if (!code && !ak_path(old, root, AK_SOURCE_DUE) && ak_exists(old) != 1)
        ak_write(old, "1\n", 2, 0);
    if (!code && unlink(mark))
        code = refuse(m, APKG_IO, "cannot remove", mark);
    goto done;
refused:
    /* Nothing of the refused change is pending: 0.8 gets its registry back
     * and goes on. When that fails the mark stays, and the next call finishes
     * the takeover. */
    if (code != APKG_RECOVERY_REQUIRED) {
        char state[AK_PATH], why[sizeof m->why];
        apkg_status first = m->code;
        if (made && !ak_path(state, root, ".apkg/state")) {
            unlink(state);
            if (!ak_path(state, root, ".apkg"))
                rmdir(state);
        }
        memcpy(why, m->why, sizeof why);
        (void)tk_back(m, root, 1);
        memcpy(m->why, why, sizeof why);
        m->code = first;
    }
done:
    free(rows.data);
    if (!code)
        *text = report.data;
    else
        free(report.data);
    return code;
}
apkg_status apkg_client_takeover(const char *root, const char *target,
                                 const apkg_observer *observer, char **text,
                                 apkg_error **e) {
    char physical[AK_PATH];
    ak_identity identity;
    mg *m;
    apkg_status code;
    if (e)
        *e = NULL;
    if (!root || !text)
        return APKG_INVALID;
    *text = NULL;
    if (ak_resolve(root, physical, &identity) || !is_directory(physical))
        return (*text = ak_copy("", 0)) ? APKG_OK : APKG_NOMEM;
    if (!(m = calloc(1, sizeof *m)))
        return APKG_NOMEM;
    code = takeover(m, physical, target, observer, text, e);
    if (code && *m->why && !(e && *e))
        ak_fail(e, code, m->why, root);
    free(m);
    return code;
}
/* A JSON value as it was read, with whatever was changed in it since. */
static void mj_put_text(ak_buf *b, const char *s) {
    ak_buf_add(b, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            ak_buf_add(b, "\\%c", c);
        else if (c < 32)
            ak_buf_add(b, "\\u%04x", c);
        else
            ak_buf_add(b, "%c", c);
    }
    ak_buf_add(b, "\"");
}
static void mj_write(ak_buf *b, const mj *v) {
    if (v->type == '{' || v->type == '[') {
        ak_buf_add(b, "%c", v->type);
        for (const mj *c = v->child; c; c = c->next) {
            ak_buf_add(b, c == v->child ? "\n" : ",\n");
            if (v->type == '{') {
                mj_put_text(b, c->key);
                ak_buf_add(b, ":");
            }
            mj_write(b, c);
        }
        ak_buf_add(b, "%c", v->type == '{' ? '}' : ']');
    } else if (v->type == '"')
        mj_put_text(b, v->text);
    else if (v->type == '0')
        ak_buf_add(b, "%s", v->text);
    else
        ak_buf_add(b, "%s", v->type == 't' ? "true" : v->type == 'f' ? "false" : "null");
}
static int mj_set(const mj *object, const char *key, const char *text) {
    mj *v = (mj *)mj_get(object, key);
    char *copy;
    if (!v || (v->type != '"' && v->type != '0') || !(copy = ak_copy(text, strlen(text))))
        return -1;
    free(v->text);
    v->text = copy;
    return 0;
}
/* The package manager updates itself in its drawer while the registry of 0.8
 * is set aside, and that registry still names the version of the takeover.
 * Before it is used again its record gets the version in the drawer and the
 * checksums of the four files such an update replaces. Everything else in
 * it, and a record that already names that version, stays as it is. */
static apkg_status tk_own_record(mg *m, const char *root, const char *old) {
    static const char *const files[] = {"apkg", "PkgManager", "BUILD.txt", "application.json"};
    char record[AK_PATH], next[AK_PATH], drawer[AK_PATH], path[AK_PATH], sha[65], size_text[32];
    unsigned char *raw = NULL, *app = NULL, head[64];
    size_t n = 0, an = 0, hn;
    uint64_t size;
    mj *r = NULL, *a = NULL;
    const mj *list;
    const char *was, *is, *name;
    ak_buf b = {0};
    apkg_status code = APKG_OK;
    b.max = AK_MAX;
    if (ak_path(record, old, "installed/arospkg.json") || ak_path(next, old, "installed/arospkg.new") ||
        ak_path(drawer, root, "arospkg") || ak_path(path, drawer, "application.json"))
        return refuse(m, APKG_LIMIT, "path too long", root);
    if (ak_exists(record) != 1 || ak_exists(path) != 1)
        return APKG_OK;
    if (ak_read(record, &raw, &n, AK_MAX) || mj_parse(raw, n, &r) || ak_read(path, &app, &an, AK_MAX) ||
        mj_parse(app, an, &a) || !(was = mj_text(mj_get(r, "version"))) || !(is = mj_text(mj_get(a, "version"))) ||
        !*is || !strcmp(was, is))
        goto out; /* nothing to be said about it: it stays what it was */
    list = mj_get(r, "contents");
    for (const mj *f = list ? list->child : NULL; f && !code; f = f->next) {
        int ours = 0;
        name = mj_text(mj_get(f, "path"));
        for (int i = 0; name && i < 4; i++)
            ours |= !strcmp(name, files[i]);
        if (!ours || ak_path(path, drawer, name) || ak_exists(path) != 1)
            continue;
        if (ak_stream_hash(path, &size, sha, head, &hn))
            code = refuse(m, APKG_IO, "cannot read; nothing was changed", path);
        snprintf(size_text, sizeof size_text, "%" PRIu64, size);
        if (!code && (mj_set(f, "sha256", sha) || mj_set(f, "size", size_text)))
            code = refuse(m, APKG_INVALID, "the record of arospkg cannot be brought up to date; nothing was changed", record);
    }
    if (!code && (mj_set(r, "version", is) || (mj_get(r, "revision") && mj_set(r, "revision", "0"))))
        code = refuse(m, APKG_INVALID, "the record of arospkg cannot be brought up to date; nothing was changed", record);
    if (!code) {
        mj_write(&b, r);
        ak_buf_add(&b, "\n");
        unlink(next); /* of a run that was cut off */
        if (b.bad || ak_write(next, b.data, b.size, 0) || rename(next, record))
            code = refuse(m, APKG_IO, "cannot write; nothing was changed", record);
    }
out:
    free(b.data);
    mj_free(r);
    mj_free(a);
    free(raw);
    free(app);
    return code;
}
/* What 0.8 will not know, or know wrongly: its records are those of the
 * import, the drawers are of today. One line for each application. */
static int record_files_there(const char *root, const char *name, const mj *record) {
    const mj *list = mj_get(record, "contents");
    char drawer[AK_PATH], path[AK_PATH];
    if (ak_path(drawer, root, name))
        return 0;
    for (const mj *f = list ? list->child : NULL; f; f = f->next) {
        const char *file = mj_text(mj_get(f, "path"));
        if (file && !ak_path(path, drawer, file) && ak_exists(path) == 1)
            return 1;
    }
    return 0;
}
static apkg_status tk_differences(mg *m, const char *root, ak_buf *b, size_t *count) {
    apkg_open_options config = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    char path[AK_PATH], **names = NULL;
    size_t n = 0;
    apkg_status code;
    *count = 0;
    if (ak_path(path, root, ".apkg/state") || ak_exists(path) != 1)
        return APKG_OK; /* a takeover that did not get so far */
    config.contract_version = APKG_CONTRACT_VERSION;
    config.struct_size = sizeof config;
    config.root.data = root;
    config.root.size = strlen(root);
    config.mode = APKG_READ;
    code = apkg_open(&config, &c, NULL);
    if (!code)
        code = apkg_snapshot_read(c, &s, NULL);
    if (code) {
        apkg_close(c);
        return refuse(m, code, "the list of installed applications cannot be read", root);
    }
    if (ak_path(path, root, MG_ARCHIVE "/db/installed"))
        code = APKG_LIMIT;
    else
        code = names_read(path, &names, &n);
    if (code == APKG_NOT_FOUND)
        code = APKG_OK;
    for (size_t i = 0; i < s->nrows && !code; i++) {
        const char *name = s->rows[i].name.value.data;
        unsigned char *raw = NULL;
        size_t size = 0;
        mj *record = record_file(root, "installed", name, &raw, &size, &code);
        ak_json entry = {0};
        if (code == APKG_NOT_FOUND) {
            ak_buf_add(b, "  %s was installed since. arospkg 0.8 will not know it; its files stay.\n"
                          "      To avoid that, remove it first: apkg remove %s\n", name, name);
            ++*count;
            code = APKG_OK;
        } else if (!code && ak_json_parse(s->records[i], strlen(s->records[i]), &entry)) {
            code = errno == ENOMEM ? APKG_NOMEM : APKG_INVALID;
        } else if (!code && (!ak_entry_unsigned(&entry, 0) || !evidence_is(&entry, raw, size))) {
            const char *was = mj_text(mj_get(record, "version"));
            char is[256];
            if (ak_string(&entry, ak_member(&entry, ak_member(&entry, ak_member(&entry, 0, "descriptor"), "body"),
                                            "version"), is, sizeof is))
                *is = 0;
            ak_buf_add(b, "  %s is %s now. arospkg 0.8 will list %s and see changed files.\n"
                          "      To avoid that, go back first: apkg rollback %s\n", name, is, was ? was : "?", name);
            ++*count;
        }
        ak_json_free(&entry);
        mj_free(record);
        free(raw);
    }
    for (size_t i = 0; i < n && !code; i++) {
        size_t length = strlen(names[i]), k = 0;
        char name[256];
        if (length < 6 || length - 5 >= sizeof name || strcmp(names[i] + length - 5, ".json"))
            continue;
        snprintf(name, sizeof name, "%.*s", (int)(length - 5), names[i]);
        while (k < s->nrows && strcmp(s->rows[k].name.value.data, name))
            k++;
        if (k < s->nrows || !strcmp(name, "arospkg"))
            continue;
        unsigned char *raw = NULL;
        size_t size = 0;
        mj *record = record_file(root, "installed", name, &raw, &size, &code);
        /* One the import left alone has its files; so has 0.8 then. */
        if (!code && !record_files_there(root, name, record)) {
            ak_buf_add(b, "  %s was removed since. arospkg 0.8 will still list it; remove it there too.\n", name);
            ++*count;
        }
        mj_free(record);
        free(raw);
    }
    names_free(names, n);
    apkg_snapshot_free(s);
    apkg_close(c);
    if (!code && b->bad)
        code = (apkg_status)b->bad;
    return code ? refuse(m, code, "the changes since the import cannot be listed", root) : APKG_OK;
}
/* The registry of 0.8 back in its place; this engine's state goes aside. */
static apkg_status tk_back(mg *m, const char *typed, int quiet) {
    char root[AK_PATH], db[AK_PATH], old[AK_PATH], state[AK_PATH],
        aside[AK_PATH], mark[AK_PATH];
    ak_identity identity;
    if (ak_resolve(typed, root, &identity) || ak_path(db, root, "db") ||
        ak_path(old, root, MG_ARCHIVE "/db") || ak_path(state, root, ".apkg") ||
        ak_path(mark, root, TK_MARK))
        return refuse(m, APKG_LIMIT, "path too long", typed);
    if (ak_exists(old) == 1 && ak_exists(db) == 1 && tk_empty_away(root) < 0)
        return refuse(m, APKG_IO, "cannot set aside", db);
    if (ak_exists(old) != 1 || ak_exists(db))
        return refuse(m, APKG_NOT_FOUND,
                      "this drawer holds no registry of arospkg 0.8 set aside "
                      "by a takeover",
                      root);
    apkg_status code = APKG_OK;
    if (!quiet) {
        ak_buf said = {0};
        size_t count = 0;
        said.max = 1048576;
        code = tk_differences(m, root, &said, &count);
        if (code && m->agreed) {
            /* A state that cannot be read is a reason to go back. */
            printf("note: %s\n", m->why);
            m->code = code = APKG_OK;
            *m->why = 0;
        }
        if (!code && count) {
            printf("Changed since the import from arospkg 0.8:\n%s", said.data);
            if (!m->agreed)
                code = refuse(m, APKG_CANCELLED,
                              "nothing was changed yet; to go back to arospkg 0.8 all the same, add --yes", "");
        }
        free(said.data);
    }
    if (!code)
        code = tk_own_record(m, root, old);
    if (code)
        return code;
    for (unsigned i = 1; ak_exists(state) == 1; i++) {
        char leaf[64];
        snprintf(leaf, sizeof leaf, MG_ARCHIVE "/apkg-%u", i);
        if (i > 99 || ak_path(aside, root, leaf))
            return refuse(m, APKG_LIMIT, "too many kept states", root);
        if (!ak_exists(aside) && rename(state, aside))
            return refuse(m, APKG_IO, "cannot set aside; nothing was changed",
                          state);
    }
    if (rename(old, db))
        return refuse(m, APKG_RECOVERY_REQUIRED,
                      "the registry is back only in part; run the same "
                      "command again",
                      old);
    unlink(mark);
    ak_sync_dir(root);
    if (quiet)
        return APKG_OK;
    printf("%s is again managed by arospkg 0.8, with the packages it knew "
           "before the takeover.\n"
           "Changes made since then are in the drawers, not in its records.\n",
           root);
    return APKG_OK;
}
int ak_migrate_main(int argc, char **argv) {
    static const char usage[] =
        "Usage: apkg migrate move ROOT --policy FILE [--target T] [--address URL] [--yes]\n"
        "       apkg migrate undo ROOT\n"
        "       apkg migrate takeover ROOT [--target T]\n"
        "       apkg migrate back ROOT [--yes]\n"
        "       apkg migrate check ROOT [--json]\n"
        "       apkg migrate copy ROOT NEW-DRAWER --quiescent [--json]\n"
        "move turns a drawer of arospkg 0.8 into one of this apkg: it builds "
        "ROOT.new, with your files, and\nthen exchanges the two; the old drawer "
        "stays, unchanged, as ROOT.old. undo exchanges them back.\n"
        "takeover goes on managing a drawer of arospkg 0.8 where it is: no "
        "program is moved or downloaded. PkgManager\nand the first change in a "
        "Shell offer it. back returns the drawer to arospkg 0.8; when applications were installed, "
        "updated or removed since,\nit lists them and asks for --yes.\n"
        "check and copy accept --legacy-envarc DRAWER and --legacy-env DRAWER: copies of "
        "ENVARC:arospkg and ENV:arospkg\n(on AROS the drawers themselves are "
        "read when no copy is named).\n"
        "check reads a root of the classic client and changes nothing. copy "
        "makes a checked copy in a new\ndrawer and sets the classic registry "
        "aside inside the copy; the original is only read.\n--quiescent states "
        "that no classic client runs during the copy.\n";
    const char *words[3] = {NULL, NULL, NULL};
    int nwords = 0, copy, moving, bad = 0;
    if (argc >= 3 && !strcmp(argv[1], "takeover") &&
        (argc == 3 || (argc == 5 && !strcmp(argv[3], "--target")))) {
        char *report = NULL;
        apkg_error *e = NULL;
        apkg_status done = apkg_client_takeover(
            argv[2], argc == 5 ? argv[4] : NULL, NULL, &report, &e);
        if (done) {
            const apkg_error_view *view = e ? apkg_error_get(e) : NULL;
            fprintf(stderr, "takeover refused: %.*s (status %d)\n",
                    view ? (int)view->message.size : 0,
                    view && view->message.data ? view->message.data : "",
                    (int)done);
        } else
            printf("%s", *report ? report : "Nothing to take over.\n");
        apkg_error_free(e);
        apkg_client_text_free(report);
        return (int)done;
    }
    mover *v;
    mg *m;
    apkg_status code;
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        fputs(usage, stdout);
        return APKG_OK;
    }
    m = calloc(1, sizeof *m);
    v = calloc(1, sizeof *v);
    if (!m || !v) {
        free(m);
        free(v);
        return APKG_NOMEM;
    }
    v->m = m;
#ifdef __AROS__
    v->look[v->nlook++] = "S:";
    v->look[v->nlook++] = "SYS:WBStartup";
    v->look[v->nlook++] = "ENVARC:";
#endif
    moving = argc > 1 && (!strcmp(argv[1], "move") || !strcmp(argv[1], "undo"));
    for (int i = 1; i < argc; i++) {
        if (moving && !strcmp(argv[i], "--yes"))
            v->yes = 1;
        else if (argc > 1 && !strcmp(argv[1], "back") && !strcmp(argv[i], "--yes"))
            m->agreed = 1;
        else if (moving && !strcmp(argv[i], "--policy") && i + 1 < argc)
            v->policy = argv[++i];
        else if (moving && !strcmp(argv[i], "--target") && i + 1 < argc)
            v->target = argv[++i];
        else if (moving && !strcmp(argv[i], "--address") && i + 1 < argc)
            v->address = argv[++i];
        else if (moving && !strcmp(argv[i], "--look-in") && i + 1 < argc &&
                 v->nlook < sizeof v->look / sizeof *v->look)
            v->look[v->nlook++] = argv[++i];
        else if (!strcmp(argv[i], "--json"))
            m->json = 1;
        else if (!strcmp(argv[i], "--quiescent"))
            m->quiescent = 1;
        else if (!strcmp(argv[i], "--legacy-envarc") && i + 1 < argc)
            m->envarc = argv[++i];
        else if (!strcmp(argv[i], "--legacy-env") && i + 1 < argc)
            m->env = argv[++i];
        else if (argv[i][0] == '-' || nwords == 3)
            bad = 1;
        else
            words[nwords++] = argv[i];
    }
    if (!bad && nwords == 2 && !strcmp(words[0], "back")) {
        code = tk_back(m, words[1], 0);
        if (code)
            fprintf(stderr, "refused: %s\n", m->why);
        free(v);
        free(m);
        return (int)code;
    }
    copy = nwords && !strcmp(words[0], "copy");
    if (bad || !nwords || (!copy && !moving && strcmp(words[0], "check")) ||
        nwords != (copy ? 3 : 2) || (!copy && m->quiescent) ||
        (moving && m->json) ||
        (moving && !strcmp(words[0], "move") && !v->policy)) {
        fputs(usage, stderr);
        free(v);
        free(m);
        return APKG_INVALID;
    }
    if (moving)
        code = !strcmp(words[0], "move") ? mv_move(v, words[1])
                                         : mv_undo(v, words[1]);
    else if (copy && !m->quiescent)
        code = refuse(m, APKG_POLICY,
                      "copy needs --quiescent: no classic client (apkg, "
                      "PkgManager) may run while the root is copied",
                      "");
    else
        code = run(m, words[1], copy ? words[2] : NULL);
    if (code && code != APKG_CANCELLED)
        fprintf(stderr, "migration refused: %s\n",
                *m->why ? m->why : "internal error");
    for (size_t i = 0; i < m->count; i++)
        package_free(&m->packages[i]);
    free(m->packages);
    apkg_client_text_free(v->offered);
    free(v);
    free(m);
    return (int)code;
}
