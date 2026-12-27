#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 John Knipper
"""Exercise libpkg's actual AROS file replacement on a model DOS.

DOS 50.84 and later with a handler that implements ReplaceObject replaces a
file atomically. Elsewhere (an older DOS, an SDK without ReplaceObject, or a
handler answering ERROR_ACTION_NOT_KNOWN or ERROR_NOT_IMPLEMENTED) the old
contents move to an aside name first. Any other answer is a refusal that
leaves the file as it was. The production functions are compiled unchanged
from src/pkg_fs_posix.c against stand-ins for the DOS calls."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / 'src/pkg_fs_posix.c').read_text()


def function(name):
    start = source.rindex(name)
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


prefix = r'''
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "pkg_fs_aside.h"
#define __AROS__ 1
typedef const char *CONST_STRPTR;
typedef long LONG;
#define ERROR_OBJECT_IN_USE 202
#define ERROR_OBJECT_EXISTS 203
#define ERROR_ACTION_NOT_KNOWN 209
#define ERROR_NOT_IMPLEMENTED 236
#define ERROR_DISK_FULL 221
#define ASIDE_STEP(n) do { } while (0)
static int held, delays;
/* Another program reads the aside file for the next `held` attempts. */
#define ASIDE_HELD() (held > 0 && (held--, errno = EBUSY, 1))
struct Library { unsigned lib_Version, lib_Revision; } library = {50, 84};
static struct Library *DOSBase = &library;
#define __aros_getbase_DOSBase() (DOSBase)
static LONG ioerr, answer;
static int packets, renames;
static LONG IoErr(void) { return ioerr; }
static void Delay(LONG ticks) { assert(ticks > 0); delays++; }
static int Rename(CONST_STRPTR from, CONST_STRPTR to) {
    renames++;
    if (rename(from, to) == 0) return 1;
    ioerr = errno == EEXIST ? ERROR_OBJECT_EXISTS : ERROR_DISK_FULL;
    return 0;
}
#define ReplaceObject ReplaceObject
static int ReplaceObject(CONST_STRPTR from, CONST_STRPTR to) {
    char old[4] = {0};
    int fd = open(to, O_RDONLY);
    assert(fd >= 0); assert(read(fd, old, 3) == 3); close(fd);
    assert(!strcmp(old, "old"));
    packets++;
    if (answer) { ioerr = answer; return 0; }
    return rename(from, to) == 0;
}
static int mkparents(const char *path) { (void)path; return 0; }
static int pkg_fs_random(void *data, size_t n) { (void)data; (void)n; return -1; }
static int plain_rename(const char *from, const char *to);
static int replace_by_aside(const char *from, const char *to);
'''

suffix = r'''
static void seed(void) {
    FILE *f = fopen("d/prefs", "w");
    assert(f); assert(fwrite("old", 1, 3, f) == 3); assert(!fclose(f));
}
static void contents(const char *wanted) {
    char b[8] = {0};
    FILE *f = fopen("d/prefs", "r");
    assert(f); assert(fread(b, 1, 3, f) == 3); fclose(f);
    assert(!strcmp(b, wanted));
}
/* Nothing but the file itself may stay: no temporary or aside name. */
static void alone(void) {
    DIR *d = opendir("d");
    struct dirent *e;
    int n = 0;
    assert(d);
    while ((e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
            assert(!strcmp(e->d_name, "prefs"));
            n++;
        }
    closedir(d);
    assert(n == 1);
}
static void dos(unsigned version, unsigned revision) {
    library.lib_Version = version;
    library.lib_Revision = revision;
    DOSBase = &library;
}
/* A replacement that must take the aside path without a ReplaceObject call. */
static void aside(void) {
    int before = packets;
    seed(); renames = 0;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == 0);
    contents("new"); alone();
    assert(packets == before && renames == 2);
}
'''

main = r'''
int main(void) {
    assert(!mkdir("d", 0755));
    dos(50, 84);
    seed(); answer = 0; renames = 0;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == 0);
    contents("new"); alone(); assert(packets == 1 && renames == 0);

    seed(); answer = ERROR_OBJECT_IN_USE;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == -1);
    assert(errno == EBUSY); contents("old"); alone(); assert(packets == 2 && renames == 0);
    seed(); answer = ERROR_DISK_FULL;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == -1);
    assert(errno == EIO); contents("old"); alone(); assert(packets == 3 && renames == 0);

    seed(); answer = ERROR_ACTION_NOT_KNOWN; renames = 0;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == 0);
    contents("new"); alone(); assert(packets == 4 && renames == 2);
    seed(); answer = ERROR_NOT_IMPLEMENTED; renames = 0;
    assert(write_atomic_mode("d/prefs", "new", 3, 0644) == 0);
    contents("new"); alone(); assert(packets == 5 && renames == 2);

    answer = 0;
    dos(50, 83); aside();
    dos(49, 99); aside();
    DOSBase = NULL; aside();
    assert(delays == 0);

    dos(50, 83); held = 3; aside();
    assert(held == 0 && delays == 3);
    puts("libpkg AROS replacement: PASS replace_object=5 refusals_kept_old=2 aside_fallbacks=5 old_DOS_vector_calls=0 waits_for_reader=3");
    return 0;
}
'''

no_sdk_main = r'''
int main(void) {
    assert(!mkdir("d", 0755));
    dos(51, 0); answer = 0; aside();
    puts("libpkg AROS SDK without ReplaceObject: PASS aside replacement, no vector call");
    return 0;
}
'''

actual = '\n'.join(function(name) for name in (
    'int pkg_fs_unlink_read(', 'static int plain_rename(',
    'static int replace_by_aside(',
    'static int replace_file(', 'static int open_tmp_beside(',
    'static int write_atomic_mode('))
if 'malloc' not in actual or 'ReplaceObject(' not in actual:
    raise SystemExit('missing production replacement implementation')


def run(text, expect_pass=True):
    with tempfile.TemporaryDirectory(prefix='pkg-atomic-aros-') as directory:
        work = Path(directory)
        (work / 'test.c').write_text(text)
        subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(root / 'include'),
                        str(work / 'test.c'), '-o', str(work / 'test')], check=True)
        result = subprocess.run([str(work / 'test')], cwd=work,
                                capture_output=True, text=True)
        if expect_pass:
            print(result.stdout, end='')
            if result.returncode:
                raise SystemExit(result.stderr or 'replacement test failed')
        return result.returncode, result.stderr


run(prefix + actual + suffix + main)

# Negative control: without the DOS revision check, an older DOS would be
# sent ReplaceObject, a vector it does not have.
guard = 'dos != NULL && (dos->lib_Version > 50 ||'
if guard not in actual:
    raise SystemExit('the DOS revision check moved; update this test')
start = actual.index(guard)
end = actual.index(')))', start) + 2
unguarded = actual[:start] + 'dos != NULL' + actual[end:]
code, failure = run(prefix + unguarded + suffix + main, expect_pass=False)
assert code != 0 and 'packets == before' in failure, \
    'a removed DOS revision check went unnoticed'
print('libpkg DOS revision negative control: PASS removed check rejected')

# An SDK without the ReplaceObject declaration must compile and replace
# through the aside path even on a DOS that claims to be new enough.
no_sdk = prefix.replace('#define ReplaceObject ReplaceObject\n', '')
a = no_sdk.index('static int ReplaceObject(')
b = no_sdk.index('static int mkparents(', a)
no_sdk = no_sdk[:a] + no_sdk[b:]
run(no_sdk + actual + suffix + no_sdk_main)
