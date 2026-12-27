/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 John Knipper
 * Common journal participants for package-tree changes. Included by execute.c
 * to share locking, publication, durable markers, results and event ownership.
 */
static size_t change_limit(apkg_ctx *c) {
    return ak_object_limit(c);
}
static int change_path(char *out, const char *txn, const char *prefix,
                       size_t i) {
    char leaf[64];
    snprintf(leaf, sizeof leaf, "%s-%zu", prefix, i);
    return ak_path(out, txn, leaf);
}
/* The inventory names every file with its hash. The object number, where the
 * volume has them, also tells an equal tree of someone else from ours. */
static int tree_matches(apkg_ctx *c, const char *path, const char *expected,
                        uint64_t dev, uint64_t ino) {
    ak_identity st = {0};
    char *got = NULL;
    apkg_status status = ak_tree_read(path, change_limit(c), &got, &st);
    int bad = status != APKG_OK;
    char *normalized = NULL;
    if (!bad) {
        status = ak_tree_normalize(expected, &normalized);
        if (status)
            bad = 1;
    }
    if (!bad)
        bad =
            strcmp(got, normalized) ||
            (ino && ((!st.by_path && (uint64_t)st.st_ino != ino) ||
                     (uint64_t)st.st_dev != dev));
    free(normalized);
    free(got);
    if (status == APKG_NOMEM)
        errno = ENOMEM;
    return bad;
}
/* The drawer is the one expected, or absent where nothing is: its identity,
 * not what is in it. A volume without object numbers cannot tell two drawers
 * apart otherwise than by their contents, so there they are read. */
static int tree_stands(apkg_ctx *c, const char *path, const char *expected,
                       uint64_t dev, uint64_t ino) {
    ak_identity st = {0};
    if (ak_lstat(path, &st))
        return errno != ENOENT || strcmp(expected, "null") != 0;
    if (st.by_path)
        return tree_matches(c, path, expected, dev, ino);
    return !strcmp(expected, "null") || !S_ISDIR(st.metadata.st_mode) ||
           (ino && ((uint64_t)st.st_ino != ino || (uint64_t)st.st_dev != dev));
}
/* An adoption that leaves a drawer exactly as it is changes records only: the
 * drawer is neither copied nor renamed, and a program running from it is no
 * obstacle. Read from the approved plan, so recovery decides the same. */
int ak_change_keeps(const ak_json *plan, size_t i) {
    int before = ak_member(plan, (int)i, "before"),
        next = ak_member(plan, (int)i, "next");
    uint64_t kind;
    if (ak_u64(plan, ak_member(plan, ak_member(plan, 0, "body"), "kind"), &kind) ||
        kind != APKG_PLAN_ADOPT || before < 0 || next < 0 ||
        plan->tokens[before].type == 'n')
        return 0;
    size_t n = plan->tokens[before].end - plan->tokens[before].start;
    return n == (size_t)(plan->tokens[next].end - plan->tokens[next].start) &&
           !memcmp(plan->text + plan->tokens[before].start,
                   plan->text + plan->tokens[next].start, n);
}
/* Called after tree_matches; without object numbers it compares the volume. */
static int new_identity(const char *txn, size_t i, const char *tree,
                        int write) {
    char p[AK_PATH], text[96];
    ak_identity st;
    unsigned char *bytes = NULL;
    size_t n;
    int len, bad;
    if (change_path(p, txn, "new-id", i) || ak_stat(tree, &st) ||
        !ak_identity_known(&st))
        return -1;
    len =
        snprintf(text, sizeof text, "%llu:%llu", (unsigned long long)st.st_dev,
                 (unsigned long long)(st.by_path ? 0 : st.st_ino));
    if (write)
        return ak_write(p, text, (size_t)len, 1);
    if (ak_read(p, &bytes, &n, sizeof text))
        return -1;
    bad = n != (size_t)len || memcmp(bytes, text, n);
    free(bytes);
    return bad;
}
static int inventory_stage(apkg_ctx *c, const char *tree, const char *raw,
                           const char *fallback) {
    ak_json j = {0};
    size_t i;
    int arr, bad = 0;
    uint64_t mode;
    if (ak_json_parse(raw, strlen(raw), &j))
        return -1;
    if (mkdir(tree, 0700) || stage_package(c, tree, &j, fallback)) {
        bad = 1;
        goto done;
    }
    arr = ak_member(&j, 0, "files");
    /* Set directory modes after all descendants have been written. */
    for (i = (size_t)arr + 1; i < j.tokens[arr].next; i = j.tokens[i].next) {
        char rel[AK_PATH], path[AK_PATH];
        if (!ak_equal(&j, ak_member(&j, (int)i, "type"), "directory"))
            continue;
        if (ak_path_string(&j, ak_member(&j, (int)i, "path"), rel, sizeof rel) ||
            !ak_valid_path(rel) || ak_path(path, tree, rel) ||
            ak_u64(&j, ak_member(&j, (int)i, "mode"), &mode) || mode > 0777 ||
            chmod(path, (mode_t)mode) ||
            stage_attributes(path, &j, (int)i, mode)) {
            bad = 1;
            goto done;
        }
    }
    if (ak_u64(&j, ak_member(&j, 0, "mode"), &mode) || mode > 0777 ||
        chmod(tree, (mode_t)mode) || stage_attributes(tree, &j, 0, mode) ||
        sync_tree(tree))
        bad = 1;
done:
    ak_json_free(&j);
    if (!bad)
        bad = tree_matches(c, tree, raw, 0, 0);
    return bad;
}
/* A drawer that is held itself (a Shell path, an assign, PROGDIR: of a running
 * program) keeps its object: its entries move to old-N and the new ones move
 * in, so what holds it finds the new files there. Markers of participant N:
 * "swap" before anything of it is touched, "swap-out" when every old entry is
 * in old-N, "swap-undone" when an undo has taken every new entry out again.
 * An entry is moved by one rename and so is always in exactly one place. */
static int swap_mark(const char *txn, const char *what, size_t i, int write) {
    char p[AK_PATH], leaf[64];
    snprintf(leaf, sizeof leaf, "%s-%zu", what, i);
    if (write)
        return marker(txn, leaf);
    return ak_path(p, txn, leaf) ? -1 : ak_exists(p);
}
static int move_entries(const char *from, const char *to, int point) {
    for (;;) {
        char a[AK_PATH], b[AK_PATH], name[256] = "";
        DIR *d = opendir(from);
        struct dirent *entry;
        if (!d)
            return -1;
        errno = 0;
        while (!*name && (entry = readdir(d)))
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
                snprintf(name, sizeof name, "%s", entry->d_name);
        int bad = !*name && errno;
        closedir(d);
        if (bad)
            return -1;
        if (!*name)
            return ak_sync_dir(from) || ak_sync_dir(to);
        if (ak_path(a, from, name) || ak_path(b, to, name) || ak_publish(a, b) ||
            ak_fault(point))
            return -1;
    }
}
/* The drawer's own mode and attributes, as `raw` records them. */
static int drawer_attributes(const char *tree, const char *raw) {
    ak_json j = {0};
    uint64_t mode;
    if (ak_json_parse(raw, strlen(raw), &j))
        return -1;
    int bad = ak_u64(&j, ak_member(&j, 0, "mode"), &mode) || mode > 0777 ||
              chmod(tree, (mode_t)mode) || stage_attributes(tree, &j, 0, mode);
    ak_json_free(&j);
    return bad;
}
static int swap_do(const char *txn, size_t i, const char *live, const char *backup,
                   const char *staged, const char *was, const char *to) {
    return swap_mark(txn, "swap", i, 1) || ak_fault(110) || mkdir(backup, 0700) ||
           ak_sync_dir(txn) || move_entries(live, backup, 111) ||
           drawer_attributes(backup, was) || swap_mark(txn, "swap-out", i, 1) ||
           ak_fault(112) || move_entries(staged, live, 113) ||
           drawer_attributes(live, to) || ak_sync_dir(live);
}
/* Back to the old entries, from any point of swap_do or of itself. */
static int swap_undo(const char *txn, size_t i, const char *live, const char *backup,
                     const char *staged, const char *was) {
    int out = swap_mark(txn, "swap-out", i, 0), undone = swap_mark(txn, "swap-undone", i, 0),
        held = ak_exists(backup);
    if (out < 0 || undone < 0 || held < 0)
        return -1;
    if (out && !undone && (move_entries(live, staged, 114) || swap_mark(txn, "swap-undone", i, 1)))
        return -1;
    if (!held)
        return 0;
    return move_entries(backup, live, 115) || drawer_attributes(live, was) ||
           ak_sync_dir(live) || rmdir(backup) || ak_sync_dir(txn);
}
/* The drawer that held the package before the change, whatever is in it now. */
static int same_drawer(const char *path, uint64_t dev, uint64_t ino) {
    ak_identity st = {0};
    return !ak_lstat(path, &st) && S_ISDIR(st.metadata.st_mode) &&
           (!ino || ((st.by_path || (uint64_t)st.st_ino == ino) && (uint64_t)st.st_dev == dev));
}
static int changes_validate(apkg_ctx *c, const ak_json *plan, int *array) {
    int b = ak_member(plan, 0, "body");
    uint64_t dev, ino;
    char hex[AK_PATH * 2 + 1], expected[AK_PATH * 2 + 1];
    size_t i, x;
    static const char *const fields[] = {"action", "anchor_dev", "anchor_ino",
                                         "before", "changes",    "generation",
                                         "kind",   "new_state",  "root_path"};
    char legacy[AK_PATH], recorded[AK_PATH];
    if (ak_legacy_db(c->root) != 0 ||
        ak_path(legacy, c->root, ".pkg") || ak_exists(legacy) != 0)
        return -1;
    if (!ak_fields_optional(plan, b, fields, 9,
                            (const char *const[]){"origins", "requirements",
                                                  "system"},
                            3) ||
        !ak_place_records_valid(plan, ak_member(plan, b, "system")) ||
        !ak_origins_valid(plan, ak_member(plan, b, "origins")) ||
        !ak_requirements_valid(plan, ak_member(plan, b, "requirements")) ||
        ak_u64(plan, ak_member(plan, b, "anchor_dev"), &dev) ||
        ak_u64(plan, ak_member(plan, b, "anchor_ino"), &ino) || !ino ||
        dev != (uint64_t)c->binding.st_dev ||
        ino != (uint64_t)c->binding.st_ino ||
        !ak_physical(c->anchor, &c->binding))
        return -1;
    if (ak_recorded_path(c->root, recorded))
        return -1;
    ak_tohex((unsigned char *)recorded, strlen(recorded), expected);
    if (ak_string(plan, ak_member(plan, b, "root_path"), hex, sizeof hex) ||
        strcmp(hex, expected))
        return -1;
    *array = ak_member(plan, b, "changes");
    if (*array < 0 || plan->tokens[*array].type != '[')
        return -1;
    for (i = (size_t)*array + 1; i < plan->tokens[*array].next;
         i = plan->tokens[i].next) {
        char name[256];
        static const char *const f[] = {"before", "dev", "ino", "name", "next"};
        if (!ak_fields(plan, (int)i, f, 5) ||
            ak_string(plan, ak_member(plan, (int)i, "name"), name,
                      sizeof name) ||
            !ak_valid_name(name) ||
            ak_u64(plan, ak_member(plan, (int)i, "dev"), &dev) ||
            ak_u64(plan, ak_member(plan, (int)i, "ino"), &ino))
            return -1;
        for (x = (size_t)*array + 1; x < i; x = plan->tokens[x].next)
            if (ak_equal(plan, ak_member(plan, (int)x, "name"), name))
                return -1;
    }
    return 0;
}
/* `finishing` is an operation on applications that carries on after its own
 * decision, in the same process and under the same lock: the trees whose
 * contents were read right before the decision are then only recognised.
 * Recovery of an operation that was cut off reads all of them, always. */
static apkg_status recover_changes_locked(apkg_ctx *c, apkg_result *r,
                                          const char *txn, const ak_json *plan,
                                          int finishing,
                                          const apkg_observer *o,
                                          apkg_error **e) {
    unsigned char *old = NULL, *next = NULL, *id = NULL;
    size_t on = 0, nn = 0, idn = 0, i, index = 0;
    int arr, decision, b = ak_member(plan, 0, "body");
    char state[AK_PATH], dummy[AK_PATH], hex[65], before[65];
    apkg_digest h;
    apkg_status code = APKG_RECOVERY_REQUIRED;
    if (changes_validate(c, plan, &arr) || paths(c, dummy, state) ||
        has(txn, "ready") != 1 ||
        read_in_limit(txn, "old-state", &old, &on, change_limit(c)) ||
        read_in_limit(txn, "new-state", &next, &nn, change_limit(c)) ||
        read_in_limit(txn, "archive-id", &id, &idn, 32) || idn != 32 ||
        ak_hex((char *)id, r->view.operation_id.bytes, 16))
        goto done;
    {
        int t = ak_member(plan, b, "new_state");
        if (t < 0 || plan->tokens[t].end - plan->tokens[t].start != nn ||
            memcmp(plan->text + plan->tokens[t].start, next, nn))
            goto done;
    }
    ak_hash(old, on, &h);
    ak_tohex(h.bytes, 32, hex);
    if (ak_string(plan, ak_member(plan, b, "before"), before, sizeof before) ||
        strcmp(before, hex))
        goto done;
    decision = has(txn, "decision");
    if (decision < 0 || ak_fault(6))
        goto done;
    if (decision) {
        if (exact_state(state, old, on) && exact_state(state, next, nn))
            goto done;
    } else if (exact_state(state, old, on))
        goto done;
    /* First validate every participant before recovery touches any of them. */
    for (i = (size_t)arr + 1; i < plan->tokens[arr].next;
         i = plan->tokens[i].next, index++) {
        char name[256], live[AK_PATH], backup[AK_PATH], *was = NULL, *to = NULL;
        uint64_t dev, ino;
        int bad = 0, held, swap = swap_mark(txn, "swap", index, 0);
        ak_string(plan, ak_member(plan, (int)i, "name"), name, sizeof name);
        ak_u64(plan, ak_member(plan, (int)i, "dev"), &dev);
        ak_u64(plan, ak_member(plan, (int)i, "ino"), &ino);
        was = ak_slice(plan, ak_member(plan, (int)i, "before"));
        to = ak_slice(plan, ak_member(plan, (int)i, "next"));
        if (!was || !to || ak_path(live, c->root, name) ||
            change_path(backup, txn, "old", index)) {
            free(was);
            free(to);
            goto done;
        }
        held = ak_exists(backup);
        if (ak_change_keeps(plan, i))
            /* Never moved. What a program wrote to it since is no part of
             * this change and does not stand in the way of its recovery. */
            bad = held != 0 || ak_exists(live) != 1;
        else if (swap < 0)
            bad = 1;
        else if (swap && decision)
            bad = finishing ? tree_stands(c, live, to, dev, ino) || tree_stands(c, backup, was, 0, 0)
                            : tree_matches(c, live, to, dev, ino) || tree_matches(c, backup, was, 0, 0);
        else if (swap)
            /* Entries of both versions may be in either place, and a running
             * program may have written its own; each goes back by its name. */
            bad = !same_drawer(live, dev, ino) || (held && !same_drawer(backup, 0, 0));
        else if (decision && finishing)
            bad = tree_stands(c, live, to, 0, 0) ||
                  (strcmp(to, "null") && new_identity(txn, index, live, 0)) ||
                  tree_stands(c, backup, was, dev, ino);
        else if (decision)
            bad = tree_matches(c, live, to, 0, 0) ||
                  (strcmp(to, "null") && new_identity(txn, index, live, 0)) ||
                  (strcmp(was, "null") && held != 1) ||
                  (held == 1 && tree_matches(c, backup, was, dev, ino));
        else if (held == 1)
            bad = tree_matches(c, backup, was, dev, ino) ||
                  (ak_exists(live) != 0 && (tree_matches(c, live, to, 0, 0) ||
                                            new_identity(txn, index, live, 0)));
        else if (held == 0) {
            if (!strcmp(was, "null") && ak_exists(live) == 1)
                bad = tree_matches(c, live, to, 0, 0) ||
                      new_identity(txn, index, live, 0);
            else
                bad = tree_matches(c, live, was, dev, ino);
        } else
            bad = 1;
        free(was);
        free(to);
        if (bad)
            goto done;
    }
    if (!decision) {
        index = 0;
        for (i = (size_t)arr + 1; i < plan->tokens[arr].next;
             i = plan->tokens[i].next, index++) {
            char name[256], live[AK_PATH], backup[AK_PATH], restored[AK_PATH];
            int oldtok = ak_member(plan, (int)i, "before");
            int was_absent = plan->tokens[oldtok].type == 'n';
            if (ak_change_keeps(plan, i))
                continue;
            ak_string(plan, ak_member(plan, (int)i, "name"), name, sizeof name);
            if (ak_path(live, c->root, name) ||
                change_path(backup, txn, "old", index) ||
                change_path(restored, txn, "restored", index))
                goto done;
            int held_old = ak_exists(backup), present = ak_exists(live), swap = swap_mark(txn, "swap", index, 0);
            if (held_old < 0 || present < 0 || swap < 0)
                goto done;
            if (swap) {
                char staged[AK_PATH], *was = ak_slice(plan, oldtok);
                int bad = !was || change_path(staged, txn, "new", index) ||
                          swap_undo(txn, index, live, backup, staged, was);
                free(was);
                if (bad || ak_fault(106))
                    goto done;
                continue;
            }
            if (held_old == 1) {
                if (present == 1 &&
                    (ak_publish(live, restored) || ak_sync_dir(c->root) ||
                     ak_sync_dir(txn)))
                    goto done;
                if (ak_publish(backup, live) || ak_sync_dir(c->root) ||
                    ak_sync_dir(txn))
                    goto done;
            } else if (was_absent && present == 1) {
                if (ak_publish(live, restored) || ak_sync_dir(c->root) ||
                    ak_sync_dir(txn))
                    goto done;
            }
            if (ak_fault(106))
                goto done;
        }
    } else {
        if (exact_state(state, next, nn)) {
            /* The state is published last: until it holds the new record,
             * system files may be partly placed. Finish them forward; a
             * file that already holds its signed bytes is done. */
            uint64_t sequence = 0;
            ak_place_progress placing = {o, r, &sequence, APKG_PHASE_RECOVER};
            /* Started from another system and interrupted: the system
             * booted from the half-placed root does not finish it itself. */
            if (ak_place_offline(c, plan, 1307, e))
                goto done;
            if (ak_place_apply(c, plan, old, on, txn, o ? &placing : NULL,
                               e) ||
                state_publish(state, txn, change_limit(c)))
                goto done;
        }
        if (aside_clear(state))
            goto done;
    }
    if (ak_sync_dir(c->root) || ak_fault(7))
        goto done;
    {
        char archived[AK_PATH];
        if (journal_archive(c, txn, (const char *)id, archived))
            goto done;
        {
            /* A renewal moves the root's drawer to its new identity now that
             * its journal is retained; a later change does it otherwise. */
            ak_layout L;
            if (decision && ak_layout_resolve(c->root, &L) == APKG_OK && *L.adopt &&
                ak_layout_ensure(&L, NULL) == APKG_OK && ak_layout_history_entry(&L, (const char *)id, archived))
                archived[0] = 0;
        }
        strcpy(r->record, archived);
        r->view.record.data = (unsigned char *)r->record;
        r->view.record.size = strlen(archived);
    }
    result_set(r, APKG_OK, decision ? APKG_COMMITTED : APKG_RESTORED);
    code = APKG_OK;
    /* A placed system has no rollback, and after it nothing earlier can be
     * rolled back either: the store keeps only what the installed versions
     * list. A failure here leaves a larger store, nothing else. */
    if (decision && ak_member(plan, b, "system") >= 0)
        (void)ak_store_prune(c, 0, NULL, NULL);
done:
    free(old);
    free(next);
    free(id);
    if (code)
        result_set(r, code, APKG_NEEDS_RECOVERY);
    return code;
}
/* `contents` as in recover_changes_locked: without it a tree is recognised by
 * its identity alone, where its files have just been read. */
static int changes_preflight(apkg_ctx *c, const apkg_plan *p, const ak_json *j,
                             int arr, int after, int contents) {
    size_t i, index = 0;
    char txn[AK_PATH], state[AK_PATH];
    char legacy[AK_PATH];
    if (ak_legacy_db(c->root) != 0 ||
        ak_path(legacy, c->root, ".pkg") || ak_exists(legacy) != 0)
        return -1;
    errno = 0;
    if (!ak_physical(c->anchor, &c->binding) || paths(c, txn, state) ||
        exact_file(state, (const unsigned char *)p->before_state,
                   strlen(p->before_state)))
        return -1;
    for (i = (size_t)arr + 1; i < j->tokens[arr].next;
         i = j->tokens[i].next, index++) {
        char name[256], path[AK_PATH], *raw;
        uint64_t dev = 0, ino = 0;
        int bad, keeps = ak_change_keeps(j, i),
                 swap = after && !keeps ? swap_mark(txn, "swap", index, 0) : 0;
        if (swap < 0)
            return -1;
        if (ak_string(j, ak_member(j, (int)i, "name"), name, sizeof name) ||
            ak_path(path, c->root, name))
            return -1;
        if (!after || keeps || swap) {
            ak_u64(j, ak_member(j, (int)i, "dev"), &dev);
            ak_u64(j, ak_member(j, (int)i, "ino"), &ino);
        }
        raw = ak_slice(j, ak_member(j, (int)i, after ? "next" : "before"));
        if (!raw)
            return -1;
        bad = contents ? tree_matches(c, path, raw, dev, ino)
                       : tree_stands(c, path, raw, dev, ino);
        if (!bad && after && !keeps && !swap && strcmp(raw, "null"))
            bad = new_identity(txn, index, path, 0);
        if (!bad && after && !keeps) {
            char backup[AK_PATH];
            char *old = ak_slice(j, ak_member(j, (int)i, "before"));
            ak_u64(j, ak_member(j, (int)i, "dev"), &dev);
            ak_u64(j, ak_member(j, (int)i, "ino"), &ino);
            if (swap)
                dev = ino = 0;
            if (!old || change_path(backup, txn, "old", index))
                bad = 1;
            else
                bad = contents ? tree_matches(c, backup, old, dev, ino)
                               : tree_stands(c, backup, old, dev, ino);
            free(old);
        }
        free(raw);
        if (bad)
            return -1;
    }
    return 0;
}
/* Refuse while something holds a file or a drawer inside the live tree of
 * participant i, which the change would move into the journal. 0 free or
 * nothing to move; `drawer` is set when only the drawer itself is held. */
static apkg_status change_in_use(apkg_ctx *c, const ak_json *j, size_t i,
                                 int point, int *drawer, apkg_error **e) {
    char name[256], live[AK_PATH], held[AK_PATH];
    int before = ak_member(j, (int)i, "before"), busy;
    if (before < 0 || j->tokens[before].type == 'n' || ak_change_keeps(j, i))
        return APKG_OK;
    if (ak_string(j, ak_member(j, (int)i, "name"), name, sizeof name) ||
        ak_path(live, c->root, name))
        return APKG_IO;
    *drawer = 0;
    busy = ak_in_use(live, held, sizeof held, drawer);
    if (!busy && ak_fault(point)) {
        snprintf(held, sizeof held, "%s", live);
        busy = 1;
    }
    if (busy < 0)
        return APKG_IO;
    if (!busy)
        return APKG_OK;
    return ak_fail(e, APKG_BUSY,
                   "in use; close the program that uses it and try again. If none "
                   "is running, restart the system",
                   held);
}
static apkg_status execute_changes_locked(apkg_ctx *c, const apkg_plan *p,
                                          const apkg_snapshot *s,
                                          const apkg_observer *o,
                                          apkg_result *r, apkg_error **e) {
    ak_json j = {0};
    char txn[AK_PATH], active[AK_PATH], state[AK_PATH], hex[65], id[33];
    ak_identity preparation;
    size_t i, index = 0;
    int arr, ready = 0, decided = 0;
    uint64_t seq = 0;
    apkg_status code = APKG_IO;
    if (ak_json_parse(p->raw, p->view.canonical.size, &j)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_INVALID;
        goto done;
    }
    if (changes_validate(c, &j, &arr)) {
        code = APKG_STALE;
        goto done;
    }
    if (paths(c, txn, state)) {
        code = errno == ENOMEM ? APKG_NOMEM : errno == EIO ? APKG_IO : APKG_STALE;
        goto done;
    }
    if (emit(o, r, &seq, APKG_PHASE_CHECK, 1, c->root)) {
        code = APKG_CANCELLED;
        goto done;
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto done;
    code = APKG_IO;
    if (changes_preflight(c, p, &j, arr, 0, 1)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto done;
    }
    code = ak_place_recheck(c, &j, s->raw, s->view.source_record.size);
    if (!code)
        code = ak_place_busy(c, &j, 1304, e);
    if (code)
        goto done;
    /* First check, before anything is written: a refusal leaves nothing. */
    for (i = (size_t)arr + 1; i < j.tokens[arr].next; i = j.tokens[i].next) {
        int drawer;
        code = change_in_use(c, &j, i, 1301, &drawer, e);
        if (code)
            goto done;
    }
    code = journal_home(c, p->root_record, e);
    if (code)
        goto done;
    if (paths(c, txn, state)) {
        code = errno == ENOMEM ? APKG_NOMEM : errno == EIO ? APKG_IO : APKG_LIMIT;
        goto done;
    }
    code = APKG_IO;
    if (preparation_start(c, r, txn, active, &preparation)) {
        code = errno == EEXIST || errno == ESTALE ? APKG_STALE
               : errno == ENAMETOOLONG            ? APKG_LIMIT
               : errno == ENOMEM                  ? APKG_NOMEM
                                                  : APKG_IO;
        goto done;
    }
    if (ak_fault(1201))
        goto prepare_fail;
    ak_tohex(r->view.operation_id.bytes, 16, id);
    ak_tohex(p->view.plan_digest.bytes, 32, hex);
    if (write_in(txn, "archive-id", id, 32) ||
        write_in(txn, "plan", p->raw, p->view.canonical.size) ||
        write_in(txn, "plan-sha", hex, 64) ||
        write_in(txn, "old-state", s->raw, s->view.source_record.size) ||
        write_in(txn, "new-state", p->root_record, strlen(p->root_record)) ||
        ak_fault(1) || ak_fault(1202))
        goto prepare_fail;
    {
        int body = ak_member(&j, 0, "body"),
            state_token = ak_member(&j, body, "new_state"),
            installed =
                ak_member(&j, ak_member(&j, state_token, "body"), "installed");
        for (size_t row = (size_t)installed + 1; row < j.tokens[installed].next;
             row = j.tokens[row].next) {
            int desc = ak_member(&j, (int)row, "descriptor"),
                files = ak_member(&j, ak_member(&j, desc, "body"), "files");
            for (size_t file = (size_t)files + 1; file < j.tokens[files].next;
                 file = j.tokens[file].next) {
                apkg_status retained = ak_blob_inline(c, &j, (int)file);
                if (retained) {
                    code = retained;
                    goto prepare_fail;
                }
            }
        }
    }
    uint64_t packages = 0;
    for (i = (size_t)arr + 1; i < j.tokens[arr].next; i = j.tokens[i].next)
        packages++;
    for (i = (size_t)arr + 1; i < j.tokens[arr].next;
         i = j.tokens[i].next, index++) {
        if (ak_change_keeps(&j, i))
            continue;
        char staged[AK_PATH], origin[AK_PATH], name[256],
            *raw = ak_slice(&j, ak_member(&j, (int)i, "next"));
        if (ak_string(&j, ak_member(&j, (int)i, "name"), name, sizeof name) ||
            ak_path(origin, c->root, name)) {
            free(raw);
            goto prepare_fail;
        }
        if (!raw || change_path(staged, txn, "new", index)) {
            free(raw);
            goto prepare_fail;
        }
        {
            int before = ak_member(&j, (int)i, "before"),
                files = ak_member(&j, before, "files");
            ak_blob_batch batch;
            apkg_status kept = APKG_OK;
            /* One flush for all the files of a package (blob.c). */
            ak_blob_batch_begin(c, &batch);
            ak_objects_hold(c);
            if (files >= 0)
                for (size_t file = (size_t)files + 1; !kept &&
                     file < j.tokens[files].next; file = j.tokens[file].next) {
                    char rel[AK_PATH], source[AK_PATH], sha[65];
                    uint64_t size;
                    if (!ak_equal(&j, ak_member(&j, (int)file, "type"), "file"))
                        continue;
                    if (ak_path_string(&j, ak_member(&j, (int)file, "path"), rel,
                                  sizeof rel) ||
                        ak_path(source, origin, rel) ||
                        ak_string(&j, ak_member(&j, (int)file, "sha256"), sha,
                                  sizeof sha) ||
                        ak_u64(&j, ak_member(&j, (int)file, "size"), &size))
                        kept = errno == ENOMEM ? APKG_NOMEM : APKG_IO;
                    else
                        kept = ak_blob_retain(c, sha, size, source);
                }
            ak_objects_release(c);
            kept = ak_blob_batch_end(c, kept);
            if (kept) {
                free(raw);
                errno = kept == APKG_NOMEM ? ENOMEM : EIO;
                goto prepare_fail;
            }
        }
        if (strcmp(raw, "null") && (inventory_stage(c, staged, raw, origin) ||
                                    new_identity(txn, index, staged, 1))) {
            free(raw);
            goto prepare_fail;
        }
        free(raw);
        emit_packages(o, r, &seq, name, index + 1, packages);
    }
    char parent[AK_PATH];
    if (ak_fault(1203) || marker(txn, "ready") || ak_fault(1204) ||
        preparation_publish(txn, active, &preparation, r))
        goto prepare_fail;
    ready = 1;
    if (ak_parent(c->root, parent) || ak_fault(1205) || ak_sync_dir(parent))
        goto fail;
    if (ak_fault(2))
        goto fail;
    if (emit(o, r, &seq, APKG_PHASE_STAGE, 1, c->root)) {
        code = APKG_CANCELLED;
        goto fail;
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto fail;
    code = APKG_IO;
    if (changes_preflight(c, p, &j, arr, 0, 1)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto fail;
    }
    index = 0;
    for (i = (size_t)arr + 1; i < j.tokens[arr].next;
         i = j.tokens[i].next, index++) {
        char name[256], live[AK_PATH], backup[AK_PATH], staged[AK_PATH];
        int before = ak_member(&j, (int)i, "before"),
            next = ak_member(&j, (int)i, "next");
        if (ak_change_keeps(&j, i))
            continue;
        ak_string(&j, ak_member(&j, (int)i, "name"), name, sizeof name);
        ak_path(live, c->root, name);
        change_path(backup, txn, "old", index);
        change_path(staged, txn, "new", index);
        /* Second check, right before this tree leaves its name. Trees
         * already moved go back through the journal. */
        int drawer;
        code = change_in_use(c, &j, i, index ? 1303 : 1302, &drawer, e);
        if (code)
            goto fail;
        code = APKG_IO;
        /* A removal takes the drawer away whoever holds it: what holds it
         * keeps an object without a name, and the archive keeps the files. */
        if (drawer && j.tokens[before].type != 'n' && j.tokens[next].type != 'n') {
            char *was = ak_slice(&j, before), *to = ak_slice(&j, next);
            int bad = !was || !to || swap_do(txn, index, live, backup, staged, was, to);
            free(was);
            free(to);
            if (bad)
                goto fail;
            goto applied;
        }
        if (j.tokens[before].type != 'n' &&
            (ak_publish(live, backup) || ak_sync_dir(c->root) ||
             ak_sync_dir(txn)))
            goto fail;
        if (ak_fault(101))
            goto fail;
        if (j.tokens[next].type != 'n' &&
            (ak_publish(staged, live) || ak_sync_dir(c->root) ||
             ak_sync_dir(txn)))
            goto fail;
    applied:
        if (ak_fault(102) || ak_fault(3))
            goto fail;
        if (emit(o, r, &seq, APKG_PHASE_APPLY, 1, name)) {
            code = APKG_CANCELLED;
            goto fail;
        }
    }
    code = ak_plan_inputs_check(c, p, o);
    if (code)
        goto fail;
    code = APKG_IO;
    if (changes_preflight(c, p, &j, arr, 1, 1)) {
        code = errno == ENOMEM ? APKG_NOMEM : APKG_STALE;
        goto fail;
    }
    if (p->system) {
        /* System files are written after the decision and never taken
         * back: this is the last boundary where the live root is compared
         * with the approved records and a cancellation is honoured. */
        code = ak_place_recheck(c, &j, s->raw, s->view.source_record.size);
        if (!code)
            code = ak_place_ready(c, &j, e);
        if (!code)
            code = ak_place_busy(c, &j, 1305, e);
        if (code)
            goto fail;
        if (emit(o, r, &seq, APKG_PHASE_APPLY, 1, c->root)) {
            code = APKG_CANCELLED;
            goto fail;
        }
        code = APKG_IO;
    }
    decided = 1;
    if (marker(txn, "decision"))
        goto fail;
    emit(o, r, &seq, APKG_PHASE_COMMIT, 0, c->root);
    /* The same trees as right before the decision. An update of the system
     * goes on to place files, and reads them all once more. */
    if (changes_preflight(c, p, &j, arr, 1, p->system != NULL) || ak_fault(4))
        goto fail;
    {
        ak_place_progress placing = {o, r, &seq, APKG_PHASE_APPLY};
        if (ak_place_apply(c, &j, s->raw, s->view.source_record.size, txn,
                           &placing, e))
            goto fail;
    }
    if (state_publish(state, txn, change_limit(c)) || ak_fault(5))
        goto fail;
    code = recover_changes_locked(c, r, txn, &j, !p->system, NULL, NULL);
    if (!code) {
        r->view.committed_generation.state = APKG_KNOWN;
        r->view.committed_generation.value = p->view.generation + 1;
    }
    goto done;
prepare_fail:
    code = errno == ENOMEM    ? APKG_NOMEM
           : errno == EILSEQ  ? APKG_INTEGRITY
           : errno == ENOEXEC ? APKG_TARGET
           : errno == ENOENT  ? APKG_NOT_FOUND
                              : APKG_IO;
    if (errno == EEXIST || errno == ESTALE)
        code = APKG_STALE;
    char cleanup_parent[AK_PATH];
    if (ak_parent(c->root, cleanup_parent) ||
        preparation_discard(txn, &preparation, cleanup_parent))
        code = APKG_IO;
    result_set(r, code, APKG_UNCHANGED);
    goto done;
fail:
    if (!decided && ready) {
        apkg_status recovered =
            recover_changes_locked(c, r, txn, &j, 0, NULL, NULL);
        if (!recovered)
            result_set(r, code, APKG_RESTORED);
        else {
            code = APKG_RECOVERY_REQUIRED;
            result_set(r, code, APKG_NEEDS_RECOVERY);
        }
    } else {
        code = APKG_RECOVERY_REQUIRED;
        result_set(r, code, APKG_NEEDS_RECOVERY);
    }
done:
    ak_json_free(&j);
    if (code && r->view.status == APKG_OK)
        result_set(r, code, APKG_UNCHANGED);
    return code;
}
