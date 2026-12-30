/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * Installing an archive of AROS Archives.
 *
 * Such an archive has no manifest and no signature. It is unpacked beside the
 * kept indexes, looked at, and described here: a descriptor that lists its
 * files as they are packed, under the reserved authority of unsigned entries,
 * and evidence of where it came from (source "archive": address, file, size,
 * SHA-256 of what was downloaded, upload date). From there on it is a package
 * like any other: the same plan, journal, store, verification and rollback.
 *
 * What the evidence says was computed on this machine. It tells whether the
 * files are those of the archive that was downloaded, not who made them.
 *
 * Nothing of an archive is run here, and nothing leaves its own drawer. One
 * that brings an installer, or files for system drawers, or no program for
 * this system, is refused: it can be downloaded or unpacked instead. */
#include "apkg_client.h"
#include "archives.h"
#include "internal.h"
#include "pkg_application.h"
#include "pkg_fs.h"
#include "pkg_target.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <strings.h>
#include <unistd.h>

/* ---- which entries came this way ------------------------------------------- */

int ak_entry_archive(const ak_json *j, int entry) {
    int body = ak_member(j, ak_member(j, ak_member(j, entry, "adoption"), "evidence"), "body");
    return body >= 0 && ak_entry_unsigned(j, entry) && ak_equal(j, ak_member(j, body, "source"), "archive");
}
int ak_record_archive(const char *record) {
    ak_json j = {0};
    int yes = !ak_json_parse(record, strlen(record), &j) && ak_entry_archive(&j, 0);
    ak_json_free(&j);
    return yes;
}
int ak_package_archive(const apkg_package *p) {
    ak_json j = {0};
    if (!ak_package_unsigned(p) || !p->adoption)
        return 0;
    int yes = !ak_json_parse(p->adoption, strlen(p->adoption), &j) &&
              ak_equal(&j, ak_member(&j, ak_member(&j, ak_member(&j, 0, "evidence"), "body"), "source"), "archive");
    ak_json_free(&j);
    return yes;
}
/* One field of where an installed archive came from; "" when there is none. */
void ak_archive_fact(const char *record, const char *name, char *out, size_t size) {
    ak_json j = {0}, facts = {0};
    char *hex = NULL;
    *out = 0;
    if (!ak_json_parse(record, strlen(record), &j) && ak_entry_archive(&j, 0)) {
        int t = ak_member(&j, ak_member(&j, ak_member(&j, ak_member(&j, 0, "adoption"), "evidence"), "body"), "record");
        size_t n = t < 0 ? 0 : (j.tokens[t].end - j.tokens[t].start - 2) / 2;
        if (n && (hex = calloc(2 * n + 1 + n + 1, 1))) {
            memcpy(hex, j.text + j.tokens[t].start + 1, 2 * n);
            char *raw = hex + 2 * n + 1;
            if (!ak_hex(hex, (unsigned char *)raw, n) && !ak_json_parse(raw, n, &facts) &&
                ak_string(&facts, ak_member(&facts, 0, name), out, size))
                *out = 0;
        }
    }
    free(hex);
    ak_json_free(&facts);
    ak_json_free(&j);
}

/* ---- what is in it ------------------------------------------------------------ */

static int ends(const char *s, const char *end) {
    size_t n = strlen(s), k = strlen(end);
    return n >= k && !strcasecmp(s + n - k, end);
}
static const char *leaf_of(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}
static int depth_of(const char *path) {
    int n = 0;
    for (; *path; path++)
        n += *path == '/';
    return n;
}
/* Parts of the system, by the ends of their names. */
static int system_part(const char *leaf) {
    static const char *const what[] = {".library", ".device", ".datatype", "-handler", ".handler", ".gadget", ".resource", ".hidd"};
    for (size_t i = 0; i < sizeof what / sizeof what[0]; i++)
        if (ends(leaf, what[i]))
            return 1;
    return 0;
}
static int not_a_program(const char *leaf) {
    static const char *const what[] = {".o", ".a", ".so", ".mcc", ".mcp", ".mui", ".module", ".plugin", ".info", ".catalog"};
    for (size_t i = 0; i < sizeof what / sizeof what[0]; i++)
        if (ends(leaf, what[i]))
            return 1;
    return system_part(leaf);
}
/* An icon of the classic format says what it stands for; WBTOOL is 3. Of any
 * other format only its being there is known. */
static int icon_of_program(const char *path) {
    unsigned char h[64];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(h, 1, sizeof h, f) : 0;
    if (f)
        fclose(f);
    return !(n > 48 && h[0] == 0xe3 && h[1] == 0x10) || h[48] == 3;
}
/* A file named Install... whose icon starts Installer or IconX with it, as
 * Install-AmiSSL: the archive's own installer whatever else its name says. */
static int starts_installer(const char *path) {
    static const char *const by[] = {"Installer", "IconX"};
    char b[16384];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(b, 1, sizeof b, f) : 0;
    if (f)
        fclose(f);
    for (size_t k = 0; k < sizeof by / sizeof *by; k++) {
        size_t len = strlen(by[k]);
        for (size_t i = 0; i + len < n; i++) /* a default tool: C:IconX, ends with NUL */
            if (!b[i + len] && !strncasecmp(b + i, by[k], len))
                return 1;
    }
    return 0;
}
typedef struct {
    char program[AK_PATH]; /* the one to start; "" when that is not certain */
    int shell;             /* it has no icon */
    char drawer[AK_PATH];  /* the archive's own drawer, or "" */
} content;
static int file_there(const ak_json *tree, const char *path, const char *end) {
    char icon[AK_PATH + 8];
    snprintf(icon, sizeof icon, "%s%s", path, end);
    int t = ak_tree_find(tree, icon);
    return t >= 0 && ak_equal(tree, ak_member(tree, t, "type"), "file");
}
static int same_drawer_name(const char *leaf, const char *name) {
    /* Without what a version or a platform adds: Tool-1.3 is Tool. */
    size_t n = strlen(leaf);
    return n && !strncasecmp(leaf, name, n) && !(name[n] >= 'a' && name[n] <= 'z') && !(name[n] >= 'A' && name[n] <= 'Z');
}
static apkg_status look(const char *directory, const ak_json *tree, const char *id, const char *cpu, content *out, apkg_error **e) {
    int list = ak_member(tree, 0, "files"), programs = 0, foreign = 0, with_icon = 0, named = 0, plain = 0, described = 0;
    char path[AK_PATH], full[AK_PATH], iconed[AK_PATH] = "", called[AK_PATH] = "", bare[AK_PATH] = "";
    unsigned char head[64];
    memset(out, 0, sizeof *out);
    for (size_t i = (size_t)list + 1; i < tree->tokens[list].next; i = tree->tokens[i].next) {
        if (ak_path_string(tree, ak_member(tree, (int)i, "path"), path, sizeof path) || !ak_valid_path(path))
            return ak_fail(e, APKG_INVALID, "the archive contains a file name that is not allowed", id);
        if (!ak_equal(tree, ak_member(tree, (int)i, "type"), "file"))
            continue;
        const char *leaf = leaf_of(path);
        if (depth_of(path) <= 1 &&
            ((!strcasecmp(leaf, "Install") && file_there(tree, path, ".info")) || !strcasecmp(leaf, "Install.script") ||
             !strcasecmp(leaf, "Install.rexx") || !strcasecmp(leaf, "Install.rx") || !strcasecmp(leaf, "Install.sh") ||
             (!strncasecmp(leaf, "Install", 7) && file_there(tree, path, ".info") &&
              !ak_path(full, directory, path) && strlen(full) + 6 < sizeof full && strcat(full, ".info") &&
              starts_installer(full))))
            return ak_fail(e, APKG_UNSUPPORTED,
                           "the archive has its own installer, which apkg does not run; extract it and follow its "
                           "instructions",
                           path);
        if (!strcmp(leaf, "application.json"))
            described = 1;
        if (ak_path(full, directory, path))
            return APKG_LIMIT;
        FILE *f = fopen(full, "rb");
        size_t n = f ? fread(head, 1, sizeof head, f) : 0;
        if (f)
            fclose(f);
        else
            return APKG_IO;
        const char *built = pkg_application_binary_arch(head, n);
        if (*built && system_part(leaf) && !ends(leaf, ".library"))
            return ak_fail(e, APKG_UNSUPPORTED,
                           "the archive contains files for system drawers, which apkg does not install from unsigned "
                           "archives; extract it instead",
                           path);
        if (!*built || not_a_program(leaf))
            continue;
        if (strcmp(built, cpu)) {
            foreign++;
            continue;
        }
        programs++;
        if (file_there(tree, path, ".info")) {
            char icon[AK_PATH + 8];
            snprintf(icon, sizeof icon, "%s.info", full);
            if (icon_of_program(icon)) {
                with_icon++;
                strcpy(iconed, path);
                if (same_drawer_name(leaf, id)) {
                    named++;
                    strcpy(called, path);
                }
            }
        } else {
            plain++;
            strcpy(bare, path);
        }
    }
    if (!programs && foreign)
        return ak_fail(e, APKG_TARGET, "the programs in the archive are built for another processor", id);
    if (!programs)
        return ak_fail(e, APKG_UNSUPPORTED,
                       "no program was found in the archive; extract it instead", id);
    /* One program, or one that has the archive's name among helpers. Several
     * of the same standing: the user opens the drawer and chooses. */
    if (!described) {
        if (with_icon == 1)
            strcpy(out->program, iconed);
        else if (named == 1)
            strcpy(out->program, called);
        else if (!with_icon && plain == 1) {
            strcpy(out->program, bare);
            out->shell = 1;
        }
    }
    return APKG_OK;
}

/* ---- the description made of it -------------------------------------------- */

void ak_archive_version(const ak_archive *a, char out[80]) {
    const char *v = a->version;
    size_t n = 0;
    if ((*v == 'v' || *v == 'V') && v[1] >= '0' && v[1] <= '9')
        v++;
    for (; *v && n < 79; v++)
        out[n++] = (*v >= '0' && *v <= '9') || (*v >= 'a' && *v <= 'z') || (*v >= 'A' && *v <= 'Z') || strchr("._+-", *v) ? *v : '-';
    out[n] = 0;
    if (!n)
        strcpy(out, "0");
}
static void quoted(ak_buf *b, const char *key, const char *value) {
    ak_buf_add(b, "%s\"%s\":", b->size > 1 && b->data[b->size - 1] != '{' ? "," : "", key);
    ak_put_text(b, value, strlen(value));
}
/* The file that says how to start it, as an author would write it; NULL when
 * the program's name does not fit its rules. */
static char *launch_file(const ak_archive *a, const content *what, const char *version, const struct pkg_target *t) {
    struct pkg_application app;
    char why[160];
    const char *program = what->program;
    size_t n = strlen(what->drawer);
    ak_buf b = {0};
    if (n)
        program += n + 1;
    if (!ak_text_path_valid(program, strlen(program)))
        return NULL;
    b.max = PKG_APPLICATION_MAX_SIZE;
    ak_buf_add(&b, "{");
    quoted(&b, "id", a->id);
    ak_buf_add(&b, ",\"launch\":{");
    quoted(&b, "executable", program);
    ak_buf_add(&b, ",\"mode\":\"%s\"}", what->shell ? "shell" : "workbench");
    quoted(&b, "name", leaf_of(program));
    ak_buf_add(&b, ",\"schema\":1,\"targets\":[{\"abi\":\"%s\",\"arch\":\"%s\",\"os\":\"aros\"}]", t->abi, t->cpu);
    quoted(&b, "version", version);
    ak_buf_add(&b, "}\n");
    if (b.bad || pkg_application_parse(b.data, b.size, &app, why, sizeof why)) {
        free(b.data);
        return NULL;
    }
    return b.data;
}
static void file_row(ak_buf *b, int *rows, const char *path, const char *sha, unsigned mode, uint64_t size) {
    ak_buf_add(b, "%s{\"blob\":\"%s\",\"mode\":\"%u\",\"path\":", (*rows)++ ? "," : "", sha, mode);
    ak_buf_path(b, path);
    ak_buf_add(b, ",\"sha256\":\"%s\",\"size\":\"%" PRIu64 "\",\"type\":\"file\"}", sha, size);
}
static apkg_status take(apkg_ctx *c, const char *directory, const char *path, const char *sha, uint64_t size,
                        ak_import_progress *progress) {
    char full[AK_PATH];
    if (ak_path(full, directory, path))
        return APKG_LIMIT;
    int fd = open(full, O_RDONLY);
    if (fd < 0)
        return APKG_IO;
    apkg_status code = ak_blob_ingest(c, sha, size, fd, progress);
    close(fd);
    return code;
}
static char *evidence_of(const ak_archive *a, const apkg_digest *digest) {
    char url[AK_PATH + 160], sha[65];
    ak_buf facts = {0}, b = {0};
    ak_archive_url(a, url, sizeof url);
    ak_tohex(digest->bytes, 32, sha);
    facts.max = b.max = 65536;
    ak_buf_add(&facts, "{\"archive_bytes\":\"%" PRIu64 "\"", a->size);
    quoted(&facts, "category", a->category);
    quoted(&facts, "file", a->file);
    quoted(&facts, "sha256", sha);
    quoted(&facts, "source", APKG_ARCHIVES_NAME);
    ak_buf_add(&facts, ",\"uploaded\":\"%" PRIu64 "\"", (uint64_t)a->date);
    quoted(&facts, "url", url);
    quoted(&facts, "version", a->version);
    ak_buf_add(&facts, "}");
    ak_buf_add(&b, "{\"evidence\":{\"body\":{\"baseline\":[],\"reason\":\"explicit\",\"record\":\"");
    for (size_t i = 0; !facts.bad && i < facts.size; i++)
        ak_buf_add(&b, "%02x", (unsigned char)facts.data[i]);
    ak_buf_add(&b, "\",\"source\":\"archive\"},\"format\":\"apkg-json-1\",\"requires\":[],\"schema\":\"1\",\"type\":\"adoption\"},"
                   "\"preserve\":[],\"unowned\":[]}");
    if (facts.bad || b.bad) {
        free(b.data);
        b.data = NULL;
    }
    free(facts.data);
    return b.data;
}
static apkg_status describe(apkg_ctx *c, const apkg_snapshot *s, const ak_archive *a, const char *directory,
                            const apkg_digest *digest, const apkg_observer *observer, apkg_package **out, apkg_error **e) {
    char *tree = NULL, *launch = NULL, version[80], own[AK_PATH] = "", why[160];
    ak_json j = {0};
    ak_identity identity;
    ak_buf d = {0}, shape = {0};
    struct pkg_target target;
    content what;
    int rows = 0, batched = 0;
    ak_blob_batch batch;
    ak_import_progress progress = {0};
    uint64_t total = 0;
    unsigned long long left = 0, unit = 0;
    *out = NULL;
    progress.observer = observer;
    progress.subject = a->id;
    if (pkg_target_parse(s->target, &target, why, sizeof why))
        return APKG_TARGET;
    apkg_status code = ak_tree_source_read(directory, ak_object_limit(c), &tree, &identity);
    if (code)
        return ak_tree_fail(e, code, "the extracted archive cannot be read", directory);
    if (ak_json_parse(tree, strlen(tree), &j)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_INVALID;
        goto done;
    }
    code = look(directory, &j, a->id, target.cpu, &what, e);
    if (code)
        goto done;
    int list = ak_member(&j, 0, "files");
    /* The drawer everything is in, by the rule of signed packages. */
    d.max = shape.max = ak_object_limit(c);
    ak_buf_add(&shape, "{\"body\":{\"files\":%.*s}}", (int)(j.tokens[list].end - j.tokens[list].start), j.text + j.tokens[list].start);
    {
        ak_json view = {0};
        if (shape.bad || ak_json_parse(shape.data, shape.size, &view)) {
            code = shape.bad ? (apkg_status)shape.bad : APKG_NOMEM;
            goto done;
        }
        if (!ak_drawer_only(&view, what.drawer))
            *what.drawer = 0;
        ak_json_free(&view);
    }
    ak_archive_version(a, version);
    if (*what.program && (launch = launch_file(a, &what, version, &target)))
        snprintf(own, sizeof own, "%s%sapplication.json", what.drawer, *what.drawer ? "/" : "");
    for (size_t i = (size_t)list + 1; i < j.tokens[list].next; i = j.tokens[i].next) {
        uint64_t size = 0;
        (void)ak_u64(&j, ak_member(&j, (int)i, "size"), &size);
        total += ak_equal(&j, ak_member(&j, (int)i, "type"), "file") ? size : 0;
    }
    if (!pkg_fs_free_bytes(c->root, &left, &unit) && left < 2 * total + 1048576u) {
        code = ak_fail(e, APKG_LIMIT, "not enough free space on the volume for this archive", c->root);
        goto done;
    }
    progress.total = total + (launch ? strlen(launch) : 0);
    if (observer && pkg_fs_random(progress.operation_id.bytes, 16)) {
        code = APKG_IO;
        goto done;
    }
    ak_blob_batch_begin(c, &batch);
    batched = 1;
    ak_buf_add(&d, "{\"body\":{\"authority\":\"" AK_UNSIGNED_AUTHORITY "\",\"files\":[");
    for (size_t i = (size_t)list + 1; i <= j.tokens[list].next && !code; i = j.tokens[i].next) {
        char path[AK_PATH] = "", sha[65];
        int end = i == j.tokens[list].next;
        if (!end)
            ak_path_string(&j, ak_member(&j, (int)i, "path"), path, sizeof path);
        if (launch && *own && (end || strcmp(own, path) < 0)) {
            apkg_digest h;
            char full[AK_PATH];
            ak_hash(launch, strlen(launch), &h);
            ak_tohex(h.bytes, 32, sha);
            if (ak_path(full, directory, own) || ak_write(full, launch, strlen(launch), 0))
                code = APKG_IO;
            else
                code = take(c, directory, own, sha, strlen(launch), &progress);
            file_row(&d, &rows, own, sha, 0644, strlen(launch));
            *own = 0;
        }
        if (end || code)
            break;
        if (ak_equal(&j, ak_member(&j, (int)i, "type"), "directory")) {
            ak_buf_add(&d, "%s{\"mode\":\"493\",\"path\":", rows++ ? "," : "");
            ak_buf_path(&d, path);
            ak_buf_add(&d, ",\"type\":\"directory\"}");
            continue;
        }
        uint64_t size = 0, mode = 0644;
        ak_u64(&j, ak_member(&j, (int)i, "size"), &size);
        ak_u64(&j, ak_member(&j, (int)i, "mode"), &mode);
        ak_string(&j, ak_member(&j, (int)i, "sha256"), sha, sizeof sha);
        code = take(c, directory, path, sha, size, &progress);
        if (!strcmp(path, what.program))
            mode |= 0111;
        file_row(&d, &rows, path, sha, (unsigned)((mode & 0777) | 0400), size);
    }
    code = ak_blob_batch_end(c, code);
    batched = 0;
    if (code)
        goto done;
    ak_buf_add(&d, "],\"kind\":\"%s\",\"name\":\"%s\",\"presentation\":{", *what.program ? "application" : "tool", a->id);
    quoted(&d, "category", a->category);
    quoted(&d, "summary", a->summary);
    ak_buf_add(&d, "},\"revision\":\"%" PRIu64 "\",\"target\":\"%s\",\"version\":\"%s\"},\"format\":\"apkg-json-1\",\"requires\":[],"
                   "\"schema\":\"1\",\"type\":\"descriptor\"}",
               (uint64_t)a->date, s->target, version);
    if (d.bad) {
        code = (apkg_status)d.bad;
        goto done;
    }
    code = ak_unsigned_package(c, NULL, (apkg_bytes){(const unsigned char *)d.data, d.size}, out);
    if (!code && !((*out)->adoption = evidence_of(a, digest)))
        code = APKG_NOMEM;
    if (code) {
        apkg_package_free(*out);
        *out = NULL;
        code = ak_fail(e, code, "the archive's files cannot be described as a package", a->file);
    }
done:
    if (batched)
        ak_blob_batch_end(c, code);
    ak_json_free(&j);
    free(tree);
    free(launch);
    free(d.data);
    free(shape.data);
    return code;
}

/* ---- the operation ------------------------------------------------------------ */

static apkg_status refused(const ak_archive *a, const apkg_snapshot *s, const char **old, apkg_error **e) {
    *old = NULL;
    if (a->compat == AK_COMPAT_NO)
        return !strcmp(a->cpu, "source")
                   ? ak_fail(e, APKG_UNSUPPORTED, "the archive contains source code; extract it instead", a->file)
                   : ak_fail(e, APKG_TARGET, "the archive is built for another system", a->file);
    if (a->compat == AK_COMPAT_DATA)
        return ak_fail(e, APKG_UNSUPPORTED, "the archive contains no program to install; extract it instead", a->file);
    if (a->compat != AK_COMPAT_YES)
        return ak_fail(e, APKG_UNSUPPORTED,
                       *a->cpu ? "unknown ABI: the archive name does not state it; the archive can only be "
                                 "downloaded or extracted"
                               : "unknown platform: the archive name does not state it; the archive can only be "
                                 "downloaded or extracted", a->file);
    if (a->format == AK_ARCHIVE_OTHER)
        return ak_fail(e, APKG_UNSUPPORTED, "only ZIP and LHA archives can be installed; download this one instead", a->file);
    if (!ak_valid_name(a->id))
        return ak_fail(e, APKG_UNSUPPORTED, "the archive name cannot be used as an application name; extract it "
                                            "instead", a->file);
    for (size_t i = 0; i < s->nrows; i++)
        if (!strcmp(s->rows[i].name.value.data, a->id)) {
            if (!ak_record_archive(s->records[i]))
                return ak_fail(e, APKG_CONFLICT,
                               "an application of this name is installed from another source; to change to AROS Archives, remove it first",
                               a->id);
            *old = s->records[i];
        }
    return APKG_OK;
}
/* What an operation that was cut off left, a day later: no operation takes
 * that long, so none is using it. */
static void sweep(const char *dir) {
    DIR *d = opendir(dir);
    struct dirent *item;
    struct stat st;
    char path[AK_PATH];
    time_t now = time(NULL);
    while (d && (item = readdir(d)))
        if (!strncmp(item->d_name, "work-", 5) && !ak_path(path, dir, item->d_name) && !stat(path, &st) &&
            S_ISDIR(st.st_mode) && now - st.st_mtime > 86400)
            ak_remove_tree(path);
    if (d)
        closedir(d);
}
apkg_status ak_archive_install(const char *root, const ak_archive *a, apkg_confirm_fn confirm, void *user,
                               const apkg_observer *observer, apkg_result **out, apkg_error **e) {
    int (*unpack)(const char *, const char *, char[160]) = ak_client_unpacker();
    apkg_open_options o = {0};
    apkg_ctx *c = NULL;
    apkg_snapshot *s = NULL;
    apkg_package *p = NULL;
    apkg_plan *plan = NULL;
    apkg_approval *approval = NULL;
    apkg_digest digest;
    unsigned char random[8];
    char *text = NULL, dir[AK_PATH] = "", work[AK_PATH] = "", packed[AK_PATH], tree[AK_PATH], leaf[40], hex[17], why[160] = "";
    const char *old;
    if (e)
        *e = NULL;
    if (!root || !a || !confirm || !out)
        return APKG_INVALID;
    *out = NULL;
    if (!unpack)
        return ak_fail(e, APKG_UNSUPPORTED, "this program does not read archives", a->file);
    o.contract_version = APKG_CONTRACT_VERSION;
    o.struct_size = sizeof o;
    ak_client_store(&o, NULL);
    o.mode = APKG_WRITE;
    o.root = (apkg_text){root, strlen(root)};
    apkg_status code = apkg_open(&o, &c, e);
    if (!code)
        code = apkg_snapshot_read(c, &s, e);
    if (!code && s->view.state != APKG_ROOT_READY)
        code = s->view.state == APKG_ROOT_PENDING ? APKG_RECOVERY_REQUIRED : APKG_POLICY;
    if (!code)
        code = refused(a, s, &old, e);
    if (code)
        goto done;
    /* A drawer of this operation alone, so that two at once do not meet. */
    if (pkg_fs_random(random, sizeof random) || ak_root_data_path(root, "sources", dir, 1) || pkg_fs_mkdirs(dir)) {
        code = ak_fail(e, APKG_IO, "there is no drawer to extract to", root);
        goto done;
    }
    sweep(dir);
    ak_tohex(random, sizeof random, hex);
    snprintf(leaf, sizeof leaf, "work-%s", hex);
    if (ak_path(work, dir, leaf) || ak_path(packed, work, "archive") || ak_path(tree, work, "files") || mkdir(work, 0700) ||
        mkdir(tree, 0700)) {
        code = ak_fail(e, APKG_IO, "there is no drawer to extract to", dir);
        goto done;
    }
    code = ak_archive_fetch_observed(a, packed, observer, &digest, e);
    if (!code && unpack(packed, tree, why))
        code = ak_fail(e, APKG_INVALID, why, a->file);
    if (!code)
        unlink(packed);
    if (!code)
        code = describe(c, s, a, tree, &digest, observer, &p, e);
    if (!code)
        code = old ? apkg_plan_upgrade(c, s, p, &plan, e) : apkg_plan_resolve(c, s, &p, 1, NULL, 0, 0, &plan, e);
    if (code == APKG_POLICY && old && (!e || !*e))
        code = ak_fail(e, code, "the archive offered is not newer than the installed one", a->id);
    ak_remove_tree(work); /* what is needed of it is in the store */
    *work = 0;
    if (!code)
        code = apkg_plan_format(plan, &text);
    if (!code && !confirm(user, plan, text))
        code = APKG_CANCELLED;
    if (!code)
        code = apkg_plan_approve(c, plan, &plan->view.plan_digest, &approval, e);
    if (!code)
        code = apkg_execute(c, plan, approval, observer, out, e);
    if (!code)
        ak_retention(c, plan);
done:
    if (*work)
        ak_remove_tree(work);
    free(text);
    apkg_approval_free(approval);
    apkg_plan_free(plan);
    apkg_package_free(p);
    apkg_snapshot_free(s);
    apkg_close(c);
    return code;
}
apkg_status apkg_client_archive_install(const char *root, const char *name, const char *into, apkg_confirm_fn confirm, void *user,
                                        const apkg_observer *observer, apkg_result **out, apkg_error **e) {
    char *status = NULL, target[64] = "";
    ak_archives l;
    if (e)
        *e = NULL;
    if (!root || !name || !into || !out)
        return APKG_INVALID;
    *out = NULL;
    apkg_status code = apkg_client_root_status(root, 0, &status, e);
    if (code)
        return code;
    char *tab = strchr(status, '\t');
    if (tab && tab[1] != '-')
        snprintf(target, sizeof target, "%.*s", (int)strcspn(tab + 1, "\t\n"), tab + 1);
    apkg_client_text_free(status);
    if (!ak_archives_enabled(root))
        return ak_fail(e, APKG_NOT_FOUND, "AROS Archives is not enabled", name);
    code = ak_archives_read(root, target, &l);
    if (code)
        return ak_fail(e, code, "the saved catalogue of AROS Archives cannot be read", root);
    const ak_archive *a = ak_archives_find(&l, name);
    code = a ? ak_archive_install(into, a, confirm, user, observer, out, e)
             : ak_fail(e, APKG_NOT_FOUND, "AROS Archives has no archive of this name", name);
    ak_archives_free(&l);
    return code;
}
