/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 *
 * Where applications go (apkg_client.h, "Places"). A place is a drawer with
 * applications of its own: a root like any other, with the trust and the
 * sources of the main one, so upgrade, verify, rollback and removal are what
 * they are everywhere. What is here is which drawer a new application goes
 * to, and which drawers belong to a main one.
 *
 * Two texts, both of lines with tab-separated fields:
 *   the user's rules (ENVARC:arospkg/places): "app NAME PATH",
 *     "category NAME PATH", "default - PATH";
 *   MAIN/.apkg-places: "PATH NAME NAME ...", the places in use and what is in
 *     each, so that an application on a volume that is away is known by name
 *     to everyone who uses the main drawer, whatever their rules are. */
#include "internal.h"
#include "apkg_client.h"
#include "pkg_fs.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __AROS__
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#endif

#define PLACES ".apkg-places"
#define PLACES_MAX (256u * 1024u)
#define RULES_HEAD "# Where apkg and PkgManager install applications. Change it with: apkg place\n"

static int rules_path(char out[AK_PATH]) {
#ifdef __AROS__
    strcpy(out, "ENVARC:arospkg/places");
    return 0;
#else
    /* Hosts have no user of AROS: the test suite names its own file. */
    const char *p = getenv("APKG_TEST_PLACES");
    if (!p || !*p || strlen(p) >= AK_PATH)
        return -1;
    strcpy(out, p);
    return 0;
#endif
}
/* The text of a file; "" when there is none. NULL: it cannot be read. */
static char *text_of(const char *path) {
    unsigned char *raw = NULL;
    size_t n = 0;
    errno = 0;
    if (pkg_fs_read(path, &raw, &n))
        return ak_exists(path) == 0 ? ak_copy("", 0) : NULL;
    char *text = n < PLACES_MAX && !memchr(raw, 0, n) ? ak_copy((char *)raw, n) : NULL;
    free(raw);
    return text;
}
/* A whole text in place of the old one, or the old one. */
static apkg_status replace_text(const char *path, const char *text, apkg_error **e) {
    return pkg_fs_write_atomic(path, text, strlen(text)) ? ak_fail(e, APKG_IO, "the list of locations cannot be written", path)
                                                         : APKG_OK;
}
/* The next line of *at as up to `max` fields; 0 at the end. The text is cut. */
static int fields(char **at, char **f, int max) {
    while (**at) {
        char *line = *at, *end = strchr(line, '\n');
        int n = 0;
        *at = end ? end + 1 : line + strlen(line);
        if (end)
            *end = 0;
        if (*line == '#' || !*line)
            continue;
        while (n < max) {
            f[n++] = line;
            if (!(line = strchr(line, '\t')))
                break;
            *line++ = 0;
        }
        return n;
    }
    return 0;
}

/* ---- paths ---------------------------------------------------------------- */

static int absolute(const char *p) {
#ifdef __AROS__
    const char *colon = strchr(p, ':');
    return colon && colon != p;
#else
    return *p == '/';
#endif
}
/* As the user wrote it, without the slashes at the end. */
static apkg_status tidy(const char *path, char out[AK_PATH], apkg_error **e) {
    size_t n = path ? strlen(path) : 0;
    if (!n || n >= 900 || !absolute(path))
        return ak_fail(e, APKG_INVALID, "give the full path of the location, for example Work:Programs", path ? path : "");
    for (const char *p = path; *p; p++)
        if ((unsigned char)*p < 32 || *p == '"' || *p == '\\')
            return ak_fail(e, APKG_INVALID, "a location cannot contain \\, \" or a control character", path);
    strcpy(out, path);
    while (n > 1 && out[n - 1] == '/')
        out[--n] = 0;
    return APKG_OK;
}
/* 1: the same drawer, by its identity when both are there. */
static int same_drawer(const char *a, const char *b) {
    char one[AK_PATH], two[AK_PATH];
    if (!pkg_fs_canonical_dir(a, one, sizeof one) && !pkg_fs_canonical_dir(b, two, sizeof two))
        return !ak_fold_compare(one, two);
    return !ak_fold_compare(a, b);
}
/* 1: `inner` lies below `outer`. */
static int below(const char *inner, const char *outer) {
    char one[AK_PATH], two[AK_PATH];
    if (pkg_fs_canonical_dir(outer, two, sizeof two))
        snprintf(two, sizeof two, "%s", outer);
    if (pkg_fs_canonical_dir(inner, one, sizeof one)) {
        /* Not there yet: its parent, when that is. */
        const char *slash = strrchr(inner, '/'), *colon = strrchr(inner, ':');
        const char *cut = slash > colon ? slash : colon ? colon + 1 : NULL;
        char dir[AK_PATH], top[AK_PATH];
        snprintf(one, sizeof one, "%s", inner);
        if (cut && cut > inner) {
            snprintf(dir, sizeof dir, "%.*s", (int)(cut - inner), inner);
            if (!pkg_fs_canonical_dir(dir, top, sizeof top) &&
                strlen(top) + strlen(cut) + 2 < sizeof one)
                snprintf(one, sizeof one, "%s%s%s", top, *cut == '/' || (*top && top[strlen(top) - 1] == ':') ? "" : "/", cut);
        }
    }
    size_t n = strlen(two);
    return n && strlen(one) > n && !ak_fold_ncompare(one, two, n) && (two[n - 1] == ':' || two[n - 1] == '/' || one[n] == '/');
}
/* Whether what `path` lies on is there. A volume that is not mounted must
 * neither ask for a disk nor be made up as a drawer of that name. */
static int volume_there(const char *path) {
#ifdef __AROS__
    char volume[AK_PATH];
    const char *colon = strchr(path, ':');
    struct Process *me = (struct Process *)FindTask(NULL);
    snprintf(volume, sizeof volume, "%.*s", (int)(colon - path) + 1, path);
    APTR asks = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    BPTR lock = Lock((CONST_STRPTR)volume, SHARED_LOCK);
    me->pr_WindowPtr = asks;
    if (lock)
        UnLock(lock);
    return lock != BNULL;
#else
    /* Hosts have no volumes: the drawer above, or for the tests the drawer
     * directly in APKG_TEST_VOLUMES. */
    char parent[AK_PATH];
    const char *volumes = getenv("APKG_TEST_VOLUMES");
    size_t n = volumes ? strlen(volumes) : 0;
    snprintf(parent, sizeof parent, "%s", path);
    if (n && !strncmp(path, volumes, n) && path[n] == '/') {
        parent[n + 1 + strcspn(path + n + 1, "/")] = 0;
        return ak_exists(parent) == 1;
    }
    char *slash = strrchr(parent, '/');
    if (slash == parent)
        slash++;
    *slash = 0;
    return ak_exists(parent) == 1;
#endif
}
/* The drawer and those above it. */
static int make_drawers(const char *path) {
    char at[AK_PATH];
    snprintf(at, sizeof at, "%s", path);
    for (char *p = at + 1; ; p++) {
        if (*p && *p != '/')
            continue;
        char was = *p;
        *p = 0;
        if (p[-1] != ':' && ak_exists(at) == 0 && mkdir(at, 0777) && errno != EEXIST)
            return -1;
        if (!(*p = was))
            return 0;
    }
}

/* ---- the user's rules ----------------------------------------------------- */

apkg_status apkg_client_place_rules(char **text, apkg_error **e) {
    char path[AK_PATH], *f[3];
    ak_buf b = {0};
    b.max = PLACES_MAX;
    if (e)
        *e = NULL;
    if (!text)
        return APKG_INVALID;
    *text = NULL;
    ak_buf_add(&b, "%s", "");
    if (!rules_path(path)) {
        char *all = text_of(path);
        if (!all) {
            free(b.data);
            return ak_fail(e, APKG_IO, "your location rules cannot be read", path);
        }
        for (char *at = all; fields(&at, f, 3) == 3;)
            ak_buf_add(&b, "%s\t%s\t%s\n", f[0], f[1], f[2]);
        free(all);
    }
    if (b.bad) {
        free(b.data);
        return (apkg_status)b.bad;
    }
    *text = b.data;
    return APKG_OK;
}
apkg_status apkg_client_place_rule(const char *kind, const char *name, const char *place, apkg_error **e) {
    char path[AK_PATH], tidied[AK_PATH] = "", *rules = NULL, *f[3], id[201];
    ak_buf b = {0};
    int found = 0;
    b.max = PLACES_MAX;
    if (e)
        *e = NULL;
    if (!kind || (strcmp(kind, "app") && strcmp(kind, "category") && strcmp(kind, "default")))
        return APKG_INVALID;
    if (!strcmp(kind, "default"))
        name = "-";
    /* An application's name is in lower case, however it was typed. */
    if (name && !strcmp(kind, "app") && strlen(name) < sizeof id) {
        size_t i = 0;
        for (; name[i]; i++)
            id[i] = (char)tolower((unsigned char)name[i]);
        id[i] = 0;
        name = id;
    }
    if (!name || !*name || strlen(name) > 200 || strpbrk(name, "\t\n\r") ||
        (!strcmp(kind, "app") && !ak_valid_name(name)))
        return ak_fail(e, APKG_INVALID, "that is not a valid application or category name", name ? name : "");
    apkg_status code = place ? tidy(place, tidied, e) : APKG_OK;
    if (code)
        return code;
    if (rules_path(path))
        return ak_fail(e, APKG_UNSUPPORTED, "location rules are available on AROS only", "");
    if ((code = apkg_client_place_rules(&rules, e)))
        return code;
    ak_buf_add(&b, "%s", RULES_HEAD);
    for (char *at = rules; fields(&at, f, 3) == 3;)
        if (!strcmp(f[0], kind) && !strcasecmp(f[1], name))
            found = 1;
        else
            ak_buf_add(&b, "%s\t%s\t%s\n", f[0], f[1], f[2]);
    if (place)
        ak_buf_add(&b, "%s\t%s\t%s\n", kind, name, tidied);
    free(rules);
    if (b.bad)
        code = (apkg_status)b.bad;
    else if (!place && !found)
        code = ak_fail(e, APKG_NOT_FOUND, "there is no such rule", name);
#ifdef __AROS__
    if (!code && ak_exists("ENVARC:arospkg") != 1 && mkdir("ENVARC:arospkg", 0777))
        code = ak_fail(e, APKG_IO, "the drawer for your rules cannot be created", "ENVARC:arospkg");
#endif
    if (!code)
        code = replace_text(path, b.data, e);
    free(b.data);
    return code;
}
/* How much of `category` a rule for `rule` covers: the rule for network/misc
 * goes before the one for network. */
static size_t covers(const char *rule, const char *category) {
    size_t n = strlen(rule);
    return n && !strncasecmp(rule, category, n) && (!category[n] || category[n] == '/') ? n : 0;
}
apkg_status apkg_client_place_for(const char *main_root, const char *name, const char *category,
                                  char *place, size_t size, char *why, size_t why_size, apkg_error **e) {
    char *rules = NULL, *f[3];
    int rank = 0;
    size_t covered = 0;
    if (e)
        *e = NULL;
    if (!main_root || !name || !place || !why)
        return APKG_INVALID;
    snprintf(place, size, "%s", main_root);
    snprintf(why, why_size, "the default location");
    /* The package manager itself stays where the system expects it. */
    if (!strcmp(name, "apkg") || !strcmp(name, "arospkg"))
        return APKG_OK;
    apkg_status code = apkg_client_place_rules(&rules, e);
    if (code)
        return code;
    for (char *at = rules; fields(&at, f, 3) == 3;) {
        size_t n;
        if (!strcmp(f[0], "app") && !strcasecmp(f[1], name)) {
            rank = 3;
            snprintf(why, why_size, "your rule for %s", name);
        } else if (rank <= 2 && !strcmp(f[0], "category") && category && (n = covers(f[1], category)) > covered) {
            rank = 2;
            covered = n;
            snprintf(why, why_size, "your rule for the category %s", f[1]);
        } else if (rank < 1 && !strcmp(f[0], "default")) {
            rank = 1;
            snprintf(why, why_size, "your default location");
        } else
            continue;
        if (strlen(f[2]) >= size)
            code = APKG_LIMIT;
        else
            strcpy(place, f[2]);
        if (rank == 3)
            break;
    }
    free(rules);
    return code;
}

/* ---- the places of a main drawer --------------------------------------------- */

static apkg_status state_of(const char *root, char word[16], apkg_error **e) {
    char *text = NULL;
    if (!ak_exists(root)) { /* nor, perhaps, the drawer above it */
        strcpy(word, "absent");
        return APKG_OK;
    }
    apkg_status code = apkg_client_root_status(root, 0, &text, e);
    word[0] = 0;
    if (!code)
        snprintf(word, 16, "%.*s", (int)strcspn(text, "\t \n"), text);
    apkg_client_text_free(text);
    return code;
}
static int place_there(const char *path) {
    char state[AK_PATH];
    return volume_there(path) && !ak_path(state, path, ".apkg/state") && ak_exists(state) == 1;
}
apkg_status apkg_client_places(const char *main_root, char **text, apkg_error **e) {
    char path[AK_PATH], *all, *f[2];
    ak_buf b = {0};
    b.max = PLACES_MAX;
    if (e)
        *e = NULL;
    if (!main_root || !text || ak_path(path, main_root, PLACES))
        return APKG_INVALID;
    *text = NULL;
    if (!(all = text_of(path)))
        return ak_fail(e, APKG_IO, "the list of locations cannot be read", path);
    ak_buf_add(&b, "%s", "");
    int n;
    for (char *at = all; (n = fields(&at, f, 2)) > 0;)
        ak_buf_add(&b, "%s\t%s\t%s\n", f[0], place_there(f[0]) ? "here" : "away", n > 1 ? f[1] : "");
    free(all);
    if (b.bad) {
        free(b.data);
        return (apkg_status)b.bad;
    }
    *text = b.data;
    return APKG_OK;
}
/* The line of one place anew; names NULL takes it out. */
static apkg_status note(const char *main_root, const char *place, const char *names, apkg_error **e) {
    char path[AK_PATH], *all, *f[2];
    ak_buf b = {0};
    int found = 0, changed = 0, n;
    b.max = PLACES_MAX;
    if (ak_path(path, main_root, PLACES))
        return APKG_INVALID;
    if (!(all = text_of(path)))
        return ak_fail(e, APKG_IO, "the list of locations cannot be read", path);
    ak_buf_add(&b, "%s", "");
    for (char *at = all; (n = fields(&at, f, 2)) > 0;) {
        const char *had = n > 1 ? f[1] : "";
        if (!found && same_drawer(f[0], place)) {
            found = 1;
            changed = !names || strcmp(had, names);
            if (names)
                ak_buf_add(&b, "%s\t%s\n", f[0], names);
        } else
            ak_buf_add(&b, "%s\t%s\n", f[0], had);
    }
    if (!found && names) {
        changed = 1;
        ak_buf_add(&b, "%s\t%s\n", place, names);
    }
    free(all);
    apkg_status code = b.bad ? (apkg_status)b.bad : APKG_OK;
    if (!code && changed) {
        if (b.size)
            code = replace_text(path, b.data, e);
        else if (unlink(path) && errno != ENOENT)
            code = ak_fail(e, APKG_IO, "the list of locations cannot be written", path);
    }
    free(b.data);
    return code;
}
static apkg_status read_root(const char *root, apkg_ctx **c, apkg_snapshot **s, apkg_error **e) {
    apkg_open_options o = {0};
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_READ;
    o.root = (apkg_text){root, strlen(root)};
    apkg_status code = apkg_open(&o, c, e);
    return code ? code : apkg_snapshot_read(*c, s, e);
}
apkg_status apkg_client_place_note(const char *main_root, const char *place, apkg_error **e) {
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    ak_buf b = {0};
    if (e)
        *e = NULL;
    if (!main_root || !place)
        return APKG_INVALID;
    b.max = PLACES_MAX;
    ak_buf_add(&b, "%s", "");
    apkg_status code = read_root(place, &c, &s, e);
    for (size_t i = 0; !code && i < s->nrows; i++)
        ak_buf_add(&b, "%s%s", i ? " " : "", s->rows[i].name.value.data);
    if (!code)
        code = b.bad ? (apkg_status)b.bad : note(main_root, place, b.data, e);
    free(b.data);
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
static int agree(void *user, const apkg_plan *plan, const char *text) {
    (void)user;
    (void)plan;
    (void)text;
    return 1;
}
/* The policy of a root; NULL when it has none. */
static apkg_status policy_of(const char *root, char **out, apkg_error **e) {
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    *out = NULL;
    apkg_status code = read_root(root, &c, &s, e);
    if (!code && s->policy && !(*out = ak_copy(s->policy, strlen(s->policy))))
        code = APKG_NOMEM;
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
/* Whom the main drawer trusts, its places trust, and nobody else. */
static apkg_status same_policy(const char *main_root, const char *place, const apkg_observer *o, apkg_error **e) {
    char *from = NULL, *has = NULL;
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_plan *p = NULL;
    apkg_approval *a = NULL;
    apkg_result *r = NULL;
    apkg_open_options open = {0};
    apkg_status code = policy_of(main_root, &from, e);
    if (!code)
        code = policy_of(place, &has, e);
    if (!code && from && has && strcmp(from, has)) {
        open.contract_version = APKG_CONTRACT_VERSION;
        open.struct_size = sizeof open;
        open.mode = APKG_WRITE;
        open.root = (apkg_text){place, strlen(place)};
        code = apkg_open(&open, &c, e);
        if (!code)
            code = apkg_snapshot_read(c, &s, e);
        if (!code)
            code = apkg_plan_policy(c, s, (apkg_bytes){(unsigned char *)from, strlen(from)}, &p, e);
        if (!code)
            code = apkg_plan_approve(c, p, &apkg_plan_get(p)->plan_digest, &a, e);
        if (!code)
            code = apkg_execute(c, p, a, o, &r, e);
    }
    apkg_result_free(r);
    apkg_approval_free(a);
    apkg_plan_free(p);
    apkg_snapshot_free(s);
    apkg_close(c);
    free(from);
    free(has);
    return code;
}
/* The sources of the main drawer that `place` does not list yet, in order;
 * those it has are enabled where they are enabled there. */
static apkg_status same_sources(const char *main_root, const char *place, const apkg_observer *o, apkg_error **e) {
    char *from = NULL, *has = NULL, *f[6];
    apkg_status code = same_policy(main_root, place, o, e);
    if (!code)
        code = apkg_client_source_list(main_root, &from, e);
    if (!code)
        code = apkg_client_source_list(place, &has, e);
    for (char *at = from; !code && at && fields(&at, f, 6) >= 5;) {
        char known[1200];
        apkg_result *r = NULL;
        snprintf(known, sizeof known, "\t%s\t%s\t", f[1], f[2]);
        const char *at_place = strstr(has, known);
        if (at_place) {
            const char *state = strchr(at_place + strlen(known), '\t');
            int off = !strcmp(f[4], "disabled");
            if (state && off != !strncmp(state + 1, "disabled\t", 9))
                code = apkg_client_source_enable(place, f[1], !off, e);
            continue;
        }
        code = apkg_client_source_add(place, f[1], f[3], f[2], agree, NULL, o, &r, e);
        apkg_result_free(r);
        if (!code && !strcmp(f[4], "disabled"))
            code = apkg_client_source_enable(place, f[1], 0, e);
    }
    apkg_client_text_free(from);
    apkg_client_text_free(has);
    return code;
}
apkg_status apkg_client_place_check(const char *main_root, const char *place, char *path, size_t size,
                                    int *there, apkg_error **e) {
    char tidied[AK_PATH], word[16], *places = NULL, *f[3];
    if (e)
        *e = NULL;
    if (!main_root || !path || !there)
        return APKG_INVALID;
    *there = 0;
    apkg_status code = tidy(place, tidied, e);
    if (code)
        return code;
    if (!volume_there(tidied))
        return ak_fail(e, APKG_NOT_FOUND, "that location is not available; nothing was installed", tidied);
    if (strlen(tidied) >= size)
        return APKG_LIMIT;
    strcpy(path, tidied);
    if (same_drawer(tidied, main_root)) {
        if (strlen(main_root) >= size)
            return APKG_LIMIT;
        strcpy(path, main_root);
        *there = 1;
        return APKG_OK;
    }
    if (below(tidied, main_root))
        return ak_fail(e, APKG_CONFLICT, "a location cannot be inside the main application drawer", tidied);
    /* One place is one drawer, however it is written. */
    if ((code = apkg_client_places(main_root, &places, e)))
        return code;
    for (char *at = places; fields(&at, f, 3) == 3;)
        if (same_drawer(f[0], tidied)) {
            snprintf(path, size, "%s", f[0]);
            *there = !strcmp(f[1], "here");
        } else if (below(tidied, f[0]))
            code = ak_fail(e, APKG_CONFLICT, "a location cannot be inside another location", f[0]);
    apkg_client_text_free(places);
    if (code || *there)
        return code;
    if ((code = state_of(path, word, e)))
        return code;
    if (!strcmp(word, "legacy"))
        return ak_fail(e, APKG_UNSUPPORTED, "arospkg 0.8 manages that drawer; import its applications first", path);
    if (!strcmp(word, "pending"))
        return ak_fail(e, APKG_RECOVERY_REQUIRED, "an operation in that drawer did not finish", path);
    if (!strcmp(word, "ready")) {
        /* A drawer with applications already: theirs stay. Never a system. */
        apkg_ctx *c = NULL;
        apkg_snapshot *s = NULL;
        code = read_root(path, &c, &s, e);
        for (size_t i = 0; !code && i < s->nrows; i++) {
            ak_json j = {0};
            if (ak_json_parse(s->records[i], strlen(s->records[i]), &j))
                code = APKG_INVALID;
            else if (ak_equal(&j, ak_member(&j, ak_member(&j, ak_member(&j, 0, "descriptor"), "body"), "kind"), "system"))
                code = ak_fail(e, APKG_CONFLICT, "that drawer contains an AROS system; choose another one for "
                                                 "applications", path);
            ak_json_free(&j);
        }
        apkg_snapshot_free(s);
        apkg_close(c);
        /* From here on it trusts whom the main drawer trusts. */
        char *ours = NULL, *theirs = NULL;
        if (!code && !(code = policy_of(main_root, &ours, e)) && !(code = policy_of(path, &theirs, e)) && ours && theirs &&
            strcmp(ours, theirs))
            code = ak_fail(e, APKG_CONFLICT, "that drawer has its own trust policy; use it with --root", path);
        free(ours);
        free(theirs);
    } else if (strcmp(word, "absent"))
        return ak_fail(e, APKG_INTEGRITY, "apkg's records in that drawer are damaged", path);
    return code;
}
apkg_status apkg_client_place_prepare(const char *main_root, const char *place, const apkg_observer *o,
                                      apkg_error **e) {
    char path[AK_PATH], word[16];
    int there = 0;
    apkg_status code = apkg_client_place_check(main_root, place, path, sizeof path, &there, e);
    if (code || same_drawer(path, main_root))
        return code;
    if ((code = state_of(path, word, e)))
        return code;
    if (!strcmp(word, "absent")) {
        apkg_ctx *c = NULL;
        apkg_snapshot *s = NULL;
        if (make_drawers(path))
            return ak_fail(e, APKG_IO, "the drawer of that location cannot be created", path);
        code = read_root(main_root, &c, &s, e);
        if (!code && (!s->policy || !s->target))
            code = ak_fail(e, APKG_POLICY, "the main drawer is not set up yet", main_root);
        if (!code)
            code = ak_root_setup(path, s->target, s->policy, strlen(s->policy), agree, NULL, o, e);
        apkg_snapshot_free(s);
        apkg_close(c);
    }
    if (!code)
        code = same_sources(main_root, path, o, e);
    return code ? code : apkg_client_place_note(main_root, path, e);
}
apkg_status apkg_client_place_sync(const char *main_root, const char *place, const apkg_observer *o, apkg_error **e) {
    if (e)
        *e = NULL;
    return main_root && place ? same_sources(main_root, place, o, e) : APKG_INVALID;
}
/* A source was removed from the main drawer, or switched there: its places do
 * the same at once. One that is away or fails does it with the next refresh,
 * except for a removal, which then stays to be done by hand. */
void ak_places_source(const char *main_root, const char *name, const char *channel, int enabled) {
    char *places = NULL, *f[3];
    if (apkg_client_places(main_root, &places, NULL))
        return;
    for (char *at = places; fields(&at, f, 3) >= 2;) {
        char *has = NULL, known[1200];
        apkg_result *r = NULL;
        if (strcmp(f[1], "here"))
            continue;
        snprintf(known, sizeof known, "\t%s\t%s\t", name, channel);
        if (!apkg_client_source_list(f[0], &has, NULL) && strstr(has, known)) {
            if (enabled < 0)
                (void)apkg_client_source_remove(f[0], name, agree, NULL, NULL, &r, NULL);
            else
                (void)apkg_client_source_enable(f[0], name, enabled, NULL);
        }
        apkg_client_text_free(has);
        apkg_result_free(r);
    }
    apkg_client_text_free(places);
}
apkg_status apkg_client_place_forget(const char *main_root, const char *place, apkg_error **e) {
    char path[AK_PATH], *places = NULL, *f[3];
    if (e)
        *e = NULL;
    apkg_status code = tidy(place, path, e);
    if (code || (code = apkg_client_places(main_root, &places, e)))
        return code;
    int found = 0;
    for (char *at = places; fields(&at, f, 3) == 3;)
        found |= same_drawer(f[0], path);
    apkg_client_text_free(places);
    return found ? note(main_root, path, NULL, e) : ak_fail(e, APKG_NOT_FOUND, "that is not a location of this drawer", path);
}
