/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper and Tomasz Staniak */
/* Software sources by one address, the state of a root, and the setup of
 * the standard applications drawer: one implementation for apkg and
 * PkgManager (apkg_client.h). A repository publishes channels.json at its
 * address: {"name", "publisher"?, "channels": {TARGET: CHANNEL-ID}, ...};
 * the channel of a target is ADDRESS/TARGET. Nothing here grants trust: a
 * source is added through apkg_client_source_add, which opens and verifies
 * the channel under the root's own policy first. */
#include "apkg_client.h"
#include "internal.h"

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef APKG_PACKAGES_BASE
#define APKG_PACKAGES_BASE "https://apkg.cc/packages"
#endif
#ifndef PKG_RUNTIME
#define PKG_RUNTIME "native"
#endif

#define REPO_MAX 65536u

const char *apkg_client_packages_address(void) { return APKG_PACKAGES_BASE; }

static const char *state_word(apkg_root_state s) {
    switch (s) {
    case APKG_ROOT_ABSENT: return "absent";
    case APKG_ROOT_LEGACY: return "legacy";
    case APKG_ROOT_READY: return "ready";
    case APKG_ROOT_PENDING: return "pending";
    default: return "invalid";
    }
}

typedef struct {
    apkg_root_state state;
    char target[64];
    char diagnostic[200];
} root_facts;

static apkg_status root_read(const char *root, root_facts *f, apkg_error **e) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_status code;
    memset(f, 0, sizeof *f);
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_READ;
    o.root = (apkg_text){root, strlen(root)};
    code = apkg_open(&o, &c, e);
    if (!code) {
        apkg_error *why = NULL;
        code = apkg_snapshot_read(c, &s, &why);
        /* Records that cannot be read are a state of the root, not a
         * failure to report it: damaged, and left alone. */
        if (code == APKG_INVALID || code == APKG_INTEGRITY || code == APKG_UNSUPPORTED) {
            const apkg_error_view *v = why ? apkg_error_get(why) : NULL;
            f->state = APKG_ROOT_INVALID;
            if (v && v->message.size)
                snprintf(f->diagnostic, sizeof f->diagnostic, "%.*s", (int)v->message.size,
                         v->message.data);
            apkg_error_free(why);
            apkg_close(c);
            return APKG_OK;
        }
        if (code && e)
            *e = why;
        else
            apkg_error_free(why);
    }
    if (!code) {
        const apkg_root_view *v = apkg_snapshot_root(s);
        f->state = v->state;
        if (v->target.state == APKG_KNOWN && v->target.value.size < sizeof f->target)
            memcpy(f->target, v->target.value.data, v->target.value.size);
        if (v->diagnostic.size)
            snprintf(f->diagnostic, sizeof f->diagnostic, "%.*s",
                     (int)v->diagnostic.size, v->diagnostic.data);
    }
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}

/* The target this apkg runs on, as bundle.c names it; "" when unknown. */
static void running_target(char out[64]) {
    out[0] = 0;
#ifdef PKG_ABI
#if defined(__aarch64__)
    snprintf(out, 64, "aarch64-aros-%s-%s", PKG_ABI, PKG_RUNTIME);
#elif defined(__x86_64__)
    snprintf(out, 64, "x86_64-aros-%s-%s", PKG_ABI, PKG_RUNTIME);
#endif
#endif
}

static char *dup_text(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

static void json_str(char *out, size_t n, const char *s) {
    size_t k = 0;
    if (n < 3)
        return;
    out[k++] = '"';
    for (; *s && k + 7 < n; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') {
            out[k++] = '\\';
            out[k++] = (char)ch;
        } else if (ch < 32)
            k += (size_t)snprintf(out + k, n - k, "\\u%04x", ch);
        else
            out[k++] = (char)ch;
    }
    out[k++] = '"';
    out[k] = 0;
}

apkg_status apkg_client_root_status(const char *root, int json, char **text,
                                    apkg_error **e) {
    root_facts f;
    char out[512], a[96], b[300];
    apkg_status code;
    if (e)
        *e = NULL;
    if (!text)
        return APKG_INVALID;
    *text = NULL;
    if (!root || (json != 0 && json != 1))
        return APKG_INVALID;
    code = root_read(root, &f, e);
    if (code)
        return code;
    if (json) {
        json_str(a, sizeof a, f.target);
        json_str(b, sizeof b, f.diagnostic);
        snprintf(out, sizeof out, "{\"diagnostic\":%s,\"state\":\"%s\",\"target\":%s}\n",
                 f.diagnostic[0] ? b : "null", state_word(f.state), f.target[0] ? a : "null");
    } else
        snprintf(out, sizeof out, "%s\t%s\t%s\n", state_word(f.state),
                 f.target[0] ? f.target : "-", f.diagnostic[0] ? f.diagnostic : "-");
    *text = dup_text(out);
    return *text ? APKG_OK : APKG_NOMEM;
}

typedef struct {
    char name[64], publisher[128], target[64];
    char endpoint[AK_PATH], channel[33];
    char listed[64];  /* the name it is listed under, or "" */
    int same_name;    /* another source already uses this name */
} found_source;

static int id_ok(const char *s) {
    size_t i;
    for (i = 0; s[i]; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return i == 32;
}

static int target_like(const char *s) {
    return strstr(s, "-aros-") != NULL && !strchr(s, '/');
}

/* channels.json as publishers write it (any whitespace, any key order):
 * the top-level strings "name" and "publisher", and the member `target` of
 * the object "channels". Other members are skipped. 0 when well formed. */
typedef struct {
    const char *p, *end;
} lex;

static void ws(lex *l) {
    while (l->p < l->end && (*l->p == ' ' || *l->p == '\t' || *l->p == '\n' || *l->p == '\r'))
        l->p++;
}

static int str(lex *l, char *out, size_t n) {
    size_t k = 0;
    ws(l);
    if (l->p >= l->end || *l->p != '"')
        return -1;
    for (l->p++; l->p < l->end && *l->p != '"'; l->p++) {
        char ch = *l->p;
        if ((unsigned char)ch < 32)
            return -1;
        if (ch == '\\') {
            if (++l->p >= l->end)
                return -1;
            ch = *l->p;
            if (ch == 'u' || (ch != '"' && ch != '\\' && ch != '/'))
                return -1; /* names and ids are plain ASCII here */
        }
        if (out) {
            if (k + 1 >= n)
                return -1;
            out[k++] = ch;
        }
    }
    if (l->p >= l->end)
        return -1;
    l->p++;
    if (out)
        out[k] = 0;
    return 0;
}

static int value_skip(lex *l, int depth) {
    ws(l);
    if (l->p >= l->end || depth > 8)
        return -1;
    if (*l->p == '"')
        return str(l, NULL, 0);
    if (*l->p == '{' || *l->p == '[') {
        char close = *l->p == '{' ? '}' : ']';
        int object = close == '}';
        l->p++;
        ws(l);
        if (l->p < l->end && *l->p == close) {
            l->p++;
            return 0;
        }
        for (;;) {
            if (object && (str(l, NULL, 0) || (ws(l), l->p >= l->end || *l->p++ != ':')))
                return -1;
            if (value_skip(l, depth + 1))
                return -1;
            ws(l);
            if (l->p < l->end && *l->p == ',') {
                l->p++;
                continue;
            }
            if (l->p < l->end && *l->p == close) {
                l->p++;
                return 0;
            }
            return -1;
        }
    }
    while (l->p < l->end && strchr("-+.0123456789eEtruefalsn", *l->p))
        l->p++;
    return 0;
}

static int repo_read(const unsigned char *text, size_t size, const char *target,
                     char name[64], char publisher[128], char channel[33], char endpoint[AK_PATH],
                     int *has_channels) {
    lex l = {(const char *)text, (const char *)text + size};
    char key[64];
    *has_channels = 0;
    name[0] = publisher[0] = channel[0] = endpoint[0] = 0;
    ws(&l);
    if (l.p >= l.end || *l.p++ != '{')
        return -1;
    ws(&l);
    if (l.p < l.end && *l.p == '}')
        return 0;
    for (;;) {
        if (str(&l, key, sizeof key))
            return -1;
        ws(&l);
        if (l.p >= l.end || *l.p++ != ':')
            return -1;
        if (!strcmp(key, "name")) {
            if (str(&l, name, 64))
                return -1;
        } else if (!strcmp(key, "publisher")) {
            if (str(&l, publisher, 128))
                return -1;
        } else if (!strcmp(key, "channels")) {
            ws(&l);
            if (l.p >= l.end || *l.p++ != '{')
                return -1;
            *has_channels = 1;
            ws(&l);
            if (l.p < l.end && *l.p == '}')
                l.p++;
            else
                for (;;) {
                    char t[64], id[40] = "", ep[AK_PATH] = "";
                    if (str(&l, t, sizeof t))
                        return -1;
                    ws(&l);
                    if (l.p >= l.end || *l.p++ != ':')
                        return -1;
                    ws(&l);
                    /* "TARGET": "ID", or {"id": ID, "endpoint": URL} for a
                     * channel that is not at ADDRESS/TARGET. */
                    if (l.p < l.end && *l.p == '{') {
                        l.p++;
                        ws(&l);
                        while (l.p < l.end && *l.p != '}') {
                            char k[16];
                            if (str(&l, k, sizeof k))
                                return -1;
                            ws(&l);
                            if (l.p >= l.end || *l.p++ != ':')
                                return -1;
                            if (!strcmp(k, "id")) {
                                if (str(&l, id, sizeof id))
                                    return -1;
                            } else if (!strcmp(k, "endpoint")) {
                                if (str(&l, ep, sizeof ep))
                                    return -1;
                            } else if (value_skip(&l, 1))
                                return -1;
                            ws(&l);
                            if (l.p < l.end && *l.p == ',') {
                                l.p++;
                                ws(&l);
                            }
                        }
                        if (l.p >= l.end)
                            return -1;
                        l.p++;
                    } else if (str(&l, id, sizeof id))
                        return -1;
                    if (!strcmp(t, target)) {
                        if (strlen(id) == 32)
                            memcpy(channel, id, 33);
                        else
                            strcpy(channel, "x");
                        if (ep[0])
                            snprintf(endpoint, AK_PATH, "%s", ep);
                    }
                    ws(&l);
                    if (l.p < l.end && *l.p == ',') {
                        l.p++;
                        continue;
                    }
                    if (l.p < l.end && *l.p == '}') {
                        l.p++;
                        break;
                    }
                    return -1;
                }
        } else if (value_skip(&l, 0))
            return -1;
        ws(&l);
        if (l.p < l.end && *l.p == ',') {
            l.p++;
            continue;
        }
        if (l.p < l.end && *l.p == '}') {
            l.p++;
            ws(&l);
            return l.p == l.end ? 0 : -1;
        }
        return -1;
    }
}

/* What `address` offers a root of `target`. */
static apkg_status discover(const char *address, const char *target,
                            found_source *out, apkg_error **e) {
    char base[AK_PATH], url[AK_PATH], wanted[64];
    unsigned char *bytes = NULL;
    size_t size = 0, n;
    ak_import_progress progress = {0};
    apkg_status code;
    memset(out, 0, sizeof *out);
    n = strlen(address);
    if (!n || n >= sizeof base)
        return ak_fail(e, APKG_INVALID, "give the repository's https:// address", address);
    memcpy(base, address, n + 1);
    while (n && base[n - 1] == '/')
        base[--n] = 0;
    if (!ak_http_url(base))
        return ak_fail(e, APKG_INVALID,
                       "a repository address is an http:// or https:// URL in printable ASCII",
                       address);
    snprintf(wanted, sizeof wanted, "%s", target);
    /* channels.json at the address itself (a repository, or a channel that
     * carries its own, as the Distribution Kit writes it); else, for an
     * address of one channel, BASE/TARGET, at its repository BASE. */
    progress.unknown_total = 1;
    progress.total = REPO_MAX;
    code = ak_http_path(base, "channels.json", url);
    if (!code)
        code = ak_http_get(url, REPO_MAX, -1, &bytes, &size, &progress);
    if (code == APKG_NOT_FOUND) {
        char *slash = strrchr(base, '/');
        if (slash && slash > strstr(base, "://") + 2 && target_like(slash + 1)) {
            if (strcmp(slash + 1, target))
                return ak_fail(e, APKG_TARGET,
                               "this address is a channel for another platform than this drawer's",
                               slash + 1);
            *slash = 0;
            code = ak_http_path(base, "channels.json", url);
            if (!code)
                code = ak_http_get(url, REPO_MAX, -1, &bytes, &size, &progress);
        }
    }
    if (code) {
        free(bytes);
        return ak_fail(e, code,
                       code == APKG_NOT_FOUND
                           ? "no apkg repository at this address (it has no channels.json)"
                           : "the repository's channels.json could not be downloaded",
                       url);
    }
    {
        int has_channels = 0;
        if (repo_read(bytes, size, wanted, out->name, out->publisher, out->channel, out->endpoint,
                      &has_channels))
            code = ak_fail(e, APKG_INVALID, "the repository's channels.json is not a JSON object", url);
        else if (!out->name[0])
            code = ak_fail(e, APKG_INVALID, "the repository's channels.json has no name", url);
        else if (!has_channels)
            code = ak_fail(e, APKG_INVALID, "the repository's channels.json lists no channels", url);
        else if (!out->channel[0])
            code = ak_fail(e, APKG_NOT_FOUND,
                           "the repository has no channel for this drawer's platform", wanted);
        else if (!id_ok(out->channel))
            code = ak_fail(e, APKG_INVALID,
                           "the repository names a channel id that is not 32 lowercase hexadecimal digits",
                           wanted);
    }
    if (!code) {
        snprintf(out->target, sizeof out->target, "%s", wanted);
        if (!out->endpoint[0])
            code = ak_http_path(base, wanted, out->endpoint);
        else if (!ak_http_url(out->endpoint))
            code = ak_fail(e, APKG_INVALID, "the repository names a channel address that is not an http(s) URL",
                           out->endpoint);
    }
    free(bytes);
    return code;
}

/* Whether the root lists this source already (same channel and address),
 * or another source under the same name. */
static void listed_as(const char *root, found_source *f) {
    char *text = NULL, *line, *next;
    apkg_error *e = NULL;
    if (apkg_client_source_list(root, &text, &e) == APKG_OK && text) {
        for (line = text; line && *line; line = next) {
            char *cols[4];
            int k = 0;
            next = strchr(line, '\n');
            if (next)
                *next++ = 0;
            cols[0] = line;
            for (char *p = line; *p && k < 3; p++)
                if (*p == '\t') {
                    *p = 0;
                    cols[++k] = p + 1;
                }
            if (k < 3)
                continue;
            {
                char *tab = strchr(cols[3], '\t');
                if (tab)
                    *tab = 0;
            }
            if (!strcmp(cols[2], f->channel) && !strcmp(cols[3], f->endpoint))
                snprintf(f->listed, sizeof f->listed, "%s", cols[1]);
            else if (!strcmp(cols[1], f->name))
                f->same_name = 1;
        }
    }
    apkg_client_text_free(text);
    apkg_error_free(e);
}

static apkg_status found_for(const char *root, const char *address,
                             found_source *f, apkg_error **e) {
    root_facts r;
    apkg_status code = root_read(root, &r, e);
    if (!code && r.state != APKG_ROOT_READY)
        code = ak_fail(e, r.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED : APKG_POLICY,
                       r.state == APKG_ROOT_ABSENT
                           ? "this drawer is not set up for apkg yet (apkg setup)"
                           : r.state == APKG_ROOT_PENDING
                                 ? "an operation on this drawer did not finish; recover it first"
                                 : "this drawer cannot be read as an apkg root",
                       root);
    if (!code)
        code = discover(address, r.target, f, e);
    if (!code)
        listed_as(root, f);
    return code;
}

apkg_status apkg_client_source_discover(const char *root, const char *address,
                                        int json, char **text, apkg_error **e) {
    found_source f;
    char out[4 * AK_PATH + 1024];
    apkg_status code;
    if (e)
        *e = NULL;
    if (!text)
        return APKG_INVALID;
    *text = NULL;
    if (!root || !address || (json != 0 && json != 1))
        return APKG_INVALID;
    code = found_for(root, address, &f, e);
    if (code)
        return code;
    if (json) {
        char name[140], pub[270], ep[2 * AK_PATH], lst[140];
        json_str(name, sizeof name, f.name);
        json_str(pub, sizeof pub, f.publisher);
        json_str(ep, sizeof ep, f.endpoint);
        json_str(lst, sizeof lst, f.listed);
        snprintf(out, sizeof out,
                 "{\"channel\":\"%s\",\"endpoint\":%s,\"listed\":%s,\"name\":%s,"
                 "\"name_taken\":%s,\"publisher\":%s,\"target\":\"%s\"}\n",
                 f.channel, ep, f.listed[0] ? lst : "null", name,
                 f.same_name ? "true" : "false", f.publisher[0] ? pub : "null", f.target);
    } else
        snprintf(out, sizeof out, "%s\t%s\t%s\t%s\t%s\t%s\n", f.name,
                 f.publisher[0] ? f.publisher : "-", f.target, f.endpoint, f.channel,
                 f.listed[0] ? f.listed : "-");
    *text = dup_text(out);
    return *text ? APKG_OK : APKG_NOMEM;
}

apkg_status apkg_client_source_add_address(const char *root, const char *address,
                                           apkg_confirm_fn confirm, void *user,
                                           const apkg_observer *observer,
                                           apkg_result **out, apkg_error **e) {
    found_source f;
    apkg_status code;
    if (e)
        *e = NULL;
    if (out)
        *out = NULL;
    if (!root || !address || !confirm || !out)
        return APKG_INVALID;
    code = found_for(root, address, &f, e);
    if (code)
        return code;
    if (f.listed[0])
        return ak_fail(e, APKG_CONFLICT, "this source is already listed", f.listed);
    if (f.same_name)
        return ak_fail(e, APKG_CONFLICT,
                       "another source already has this repository's name; remove it first, "
                       "or add this one with a name of your own (source-add ROOT NAME ADDRESS CHANNEL-ID)",
                       f.name);
    return apkg_client_source_add(root, f.name, f.endpoint, f.channel, confirm, user,
                                  observer, out, e);
}

void ak_running_target(char out[64]) { running_target(out); }
apkg_status ak_root_setup(const char *root, const char *target, const void *policy, size_t size,
                          apkg_confirm_fn confirm, void *user, const apkg_observer *observer,
                          apkg_error **e) {
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_plan *p = NULL;
    apkg_approval *a = NULL;
    apkg_result *done = NULL;
    char *shown = NULL;
    apkg_status code;
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    o.mode = APKG_WRITE;
    o.root = (apkg_text){root, strlen(root)};
    code = apkg_open(&o, &c, e);
    if (!code)
        code = apkg_snapshot_read(c, &s, e);
    if (!code) {
        apkg_text t = {target, strlen(target)};
        apkg_bytes seed = {policy, size};
        code = apkg_plan_initialize(c, s, t, seed, &p, e);
    }
    if (!code)
        code = apkg_plan_format(p, &shown);
    if (!code && !confirm(user, p, shown))
        code = APKG_CANCELLED;
    if (!code)
        code = apkg_plan_approve(c, p, &apkg_plan_get(p)->plan_digest, &a, e);
    if (!code)
        code = apkg_execute(c, p, a, observer, &done, e);
    apkg_result_free(done);
    apkg_client_text_free(shown);
    apkg_approval_free(a);
    apkg_plan_free(p);
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}

apkg_status apkg_client_packages_setup(const char *root, const char *target,
                                       const char *policy_file, const char *address,
                                       apkg_confirm_fn confirm, void *user,
                                       const apkg_observer *observer,
                                       apkg_result **out, apkg_error **e) {
    root_facts r;
    found_source f;
    char own[64];
    apkg_status code;
    if (e)
        *e = NULL;
    if (out)
        *out = NULL;
    if (!root || !confirm || !out)
        return APKG_INVALID;
    code = root_read(root, &r, e);
    if (code)
        return code;
    switch (r.state) {
    case APKG_ROOT_LEGACY:
        return ak_fail(e, APKG_UNSUPPORTED,
                       "this drawer belongs to arospkg 0.8; nothing was changed", root);
    case APKG_ROOT_PENDING:
        return ak_fail(e, APKG_RECOVERY_REQUIRED,
                       "an operation on this drawer did not finish; recover it first "
                       "(apkg recover). Nothing was changed",
                       root);
    case APKG_ROOT_INVALID:
        return ak_fail(e, APKG_INTEGRITY,
                       "this drawer's apkg records are damaged; it is not set up again over "
                       "them. Nothing was changed",
                       r.diagnostic[0] ? r.diagnostic : root);
    case APKG_ROOT_ABSENT: {
        unsigned char *policy = NULL;
        size_t size = 0;
        if (!target || !*target) {
            running_target(own);
            target = own;
        }
        if (!*target)
            return ak_fail(e, APKG_INVALID, "name the drawer's platform (--target)", root);
        /* Without a file: the policy this program was built with. */
        if (policy_file && *policy_file && ak_read(policy_file, &policy, &size, AK_MAX))
            return ak_fail(e, APKG_IO, "the trust policy cannot be read", policy_file);
        code = ak_root_setup(root, target, policy ? (const char *)policy : ak_packages_policy,
                             policy ? size : strlen(ak_packages_policy), confirm, user, observer, e);
        free(policy);
        if (code)
            return code;
        break;
    }
    default:
        break;
    }
    code = found_for(root, address && *address ? address : APKG_PACKAGES_BASE, &f, e);
    if (code)
        return code;
    char due[AK_PATH];
    int owed = !(address && *address) && !ak_path(due, root, AK_SOURCE_DUE) &&
               ak_exists(due) == 1;
    if (f.listed[0]) {
        if (owed)
            unlink(due);
        return APKG_OK; /* already a source: nothing to do */
    }
    if (f.same_name)
        return ak_fail(e, APKG_CONFLICT,
                       "another source already uses the name of AROS Packages", f.name);
    code = apkg_client_source_add(root, f.name, f.endpoint, f.channel, confirm, user,
                                  observer, out, e);
    if (!code && owed)
        unlink(due);
    return code;
}
