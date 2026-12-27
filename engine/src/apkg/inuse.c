/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak */
/* Whether something still uses a live package tree.
 *
 * A change renames the live tree into the journal. On AROS a lock follows its
 * object through a rename, so an assign, a current directory or an open file
 * that names the tree goes on naming the old one inside the history archive.
 * The engine therefore refuses while a file or a drawer inside the tree is
 * held. A lock on the package's own drawer alone (a Shell path, an assign,
 * PROGDIR: of a running program) is no obstacle to an upgrade: the drawer
 * stays and its contents are exchanged (changes.inc).
 *
 * The test is an exclusive lock: DOS grants it only when nobody else holds a
 * lock on the object, and it is released at once. It is tried on the drawer,
 * on every drawer below it and on every file. Nothing is changed. */
#include "internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __AROS__
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>

/* 0 free, 1 held by somebody, -1 any other failure. */
static int probe(const char *path) {
    BPTR lock = Lock((CONST_STRPTR)path, EXCLUSIVE_LOCK);
    if (lock) {
        UnLock(lock);
        return 0;
    }
    if (IoErr() == ERROR_OBJECT_IN_USE)
        return 1;
    errno = EIO;
    return -1;
}
/* One object, not what is below it. An absent object is held by nobody. */
int ak_in_use_object(const char *path) {
    BPTR lock = Lock((CONST_STRPTR)path, EXCLUSIVE_LOCK);
    LONG why;
    if (lock) {
        UnLock(lock);
        return 0;
    }
    why = IoErr();
    if (why == ERROR_OBJECT_IN_USE)
        return 1;
    if (why == ERROR_OBJECT_NOT_FOUND)
        return 0;
    errno = EIO;
    return -1;
}
/* Whether root is the SYS: the running system was started from. */
int ak_running_system(const char *root) {
    BPTR mine = Lock((CONST_STRPTR)root, SHARED_LOCK), sys;
    int same = 0;
    if (!mine)
        return 0;
    sys = Lock((CONST_STRPTR) "SYS:", SHARED_LOCK);
    if (sys) {
        same = SameLock(mine, sys) == LOCK_SAME;
        UnLock(sys);
    }
    UnLock(mine);
    return same;
}
/* path is one buffer of AK_PATH bytes, extended and cut back in place. With
 * `top`, a lock on the drawer asked about sets it and is no answer yet. */
static int walk(char *path, char *held, size_t size, int *top) {
    struct FileInfoBlock *fib;
    BPTR lock;
    size_t length = strlen(path);
    int result = probe(path);
    if (result == 1 && top) {
        *top = 1;
        result = 0;
    }
    if (result) {
        if (result == 1)
            snprintf(held, size, "%s", path);
        return result;
    }
    lock = Lock((CONST_STRPTR)path, SHARED_LOCK);
    fib = AllocDosObject(DOS_FIB, NULL);
    if (!lock || !fib || !Examine(lock, fib)) {
        if (fib)
            FreeDosObject(DOS_FIB, fib);
        if (lock)
            UnLock(lock);
        errno = EIO;
        return -1;
    }
    while (!result && ExNext(lock, fib)) {
        path[length] = 0;
        if (!AddPart((STRPTR)path, (CONST_STRPTR)fib->fib_FileName, AK_PATH)) {
            errno = ENAMETOOLONG;
            result = -1;
        } else if (fib->fib_DirEntryType == ST_USERDIR)
            result = walk(path, held, size, NULL);
        else if (fib->fib_DirEntryType < 0) {
            result = probe(path);
            if (result == 1)
                snprintf(held, size, "%s", path);
        }
        /* Links are not followed: a package tree holds files and drawers. */
    }
    if (!result && IoErr() != ERROR_NO_MORE_ENTRIES) {
        errno = EIO;
        result = -1;
    }
    path[length] = 0;
    FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    return result;
}
int ak_in_use(const char *tree, char *held, size_t size, int *drawer) {
    char path[AK_PATH];
    if (!tree || !held || !size || strlen(tree) >= sizeof path) {
        errno = EINVAL;
        return -1;
    }
    held[0] = 0;
    strcpy(path, tree);
    return walk(path, held, size, drawer);
}
/* The same question for a tree about to be deleted: its own drawer counts. */
int ak_held(const char *tree, char *held, size_t size) {
    char path[AK_PATH];
    if (!tree || !held || !size || strlen(tree) >= sizeof path) {
        errno = EINVAL;
        return -1;
    }
    held[0] = 0;
    strcpy(path, tree);
    return walk(path, held, size, NULL);
}
#else
/* A host lets an open file follow its tree without harm to the next reader
 * of the name, and has no lock that asks the question. The refusal and its
 * recovery are exercised there through the fault points of the caller. */
int ak_in_use(const char *tree, char *held, size_t size, int *drawer) {
    if (!tree || !held || !size) {
        errno = EINVAL;
        return -1;
    }
    held[0] = 0;
#ifdef APKG_TESTING
    /* The name of the one drawer that is held, nothing below it. */
    const char *name = getenv("APKG_TEST_HELD_DRAWER"), *leaf = strrchr(tree, '/');
    if (drawer && name && !strcmp(leaf ? leaf + 1 : tree, name))
        *drawer = 1;
#endif
    (void)drawer;
    return 0;
}
int ak_in_use_object(const char *path) {
    (void)path;
    return 0;
}
int ak_held(const char *tree, char *held, size_t size) {
    return ak_in_use(tree, held, size, NULL);
}
int ak_running_system(const char *root) {
    (void)root;
    return 0;
}
#endif
