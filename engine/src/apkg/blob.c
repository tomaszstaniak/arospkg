/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "pkg_application.h"
#include "pkg_fs.h"
#include "pkg_target.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define AK_CHUNK 262144u
#define AK_WHOLE_MIN 1048576u /* smaller files are read again */
/* What names a file for ak_whole: the object number of its volume, with size
 * and date. Without an object number (AROS's FAT) only the path, the size and
 * the date would be left, and those do not show that the contents are the
 * same: such a file is read again each time. The numbers are those of
 * identity.c, as AROS's own stat gives a hash of the path. 1: *id is set. */
static int whole_id(const char *path, struct pkg_fs_id *id) {
    ak_identity st;
    if (ak_lstat(path, &st) || !S_ISREG(st.metadata.st_mode) || st.by_path ||
        !ak_identity_known(&st) || pkg_fs_identity(path, id) || !id->exists)
        return 0;
    id->dev = st.st_dev;
    id->ino = st.st_ino;
    return 1;
}
int ak_whole(const apkg_ctx *c, const char *path, const char *sha) {
    struct pkg_fs_id now;
    if (!whole_id(path, &now))
        return 0;
    for (size_t i = 0; i < sizeof c->whole / sizeof c->whole[0]; i++) {
        const struct ak_whole *w = &c->whole[i];
        if (w->id.exists && !strcmp(w->sha, sha) && w->id.dev == now.dev &&
            w->id.ino == now.ino && w->id.size == now.size &&
            w->id.mtime_s == now.mtime_s && w->id.mtime_ns == now.mtime_ns)
            return 1;
    }
    return 0;
}
void ak_whole_note(apkg_ctx *c, const char *path, const char *sha) {
    struct ak_whole *w = &c->whole[c->whole_next];
    struct pkg_fs_id now;
    if (strlen(sha) != 64 || !whole_id(path, &now) ||
        now.size < AK_WHOLE_MIN || ak_whole(c, path, sha))
        return;
    w->id = now;
    strcpy(w->sha, sha);
    c->whole_next = (c->whole_next + 1) % (sizeof c->whole / sizeof c->whole[0]);
}
static apkg_status io_status(void) {
    return errno == ENOMEM ? APKG_NOMEM : APKG_IO;
}
/* A descriptor, for callers that take their bytes from archives too. */
static int regular_open(const char *path) {
    struct stat st;
    int flags = O_RDONLY, fd;
    if (pkg_fs_path_is_link(path) != 0) {
        errno = ELOOP;
        return -1;
    }
#ifdef O_NONBLOCK
    flags |= O_NONBLOCK;
#endif
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    fd = open(path, flags);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    return fd;
}
/* Who is told of every file read or copied and of its bytes: apkg --progress
 * (progress.h). Set before a command's work and by a process of its own
 * only; in PkgManager nothing is set. */
static void (*work_told)(void *, int, uint64_t);
static void *work_user;
void ak_work_watch(void (*told)(void *, int, uint64_t), void *user) {
    work_told = told;
    work_user = user;
}
static void work(int file, uint64_t bytes) {
    if (work_told)
        work_told(work_user, file, bytes);
}
static apkg_status ak_stream_hash_with(unsigned char *buffer, const char *path, const struct stat *seen, uint64_t *size, char hex[65], unsigned char head[64], size_t *head_size) {
    unsigned char digest[32];
    struct pkg_sha256 hash;
    uint64_t total = 0;
    struct stat before, after;
    pkg_fs_reader in;
    if (pkg_fs_reader_open(&in, path, seen, &before))
        return errno == ENOENT ? APKG_NOT_FOUND : io_status();
    if (before.st_size < 0) {
        pkg_fs_reader_close(&in);
        return APKG_IO;
    }
    pkg_sha256_init(&hash);
    *head_size = 0;
    for (;;) {
        ssize_t n = pkg_fs_reader_read(&in, buffer, AK_CHUNK);
        if (n < 0) {
            pkg_fs_reader_close(&in);
            return APKG_IO;
        }
        if (!n)
            break;
        if ((uint64_t)n > UINT64_MAX - total) {
            pkg_fs_reader_close(&in);
            return APKG_LIMIT;
        }
        if (*head_size < 64) {
            size_t take = 64 - *head_size;
            if (take > (size_t)n)
                take = (size_t)n;
            memcpy(head + *head_size, buffer, take);
            *head_size += take;
        }
        total += (uint64_t)n;
        pkg_sha256_update(&hash, buffer, (size_t)n);
        work(0, (uint64_t)n);
    }
    work(1, 0);
    if (pkg_fs_reader_stat(&in, &after) || before.st_dev != after.st_dev ||
        before.st_ino != after.st_ino || before.st_size != after.st_size ||
        total != (uint64_t)after.st_size) {
        pkg_fs_reader_close(&in);
        return APKG_STALE;
    }
    if (pkg_fs_reader_close(&in))
        return APKG_IO;
    pkg_sha256_final(&hash, digest);
    ak_tohex(digest, 32, hex);
    *size = total;
    return APKG_OK;
}
/* The I/O buffer is heap memory: an AROS task stack has no guard
 * page, and these calls nest under deep tree walks. */
#ifdef APKG_TESTING
/* How many files were read for their hash alone since the last reset. */
static unsigned hashed;
unsigned apkg_test_hashed(int reset) {
    unsigned n = hashed;
    if (reset)
        hashed = 0;
    return n;
}
#endif
apkg_status ak_stream_hash(const char *path, uint64_t *size, char hex[65],
                           unsigned char head[64], size_t *head_size) {
    return ak_stream_hash_seen(path, NULL, size, hex, head, head_size);
}
apkg_status ak_stream_hash_seen(const char *path, const struct stat *seen, uint64_t *size,
                                char hex[65], unsigned char head[64], size_t *head_size) {
    unsigned char *buffer = malloc(AK_CHUNK);
    apkg_status code;
#ifdef APKG_TESTING
    hashed++;
#endif
    if (!buffer)
        return APKG_NOMEM;
    code = ak_stream_hash_with(buffer, path, seen, size, hex, head, head_size);
    free(buffer);
    return code;
}
/* On AROS a flush writes back the whole volume: where one follows for the
 * drawer anyway, one for each file before it only repeats it. */
#ifdef __AROS__
#define FLUSH_IS_VOLUME 1
#else
#define FLUSH_IS_VOLUME 0
#endif
static apkg_status store_dir(apkg_ctx *c, char *out, int create) {
    struct stat st;
    if (!ak_physical(c->anchor, &c->binding))
        return APKG_STALE;
    apkg_status claim = create ? ak_store_claim(c) : APKG_OK;
    if (claim)
        return claim;
    if (ak_store_path(c, "objects", out))
        return ak_layout_errno_status(APKG_LIMIT);
    if (pkg_fs_lstat(out, &st)) {
        if (errno != ENOENT)
            return APKG_IO;
        if (!create)
            return APKG_NOT_FOUND;
        if (c->mode != APKG_WRITE)
            return APKG_POLICY;
        if (mkdir(out, 0700) && errno != EEXIST)
            return APKG_IO;
        if (pkg_fs_lstat(out, &st))
            return APKG_IO;
    }
    if (!S_ISDIR(st.st_mode) || pkg_fs_path_is_link(out) != 0)
        return APKG_UNSUPPORTED;
    if (create) {
        char parent[AK_PATH];
        if (ak_parent(out, parent))
            return APKG_INVALID;
        if (ak_sync_dir(parent))
            return APKG_IO;
    }
    return APKG_OK;
}
/* The objects by name with their sizes. It answers only whether an object
 * is there: its bytes are read and hashed wherever they are used. */
typedef struct {
    char sha[65];
    uint64_t size;
} object_row;
struct ak_objects_list {
    object_row *rows;
    size_t count, room;
};
static int by_sha(const void *a, const void *b) {
    return strcmp(((const object_row *)a)->sha, ((const object_row *)b)->sha);
}
static void objects_list(apkg_ctx *c) {
    pkg_fs_entry *v;
    size_t n;
    unsigned char digest[32];
    struct ak_objects_list *l;
    if (pkg_fs_entries(c->objects, &v, &n, c->memory_max / 4, NULL))
        return; /* asked one by one then */
    l = calloc(1, sizeof *l);
    if (l && (l->rows = malloc((n + 64) * sizeof *l->rows))) {
        l->room = n + 64;
        for (size_t i = 0; i < n; i++)
            if (strlen(v[i].name) == 64 && !ak_hex(v[i].name, digest, 32) && S_ISREG(v[i].st.st_mode)) {
                strcpy(l->rows[l->count].sha, v[i].name);
                l->rows[l->count++].size = (uint64_t)v[i].st.st_size;
            }
        if (l->count > 1)
            qsort(l->rows, l->count, sizeof *l->rows, by_sha);
        c->listed = l;
    } else
        free(l);
    pkg_fs_entries_free(v, n);
}
static size_t object_at(const struct ak_objects_list *l, const char *sha, int *there) {
    size_t low = 0, high = l->count;
    *there = 0;
    while (low < high && !*there) {
        size_t middle = low + (high - low) / 2;
        int order = strcmp(l->rows[middle].sha, sha);
        if (!order)
            low = middle, *there = 1;
        else if (order < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}
static void object_forget(apkg_ctx *c) {
    if (c->listed)
        free(c->listed->rows);
    free(c->listed);
    c->listed = NULL;
}
/* One of ours got its name. Without memory for it the list goes. */
static void object_added(apkg_ctx *c, const char *sha, uint64_t size) {
    struct ak_objects_list *l = c->listed;
    int there;
    if (!l)
        return;
    size_t at = object_at(l, sha, &there);
    if (there)
        return;
    if (l->count == l->room) {
        object_row *more = realloc(l->rows, (l->room *= 2) * sizeof *more);
        if (!more) {
            object_forget(c);
            return;
        }
        l->rows = more;
    }
    memmove(l->rows + at + 1, l->rows + at, (l->count - at) * sizeof *l->rows);
    strcpy(l->rows[at].sha, sha);
    l->rows[at].size = size;
    l->count++;
}
/* A store that is not there yet is not held: the first object makes it. */
void ak_objects_hold(apkg_ctx *c) {
    char dir[AK_PATH];
    ak_objects_release(c);
    if (!store_dir(c, dir, 0)) {
        strcpy(c->objects, dir);
        if (c->binding.by_path)
            objects_list(c);
    }
}
void ak_objects_release(apkg_ctx *c) {
    c->objects[0] = 0;
    object_forget(c);
}
apkg_status ak_blob_path(apkg_ctx *c, const char *sha, char *out) {
    char dir[AK_PATH];
    unsigned char digest[32];
    apkg_status code;
    if (!c || !sha || ak_hex(sha, digest, 32))
        return APKG_INVALID;
    if (*c->objects)
        return ak_path(out, c->objects, sha) ? APKG_LIMIT : APKG_OK;
    code = store_dir(c, dir, 0);
    if (code)
        return code;
    return ak_path(out, dir, sha) ? APKG_LIMIT : APKG_OK;
}
apkg_status ak_blob_check(apkg_ctx *c, const char *sha, uint64_t size,
                          const char *target) {
    char path[AK_PATH], actual[65];
    unsigned char head[64];
    size_t hn = 0;
    uint64_t n;
    int there = 1;
    apkg_status code = ak_blob_path(c, sha, path);
    if (code)
        return code;
    if (c->listed && (object_at(c->listed, sha, &there), !there))
        return APKG_NOT_FOUND;
    if (size >= AK_WHOLE_MIN && ak_whole(c, path, sha)) {
        int fd = regular_open(path);
        ssize_t got;
        struct stat st;
        if (fd < 0)
            return io_status();
        do
            got = read(fd, head, sizeof head);
        while (got < 0 && errno == EINTR);
        if (got < 0 || fstat(fd, &st)) {
            close(fd);
            return APKG_IO;
        }
        close(fd);
        if ((uint64_t)st.st_size != size)
            return APKG_INTEGRITY;
        hn = (size_t)got;
    } else {
        code = ak_stream_hash(path, &n, actual, head, &hn);
        if (code)
            return code;
        if (n != size || strcmp(actual, sha))
            return APKG_INTEGRITY;
        if (size >= AK_WHOLE_MIN)
            ak_whole_note(c, path, sha);
    }
    const char *cpu = pkg_application_binary_arch(head, hn);
    return target && *cpu && !pkg_target_cpu_matches(target, cpu) ? APKG_TARGET
                                                                  : APKG_OK;
}
apkg_status ak_blob_present(apkg_ctx *c, const char *sha, uint64_t size) {
    char path[AK_PATH];
    struct stat st;
    apkg_status code = ak_blob_path(c, sha, path);
    if (code)
        return code;
    if (c->listed) {
        int there;
        size_t at = object_at(c->listed, sha, &there);
        return !there ? APKG_NOT_FOUND : c->listed->rows[at].size != size ? APKG_INTEGRITY : APKG_OK;
    }
    if (pkg_fs_lstat(path, &st))
        return errno == ENOENT ? APKG_NOT_FOUND : APKG_IO;
    return !S_ISREG(st.st_mode) || (uint64_t)st.st_size != size ? APKG_INTEGRITY : APKG_OK;
}
static apkg_status temp_open(apkg_ctx *c, char *dir, char *path, int *out) {
    unsigned char random[16];
    char id[33], leaf[64];
    /* In a batch the first object has seen to the drawer; the end of the
     * batch sees to it once more before anything gets its name. */
    if (c->batch && c->batch->count && *c->objects)
        strcpy(dir, c->objects);
    else {
        apkg_status code = store_dir(c, dir, 1);
        if (code)
            return code;
        if (c->batch && !*c->objects) {
            ak_objects_hold(c);
            c->batch->holds = 1;
        }
    }
    if (c->mode != APKG_WRITE)
        return APKG_POLICY;
    if (pkg_fs_random(random, sizeof random))
        return APKG_IO;
    ak_tohex(random, 16, id);
    snprintf(leaf, sizeof leaf, ".incoming.%s", id);
    if (ak_path(path, dir, leaf))
        return APKG_LIMIT;
    *out = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    return *out < 0 ? APKG_IO : APKG_OK;
}
static int write_all(int fd, const unsigned char *p, size_t size) {
    while (size) {
        ssize_t n = write(fd, p, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += (size_t)n;
        size -= (size_t)n;
    }
    return 0;
}
/* The caller has bounded the source stream to exactly size bytes. A failed
 * import leaves only verified immutable objects; its private temp is removed.
 */
static apkg_status ak_blob_ingest_with(unsigned char *buffer, apkg_ctx *c, const char *sha, uint64_t size, int input, ak_import_progress *progress) {
    char dir[AK_PATH], temp[AK_PATH], final[AK_PATH], actual[65];
    int output = -1;
    unsigned char digest[32];
    uint64_t left = size;
    struct pkg_sha256 hash;
    apkg_status code;
    int retain = 0, held;
    unsigned char validate[32];
    if (!c || !sha || ak_hex(sha, validate, 32))
        return APKG_INVALID;
    /* An object the store already holds whole is not written a second time.
     * The stream is still read and hashed: a wrong one is refused. */
    held = c->mode == APKG_WRITE && ak_blob_present(c, sha, size) == APKG_OK &&
           ak_blob_check(c, sha, size, NULL) == APKG_OK;
    if (!held) {
        code = temp_open(c, dir, temp, &output);
        if (code)
            return code;
    }
    if (ak_fault(1001)) {
        code = APKG_IO;
        goto done;
    }
    pkg_sha256_init(&hash);
    while (left) {
        size_t take = left > AK_CHUNK ? AK_CHUNK : (size_t)left;
        ssize_t n = read(input, buffer, take);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            code = n < 0 ? APKG_IO : APKG_INTEGRITY;
            goto done;
        }
        pkg_sha256_update(&hash, buffer, (size_t)n);
        if (!held && write_all(output, buffer, (size_t)n)) {
            code = APKG_IO;
            goto done;
        }
        left -= (uint64_t)n;
        code = ak_import_tick(progress, (uint64_t)n);
        if (code)
            goto done;
    }
    pkg_sha256_final(&hash, digest);
    ak_tohex(digest, 32, actual);
    if (strcmp(actual, sha)) {
        code = APKG_INTEGRITY;
        goto done;
    }
    if (held)
        return ak_blob_check(c, sha, size, NULL);
    if (!(FLUSH_IS_VOLUME && c->batch) && fsync(output)) {
        code = APKG_IO;
        goto done;
    }
    if (ak_fault(1002)) {
        code = APKG_IO;
        goto done;
    }
    if (close(output)) {
        output = -1;
        code = APKG_IO;
        goto done;
    }
    output = -1;
    if (c->batch) {
        ak_blob_batch *b = c->batch;
        if (b->count == b->capacity) {
            size_t grown = b->capacity ? b->capacity * 2 : 64;
            ak_blob_pending *next = realloc(b->rows, grown * sizeof *next);
            if (!next) {
                code = APKG_NOMEM;
                goto done;
            }
            b->rows = next;
            b->capacity = grown;
        }
        ak_blob_pending *row = &b->rows[b->count++];
        memcpy(row->sha, actual, sizeof row->sha);
        snprintf(row->leaf, sizeof row->leaf, "%s", temp + strlen(dir) + 1);
        row->size = size;
        retain = 1;
        code = APKG_OK;
        goto done;
    }
    if (ak_path(final, dir, sha)) {
        code = APKG_LIMIT;
        goto done;
    }
    if (!ak_physical(c->anchor, &c->binding)) {
        code = APKG_STALE;
        goto done;
    }
    if (ak_publish(temp, final)) {
        /* Another context may have won; identical bytes are reusable, corrupt
         * or linked objects are never silently replaced. */
        object_forget(c);
        code = ak_blob_check(c, sha, size, NULL);
        if (!code && ak_sync_dir(dir))
            code = APKG_IO;
        goto done;
    }
    retain = 1;
    object_added(c, sha, size);
    if (size >= AK_WHOLE_MIN)
        ak_whole_note(c, final, sha);
    code = ak_fault(1003) || ak_sync_dir(dir) ? APKG_IO : APKG_OK;
done:
    if (output >= 0)
        close(output);
    if (!retain && !held)
        unlink(temp);
    return code;
}
void ak_blob_batch_begin(apkg_ctx *c, ak_blob_batch *batch) {
    memset(batch, 0, sizeof *batch);
    c->batch = batch;
}
apkg_status ak_blob_batch_end(apkg_ctx *c, apkg_status code) {
    ak_blob_batch *b = c->batch;
    char dir[AK_PATH], temp[AK_PATH], final[AK_PATH];
    size_t named = 0;
    c->batch = NULL;
    if (!b->count) {
        if (b->holds)
            ak_objects_release(c);
        free(b->rows);
        return code;
    }
    apkg_status there = store_dir(c, dir, 0);
    if (!code)
        code = there;
    /* The bytes reach the disk before any of them gets its name. */
    if (!code && ak_sync_dir(dir))
        code = APKG_IO;
    if (!code && !ak_physical(c->anchor, &c->binding))
        code = APKG_STALE;
    for (; !code && named < b->count; named++) {
        const ak_blob_pending *row = &b->rows[named];
        if (ak_path(temp, dir, row->leaf) || ak_path(final, dir, row->sha))
            code = APKG_LIMIT;
        else if (ak_publish(temp, final)) {
            /* As in ak_blob_ingest: the same bytes may be there already. */
            object_forget(c);
            code = ak_blob_check(c, row->sha, row->size, NULL);
            unlink(temp);
        } else
            object_added(c, row->sha, row->size);
        if (code)
            break;
    }
    if (!code && (ak_fault(1003) || ak_sync_dir(dir)))
        code = APKG_IO;
    if (!there)
        for (; named < b->count; named++)
            if (!ak_path(temp, dir, b->rows[named].leaf))
                unlink(temp);
    if (b->holds)
        ak_objects_release(c);
    free(b->rows);
    return code;
}
/* The I/O buffer is heap memory: an AROS task stack has no guard
 * page, and these calls nest under deep tree walks. */
apkg_status ak_blob_ingest(apkg_ctx *c, const char *sha, uint64_t size,
                           int input, ak_import_progress *progress) {
    unsigned char *buffer = malloc(AK_CHUNK);
    apkg_status code;
    if (!buffer)
        return APKG_NOMEM;
    code = ak_blob_ingest_with(buffer, c, sha, size, input, progress);
    free(buffer);
    return code;
}
static apkg_status ak_blob_inline_with(unsigned char *buffer, apkg_ctx *c, const ak_json *j, int entry) {
    char sha[65];
    uint64_t size;
    int data = ak_member(j, entry, "data");
    apkg_status code;
    if (data < 0)
        return APKG_OK;
    if (ak_string(j, ak_member(j, entry, "sha256"), sha, sizeof sha) ||
        ak_u64(j, ak_member(j, entry, "size"), &size))
        return APKG_INVALID;
    code = ak_blob_check(c, sha, size, NULL);
    if (code == APKG_OK)
        return code;
    if (code != APKG_NOT_FOUND)
        return code;
    char dir[AK_PATH], temp[AK_PATH];
    int fd = -1;
    code = temp_open(c, dir, temp, &fd);
    if (code)
        return code;
    uint64_t offset = 0;
    while (offset < size) {
        size_t n = size - offset > AK_CHUNK ? AK_CHUNK
                                                 : (size_t)(size - offset);
        for (size_t x = 0; x < n; x++) {
            char hex[3] = {
                j->text[j->tokens[data].start + 1 + (size_t)(offset + x) * 2],
                j->text[j->tokens[data].start + 2 + (size_t)(offset + x) * 2],
                0};
            if (ak_hex(hex, &buffer[x], 1)) {
                code = APKG_INVALID;
                goto done;
            }
        }
        if (write_all(fd, buffer, n)) {
            code = APKG_IO;
            goto done;
        }
        offset += n;
    }
    if (close(fd)) {
        fd = -1;
        code = APKG_IO;
        goto done;
    }
    fd = -1;
    int input = regular_open(temp);
    if (input < 0) {
        code = APKG_IO;
        goto done;
    }
    code = ak_blob_ingest(c, sha, size, input, NULL);
    close(input);
done:
    if (fd >= 0)
        close(fd);
    unlink(temp);
    return code;
}
/* The I/O buffer is heap memory: an AROS task stack has no guard
 * page, and these calls nest under deep tree walks. */
apkg_status ak_blob_inline(apkg_ctx *c, const ak_json *j, int entry) {
    unsigned char *buffer = malloc(AK_CHUNK);
    apkg_status code;
    if (!buffer)
        return APKG_NOMEM;
    code = ak_blob_inline_with(buffer, c, j, entry);
    free(buffer);
    return code;
}
static apkg_status ak_blob_copy_with(unsigned char *buffer, apkg_ctx *c, const char *sha, uint64_t size, const char *fallback, const char *destination) {
    /* The bytes are hashed and compared below, as they are copied. */
    apkg_status code = ak_blob_present(c, sha, size);
    char path[AK_PATH];
    if (code == APKG_NOT_FOUND && fallback) {
        int input = regular_open(fallback);
        if (input < 0)
            return APKG_NOT_FOUND;
        code = ak_blob_ingest(c, sha, size, input, NULL);
        close(input);
    }
    if (code)
        return code;
    code = ak_blob_path(c, sha, path);
    if (code)
        return code;
    pkg_fs_reader in;
    struct stat held;
    int output = -1;
    unsigned char digest[32];
    struct pkg_sha256 hash;
    char actual[65];
    uint64_t copied = 0;
    if (pkg_fs_reader_open(&in, path, NULL, &held))
        return APKG_IO;
    output = open(destination, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (output < 0) {
        pkg_fs_reader_close(&in);
        return APKG_IO;
    }
    pkg_sha256_init(&hash);
    for (;;) {
        ssize_t n = pkg_fs_reader_read(&in, buffer, AK_CHUNK);
        if (n < 0) {
            code = APKG_IO;
            break;
        }
        if (!n)
            break;
        if ((uint64_t)n > size - copied) {
            code = APKG_INTEGRITY;
            break;
        }
        if (write_all(output, buffer, (size_t)n)) {
            code = APKG_IO;
            break;
        }
        pkg_sha256_update(&hash, buffer, (size_t)n);
        copied += (uint64_t)n;
        work(0, (uint64_t)n);
    }
    work(1, 0);
    if (!code) {
        pkg_sha256_final(&hash, digest);
        ak_tohex(digest, 32, actual);
        if (copied != size || strcmp(actual, sha))
            code = APKG_INTEGRITY;
    }
    /* The copies of a staged tree are flushed with it (stage_package). */
    if (!code && !FLUSH_IS_VOLUME && fsync(output))
        code = APKG_IO;
    if (pkg_fs_reader_close(&in) && !code)
        code = APKG_IO;
    if (close(output) && !code)
        code = APKG_IO;
    if (code)
        unlink(destination);
    return code;
}
/* The I/O buffer is heap memory: an AROS task stack has no guard
 * page, and these calls nest under deep tree walks. */
apkg_status ak_blob_copy(apkg_ctx *c, const char *sha, uint64_t size,
                         const char *fallback, const char *destination) {
    unsigned char *buffer = malloc(AK_CHUNK);
    apkg_status code;
    if (!buffer)
        return APKG_NOMEM;
    code = ak_blob_copy_with(buffer, c, sha, size, fallback, destination);
    free(buffer);
    return code;
}
static apkg_status payload_check(apkg_ctx *c, const apkg_package *p) {
    int arr = ak_member(&p->json, ak_member(&p->json, 0, "body"), "files");
    /* A system tree holds files for other processors by design: the i386
     * modules of a boot loader, firmware loaders, keymaps in the Amiga hunk
     * format. Its content is hashed, and no CPU is asked of it. An archive
     * without a manifest may bring builds for other systems beside the one
     * for this; that there is one for this was seen before (external.c). */
    const char *target = ak_package_system(p) || ak_package_archive(p) ? NULL : p->target;
    size_t i;
#ifdef __AROS__
    for (i = (size_t)arr + 1; i < p->json.tokens[arr].next;
         i = p->json.tokens[i].next)
        if (ak_member(&p->json, (int)i, "amiga") >= 0)
            return APKG_UNSUPPORTED;
#endif
    for (i = (size_t)arr + 1; i < p->json.tokens[arr].next;
         i = p->json.tokens[i].next)
        if (ak_member(&p->json, (int)i, "blob") >= 0) {
            char sha[65];
            uint64_t size;
            apkg_status code;
            if (ak_string(&p->json, ak_member(&p->json, (int)i, "blob"), sha,
                          sizeof sha) ||
                ak_u64(&p->json, ak_member(&p->json, (int)i, "size"), &size))
                return APKG_INVALID;
            code = ak_blob_check(c, sha, size, target);
            if (code)
                return code;
        }
    return APKG_OK;
}
apkg_status ak_package_payload_check(apkg_ctx *c, const apkg_package *p) {
    ak_objects_hold(c);
    apkg_status code = payload_check(c, p);
    ak_objects_release(c);
    return code;
}
apkg_status ak_blob_retain(apkg_ctx *c, const char *sha, uint64_t size,
                           const char *source) {
    apkg_status code = ak_blob_check(c, sha, size, NULL);
    if (code != APKG_NOT_FOUND)
        return code;
    int fd = regular_open(source);
    if (fd < 0)
        return APKG_IO;
    code = ak_blob_ingest(c, sha, size, fd, NULL);
    close(fd);
    return code;
}
apkg_status ak_import_tick(ak_import_progress *p, uint64_t added) {
    if (!p || !p->observer)
        return APKG_OK;
    if (ak_cancelled(p->observer))
        return APKG_CANCELLED;
    if (added > p->total - p->completed)
        return APKG_LIMIT;
    p->completed += added;
    long long now = pkg_fs_now_ms();
    apkg_phase phase = p->has_phase ? p->phase : APKG_PHASE_FETCH;
    if (p->sequence && p->last_phase == phase && p->completed != p->total &&
        p->completed - p->last_emitted < 4 * 1024 * 1024 &&
        now - p->last_ms < 100)
        return APKG_OK;
    apkg_event event = {0};
    event.operation_id = p->operation_id;
    event.sequence = ++p->sequence;
    event.phase = phase;
    p->last_phase = phase;
    event.completed = p->completed;
    event.total.state = p->unknown_total ? APKG_UNKNOWN : APKG_KNOWN;
    event.total.value = p->unknown_total ? 0 : p->total;
    event.cancellable = 1;
    event.subject.data = p->subject ? p->subject : "";
    event.subject.size = strlen(event.subject.data);
    if (p->message) {
        event.message.data = p->message;
        event.message.size = strlen(p->message);
    }
    event.unit.data = "bytes";
    event.unit.size = 5;
    p->last_ms = now;
    p->last_emitted = p->completed;
    if (p->observer->event &&
        p->observer->event(p->observer->user, &event) == APKG_REQUEST_CANCEL) {
        if (p->observer->cancel)
            apkg_cancel_request(p->observer->cancel);
        return APKG_CANCELLED;
    }
    return ak_cancelled(p->observer) ? APKG_CANCELLED : APKG_OK;
}
