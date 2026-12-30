/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * PkgManager's Software Sources preferences and its one catalogue
 * (components/arospkg/src/pkgmanager/pm_sources.c), on the host: the same
 * code the window runs on the engine's answers. */
#include "../../components/arospkg/src/pkgmanager/pm_sources.h"
#include "../../components/arospkg/src/pkgmanager/pm_news.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char *list_text =
    "1\taros-archives\t0123456789abcdef0123456789abcdef\thttps://example.org/apkg\tenabled\tkept\t"
    "2026-12-14T10:00:00Z\t2026-12-14\t42\n"
    "2\tlocal\tfedcba9876543210fedcba9876543210\tWork:channel\tdisabled\tnone\t-\t-\t-\n";

static void test_parse(void)
{
    pm_sources s;
    assert(pm_sources_parse(list_text, &s) == 0 && s.n == 2);
    assert(s.v[0].order == 1 && !strcmp(s.v[0].name, "aros-archives") && s.v[0].enabled && s.v[0].has_index);
    assert(!strcmp(s.v[0].endpoint, "https://example.org/apkg") && !strcmp(s.v[0].sequence, "42"));
    assert(!strcmp(s.v[0].published, "2026-12-14") && !strcmp(s.v[0].fetched, "2026-12-14T10:00:00Z"));
    assert(!s.v[1].enabled && !s.v[1].has_index && !s.v[1].fetched[0] && !s.v[1].sequence[0]);
    assert(pm_sources_find(&s, "local") == &s.v[1] && !pm_sources_find(&s, "nope"));
    /* An engine that lists only the four columns of source-list. */
    assert(pm_sources_parse("1\tone\t0123456789abcdef0123456789abcdef\thttps://a/b\n", &s) == 0);
    assert(s.n == 1 && s.v[0].enabled && !s.v[0].has_index);
    assert(pm_sources_parse("", &s) == 0 && s.n == 0);
    assert(pm_sources_parse(NULL, &s) == 0 && s.n == 0);
    assert(pm_sources_parse("garbage without tabs\n", &s) == -1);
}

static void test_time_and_freshness(void)
{
    pm_sources s;
    char out[96];
    long long at = pm_utc_seconds("2026-12-14T10:00:00Z");
    assert(pm_utc_seconds("1970-01-01T00:00:00Z") == 0);
    assert(pm_utc_seconds("2000-03-01T00:00:00Z") == 951868800LL);
    assert(at == 1797242400LL);
    assert(pm_utc_seconds("2026-12-14 10:00:00") == -1 && pm_utc_seconds("") == -1 && pm_utc_seconds(NULL) == -1);
    assert(pm_utc_seconds("2026-13-01T00:00:00Z") == -1);
    pm_sources_parse(list_text, &s);
    pm_source_freshness(&s.v[0], at + 30, out, sizeof out);
    assert(!strcmp(out, "fetched just now"));
    pm_source_freshness(&s.v[0], at + 3 * 3600 + 5, out, sizeof out);
    assert(!strcmp(out, "fetched 3 hours ago"));
    pm_source_freshness(&s.v[0], at + 60, out, sizeof out);
    assert(!strcmp(out, "fetched 1 minute ago"));
    pm_source_freshness(&s.v[0], at + 20LL * 86400, out, sizeof out);
    assert(!strcmp(out, "fetched 20 days ago (old)"));
    pm_source_freshness(&s.v[1], at, out, sizeof out);
    assert(!strcmp(out, "disabled; not fetched yet"));
    /* A clock behind the fetch time says the time itself. */
    pm_source_freshness(&s.v[0], at - 100, out, sizeof out);
    assert(!strcmp(out, "fetched 2026-12-14T10:00:00Z UTC"));
    /* Stale: an enabled source without an index, or one older than two weeks. */
    assert(!pm_sources_stale(&s, at + 3600));
    assert(pm_sources_stale(&s, at + 15LL * 86400));
    s.v[0].has_index = 0;
    assert(pm_sources_stale(&s, at));
    s.v[0].enabled = 0;
    assert(!pm_sources_stale(&s, at));
}

static void test_check_add(void)
{
    pm_sources s;
    char id[33], why[200];
    pm_sources_parse(list_text, &s);
    assert(pm_source_check_add(&s, "mine", "https://example.net/c", "ABCDEF0123456789abcdef0123456789", id, why, sizeof why) == 0);
    assert(!strcmp(id, "abcdef0123456789abcdef0123456789") && !why[0]);
    assert(pm_source_check_add(&s, "usb", "USB0:apkg/channel", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == 0);
    assert(pm_source_check_add(&s, "", "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1 && strstr(why, "name"));
    assert(pm_source_check_add(&s, "-x", "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1);
    assert(pm_source_check_add(&s, "a b", "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1);
    assert(pm_source_check_add(&s, "local", "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1
           && strstr(why, "already"));
    assert(pm_source_check_add(&s, "x", "", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1 && strstr(why, "address"));
    assert(pm_source_check_add(&s, "x", "ftp//nowhere", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1);
    assert(pm_source_check_add(&s, "x", "https://a/\"q\"", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1);
    assert(pm_source_check_add(&s, "x", "https://a", "abcdef", id, why, sizeof why) == -1 && strstr(why, "32"));
    assert(pm_source_check_add(&s, "x", "https://a", "ghijkl0123456789abcdef0123456789", id, why, sizeof why) == -1);
    {
        char longname[80];
        memset(longname, 'a', 64); longname[64] = 0;
        assert(pm_source_check_add(&s, longname, "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == -1);
        longname[63] = 0;
        assert(pm_source_check_add(&s, longname, "https://a", "abcdef0123456789abcdef0123456789", id, why, sizeof why) == 0);
    }
}

/* System Updates tells its states apart, and offers nothing that is not there. */
static void test_system_page(void)
{
    char out[1200];
    pm_system_facts f = {.root_state = "absent", .diagnostic = "", .cpu = "x86_64", .abi = "v1",
                         .exec = "$VER: exec 51.21 (14.12.2026)\r\n", .root = "SYS:", .volume = "AROS", .distribution = "",
                         .version = "", .build = "", .source = "", .how = "HOW", .check = ""};
    assert(pm_system_state_of(&f) == PM_SYS_UNREGISTERED);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "AROS x86_64, ABIv1\n") && strstr(out, "exec 51.21 (14.12.2026)\n") && !strchr(out, '\r'));
    assert(strstr(out, "SYS: (AROS:)\n") && strstr(out, "no record of the files") && strstr(out, "follow the instructions"));
    assert(!strstr(out, "HOW") && !strstr(out, "Update source") && !strstr(out, "ISO"));
    f.root_state = "legacy"; assert(pm_system_state_of(&f) == PM_SYS_UNREGISTERED);
    f.root_state = "ready"; assert(pm_system_state_of(&f) == PM_SYS_UNREGISTERED);     /* applications in SYS: only */
    f.has_system_package = 1;
    f.distribution = "Example"; f.version = "1.0"; f.build = "20261124";
    assert(pm_system_state_of(&f) == PM_SYS_NO_SOURCE);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "Example 1.0\n") && strstr(out, "20261124\n") && !strstr(out, "exec") && strstr(out, "no update source is set"));
    f.source = "example.org"; assert(pm_system_state_of(&f) == PM_SYS_READY);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "example.org\n") && strstr(out, "HOW"));
    f.check = "cannot be reached"; f.check_failed = 1; assert(pm_system_state_of(&f) == PM_SYS_UNREACHABLE);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "cannot be reached") && strstr(out, "was not changed") && !strstr(out, "HOW"));
    f.root_state = "pending"; assert(pm_system_state_of(&f) == PM_SYS_INTERRUPTED);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "apkg recover SYS:"));
    f.root_state = "invalid"; f.diagnostic = "bad record"; assert(pm_system_state_of(&f) == PM_SYS_DAMAGED);
    pm_system_text(&f, out, sizeof out);
    assert(strstr(out, "cannot read its records") && strstr(out, "Reason: bad record"));
    f.root_state = "unreadable"; assert(pm_system_state_of(&f) == PM_SYS_DAMAGED);
    pm_system_text(&f, out, 40);
    assert(strlen(out) == 39);
}

static void test_system(void)
{
    pm_sources s;
    pm_system_source sys;
    pm_sources_parse(list_text, &s);
    assert(pm_system_parse("aros-archives\thttps://example.org/apkg\t0123456789abcdef0123456789abcdef\taros-base\n", &sys) == 0);
    assert(sys.set && !strcmp(sys.package, "aros-base") && pm_system_index(&s, &sys) == 0);
    /* A bare endpoint that is one of the sources is that source. */
    assert(pm_system_parse("-\tWork:channel\tfedcba9876543210fedcba9876543210\t-", &sys) == 0);
    assert(!sys.name[0] && !sys.package[0] && pm_system_index(&s, &sys) == 1);
    /* An endpoint no configured source has is not offered as one. */
    assert(pm_system_parse("-\thttps://elsewhere\tfedcba9876543210fedcba9876543210\t-", &sys) == 0);
    assert(pm_system_index(&s, &sys) == -1);
    assert(pm_system_parse("", &sys) == -1 && !sys.set && pm_system_index(&s, &sys) == -1);
    assert(pm_system_parse(NULL, &sys) == -1);
}

static const char *search_json =
    "{\"results\":["
    "{\"name\":\"Zeta\",\"version\":\"2.0\",\"revision\":3,\"source\":\"aros-archives\",\"authority\":\"tomasz\","
    "\"state\":\"upgrade\",\"also\":[{\"source\":\"local\",\"version\":\"1.5\"}],\"summary\":\"Terminal\"},"
    "{\"name\":\"alpha\",\"version\":\"1.0\",\"revision\":1,\"source\":\"aros-archives\",\"authority\":\"jk\","
    "\"state\":\"install\",\"also\":[],\"summary\":\"First app\"},"
    "{\"name\":\"beta\",\"version\":\"0.9\",\"revision\":1,\"source\":\"local\",\"authority\":\"jk\","
    "\"state\":\"current\",\"also\":[],\"summary\":\"\"},"
    "{\"name\":\"aros-base\",\"version\":\"20261213\",\"revision\":1,\"source\":\"aros-archives\",\"authority\":\"aros\","
    "\"state\":\"system\",\"also\":[],\"summary\":\"The system\"},"
    "{\"name\":\"gamma\",\"version\":\"3\",\"revision\":1,\"source\":\"aros-archives\",\"authority\":\"other\","
    "\"state\":\"conflict\",\"also\":[],\"summary\":\"Two publishers\"}"
    "],\"sources\":[]}";

static void test_catalogue(void)
{
    pm_apps a;
    const char *installed = "Zeta\t1.0\tTerminal emulator\tSystem/Shell\nbeta\t0.9\tBeta app\tGames\nlonely\t5\t\t\n";
    assert(pm_apps_build(search_json, installed, &a) == 0);
    assert(a.n == 6 && a.updates == 1);
    /* Sorted by name without regard to case. */
    assert(!strcmp(a.v[0].name, "alpha") && !strcmp(a.v[1].name, "aros-base") && !strcmp(a.v[2].name, "beta"));
    assert(!strcmp(a.v[3].name, "gamma") && !strcmp(a.v[4].name, "lonely") && !strcmp(a.v[5].name, "Zeta"));
    assert(a.v[0].action == PM_ACT_INSTALL && !a.v[0].installed && a.v[0].revision == 1);
    assert(a.v[1].action == PM_ACT_NONE);           /* system: through System Updates */
    assert(a.v[2].action == PM_ACT_INSTALLED && a.v[2].installed && !strcmp(a.v[2].summary, "Beta app"));
    assert(!strcmp(a.v[2].category, "Games") && !strcmp(a.v[2].installed_version, "0.9"));
    assert(a.v[3].action == PM_ACT_NONE && !a.v[3].installed);
    assert(a.v[4].action == PM_ACT_INSTALLED && !a.v[4].source[0] && !strcmp(a.v[4].version, "5"));
    assert(a.v[5].action == PM_ACT_UPDATE && !strcmp(a.v[5].installed_version, "1.0") && !strcmp(a.v[5].version, "2.0"));
    assert(!strcmp(a.v[5].also, "local=1.5") && !strcmp(a.v[5].authority, "tomasz") && a.v[5].revision == 3);
    /* The catalogue's summary wins; the category comes from the record. */
    assert(!strcmp(a.v[5].summary, "Terminal") && !strcmp(a.v[5].category, "System/Shell"));
    assert(!strcmp(pm_action_label(a.v[5].action), "Update") && !strcmp(pm_action_label(a.v[0].action), "Install"));
    assert(!strcmp(pm_action_label(a.v[2].action), "Installed") && !strcmp(pm_action_label(PM_ACT_NONE), ""));
    /* Search, as the window filters. */
    assert(pm_app_matches(&a.v[5], "zet") && pm_app_matches(&a.v[5], "TERM") && !pm_app_matches(&a.v[5], "xyz"));
    assert(pm_app_matches(&a.v[0], "") && pm_app_matches(&a.v[0], NULL));
    pm_apps_free(&a);
    assert(a.n == 0 && !a.v);
    /* Without a readable search: the installed rows alone. */
    assert(pm_apps_build("{not json", installed, &a) == -1 && a.n == 0);
    assert(pm_apps_build(NULL, installed, &a) == 0 && a.n == 3 && a.updates == 0);
    assert(a.v[0].action == PM_ACT_INSTALLED && !a.v[0].source[0]);
    pm_apps_free(&a);
    assert(pm_apps_build("{\"results\":[]}", NULL, &a) == 0 && a.n == 0);
    pm_apps_free(&a);
    assert(pm_apps_build("{\"results\":{}}", NULL, &a) == -1);
    assert(pm_action_for("older", 1) == PM_ACT_INSTALLED && pm_action_for("unavailable", 0) == PM_ACT_NONE);
    assert(pm_action_for("other-authority", 1) == PM_ACT_INSTALLED);
    assert(pm_action_for("included", 0) == PM_ACT_NONE && pm_state_text("included")[0]);
    assert(pm_state_text("conflict")[0] && !pm_state_text("unknown-word")[0]);
}

/* An installed system package with another version offered waits for a
   restart; one at the offered version is simply installed. */
static void test_restart_and_details(void)
{
    pm_apps a;
    pm_details d;
    const pm_offer *o;
    assert(pm_apps_build(search_json, "aros-base\t20261208\t\t\n", &a) == 0);
    assert(!strcmp(a.v[1].name, "aros-base") && a.v[1].action == PM_ACT_RESTART && a.restarts == 1 && a.updates == 1);
    assert(!strcmp(pm_action_label(PM_ACT_RESTART), "Needs restart"));
    pm_apps_free(&a);
    assert(pm_apps_build(search_json, "aros-base\t20261213\t\t\n", &a) == 0);
    assert(a.v[1].action == PM_ACT_INSTALLED && a.restarts == 0);
    pm_apps_free(&a);
    assert(pm_details_parse("{\"name\":\"client\",\"offers\":["
        "{\"app_first_added\":null,\"archive_bytes\":\"1200\",\"authority\":\"abab\",\"category\":null,\"chosen\":false,"
        "\"first_added\":null,\"license\":null,\"repository\":null,\"revision\":\"3\",\"signature\":\"valid\","
        "\"source\":\"main\",\"summary\":null,\"system\":false,\"target\":\"x86_64-aros-v1-native\","
        "\"target_matches\":true,\"trust\":\"accepted\",\"version\":\"1.2\"},"
        "{\"app_first_added\":\"2026-11-16\",\"archive_bytes\":\"3565158\",\"authority\":\"abab\",\"category\":\"util\","
        "\"chosen\":true,\"first_added\":\"2026-11-20\",\"license\":\"MIT\",\"repository\":\"https://example.org/r\","
        "\"revision\":\"4\",\"signature\":\"valid\",\"source\":\"AROS Packages\",\"summary\":\"Client\",\"system\":false,"
        "\"target\":\"x86_64-aros-v1-native\",\"target_matches\":true,\"trust\":\"accepted\",\"version\":\"2.0\"}],"
        "\"state\":\"upgrade\"}", &d) == 0);
    assert(d.n == 2 && !strcmp(d.name, "client") && !strcmp(d.state, "upgrade"));
    assert(!d.v[0].license[0] && d.v[0].archive_bytes == 1200 && !d.v[0].chosen);
    o = pm_details_chosen(&d);
    assert(o && !strcmp(o->source, "AROS Packages") && !strcmp(o->version, "2.0") && o->revision == 4);
    assert(o->archive_bytes == 3565158 && !strcmp(o->license, "MIT") && !strcmp(o->repository, "https://example.org/r"));
    assert(!strcmp(o->signature, "valid") && !strcmp(o->trust, "accepted") && o->target_matches && !o->system);
    assert(!strcmp(o->app_first_added, "2026-11-16"));
    assert(pm_details_parse("{\"results\":[]}", &d) == -1 && d.n == 0);
    assert(pm_details_parse(NULL, &d) == -1);
}

/* What each row offers, its name and its version: arospkg 0.8 showed the
   name people know, started an installed program from the list, and said
   why not where it could not. */
static void test_rows(void)
{
    pm_apps a;
    char v[240];
    int i;
    const char *json =
        "{\"results\":["
        "{\"name\":\"igame\",\"version\":\"2.4\",\"revision\":4,\"source\":\"main\",\"authority\":\"t\","
        "\"archive_bytes\":\"812345\",\"category\":\"game/launcher\",\"target\":\"x86_64-aros-v11-native\","
        "\"state\":\"current\",\"also\":[],\"summary\":\"Game launcher\"},"
        "{\"name\":\"zlib-dev\",\"version\":\"1.3\",\"revision\":1,\"source\":\"main\",\"authority\":\"t\","
        "\"state\":\"install\",\"also\":[],\"summary\":\"\"}],\"sources\":[]}";
    const char *installed = "igame\t2.4\t\t\nfonts\t1\t\t\nbad\t1\t\t\naros-base\t2\t\t\nquiet\t1\t\t\n";
    const char *start = "igame\tready\tiGame\tiGame/iGame\t\n"
        "fonts\tnone\t\t\tit has no program to start\n"
        "bad\tbroken\t\t\tits application.json cannot be read\n"
        "aros-base\tnone\t\t\tit is part of the system\n"
        "zlib-dev\tready\tNot installed\t\t\n"
        "nobody\tready\t\t\t\n";
    assert(pm_apps_build(json, installed, &a) == 0 && a.n == 6);
    for (i = 0; i < a.n; i++) if (!strcmp(a.v[i].name, "aros-base")) strcpy(a.v[i].state, "system");
    pm_start_apply(&a, 0, start);
    for (i = 0; i < a.n; i++) {
        const pm_app *r = &a.v[i];
        if (!strcmp(r->name, "igame")) {
            assert(!strcmp(pm_app_title(r), "iGame") && !strcmp(r->program, "iGame/iGame"));
            assert(pm_row_does(r) == PM_ROW_RUN && !strcmp(pm_row_label(r), "Run"));
            assert(r->archive_bytes == 812345 && !strcmp(r->target, "x86_64-aros-v11-native"));
            assert(pm_app_matches(r, "iGame") && pm_app_matches(r, "launcher") && pm_app_matches(r, "GAME/"));
        } else if (!strcmp(r->name, "fonts") || !strcmp(r->name, "bad")) {
            assert(pm_row_does(r) == PM_ROW_OPEN && !strcmp(pm_row_label(r), "Open folder") && r->why[0]);
            assert(!strcmp(pm_app_title(r), r->name));
        } else if (!strcmp(r->name, "aros-base") || !strcmp(r->name, "quiet"))
            assert(pm_row_does(r) == PM_ROW_PAGE && !strcmp(pm_row_label(r), "Installed"));
        else {
            /* Not installed: nothing to start, whatever the lines say. */
            assert(pm_row_does(r) == PM_ROW_INSTALL && !strcmp(pm_row_label(r), "Install") && !r->title[0]);
        }
    }
    /* Titles order the list. */
    for (i = 0; i < a.n; i++) if (!strcmp(a.v[i].name, "aros-base")) strcpy(a.v[i].title, "ZZ System");
    pm_apps_sort(&a);
    assert(!strcmp(a.v[a.n - 1].name, "aros-base"));
    /* The source is worth a column only when there is a choice. */
    assert(!pm_apps_show_source(&a, 1) && pm_apps_show_source(&a, 2));
    strcpy(a.v[0].also, "local=1");
    assert(pm_apps_show_source(&a, 1));
    pm_apps_free(&a);
    assert(pm_apps_build(search_json, "Zeta\t1.0\t\t\n", &a) == 0);
    pm_app_version(&a.v[a.n - 1], v, sizeof v);
    assert(!strcmp(v, "1.0 -> 2.0") && pm_row_does(&a.v[a.n - 1]) == PM_ROW_UPDATE);
    pm_app_version(&a.v[0], v, sizeof v);
    assert(!strcmp(v, "1.0"));
    pm_apps_free(&a);
    /* As the engine lists what is installed, with the revision; and the
       requirements of the offered build. */
    assert(pm_apps_build("{\"results\":[{\"name\":\"eza\",\"version\":\"1.0\",\"revision\":4,\"source\":\"main\",\"authority\":\"t\","
        "\"requires_system\":[{\"id\":\"a.library\",\"min_version\":\"3\",\"type\":\"library\"}],"
        "\"state\":\"upgrade\",\"also\":[],\"summary\":\"\"}],\"sources\":[]}",
        "eza\t1.0 (revision 3)\t\t\nmine\t2 (revision 12)\t\t\n", &a) == 0 && a.n == 2);
    pm_app_version(&a.v[0], v, sizeof v);
    assert(!strcmp(v, "1.0, revision 3 -> 4") && !strcmp(a.v[0].installed_version, "1.0") && a.v[0].installed_revision == 3);
    assert(!strcmp(a.v[0].requires, "[{\"id\":\"a.library\",\"min_version\":\"3\",\"type\":\"library\"}]"));
    pm_app_version(&a.v[1], v, sizeof v);
    assert(!strcmp(v, "2") && !strcmp(a.v[1].version, "2") && a.v[1].revision == 12 && !a.v[1].requires[0]);
    pm_apps_free(&a);
}

/* What the author calls Testing or Experimental, and a further build beside
   the one that is taken by itself. */
static void test_maturity(void)
{
    pm_apps a;
    assert(pm_apps_build("{\"results\":["
        "{\"name\":\"calm\",\"version\":\"1\",\"source\":\"m\",\"state\":\"current\",\"maturity\":\"stable\","
        "\"preview\":{\"maturity\":\"testing\",\"version\":\"2\"}},"
        "{\"name\":\"owb\",\"version\":\"13\",\"source\":\"m\",\"state\":\"install\",\"maturity\":\"experimental\"}]}",
        "calm\t1\t\t\nold\t1\t\t\n", &a) == 0 && a.n == 3);
    assert(!strcmp(pm_maturity_word(a.v[0].maturity), "Stable") && !strcmp(a.v[0].preview, "2"));
    assert(pm_maturity_level(a.v[0].preview_maturity) == 1 && a.v[0].action == PM_ACT_INSTALLED && !a.updates);
    assert(!strcmp(pm_maturity_word(a.v[1].maturity), "Not stated"));
    assert(pm_maturity_level(a.v[2].maturity) == 2 && !strcmp(pm_maturity_word(a.v[2].maturity), "Experimental"));
    /* An archive states none, whatever a signed source offers of that name. */
    assert(pm_apps_archives(&a, "{\"results\":[{\"id\":\"calm\",\"name\":\"calm\",\"version\":\"1\",\"state\":\"current\"},"
        "{\"id\":\"new\",\"name\":\"new\",\"version\":\"1\",\"state\":\"archive\"}]}") == 0 && a.n == 4);
    for (int i = 0; i < a.n; i++) if (a.v[i].archive) assert(!a.v[i].maturity[0] && !a.v[i].preview[0]);
    pm_apps_free(&a);
}

/* Applications in other drawers, on the rows of the main one. */
static void test_places(void)
{
    static const char *json = "{\"results\":["
        "{\"name\":\"word\",\"version\":\"2.0\",\"source\":\"main\",\"state\":\"%s\"},"
        "{\"name\":\"spell\",\"version\":\"2.0\",\"source\":\"main\",\"state\":\"%s\"},"
        "{\"name\":\"grid\",\"version\":\"1.0\",\"source\":\"main\",\"state\":\"install\"}]}";
    char text[700];
    pm_places p;
    pm_apps a;
    int i;
    assert(pm_places_parse("Work:Office\there\tspell word\nZip:Shelf\taway\tgrid lost\nWork:Empty\there\t\n", &p) == 0 && p.n == 3);
    assert(p.v[0].here && !p.v[1].here && !strcmp(p.v[1].names, "grid lost") && !p.v[2].names[0]);
    assert(!strcmp(pm_places_path(&p, 0, "SYS:Packages"), "SYS:Packages") && !strcmp(pm_places_path(&p, 2, "SYS:Packages"), "Zip:Shelf"));
    /* spell is in both drawers; only the one in the place is behind. */
    snprintf(text, sizeof text, json, "install", "current");
    assert(pm_apps_build(text, "spell\t2.0\t\t\n", &a) == 0 && a.n == 3 && !a.updates);
    snprintf(text, sizeof text, json, "upgrade", "upgrade");
    assert(pm_apps_place(&a, 1, text, "word\t1.0\t\t\nspell\t1.0\t\t\n") == 0 && a.n == 3 && a.updates == 2);
    assert(pm_apps_away(&a, 2, p.v[1].names) == 0 && a.n == 4 && a.updates == 2);
    for (i = 0; i < a.n; i++) {
        const pm_app *r = &a.v[i];
        if (!strcmp(r->name, "word")) assert(r->installed && r->place == 1 && r->action == PM_ACT_UPDATE && !strcmp(r->installed_version, "1.0"));
        else if (!strcmp(r->name, "spell")) assert(r->place == 1 && !strcmp(r->installed_version, "1.0"));
        else assert(!r->installed && r->place == 2 && r->action == PM_ACT_NONE && !strcmp(r->state, "away") && pm_state_text(r->state)[0]);
    }
    /* What is said about a drawer is for what is there. */
    pm_start_apply(&a, 0, "word\tready\tWord\tx\t\n");
    for (i = 0; i < a.n; i++) assert(a.v[i].start != PM_START_READY);
    pm_start_apply(&a, 1, "word\tready\tWord\tx\t\n");
    pm_apps_free(&a);
    pm_places_free(&p);
}

static void test_needs(void)
{
    static const char *needs =
        "{\"conflicts\":[{\"min_version\":null,\"name\":\"oldtool\"}],"
        "\"depends\":[{\"min_version\":\"1.2\",\"name\":\"base\"},{\"min_version\":null,\"name\":\"fonts\"}],"
        "\"needed_by\":[\"client\",\"tool\"],\"recommends\":[],\"replaces\":[],"
        "\"requires_system\":[{\"detail\":\"version 5 found\",\"id\":\"crt.library\",\"min_version\":\"2\",\"state\":\"satisfied\",\"type\":\"library\"},"
        "{\"detail\":\"not found\",\"id\":\"muimaster.library\",\"min_version\":\"0\",\"state\":\"missing\",\"type\":\"library\"}]}";
    char json[1600];
    pm_needs n;
    pm_details d;
    assert(!strcmp(pm_needs_word(&(pm_needs){0}), ""));
    assert(pm_needs_parse(needs, &n) == 0 && n.known);
    assert(!strcmp(n.depends, "base 1.2 or later, fonts") && !strcmp(n.conflicts, "oldtool") && !n.recommends[0]);
    assert(!strcmp(n.needed_by, "client, tool"));
    assert(!strcmp(n.system, "crt.library 2: satisfied (version 5 found)\nmuimaster.library: missing (not found)"));
    assert(n.missing == 1 && n.satisfied == 1 && !strcmp(n.missing_text, "muimaster.library"));
    assert(!strcmp(pm_needs_word(&n), "missing"));
    assert(pm_needs_parse("{\"requires_system\":[]}", &n) == 0 && !strcmp(pm_needs_word(&n), "none"));
    assert(pm_needs_parse("{}", &n) == -1 && !n.known);
    assert(pm_needs_parse(NULL, &n) == -1);
    /* In the details answer the chosen offer carries them. */
    snprintf(json, sizeof json, "{\"name\":\"x\",\"offers\":[{\"source\":\"a\",\"version\":\"1\",\"chosen\":false,\"needs\":null},"
             "{\"source\":\"b\",\"version\":\"2\",\"chosen\":true,\"needs\":%s}],\"state\":\"install\"}", needs);
    assert(pm_details_parse(json, &d) == 0 && d.n == 2 && d.needs.known && d.needs.missing == 1);
}

/* The last refresh, from the record the Shell reads too, and the sources it
   could not read. */
static void test_last_refresh(void)
{
    pm_apps a;
    pm_last l;
    pm_sources s;
    pm_trouble t;
    char out[600];
    const char *record =
        "{ \"schema\": 1, \"mode\": \"last-update\",\n \"catalogue\": \"https://example.org\", \"refreshed\": \"2026-12-23 10:15\","
        " \"compared_with\": \"2026-12-20\",\n \"catalogue_sha256\": \"aa\",\n \"recorded\": true, \"current\": true,\n"
        " \"first_catalogue\": false, \"first_reason\": \"\",\n \"counts\": { \"new_applications\": 1 },\n \"items\": [\n"
        " { \"id\": \"alpha\", \"kind\": \"new-application\", \"returned\": false, \"version\": \"1.0\" },\n"
        " { \"id\": \"gone\", \"kind\": \"new-build\", \"returned\": false, \"version\": \"1\" },\n"
        " { \"id\": \"gamma\", \"kind\": \"updated\", \"returned\": false, \"version\": \"3\", \"old_version\": \"2\" },\n"
        " { \"id\": \"zeta\", \"kind\": \"updated\", \"returned\": false, \"version\": \"2.0\", \"old_version\": \"1.0\" } ] }";
    assert(pm_apps_build(search_json, "Zeta\t1.0\t\t\n", &a) == 0);
    pm_last_apply(record, &a, &l);
    assert(l.recorded && !l.first && l.apps == 1 && l.builds == 1 && l.updated == 2 && l.updated_installed == 1 && l.listed == 3);
    assert(a.v[0].last_kind == PM_LAST_NEW && a.v[0].last_rank == 1 && !strcmp(pm_last_word(&a.v[0]), "new"));
    assert(a.v[a.n - 1].last_kind == PM_LAST_UPDATED && a.v[a.n - 1].last_rank == 3);
    assert(!a.v[2].last_rank && !pm_last_word(&a.v[2])[0]);
    pm_last_done(&l, "Refreshed AROS Packages", out, sizeof out);
    assert(!strcmp(out, "Refreshed AROS Packages: 1 new application, 1 new build, 2 new versions (1 for installed applications). "
                        "Choose \"Last refresh\" to list them."));
    pm_last_line(&l, 2, out, sizeof out);
    assert(!strcmp(out, "Refresh of 2026-12-23 10:15: 1 new application, 1 new build, 2 new versions (1 for installed applications); "
                        "some are filtered out."));
    /* No record, and one that is not a record. */
    pm_last_apply(NULL, &a, &l);
    assert(!l.recorded && !a.v[0].last_rank);
    pm_last_line(&l, 0, out, sizeof out);
    assert(strstr(out, "No refresh is recorded"));
    pm_last_done(&l, "Refreshed X", out, sizeof out);
    assert(!strcmp(out, "Refreshed X."));
    pm_last_apply("{\"results\":[]}", &a, &l);
    assert(!l.recorded);
    pm_last_apply("{ \"schema\": 1, \"refreshed\": \"2026-12-23 10:15\", \"first_catalogue\": true, \"first_reason\": "
                  "\"This is the first catalogue.\", \"items\": [ { \"id\": \"alpha\", \"kind\": \"recently-added\" } ] }", &a, &l);
    assert(l.first && !strcmp(pm_last_word(&a.v[0]), "added"));
    pm_last_done(&l, "Refreshed X", out, sizeof out);
    assert(!strncmp(out, "Refreshed X. This is the first catalogue.", 41));
    pm_apps_free(&a);

    pm_sources_parse(list_text, &s);
    s.v[1].enabled = 1;
    memset(&t, 0, sizeof t);
    pm_trouble_note(&t, "aros-archives\trefreshed\t2026-12-23T10:00:00Z\t-\t43\t-\nlocal\toffline\t-\t-\t-\tno route\n");
    pm_trouble_words(&t, &s, out, sizeof out);
    assert(!strcmp(out, "Could not reach local; using the last downloaded catalogue."));
    assert(pm_trouble_of(&t, "local") == 1 && !pm_trouble_of(&t, "aros-archives"));
    /* A refresh of the other source alone says nothing about this one. */
    pm_trouble_note(&t, "aros-archives\trefused\t-\t-\t-\tbad signature\n");
    pm_trouble_words(&t, &s, out, sizeof out);
    assert(strstr(out, "Could not reach local;") && strstr(out, " aros-archives was refused:"));
    pm_trouble_note(&t, "aros-archives\tcurrent\t-\t-\t-\t-\nlocal\trefreshed\t-\t-\t-\t-\n");
    pm_trouble_words(&t, &s, out, sizeof out);
    assert(!out[0] && !t.n);
    pm_trouble_note(&t, NULL);
    pm_trouble_note(&t, "local\toffline\t-\n");
    s.v[1].enabled = 0;             /* disabled: nothing to say */
    pm_trouble_words(&t, &s, out, sizeof out);
    assert(!out[0]);
}

static void test_archives(void)
{
    /* What a signed source and AROS Archives offer, in one list. */
    static const char json[] = "{\"results\":["
        "{\"name\":\"tool\",\"version\":\"9.0\",\"revision\":\"1\",\"source\":\"main\",\"authority\":\"k\",\"state\":\"other-authority\",\"summary\":\"Signed\",\"category\":\"utility\"},"
        "{\"name\":\"both\",\"version\":\"2.0\",\"revision\":\"1\",\"source\":\"main\",\"state\":\"upgrade\",\"category\":\"game\"}]}";
    static const char rows[] = "{\"results\":["
        "{\"name\":\"archives/both\",\"id\":\"both\",\"state\":\"archive-other\",\"version\":\"3\",\"file\":\"both.zip\",\"format\":\"zip\",\"bytes\":\"5\"},"
        "{\"name\":\"fresh\",\"id\":\"fresh\",\"state\":\"archive\",\"version\":\"1.5\",\"summary\":\"New \\u00e9\",\"category\":\"game/puzzle\",\"file\":\"fresh.lha\",\"format\":\"lha\",\"uploaded\":\"2026-01-02\",\"url\":\"https://x/f\",\"bytes\":\"2048\"},"
        "{\"name\":\"tool\",\"id\":\"tool\",\"state\":\"archive-update\",\"version\":\"1.1\",\"file\":\"tool.zip\",\"bytes\":\"7\"},"
        "{\"name\":\"rar\",\"id\":\"rar\",\"state\":\"archive-format\",\"version\":\"0\",\"file\":\"rar.rar\"},"
        "{\"name\":\"old\",\"id\":\"old\",\"state\":\"archive-unavailable\",\"version\":\"1\",\"file\":\"old.zip\",\"target_cpu\":\"i386\",\"target_abi\":\"v0\"},"
        "{\"name\":\"pics\",\"id\":\"pics\",\"state\":\"archive-data\",\"version\":\"1\",\"file\":\"pics.zip\"}],\"hidden\":\"3\"}";
    pm_apps a;
    pm_source s;
    int i;
    const pm_app *tool = NULL, *both = NULL, *other = NULL, *fresh = NULL, *rar = NULL, *old = NULL, *pics = NULL;
    char target[120];
    assert(!pm_apps_build(json, "tool\t1.0\tMine\tutility\nboth\t1.0\n", &a) && a.updates == 1);
    assert(!pm_apps_archives(&a, rows) && a.n == 7);
    for (i = 0; i < a.n; i++) {
        const pm_app *v = &a.v[i];
        if (!strcmp(v->name, "tool")) tool = v;
        if (!strcmp(v->name, "both")) both = v;
        if (!strcmp(v->name, "archives/both")) other = v;
        if (!strcmp(v->name, "fresh")) fresh = v;
        if (!strcmp(v->name, "rar")) rar = v;
        if (!strcmp(v->name, "old")) old = v;
        if (!strcmp(v->name, "pics")) pics = v;
    }
    /* Installed from there: its own update, the signed one only named. */
    assert(tool && tool->archive && tool->action == PM_ACT_UPDATE && !strcmp(tool->source, PM_ARCHIVES_NAME));
    assert(!strcmp(tool->version, "1.1") && !strcmp(tool->installed_version, "1.0") && !strcmp(tool->also, "main=9.0"));
    /* Update all counts the signed one alone. */
    assert(both && !both->archive && both->action == PM_ACT_UPDATE && a.updates == 1 && a.archive_updates == 1);
    assert(other && !strcmp(pm_app_title(other), "both") && other->action == PM_ACT_NONE && pm_row_does(other) == PM_ROW_PAGE && pm_app_can_get(other));
    assert(fresh && fresh->action == PM_ACT_INSTALL && fresh->archive_bytes == 2048 && !strcmp(fresh->uploaded, "2026-01-02"));
    assert(pm_app_matches(fresh, "puzzle") && pm_state_text(fresh->state)[0]);
    assert(rar && rar->action == PM_ACT_NONE && !rar->version[0] && pm_app_can_get(rar));
    /* What cannot be installed has a button too, to the page that says why. */
    assert(old && pm_row_does(old) == PM_ROW_PAGE && !strcmp(pm_row_label(old), "Details") && pm_state_text(old->state)[0]);
    pm_archive_target(old, target, sizeof target);
    assert(!strcmp(target, "incompatible (built for i386 ABIv0)"));
    assert(pics && !strcmp(pm_row_label(pics), "Details") && pm_app_can_get(pics) && pm_state_text(pics->state)[0]);
    pm_archive_target(pics, target, sizeof target);
    assert(strstr(target, "any system"));
    assert(pm_apps_archives(&a, "{}") == -1 && a.n == 7 && !pm_apps_archives(&a, NULL));
    pm_apps_free(&a);
    /* With the source off and nothing of it installed there is no row. */
    assert(!pm_apps_build(NULL, "", &a) && !pm_apps_archives(&a, "{\"results\":[],\"hidden\":\"0\"}") && !a.n);
    pm_apps_free(&a);
    assert(!pm_archives_source("{\"archives\":{\"age_seconds\":null,\"enabled\":true,\"endpoint\":\"https://x/\",\"fetched\":null,\"index\":\"none\",\"name\":\"AROS Archives\"}}", &s));
    assert(s.enabled && !s.has_index && !s.fetched[0] && !s.channel[0] && !strcmp(s.name, PM_ARCHIVES_NAME));
    assert(pm_archives_source("{}", &s) == -1 && !s.enabled);
}

int main(void)
{
    test_archives();
    test_parse();
    test_time_and_freshness();
    test_check_add();
    test_system();
    test_system_page();
    test_catalogue();
    test_restart_and_details();
    test_rows();
    test_maturity();
    test_places();
    test_needs();
    test_last_refresh();
    puts("pm_sources: OK");
    return 0;
}
