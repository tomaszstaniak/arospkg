/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper */
/* Object identity for bindings and moved trees.
 *
 * The engine proves that a directory it renamed is still the one it recorded,
 * and that a root after a restart is the root its journal names, by comparing
 * st_dev/st_ino. POSIX hosts supply both. On AROS the wide
 * Examine packet supplies a stable object number on supporting handlers,
 * including AFS+. RAM handlers on older systems use the lock key. Mix the
 * volume name and creation date because a DOS list node can move at reboot.
 * RAM contents do not survive power loss.
 *
 * AROS's FAT handler has no object number: every lock key is 0. There the
 * object is named by its volume and canonical path (by_path). That holds
 * across restarts, but not across a rename: whoever follows an object
 * through a rename compares the volume and the contents instead
 * (tree_identity in execute.c). An object replaced by another at the same
 * path is then not noticed. st_ino stays 0, and mutation is refused, only
 * when not even the path can be read. */
#ifndef __AROS__
#define _POSIX_C_SOURCE 200809L
#endif
#include "internal.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
static uint64_t mix(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = p;
    while (n--)
        h = (h ^ *b++) * 1099511628211ull; /* FNV-1a */
    return h;
}
static void name_by_path(const char *canonical, ak_identity *st) {
    uint64_t h = mix(14695981039346656037ull, canonical, strlen(canonical));
    st->st_ino = h ? h : 1;
    st->by_path = 1;
}
#ifdef __AROS__
#include <dos/dos.h>
#ifdef FIBEXTF_OBJECTKEY
#include <dos/dos64.h>
#endif
#include <dos/dosextens.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

static void native(const char *path, ak_identity *st) {
    struct InfoData *info = AllocVec(sizeof *info, MEMF_ANY | MEMF_CLEAR);
    BPTR lock = Lock((CONST_STRPTR)path, SHARED_LOCK);
    st->st_ino = 0;
    st->st_dev = 0;
    st->by_path = 0;
    struct FileLock *object = lock ? BADDR(lock) : NULL;
    if (object && info && Info(lock, info) &&
        info->id_VolumeNode) {
        struct DeviceList *volume = BADDR(info->id_VolumeNode);
        const unsigned char *name =
            (const unsigned char *)AROS_BSTR_ADDR(volume->dl_Name);
        size_t length;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpointer-sign" /* the SDK's own macro */
        length = (size_t)AROS_BSTR_strlen(volume->dl_Name);
#pragma GCC diagnostic pop
        uint64_t h = 14695981039346656037ull;
        h = mix(h, name, length);
        h = mix(h, &volume->dl_VolumeDate, sizeof volume->dl_VolumeDate);
        st->st_dev = h ? h : 1;
        st->st_ino = (uint64_t)object->fl_Key;
#ifdef FIBEXTF_OBJECTKEY
        /* Some handlers keep a different private address in each lock.
         * Wide Examine reports the persistent filesystem object number. */
        struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
        if (fib) {
            fib->fib_ActExtFlags = 0;
            fib->fib_ReqExtFlags = 0;
            if (DoPkt(object->fl_Task, ACTION_EXAMINE_OBJECT64, (SIPTR)lock,
                      (SIPTR)MKBADDR(fib), 0, 0, 0) &&
                (fib->fib_ActExtFlags & FIBEXTF_OBJECTKEY))
                st->st_ino = fib->fib_ObjectKey;
            FreeDosObject(DOS_FIB, fib);
        }
#endif
        if (!st->st_ino) {
            char *name = malloc(AK_PATH);
            if (name && NameFromLock(lock, (STRPTR)name, AK_PATH))
                name_by_path(name, st);
            free(name);
        }
    }
    if (lock)
        UnLock(lock);
    FreeVec(info);
}
/* The longest name the volume keeps whole. SFS cuts a longer one at 100
 * bytes without an error; no AROS volume can list more than fib_FileName. */
size_t ak_name_max(const char *path) {
    size_t most = MAXFILENAMELENGTH - 1;
    struct InfoData *info = AllocVec(sizeof *info, MEMF_ANY | MEMF_CLEAR);
    BPTR lock = Lock((CONST_STRPTR)path, SHARED_LOCK);
    if (lock && info && Info(lock, info) &&
        (((ULONG)info->id_DiskType | 0x20202000) & 0xffffff00) == 0x73667300)
        most = 100; /* SFS\0 or sfs\0 */
    if (lock)
        UnLock(lock);
    FreeVec(info);
    return most;
}
int ak_stat(const char *path, ak_identity *st) {
    if (pkg_fs_stat(path, &st->metadata))
        return -1;
    native(path, st);
    return 0;
}
int ak_lstat(const char *path, ak_identity *st) {
    if (pkg_fs_lstat(path, &st->metadata))
        return -1;
    /* A soft link has no object of its own to name; callers refuse links
     * from st_mode before they use its identity. */
    st->st_dev = st->st_ino = 0;
    st->by_path = 0;
    if (!S_ISLNK(st->metadata.st_mode))
        native(path, st);
    return 0;
}
#else
static void host(const char *path, ak_identity *st) {
    st->by_path = 0;
    st->st_dev = (uint64_t)st->metadata.st_dev;
    st->st_ino = (uint64_t)st->metadata.st_ino;
    /* APKG_TEST_NO_OBJECT_NUMBERS runs a whole suite as on AROS's FAT. */
    if (getenv("APKG_TEST_NO_OBJECT_NUMBERS") && !S_ISLNK(st->metadata.st_mode)) {
        char *name = realpath(path, NULL);
        st->st_ino = 0;
        if (name)
            name_by_path(name, st);
        free(name);
    }
}
/* The host reports a name that is too long itself. */
size_t ak_name_max(const char *path) {
    const char *most = getenv("APKG_TEST_NAME_MAX");
    (void)path;
    return most ? (size_t)strtoul(most, NULL, 10) : AK_PATH;
}
int ak_stat(const char *path, ak_identity *st) {
    int result = pkg_fs_stat(path, &st->metadata);
    if (!result) host(path, st);
    return result;
}
int ak_lstat(const char *path, ak_identity *st) {
    int result = pkg_fs_lstat(path, &st->metadata);
    if (!result) host(path, st);
    return result;
}
#endif
int ak_identity_known(const ak_identity *st) { return st->st_ino != 0; }
int ak_plain_volume(const char *path) {
    ak_identity st;
    return !ak_lstat(path, &st) && st.by_path;
}
