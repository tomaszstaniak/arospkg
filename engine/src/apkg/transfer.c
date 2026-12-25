/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "pkg_fs.h"
#include <inttypes.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static apkg_status cache_dir(apkg_ctx *ctx, char out[AK_PATH]) {
    struct stat st;
    char parent[AK_PATH];
    if (!ak_physical(ctx->anchor, &ctx->binding))
        return APKG_STALE;
    apkg_status claim = ak_store_claim(ctx);
    if (claim)
        return claim;
    if (ak_store_path(ctx, "archives", out))
        return ak_layout_errno_status(APKG_LIMIT);
    if (pkg_fs_lstat(out, &st)) {
        if (errno != ENOENT)
            return APKG_IO;
        if (mkdir(out, 0700) && errno != EEXIST)
            return APKG_IO;
        if (pkg_fs_lstat(out, &st))
            return APKG_IO;
        if (ak_parent(out, parent))
            return APKG_INVALID;
        if (ak_sync_dir(parent))
            return APKG_IO;
    }
    if (!S_ISDIR(st.st_mode) || st.st_mode & 0077)
        return APKG_UNSUPPORTED;
#ifndef __AROS__
    if (st.st_uid != geteuid())
        return APKG_UNSUPPORTED;
#endif
    return APKG_OK;
}
#define FILE_CHUNK 262144u
/* Verify what was read/copied in fixed chunks. A cached object is never
 * trusted by its filename and a failed read does not replace it. */
static apkg_status file_bytes_with(unsigned char *buffer, const char *path,
                                   int output, uint64_t expected,
                                   const unsigned char wanted[32],
                                   ak_import_progress *progress,
                                   const apkg_observer *observer) {
    pkg_fs_reader in;
    struct stat before, after;
    unsigned char digest[32];
    struct pkg_sha256 hash;
    uint64_t total = 0;
    apkg_status code = APKG_OK;
    if (pkg_fs_reader_open(&in, path, NULL, &before))
        return errno == ENOENT ? APKG_NOT_FOUND : errno == ELOOP ? APKG_INVALID : APKG_IO;
    if (before.st_size < 0) {
        code = APKG_IO;
        goto done;
    }
    if ((uint64_t)before.st_size != expected) {
        code = APKG_INTEGRITY;
        goto done;
    }
    pkg_sha256_init(&hash);
    for (;;) {
        if (ak_cancelled(observer)) {
            code = APKG_CANCELLED;
            goto done;
        }
        ssize_t count = pkg_fs_reader_read(&in, buffer, (size_t)FILE_CHUNK);
        if (count < 0) {
            code = APKG_IO;
            goto done;
        }
        if (!count)
            break;
        if ((uint64_t)count > expected - total) {
            code = APKG_INTEGRITY;
            goto done;
        }
        total += (uint64_t)count;
        pkg_sha256_update(&hash, buffer, (size_t)count);
        if (output >= 0) {
            size_t offset = 0;
            while (offset < (size_t)count) {
                ssize_t n =
                    write(output, buffer + offset, (size_t)count - offset);
                if (n < 0 && errno == EINTR)
                    continue;
                if (n <= 0) {
                    code = APKG_IO;
                    goto done;
                }
                offset += (size_t)n;
            }
        }
        if (progress) {
            code = ak_import_tick(progress, (uint64_t)count);
            if (code)
                goto done;
        }
    }
    if (pkg_fs_reader_stat(&in, &after) || before.st_dev != after.st_dev ||
        before.st_ino != after.st_ino || before.st_size != after.st_size ||
        total != expected) {
        code = APKG_STALE;
        goto done;
    }
    pkg_sha256_final(&hash, digest);
    if (memcmp(digest, wanted, 32))
        code = APKG_INTEGRITY;
done:
    if (pkg_fs_reader_close(&in) && !code)
        code = APKG_IO;
    return code;
}
static int keep_rejected;
static char rejected[1400];
void apkg_client_keep_rejected(int on) {
    keep_rejected = on;
    rejected[0] = 0;
}
const char *apkg_client_rejected(void) { return *rejected ? rejected : NULL; }
void ak_rejected(const char *temp, const char *directory, const char *sha, uint64_t size) {
    char kept[AK_PATH], leaf[96], one[65] = "(read error)", two[65] = "(read error)";
    unsigned char head[64];
    size_t n;
    uint64_t first = 0, second = 0;
    snprintf(leaf, sizeof leaf, "%s.rejected", sha);
    if (!keep_rejected || ak_path(kept, directory, leaf) || (ak_exists(kept) == 1 && unlink(kept)) ||
        ak_publish(temp, kept)) {
        unlink(temp);
        return;
    }
    if (ak_stream_hash(kept, &first, one, head, &n))
        strcpy(one, "(read error)");
    /* A second read that differs points at the disk or its driver. */
    if (ak_stream_hash(kept, &second, two, head, &n))
        strcpy(two, "(read error)");
    snprintf(rejected, sizeof rejected,
             "Kept the rejected download for diagnosis. It was NOT installed.\n"
             "  file      %.900s\n"
             "  size      %" PRIu64 " bytes (expected: %" PRIu64 ")\n"
             "  expected  %s\n"
             "  disk      %s\n"
             "  re-read   %s (%" PRIu64 " bytes read)\n",
             kept, first, size, sha, one, two, second);
}
/* Heap buffer: AROS task stacks have no guard page. */
static apkg_status file_bytes(const char *path, int output, uint64_t expected,
                              const unsigned char wanted[32],
                              ak_import_progress *progress,
                              const apkg_observer *observer) {
    unsigned char *buffer = malloc(FILE_CHUNK);
    apkg_status code;
    if (!buffer)
        return APKG_NOMEM;
    code = file_bytes_with(buffer, path, output, expected, wanted, progress,
                           observer);
    free(buffer);
    return code;
}
/* The import counts the archive it admits under an operation of its own. The
 * caller watches one operation, so each count goes on as a step of the fetch
 * it belongs to: storing thousands of objects takes longer than reading them,
 * and says how far it is. */
static apkg_event_action relay(void *user, const apkg_event *event) {
    ak_import_progress *fetch = user;
    apkg_event step = *event;
    if (!fetch->observer->event)
        return APKG_CONTINUE;
    step.operation_id = fetch->operation_id;
    step.sequence = ++fetch->sequence;
    step.phase = fetch->phase;
    step.subject.data = fetch->subject;
    step.subject.size = strlen(fetch->subject);
    return fetch->observer->event(fetch->observer->user, &step);
}
apkg_status apkg_channel_fetch(apkg_ctx *ctx, const apkg_channel *channel,
                               uint64_t index, const apkg_observer *observer,
                               apkg_package **out, apkg_error **error) {
    return ak_channel_fetch(ctx, channel, index, 0, observer, out, error);
}
/* The entry's archive, written to fd: as the channel has it, or again from the
 * author's own archive when the channel says where that is. The caller checks
 * the bytes. Asking for an archive that is not there costs a request, and one
 * more at the channel's own address. Shared channels leave out the archives
 * of applications, so there the author's comes first. */
static apkg_status archive_write(apkg_ctx *ctx, const apkg_package *selected, const char *endpoint, int remote,
                                 const char *directory, const char *sha, const apkg_channel_entry_view *row, int fd,
                                 ak_import_progress *progress, const apkg_observer *observer, apkg_error **error) {
    const ak_json *j = &selected->json;
    int author_first = remote && !ak_equal(j, ak_member(j, ak_member(j, 0, "body"), "kind"), "system");
    apkg_status code = APKG_NOT_FOUND, refused = APKG_NOT_FOUND;
    char leaf[128], source[AK_PATH];
    for (int step = 0; step < 2; step++) {
        ak_import_progress before = *progress;
        if (step && (lseek(fd, 0, SEEK_SET) < 0 || ftruncate(fd, 0)))
            return APKG_IO;
        if (step == !author_first)
            code = ak_upstream_fetch(ctx, endpoint, remote, directory, sha, row->archive_bytes, fd, selected->raw,
                                     selected->signature, progress, observer, error);
        else {
            snprintf(leaf, sizeof leaf, "archives/%s.pkg", sha);
            if (remote) {
                code = ak_http_path(endpoint, leaf, source);
                if (!code)
                    code = ak_http_get(source, row->archive_bytes, fd, NULL, NULL, progress);
            } else
                code = ak_path(source, endpoint, leaf) ? APKG_LIMIT
                                                       : file_bytes(source, fd, row->archive_bytes,
                                                                    row->archive_digest.bytes, progress, observer);
        }
        /* The author's archive may be gone or changed while the channel has
         * its own copy; if not, the first refusal is the one to tell. */
        if (!code || code == APKG_CANCELLED || code == APKG_IO || code == APKG_NOMEM ||
            (!author_first && code != APKG_NOT_FOUND))
            break;
        if (!step) {
            refused = code;
            progress->completed = before.completed;
            progress->total = before.total;
        }
    }
    if (!code && error) {
        apkg_error_free(*error);
        *error = NULL;
    }
    if (code == APKG_NOT_FOUND && refused != APKG_NOT_FOUND)
        code = refused;
    if (code == APKG_NOT_FOUND && error && !*error)
        ak_fail(error, code, "the channel offers neither this archive nor the author's archive it is built from", sha);
    return code;
}
/* `planned` as in ak_package_import. */
apkg_status ak_channel_fetch(apkg_ctx *ctx, const apkg_channel *channel,
                             uint64_t index, int planned,
                             const apkg_observer *observer,
                             apkg_package **out, apkg_error **error) {
    const apkg_channel_entry_view *row = NULL;
    const char *endpoint = NULL;
    int remote = 0, fd = -1, published = 0;
    char directory[AK_PATH] = "", archive[AK_PATH], temp[AK_PATH] = "", leaf[128], sha[65];
    apkg_package *selected = NULL, *actual = NULL, *rechecked = NULL;
    apkg_status code;
    ak_import_progress progress = {0};
    apkg_observer silent = {0};
    if (error)
        *error = NULL;
    if (!out)
        return APKG_INVALID;
    *out = NULL;
    if (!ctx || !channel)
        return APKG_INVALID;
    if (ctx->mode != APKG_WRITE)
        return APKG_POLICY;
    if (ak_cancelled(observer))
        return APKG_CANCELLED;
    if (observer)
        silent.cancel = observer->cancel;
    code = apkg_channel_entry_at(channel, index, &row, error);
    if (code)
        goto done;
    code = ak_channel_source(channel, &endpoint, &remote);
    if (code)
        goto done;
    progress.observer = observer;
    progress.total = row->archive_bytes;
    progress.subject = endpoint;
    progress.has_phase = 1;
    progress.phase = APKG_PHASE_CHECK;
    if (observer && pkg_fs_random(progress.operation_id.bytes, 16)) {
        code = APKG_IO;
        goto done;
    }
    code = ak_import_tick(&progress, 0);
    if (code)
        goto done;
    code = ak_channel_select(ctx, channel, index, &silent, &selected, error);
    if (code)
        goto done;
    code = cache_dir(ctx, directory);
    if (code)
        goto done;
    ak_tohex(row->archive_digest.bytes, 32, sha);
    snprintf(leaf, sizeof leaf, "%s.pkg", sha);
    if (ak_path(archive, directory, leaf)) {
        code = APKG_LIMIT;
        goto done;
    }
    int exists = ak_exists(archive);
    if (exists < 0) {
        code = APKG_IO;
        goto done;
    }
    /* Kept from before: read and compared, not downloaded. */
    if (exists)
        progress.message = APKG_CACHED_ARCHIVE;
    else
        progress.phase = APKG_PHASE_FETCH;
    code = ak_import_tick(&progress, 0);
    if (code)
        goto done;
    if (exists) {
        code = file_bytes(archive, -1, row->archive_bytes,
                          row->archive_digest.bytes, &progress, observer);
        if (code)
            goto done;
        ak_whole_note(ctx, archive, sha);
    } else {
        unsigned char random[16];
        char id[33];
        if (pkg_fs_random(random, sizeof random)) {
            code = APKG_IO;
            goto done;
        }
        ak_tohex(random, 16, id);
        snprintf(leaf, sizeof leaf, ".incoming.%s", id);
        if (ak_path(temp, directory, leaf)) {
            code = APKG_LIMIT;
            goto done;
        }
        fd = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0) {
            code = APKG_IO;
            goto done;
        }
        code = archive_write(ctx, selected, endpoint, remote, directory, sha, row, fd, &progress, observer, error);
        if (code)
            goto done;
        if (ak_fault(1101) || fsync(fd)) {
            code = APKG_IO;
            goto done;
        }
        if (close(fd)) {
            fd = -1;
            code = APKG_IO;
            goto done;
        }
        fd = -1;
        code = file_bytes(temp, -1, row->archive_bytes,
                          row->archive_digest.bytes, NULL, observer);
        if (code)
            goto done;
        ak_whole_note(ctx, temp, sha);
    }
    progress.phase = APKG_PHASE_CHECK;
    progress.message = NULL;
    progress.completed = 0;
    code = ak_import_tick(&progress, 0);
    if (code)
        goto done;
    if (exists)
        ak_archive_used(archive);
    const char *input = exists ? archive : temp;
    apkg_text path = {input, strlen(input)};
    apkg_observer admitted = {relay, &progress, silent.cancel};
    code = ak_package_import(ctx, path, planned, observer ? &admitted : &silent,
                             &actual, error);
    if (code)
        goto done;
    if (memcmp(actual->digest.bytes, row->descriptor_digest.bytes, 32) ||
        strcmp(actual->raw, selected->raw) ||
        strcmp(actual->signature, selected->signature)) {
        code = APKG_INTEGRITY;
        goto done;
    }
    /* The archive that was read is the archive that was verified. */
    code = ak_whole(ctx, input, sha)
               ? APKG_OK
               : file_bytes(input, -1, row->archive_bytes,
                            row->archive_digest.bytes, NULL, observer);
    if (code)
        goto done;
    code = ak_channel_select(ctx, channel, index, &silent, &rechecked, error);
    if (code)
        goto done;
    if (ak_cancelled(observer)) {
        code = APKG_CANCELLED;
        goto done;
    }
    if (selected->origin) {
        actual->origin = ak_copy(selected->origin, strlen(selected->origin));
        if (!actual->origin) {
            code = APKG_NOMEM;
            goto done;
        }
    }
    if (!exists) {
        if (ak_fault(1102)) {
            code = APKG_IO;
            goto done;
        }
        if (ak_publish(temp, archive)) {
            if (errno != EEXIST) {
                code = APKG_IO;
                goto done;
            }
            code = file_bytes(archive, -1, row->archive_bytes,
                              row->archive_digest.bytes, NULL, observer);
            if (code)
                goto done;
        } else
            published = 1;
    }
    if (ak_fault(1103) || ak_sync_dir(directory)) {
        code = APKG_IO;
        goto done;
    }
    *out = actual;
    actual = NULL;
    code = APKG_OK;
done:;
    /* The reason a write failed, before the cleanup below changes errno. */
    int failure = errno;
    if (fd >= 0)
        close(fd);
    if (*temp && !published) {
        if (code == APKG_INTEGRITY)
            ak_rejected(temp, directory, sha, row->archive_bytes);
        else
            unlink(temp);
    }
    apkg_package_free(selected);
    apkg_package_free(actual);
    apkg_package_free(rechecked);
    /* AROS does not always say ENOSPC for a full volume: ask it. */
    int full = code == APKG_IO && failure == ENOSPC;
    if (code == APKG_IO && !full && *directory && row) {
        unsigned long long left = 0, unit = 0;
        if (!pkg_fs_free_bytes(directory, &left, &unit))
            full = left < (unsigned long long)row->archive_bytes + unit + 65536u;
    }
    if (code && error && !*error)
        ak_fail(error, code, "selected channel archive refused",
                full ? "too little free space on the volume for the package's "
                       "archive; nothing was changed"
                     : "");
    return code;
}

/* A kept archive that is not what its name says goes: 1 when one did. */
int ak_archive_discard(apkg_ctx *ctx, const apkg_channel *channel, uint64_t index) {
    const apkg_channel_entry_view *row = NULL;
    char directory[AK_PATH], archive[AK_PATH], sha[65], leaf[80];
    if (apkg_channel_entry_at(channel, index, &row, NULL) || cache_dir(ctx, directory))
        return 0;
    ak_tohex(row->archive_digest.bytes, 32, sha);
    snprintf(leaf, sizeof leaf, "%s.pkg", sha);
    return !ak_path(archive, directory, leaf) && ak_exists(archive) == 1 &&
           file_bytes(archive, -1, row->archive_bytes, row->archive_digest.bytes, NULL, NULL) == APKG_INTEGRITY &&
           !unlink(archive);
}

/* ---- restoring objects a root already approved ------------------------ */

static int digest_order(const void *a, const void *b) { return strcmp(a, b); }
static apkg_status channel_document(apkg_ctx *ctx, const char *endpoint,
                                    const apkg_observer *observer,
                                    unsigned char **document, size_t *size) {
    char path[AK_PATH], member[128];
    unsigned char *reference = NULL;
    size_t rn = 0;
    ak_import_progress progress = {0};
    apkg_status code;
    progress.observer = observer;
    progress.unknown_total = 1;
    progress.total = (uint64_t)ctx->object_max + 130;
    if (observer && pkg_fs_random(progress.operation_id.bytes, 16))
        return APKG_IO;
    if (ak_http_url(endpoint)) {
        code = ak_http_path(endpoint, "current", path);
        if (!code)
            code = ak_http_get(path, 65, -1, &reference, &rn, &progress);
    } else
        code = ak_path(path, endpoint, "current")
                   ? APKG_LIMIT
                   : ak_read(path, &reference, &rn, 65) ? APKG_NOT_FOUND
                                                         : APKG_OK;
    if (!code && (rn != 65 || reference[64] != '\n'))
        code = APKG_INVALID;
    if (!code) {
        unsigned char digest[32];
        reference[64] = 0;
        if (ak_hex((char *)reference, digest, 32))
            code = APKG_INVALID;
    }
    if (!code) {
        snprintf(member, sizeof member, "snapshots/%s/channel.json",
                 (char *)reference);
        if (ak_http_url(endpoint)) {
            code = ak_snapshot_get(endpoint, (char *)reference, 0,
                                   ctx->object_max, document, size, &progress);
        } else if (ak_path(path, endpoint, member))
            code = APKG_LIMIT;
        else if (ak_read(path, document, size, ctx->object_max))
            code = errno == ENOMEM ? APKG_NOMEM : APKG_NOT_FOUND;
    }
    free(reference);
    return code;
}
/* Make every object of one approved descriptor present and whole again: a
 * corrupt object is dropped, inline bytes are written back from the
 * descriptor itself, and the rest comes from the archive the channel at
 * `endpoint` offers for exactly this descriptor. The channel is only a place
 * to find bytes: what is admitted is checked against the digests the root
 * approved, so this works on a pending root, where nothing new may be
 * planned. Without an endpoint only the first two happen. */
apkg_status ak_objects_restore(apkg_ctx *ctx, const ak_json *j, int descriptor,
                               const char *endpoint,
                               const apkg_observer *observer, apkg_error **e) {
    int files = ak_member(j, ak_member(j, descriptor, "body"), "files");
    char (*wanted)[65] = NULL, path[AK_PATH], archive[AK_PATH], temp[AK_PATH] = "";
    size_t count = 0, capacity = 0, restored = 0, dn = 0;
    unsigned char *document = NULL;
    ak_json channel = {0};
    apkg_status code = APKG_OK;
    if (ctx->mode != APKG_WRITE)
        return APKG_POLICY;
    if (files < 0)
        return APKG_INVALID;
    for (size_t f = (size_t)files + 1; f < j->tokens[files].next && !code;
         f = j->tokens[f].next) {
        char sha[65];
        uint64_t size;
        apkg_status held;
        if (!ak_equal(j, ak_member(j, (int)f, "type"), "file"))
            continue;
        if (ak_cancelled(observer)) {
            code = APKG_CANCELLED;
            break;
        }
        if (ak_string(j, ak_member(j, (int)f, "sha256"), sha, sizeof sha) ||
            ak_u64(j, ak_member(j, (int)f, "size"), &size)) {
            code = APKG_INVALID;
            break;
        }
        held = ak_blob_check(ctx, sha, size, NULL);
        if (held == APKG_OK)
            continue;
        if (held == APKG_INTEGRITY) {
            /* Ours, by its name in our store, and not what it claims. */
            if (ak_blob_path(ctx, sha, path) || unlink(path)) {
                code = APKG_IO;
                break;
            }
        } else if (held != APKG_NOT_FOUND) {
            code = held;
            break;
        }
        if (ak_member(j, (int)f, "data") >= 0) {
            code = ak_blob_inline(ctx, j, (int)f);
            continue;
        }
        if (count == capacity) {
            size_t grown = capacity ? capacity * 2 : 64;
            char (*next)[65] = calloc(grown, 65);
            if (!next) {
                code = APKG_NOMEM;
                break;
            }
            if (count)
                memcpy(next, wanted, count * 65);
            free(wanted);
            wanted = next;
            capacity = grown;
        }
        strcpy(wanted[count++], sha);
    }
    if (code || !count)
        goto done;
    if (!endpoint) {
        code = ak_fail(e, APKG_NOT_FOUND,
                       "files of this package are missing from the store, and no channel was given to download them from",
                       wanted[0]);
        goto done;
    }
    /* Several files may share one missing blob. The archive stores and
     * restores one object per digest. */
    qsort(wanted, count, 65, digest_order);
    size_t unique = 1;
    for (size_t i = 1; i < count; ++i) {
        if (!strcmp(wanted[i], wanted[unique - 1]))
            continue;
        if (unique != i)
            memcpy(wanted[unique], wanted[i], 65);
        ++unique;
    }
    count = unique;
    code = channel_document(ctx, endpoint, observer, &document, &dn);
    if (!code && ak_json_parse(document, dn, &channel))
        code = APKG_INVALID;
    if (!code) {
        int entries = ak_member(&channel, ak_member(&channel, 0, "body"),
                                "entries"),
            found = -1;
        size_t length = j->tokens[descriptor].end - j->tokens[descriptor].start;
        if (entries >= 0 && channel.tokens[entries].type == '[')
            for (size_t i = (size_t)entries + 1;
                 i < channel.tokens[entries].next; i = channel.tokens[i].next) {
                int d = ak_member(&channel, (int)i, "descriptor");
                if (d >= 0 &&
                    channel.tokens[d].end - channel.tokens[d].start == length &&
                    !memcmp(channel.text + channel.tokens[d].start,
                            j->text + j->tokens[descriptor].start, length))
                    found = ak_member(&channel, (int)i, "archive");
            }
        char sha[65];
        uint64_t size = 0;
        unsigned char digest[32];
        if (found < 0)
            code = ak_fail(e, APKG_NOT_FOUND,
                           "the channel no longer offers this build, so its missing files cannot be downloaded",
                           endpoint);
        else if (ak_string(&channel, ak_member(&channel, found, "sha256"), sha,
                           sizeof sha) ||
                 ak_hex(sha, digest, 32) ||
                 ak_u64(&channel, ak_member(&channel, found, "size"), &size))
            code = APKG_INVALID;
        if (!code) {
            char leaf[128];
            snprintf(leaf, sizeof leaf, "archives/%s.pkg", sha);
            int local = !ak_http_url(endpoint), present = 0;
            if (local) {
                if (ak_path(archive, endpoint, leaf))
                    code = APKG_LIMIT;
                else if ((present = ak_exists(archive)) < 0)
                    code = APKG_IO;
            }
            if (!code && !present) {
                /* Fetched into the archive cache under a transfer name and
                 * removed again: only its objects are wanted. */
                unsigned char random[16];
                char id[33], directory[AK_PATH], url[AK_PATH];
                ak_import_progress progress = {0};
                int fd = -1;
                progress.observer = observer;
                progress.total = size;
                progress.subject = endpoint;
                progress.has_phase = 1;
                progress.phase = APKG_PHASE_FETCH;
                code = cache_dir(ctx, directory);
                if (!code && (pkg_fs_random(random, 16) ||
                              (observer &&
                               pkg_fs_random(progress.operation_id.bytes, 16))))
                    code = APKG_IO;
                if (!code) {
                    char name[64];
                    ak_tohex(random, 16, id);
                    snprintf(name, sizeof name, ".incoming.%s", id);
                    if (ak_path(temp, directory, name))
                        code = APKG_LIMIT;
                }
                if (!code && !local)
                    code = ak_http_path(endpoint, leaf, url);
                if (!code &&
                    (fd = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0600)) < 0)
                    code = APKG_IO;
                if (!code)
                    code = local ? APKG_NOT_FOUND
                                 : ak_http_get(url, size, fd, NULL, NULL,
                                               &progress);
                /* Or written again from the author's archive. */
                if (code == APKG_NOT_FOUND)
                    code = ak_upstream_fetch(ctx, endpoint, !local, directory,
                                             sha, size, fd, NULL, NULL, &progress,
                                             observer, e);
                if (fd >= 0 && (fsync(fd) | close(fd)) && !code)
                    code = APKG_IO;
                strcpy(archive, temp);
            }
        }
        if (!code)
            code = ak_archive_restore(ctx, archive, (const char (*)[65])wanted,
                                      count, &restored);
        if (!code && restored != count)
            code = ak_fail(e, APKG_INTEGRITY,
                           "the channel's archive does not contain all missing files",
                           endpoint);
    }
done:
    if (*temp)
        unlink(temp);
    free(document);
    free(wanted);
    ak_json_free(&channel);
    if (code && e && !*e)
        ak_fail(e, code, "the package's missing files could not be restored", "");
    return code;
}
/* The objects the pending transaction of this root still has to place. */
apkg_status ak_pending_restore(apkg_ctx *ctx, const char *endpoint,
                               const apkg_observer *observer, apkg_error **e) {
    char txn[AK_PATH], path[AK_PATH], name[256];
    unsigned char *raw = NULL;
    size_t n = 0;
    ak_json plan = {0};
    int body, system, installed;
    apkg_status code = APKG_OK;
    if (ak_root_data_path(ctx->root, "transaction", txn, 0) ||
        ak_path(path, txn, "plan"))
        return APKG_NOT_FOUND;
    if (ak_read(path, &raw, &n, ctx->object_max))
        return errno == ENOENT ? APKG_NOT_FOUND : APKG_IO;
    if (ak_json_parse(raw, n, &plan) || !ak_object(&plan, "plan")) {
        free(raw);
        ak_json_free(&plan);
        return APKG_INVALID;
    }
    body = ak_member(&plan, 0, "body");
    system = ak_member(&plan, body, "system");
    installed = ak_member(
        &plan, ak_member(&plan, ak_member(&plan, body, "new_state"), "body"),
        "installed");
    if (system >= 0 && installed >= 0)
        for (size_t r = (size_t)system + 1;
             r < plan.tokens[system].next && !code; r = plan.tokens[r].next) {
            if (ak_string(&plan, ak_member(&plan, (int)r, "name"), name,
                          sizeof name)) {
                code = APKG_INVALID;
                break;
            }
            for (size_t i = (size_t)installed + 1;
                 i < plan.tokens[installed].next && !code;
                 i = plan.tokens[i].next) {
                int d = ak_member(&plan, (int)i, "descriptor");
                if (ak_equal(&plan,
                             ak_member(&plan, ak_member(&plan, d, "body"),
                                       "name"),
                             name))
                    code = ak_objects_restore(ctx, &plan, d, endpoint, observer,
                                              e);
            }
        }
    free(raw);
    ak_json_free(&plan);
    return code;
}

