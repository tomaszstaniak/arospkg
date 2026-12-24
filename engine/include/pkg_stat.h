/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * What a file is, and its bytes, asked of the system directly.
 *
 * AROS's C library answers every stat and fstat with the full name of the
 * object, a hash of it and the volume's facts, several packets to the
 * handler and four to thirteen times the cost of Lock and Examine; opendir
 * makes and removes an assign. A program that looks at each file of a tree a
 * few times pays for that more than for the bytes. Here the same questions
 * take the DOS calls alone. On other hosts these are the POSIX calls. */
#ifndef PKG_STAT_H
#define PKG_STAT_H
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>

/* As lstat and stat, errno included. On AROS st_ino is 0: the C library's is
 * a hash of the path, which identifies nothing (see src/apkg/identity.c for
 * the object's own number). st_mtime agrees with the C library's. */
int pkg_fs_lstat(const char *path, struct stat *st);
int pkg_fs_stat(const char *path, struct stat *st);

/* A regular file open for reading. Open refuses links and everything that is
 * no regular file. `seen` is the caller's own pkg_fs_lstat of the path made
 * just now, or NULL; *st is the opened file's. */
typedef struct { void *file; int fd; } pkg_fs_reader;
int pkg_fs_reader_open(pkg_fs_reader *, const char *path, const struct stat *seen, struct stat *st);
ssize_t pkg_fs_reader_read(pkg_fs_reader *, void *buf, size_t n); /* -1, errno; 0 at the end */
int pkg_fs_reader_stat(pkg_fs_reader *, struct stat *st);
int pkg_fs_reader_close(pkg_fs_reader *);

/* The entries of a drawer without "." and "..", in the handler's order, all
 * read before the first is returned: entries may be deleted meanwhile. `st`
 * is what pkg_fs_lstat gives for the entry; on AROS it comes with the listing
 * and costs nothing more. native: prot and comment are the file's own. */
typedef struct {
    char *name;
    struct stat st;
    int native;
    unsigned long prot;
    char *comment; /* NULL: none */
} pkg_fs_entry;
/* 0; -1 with errno. With `max` more than so many bytes of memory end in
 * errno EFBIG. An empty drawer is *n 0. */
int pkg_fs_entries(const char *dir, pkg_fs_entry **out, size_t *n, size_t max, size_t *used);
void pkg_fs_entries_free(pkg_fs_entry *, size_t n);
#endif
