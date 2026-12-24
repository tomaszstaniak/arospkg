/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * Which entry is refused, and why.
 *
 * The checks themselves answer yes or no (ak_valid_path, ak_descriptor,
 * ak_tree_read). When one says no, these find the entry again and name it:
 * they run on the way to an error message only and decide nothing.
 *
 * A name is shown as it is when that is safe to print, and with every byte
 * outside printable ASCII as \xNN beside it, so that two names that look
 * alike, or a name in another character set, can be told apart. */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"
#include "pkg_ameta.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The case of names as AROS sees it: utility.library's ToLower, which its
 * file systems follow, pairs A-Z with a-z and 0xC0-0xDE with 0xE0-0xFE (not
 * 0xD7, the multiplication sign), whatever character set the user reads
 * names in. Two names that are equal here are one name on the volume. In
 * UTF-8 only a lead byte can be in those ranges, so no two valid UTF-8 names
 * meet through it that differ in more than ASCII case. */
int ak_fold(int c) {
    return (c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7)
               ? c + 32
               : c;
}
int ak_fold_ncompare(const char *a, const char *b, size_t n) {
    for (; n; a++, b++, n--) {
        int x = ak_fold((unsigned char)*a), y = ak_fold((unsigned char)*b);
        if (x != y || !x)
            return x - y;
    }
    return 0;
}
int ak_fold_compare(const char *a, const char *b) {
    return ak_fold_ncompare(a, b, (size_t)-1);
}
/* Why AROS's FAT cannot keep the last part of `path` as it is, or NULL. Its
 * handler drops spaces at the start and spaces and dots at the end without
 * a word, and refuses the other characters. */
const char *ak_fat_problem(const char *path) {
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
    size_t n = strlen(name);
    if (*name == ' ')
        return "a FAT volume drops the space at the start of the name";
    if (n && (name[n - 1] == ' ' || name[n - 1] == '.'))
        return "a FAT volume drops the space or dot at the end of the name";
    if (strpbrk(name, "*<>?|"))
        return "a FAT volume cannot hold * < > ? or | in a name";
    return NULL;
}
/* Text for people. On AROS a name is bytes in the user's 8-bit character
 * set, where 0x80-0x9f are control codes (0x9b starts a console sequence);
 * elsewhere a terminal takes UTF-8. */
static int printable(const char *s) {
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 32 || c == 127)
            return 0;
#ifdef __AROS__
        if (c >= 0x80 && c < 0xa0)
            return 0;
#else
        if (c == 0xc2 && (unsigned char)s[i + 1] < 0xa0)
            return 0; /* U+0080-U+009F */
#endif
    }
#ifdef __AROS__
    return 1;
#else
    return ak_text_path_valid(s, n);
#endif
}
/* 0 for a name whose bytes beyond ASCII cannot be printed as they are. */
int ak_path_printable(const char *path) {
    for (const char *s = path; *s; s++)
        if ((unsigned char)*s >= 0x80)
            return printable(path);
    return 1;
}
void ak_path_escape(const char *path, char *out, size_t size) {
    size_t at = 0;
    for (; *path && at + 5 <= size; path++) {
        unsigned char c = (unsigned char)*path;
        if (c < 32 || c > 126)
            at += (size_t)snprintf(out + at, size - at, "\\x%02x", c);
        else
            out[at++] = (char)c;
    }
    out[at] = 0;
}
/* `path` in a line of text for people: as it is when that is safe to print,
 * else with \xNN for the bytes that are not. */
void ak_buf_shown(ak_buf *b, const char *path) {
    if (printable(path)) {
        ak_buf_add(b, "%s", path);
        return;
    }
    for (; *path; path++) {
        unsigned char c = (unsigned char)*path;
        ak_buf_add(b, c < 32 || c > 126 ? "\\x%02x" : "%c", c);
    }
}
/* NAME, or NAME [N\xe9ME] when it holds bytes outside printable ASCII. Cut
 * at the size of `out`, between bytes. */
void ak_path_shown(const char *path, char *out, size_t size) {
    size_t at = 0, n = strlen(path), plain = 1;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)path[i] < 32 || (unsigned char)path[i] > 126)
            plain = 0;
    if (plain) {
        snprintf(out, size, "%s", path);
        return;
    }
    int both = printable(path) && 5 * n + 4 < size;
    if (both)
        at = (size_t)snprintf(out, size, "%s [", path);
    for (size_t i = 0; i < n && at + 6 < size; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 32 || c > 126)
            at += (size_t)snprintf(out + at, size - at, "\\x%02x", c);
        else
            out[at++] = (char)c;
    }
    if (both)
        out[at++] = ']';
    out[at] = 0;
}
/* Why ak_valid_path refuses `s`, or NULL. */
const char *ak_path_problem(const char *s) {
    size_t n = strlen(s), levels = 1;
    if (ak_valid_path(s))
        return NULL;
    if (!n)
        return "the name is empty";
    if (n >= AK_PATH)
        return "the path is longer than 4095 bytes";
    if (s[0] == '/' || s[n - 1] == '/' || strstr(s, "//"))
        return "the path has an empty part";
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        levels += c == '/';
        if (c < 32 || c == 127 || (c == 0xc2 && (unsigned char)s[i + 1] < 0xa0))
            return "the name has a control character";
        if (c == ':' || c == '"' || c == '\\')
            return "a name cannot hold \\ : or \"";
    }
    if (!ak_text_path_valid(s, n))
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)s[i] >= 0x80 && (unsigned char)s[i] < 0xa0)
                return "the name is not UTF-8 and has a control character";
    if (levels > 32)
        return "it lies deeper than 32 drawers";
    return "\".\" and \"..\" are not names";
}
void ak_path_say(char *out, size_t size, const char *path, const char *why) {
    size_t n;
    ak_path_shown(path, out, size > 200 ? size - 200 : size);
    n = strlen(out);
    snprintf(out + n, size - n, ": %s", why);
}

static const char *foreign(const struct stat *st) {
    if (st->st_mode & 07000)
        return "it has a set-user, set-group or sticky mode, which a package "
               "cannot record";
#ifndef __AROS__
    if (st->st_uid != geteuid())
        return "it belongs to another user";
    if (st->st_gid != getegid())
        return "it belongs to another group than yours";
#endif
    return NULL;
}
static int by_name(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}
static int tree_problem(const char *base, const char *rel, unsigned depth,
                        char *out, size_t size) {
    char *room = malloc(3 * (size_t)AK_PATH), *dir, *sub, *full, **list = NULL;
    size_t n = 0, cap = 0;
    int found = 0;
    DIR *d;
    struct dirent *e;
    if (!room)
        return 0;
    dir = room;
    sub = room + AK_PATH;
    full = room + 2 * AK_PATH;
    if (*rel ? ak_path(dir, base, rel) : (snprintf(dir, AK_PATH, "%s", base), 0))
        goto done;
    if (depth > 32) {
        ak_path_say(out, size, rel, "it lies deeper than 32 drawers");
        found = 1;
        goto done;
    }
    if (!(d = opendir(dir))) {
        ak_path_say(out, size, rel, "the drawer cannot be listed");
        found = 1;
        goto done;
    }
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (n == cap) {
            size_t grown = cap ? cap * 2 : 32;
            char **more = malloc(grown * sizeof *more);
            if (!more)
                break;
            if (n)
                memcpy(more, list, n * sizeof *more);
            free(list);
            list = more;
            cap = grown;
        }
        if (!(list[n] = ak_copy(e->d_name, strlen(e->d_name))))
            break;
        n++;
    }
    closedir(d);
    if (n > 1)
        qsort(list, n, sizeof *list, by_name);
    for (size_t i = 0; i < n && !found; i++) {
        struct stat st;
        const char *why = NULL;
        char *attributes = NULL;
        if (*rel ? ak_path(sub, rel, list[i])
                 : (snprintf(sub, AK_PATH, "%s", list[i]), 0)) {
            ak_path_say(out, size, rel, "a path below it is longer than 4095 bytes");
            found = 1;
            break;
        }
        if (!(why = ak_path_problem(sub)) && !ak_path(full, base, sub)) {
            if (pkg_fs_lstat(full, &st))
                why = "it cannot be read";
            else if (S_ISLNK(st.st_mode))
                why = "links are not supported";
            else if (S_ISREG(st.st_mode) && st.st_nlink != 1)
                why = "it is a hard link: another name shares its content";
            else if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))
                why = "it is neither a file nor a drawer";
            else if (!ak_metadata_supported(full, &st))
                why = foreign(&st) ? foreign(&st)
                                   : "it has an ACL or an extended attribute "
                                     "that a package cannot record";
            else if (ak_attributes_read(full, (uint64_t)(st.st_mode & 0777),
                                        &attributes))
                why = "its Amiga protection, owner or comment cannot be recorded";
            free(attributes);
        }
        if (why) {
            ak_path_say(out, size, sub, why);
            found = 1;
        } else if (S_ISDIR(st.st_mode))
            found = tree_problem(base, sub, depth + 1, out, size);
    }
done:
    for (size_t i = 0; i < n; i++)
        free(list[i]);
    free(list);
    free(room);
    return found;
}
/* The first entry below `base` that a tree inventory refuses, with the
 * reason; 0 when none is found (the drawer changed, or it is something
 * else). */
int ak_tree_problem(const char *base, char *out, size_t size) {
    return tree_problem(base, "", 0, out, size);
}

/* The first path of a descriptor its schema refuses, or the size of the
 * package when that is what is refused. */
int ak_descriptor_problem(const ak_json *j, char *out, size_t size) {
    int body = ak_member(j, 0, "body"), list = ak_member(j, body, "files");
    int system = ak_equal(j, ak_member(j, body, "kind"), "system");
    char *path = malloc(2 * (size_t)AK_PATH), *last;
    int found = 0;
    if (!path)
        return 0;
    last = path + AK_PATH;
    *last = 0;
    if (list >= 0 && j->tokens[list].type == '[')
        for (size_t i = (size_t)list + 1; i < j->tokens[list].next && !found;
             i = j->tokens[i].next) {
            const char *why = NULL;
            if (ak_path_string(j, ak_member(j, (int)i, "path"), path, AK_PATH)) {
                snprintf(out, size, "an entry of the file list has no readable path");
                found = 1;
                break;
            }
            if (!(why = ak_path_problem(path))) {
                int order = *last ? strcmp(last, path) : -1;
                if (!order)
                    why = "it is listed twice";
                else if (order > 0)
                    why = "the file list is not in byte order";
                else if (system && ak_system_path_reserved(path))
                    why = "the name is reserved for apkg";
            }
            if (why) {
                ak_path_say(out, size, path, why);
                found = 1;
            }
            strcpy(last, path);
        }
    if (!found && list >= 0)
        found = ak_path_set_problem(j, list, out, size);
    if (!found && list >= 0 && j->tokens[list].type == '[') {
        /* The one bound of the schema that is about the package as a whole. */
        uint64_t total = 0, one;
        char name[256];
        for (size_t i = (size_t)list + 1; i < j->tokens[list].next;
             i = j->tokens[i].next)
            if (!ak_u64(j, ak_member(j, (int)i, "size"), &one))
                total = one > UINT64_MAX - total ? UINT64_MAX : total + one;
        if (total > AK_TREE_MAX) {
            if (ak_string(j, ak_member(j, body, "name"), name, sizeof name))
                strcpy(name, "the package");
            snprintf(out, size,
                     "the files of %s add up to %" PRIu64
                     " bytes, and one package holds at most %u",
                     name, total, AK_TREE_MAX);
            found = 1;
        }
    }
    free(path);
    return found;
}
/* Whether the volume of the root can keep every name of `list` as it is: on
 * one without object numbers, AROS's FAT, not every name can be written, and
 * a name that comes back different would be found only after the files are
 * there. Refused before anything is planned. */
static const char *volume_problem(const apkg_ctx *c, const char *path,
                                  size_t most) {
    for (const char *s = path; *s; s += *s == '/') {
        size_t n = strcspn(s, "/");
        if (n > most)
            return "the name is longer than the volume keeps";
        s += n;
    }
#ifdef __APPLE__
    if (!ak_text_path_valid(path, strlen(path)))
        return "macOS keeps names in UTF-8 only";
#endif
    return c->binding.by_path ? ak_fat_problem(path) : NULL;
}
apkg_status ak_volume_names(const apkg_ctx *c, const ak_json *j, int list,
                            apkg_error **e) {
    char *path;
    size_t most;
    apkg_status code = APKG_OK;
    if (list < 0)
        return APKG_OK;
    if (!(path = malloc(3 * (size_t)AK_PATH)))
        return APKG_NOMEM;
    most = ak_name_max(c->root);
    for (size_t i = (size_t)list + 1; i < j->tokens[list].next && !code;
         i = j->tokens[i].next) {
        const char *why;
        if (ak_path_string(j, ak_member(j, (int)i, "path"), path, AK_PATH))
            code = APKG_INVALID;
        else if ((why = volume_problem(c, path, most))) {
            code = APKG_UNSUPPORTED;
            if (e && !*e) {
                ak_path_say(path + AK_PATH, 2 * (size_t)AK_PATH, path, why);
                ak_fail(e, code, "this volume cannot keep a file name of the package",
                        path + AK_PATH);
            }
        }
    }
    free(path);
    return code;
}
/* ak_fail, with the entry a tree inventory of `base` stumbled over. */
apkg_status ak_tree_fail(apkg_error **e, apkg_status code, const char *what,
                         const char *base) {
    char *text;
    if (!e || *e)
        return code;
    if (code == APKG_UNSUPPORTED && (text = malloc(2 * (size_t)AK_PATH))) {
        if (ak_tree_problem(base, text, 2 * (size_t)AK_PATH)) {
            ak_fail(e, code, what, text);
            free(text);
            return code;
        }
        free(text);
    }
    return ak_fail(e, code, what, base);
}
/* ak_fail for a refused descriptor, with the entry when one is at fault. */
apkg_status ak_descriptor_fail(apkg_error **e, apkg_status code,
                               const char *what, const ak_json *j) {
    char *text;
    if (!e || *e || (code != APKG_UNSUPPORTED && code != APKG_INVALID) ||
        !(text = malloc(2 * (size_t)AK_PATH)))
        return code;
    if (ak_descriptor_problem(j, text, 2 * (size_t)AK_PATH))
        ak_fail(e, code, what, text);
    free(text);
    return code;
}
/* A .ameta that cannot be used: the first line at fault, or the entry that
 * names nothing here. `control` is the file's own path. */
void ak_ameta_fail(apkg_error **e, apkg_status code, const char *control,
                   const struct pkg_ameta *a, const struct pkg_ameta_entry *entry,
                   const char *why) {
    char *text;
    size_t size = 4 * (size_t)AK_PATH, n;
    if (!e || *e || !(text = malloc(size)))
        return;
    ak_path_shown(control, text, size / 2);
    n = strlen(text);
    if (!entry && a && a->nr)
        snprintf(text + n, size - n, ", line %u: %s", a->r[0].line, a->r[0].reason);
    else if (entry && entry->name && entry->name_len < AK_PATH &&
             !memchr(entry->name, 0, entry->name_len)) {
        char *name = ak_copy((const char *)entry->name, entry->name_len);
        n += (size_t)snprintf(text + n, size - n, ", entry ");
        if (name)
            ak_path_say(text + n, size - n, name, why);
        free(name);
    } else
        snprintf(text + n, size - n, ": %s", why ? why : "not an ameta 1 file");
    ak_fail(e, code, "the .ameta file cannot be used", text);
    free(text);
}
