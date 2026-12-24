/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 *
 * A distribution supplies a trusted boot environment and a private work
 * directory. Pending requests one build. Only the root journal determines
 * whether a transaction needs recovery. */
#ifdef __AROS__
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#ifdef __AROS__
#define __AROS_ENABLE_ALLOCA__ /* DOS inline slow-stack varargs. */
#endif
#include "apkg_client.h"
#include "internal.h"
#include "pkg_fs.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#ifdef __AROS__
#include <alloca.h> /* DOS inline slow-stack varargs use alloca. */
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#endif

typedef struct {
    char work[AK_PATH], mirror[AK_PATH], store[AK_PATH], pending[AK_PATH];
    char owner[AK_PATH];
    apkg_id channel;
    const apkg_system_request *request;
    apkg_ctx *ctx;
    apkg_snapshot *snapshot;
    apkg_system_outcome *out;
    apkg_error **error;
} staging;

/* The rescue client requires a different running system, even if DOS
 * advertises ReplaceObject. The volume handler might decline the packet. */
static apkg_status offline(const char *root) {
    if (ak_fault(1400))
        return APKG_UNSUPPORTED;
#ifdef __AROS__
    BPTR target = Lock((CONST_STRPTR)root, SHARED_LOCK);
    BPTR sys = Lock((CONST_STRPTR)"SYS:", SHARED_LOCK);
    apkg_status code = APKG_IO;
    if (target && sys)
        code = SameLock(target, sys) == LOCK_SAME ? APKG_UNSUPPORTED : APKG_OK;
    if (sys)
        UnLock(sys);
    if (target)
        UnLock(target);
    return code;
#else
    (void)root;
    return APKG_OK;
#endif
}

static int contains(const char *dir, const char *path) {
    size_t n = strlen(dir);
    return n && !strncasecmp(dir, path, n) &&
           (!path[n] || path[n] == '/' || dir[n - 1] == ':' || dir[n - 1] == '/');
}

/* A refusal says why, once: an error a deeper call already set stays. */
static apkg_status refuse(apkg_error **e, apkg_status code, const char *why,
                          const char *subject) {
    if (e && !*e)
        ak_fail(e, code, why, subject);
    return code;
}

static apkg_status offline_refusal(apkg_error **e, apkg_status code,
                                   const char *root) {
    if (code == APKG_UNSUPPORTED)
        return refuse(e, code,
                      "this root is the running system (SYS:); run system-boot "
                      "from the boot environment, and do not label the "
                      "installed volume SYS",
                      root);
    return refuse(e, code, "cannot lock the root and SYS: to compare them",
                  root);
}

static apkg_status store_refusal(apkg_error **e, const char *store) {
    return refuse(e, APKG_CONFLICT,
                  "the Store in this update drawer is bound to a system at "
                  "another path (Store/.apkg-owner); if the volume was "
                  "renamed, give it its old name back",
                  store);
}

static apkg_status matches(const char *path, const char *expected) {
    unsigned char *data = NULL;
    size_t n, len = strlen(expected);
    if (ak_read(path, &data, &n, 2048))
        return APKG_IO;
    int same = n == len && !memcmp(data, expected, n);
    free(data);
    return same ? APKG_OK : APKG_STALE;
}

/* Publish once without replacing an earlier request. A failed flush must
 * never advertise readiness. A visible complete marker is safe to retry. */
static apkg_status publish(staging *h, const char *path, const char *text) {
    char temp[AK_PATH], leaf[40] = ".stage-";
    unsigned char bytes[8];
    if (pkg_fs_random(bytes, sizeof bytes))
        return APKG_IO;
    ak_tohex(bytes, sizeof bytes, leaf + 7);
    if (ak_path(temp, h->work, leaf))
        return APKG_LIMIT;
    if (ak_write(temp, text, strlen(text), 1))
        return APKG_IO;
    if (ak_publish(temp, path)) {
        unlink(temp);
        return APKG_IO;
    }
    if (path == h->pending && ak_fault(1402))
        return APKG_IO;
    return ak_sync_dir(h->work) ? APKG_IO : APKG_OK;
}

static apkg_status inspect(staging *h, apkg_bytes policy) {
    apkg_snapshot_free(h->snapshot);
    h->snapshot = NULL;
    *h->out = APKG_SYSTEM_UNAVAILABLE;
    apkg_status code = apkg_snapshot_read(h->ctx, &h->snapshot, h->error);
    if (code)
        return code;
    const apkg_snapshot *s = h->snapshot;
    if (s->view.state == APKG_ROOT_PENDING)
        *h->out = APKG_SYSTEM_PENDING;
    else if (s->view.state != APKG_ROOT_READY)
        return ak_fail(h->error, APKG_POLICY, "expected a managed system root",
                       h->ctx->root);
    /* While the old state is aside, the existing journal alone can finish
     * publishing it. Recheck the policy after recovery in all cases. */
    if (policy.data && s->policy &&
        (strlen(s->policy) != policy.size ||
         memcmp(s->policy, policy.data, policy.size)))
        return ak_fail(h->error, APKG_POLICY, "boot policy differs from root",
                       h->ctx->root);
    if (s->view.state == APKG_ROOT_READY)
        *h->out = APKG_SYSTEM_REFUSED;
    return APKG_OK;
}

static apkg_status owner_refusal(staging *h, apkg_status code) {
    if (code == APKG_STALE)
        return refuse(h->error, code,
                      "this update drawer belongs to another installation, "
                      "such as one this system replaced; use an empty drawer, "
                      "or clear this one with apkg system-discard",
                      h->work);
    if (code == APKG_IO)
        return refuse(h->error, code,
                      "cannot read the owner record (.apkg-stage-root) of "
                      "this update drawer",
                      h->work);
    return code;
}

static apkg_status check_owner(staging *h) {
    char id[33];
    if (h->snapshot->view.identity_state != APKG_KNOWN)
        return refuse(h->error, APKG_STALE,
                      "this system has no recorded identity, so the update "
                      "drawer cannot be matched to it",
                      h->ctx->root);
    ak_tohex(h->snapshot->view.root_id.bytes, 16, id);
    return owner_refusal(h, matches(h->owner, id));
}

static apkg_status recover(staging *h, apkg_bytes policy) {
    apkg_result *result = NULL;
    const apkg_observer *o = h->request->observer;
    apkg_status code = apkg_recover(h->ctx, o, &result, h->error);
    apkg_result_free(result);
    /* Rehydrate only from the local mirror. Do not mask a specific refusal
     * such as a busy file by treating it as a missing object. */
    if (code == APKG_RECOVERY_REQUIRED && !(h->error && *h->error)) {
        code = ak_pending_restore(h->ctx, h->mirror, o, h->error);
        if (!code) {
            code = apkg_recover(h->ctx, o, &result, h->error);
            apkg_result_free(result);
        }
    }
    if (!code)
        code = inspect(h, policy);
    if (!code && *h->out == APKG_SYSTEM_PENDING)
        return APKG_RECOVERY_REQUIRED;
    return code ? code : check_owner(h);
}

/* Never parse a pathname, endpoint, policy or selection from Pending. Rebuild
 * the complete request from the signed channel and the caller's own inputs. */
static apkg_status selection(staging *h, apkg_channel *channel, char record[2048],
                             apkg_digest *wanted, int *current) {
    const apkg_channel_view *view = apkg_channel_get(channel);
    apkg_candidate_view comparison;
    apkg_package *p = NULL;
    ak_json trust = {0};
    uint64_t index;
    char root[33], snapshot[65], descriptor[65], key[65];
    apkg_status code = ak_channel_snapshot_check(h->snapshot, channel);
    if (code == APKG_STALE || code == APKG_CONFLICT)
        return refuse(h->error, code,
                      code == APKG_STALE
                          ? "the channel copy in the update drawer is older "
                            "than the channel this system already accepted; "
                            "delete Pending in the drawer and stage the "
                            "update again"
                          : "the channel copy in the update drawer differs "
                            "from the channel this system accepted at the "
                            "same sequence; delete Pending in the drawer and "
                            "stage the update again",
                      h->mirror);
    if (!code)
        code = ak_mirror_candidate(channel, h->request->name, &index, h->error);
    if (!code)
        code = apkg_channel_compare(h->snapshot, channel, index, &comparison,
                                    h->error);
    if (code)
        return code;
    *current = comparison.state == APKG_CANDIDATE_CURRENT;
    if (!*current && comparison.state != APKG_CANDIDATE_NEWER &&
        comparison.state != APKG_CANDIDATE_NOT_INSTALLED)
        return refuse(h->error, APKG_CONFLICT,
                      comparison.state == APKG_CANDIDATE_OLDER
                          ? "the update drawer holds an older version than "
                            "the installed one; delete Pending in the drawer"
                          : "the update drawer holds a build that cannot "
                            "replace the installed one (other content, "
                            "author or system type)",
                      h->request->name);
    code = ak_channel_metadata(h->ctx, channel, index, &p, h->error);
    if (code)
        return code;
    ak_tohex(p->key, 32, key);
    if (!ak_package_system(p))
        code = refuse(h->error, APKG_UNSUPPORTED,
                      "this is not a system package", p->name);
    else if (ak_json_parse(h->snapshot->policy, strlen(h->snapshot->policy), &trust))
        code = APKG_INVALID;
    else if (!ak_policy_system(&trust, p->authority, key))
        code = refuse(h->error, APKG_TRUST,
                      "the root policy does not allow this author to update "
                      "system files",
                      p->name);
    if (!code) {
        *wanted = p->digest;
        ak_tohex(h->snapshot->view.root_id.bytes, 16, root);
        ak_tohex(view->snapshot_digest.bytes, 32, snapshot);
        ak_tohex(p->digest.bytes, 32, descriptor);
        int n = snprintf(record, 2048,
                         "apkg-system-1\nroot=%s\nchannel=%s\nsnapshot=%s\n"
                         "name=%s\nversion=%s\nrevision=%" PRIu64 "\ndescriptor=%s\n",
                         root, h->request->identity, snapshot, p->name,
                         p->version, p->revision, descriptor);
        if (n < 0 || n >= 2048)
            code = APKG_LIMIT;
    }
    ak_json_free(&trust);
    apkg_package_free(p);
    return code;
}

static apkg_status apply(staging *h, apkg_channel *channel,
                         const apkg_digest *wanted) {
    apkg_plan *plan = NULL;
    apkg_approval *approval = NULL;
    apkg_result *result = NULL;
    const apkg_observer *o = h->request->observer;
    apkg_status code = apkg_plan_channel_install(h->ctx, h->snapshot, channel,
                                                wanted, 0, o, &plan, h->error);
    if (!code && ak_cancelled(o))
        code = APKG_CANCELLED;
    if (!code)
        code = apkg_plan_approve(h->ctx, plan, &apkg_plan_get(plan)->plan_digest,
                                 &approval, h->error);
    if (!code)
        code = apkg_execute(h->ctx, plan, approval, o, &result, h->error);
    if (code == APKG_RECOVERY_REQUIRED ||
        (result && apkg_result_get(result)->outcome == APKG_NEEDS_RECOVERY))
        *h->out = APKG_SYSTEM_PENDING;
    apkg_result_free(result);
    apkg_approval_free(approval);
    apkg_plan_free(plan);
    return code;
}

static apkg_status handoff(staging *h, const char *endpoint, apkg_bytes policy) {
    const apkg_system_request *q = h->request;
    apkg_channel *channel = NULL;
    apkg_client_mirror_result mirrored = {0};
    apkg_digest wanted;
    char record[2048];
    int current = 0, pending, recovered = 0;
    apkg_status code;
    if (!endpoint && (code = offline(h->ctx->root)) != APKG_OK)
        return offline_refusal(h->error, code, h->ctx->root);
    if (*h->out == APKG_SYSTEM_PENDING) {
        if (endpoint)
            return APKG_RECOVERY_REQUIRED;
        code = recover(h, policy);
        if (code)
            return code;
        recovered = 1;
    }
    pending = ak_exists(h->pending);
    if (pending < 0)
        return APKG_IO;
    if (endpoint) {
        if (pending)
            return ak_fail(h->error, APKG_BUSY, "a staged request already exists",
                           h->pending);
        apkg_client_mirror m = {APKG_CONTRACT_VERSION, sizeof m, h->ctx->root,
                                endpoint, q->identity, q->name, h->mirror,
                                h->store, q->observer};
        /* Never echo an endpoint that may include private access tokens. */
        code = apkg_client_channel_mirror(&m, &mirrored, NULL);
        if (code)
            return ak_fail(h->error, code, "system mirror failed", q->name);
    } else if (!pending) {
        *h->out = recovered ? APKG_SYSTEM_RECOVERED : APKG_SYSTEM_IDLE;
        return APKG_OK;
    }
    apkg_text dir = {h->mirror, strlen(h->mirror)};
    code = apkg_channel_open_file(h->ctx, dir, &h->channel, 0, &channel, h->error);
    if (!code)
        code = selection(h, channel, record, &wanted, &current);
    if (!code && endpoint) {
        if (memcmp(mirrored.snapshot.bytes, apkg_channel_get(channel)->snapshot_digest.bytes, 32) ||
            memcmp(mirrored.descriptor.bytes, wanted.bytes, 32))
            code = refuse(h->error, APKG_STALE,
                          "the channel changed while the update was copied; "
                          "stage the update again",
                          q->name);
        else if (current)
            *h->out = APKG_SYSTEM_CURRENT;
        else if (ak_fault(1401) || ak_sync_dir(h->work))
            code = APKG_IO;
        else {
            code = publish(h, h->pending, record);
            if (!code)
                *h->out = APKG_SYSTEM_STAGED;
        }
    } else if (!code) {
        code = matches(h->pending, record);
        if (code == APKG_STALE)
            refuse(h->error, code,
                   "the staged request no longer matches the update drawer "
                   "(Pending or Mirror changed after staging, or another "
                   "package was named); delete Pending in the drawer and "
                   "stage the update again",
                   h->pending);
        if (!code && !current) {
            code = apply(h, channel, &wanted);
            /* Say why when the store's binding is what refused. */
            if (code == APKG_CONFLICT && h->error &&
                ak_store_check(h->ctx->store, h->ctx->root) == APKG_CONFLICT) {
                apkg_error_free(*h->error);
                *h->error = NULL;
                store_refusal(h->error, h->store);
            }
        }
        if (!code && (ak_fault(1403) || matches(h->pending, record) ||
                      unlink(h->pending) || ak_sync_dir(h->work))) {
            *h->out = APKG_SYSTEM_UNAVAILABLE;
            code = ak_fail(h->error, APKG_IO, "cannot acknowledge system update",
                           h->pending);
        }
        if (!code)
            *h->out = !current ? APKG_SYSTEM_APPLIED :
                      recovered ? APKG_SYSTEM_RECOVERED : APKG_SYSTEM_CURRENT;
    }
    apkg_channel_free(channel);
    return code;
}

/* Serialize the request and its acknowledgement separately from the mirror
 * publisher and the engine's root mutation lock. Never create a missing
 * mount point at boot. */
static apkg_status run(const apkg_system_request *q, const char *endpoint,
                       apkg_bytes policy, apkg_system_outcome *out,
                       apkg_error **e) {
    staging h = {0};
    apkg_open_options options = {0};
    void *lock = NULL;
    int busy = 0;
    apkg_status code;
    char id[33];
    if (e)
        *e = NULL;
    if (!out)
        return APKG_INVALID;
    *out = APKG_SYSTEM_UNAVAILABLE;
    if (!q || q->contract_version != APKG_CONTRACT_VERSION ||
        q->struct_size != sizeof *q)
        return APKG_UNSUPPORTED;
    if (!q->root || !q->work || !*q->work || !q->name || !ak_valid_name(q->name) ||
        !q->identity || strlen(q->identity) != 32 ||
        ak_hex(q->identity, h.channel.bytes, 16) ||
        (endpoint ? !*endpoint : !policy.data || !policy.size))
        return APKG_INVALID;
    h.request = q;
    h.error = e;
    h.out = out;
    options.contract_version = APKG_CONTRACT_VERSION;
    options.struct_size = sizeof options;
    options.root = (apkg_text){q->root, strlen(q->root)};
    options.mode = endpoint ? APKG_READ : APKG_WRITE;
    code = apkg_open(&options, &h.ctx, e);
    if (!code)
        code = inspect(&h, policy);
    if (code)
        goto done;
    if (endpoint && *out == APKG_SYSTEM_PENDING) {
        code = APKG_RECOVERY_REQUIRED;
        goto done;
    }
    if (pkg_fs_path_is_link(q->work) != 0 ||
        pkg_fs_canonical_dir(q->work, h.work, sizeof h.work)) {
        code = APKG_IO;
        goto done;
    }
    if (contains(h.ctx->root, h.work) || contains(h.work, h.ctx->root) ||
        ak_http_url(h.work)) {
        code = refuse(e, APKG_CONFLICT,
                      "the update drawer must be outside the system root, "
                      "and the root outside it",
                      h.work);
        goto done;
    }
    if (ak_path(h.pending, h.work, "Pending") ||
        ak_path(h.mirror, h.work, "Mirror") ||
        ak_path(h.store, h.work, "Store") ||
        ak_path(h.owner, h.work, ".apkg-stage-root")) {
        code = APKG_LIMIT;
        goto done;
    }
#ifdef __AROS__
    lock = pkg_fs_lock_root(h.work, &busy);
#else
    lock = pkg_fs_lock_dir(h.work);
#endif
    if (!lock) {
        code = busy ? ak_fail(h.error, APKG_BUSY,
                              "another stage or boot command holds this work "
                              "drawer; let it finish, then repeat this one",
                              h.work)
                    : APKG_IO;
        goto done;
    }
    if (pkg_fs_path_is_link(h.mirror) != 0 || pkg_fs_path_is_link(h.store) != 0) {
        code = APKG_CONFLICT;
        goto done;
    }
    /* No staging directory contents may stand in for the root journal. */
    if (!endpoint && *out != APKG_SYSTEM_PENDING && !ak_exists(h.pending)) {
        code = inspect(&h, policy);
        if (code)
            goto done;
        if (*out != APKG_SYSTEM_PENDING) {
            code = offline(h.ctx->root);
            if (!code)
                *out = APKG_SYSTEM_IDLE;
            else
                offline_refusal(e, code, h.ctx->root);
            goto done;
        }
    }
    if (h.snapshot->view.identity_state == APKG_KNOWN) {
        ak_tohex(h.snapshot->view.root_id.bytes, 16, id);
        if (endpoint && !ak_exists(h.owner)) {
            if (ak_exists(h.pending) || ak_exists(h.store) || ak_exists(h.mirror)) {
                code = APKG_CONFLICT;
                goto done;
            }
            code = publish(&h, h.owner, id);
        } else
            code = owner_refusal(&h, matches(h.owner, id));
        if (code)
            goto done;
    }
    if (endpoint && !ak_exists(h.store) &&
        (mkdir(h.store, 0700) || ak_sync_dir(h.work))) {
        code = APKG_IO;
        goto done;
    }
    options.store = (apkg_text){h.store, strlen(h.store)};
    apkg_ctx *bound = NULL;
    code = apkg_open(&options, &bound, e);
    if (code)
        goto done;
    if (strcmp(h.ctx->root, bound->root) || !ak_physical(h.ctx->anchor, &h.ctx->binding)) {
        apkg_close(bound);
        code = refuse(e, APKG_STALE,
                      "the root changed while the command ran; repeat it",
                      h.ctx->root);
        goto done;
    }
    apkg_close(h.ctx);
    h.ctx = bound;
    code = inspect(&h, policy);
    if (!code && h.snapshot->view.identity_state == APKG_KNOWN)
        code = check_owner(&h);
    if (!code && endpoint) {
        code = ak_store_check(h.ctx->store, h.ctx->root);
        if (code == APKG_CONFLICT)
            store_refusal(e, h.store);
    }
    if (!code)
        code = handoff(&h, endpoint, policy);
done:
    if (lock) {
#ifdef __AROS__
        pkg_fs_unlock_root(lock);
#else
        pkg_fs_unlock_dir(lock);
#endif
    }
    apkg_snapshot_free(h.snapshot);
    apkg_close(h.ctx);
    if (code && e && !*e)
        ak_fail(e, code, "system update refused", q->name);
    return code;
}

apkg_status apkg_client_system_stage(const apkg_system_request *q,
                                      const char *endpoint,
                                      apkg_system_outcome *out, apkg_error **e) {
    return run(q, endpoint, (apkg_bytes){0}, out, e);
}

apkg_status apkg_client_system_boot(const apkg_system_request *q, apkg_bytes policy,
                                     apkg_system_outcome *out, apkg_error **e) {
    return run(q, NULL, policy, out, e);
}

/* An update drawer left by an installation that this root replaced keeps
 * its request, and every boot refuses it. Clear such a drawer only when its
 * owner is provably another installation: an identity in .apkg-stage-root
 * that is neither this root's nor one it carried before a renewal, and a
 * store bound to this root's own path or to none. Only the entries the
 * engine creates go; the owner record goes last, so an interrupted clear
 * can be repeated. */
static int stage_temp(const char *name) {
    return !strncmp(name, ".stage-", 7);
}

/* 1 when the tree holds anything but drawers, 0 when it does not or is
 * absent, -1 when it cannot be read. */
static int holds_files(const char *path) {
    struct stat st;
    DIR *d;
    struct dirent *entry;
    char child[AK_PATH];
    int found = 0;
    if (pkg_fs_lstat(path, &st))
        return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode))
        return 1;
    d = opendir(path);
    if (!d)
        return -1;
    while (!found && (entry = readdir(d)))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            found = ak_path(child, path, entry->d_name) ? -1 : holds_files(child);
    closedir(d);
    return found;
}

static apkg_status clear(const char *work, const char *pending,
                         const char *mirror, const char *store,
                         const char *marker) {
    DIR *d;
    struct dirent *entry;
    char path[AK_PATH];
    int bad = 0;
    if ((unlink(pending) && errno != ENOENT) || ak_remove_tree(mirror) ||
        ak_remove_tree(store))
        return APKG_IO;
    d = opendir(work);
    if (!d)
        return APKG_IO;
    while ((entry = readdir(d)))
        if (stage_temp(entry->d_name) &&
            (ak_path(path, work, entry->d_name) || unlink(path)))
            bad = 1;
    closedir(d);
    if (bad || ak_sync_dir(work) || unlink(marker) || ak_sync_dir(work))
        return APKG_IO;
    return APKG_OK;
}

apkg_status ak_system_discard(const char *root, const char *given,
                              char owner[33], apkg_error **e) {
    apkg_open_options options = {0};
    apkg_ctx *ctx = NULL;
    apkg_snapshot *s = NULL;
    ak_lineage lineage = {0};
    char work[AK_PATH], marker[AK_PATH], pending[AK_PATH], mirror[AK_PATH],
        store[AK_PATH], bound[AK_PATH], id[33];
    unsigned char *bytes = NULL;
    size_t n = 0;
    void *lock = NULL;
    int busy = 0, has;
    apkg_status code;
    if (e)
        *e = NULL;
    if (!owner)
        return APKG_INVALID;
    owner[0] = 0;
    if (!root || !given || !*given)
        return APKG_INVALID;
    options.contract_version = APKG_CONTRACT_VERSION;
    options.struct_size = sizeof options;
    options.root = (apkg_text){root, strlen(root)};
    options.mode = APKG_READ;
    code = apkg_open(&options, &ctx, e);
    if (!code)
        code = apkg_snapshot_read(ctx, &s, e);
    if (code)
        goto done;
    if (s->view.state == APKG_ROOT_PENDING) {
        code = refuse(e, APKG_RECOVERY_REQUIRED,
                      "an interrupted operation on this system must finish "
                      "first; run system-boot or apkg recover",
                      ctx->root);
        goto done;
    }
    if (s->view.state != APKG_ROOT_READY ||
        s->view.identity_state != APKG_KNOWN) {
        code = refuse(e, APKG_POLICY,
                      "expected a managed system root with a recorded identity",
                      ctx->root);
        goto done;
    }
    ak_tohex(s->view.root_id.bytes, 16, id);
    if (pkg_fs_path_is_link(given) != 0 ||
        pkg_fs_canonical_dir(given, work, sizeof work)) {
        code = refuse(e, APKG_NOT_FOUND, "no such update drawer", given);
        goto done;
    }
    if (contains(ctx->root, work) || contains(work, ctx->root)) {
        code = refuse(e, APKG_CONFLICT,
                      "the update drawer must be outside the system root, "
                      "and the root outside it",
                      work);
        goto done;
    }
    if (ak_path(marker, work, ".apkg-stage-root") ||
        ak_path(pending, work, "Pending") || ak_path(mirror, work, "Mirror") ||
        ak_path(store, work, "Store") || ak_path(bound, store, ".apkg-owner")) {
        code = APKG_LIMIT;
        goto done;
    }
#ifdef __AROS__
    lock = pkg_fs_lock_root(work, &busy);
#else
    lock = pkg_fs_lock_dir(work);
#endif
    if (!lock) {
        code = busy ? refuse(e, APKG_BUSY,
                             "another stage or boot command holds this work "
                             "drawer; let it finish, then repeat this one",
                             work)
                    : APKG_IO;
        goto done;
    }
    if (pkg_fs_path_is_link(marker) != 0 || pkg_fs_path_is_link(pending) != 0 ||
        pkg_fs_path_is_link(mirror) != 0 || pkg_fs_path_is_link(store) != 0) {
        code = refuse(e, APKG_CONFLICT,
                      "the update drawer holds a link; it is left as it is",
                      work);
        goto done;
    }
    has = ak_exists(marker);
    if (has < 0) {
        code = APKG_IO;
        goto done;
    }
    if (!has) {
        if (ak_exists(pending) || ak_exists(mirror) || ak_exists(store))
            code = refuse(e, APKG_CONFLICT,
                          "cannot tell which installation this update drawer "
                          "belongs to (no .apkg-stage-root); it is left as it is",
                          work);
        goto done; /* nothing of the engine's to clear */
    }
    if (ak_read(marker, &bytes, &n, 64)) {
        code = refuse(e, APKG_IO,
                      "cannot read the owner record of this update drawer",
                      marker);
        goto done;
    }
    int valid = n == 32;
    for (size_t i = 0; valid && i < n; i++)
        valid = (bytes[i] >= '0' && bytes[i] <= '9') ||
                (bytes[i] >= 'a' && bytes[i] <= 'f');
    if (!valid) {
        code = refuse(e, APKG_CONFLICT,
                      "cannot tell which installation this update drawer "
                      "belongs to (.apkg-stage-root is damaged); it is left "
                      "as it is",
                      marker);
        goto done;
    }
    memcpy(owner, bytes, 32);
    owner[32] = 0;
    if (!strcmp(owner, id)) {
        code = refuse(e, APKG_CONFLICT,
                      "this update drawer belongs to this system; run "
                      "system-boot to apply its request",
                      work);
        goto done;
    }
    code = ak_lineage_read(ctx, s, &lineage);
    if (code)
        goto done;
    if (ak_lineage_has(&lineage, owner)) {
        code = refuse(e, APKG_CONFLICT,
                      "this update drawer belongs to this system under its "
                      "earlier identity; bind it with apkg root-renew ROOT "
                      "--stage-work WORK",
                      work);
        goto done;
    }
    /* A store bound to another path may still serve an installation there. */
    free(bytes);
    bytes = NULL;
    has = ak_exists(bound);
    if (has < 0 || (has && ak_read(bound, &bytes, &n, AK_PATH))) {
        code = APKG_IO;
        goto done;
    }
    if (has && (n != strlen(ctx->root) ||
#ifdef __AROS__
                strncasecmp((const char *)bytes, ctx->root, n)
#else
                memcmp(bytes, ctx->root, n)
#endif
                )) {
        code = refuse(e, APKG_CONFLICT,
                      "the installation that owns this update drawer was at "
                      "another path and may still use it; check that it is "
                      "gone, then delete the drawer by hand",
                      store);
        goto done;
    }
    /* An unbound store holds bytes only if an earlier engine left them
     * there; whose they are cannot be told, so they stay. */
    if (!has && (has = holds_files(store)) != 0) {
        code = has < 0 ? APKG_IO
                       : refuse(e, APKG_CONFLICT,
                                "the Store in this update drawer holds files "
                                "but no owner record (.apkg-owner); it is "
                                "left as it is",
                                store);
        goto done;
    }
    code = clear(work, pending, mirror, store, marker);
    if (code)
        refuse(e, code,
               "cannot remove all of the update drawer's contents; repeat "
               "the command",
               work);
done:
    if (lock) {
#ifdef __AROS__
        pkg_fs_unlock_root(lock);
#else
        pkg_fs_unlock_dir(lock);
#endif
    }
    free(bytes);
    ak_lineage_free(&lineage);
    apkg_snapshot_free(s);
    apkg_close(ctx);
    return code;
}
