/* Pictures of an application: the catalogue's, and those a distribution put
 * into ROOT/media/<id>/, which arospkg 0.8 showed too. */
#include "../../components/arospkg/src/pkgmanager/pm_media.h"
#include "apkg_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failed;
#define CHECK(x) do { if (!(x)) { failed++; fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); } } while (0)

static void put(const char *root, const char *path, const char *text, int w, int h)
{
    unsigned char head[33] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    char full[700], *p;
    FILE *f;
    snprintf(full, sizeof full, "%s/%s", root, path);
    for (p = full + 1; (p = strchr(p, '/')); p++) { *p = 0; mkdir(full, 0755); *p = '/'; }
    f = fopen(full, "wb");
    if (!f) { failed++; return; }
    head[18] = (unsigned char)(w >> 8); head[19] = (unsigned char)w;
    head[22] = (unsigned char)(h >> 8); head[23] = (unsigned char)h;
    head[24] = 8; head[25] = 6;
    if (text) fputs(text, f); else fwrite(head, 1, sizeof head, f);
    fclose(f);
}
static int ends(const char *s, const char *end)
{
    size_t a = strlen(s), b = strlen(end);
    return a >= b && !strcmp(s + a - b, end);
}

int main(void)
{
    static pm_media_files m;
    char root[] = "/tmp/pm-media-XXXXXX", path[700], cmd[80], drawer[700];
    if (!mkdtemp(root)) return 1;
    pm_media_get(root, "folio", NULL, &m);
    CHECK(!m.icon[0] && !m.nshots);
    pm_media_dir(root, NULL, drawer, sizeof drawer);
    CHECK(!pm_media_icon_small(root, drawer, "folio", path, sizeof path) && !path[0]);

    put(root, "media/folio/icon.png", NULL, 64, 64);
    put(root, "media/folio/icon-small.png", NULL, 24, 24);
    put(root, "media/folio/1.png", NULL, 640, 400);
    put(root, "media/folio/3.png", NULL, 640, 400);
    put(root, "media/folio/captions.txt", "one\ntwo\nthree\n", 0, 0);
    pm_media_get(root, "folio", NULL, &m);
    CHECK(ends(m.icon, "/media/folio/icon.png") && !strstr(m.icon, "own"));
    CHECK(m.nshots == 2 && ends(m.shot[1], "3.png") && !strcmp(m.caption[1], "three"));
    pm_media_dir(root, NULL, drawer, sizeof drawer);
    CHECK(pm_media_icon_small(root, drawer, "folio", path, sizeof path) && ends(path, "/media/folio/icon-small.png"));

    /* The catalogue's go first, and its screenshots are not mixed with them. */
    put(root, "own/media/folio/icon.png", NULL, 64, 64);
    put(root, "own/media/folio/2.png", NULL, 640, 400);
    put(root, "own/media/folio/captions.txt", "\nnew\n", 0, 0);
    pm_media_get(root, "folio", NULL, &m);
    CHECK(ends(m.icon, "/own/media/folio/icon.png"));
    CHECK(m.nshots == 1 && ends(m.shot[0], "/own/media/folio/2.png") && !strcmp(m.caption[0], "new"));
    snprintf(cmd, sizeof cmd, "rm -r %s", root);
    if (system(cmd)) failed++;
    if (failed) { printf("test_pm_media: %d failed\n", failed); return 1; }
    puts("test_pm_media: ok");
    return 0;
}

/* What the engine answers: the root's data drawer. */
apkg_status apkg_client_root_data(const char *root, const char *leaf, int create, char *out, size_t n)
{
    (void)leaf; (void)create;
    snprintf(out, n, "%s/own", root);
    return APKG_OK;
}

/* The rest of what pm_media.c calls: files, and a network that is never used here. */
#include "../../components/arospkg/src/libpkg/util.h"
#include "../../components/arospkg/src/libpkg/zip.h"
long u_size(const char *path)
{
    struct stat st;
    return stat(path, &st) ? -1 : (long)st.st_size;
}
char *u_read_all(const char *path, size_t *len)
{
    long size = u_size(path);
    FILE *f = size < 0 ? NULL : fopen(path, "rb");
    char *text = f ? calloc(1, (size_t)size + 1) : NULL;
    size_t n = text ? fread(text, 1, (size_t)size, f) : 0;
    if (f) fclose(f);
    if (len) *len = n;
    return text;
}
int u_mkdir(const char *path) { (void)path; abort(); }
int u_delete(const char *path) { (void)path; abort(); }
int u_publish(const char *tmp, const char *dest) { (void)tmp; (void)dest; abort(); }
int u_write_atomicish(const char *path, const char *text) { (void)path; (void)text; abort(); }
int zip_extract(const char *archive, const char *dest, const char *strip, long max_file, long max_total, zip_cb cb, void *user, char why[160])
{
    (void)archive; (void)dest; (void)strip; (void)max_file; (void)max_total; (void)cb; (void)user; (void)why;
    abort();
}
apkg_status apkg_client_fetch(const char *url, const char *path, const char *sha256, uint64_t max, apkg_digest *digest, uint64_t *size, apkg_error **error)
{
    (void)url; (void)path; (void)sha256; (void)max; (void)digest; (void)size; (void)error;
    abort();
}
void apkg_error_free(apkg_error *e) { (void)e; }
const apkg_error_view *apkg_error_get(const apkg_error *e) { (void)e; return NULL; }
