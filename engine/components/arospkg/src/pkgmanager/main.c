/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak <https://tomaszstaniak.com>
 * Copyright (c) 2026 John Knipper
 *
 * PkgManager -- the Zune front end of apkg. The window of arospkg 0.8 over
 * the common engine: the rows are the one catalogue the enabled Software
 * Sources give (apkg source-search) and what the root has installed, every
 * change is a signed plan made and carried out by the engine in the worker
 * (common_worker.c), and the plan is shown before anything is changed. The
 * only decisions here are what is listed and which button is enabled. */
#include "job.h"
#include "apkg.h"
#include "apkg_client.h"
#include "rexx.h"
#include "rexxcmd.h"
#include "../about.h"
#include "apkg_release.h"
#include "pic.h"
#include "links.h"
#include "pm_sources.h"
#include "pm_plan.h"
#include "pm_queue.h"
#include "pm_present.h"
#include "pm_media.h"
#include "pm_news.h"
#include "pm_view.h"
#include "pm_selfup.h"
#include "../libpkg/util.h"
#include "pm_similar.h"
#include <dos/dostags.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "lockname.h"
#include <proto/intuition.h>
#include <proto/muimaster.h>
#include <libraries/asl.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/workbench.h>
#include <graphics/text.h>
#include <libraries/mui.h>
#include <libraries/gadtools.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <strings.h>
#include <time.h>

#ifndef APKG_FUSION
#error "this PkgManager is built on the common engine: compile with -DAPKG_FUSION"
#endif

/* A text that does not fit its place ends in "..." where Zune can do that
   (MUIA_Text_Shorten, as in MUI 5). A Zune without the attribute ignores it
   and clips the text. Defined here for SDKs whose headers lack it. */
#ifndef MUIA_Text_Shorten
#define MUIA_Text_Shorten            0x80428bbd
#define MUIV_Text_Shorten_ElideRight 5
#endif

#ifdef PM_TEST_VERSION
#define PM_VERSION PM_TEST_VERSION
#else
#define PM_VERSION APKG_RELEASE
#endif
#define PM_DATE "15.12.2026"

enum { ID_SEARCH = 1, ID_INSTALL, ID_REMOVE, ID_UPDATE, ID_CANCEL, ID_SELECT, ID_FILTER,
       ID_UPGRADE, ID_ROLLBACK, ID_PROCEED, ID_DECLINE, ID_ABOUT, ID_ABOUT_CLOSE, ID_OPEN, ID_RUN, ID_VERIFY,
       ID_SYSUPDATES, ID_MAIN, ID_DETAILS, ID_BACK, ID_QUIT, ID_ROWCLICK, ID_ROWDOUBLE, ID_ONLYINST, ID_SOURCE, ID_ALLSYS, ID_GET, ID_UNPACK, ID_PREVIEW, ID_RELEASE,
       ID_UPGRADEALL, ID_PREFS, ID_PREFS_CLOSE, ID_SRC_SELECT, ID_SRC_CLICK, ID_SRC_DOUBLE, ID_SRC_ADD,
       ID_SRC_REMOVE, ID_SRC_TOGGLE, ID_SRC_REFRESH, ID_SYS_CHECK, ID_SYS_DETAILS, ID_DL_LIMIT, ID_DL_CLEAR, ID_ADD_OK, ID_ADD_CANCEL,
       ID_ADD_ADVANCED, ID_SETUP, ID_INSTALL_IN, ID_PLACES, ID_TECH, ID_CHECK, ID_SELFUPDATE, ID_UNQUEUE,
       ID_PREV, ID_NEXT, ID_SIMILAR, ID_SIMILAR_GO, ID_SIMILAR_CLOSE };

static Object *app, *win, *menus, *str_search, *lst_side, *lst_sidelist, *txt_view, *lst, *lst_list,
              *gauge, *grp_progress, *btn_cancel,
              *btn_open, *btn_details, *btn_upall, *btn_update,
              *btn_main2, *btn_open2, *btn_remove2, *btn_get2, *btn_unpack2, *btn_preview2, *cyc_release, *grp_release, *grp_origin, *cyc_source, *grp_source, *chk_all, *grp_all, *btn_back, *grp_head,
              *win_confirm, *btn_proceed, *btn_decline, *btn_tech,
              /* The page's pictures: the icon, and the screenshots in a strip */
              *pic_icon2, *pic_car[PM_SHOTS], *grp_car, *virt_car, *grp_carnav, *btn_prev, *btn_next, *txt_caption,
              *win_about, *btn_about_close, *btn_sysupdates, *btn_check, *btn_selfupdate,
              *pg_main, *reg_page, *txt_name, *txt_name2, *txt_facts, *txt_sum2, *txt_facts2,
              /* Preferences: Software Sources and System Updates */
              *win_prefs, *reg_prefs, *lst_src, *lst_srclist, *btn_src_add, *btn_src_remove, *btn_src_toggle,
              *btn_src_refresh, *btn_prefs_close, *txt_sys, *btn_sys_check, *btn_sys_details,
              *txt_dl, *cyc_dl, *btn_dl_clear,
              /* Add a source: one address, or name, address and channel id (Advanced) */
              *win_add, *str_add_name, *str_add_url, *str_add_id, *btn_add_ok, *btn_add_cancel,
              *grp_add_adv, *btn_add_adv,
              /* Similar projects, from a project index (pm_similar.h) */
              *win_similar, *str_similar, *txt_similar, *btn_similar, *btn_similar_go, *btn_similar_close;
static int auto_yes;              /* --yes: confirm without asking; for tests */
static int no_auto;               /* --no-auto: nothing is fetched at the start; for tests */
static int no_view;               /* --no-text-view: the plain fallback; for tests */
static job cur;
static struct MsgPort *port;      /* the worker's messages arrive here */
static char root[PKG_MAXPATH] = "SYS:Packages";
/* The system's own root: where its update source is recorded (its data drawer)
   and S/Release says what the system is. Never the applications drawer. */
static char sys_root[PKG_MAXPATH] = "SYS:";
static const char *system_update_words(void);
/* apkg_client_root_status of each: absent, legacy, ready, pending, invalid */
static char apps_state[16], sys_state[16], apps_diag[200];
/* SYS:S/Release of a system made with the Distribution Kit */
static struct { char distribution[64], version[64], snapshot[96], commit[64], updates_from[256]; int read; } rel;
static char sys_check[400];       /* what the last update check found */
static int sys_check_failed;      /* ...or why there was no answer */
static char sys_diag[200];
static int add_by_address = 1;    /* the add window shows the address only */
static int start_sysupdates;      /* --system-updates: open Preferences > System Updates */
static int quit_pending;          /* close asked for while a job ran */
static char last_phase[16]; static int last_can_cancel;
static int confirming;            /* a plan is shown and the window waits for the user */
static int common_waiting;        /* ...a plan the worker made, waiting in the worker */
static int rexx_quit;             /* QUIT arrived with nothing running */
static int start_updates;         /* --updates: open with the Updates view */
static char start_similar[PM_SIMILAR_WORDS + 1]; /* --similar: ask the project index at the start */
static char *common_preview_text; /* the plan shown, AllocVec'd by the worker */
static char *upall_names;         /* Update all: the names, one per line */
static const char **upall_roots;  /* where each of them is */
static int upall_count;           /* ...and how many */
static char log_path[PKG_MAXPATH];
static char self_program[PKG_MAXPATH];
/* Updating PkgManager and apkg (pm_selfup.h) */
static pm_self self;
static su_job sujob;
static int su_offer;              /* the check found a newer release */
static int su_confirming;         /* the confirmation shows the update */
static int su_handed_off;         /* apkg has the update: quit now */
static int after_update;          /* started again by that apkg */
static char start_note[900];      /* what the update did, said with the question about the import */
/* The plan as the user reads it, made from common_preview_text, and which
   of the two the confirmation shows. A plan that would change the running
   system cannot be accepted here (confirm_blocked). */
static char *confirm_readable;
static int confirm_tech, confirm_blocked;
static pm_plan plan_shown;

/* The catalogue's pictures, dates and longer texts (pm_present.h): an
   unsigned presentation layer, kept beside the root (pm_media.h). The
   screenshots' place is sized for the screen (title_font_open). */
static pm_present pres;
#define CAR_GAP 8
static int car_w = 480, car_h = 300;
/* What the kept indexes say about the name whose page is shown. */
static pm_details det;
static char det_name[256];
static char catalogue_url[512] = PM_CATALOGUE_URL;

/* ST_*: the view chosen in the side list; ST_ALL while a category is. */
static int view_state;

/* The catalogue: the sources, their search answer and what is installed,
   read again by every refill; no network. */
static pm_sources srcs;
static pm_apps apps;
static pm_system_source sys_src;
static char cat_line[1000];       /* the catalogue's state, first on the status line */

#define MAXJOBS 32
static rx_job jobs[MAXJOBS];
static long next_job = 1;
static rx_job *active;
#define MAXWAITS 16
static struct { rexx_msg *m; long job; char field[24]; } waits[MAXWAITS];

/* Set when the worker starts, cleared only when its PM_DONE was handled. */
static int in_flight;
static void wrap_text(const char *text, int width, char *out, size_t n);
static int busy_now(void) { return in_flight || confirming; }

/* What was asked for while an operation ran, and the one of it that runs. */
static pm_queue queue;
static pm_qitem queued_now;
static const char *title_of(const char *name);
static int origin_is(const char *);
static const char *row_label(const pm_app *);
static int legacy_root(void);
/* An operation can wait for the running one, but not for the end of
   PkgManager itself: it closes for its own update. */
/* AROS Archives, the built-in source beside those of the list. */
static pm_source arch_src;
static int all_systems;                 /* archives for other systems too */
static int archives_hidden;
static int release_chosen;              /* the release filter: an entry of release_entries, 0 for all */
static char source_chosen[PM_SOURCE_NAME];  /* the source filter, "" for all */
static int may_queue(void)
{
    return in_flight && !quit_pending && !su_confirming && cur.kind != JOB_SU_LOCATE && cur.kind != JOB_SU_STAGE
        && cur.kind != JOB_TAKEOVER && cur.kind != JOB_COMMON_SETUP && !legacy_root();
}
/* The words after the amount in the gauge. */
static const char *queue_waits(void)
{
    static char text[40];
    if (queue.n) snprintf(text, sizeof text, "  (%d waiting)", queue.n); else text[0] = 0;
    return text;
}

static FILE *logf;
static void logline(const char *fmt, ...)
{
    va_list ap;
    if (!logf) return;
    va_start(ap, fmt); vfprintf(logf, fmt, ap); va_end(ap);
    fputc('\n', logf); fflush(logf);
}

/* The views at the top of the side list, then the categories. */
enum { ST_ALL, ST_INSTALLED, ST_UPDATES, ST_RECENT, ST_LAST };
/* How many of the newest rows "New and updated" lists, as arospkg 0.8. */
#define RECENT_ROWS 25

/* ------------------------------------------------------------ list display */

/* Each row's pictures, as the list's own images (MUIM_List_CreateImage):
   its small icon, and its button, what a click in the last column does.
   Made by refill, freed before the rows. */
static APTR   *row_mark, *row_img;
static Object **row_markobj, **row_imgobj;
static int     row_n;
/* The columns: icon, name, version, the source when there is a choice of
   them, summary, button. */
static int row_sources;
#define ACTION_COLUMN (row_sources ? 5 : 4)
/* A list's column is as wide as its widest cell, so a long summary would
   push the button after it out of sight. The summary column is held to what
   the others leave by its heading (pic_heading) and its texts are cut to
   it; the name and the version may take a part of the width at most. */
static int row_room, name_room, version_room;
static APTR row_head;
static Object *row_headobj;

static const char *const glyph_back[12] = {
    "............", ".....#......", "....##......", "...###......", "..##########", ".###########",
    ".###########", "..##########", "...###......", "....##......", ".....#......", "............",
};
static const char *const glyph_on[12] = {
    "############", "#..........#", "#.........##", "#........###", "#.......###.", "##.....###.#",
    "###...###..#", "#.#####....#", "#..###.....#", "#...#......#", "#..........#", "############",
};
static const char *const glyph_off[12] = {
    "############", "#..........#", "#..........#", "#..........#", "#..........#", "#..........#",
    "#..........#", "#..........#", "#..........#", "#..........#", "#..........#", "############",
};

/* How wide the rows are: the list is a group of the area that shows them and
   its own scroller, so its width is not theirs. 0 before the window is open. */
static int list_rows_width(void)
{
    struct List *kids = NULL;
    Object *state, *kid;
    if (!lst_list) return 0;
    GetAttr(MUIA_Group_ChildList, lst_list, (IPTR *)&kids);
    if (!kids) return 0;
    state = (Object *)kids->lh_Head;
    kid = NextObject(&state);
    return kid && _mwidth(kid) > 0 ? _mwidth(kid) : 0;
}

static int text_width(struct RastPort *rp, const char *text)
{
    return TextLength(rp, (CONST_STRPTR)text, strlen(text));
}

/* `text` cut to `room` pixels, ending in "..." when it was. Its buffer has
   room for three characters more than the text. */
static void text_fit(char *text, int room)
{
    struct RastPort rp;
    struct TextExtent te;
    int len = (int)strlen(text), fit;
    if (!lst_list || !_font(lst_list) || room < 40) return;
    InitRastPort(&rp);
    SetFont(&rp, _font(lst_list));
    if (TextLength(&rp, (CONST_STRPTR)text, len) <= room) return;
    room -= TextLength(&rp, (CONST_STRPTR)"...", 3);
    fit = (int)TextFit(&rp, (CONST_STRPTR)text, len, &te, NULL, 1, room > 0 ? room : 1, 32767);
    if (fit < 0) fit = 0;
    if (fit < len) strcpy(text + fit, "...");
}

/* 1 once the list's width is known: a summary without room is then left out. */
static int row_list_width;
static int row_list_known(void) { return row_list_width > 0; }

static const char *source_words_of(const pm_app *a)
{
    return a->source[0] ? a->source : a->installed ? "(installed only)" : "-";
}

/* What is not Stable says so beside its version, in every view. */
static void row_version(const pm_app *a, char *out, size_t n)
{
    size_t k;
    pm_app_version(a, out, n);
    k = strlen(out);
    if (pm_maturity_level(a->maturity)) snprintf(out + k, n - k, " (%s)", pm_maturity_word(a->maturity));
}

AROS_UFH3S(void, display_func,
    AROS_UFHA(struct Hook *, hook,  A0),
    AROS_UFHA(char **,       array, A2),
    AROS_UFHA(pm_app *,      a,     A1))
{
    AROS_USERFUNC_INIT
    (void)hook;
    if (!a) {
        static char headimg[24];
        int c = 3;
        array[0] = (char *)""; array[1] = (char *)"\33bApplication"; array[2] = (char *)"\33bVersion";
        if (row_sources) array[c++] = (char *)"\33bSource";
        array[c] = (char *)"\33bSummary";
        if (row_head) { snprintf(headimg, sizeof headimg, "\33O[%08lx]", (unsigned long)(IPTR)row_head); array[c] = headimg; }
        array[c + 1] = (char *)"";
    } else {
        /* One row at a time, drawn before the next: one buffer serves all. */
        static char mark[32], img[24], name[260], ver[240], sum[320];
        long at = (long)(a - apps.v);
        int c = 3;
        const char *word = view_state == ST_LAST ? pm_last_word(a)
                         : view_state != ST_RECENT ? "" : a->news_kind == 1 ? "new" : a->news_kind ? "updated" : "";
        mark[0] = img[0] = 0;
        if (at >= 0 && at < row_n && row_mark && row_mark[at])
            snprintf(mark, sizeof mark, "\33O[%08lx]", (unsigned long)(IPTR)row_mark[at]);
        else snprintf(mark, sizeof mark, "%s", row_label(a));
        if (at >= 0 && at < row_n && row_img && row_img[at])
            snprintf(img, sizeof img, "\33O[%08lx]", (unsigned long)(IPTR)row_img[at]);
        snprintf(name, sizeof name, "%s", pm_app_title(a));
        text_fit(name, name_room);
        row_version(a, ver, sizeof ver);
        text_fit(ver, version_room);
        /* In the two news views the summary starts with what is new about
           the row, and since when. */
        if (word[0]) snprintf(sum, sizeof sum, "\33b%s%s%s\33n  %s", word, a->news_day[0] ? " " : "", a->news_day, a->summary);
        else snprintf(sum, sizeof sum, "%s", a->summary);
        if (row_room >= 40) text_fit(sum, row_room);
        else if (row_list_known()) sum[0] = 0;
        array[0] = img;
        array[1] = name;
        array[2] = ver;
        if (row_sources) array[c++] = (char *)source_words_of(a);
        array[c] = sum;
        array[c + 1] = mark;
    }
    AROS_USERFUNC_EXIT
}
static struct Hook display_hook;

static void row_images_free(void)
{
    int i;
    if (row_head) DoMethod(lst_list, MUIM_List_DeleteImage, (IPTR)row_head);
    if (row_headobj) MUI_DisposeObject(row_headobj);
    row_head = NULL; row_headobj = NULL;
    for (i = 0; i < row_n; i++) {
        if (row_mark && row_mark[i]) DoMethod(lst_list, MUIM_List_DeleteImage, (IPTR)row_mark[i]);
        if (row_markobj && row_markobj[i]) MUI_DisposeObject(row_markobj[i]);
        if (row_img && row_img[i]) DoMethod(lst_list, MUIM_List_DeleteImage, (IPTR)row_img[i]);
        if (row_imgobj && row_imgobj[i]) MUI_DisposeObject(row_imgobj[i]);
    }
    free(row_mark); free(row_markobj); free(row_img); free(row_imgobj);
    row_mark = NULL; row_markobj = NULL; row_img = NULL; row_imgobj = NULL; row_n = 0;
}

/* The window's width the first time: what the columns with a source and a
   release need, on a screen that has it. */
static int first_width(void)
{
    struct Screen *scr = LockPubScreen(NULL);
    int w = 760;
    if (scr) { if (scr->Width >= 1000) w = 920; UnlockPubScreen(NULL, scr); }
    return w;
}

static int passes_filters(const pm_app *a, const char *term);

/* What the columns take, from the rows the list will show: the summary has
   what is left. `button` is the widest word on a button. */
static void columns_measure(const char *term, const char *button)
{
    struct RastPort rp;
    int i, w, namew, verw, srcw = 0, icons = 0, marked = 0, other;
    row_room = name_room = version_room = 0;
    row_list_width = list_rows_width();
    if (!_font(lst_list) || row_list_width <= 0) return;
    InitRastPort(&rp);
    SetFont(&rp, _font(lst_list));
    SetSoftStyle(&rp, FSF_BOLD, AskSoftStyle(&rp));
    namew = text_width(&rp, "Application");
    verw = text_width(&rp, "Version");
    if (row_sources) srcw = text_width(&rp, "Source");
    SetSoftStyle(&rp, FS_NORMAL, AskSoftStyle(&rp));
    name_room = row_list_width * 3 / 10;
    version_room = row_list_width * 23 / 100;
    for (i = 0; i < apps.n; i++) {
        char ver[240];
        if (!passes_filters(&apps.v[i], term)) continue;
        if ((w = text_width(&rp, pm_app_title(&apps.v[i]))) > namew) namew = w;
        row_version(&apps.v[i], ver, sizeof ver);
        if ((w = text_width(&rp, ver)) > verw) verw = w;
        if (row_sources && (w = text_width(&rp, source_words_of(&apps.v[i]))) > srcw) srcw = w;
        if (row_img && row_img[i]) icons = 1;
        if (pm_maturity_level(apps.v[i].maturity)) marked = 1;
    }
    if (namew > name_room) namew = name_room;
    if (verw > version_room) verw = version_room;
    /* The button's frame, and the gap and the bar between columns. */
    other = (icons ? PM_ICON_SMALL_W : 0) + namew + verw + srcw + text_width(&rp, button) + 10 + (row_sources ? 74 : 62);
    row_room = row_list_width - other;
    /* With a source in every row a small window leaves a summary of a few
       letters. The name gives way first, then a version that carries no
       Testing or Experimental after it. */
    if (row_room < row_list_width * 3 / 10) {
        int want = row_list_width * 3 / 10 - row_room, least = row_list_width * 22 / 100, give;
        if ((give = namew - least) > 0) {
            if (give > want) give = want;
            namew -= give; name_room = namew; row_room += give; want -= give;
        }
        least = row_list_width * 13 / 100;
        if (want > 0 && !marked && (give = verw - least) > 0) {
            if (give > want) give = want;
            verw -= give; version_room = verw; row_room += give;
        }
    }
    logline("list columns: rows %d wide, icons %d, name %d, version %d, source %d, summary %d", row_list_width, icons,
            namew, verw, srcw, row_room);
    if (row_room >= 40 && (row_headobj = pic_heading("Summary", row_room)) != NULL) {
        row_head = (APTR)DoMethod(lst_list, MUIM_List_CreateImage, (IPTR)row_headobj, 0);
        if (!row_head) { MUI_DisposeObject(row_headobj); row_headobj = NULL; }
    }
}

/* After the rows are read and before they are inserted, while the list is
   empty: it may have one column more or less than before. */
/* An application that waits for its turn says so in its row. */
static int changing(const char *name)
{
    return busy_now() && !strcmp(cur.id, name) && (cur.kind == JOB_COMMON_SOURCE_INSTALL || cur.kind == JOB_COMMON_INSTALL || cur.kind == JOB_UPGRADE || cur.kind == JOB_REMOVE);
}
static const char *row_label(const pm_app *a)
{
    return pm_queue_has(&queue, a->name) ? "Waiting" : changing(a->name) ? "Working" : pm_row_label(a);
}
static void row_images_make(const char *term, int enabled_sources)
{
    int i, sources = pm_apps_show_source(&apps, enabled_sources);
    const char *widest = "Install";
    char drawer[PKG_MAXPATH];
    if (sources != row_sources) {
        row_sources = sources;
        SetAttrs(lst_list, MUIA_List_Format, (IPTR)(sources ? ",BAR,BAR,BAR,BAR," : ",BAR,BAR,BAR,"), TAG_DONE);
    }
    if (apps.n <= 0) return;
    row_mark = (APTR *)calloc((size_t)apps.n, sizeof *row_mark);
    row_markobj = (Object **)calloc((size_t)apps.n, sizeof *row_markobj);
    row_img = (APTR *)calloc((size_t)apps.n, sizeof *row_img);
    row_imgobj = (Object **)calloc((size_t)apps.n, sizeof *row_imgobj);
    if (!row_mark || !row_markobj || !row_img || !row_imgobj) {
        free(row_mark); free(row_markobj); free(row_img); free(row_imgobj);
        row_mark = NULL; row_markobj = NULL; row_img = NULL; row_imgobj = NULL;
        return;
    }
    row_n = apps.n;
    pm_media_dir(root, NULL, drawer, sizeof drawer);
    /* The buttons are as wide as the longest word on one in this view. */
    for (i = 0; i < apps.n; i++)
        if (passes_filters(&apps.v[i], term) && strlen(row_label(&apps.v[i])) > strlen(widest)) widest = row_label(&apps.v[i]);
    for (i = 0; i < apps.n; i++) {
        char path[PKG_MAXPATH];
        const char *label = row_label(&apps.v[i]);
        Object *o;
        if (!passes_filters(&apps.v[i], term)) continue;
        if (label[0] && (o = pic_label_button(label, widest))) {
            row_mark[i] = (APTR)DoMethod(lst_list, MUIM_List_CreateImage, (IPTR)o, 0);
            if (row_mark[i]) row_markobj[i] = o; else MUI_DisposeObject(o);
        }
        /* The catalogue's small icon, or the one the installed program came
           with. */
        if (!pm_media_icon_small(root, drawer, apps.v[i].name, path, sizeof path) &&
            !pm_media_own_icon(apps.v[i].program, path, sizeof path)) continue;
        if (!(o = pic_new(PM_ICON_SMALL_W, PM_ICON_SMALL_H, 0, 1, 0))) continue;
        if (pic_set(o, path, NULL, 0) != 0) { MUI_DisposeObject(o); continue; }
        row_img[i] = (APTR)DoMethod(lst_list, MUIM_List_CreateImage, (IPTR)o, 0);
        if (row_img[i]) row_imgobj[i] = o; else MUI_DisposeObject(o);
    }
    columns_measure(term, widest);
}

static Object *main_button(void)
{
    return TextObject,
        MUIA_Frame, MUIV_Frame_Button,
        MUIA_Background, MUII_FILL,
        MUIA_Font, MUIV_Font_Button,
        MUIA_Text_Contents, (IPTR)"Install",
        MUIA_Text_PreParse, (IPTR)"\33c\33b",
        MUIA_InputMode, MUIV_InputMode_RelVerify,
        MUIA_CycleChain, 1,
        MUIA_HorizWeight, 160,
    End;
}

static Object *glyph_button(const char *const *rows_, int size, const char *label, const char *help)
{
    Object *glyph = pic_new(size, size, 0, 0, 0);
    pic_set_glyph(glyph, rows_, size, size);
    return HGroup,
        MUIA_Frame, MUIV_Frame_Button,
        MUIA_Background, MUII_ButtonBack,
        MUIA_InputMode, MUIV_InputMode_RelVerify,
        MUIA_CycleChain, 1,
        MUIA_HorizWeight, 0,
        MUIA_ShortHelp, (IPTR)help,
        Child, (VGroup, Child, VSpace(0), Child, glyph, Child, VSpace(0), End),
        label ? Child : TAG_IGNORE, label ? (IPTR)(TextObject,
            MUIA_Font, MUIV_Font_Button,
            MUIA_Text_Contents, (IPTR)label,
        End) : 0,
    End;
}

/* The package's name in the screen's font, half as large again. */
static struct TextFont *title_font;
static void title_font_open(void)
{
    struct Screen *scr = LockPubScreen(NULL);
    /* Screenshots as large as the screen leaves room for, as arospkg 0.8. */
    if (scr && scr->Height < 700) { car_w = 352; car_h = 220; }
    else if (scr && scr->Height >= 900) { car_w = 640; car_h = 400; }
    if (scr && scr->Font && scr->Font->ta_Name) {
        struct TextAttr ta = *scr->Font;
        ta.ta_YSize = (UWORD)(ta.ta_YSize * 3 / 2);
        title_font = OpenDiskFont(&ta);
    }
    if (scr) UnlockPubScreen(NULL, scr);
}

static Object *name_text(void)
{
    return TextObject,
        MUIA_Font, title_font ? (IPTR)title_font : (IPTR)MUIV_Font_Big,
        MUIA_Text_Contents, (IPTR)"",
        MUIA_Text_PreParse, (IPTR)"\33b",
        MUIA_Text_SetMin, FALSE,
        MUIA_Text_Shorten, MUIV_Text_Shorten_ElideRight,
    End;
}

static Object *summary_text(void)
{
    return TextObject,
        MUIA_Text_Contents, (IPTR)"",
        MUIA_Text_SetMin, FALSE,
        MUIA_Text_Shorten, MUIV_Text_Shorten_ElideRight,
    End;
}

static void status_plain(const char *text)
{
    lk_begin(LK_STATUS);
    lk_add_plain(LK_STATUS, text);
    lk_end(LK_STATUS);
}

static void status(const char *text)
{
    lk_show1(LK_STATUS, text);
}


/* An engine refusal as the Shell prints it: MESSAGE: SUBJECT. */
static void common_err_text(char *out, size_t n, const pkg_err *e, int code)
{
    if (e->summary[0] && e->subject[0]) snprintf(out, n, "%s: %s", e->summary, e->subject);
    else if (e->summary[0]) snprintf(out, n, "%s", e->summary);
    else snprintf(out, n, "refused (status %d)", code);
}

static void err_line(const char *what, const apkg_error *e, int code, char *out, size_t n)
{
    const apkg_error_view *v = e ? apkg_error_get(e) : NULL;
    if (v && v->message.size)
        snprintf(out, n, "%s: %.*s%s%.*s", what, (int)v->message.size, v->message.data,
                 v->subject.size ? ": " : "", (int)v->subject.size, v->subject.data ? v->subject.data : "");
    else snprintf(out, n, "%s (status %d)", what, code);
}

/* ---------------------------------------------------------------- filters */

#define MAXCAT 32
static char  cat_names[MAXCAT][32];
static int   cat_count;
static char  cat_chosen[32];
static char upd_label[48] = "Updates";
static STRPTR state_entries[] = { (STRPTR)"All applications", (STRPTR)"Installed", (STRPTR)upd_label,
                                  (STRPTR)"New and updated", (STRPTR)"Last refresh", NULL };
#define SIDE_VIEWS 5
#define SIDE_FIRST_CAT (SIDE_VIEWS + 1)
static int only_installed;
static Object *chk_inst;
static APTR side_badge;
static Object *side_badgeobj;
static char last_term[256];

static void top_category(const char *cat, char *out, size_t n)
{
    size_t k = strcspn(cat, "/");
    if (k >= n) k = n - 1;
    memcpy(out, cat, k); out[k] = 0;
}

/* The categories the rows name; rows without one are under the views only. */
static void rebuild_categories(void)
{
    static char title[48];
    int i, n = 0, active_row = view_state;
    for (i = 0; i < apps.n && n < MAXCAT; i++) {
        char top[32]; int j, seen = 0;
        top_category(apps.v[i].category, top, sizeof top);
        if (!top[0]) continue;
        for (j = 0; j < n; j++) if (!strcmp(cat_names[j], top)) { seen = 1; break; }
        if (!seen) snprintf(cat_names[n++], sizeof cat_names[0], "%s", top);
    }
    for (i = 1; i < n; i++) {
        char tmp[32]; int j = i;
        snprintf(tmp, sizeof tmp, "%s", cat_names[i]);
        while (j > 0 && strcmp(cat_names[j - 1], tmp) > 0) { memcpy(cat_names[j], cat_names[j - 1], sizeof tmp); j--; }
        memcpy(cat_names[j], tmp, sizeof tmp);
    }
    cat_count = n;
    SetAttrs(lst_side, MUIA_List_Quiet, TRUE, TAG_DONE);
    DoMethod(lst_side, MUIM_List_Clear);
    if (side_badge) DoMethod(lst_sidelist, MUIM_List_DeleteImage, (IPTR)side_badge);
    if (side_badgeobj) MUI_DisposeObject(side_badgeobj);
    side_badge = NULL; side_badgeobj = NULL;
    snprintf(upd_label, sizeof upd_label, "Updates");
    if (apps.updates + apps.archive_updates + apps.restarts) {
        char num[12];
        snprintf(num, sizeof num, "%d", apps.updates + apps.archive_updates + apps.restarts);
        if ((side_badgeobj = pic_badge(num)) != NULL)
            side_badge = (APTR)DoMethod(lst_sidelist, MUIM_List_CreateImage, (IPTR)side_badgeobj, 0);
        if (side_badge) snprintf(upd_label, sizeof upd_label, "Updates  \33O[%08lx]", (unsigned long)(IPTR)side_badge);
        else {
            if (side_badgeobj) MUI_DisposeObject(side_badgeobj);
            side_badgeobj = NULL;
            snprintf(upd_label, sizeof upd_label, "Updates (%d)", apps.updates + apps.archive_updates + apps.restarts);
        }
    }
    for (i = 0; i < SIDE_VIEWS; i++) DoMethod(lst_side, MUIM_List_InsertSingle, (IPTR)state_entries[i], MUIV_List_Insert_Bottom);
    if (n) DoMethod(lst_side, MUIM_List_InsertSingle, (IPTR)"", MUIV_List_Insert_Bottom);
    for (i = 0; i < n; i++) {
        DoMethod(lst_side, MUIM_List_InsertSingle, (IPTR)cat_names[i], MUIV_List_Insert_Bottom);
        if (cat_chosen[0] && !strcmp(cat_names[i], cat_chosen)) active_row = SIDE_FIRST_CAT + i;
    }
    if (cat_chosen[0] && active_row < SIDE_FIRST_CAT) cat_chosen[0] = 0;
    SetAttrs(lst_side, MUIA_List_Quiet, FALSE, TAG_DONE);
    /* MUIA_NoNotify: setting the active row here must not read as the
       user's choice, which would refill, which comes back here. */
    SetAttrs(lst_side, MUIA_NoNotify, TRUE, MUIA_List_Active, active_row, TAG_DONE);
    snprintf(title, sizeof title, "%s", cat_chosen[0] ? cat_chosen :
             view_state == ST_UPDATES ? "Updates" : (const char *)state_entries[view_state]);
    if (cat_chosen[0] && title[0] >= 'a' && title[0] <= 'z') title[0] = (char)(title[0] - 'a' + 'A');
    SetAttrs(txt_view, MUIA_Text_Contents, (IPTR)title, TAG_DONE);
}

/* The source filter: every enabled source by its name. A cycle gadget keeps
   the entries it was made with, so it is made again when they change. */
static char source_names[PM_SOURCES_MAX + 2][PM_SOURCE_NAME];
static char *source_entries[PM_SOURCES_MAX + 3];
static Object *source_cycle(void)
{
    if (!source_entries[0]) source_entries[0] = (char *)"All sources";
    return CycleObject, ButtonFrame, MUIA_CycleChain, 1, MUIA_Cycle_Entries, (IPTR)source_entries,
        MUIA_ShortHelp, (IPTR)"Show the applications of one source.", End;
}
static const char *release_entries[] = { "All releases", "Stable", "Testing", "Experimental", "Not stated", NULL };
static void source_filter_update(void)
{
    static int sources_many;
    static char was[(PM_SOURCES_MAX + 2) * PM_SOURCE_NAME];
    char now[sizeof was];
    size_t k = 0;
    int i, n = 1, active_at = 0;
    now[0] = 0;
    for (i = 0; i <= srcs.n; i++) {
        const pm_source *s = i < srcs.n ? &srcs.v[i] : &arch_src;
        if (s->name[0] && s->enabled) k += (size_t)snprintf(now + k, sizeof now - k, "%s\n", s->name);
    }
    if (strcmp(was, now)) {
        Object *made;
        strcpy(was, now);
        DoMethod(grp_source, MUIM_Group_InitChange);
        DoMethod(grp_source, OM_REMMEMBER, (IPTR)cyc_source);
        MUI_DisposeObject(cyc_source);
        for (i = 0; i <= srcs.n; i++) {
            const pm_source *s = i < srcs.n ? &srcs.v[i] : &arch_src;
            if (!s->name[0] || !s->enabled) continue;
            snprintf(source_names[n], sizeof source_names[n], "%s", s->name);
            source_entries[n] = source_names[n];
            if (!strcmp(s->name, source_chosen)) active_at = n;
            n++;
        }
        source_entries[n] = NULL;
        if (!active_at) source_chosen[0] = 0;
        made = source_cycle();
        cyc_source = made;
        if (made) {
            SetAttrs(made, MUIA_Cycle_Active, active_at, TAG_DONE);
            DoMethod(grp_source, OM_ADDMEMBER, (IPTR)made);
            DoMethod(made, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SOURCE);
        }
        DoMethod(grp_source, MUIM_Group_ExitChange);
        SetAttrs(grp_origin, MUIA_ShowMe, n > 2, TAG_DONE);
        sources_many = n > 2;
    }
    {
        /* The release filter is there once something is not Stable. */
        static int was_far;
        int far = 0;
        for (i = 0; i < apps.n && !far; i++) far = pm_maturity_level(apps.v[i].maturity) || pm_maturity_level(apps.v[i].preview_maturity);
        if (!far && release_chosen) {
            release_chosen = 0;
            SetAttrs(cyc_release, MUIA_NoNotify, TRUE, MUIA_Cycle_Active, 0, TAG_DONE);
        }
        if (far != was_far) SetAttrs(grp_release, MUIA_ShowMe, far, TAG_DONE);
        was_far = far;
        SetAttrs(grp_all, MUIA_ShowMe, sources_many || far, TAG_DONE);
    }
    SetAttrs(chk_all, MUIA_Disabled, !arch_src.enabled, TAG_DONE);
}

static int passes_filters(const pm_app *a, const char *term)
{
    if (only_installed && !a->installed) return 0;
    if (source_chosen[0] && strcmp(a->source, source_chosen)) return 0;
    if (release_chosen && strcmp(pm_maturity_word(a->maturity), release_entries[release_chosen])
        && !(a->preview[0] && !strcmp(pm_maturity_word(a->preview_maturity), release_entries[release_chosen]))) return 0;
    if (cat_chosen[0]) {
        char top[32];
        top_category(a->category, top, sizeof top);
        if (strcmp(top, cat_chosen)) return 0;
    }
    if (view_state == ST_INSTALLED && !a->installed) return 0;
    if (view_state == ST_UPDATES && a->action != PM_ACT_UPDATE && a->action != PM_ACT_RESTART) return 0;
    if (view_state == ST_RECENT && !a->news_rank) return 0;
    if (view_state == ST_LAST && !a->last_rank) return 0;
    return pm_app_matches(a, term);
}

/* ------------------------------------------------------------------ rows */

static long long now_utc(void)
{
    return (long long)time(NULL);
}

static void root_state_read(const char *r, char *state, size_t n, char *diag, size_t dn)
{
    char *text = NULL, *t, *u;
    apkg_error *e = NULL;
    snprintf(state, n, "unreadable");
    if (diag) diag[0] = 0;
    if (apkg_client_root_status(r, 0, &text, &e) == APKG_OK && text) {
        text[strcspn(text, "\n")] = 0;
        if ((t = strchr(text, '\t'))) {
            *t++ = 0;
            if ((u = strchr(t, '\t')) && diag && strcmp(u + 1, "-")) snprintf(diag, dn, "%s", u + 1);
        }
        snprintf(state, n, "%s", text);
    }
    apkg_client_text_free(text); apkg_error_free(e);
}

/* SYS:S/Release, "Key: value" lines, as the Distribution Kit writes it. */
static void release_read(void)
{
    char path[PKG_MAXPATH], line[400];
    FILE *f;
    memset(&rel, 0, sizeof rel);
    snprintf(path, sizeof path, "%s", sys_root);
    if (!AddPart((STRPTR)path, (STRPTR)"S/Release", sizeof path) || !(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        char *v = strstr(line, ": ");
        if (!v) continue;
        *v = 0; v += 2;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(line, "Distribution")) snprintf(rel.distribution, sizeof rel.distribution, "%s", v);
        else if (!strcmp(line, "Version")) snprintf(rel.version, sizeof rel.version, "%s", v);
        else if (!strcmp(line, "Base snapshot")) snprintf(rel.snapshot, sizeof rel.snapshot, "%s", v);
        else if (!strcmp(line, "AROS commit")) snprintf(rel.commit, sizeof rel.commit, "%s", v);
        else if (!strcmp(line, "System updates from")) snprintf(rel.updates_from, sizeof rel.updates_from, "%s", v);
    }
    fclose(f);
    rel.read = rel.distribution[0] != 0;
}

/* What the applications drawer says of itself and of its sources. The rows
   and what they are compared with later (facts_of) come from one reading. */
typedef struct { char *list, *json, state[sizeof apps_state], diag[sizeof apps_diag]; } root_lists;
static void lists_free(root_lists *l) { apkg_client_text_free(l->list); apkg_client_text_free(l->json); memset(l, 0, sizeof *l); }
static void lists_read(root_lists *l)
{
    memset(l, 0, sizeof *l);
    root_state_read(root, l->state, sizeof l->state, l->diag, sizeof l->diag);
    if (apkg_client_source_list_format(root, 0, &l->list, NULL) != APKG_OK) l->list = NULL;
    if (l->list && apkg_client_source_list_format(root, 1, &l->json, NULL) != APKG_OK) l->json = NULL;
}

static void sources_read(const root_lists *l)
{
    char *text = NULL;
    apkg_error *e = NULL;
    memset(&srcs, 0, sizeof srcs);
    snprintf(apps_state, sizeof apps_state, "%s", l->state);
    snprintf(apps_diag, sizeof apps_diag, "%s", l->diag);
    root_state_read(sys_root, sys_state, sizeof sys_state, sys_diag, sizeof sys_diag);
    release_read();
    if (l->list && pm_sources_parse(l->list, &srcs) != 0)
        logline("source list: unexpected line");
    memset(&arch_src, 0, sizeof arch_src);
    if (!strcmp(apps_state, "ready") && l->json)
        pm_archives_source(l->json, &arch_src);
    /* Only the system root names the source of system updates; the
       applications drawer's sources never become candidates for it. */
    if (strcmp(sys_state, "ready") || apkg_client_system_source_get(sys_root, 0, &text, &e) != APKG_OK ||
        pm_system_parse(text, &sys_src) != 0)
        memset(&sys_src, 0, sizeof sys_src);
    apkg_client_text_free(text); apkg_error_free(e);
}

/* The places with applications besides the root (pm_sources.h), and what
   could not be read of them. */
static pm_places places;
static char place_trouble[PKG_MAXPATH + 200];
static int legacy_root(void) { return !strcmp(apps_state, "legacy"); }
static const char *where_is(const pm_app *a) { return pm_places_path(&places, a ? a->place : 0, root); }

/* What a drawer has installed, as pm_apps_build reads it. */
static char *installed_lines(const char *root, apkg_status *code, int *may_have_archives)
{
    pm_common_installed *in = NULL;
    size_t total = 1, i, k = 0;
    char *out;
    *code = pm_common_installed_read(root, NULL, &in, NULL);
    if (*code) return NULL;
    for (i = 0; i < in->count; i++)
        total += in->rows[i].view.name.value.size + strlen(in->rows[i].version_label ? in->rows[i].version_label : "")
                 + (in->rows[i].summary ? strlen(in->rows[i].summary) : 0)
                 + (in->rows[i].category ? strlen(in->rows[i].category) : 0) + 4;
    out = malloc(total);
    if (!out) { FreeVec(in); *code = APKG_NOMEM; return NULL; }
    out[0] = 0;
    for (i = 0; i < in->count; i++) {
        const pm_common_installed_row *r = &in->rows[i];
        if (may_have_archives && pm_view_may_be_archive(r->view.authority.value.data))
            *may_have_archives = 1;
        k += (size_t)snprintf(out + k, total - k, "%.*s\t%s\t%s\t%s\n", (int)r->view.name.value.size,
                              r->view.name.value.data, r->version_label ? r->version_label : "",
                              r->summary ? r->summary : "", r->category ? r->category : "");
    }
    FreeVec(in);
    return out;
}

/* The presentation layer onto the rows: the day each became news when the
   catalogue has the row's exact version, the rows of "New and updated", and
   a summary or category where the signed index has none. Decides nothing. */
static void present_apply(void)
{
    const char **days;
    int *order, i, n;
    if (!pres.n || apps.n <= 0) return;
    days = (const char **)calloc((size_t)apps.n, sizeof *days);
    order = (int *)calloc((size_t)apps.n, sizeof *order);
    for (i = 0; i < apps.n; i++) {
        pm_app *a = &apps.v[i];
        int exact = 0;
        const pm_prec *r = pm_present_find(&pres, a->name, a->source[0] ? a->version : a->installed_version, &exact);
        if (!r) continue;
        if (r->name[0]) snprintf(a->title, sizeof a->title, "%s", r->name);
        if (exact) a->news_kind = pm_present_news(r, a->news_day);
        if (!a->summary[0]) snprintf(a->summary, sizeof a->summary, "%s", r->summary);
        if (!a->category[0]) snprintf(a->category, sizeof a->category, "%s", r->category);
        if (days && a->news_kind && a->source[0]) days[i] = a->news_day;
    }
    if (days && order) {
        n = pm_present_recent(days, apps.n, RECENT_ROWS, order);
        for (i = 0; i < n; i++) apps.v[order[i]].news_rank = i + 1;
    }
    free(days); free(order);
}

static void present_load(void)
{
    pm_present_free(&pres);
    if (pm_media_load(root, &pres) != 0) logline("pictures and dates: none kept yet");
    else logline("pictures and dates: %d records for %s %s", pres.n, pm_present_arch(), pm_present_abi());
}

/* Which installed applications can be started, and their own names: the
   button in the row says Run only where it works. */
static void start_apply(int place)
{
    char *lines = NULL;
    apkg_error *e = NULL;
    apkg_status code = apkg_client_startable(pm_places_path(&places, place, root), NULL, &lines, &e);
    if (code == APKG_OK) pm_start_apply(&apps, place, lines);
    else if (code != APKG_NOT_FOUND) logline("start states: not read (status %d)", (int)code);
    apkg_client_text_free(lines); apkg_error_free(e);
}

/* What the last refresh brought, and the sources it could not read. */
static pm_last last;
static pm_trouble trouble;
static void last_read(void)
{
    char *json = NULL;
    apkg_error *e = NULL;
    apkg_client_last_update(root, &json, &e);
    pm_last_apply(json, &apps, &last);
    apkg_client_text_free(json); apkg_error_free(e);
}

static char refresh_said[600];      /* of the refresh the pictures followed */
/* What the rows were built from: the sources with the time and content of
   their kept indexes, and what is installed. A query, a filter or a search
   over the same facts uses the rows there are: reading the catalogue again
   takes seconds on a slow machine. */
static char *rows_facts;
static char *facts_of(const root_lists *l, char **installed, int *may_have_archives)
{
    char *inst = NULL, *out = NULL, *at = NULL;
    apkg_status ic;
    pm_places now;
    int i;
    if (l->list && (inst = installed_lines(root, &ic, may_have_archives)) != NULL) {
        size_t n = strlen(l->list) + strlen(inst) + strlen(l->state) + 3;
        if ((out = (char *)malloc(n))) snprintf(out, n, "%s\n%s\n%s", l->state, l->list, inst);
    }
    if (installed) *installed = inst; else free(inst);
    /* AROS Archives is only in the JSON form. Its age comes first there and
       changes by itself; the switch and the time of its index follow. */
    if (out && l->json) {
        const char *k = strstr(l->json, "\"archives\":{");
        if (k && (k = strstr(k, "\"enabled\":")) != NULL) {
            size_t n = strlen(out) + strlen(k) + 2;
            char *more = (char *)malloc(n);
            if (more) { snprintf(more, n, "%s\n%.*s", out, (int)strcspn(k, "}"), k); free(out); out = more; }
        }
    }
    /* And each place: whether it is there, and what is in it. */
    if (out && apkg_client_places(root, &at, NULL) == APKG_OK && pm_places_parse(at, &now) == 0) {
        for (i = 0; out && i < now.n; i++) {
            char *more;
            size_t n;
            inst = now.v[i].here ? installed_lines(now.v[i].path, &ic, NULL) : NULL;
            n = strlen(out) + strlen(now.v[i].path) + (inst ? strlen(inst) : 0) + 16;
            if ((more = (char *)malloc(n)))
                snprintf(more, n, "%s\n%s %s\n%s", out, now.v[i].path, now.v[i].here ? "here" : "away", inst ? inst : "");
            free(inst); free(out);
            out = more;
        }
        pm_places_free(&now);
    }
    apkg_client_text_free(at);
    return out;
}
static char *facts_now(void)
{
    root_lists l;
    char *out;
    lists_read(&l);
    out = facts_of(&l, NULL, NULL);
    lists_free(&l);
    return out;
}
static int rows_current(void)
{
    char *now = rows_facts ? facts_now() : NULL;
    int same = now && !strcmp(now, rows_facts);
    free(now);
    return same;
}
/* ARexx's queries read the drawer as the Shell does, which takes seconds on a
   slow machine: what was read is used again while nothing has changed. */
static void view_fresh(void)
{
    static char *seen;
    char *now = busy_now() ? NULL : facts_now();
    if (!now || !seen || strcmp(now, seen)) pm_view_forget();
    free(seen);
    seen = now;
}
static int sources_enabled;
/* The applications of the places, onto the rows. */
static void places_read(void)
{
    char *text = NULL;
    int i;
    pm_places_free(&places);
    place_trouble[0] = 0;
    if (strcmp(apps_state, "ready") || apkg_client_places(root, &text, NULL) != APKG_OK) return;
    if (pm_places_parse(text, &places) != 0) logline("places: not read");
    apkg_client_text_free(text);
    for (i = 0; i < places.n; i++) {
        char *json = NULL, *inst;
        apkg_status sc, ic;
        if (!places.v[i].here) {
            pm_apps_away(&apps, i + 1, places.v[i].names);
            logline("place %s: not there now (%s)", places.v[i].path, places.v[i].names);
            continue;
        }
        inst = installed_lines(places.v[i].path, &ic, NULL);
        if (!inst || !inst[0]) {
            if (!inst && !place_trouble[0]) {
                if (ic == APKG_RECOVERY_REQUIRED)
                    snprintf(place_trouble, sizeof place_trouble, " \33bAn operation in %.300s was interrupted.\33n In a "
                                                                  "Shell, run: apkg doctor --retry", places.v[i].path);
                else snprintf(place_trouble, sizeof place_trouble, " \33bCould not read %.300s\33n (status %d).", places.v[i].path, (int)ic);
            }
            free(inst);
            continue;
        }
        sc = apkg_client_source_search(places.v[i].path, "", 1, &json, NULL);
        if (pm_apps_place(&apps, i + 1, sc == APKG_OK ? json : NULL, inst) != 0) logline("place %s: not read", places.v[i].path);
        logline("place %s: search=%d installed=%d", places.v[i].path, (int)sc, (int)ic);
        apkg_client_text_free(json); free(inst);
        start_apply(i + 1);
    }
}

static void catalogue_read(void)
{
    char *json = NULL, *inst = NULL;
    apkg_error *e = NULL;
    apkg_status sc, ic = APKG_OK;
    root_lists lists;
    int may_have_archives = 0;
    int enabled = 0, kept = 0, i, newest_at = -1;
    long long newest = -1;
    pm_apps_free(&apps);
    lists_read(&lists);
    sources_read(&lists);
    free(rows_facts);
    rows_facts = facts_of(&lists, &inst, &may_have_archives);
    lists_free(&lists);
    for (i = 0; i < srcs.n; i++) {
        long long at = pm_utc_seconds(srcs.v[i].fetched);
        if (!srcs.v[i].enabled) continue;
        enabled++;
        if (srcs.v[i].has_index) kept++;
        if (at > newest) { newest = at; newest_at = i; }
    }
    if (legacy_root()) {
        /* Not imported: what arospkg 0.8 has, read as the Shell reads it. */
        char *old = pm_view_legacy_search(root);
        sc = APKG_NOT_FOUND;
        free(inst);
        inst = pm_view_legacy_installed(root);
        ic = inst ? APKG_OK : APKG_IO;
        if (pm_apps_build(old, inst, &apps) != 0) pm_apps_build(NULL, inst, &apps);
        free(old);
    } else {
        sc = enabled ? apkg_client_source_search(root, "", 1, &json, &e) : APKG_NOT_FOUND;
        if (!inst) inst = installed_lines(root, &ic, &may_have_archives);
        if (pm_apps_build(sc == APKG_OK ? json : NULL, inst, &apps) != 0) {
            logline("catalogue: the search answer could not be read");
            pm_apps_build(NULL, inst, &apps);
        }
    }
    places_read();
    present_apply();
    archives_hidden = 0;
    if (!strcmp(apps_state, "ready") &&
        (arch_src.enabled || may_have_archives || places.n || !inst)) {
        /* The archives last: each has a row of its own, under the same
           search, categories and views. */
        char *rows = (view_fresh(), pm_view_archive_rows(root, all_systems)), *at;
        if (pm_apps_archives(&apps, rows) != 0) logline("AROS Archives: not read");
        if (rows && (at = strstr(rows, "\"hidden\":\"")) != NULL) archives_hidden = atoi(at + 10);
        logline("AROS Archives: %s, %d for other systems not listed", arch_src.enabled ? "on" : "off", archives_hidden);
        free(rows);
    }
    if (!legacy_root()) start_apply(0);
    pm_apps_sort(&apps);
    last_read();
    sources_enabled = enabled;
    if (!strcmp(apps_state, "absent"))
        snprintf(cat_line, sizeof cat_line, "\33bapkg is not set up.\33n Choose Settings > Set up AROS Packages.");
    else if (!strcmp(apps_state, "legacy"))
        snprintf(cat_line, sizeof cat_line, "\33bThe applications in %s are managed by arospkg 0.8.\33n To import "
                                            "them, choose Settings > Set up AROS Packages.", root);
    else if (!strcmp(apps_state, "pending")) {
        char again[PKG_MAXPATH + 64];
        pm_recover_command(root, again, sizeof again);
        snprintf(cat_line, sizeof cat_line, "\33bRecovery required for %s.\33n In a Shell, run: %s", root, again);
    }
    else if (!strcmp(apps_state, "invalid"))
        snprintf(cat_line, sizeof cat_line, "\33bThe apkg records of %s are damaged%s%s.\33n For details, run in a Shell: apkg inspect %s",
                 root, apps_diag[0] ? ": " : "", apps_diag, root);
    else if (strcmp(apps_state, "ready"))
        snprintf(cat_line, sizeof cat_line, "\33b%s cannot be read.\33n", root);
    else if (!srcs.n)
        snprintf(cat_line, sizeof cat_line, "\33bNo software sources configured.\33n Add AROS Packages in Settings > Preferences.");
    else if (!enabled)
        snprintf(cat_line, sizeof cat_line, "\33bAll software sources are disabled.\33n Enable one in Settings > "
                                            "Preferences.");
    else if (sc != APKG_OK) {
        char why[300];
        err_line("Could not read the catalogue", e, sc, why, sizeof why);
        snprintf(cat_line, sizeof cat_line, "\33b%s.\33n Choose Refresh.", why);
    } else if (!kept)
        snprintf(cat_line, sizeof cat_line, "\33bThe catalogue has not been downloaded.\33n Choose Refresh.");
    else {
        char age[96] = "";
        size_t k;
        if (newest_at >= 0) pm_source_freshness(&srcs.v[newest_at], now_utc(), age, sizeof age);
        k = (size_t)snprintf(cat_line, sizeof cat_line, "%d of %d sources enabled%s%s. ", enabled + !!arch_src.enabled,
                             srcs.n + 1, age[0] ? ", " : "", age);
        {
            /* A source that failed stays named until it answers again. */
            char bad[500];
            static pm_sources all;
            all = srcs;
            if (arch_src.enabled && all.n < PM_SOURCES_MAX) all.v[all.n++] = arch_src;
            pm_trouble_words(&trouble, &all, bad, sizeof bad);
            if (bad[0] && k < sizeof cat_line) k += (size_t)snprintf(cat_line + k, sizeof cat_line - k, "\33b%s\33n ", bad);
            if (k >= sizeof cat_line) k = sizeof cat_line - 1;
        }
        if (!apps.updates && !apps.archive_updates) k += (size_t)snprintf(cat_line + k, sizeof cat_line - k, "Installed applications are up to date.");
        else {
            int all = apps.updates + apps.archive_updates;
            k += (size_t)snprintf(cat_line + k, sizeof cat_line - k, "\33b%d update%s available.\33n", all, all == 1 ? "" : "s");
        }
        if (apps.restarts && k < sizeof cat_line)
            snprintf(cat_line + k, sizeof cat_line - k, " \33b%d system update%s available:\33n boot from a newer AROS ISO.", apps.restarts,
                     apps.restarts == 1 ? "" : "s");
    }
    if (arch_src.enabled) {
        size_t k = strlen(cat_line);
        if (!arch_src.has_index) snprintf(cat_line + k, sizeof cat_line - k, " The AROS Archives catalogue has not been downloaded. "
                                                                             "Choose Refresh.");
    }
    if (ic != APKG_OK && ic != APKG_NOT_FOUND && !strcmp(apps_state, "ready")) {
        size_t k = strlen(cat_line);
        snprintf(cat_line + k, sizeof cat_line - k, " Could not read the installed packages (status %d).", (int)ic);
    }
    if (place_trouble[0]) {
        size_t k = strlen(cat_line);
        snprintf(cat_line + k, sizeof cat_line - k, "%s", place_trouble);
    }
    logline("catalogue: sources=%d enabled=%d kept=%d search=%d installed=%d rows=%d updates=%d",
            srcs.n, enabled, kept, (int)sc, (int)ic, apps.n, apps.updates);
    apkg_client_text_free(json); apkg_error_free(e); free(inst);
}

static void status_list(const char *msg)
{
    static char both[1400];
    snprintf(both, sizeof both, "%s  %s", cat_line, msg);
    status(both);
}

static void show_detail(void);

/* Read the sources, the catalogue and the root again, and show the rows
 * that pass the filters, keeping `keep` selected. */
static int rows_kept;                 /* the next refill lists the rows there are */
static void refill(const char *term, const char *keep, const char *why)
{
    int i, rank, again = -1, shown = 0, inst = 0;
    char msg[400];
    /* The list stays where it was scrolled to, if the row kept is in sight. */
    IPTR first = 0, visible = 0;
    GetAttr(MUIA_List_First, lst_list, &first);
    GetAttr(MUIA_List_Visible, lst_list, &visible);
    SetAttrs(lst, MUIA_List_Quiet, TRUE, TAG_DONE);
    DoMethod(lst, MUIM_List_Clear);
    row_images_free();
    if (!rows_kept) {
        det_name[0] = 0;            /* the kept indexes may have changed */
        catalogue_read();
    }
    source_filter_update();
    rebuild_categories();
    row_images_make(term, sources_enabled + arch_src.enabled);
    for (i = 0; i < apps.n; i++) if (apps.v[i].installed) inst++;
    /* "New and updated" lists by day, newest first; "Last refresh" what is
       new, then the updates, as recorded; the others by name. */
    for (rank = view_state == ST_RECENT || view_state == ST_LAST ? 1 : 0;
         rank <= (view_state == ST_RECENT ? RECENT_ROWS : view_state == ST_LAST ? last.listed : 0); rank++)
        for (i = 0; i < apps.n; i++) {
            if (rank && (view_state == ST_LAST ? apps.v[i].last_rank : apps.v[i].news_rank) != rank) continue;
            if (!passes_filters(&apps.v[i], term)) continue;
            DoMethod(lst, MUIM_List_InsertSingle, (IPTR)&apps.v[i], MUIV_List_Insert_Bottom);
            if (keep && !strcmp(apps.v[i].name, keep)) again = shown;
            shown++;
        }
    logline("refill (%s) term=\"%s\" rows=%d shown=%d installed=%d keep=%s", why, term ? term : "",
            apps.n, shown, inst, keep ? keep : "-");
    if (view_state == ST_LAST) pm_last_line(&last, shown, msg, sizeof msg);
    else if (!apps.n) snprintf(msg, sizeof msg, "nothing to list");
    else if (shown == 0 && view_state == ST_UPDATES) snprintf(msg, sizeof msg, "%s", inst ? "" : "nothing is installed");
    else if (shown == 0 && view_state == ST_RECENT)
        snprintf(msg, sizeof msg, "%s", pres.n ? "nothing new with a known date" :
                 "no dates yet; choose Refresh");
    else if (shown == 0)
        snprintf(msg, sizeof msg, "no %sapplications match%s%s%s", only_installed ? "installed " : "",
                 term && *term ? " \"" : "", term && *term ? term : "", term && *term ? "\"" : "");
    else snprintf(msg, sizeof msg, "%d application%s%s%s%s", shown, shown == 1 ? "" : "s",
                  shown < apps.n ? " shown" : "", term && *term ? " matching " : "", term && *term ? term : "");
    status_list(msg);
    SetAttrs(lst, MUIA_List_Quiet, FALSE, TAG_DONE);
    DoMethod(lst_list, MUIM_List_Redraw, MUIV_List_Redraw_All);
    if (again >= 0) {
        SetAttrs(lst, MUIA_List_Active, again, TAG_DONE);
        if ((LONG)visible > 0 && again >= (LONG)first && again < (LONG)first + (LONG)visible)
            SetAttrs(lst_list, MUIA_List_First, first, TAG_DONE);
    }
    show_detail();
}

static pm_app *selected(void)
{
    IPTR act = (IPTR)MUIV_List_Active_Off; pm_app *a = NULL;
    GetAttr(MUIA_List_Active, lst, &act);
    if ((LONG)act == MUIV_List_Active_Off) return NULL;
    DoMethod(lst, MUIM_List_GetEntry, act, (IPTR)&a);
    return a;
}

static void refill_keep(const char *why)
{
    IPTR t = 0; pm_app *a = selected(); char keep[256] = "";
    if (a) snprintf(keep, sizeof keep, "%s", a->name);
    GetAttr(MUIA_String_Contents, str_search, &t);
    refill((const char *)t, keep[0] ? keep : NULL, why);
}

/* Another view, search or width of what is already read. */
static void relist_keep(const char *why)
{
    rows_kept = apps.n > 0 && rows_current();
    refill_keep(why);
    rows_kept = 0;
}

static void search_acknowledged(void)
{
    IPTR t = 0;
    GetAttr(MUIA_String_Contents, str_search, &t);
    if (!strcmp((const char *)t, last_term)) return;
    snprintf(last_term, sizeof last_term, "%s", (const char *)t);
    relist_keep("search");
}

/* The buttons of the selected application, under the list and on its page. */
static int main_action;
static struct { int install, run, upgrade, rollback, verify, open, remove, restart, fetch, preview; } can;

static void show_actions(int off)
{
    pm_app *a = selected();
    pm_rowdoes does = a ? pm_row_does(a) : PM_ROW_NONE;
    /* The word on the row's button; Open folder is then the main button and
       not beside it again. */
    const char *label = a && a->action != PM_ACT_NONE && pm_row_label(a)[0] ? pm_row_label(a) : "Install";
    /* While an operation runs, what changes packages can wait for it. */
    pm_qkind waits_for = a ? pm_queue_has(&queue, a->name) : (pm_qkind)0;
    int wait = off && may_queue() && a && strcmp(a->name, cur.id);
    int off_install = off && !(wait && (can.install || can.upgrade)), off_remove = off && !wait;
    int open_too = can.open && does != PM_ROW_OPEN;
    main_action = can.upgrade ? ID_UPGRADE : can.restart ? 0 : can.install ? ID_INSTALL : does == PM_ROW_RUN && can.run ? ID_RUN
                : does == PM_ROW_OPEN ? ID_OPEN : 0;
    if (waits_for) { label = "Do not wait"; main_action = ID_UNQUEUE; off_install = 0; }
    {
        /* The page's header is laid out again when its buttons change. */
        static int was_open = -1, was_remove = -1, was_get = -1, was_preview = -1;
        static char preview_label[60];
        static const char *was_label;
        int change = was_open != open_too || was_remove != !!can.remove || was_get != !!can.fetch || was_label != label
                     || was_preview != !!can.preview;
        if (change) DoMethod(grp_head, MUIM_Group_InitChange);
        SetAttrs(btn_main2, MUIA_Text_Contents, (IPTR)label, MUIA_Disabled, off_install || !main_action, TAG_DONE);
        SetAttrs(btn_open2,   MUIA_ShowMe, open_too, MUIA_Disabled, off, TAG_DONE);
        SetAttrs(btn_remove2, MUIA_ShowMe, can.remove, MUIA_Disabled, off_remove, TAG_DONE);
        SetAttrs(btn_get2,    MUIA_ShowMe, can.fetch, MUIA_Disabled, off, TAG_DONE);
        SetAttrs(btn_unpack2, MUIA_ShowMe, can.fetch, MUIA_Disabled, off, TAG_DONE);
        if (can.preview && a) snprintf(preview_label, sizeof preview_label, "%s %.30s...", pm_maturity_word(a->preview_maturity), a->preview);
        SetAttrs(btn_preview2, MUIA_ShowMe, can.preview, MUIA_Disabled, off, MUIA_Text_Contents, (IPTR)preview_label, TAG_DONE);
        if (change) DoMethod(grp_head, MUIM_Group_ExitChange);
        was_open = open_too; was_remove = !!can.remove; was_get = !!can.fetch; was_label = label; was_preview = !!can.preview;
    }
    SetAttrs(btn_open,    MUIA_ShowMe, can.open, MUIA_Disabled, off, TAG_DONE);
    SetAttrs(btn_details, MUIA_Disabled, !a, TAG_DONE);
    DoMethod(menus, MUIM_SetUData, ID_DETAILS,  MUIA_Menuitem_Enabled, a != NULL);
    DoMethod(menus, MUIM_SetUData, ID_INSTALL,  MUIA_Menuitem_Enabled, !off_install && can.install);
    DoMethod(menus, MUIM_SetUData, ID_RUN,      MUIA_Menuitem_Enabled, !off && can.run);
    DoMethod(menus, MUIM_SetUData, ID_UPGRADE,  MUIA_Menuitem_Enabled, !off_install && can.upgrade);
    DoMethod(menus, MUIM_SetUData, ID_ROLLBACK, MUIA_Menuitem_Enabled, !off && can.rollback);
    DoMethod(menus, MUIM_SetUData, ID_VERIFY,   MUIA_Menuitem_Enabled, !off && can.verify);
    DoMethod(menus, MUIM_SetUData, ID_OPEN,     MUIA_Menuitem_Enabled, !off && can.open);
    DoMethod(menus, MUIM_SetUData, ID_REMOVE,   MUIA_Menuitem_Enabled, !off_remove && can.remove);
    DoMethod(menus, MUIM_SetUData, ID_GET,      MUIA_Menuitem_Enabled, !off && can.fetch);
    DoMethod(menus, MUIM_SetUData, ID_UNPACK,   MUIA_Menuitem_Enabled, !off && can.fetch);
    DoMethod(menus, MUIM_SetUData, ID_PREVIEW,  MUIA_Menuitem_Enabled, !off && can.preview);
    DoMethod(menus, MUIM_SetUData, ID_UPDATE,   MUIA_Menuitem_Enabled, !off);
    SetAttrs(btn_upall,  MUIA_ShowMe, apps.updates + apps.archive_updates > 0, MUIA_Disabled, off, TAG_DONE);
    SetAttrs(btn_update, MUIA_Disabled, off, TAG_DONE);
    DoMethod(menus, MUIM_SetUData, ID_UPGRADEALL, MUIA_Menuitem_Enabled, !off && apps.updates + apps.archive_updates > 0);
}

static const char *page_titles[] = { "About", "Details", NULL };

static int page_is_open(void)
{
    IPTR at = 0;
    GetAttr(MUIA_Group_ActivePage, pg_main, &at);
    return at == 1;
}

/* ------------------------------------------------------------ pictures */

/* What the drawer of pictures holds for the selected application (local
 * files only). The screenshots of the catalogue are fetched by the worker
 * the first time the application's page is opened. Every place a picture
 * goes has a fixed size, so a missing one changes no layout. */
static pm_media_files media_now;
static char media_id[256];
static int shot_now;
static char caption[200];

static void show_shot(int i)
{
    if (i < 0 || i >= media_now.nshots) return;
    shot_now = i;
    /* The strip moves so that this picture starts at its left edge. */
    SetAttrs(virt_car, MUIA_Virtgroup_Left, i * (car_w + CAR_GAP), TAG_DONE);
    snprintf(caption, sizeof caption, "\33c%s%s(%d of %d)", media_now.caption[i],
             media_now.caption[i][0] ? "  " : "", i + 1, media_now.nshots);
    SetAttrs(txt_caption, MUIA_Text_Contents, (IPTR)caption, TAG_DONE);
    SetAttrs(btn_prev, MUIA_Disabled, i == 0, TAG_DONE);
    SetAttrs(btn_next, MUIA_Disabled, i + 1 >= media_now.nshots, TAG_DONE);
}

static const pm_prec *present_of(const pm_app *a, int *exact)
{
    if (exact) *exact = 0;
    return a ? pm_present_find(&pres, a->name, a->source[0] ? a->version : a->installed_version, exact) : NULL;
}

static void show_media(const pm_app *a)
{
    int i, same = a && !strcmp(media_id, a->name);
    if (!pic_icon2) return;
    if (!a) { memset(&media_now, 0, sizeof media_now); media_id[0] = 0; }
    else pm_media_get(root, a->name, present_of(a, NULL), &media_now);
    if (!same) shot_now = 0;
    snprintf(media_id, sizeof media_id, "%s", a ? a->name : "");
    if (pic_set(pic_icon2, media_now.icon, NULL, 0) != 0 && a) {
        /* No picture in the catalogue: the icon the program came with. */
        char own[PKG_MAXPATH];
        if (pm_media_own_icon(a->program, own, sizeof own)) pic_set(pic_icon2, own, NULL, 0);
    }
    /* The strip holds the pictures there are; without any it is not in the
       page and the text below has the room. */
    DoMethod(virt_car, MUIM_Group_InitChange);
    for (i = 0; i < PM_SHOTS; i++) {
        int on = i < media_now.nshots && pic_set(pic_car[i], media_now.shot[i], NULL, 0) == 0;
        if (!on) pic_set(pic_car[i], "", NULL, 0);
        SetAttrs(pic_car[i], MUIA_ShowMe, on, TAG_DONE);
    }
    DoMethod(virt_car, MUIM_Group_ExitChange);
    SetAttrs(grp_car, MUIA_ShowMe, media_now.nshots > 0, TAG_DONE);
    SetAttrs(grp_carnav, MUIA_ShowMe, media_now.nshots > 0, TAG_DONE);
    if (media_now.nshots) show_shot(shot_now < media_now.nshots ? shot_now : 0);
}

static rx_job *begin(job_kind kind, const char *pkg, const char *origin);
static void gallery_fetch(const pm_app *a);
static void show_detail(void);

static void page_open(int tab)
{
    pm_app *a = selected();
    if (!a) return;
    if (tab >= 0) SetAttrs(reg_page, MUIA_Group_ActivePage, tab, TAG_DONE);
    SetAttrs(pg_main, MUIA_Group_ActivePage, 1, TAG_DONE);
    /* The page reads more than the line under the list: again, now. */
    show_detail();
    DoMethod(grp_head, MUIM_Group_InitChange);
    DoMethod(grp_head, MUIM_Group_ExitChange);
    if (media_now.nshots) show_shot(shot_now < media_now.nshots ? shot_now : 0);
    logline("page of %s opened, tab %d, pictures %d%s", a->name, tab, media_now.nshots, media_now.due ? ", gallery due" : "");
    if (media_now.due && !busy_now() && !no_auto) gallery_fetch(a);
}

static void page_close(void)
{
    SetAttrs(pg_main, MUIA_Group_ActivePage, 0, TAG_DONE);
}

/* The last Verify, shown in the Details of the package it was made for. */
static struct { char name[256]; char *text; } last_verify;

static const pm_source *source_of(const pm_app *a)
{
    return a && a->archive ? &arch_src : a && a->source[0] ? pm_sources_find(&srcs, a->source) : NULL;
}

/* What the kept indexes say about the selected name: read when its page is
   shown, and kept until another name is or the list is read again. */
static const pm_offer *offer_of(const pm_app *a)
{
    char *json = NULL;
    if (!a || !a->source[0] || a->archive) return NULL;
    if (strcmp(det_name, a->name)) {
        memset(&det, 0, sizeof det);
        snprintf(det_name, sizeof det_name, "%s", a->name);
        if (apkg_client_source_details(where_is(a), a->name, &json, NULL) != APKG_OK || pm_details_parse(json, &det) != 0)
            logline("details of %s: not read", a->name);
        apkg_client_text_free(json);
    }
    return pm_details_chosen(&det);
}

typedef struct { char *out; size_t n, k; } text_buf;
static void tb_add(text_buf *b, const char *fmt, ...)
{
    va_list ap;
    int w;
    if (b->k + 1 >= b->n) return;
    va_start(ap, fmt);
    w = vsnprintf(b->out + b->k, b->n - b->k, fmt, ap);
    va_end(ap);
    if (w > 0) b->k = (size_t)w >= b->n - b->k ? b->n - 1 : b->k + (size_t)w;
}

/* What the selected application needs: the offered build when it would be
   installed or updated, else the installed one. */
static pm_needs needs_now;
static void needs_read_for(const pm_app *a, int page)
{
    char *json = NULL;
    memset(&needs_now, 0, sizeof needs_now);
    if (a->archive && !a->installed) return;
    if (a->source[0] && !a->archive && (!a->installed || a->action == PM_ACT_UPDATE)) {
        /* Under the list only what decides the button, without reading the
           catalogue again; the page shows everything. */
        if (page || a->requires_long) { if (offer_of(a)) needs_now = det.needs; }
        else if (a->requires[0]) {
            if (apkg_client_requires_now(a->requires, &json, NULL) == APKG_OK) pm_needs_parse(json, &needs_now);
            apkg_client_text_free(json);
        }
    } else if (a->installed && page) {
        if (apkg_client_installed_needs(where_is(a), a->name, &json, NULL) == APKG_OK) pm_needs_parse(json, &needs_now);
        apkg_client_text_free(json);
    }
}

/* Whether the selected installed program can be started now: the list knows
   what its drawer says, this also looks for the libraries it needs. */
static void start_read_for(pm_app *a)
{
    char *line = NULL;
    if (!a->installed || a->start == PM_START_UNKNOWN) return;
    if (apkg_client_startable(where_is(a), a->name, &line, NULL) == APKG_OK) pm_start_apply(&apps, a->place, line);
    apkg_client_text_free(line);
}

/* The one thing to know before pressing the button: why it cannot be
   started, installed or updated, or what the state means. "" when nothing. */
static void attention_of(const pm_app *a, char *out, size_t n)
{
    out[0] = 0;
    if (!strcmp(a->state, "away"))
        snprintf(out, n, "\33bNot available:\33n installed in %s, on a volume that is not mounted.", where_is(a));
    else if (needs_now.missing && (!a->installed || a->action == PM_ACT_UPDATE))
        snprintf(out, n, "\33bCannot be %s:\33n this system does not have %s.", a->installed ? "updated" : "installed", needs_now.missing_text);
    else if (a->installed && a->start == PM_START_BROKEN)
        snprintf(out, n, "\33bCannot be started:\33n %s.", a->why[0] ? a->why : "its launch information is not valid");
    else if (a->action == PM_ACT_NONE || a->action == PM_ACT_RESTART || !strcmp(a->state, "system") || !strcmp(a->state, "older")
             || !strncmp(a->state, "archive", 7) || !strcmp(a->state, "other-authority") || !strcmp(a->state, "conflict"))
        snprintf(out, n, "%s", pm_state_text(a->state));
    else if (needs_now.undetermined && !a->installed)
        snprintf(out, n, "Some requirements could not be checked; see Details.");
}

/* Under the list the selected application's name, its facts and its
   description; on its page "About"
 * (what it is, its version, size, licence and links, where it comes from,
 * who signed it, whether it is built for this system, and the catalogue's
 * dates and notes) and "Details" (the engine's inspection of the installed
 * package, as apkg info prints it). */
static long now_ms(void)
{
    struct DateStamp d;
    DateStamp(&d);
    return (d.ds_Days % 7) * 86400000L + d.ds_Minute * 60000L + d.ds_Tick * 20L;
}

static void show_detail(void)
{
    static char head[900], about[8000], phead[1200], name[260], sum[220], under[900];
    char ver[240], size[32] = "", attention[500];
    pm_app *a = selected();
    const pm_source *s;
    const pm_offer *o = NULL;
    const pm_prec *r;
    int exact = 0, page = page_is_open();
    char *info = NULL;
    text_buf b;
    memset(&can, 0, sizeof can);
    if (!a) {
        SetAttrs(txt_name,  MUIA_Text_Contents, (IPTR)"", TAG_DONE);
        SetAttrs(txt_name2, MUIA_Text_Contents, (IPTR)"", TAG_DONE);
        SetAttrs(txt_facts, MUIA_Text_Contents, (IPTR)"", TAG_DONE);
        SetAttrs(txt_sum2,  MUIA_Text_Contents, (IPTR)"", TAG_DONE);
        SetAttrs(txt_facts2, MUIA_Text_Contents, (IPTR)"\n", TAG_DONE);
        lk_show1(LK_PKGABOUT, "");
        lk_show1(LK_SELECTED, "");
        lk_show1(LK_DETAIL, "");
        show_media(NULL);
        show_actions(busy_now());
        return;
    }
    s = source_of(a);
    r = present_of(a, &exact);
    const char *unpacked = "";
    long began = now_ms();
    if (page) o = offer_of(a);
    needs_read_for(a, page);
    start_read_for(a);
    attention_of(a, attention, sizeof attention);
    if (now_ms() - began > 200) logline("facts of %s: %ld ms%s", a->name, now_ms() - began, page ? " (page)" : "");
    /* The catalogue has the size of the file that is downloaded; the signed
       source that of the package written from it. */
    if (r && exact && r->size > 0) pm_size_text((unsigned long long)r->size, size, sizeof size);
    else if (a->archive_bytes) { pm_size_text(a->archive_bytes, size, sizeof size); if (!a->archive) unpacked = " unpacked"; }
    else if (o && o->archive_bytes) { pm_size_text(o->archive_bytes, size, sizeof size); unpacked = " unpacked"; }
    if (a->action == PM_ACT_UPDATE) snprintf(ver, sizeof ver, "%s, %s available", a->installed_version, a->version);
    else if (a->action == PM_ACT_RESTART)
        snprintf(ver, sizeof ver, "%s, %s available from a newer AROS ISO", a->installed_version, a->version);
    else snprintf(ver, sizeof ver, "%s", a->installed && a->installed_version[0] ? a->installed_version : a->version);
    /* The source is said where the list has a column for it. */
    if (pm_maturity_level(a->maturity)) snprintf(ver + strlen(ver), sizeof ver - strlen(ver), " (%s)", pm_maturity_word(a->maturity));
    snprintf(head, sizeof head, "%s \267 %s%s%s%s%s%s", ver, a->installed ? "installed" : "not installed",
             size[0] ? *unpacked ? " \267 " : " \267 download " : "", size, unpacked, row_sources && a->source[0] ? " \267 from " : "", row_sources ? a->source : "");
    if (a->installed && a->place) {
        size_t k = strlen(head);
        snprintf(head + k, sizeof head - k, " \267 in %s", where_is(a));
    }
    snprintf(phead, sizeof phead, "%s \267 %s%s%s%s\n%s", ver, a->installed ? "installed" : "not installed",
             size[0] ? *unpacked ? " \267 " : " \267 download " : "", size, unpacked, attention[0] ? attention : pm_state_text(a->state));
    snprintf(under, sizeof under, "%s%s%s", attention, attention[0] && a->summary[0] ? "\n" : "", a->summary);
    snprintf(name, sizeof name, "%s", pm_app_title(a));
    snprintf(sum, sizeof sum, "%s", a->summary);
    SetAttrs(txt_name,  MUIA_Text_Contents, (IPTR)name, TAG_DONE);
    SetAttrs(txt_name2, MUIA_Text_Contents, (IPTR)name, TAG_DONE);
    SetAttrs(txt_facts, MUIA_Text_Contents, (IPTR)head, TAG_DONE);
    SetAttrs(txt_sum2,  MUIA_Text_Contents, (IPTR)sum, TAG_DONE);
    SetAttrs(txt_facts2, MUIA_Text_Contents, (IPTR)phead, TAG_DONE);
    lk_show1(LK_SELECTED, under);
    if (page) show_media(a);

    b.out = about; b.n = sizeof about; b.k = 0; about[0] = 0;
    if (a->summary[0]) tb_add(&b, "%s\n\n", a->summary);
    if (attention[0]) tb_add(&b, "%s\n\n", attention);
    if (strcmp(pm_app_title(a), a->name)) tb_add(&b, "\33bPackage:\33n %s\n", a->name);
    tb_add(&b, "\33bVersion:\33n %s", a->version[0] ? a->version : a->installed_version);
    if (a->revision) tb_add(&b, " (revision %llu)", a->revision);
    if (a->action == PM_ACT_UPDATE) tb_add(&b, "; installed: %s, update available", a->installed_version);
    else if (a->action == PM_ACT_RESTART) tb_add(&b, "; installed: %s, update available from a newer AROS ISO", a->installed_version);
    else if (a->installed) tb_add(&b, "; installed");
    tb_add(&b, "\n");
    if (a->installed || a->place) tb_add(&b, "\33bLocation:\33n %s\n", where_is(a));
    if (size[0]) tb_add(&b, "\33bDownload:\33n %s\n", size);
    if (o && o->license[0]) tb_add(&b, "\33bLicence:\33n %s\n", o->license);
    else if (r && exact && r->license[0]) tb_add(&b, "\33bLicence:\33n %s\n", r->license);
    if (o && o->repository[0]) tb_add(&b, "\33bWebsite:\33n %s\n", o->repository);
    else if (r && r->project[0]) tb_add(&b, "\33bWebsite:\33n %s\n", r->project);
    if (a->category[0]) tb_add(&b, "\33bCategory:\33n %s\n", a->category);
    if (a->maturity[0] || a->archive) tb_add(&b, "\33bRelease:\33n %s\n", pm_maturity_word(a->maturity));
    if (a->preview[0]) tb_add(&b, "\33bAlso available:\33n %s, %s.\n",
                              a->preview, pm_maturity_word(a->preview_maturity));
    if (a->archive) {
        char target[120];
        pm_archive_target(a, target, sizeof target);
        tb_add(&b, "\33bCompatibility:\33n %s\n", target);
    }
    else if (!strcmp(a->state, "unavailable")) tb_add(&b, "\33bCompatibility:\33n no build for this system\n");
    else if (o) tb_add(&b, "\33bCompatibility:\33n %s (%s)\n", o->target_matches ? "built for this system" : "built for another system", o->target);
    else if (a->source[0] || a->installed) tb_add(&b, "\33bCompatibility:\33n built for this system (see Details)\n");
    if (needs_now.known) {
        if (needs_now.depends[0]) tb_add(&b, "\33bNeeds:\33n %s\n", needs_now.depends);
        if (needs_now.recommends[0]) tb_add(&b, "\33bRecommends:\33n %s\n", needs_now.recommends);
        if (needs_now.conflicts[0]) tb_add(&b, "\33bConflicts with:\33n %s\n", needs_now.conflicts);
        if (needs_now.replaces[0]) tb_add(&b, "\33bReplaces:\33n %s\n", needs_now.replaces);
        if (needs_now.needed_by[0]) tb_add(&b, "\33bNeeded by:\33n %s\n", needs_now.needed_by);
        tb_add(&b, "\33bSystem requirements:\33n %s\n",
               !needs_now.system[0] ? "none stated" : needs_now.missing ? "not met (see Details)"
               : needs_now.undetermined ? "could not all be checked (see Details)" : "met");
    }
    if (a->installed && a->start != PM_START_UNKNOWN)
        tb_add(&b, "\33bStart:\33n %s\n", a->start == PM_START_READY ? "from Run" : a->start == PM_START_NONE
               ? "no program to start; use Open folder" : a->why);
    if (r && exact && (r->runs_on[0] || r->not_on[0]))
        tb_add(&b, "\33bTested on:\33n %s%s%s\n", r->runs_on[0] ? r->runs_on : "-", r->not_on[0] ? "; does not run on " : "", r->not_on);
    if (r && exact && r->tested[0]) tb_add(&b, "\33bRuntime test:\33n %s\n", r->tested);
    tb_add(&b, "\33bSource:\33n %s", a->source[0] ? a->source : "not offered by any enabled source");
    if (s) tb_add(&b, ", %s", s->endpoint);
    tb_add(&b, "\n");
    if (a->archive) {
        if (a->file[0]) tb_add(&b, "\33bArchive:\33n %s\n", a->file);
        if (a->uploaded[0]) tb_add(&b, "\33bUploaded:\33n %s\n", a->uploaded);
        tb_add(&b, "\33bSignature:\33n none\n");
    }
    if (a->authority[0]) tb_add(&b, "\33bPublisher:\33n %s\n", a->authority);
    if (o)
        tb_add(&b, "\33bSignature:\33n %s\n\33bPublisher trust:\33n %s\n",
               !strcmp(o->signature, "valid") ? "verified" : !strcmp(o->signature, "absent") ? "none" : o->signature,
               !strcmp(o->trust, "accepted") ? "trusted by this system"
               : !strcmp(o->trust, "rejected") ? "NOT trusted by this system"
                                               : "unknown");
    else if (a->source[0] && !strcmp(a->state, "install"))
        tb_add(&b, "\33bSignature:\33n checked during installation\n\33bPublisher trust:\33n trusted by this system\n");
    if (!strcmp(a->state, "included")) {
        char from[PKG_MAXPATH];
        if (!GetProgramDir() || !NameFromLock(GetProgramDir(), (STRPTR)from, sizeof from)) from[0] = 0;
        tb_add(&b, "\33bRunning:\33n PkgManager " PM_VERSION "%s%s\n", from[0] ? ", from " : "", from);
    }
    if (a->also[0]) tb_add(&b, "\33bAlso offered by:\33n %s\n", a->also);
    if (r && exact && (r->app_first_added[0] || r->updated[0])) {
        tb_add(&b, "\33bPublished:\33n");
        if (r->app_first_added[0]) tb_add(&b, " first %s", r->app_first_added);
        if (r->updated[0]) tb_add(&b, "%s this version %s", r->app_first_added[0] ? ";" : "", r->updated);
        tb_add(&b, "\n");
    }
    if (r && exact && r->review[0]) tb_add(&b, "\33bReview:\33n %s\n", r->review);
    if (!attention[0] && pm_state_text(a->state)[0]) tb_add(&b, "\n%s\n", pm_state_text(a->state));
    if (r && exact && r->notes[0]) tb_add(&b, "\n\33bNotes\33n\n%s\n", r->notes);
    if (r) tb_add(&b, "\nPictures, dates, notes, reviews and test reports come from the AROS Packages catalogue and "
                      "are not covered by the package signature.\n");
    lk_show1(LK_PKGABOUT, about);

    /* Details: the engine's own inspection, target (CPU and ABI) included. */
    lk_begin(LK_DETAIL);
    if (a->installed && last_verify.text && !strcmp(last_verify.name, a->name)) {
        lk_add_report(LK_DETAIL, last_verify.text);
        lk_add_plain(LK_DETAIL, "\n\n");
    }
    if (needs_now.known && needs_now.system[0]) {
        lk_add_plain(LK_DETAIL, "System requirements, checked now:\n");
        lk_add_plain(LK_DETAIL, needs_now.system);
        lk_add_plain(LK_DETAIL, "\n\n");
    }
    if (a->installed && apkg_client_info(where_is(a), a->name, NULL, &info, NULL) == APKG_OK && info)
        lk_add_report(LK_DETAIL, info);
    else if (a->installed)
        lk_add_plain(LK_DETAIL, "Could not read the details of the installed package.");
    else {
        char text[1400];
        snprintf(text, sizeof text, "name %s\nversion %s\nrevision %llu\nsource %s\naddress %s\nchannel %s\npublisher %s\n"
                 "state %s\ntarget %s\n",
                 a->name, a->version, a->revision, a->source, s ? s->endpoint : "-", s ? s->channel : "-",
                 a->authority[0] ? a->authority : "-", a->state, o ? o->target : a->archive ? "-" : "this system's");
        lk_add_report(LK_DETAIL, text);
    }
    lk_end(LK_DETAIL);
    apkg_client_text_free(info);

    can.install = a->action == PM_ACT_INSTALL && !needs_now.missing;
    can.upgrade = a->action == PM_ACT_UPDATE && !needs_now.missing;
    can.restart = a->action == PM_ACT_RESTART;
    char back[256];
    can.open = can.verify = can.remove = a->installed;
    can.rollback = a->installed && apkg_client_rollback_version(where_is(a), a->name, back, sizeof back) != APKG_NOT_FOUND;
    can.fetch = pm_app_can_get(a);
    can.preview = a->preview[0] && !a->archive && a->action != PM_ACT_RESTART;
    can.run = a->installed && (a->start == PM_START_READY || a->start == PM_START_UNKNOWN);
    show_actions(busy_now());
}

/* Open folder: the drawer the engine records for the package. */
static const pm_app *app_named(const char *name);
static void open_folder(const char *name)
{
    char *folder = NULL, line[PKG_MAXPATH + 200];
    apkg_error *e = NULL;
    apkg_status code;
    if (legacy_root()) {
        char why[300];
        if (pm_view_legacy_folder(root, name, line, sizeof line, why, sizeof why) != 0)
            snprintf(line, sizeof line, "could not open the folder: %s", why);
        logline("open folder %s: %s", name, line);
        status(line);
        return;
    }
    code = apkg_client_folder(where_is(app_named(name)), name, &folder, &e);
    if (code == APKG_OK) {
        struct Library *WorkbenchBase = OpenLibrary((CONST_STRPTR)"workbench.library", 0);
        BOOL opened = FALSE;
        if (WorkbenchBase) { opened = OpenWorkbenchObjectA((STRPTR)folder, NULL); CloseLibrary(WorkbenchBase); }
        snprintf(line, sizeof line, opened ? "opened %s" : "could not open %s", folder);
    } else err_line("the folder is not known", e, code, line, sizeof line);
    logline("open folder %s: %s", name, line);
    status(line);
    apkg_client_text_free(folder); apkg_error_free(e);
}

/* ------------------------------------------------------------------ jobs */

static void prefs_busy(void);

/* The row with the bar is in the window only while something runs. Showing
   and hiding it lays the whole window out again, so it stays between the
   operations of a queue. */
static int progress_shown;
static void progress_row(int on)
{
    if (progress_shown == on) return;
    progress_shown = on;
    SetAttrs(grp_progress, MUIA_ShowMe, on, TAG_DONE);
}

static void busy(int on)
{
    SetAttrs(btn_cancel,  MUIA_Disabled, TRUE, TAG_DONE);
    if (on) pic_bar_set(gauge, 0, "Starting...");
    if (on || !queue.n || quit_pending) progress_row(on);
    if (on) show_actions(1); else show_detail();
    if (btn_check) SetAttrs(btn_check, MUIA_Disabled, on, TAG_DONE);
    if (btn_selfupdate) SetAttrs(btn_selfupdate, MUIA_Disabled, on || !su_offer, TAG_DONE);
    prefs_busy();
    SetAttrs(btn_similar_go, MUIA_Disabled, on, TAG_DONE);
}

static const char *opname(job_kind k)
{
    switch (k) {
    case JOB_COMMON_SOURCE_INSTALL: return "install";
    case JOB_REMOVE: return "remove";
    case JOB_UPGRADE: return "upgrade";
    case JOB_ROLLBACK: return "rollback";
    case JOB_CHECK_RELEASE: return "check";
    case JOB_VERIFY: return "verify";
    case JOB_RUN: return "run";
    case JOB_ARCHIVE_DOWNLOAD: return "download";
    case JOB_ARCHIVE_EXTRACT: return "extract";
    case JOB_COMMON_SELF_UPDATE: case JOB_SU_LOCATE: case JOB_SU_STAGE: return "self-update";
    case JOB_TAKEOVER: return "takeover";
    case JOB_COMMON_SOURCES_REFRESH: return "update";
    case JOB_COMMON_UPGRADE_ALL: return "upgrade-all";
    case JOB_COMMON_SOURCE_ADD: return "source-add";
    case JOB_COMMON_SOURCE_DISCOVER: return "source-discover";
    case JOB_COMMON_SETUP: return "setup";
    case JOB_COMMON_SYSTEM_CHECK: return "system-check";
    case JOB_COMMON_SOURCE_REMOVE: return "source-remove";
    case JOB_PRESENT_FETCH: return "pictures";
    case JOB_PRESENT_GALLERY: return "screenshots";
    case JOB_SIMILAR: return "similar";
    default: return "none";
    }
}

static rx_job *find_job(long id)
{
    rx_job *j;
    if (id <= 0) id = next_job - 1;
    if (id <= 0 || id >= next_job || id < next_job - MAXJOBS) return NULL;
    j = &jobs[(id - 1) % MAXJOBS];
    return j->id == id ? j : NULL;
}

static void reply_job(rexx_msg *m, const rx_job *j, const char *field);

/* A job becomes final exactly once, here; every waiting script is told. */
static void finish(rx_job *j, rx_jobstate st, const char *error, const char *message)
{
    int i;
    j->state = st;
    j->can_cancel = 0;
    snprintf(j->error, sizeof j->error, "%s", error ? error : "");
    snprintf(j->message, sizeof j->message, "%s", message ? message : "");
    logline("job %ld %s %s %s%s%s%s%s", j->id, j->op, j->package[0] ? j->package : "-",
            rx_statename(st), j->error[0] ? " " : "", j->error, j->message[0] ? ": " : "", j->message);
    for (i = 0; i < MAXWAITS; i++)
        if (waits[i].m && waits[i].job == j->id) {
            rexx_msg *m = waits[i].m;
            waits[i].m = NULL;
            reply_job(m, j, waits[i].field);
        }
    if (j == active) active = NULL;
}

/* What the worker is to do it on: a package or source name, and for a new
   source or the update of arospkg its address and channel id; for the
   screenshots of an application, its version. */
typedef struct { const char *id, *endpoint, *channel, *version, *place; int maturity; } job_args;
static int was_installed;         /* the job's package, when it began */

/* On a drawer of arospkg 0.8 that was not imported: what needs no import. */
static pkg_status legacy_job(void *arg, pkg_err *e)
{
    job *j = arg;
    char *report = NULL;
    int rc = j->kind == JOB_VERIFY ? pm_view_legacy_verify(j->root, j->id, &report, e->summary, sizeof e->summary)
                                   : pm_view_legacy_refresh(j->root, e->summary, sizeof e->summary);
    if (report && (j->done->common_record = AllocVec(strlen(report) + 1, MEMF_PUBLIC))) strcpy(j->done->common_record, report);
    free(report);
    j->done->common_status = rc;
    return rc == APKG_OK ? PKG_OK : (e->status = PKG_E_IO);
}

/* As the Shell's `apkg run` reads it, but in a window of its own. */
static pkg_status run_job(void *arg, pkg_err *e)
{
    job *j = arg;
    int rc = pm_view_run(j->root, j->id, j->done->run.how, sizeof j->done->run.how, e->summary, sizeof e->summary);
    j->done->common_status = rc;
    return rc == APKG_OK ? PKG_OK : (e->status = PKG_E_LAUNCH);
}

static pkg_status archive_job(void *arg, pkg_err *e)
{
    job *j = arg;
    apkg_observer observer = {pm_job_progress, j, j->common_cancel};
    int rc = pm_view_archive_get(j->root, j->id, j->kind == JOB_ARCHIVE_EXTRACT, j->common_package, &observer, j->done->run.how,
                                 sizeof j->done->run.how, e->summary, sizeof e->summary);
    j->done->common_status = rc;
    return rc == APKG_OK ? PKG_OK : (e->status = rc == APKG_CANCELLED ? PKG_E_CANCELLED : PKG_E_IO);
}

static int start(job_kind kind, const job_args *ja)
{
    const pm_app *of = ja && ja->id && (kind == JOB_REMOVE || kind == JOB_ROLLBACK || kind == JOB_UPGRADE || kind == JOB_RUN || kind == JOB_VERIFY
                                         || kind == JOB_COMMON_SOURCE_INSTALL) ? app_named(ja->id) : NULL;
    if (in_flight) return -1;
    memset(&cur, 0, sizeof cur);
    {
        const pm_app *was = ja && ja->id ? app_named(ja->id) : NULL;
        was_installed = was && was->installed;
    }
    cur.seq = active ? active->id : 0;
    if (ja && ja->id && strlen(ja->id) >= sizeof cur.id) return -1;
    snprintf(cur.id, sizeof cur.id, "%s", ja && ja->id ? ja->id : "");
    snprintf(cur.root, sizeof cur.root, "%s", root);
    if (of && of->installed && of->place) {
        /* It is changed, started and checked where it is. */
        snprintf(cur.common_main, sizeof cur.common_main, "%s", root);
        snprintf(cur.root, sizeof cur.root, "%s", where_is(of));
    } else if (of && !of->installed && kind == JOB_COMMON_SOURCE_INSTALL) {
        /* A new one: the drawer named for it, or by the user's rules. */
        char to[PKG_MAXPATH] = "", why[200];
        if (ja->place && ja->place[0]) snprintf(to, sizeof to, "%s", ja->place);
        else if (apkg_client_place_for(root, of->name, of->category, to, sizeof to, why, sizeof why, NULL) != APKG_OK) return -1;
        if (strcmp(to, root)) {
            snprintf(cur.common_main, sizeof cur.common_main, "%s", root);
            snprintf(cur.root, sizeof cur.root, "%s", to);
            cur.common_place = 1;
        }
    }
    /* The row's own release, which the plan names before anything is done, or
       the further one the user chose. */
    cur.common_maturity = ja && ja->maturity ? ja->maturity : of && !of->installed ? pm_maturity_level(of->maturity) : 0;
    cur.common_archive = of && of->archive && (kind == JOB_COMMON_SOURCE_INSTALL || kind == JOB_UPGRADE);
    snprintf(cur.current, sizeof cur.current, "%s", PM_VERSION);
    cur.reply = port;
    switch (kind) {
    case JOB_REMOVE: case JOB_ROLLBACK:
        /* Through the shared action table, as apkg remove and apkg
           rollback-last: the argument is the package's name. */
        cur.common_action = kind == JOB_REMOVE ? APKG_CLIENT_REMOVE : APKG_CLIENT_ROLLBACK_PACKAGE;
        snprintf(cur.common_package, sizeof cur.common_package, "%s", cur.id);
        kind = JOB_COMMON_INSTALL;
        break;
    case JOB_UPGRADE: kind = JOB_COMMON_SOURCE_INSTALL; break;
    case JOB_COMMON_SOURCE_ADD: case JOB_COMMON_SELF_UPDATE:
        if (!ja || !ja->endpoint || !ja->channel) return -1;
        snprintf(cur.common_package, sizeof cur.common_package, "%s", ja->endpoint);
        snprintf(cur.common_pool, sizeof cur.common_pool, "%s", ja->channel);
        if (kind != JOB_COMMON_SOURCE_ADD) {
            snprintf(cur.common_executable, sizeof cur.common_executable, "%s", self_program);
            cur.common_action = 0;
        }
        break;
    case JOB_COMMON_SOURCE_DISCOVER:
        if (!ja || !ja->endpoint) return -1;
        snprintf(cur.common_package, sizeof cur.common_package, "%s", ja->endpoint);
        break;
    case JOB_COMMON_SETUP:
        if (!ja || !ja->endpoint) return -1;
        snprintf(cur.common_executable, sizeof cur.common_executable, "%s", ja->endpoint);
        break;
    case JOB_COMMON_SYSTEM_CHECK:
        /* The system root's own update source, never the applications'. */
        if (!ja || !ja->endpoint || !ja->channel) return -1;
        snprintf(cur.root, sizeof cur.root, "%s", sys_root);
        snprintf(cur.common_package, sizeof cur.common_package, "%s", ja->endpoint);
        snprintf(cur.common_pool, sizeof cur.common_pool, "%s", ja->channel);
        break;
    case JOB_COMMON_UPGRADE_ALL: cur.common_names = upall_names; cur.common_roots = upall_roots; break;
    case JOB_CHECK_RELEASE: case JOB_SU_LOCATE: case JOB_SU_STAGE:
        cur.su = &sujob;
        snprintf(sujob.program, sizeof sujob.program, "%s", self_program);
        snprintf(cur.common_pool, sizeof cur.common_pool, "%s", sys_root);
        cur.run = kind == JOB_CHECK_RELEASE ? pm_su_check : kind == JOB_SU_LOCATE ? pm_su_locate : pm_su_stage;
        break;
    case JOB_TAKEOVER: cur.run = pm_takeover_job; break;
    case JOB_ARCHIVE_DOWNLOAD: case JOB_ARCHIVE_EXTRACT:
        if (!ja || !ja->place || !ja->place[0]) return -1;
        cur.run = archive_job;
        snprintf(cur.common_package, sizeof cur.common_package, "%s", ja->place);
        break;
    case JOB_PRESENT_FETCH: case JOB_PRESENT_GALLERY:
        /* Not the engine's: the catalogue's pictures and dates. */
        cur.run = pm_media_job;
        snprintf(cur.index_url, sizeof cur.index_url, "%s", catalogue_url);
        if (ja && ja->version) snprintf(cur.common_pool, sizeof cur.common_pool, "%s", ja->version);
        break;
    case JOB_SIMILAR:
        /* The engine's request to a project index: the words and the
           index's URL template. No root is opened. */
        if (!ja || !ja->endpoint || !ja->channel || strlen(ja->channel) >= sizeof cur.index_url) return -1;
        cur.run = pm_similar_job;
        snprintf(cur.common_package, sizeof cur.common_package, "%s", ja->endpoint);
        snprintf(cur.index_url, sizeof cur.index_url, "%s", ja->channel);
        break;
    default: break;
    }
    if (kind == JOB_RUN) cur.run = run_job;
    if (legacy_root() && (kind == JOB_VERIFY || kind == JOB_COMMON_SOURCES_REFRESH)) cur.run = legacy_job;
    cur.kind = kind;
    if (apkg_cancel_create(&cur.common_cancel) != APKG_OK) return -1;
    last_phase[0] = 0; last_can_cancel = 0;
    busy(1);
    status(kind == JOB_COMMON_SOURCE_INSTALL || kind == JOB_COMMON_INSTALL || kind == JOB_COMMON_SOURCE_REMOVE
               ? "Preparing the plan..." :
           kind == JOB_COMMON_SOURCES_REFRESH ? "Refreshing software sources..." :
           kind == JOB_COMMON_UPGRADE_ALL ? "Preparing the updates..." :
           kind == JOB_PRESENT_FETCH ? "Downloading pictures and dates..." :
           kind == JOB_PRESENT_GALLERY ? "Downloading the screenshots..." :
           kind == JOB_CHECK_RELEASE ? "Checking for updates..." :
           kind == JOB_SU_LOCATE ? "Checking installation..." :
           kind == JOB_SU_STAGE ? "Downloading the update..." :
           kind == JOB_TAKEOVER ? "Importing applications from arospkg 0.8..." :
           kind == JOB_SIMILAR ? "Searching for similar projects..." :
           kind == JOB_VERIFY ? "Checking the installed files..." :
           kind == JOB_RUN ? "Starting..." :
           kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT ? "Downloading the archive..." :
           kind == JOB_COMMON_SOURCE_ADD ? "Reading the new source..." :
           kind == JOB_COMMON_SOURCE_DISCOVER ? "Reading the repository..." :
           kind == JOB_COMMON_SETUP ? "Setting up apkg..." :
           kind == JOB_COMMON_SYSTEM_CHECK ? "Checking for system updates..." :
           kind == JOB_CHECK_RELEASE ? "Checking for updates..." :
           kind == JOB_COMMON_SELF_UPDATE ? "Checking for updates..." : "Working...");
    if (job_start(&cur) != 0) {
        apkg_cancel_free(cur.common_cancel); cur.common_cancel = NULL;
        busy(0); status("Could not start the operation."); return -1;
    }
    in_flight = 1;
    /* The catalogue's pictures are fetched file by file, and the cancel
       flag is read between them, at any time. */
    if (kind == JOB_PRESENT_FETCH || kind == JOB_PRESENT_GALLERY || kind == JOB_SU_STAGE) {
        last_can_cancel = 1;
        SetAttrs(btn_cancel, MUIA_Disabled, FALSE, TAG_DONE);
    }
    return 0;
}

static rx_job *begin_args(job_kind kind, const job_args *ja, const char *origin);
static void gallery_fetch(const pm_app *a)
{
    job_args ja;
    memset(&ja, 0, sizeof ja);
    ja.id = a->name;
    ja.version = a->source[0] ? a->version : a->installed_version;
    begin_args(JOB_PRESENT_GALLERY, &ja, "page");
}

static void proceed(const char *how);

/* ------------------------------------------------------ similar projects */

/* Whether the window lists an answer: opening it again keeps that. */
static int similar_listed;

static void similar_note(const char *text)
{
    static char note[200];
    snprintf(note, sizeof note, "%s", text);
    SetAttrs(txt_similar, MUIA_Text_Contents, (IPTR)note, TAG_DONE);
}

/* The index is the user's or the distribution's choice, never built in:
   the URL template of APKG_DISCOVER, as apkg discover reads it. 0 when
   there is none that can be used; nothing is sent then. */
static int similar_service(char *out, size_t n)
{
    const char *env = getenv("APKG_DISCOVER");
    out[0] = 0;
    if (!env || !env[0] || strlen(env) >= n) return 0;
    snprintf(out, n, "%s", env);
    return 1;
}

static void similar_unset(void)
{
    lk_begin(LK_SIMILAR);
    lk_add(LK_SIMILAR, "\33bNo project index is set.\33n\n\n", NULL, 0);
    lk_add_plain(LK_SIMILAR,
        "Set the APKG_DISCOVER variable to the address of a project index, with {searchTerms} in place of the search "
        "words (511 characters at most). In a Shell:\n\n"
        "    SetEnv SAVE APKG_DISCOVER \"ADDRESS\"\n\n"
        "The command apkg discover uses the same variable.");
    lk_end(LK_SIMILAR);
    similar_listed = 0;
    similar_note("No project index is set.");
}

/* What the window says before a search. */
static void similar_hint(void)
{
    char service[sizeof cur.index_url], host[80], note[200];
    if (!similar_service(service, sizeof service)) { similar_unset(); return; }
    lk_show1(LK_SIMILAR,
        "Search by name or description. Results may include projects for other systems.\n\n"
        "Results come from an external index and cannot be installed with PkgManager. Each entry links to the "
        "project's page.");
    pm_similar_host(service, host, sizeof host);
    snprintf(note, sizeof note, "The search words are sent to %s.", host[0] ? host : "the project index");
    similar_note(note);
}

/* The answer, or why there is none. `packed` is the worker's text
   (pm_similar.h), read here and freed by the caller. Every text of a row
   came from the index and is shown as the engine reduced it: one line of
   printable ASCII. The row's link is its address, which the engine kept
   only as a web address. */
static unsigned long similar_done(char *packed, int ok, const char *why)
{
    size_t count = 0, more = 0;
    unsigned long shown = 0;
    char *at = NULL, note[200];
    pm_similar_row r;
    lk_begin(LK_SIMILAR);
    if (!ok || !pm_similar_open(packed, &count, &more, &at)) {
        lk_add(LK_SIMILAR, "\33bThe project index did not respond.\33n\n\n", NULL, 0);
        lk_add_plain(LK_SIMILAR, ok ? "its response could not be read" : why);
        lk_end(LK_SIMILAR);
        similar_listed = 0;
        similar_note("Nothing listed.");
        return 0;
    }
    while (pm_similar_next(&at, &r)) {
        char facts[160] = "";
        size_t k = 0;
        if (shown++) lk_add_plain(LK_SIMILAR, "\n\n");
        {
            /* The engine left no control character in it; an address
               written in a name leads to what it shows. */
            char name[160];
            snprintf(name, sizeof name, "\33b%.150s\33n", r.name[0] ? r.name : "(no name)");
            lk_add(LK_SIMILAR, name, NULL, 0);
        }
        if (r.score >= 0) k = (size_t)snprintf(facts, sizeof facts, "   %d%% alike", r.score);
        if (r.platforms[0] && k < sizeof facts) snprintf(facts + k, sizeof facts - k, "   %.120s", r.platforms);
        lk_add_plain(LK_SIMILAR, facts);
        if (r.description[0]) { lk_add_plain(LK_SIMILAR, "\n"); lk_add_plain(LK_SIMILAR, r.description); }
        if (r.url[0]) { lk_add_plain(LK_SIMILAR, "\n"); lk_add_field(LK_SIMILAR, NULL, r.url); }
    }
    if (!shown) lk_add_plain(LK_SIMILAR, "No similar projects found.");
    lk_end(LK_SIMILAR);
    similar_listed = 1;
    if (more) snprintf(note, sizeof note, "%lu project%s listed; the index had %lu more.", shown, shown == 1 ? "" : "s", (unsigned long)more);
    else snprintf(note, sizeof note, "%lu project%s listed.", shown, shown == 1 ? "" : "s");
    similar_note(note);
    return shown;
}

/* Search: the words of the field go to the index, through the worker. */
static void similar_go(const char *origin)
{
    IPTR t = 0;
    char service[sizeof cur.index_url], words[PM_SIMILAR_WORDS + 1], host[80], note[200];
    const char *p;
    size_t n;
    job_args ja;
    GetAttr(MUIA_String_Contents, str_similar, &t);
    p = t ? (const char *)t : "";
    while (*p == ' ') p++;
    snprintf(words, sizeof words, "%s", p);
    for (n = strlen(words); n && words[n - 1] == ' '; n--) words[n - 1] = 0;
    if (!words[0]) { similar_note("Enter a search term."); return; }
    if (!similar_service(service, sizeof service)) { similar_unset(); return; }
    if (busy_now()) { similar_note("Another operation is running. Try again when it has finished."); return; }
    memset(&ja, 0, sizeof ja);
    ja.endpoint = words;
    ja.channel = service;
    begin_args(JOB_SIMILAR, &ja, origin);
    if (!in_flight) { similar_note("The search could not be started."); return; }
    pm_similar_host(service, host, sizeof host);
    snprintf(note, sizeof note, "Asking %s...", host[0] ? host : "the project index");
    similar_note(note);
}

/* The window, with the words given, or else those of the Search field, or
   else the selected application's name; `go` searches at once. Opening the
   window sends nothing. */
static void similar_open(const char *words, int go)
{
    IPTR t = 0;
    pm_app *a = selected();
    if (!words) {
        GetAttr(MUIA_String_Contents, str_search, &t);
        words = t && *(const char *)t ? (const char *)t : a ? a->name : NULL;
    }
    if (words) SetAttrs(str_similar, MUIA_String_Contents, (IPTR)words, TAG_DONE);
    if (!similar_listed && !in_flight) similar_hint();
    SetAttrs(win_similar, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
    SetAttrs(win_similar, MUIA_Window_ActiveObject, (IPTR)str_similar, TAG_DONE);
    if (go) similar_go("start");
}

/* The updates that come from AROS Archives. They are not signed, so none is
 * part of the one confirmation of Update all: in the window each follows
 * with a question of its own, by the queue; a script is told the names. */
static void upall_queue_archives(void)
{
    int i;
    for (i = 0; i < apps.n; i++)
        if (apps.v[i].action == PM_ACT_UPDATE && apps.v[i].archive)
            pm_queue_add(&queue, PM_Q_UPDATE, &apps.v[i], pm_app_title(&apps.v[i]), NULL);
    logline("update all: %d from AROS Archives follow", queue.n);
}
static const char *upall_archives(int alone)
{
    static char text[400];
    size_t k = (size_t)snprintf(text, sizeof text, "%sUnsigned, confirmed separately:", alone ? "" : " ");
    int i;
    for (i = 0; i < apps.n && k < sizeof text; i++)
        if (apps.v[i].action == PM_ACT_UPDATE && apps.v[i].archive)
            k += (size_t)snprintf(text + k, sizeof text - k, " %s", apps.v[i].name);
    return text;
}

/* Update all: the names of the rows with an update. Their plans are made
 * by the worker, shown together once, and carried out name by name
 * (common_worker.c). System updates are not among them: they wait for a
 * restart, and the plan shown says so. */
static int upgrade_all_gate(rx_job *j)
{
    size_t nk = 0, cap = 1;
    int i;
    for (i = 0; i < apps.n; i++) if (apps.v[i].action == PM_ACT_UPDATE && !apps.v[i].archive) cap += strlen(apps.v[i].name) + 1;
    if (!apps.updates) {
        const char *why = apps.archive_updates ? upall_archives(1) : apps.restarts ? "No application updates. System updates require a newer AROS ISO."
                                        : "All applications are up to date.";
        finish(j, RXJ_DONE, "", why);
        status(why);
        if (apps.restarts && !apps.archive_updates && !auto_yes && strcmp(j->origin, "arexx"))
            MUI_Request(app, win, 0, (STRPTR)"Update all", (STRPTR)"*_OK",
                        (STRPTR)"All applications are up to date.\n\n%s",
                        (IPTR)system_update_words());
        return 1;
    }
    free(upall_names); free(upall_roots);
    upall_roots = calloc((size_t)apps.updates, sizeof *upall_roots);
    if (!(upall_names = malloc(cap)) || !upall_roots) { finish(j, RXJ_FAILED, "NOMEM", "Not enough memory."); return 1; }
    upall_names[0] = 0;
    upall_count = 0;
    for (i = 0; i < apps.n; i++)
        if (apps.v[i].action == PM_ACT_UPDATE && !apps.v[i].archive) {
            nk += (size_t)snprintf(upall_names + nk, cap - nk, "%s\n", apps.v[i].name);
            upall_roots[upall_count] = where_is(&apps.v[i]);
            upall_count++;
        }
    return 0;
}

/* What a script asked for and the rows already answer, with the code
 * arospkg 0.8 gave: the job ends here and nothing is started. */
static int script_gate(rx_job *j, job_kind kind)
{
    const pm_app *a = app_named(j->package);
    const char *code = NULL;
    char why[400];
    if (!a || kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT) return 0;
    if (!strcmp(a->state, "away")) {
        code = "NOTALLOWED";
        snprintf(why, sizeof why, "%s is installed in %.200s, which is not available.", pm_app_title(a), where_is(a));
    } else if (kind == JOB_COMMON_SOURCE_INSTALL && a->installed) {
        code = "EXISTS";
        snprintf(why, sizeof why, "%s is already installed (version %s).", pm_app_title(a), a->installed_version);
    } else if (kind == JOB_COMMON_SOURCE_INSTALL && !strcmp(a->state, "included")) {
        code = "EXISTS";
        snprintf(why, sizeof why, "%s", pm_state_text(a->state));
    } else if (kind != JOB_COMMON_SOURCE_INSTALL && !a->installed) {
        code = "NOTFOUND";
        snprintf(why, sizeof why, "%s is not installed.", pm_app_title(a));
    } else if (kind == JOB_UPGRADE && a->action != PM_ACT_UPDATE) {
        code = "NOTALLOWED";
        snprintf(why, sizeof why, "%s", pm_state_text(a->state)[0] ? pm_state_text(a->state) : "No newer version is available.");
    }
    if (!code) return 0;
    finish(j, RXJ_FAILED, code, why);
    status(why);
    return 1;
}

/* An install or a removal a script asked for runs unattended, as in arospkg
 * 0.8, when it changes that package alone. What it brings along or takes
 * away is the user's to accept, and so is every update and rollback. */
static int script_unattended(void)
{
    int i, changed = 0, own = 0;
    /* An archive nobody signed is the user's to accept, every time. */
    if (cur.common_archive) return 0;
    /* So is a release its author does not call Stable. */
    if (cur.common_maturity) return 0;
    /* Asked for while another operation ran: that press was the answer, for
       just this package in the version the row showed. */
    if (origin_is("queue")) return confirm_readable && !confirm_blocked && pm_queue_plan_is(&queued_now, &plan_shown);
    if (!active || strcmp(active->origin, "arexx") || !confirm_readable || confirm_blocked || plan_shown.overflow
        || plan_shown.req_missing) return 0;
    if (!(cur.kind == JOB_COMMON_SOURCE_INSTALL && !was_installed && !strcmp(active->op, "install"))
        && !(cur.kind == JOB_COMMON_INSTALL && cur.common_action == APKG_CLIENT_REMOVE)) return 0;
    for (i = 0; i < plan_shown.n; i++)
        if (plan_shown.v[i].changed) { changed++; own += !strcmp(plan_shown.v[i].name, cur.id); }
    return changed == 1 && own == 1;
}

/* A change to applications that arospkg 0.8 manages: a script is told, the
 * user in the window is asked. Neither imports by itself. */
static int takeover_offer(int at_start);
static int legacy_gate(rx_job *j, job_kind kind)
{
    const char *why = "These applications are managed by arospkg 0.8. Import them first with Settings > Set up AROS "
                      "Packages.";
    if (!legacy_root()) return 0;
    if (kind != JOB_COMMON_SOURCE_INSTALL && kind != JOB_REMOVE && kind != JOB_UPGRADE && kind != JOB_ROLLBACK && kind != JOB_COMMON_UPGRADE_ALL
        && kind != JOB_COMMON_SOURCE_ADD && kind != JOB_COMMON_SOURCE_REMOVE) return 0;
    finish(j, RXJ_FAILED, "NOTALLOWED", why);
    status(why);
    if (strcmp(j->origin, "arexx")) takeover_offer(0);
    return 1;
}

/* Every operation starts here, from a button or from a script. */
static rx_job *begin_args(job_kind kind, const job_args *ja, const char *origin)
{
    rx_job *j;
    if (busy_now()) return NULL;
    j = &jobs[(next_job - 1) % MAXJOBS];
    memset(j, 0, sizeof *j);
    j->id = next_job++;
    snprintf(j->op, sizeof j->op, "%s", opname(kind));
    snprintf(j->package, sizeof j->package, "%s", ja && ja->id ? ja->id : "");
    snprintf(j->origin, sizeof j->origin, "%s", origin);
    j->state = RXJ_RUNNING;
    active = j;
    logline("job %ld %s %s from %s", j->id, j->op, j->package[0] ? j->package : "-", origin);
    if (legacy_gate(j, kind)) return j;
    if (kind == JOB_COMMON_UPGRADE_ALL && upgrade_all_gate(j)) return j;
    if (!strcmp(origin, "arexx") && script_gate(j, kind)) return j;
    if (start(kind, ja) != 0) finish(j, RXJ_FAILED, "CANNOTSTART", "Could not start the operation.");
    return j;
}

static int origin_is(const char *origin) { return active && !strcmp(active->origin, origin); }
static rx_job *begin(job_kind kind, const char *pkg, const char *origin);
/* A press on Install, Update or Remove: now, or after what runs. */
static void ask_for(pm_qkind kind, const pm_app *a, const char *place)
{
    static char line[600];
    char list[300];
    const char *shown = pm_app_title(a);
    int rc;
    if (!busy_now()) {
        job_args ja;
        memset(&ja, 0, sizeof ja);
        ja.id = a->name; ja.place = place;
        begin_args(kind == PM_Q_INSTALL ? JOB_COMMON_SOURCE_INSTALL : kind == PM_Q_UPDATE ? JOB_UPGRADE : JOB_REMOVE, &ja, "window");
        if (busy_now()) relist_keep("began");
        return;
    }
    if (!may_queue() || !strcmp(a->name, cur.id)) return;
    /* Pictures are not worth waiting for: they come again later. */
    if (cur.kind == JOB_PRESENT_FETCH || cur.kind == JOB_PRESENT_GALLERY) { cur.cancel = 1; apkg_cancel_request(cur.common_cancel); }
    if (kind == PM_Q_REMOVE && !auto_yes) {
        /* It is removed later without another question, so ask now. The
           rows may be made again while the requester is open. */
        pm_app was = *a;
        static char name[200];
        snprintf(name, sizeof name, "%.190s", shown);
        if (MUI_Request(app, win, 0, (STRPTR)"Remove", (STRPTR)"_Remove|_Cancel",
                        (STRPTR)"Remove %s after the current operation?", (IPTR)name) != 1) return;
        rc = pm_queue_add(&queue, kind, &was, name, place);
    } else rc = pm_queue_add(&queue, kind, a, shown, place);
    pm_queue_text(&queue, list, sizeof list);
    if (rc < 0) snprintf(line, sizeof line, "Could not add to the queue: %s", queue.n == PM_QUEUE_MAX ? "the queue is full." : "it is no longer available.");
    else snprintf(line, sizeof line, "Waiting: %s.", list);
    logline("queue: %d %s rc=%d waiting=%d", (int)kind, queue.n ? queue.v[queue.n - 1].name : "-", rc, queue.n);
    relist_keep("queue");
    status(line);
}
/* Package > the Testing or Experimental release: the user's own choice, asked
   about once more by the plan. */
static void take_preview(void)
{
    const pm_app *a = selected();
    job_args ja;
    if (!a || !can.preview || busy_now()) return;
    memset(&ja, 0, sizeof ja);
    ja.id = a->name;
    ja.maturity = pm_maturity_level(a->preview_maturity);
    begin_args(JOB_COMMON_SOURCE_INSTALL, &ja, "window");
}
static void unqueue(const pm_app *a)
{
    char list[300], line[400];
    if (!a || !pm_queue_drop(&queue, a->name)) return;
    pm_queue_text(&queue, list, sizeof list);
    snprintf(line, sizeof line, "Removed %s from the queue.%s%s", pm_app_title(a), queue.n ? " Waiting: " : "", list);
    logline("queue: %s taken back, waiting=%d", a->name, queue.n);
    relist_keep("queue");
    status(line);
}
/* The window is idle: the next wish, read against the rows as they are
 * now; after the last one, what became of them all. */
static void queue_step(void)
{
    static char text[1200];
    if (busy_now() || quit_pending || su_handed_off || (!queue.n && !queue.done && !queue.failed && !queue.skipped)) return;
    while (pm_queue_next(&queue, &apps, &queued_now)) {
        job_args ja;
        memset(&ja, 0, sizeof ja);
        ja.id = queued_now.name;
        ja.place = queued_now.place[0] ? queued_now.place : NULL;
        begin_args(queued_now.kind == PM_Q_INSTALL ? JOB_COMMON_SOURCE_INSTALL : queued_now.kind == PM_Q_UPDATE ? JOB_UPGRADE : JOB_REMOVE,
                   &ja, "queue");
        if (busy_now()) { relist_keep("began"); return; }
        pm_queue_ended(&queue, &queued_now, 0, "it could not be started");
    }
    progress_row(0);
    pm_queue_result(&queue, text, sizeof text);
    logline("queue: empty, %s", text);
    {
        char line[200];
        int more = queue.done + queue.failed + queue.skipped > 1 || queue.failed || queue.skipped;
        snprintf(line, sizeof line, "Queue finished: %s.", text);
        if (more) status(line);
    }
    snprintf(text, sizeof text, "%s", queue.trouble);
    memset(&queue, 0, sizeof queue);
    if (text[0] && !auto_yes) {
        static char broken[1300];
        wrap_text(text, 72, broken, sizeof broken);
        MUI_Request(app, win, 0, (STRPTR)"PkgManager", (STRPTR)"*_OK", (STRPTR)"\33bSome queued operations were not completed\33n\n\n%s", (IPTR)broken);
    }
}

static rx_job *begin(job_kind kind, const char *pkg, const char *origin)
{
    job_args ja;
    memset(&ja, 0, sizeof ja);
    ja.id = pkg;
    return begin_args(kind, &ja, origin);
}

/* The plan is in a window of its own, not a requester, so the ARexx port
 * is served while the user reads. */
static void confirm_close(void)
{
    SetAttrs(win_confirm, MUIA_Window_Open, FALSE, TAG_DONE);
    confirming = 0;
}

static const char *installed_version_of(void *user, const char *name)
{
    const pm_app *a = app_named(name);
    (void)user;
    return a && a->installed ? a->installed_version : NULL;
}

static const char *source_with_channel(void *user, const char *id)
{
    int i;
    (void)user;
    for (i = 0; i < srcs.n; i++) if (!strcmp(srcs.v[i].channel, id)) return srcs.v[i].name;
    return NULL;
}

/* The plan as the user reads it, from the engine's text (pm_plan.c); the
 * engine's text itself stays behind "Technical details". A plan that cannot
 * be read here is shown as the engine wrote it. */
static const char *title_of(const char *name)
{
    const pm_app *a = app_named(name);
    return a ? pm_app_title(a) : name;
}

/* What the button that accepts the plan does, on the button. */
static const char *confirm_word(void)
{
    const pm_app *a = app_named(cur.id);
    switch (cur.kind) {
    case JOB_COMMON_UPGRADE_ALL: return "Update all";
    case JOB_COMMON_SELF_UPDATE: return "Update";
    case JOB_COMMON_INSTALL: return cur.common_action == APKG_CLIENT_REMOVE ? "Remove" : "Roll back";
    case JOB_COMMON_SOURCE_INSTALL: return a && a->installed ? "Update" : "Install";
    case JOB_COMMON_SOURCE_REMOVE: return "Remove source";
    case JOB_COMMON_SOURCE_ADD: return "Add source";
    default: return "Proceed";
    }
}

static void confirm_build(void)
{
    static char title[300];
    pm_plan_ctx c;
    int ok, i;
    size_t cap = 24000, k;
    const pm_app *a = app_named(cur.id);
    free(confirm_readable); confirm_readable = NULL;
    confirm_tech = 0;
    confirm_blocked = 0;
    ok = cur.kind == JOB_COMMON_UPGRADE_ALL ? pm_plan_parse_all(common_preview_text, &plan_shown, NULL) == 0
                                           : pm_plan_parse(common_preview_text, &plan_shown) == 0;
    if (!ok || !(confirm_readable = malloc(cap))) { confirm_tech = 1; return; }
    confirm_blocked = plan_shown.system;
    if (cur.kind == JOB_COMMON_UPGRADE_ALL) snprintf(title, sizeof title, "Update all");
    else if (cur.kind == JOB_COMMON_SELF_UPDATE) snprintf(title, sizeof title, "Update apkg");
    else if (cur.kind == JOB_COMMON_INSTALL)
        snprintf(title, sizeof title, "%s %s", cur.common_action == APKG_CLIENT_REMOVE ? "Remove" : "Roll back", title_of(cur.id));
    else snprintf(title, sizeof title, "%s %s", a && a->installed ? "Update" : "Install", title_of(cur.id));
    memset(&c, 0, sizeof c);
    c.installed_version = installed_version_of;
    c.channel_source = source_with_channel;
    c.requested = cur.kind == JOB_COMMON_UPGRADE_ALL ? NULL : cur.common_archive && !strncmp(cur.id, "archives/", 9) ? cur.id + 9 : cur.id;
    c.title = title;
    if (cur.kind == JOB_COMMON_SOURCE_INSTALL && a && !a->installed) c.location = cur.root;
    if (cur.common_maturity) c.release = cur.common_maturity == 2 ? "Experimental" : "Testing";
    else if (a && cur.kind == JOB_COMMON_SOURCE_INSTALL && pm_maturity_level(a->maturity)) c.release = pm_maturity_word(a->maturity);
    k = pm_plan_format(&plan_shown, &c, confirm_readable, cap);
    /* Update all: what is asked about next, and what waits for a restart,
       said where the list is. */
    if (cur.kind == JOB_COMMON_UPGRADE_ALL && apps.archive_updates && k < cap) {
        k += (size_t)snprintf(confirm_readable + k, cap - k, "\n\33bFrom AROS Archives, each confirmed separately\33n\n");
        for (i = 0; i < apps.n && k < cap; i++)
            if (apps.v[i].action == PM_ACT_UPDATE && apps.v[i].archive)
                k += (size_t)snprintf(confirm_readable + k, cap - k, "  %s %s -> %s\n",
                                      pm_app_title(&apps.v[i]), apps.v[i].installed_version, apps.v[i].version);
    }
    if (cur.kind == JOB_COMMON_UPGRADE_ALL && apps.restarts && k < cap) {
        k += (size_t)snprintf(confirm_readable + k, cap - k, "\n\33bSystem updates, not included\33n\n");
        for (i = 0; i < apps.n && k < cap; i++)
            if (apps.v[i].action == PM_ACT_RESTART)
                k += (size_t)snprintf(confirm_readable + k, cap - k, "  %s %s -> %s: requires a newer AROS ISO\n",
                                      apps.v[i].name, apps.v[i].installed_version, apps.v[i].version);
    }
}

static void confirm_show(void)
{
    int tech = confirm_tech || !confirm_readable;
    lk_show1(LK_CONFIRM, tech ? (common_preview_text ? common_preview_text : "") : confirm_readable);
    SetAttrs(btn_tech, MUIA_Text_Contents, (IPTR)(tech ? "Summary" : "Technical details"),
             MUIA_Disabled, !confirm_readable, TAG_DONE);
    SetAttrs(btn_proceed, MUIA_Text_Contents, (IPTR)confirm_word(), MUIA_Disabled, confirm_blocked, TAG_DONE);
}

static void su_proceed(void);
/* After a no or a cancel. The answer about C:apkg is kept once given. */
static int su_recorded;
static const char *su_unchanged(void)
{
    return su_recorded ? "Update cancelled. Your choice about C:apkg was saved."
                       : "Update cancelled.";
}

static void su_decline(const char *how);

static void proceed(const char *how)
{
    rx_job *j = active;
    if (!confirming) return;
    if (su_confirming) { su_proceed(); return; }
    if (confirm_blocked) { logline("proceed refused: the plan changes the running system"); return; }
    logline("%s %s %s", j ? j->op : "-", j ? j->package : "-", how);
    if (common_waiting) {
        confirm_close();
        common_waiting = 0;
        rx_common_confirmation(j, 1);
        last_can_cancel = 0;
        SetAttrs(btn_cancel, MUIA_Disabled, TRUE, TAG_DONE);
        status("Applying changes...");
        cur.common_decision = 1;
        return;
    }
}

static void decline(const char *how)
{
    rx_job *j = active;
    if (!confirming) return;
    if (su_confirming) { su_decline(how); return; }
    logline("%s %s %s", j ? j->op : "-", j ? j->package : "-", how);
    confirm_close();
    if (common_waiting) {
        /* The worker ends the job; its PM_DONE says it was declined. */
        common_waiting = 0;
        rx_common_confirmation(j, -1);
        cur.common_decision = -1;
        status("Cancelled.");
        return;
    }
    if (j) finish(j, RXJ_DECLINED, "", "nothing changed");
    busy(0);
    status("Cancelled.");
}

/* ------------------------------------------------------ updating arospkg */

static void about_text(const char *raw)
{
    lk_begin(LK_RELEASE);
    lk_add(LK_RELEASE, raw, NULL, 0);
    lk_end(LK_RELEASE);
}

/* The line under the list, and the same or more in About. */
static void su_say(const char *line, const char *about)
{
    about_text(about ? about : line);
    status(line);
    logline("self-update: %s", line);
}

static void su_show_failure(const char *why)
{
    static char text[1200];
    snprintf(text, sizeof text, "The update was not installed.\n%s", why);
    su_say("The update was not installed.", text);
    if (!auto_yes)
        MUI_Request(app, win, 0, (STRPTR)"Update PkgManager and apkg", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)text);
}

static void su_leave(const su_stage *st)
{
    char why[1000];
    if (pm_su_hand_off(&self, &sujob, st, why, sizeof why) == 0) { su_handed_off = 1; return; }
    if (st->dir[0]) u_deltree(st->dir);
    su_show_failure(why);
}

static void su_proceed(void)
{
    confirm_close();
    su_confirming = 0;
    logline("self-update: confirmed");
    su_leave(&sujob.st);
    busy(0);
}

static void su_decline(const char *how)
{
    confirm_close();
    su_confirming = 0;
    u_deltree(sujob.stage_dir);
    logline("self-update: %s", how);
    su_say(su_unchanged(), NULL);
    busy(0);
}

/* "Update PkgManager and apkg", pressed in About. */
static void su_begin(void)
{
    char run[SU_MAXCAND][PKG_MAXPATH];
    int un = 0, n, i, mine = 0;
    if (busy_now()) return;
    n = su_running_pkgmanagers(run, SU_MAXCAND, &un);
    for (i = 0; i < n; i++) if (!strcasecmp(run[i], self.drawer)) mine++;
    if (mine > 1 || un) { su_say("Close the other PkgManager windows first.", NULL); return; }
    if (su_journal_pending()) { su_say("An earlier update was interrupted. Restart PkgManager to repair it.", NULL); return; }
    memset(&sujob.in, 0, sizeof sujob.in);
    memset(&sujob.st, 0, sizeof sujob.st);
    sujob.stage_dir[0] = 0;
    su_recorded = 0;
    begin(JOB_SU_LOCATE, NULL, "window");
}

/* JOB_SU_LOCATE and JOB_SU_STAGE ended; returns with the next one begun, or
 * with the window idle again. */
static void su_done(job_kind kind, int code, const char *why)
{
    static char line[900];
    su_install *in = &sujob.in;
    if (code != APKG_OK) {
        if (kind == JOB_SU_STAGE && sujob.stage_dir[0]) u_deltree(sujob.stage_dir);
        busy(0);
        if (code == APKG_CANCELLED) su_say(su_unchanged(), NULL);
        else su_show_failure(why);
        return;
    }
    if (kind == JOB_SU_LOCATE) {
        if (sujob.where.kind != SU_WHERE_HOME) {
            busy(0);
            su_show_failure("This PkgManager cannot update itself: its drawer has no apkg, BUILD.txt or package record.");
            return;
        }
        if (sujob.c_path[0]) {
            /* C: is where a copy of apkg usually is; whether it is this
               installation's is the user's to say, once. */
            LONG a;
            pkg_err e;
            memset(&e, 0, sizeof e);
            a = auto_yes ? 1 : MUI_Request(app, win_about, 0, (STRPTR)"Update PkgManager and apkg",
                                           (STRPTR)"_Include|_Skip|_Cancel",
                                           (STRPTR)"Additional apkg installation\n\n"
                                                   "C:apkg (%s)\n\n"
                                                   "Include this copy in current and future updates?",
                                           (IPTR)sujob.c_version);
            if (a == 0) { busy(0); su_say("Update cancelled.", NULL); return; }
            if (su_record(sujob.c_path, a == 1 ? in->drawer : "", &e) != PKG_OK) {
                snprintf(line, sizeof line, "%s (%s)", e.summary, e.subject);
                busy(0); su_show_failure(line); return;
            }
            if (a == 1 && su_add_copy(in, sujob.c_path) != 0) {
                snprintf(line, sizeof line, "Cannot read %s.", sujob.c_path);
                busy(0); su_show_failure(line); return;
            }
            su_recorded = 1;
            logline("self-update: %s recorded as %s", sujob.c_path, a == 1 ? "part of this installation" : "on its own");
        }
        snprintf(sujob.stage_dir, sizeof sujob.stage_dir, "%sarospkg-update-%s", u_exists("T:") ? "T:" : "RAM:", self.nonce);
        about_text("Downloading the update...\n"
                   "To stop, choose Cancel in the main window.");
        if (!begin(JOB_SU_STAGE, NULL, "window")) busy(0);
        return;
    }
    if (!sujob.st.nreplace && !sujob.st.managed) {
        u_deltree(sujob.stage_dir);
        busy(0);
        su_say("PkgManager and apkg are up to date.", NULL);
        return;
    }
    {
        static char text[2400];
        pm_su_plan_text(&sujob, PM_VERSION, text, sizeof text);
        logline("self-update: plan to %s, %d file(s)%s, waits for confirmation", sujob.st.version,
                sujob.st.nreplace, sujob.st.managed ? " and the package" : "");
        su_confirming = confirming = 1;
        status("");
        if (auto_yes) { su_proceed(); return; }
        SetAttrs(btn_proceed, MUIA_Text_Contents, (IPTR)"Update", MUIA_Disabled, FALSE, TAG_DONE);
        SetAttrs(btn_tech, MUIA_Disabled, TRUE, TAG_DONE);
        SetAttrs(win_confirm, MUIA_Window_Open, TRUE, TAG_DONE);
        lk_show1(LK_CONFIRM, text);
        SetAttrs(win_confirm, MUIA_Window_ActiveObject, (IPTR)btn_proceed, TAG_DONE);
    }
}

/* The applications of arospkg 0.8 in this drawer: managed from here on,
 * where they are. Only when the user says so, also after an update from
 * 0.8, which says nothing about an import. */
static int takeover_offer(int at_start)
{
    char done[sizeof start_note + 4];
    if (busy_now() || !pm_takeover_due(root, apps_state)) return 0;
    /* Said "Not now" before, here or in a Shell: no question at the start. */
    if (at_start && apkg_client_import_postponed(root)) return 1;
    snprintf(done, sizeof done, "%s%s", start_note, start_note[0] ? "\n\n" : "");
    start_note[0] = 0;
    if (MUI_Request(app, win, 0, (STRPTR)"Import applications", (STRPTR)"_Import|_Not now",
                    (STRPTR)"%sImport applications from arospkg 0.8?\n\n"
                            "Applications, settings and icons will remain in\n%s.\n\n"
                            "After import, arospkg 0.8 can no longer manage\nthese applications.", (IPTR)done, (IPTR)root) != 1) {
        apkg_client_import_postpone(root, 1, NULL);
        status("Not imported. To import later, choose Settings > Set up AROS Packages.");
        return 1;
    }
    begin(JOB_TAKEOVER, NULL, "start");
    return 1;
}

/* At the start: what the last update did, or an update left unfinished. */
static void su_at_start(void)
{
    su_result r;
    if (su_result_take(&r)) {
        logline("self-update result: ok=%d changed=%d %s -> %s: %s | %s", r.ok, r.changed, r.from, r.to, r.summary, r.detail);
        /* Started from its icon it gets no argument that says so. */
        if (r.ok && r.changed) after_update = 1;
        if (r.ok && r.changed && r.to[0])
            snprintf(start_note, sizeof start_note, "Updated apkg and PkgManager to %s.", r.to);
        else snprintf(start_note, sizeof start_note, "%s\n%s", r.summary, r.detail);
        status(start_note);
        about_text(start_note);
        /* When the question about the import follows, it says this too. */
        if (!auto_yes && !(r.ok && pm_takeover_due(root, apps_state) && !apkg_client_import_postponed(root))) {
            MUI_Request(app, win, 0, (STRPTR)"PkgManager", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)start_note);
            start_note[0] = 0;
        }
    }
    if (su_journal_pending()) {
        /* Not repaired by itself under --yes: a repair that cannot succeed
           would start this window again, and again. */
        LONG a = auto_yes ? 0 : MUI_Request(app, win, 0, (STRPTR)"PkgManager", (STRPTR)"_Repair now|_Later",
                                            (STRPTR)"An update of apkg and PkgManager was interrupted.\n\n"
                                                    "PkgManager will restart to finish or undo it.", NULL);
        logline("self-update: unfinished update found; %s", a ? "repair" : "later");
        if (a) {
            static su_stage none;
            memset(&none, 0, sizeof none);
            memset(&sujob.in, 0, sizeof sujob.in);
            snprintf(sujob.in.drawer, sizeof sujob.in.drawer, "%s", self.drawer);
            snprintf(none.dir, sizeof none.dir, "%sarospkg-repair-%s", u_exists("T:") ? "T:" : "RAM:", self.nonce);
            if (u_mkdir(none.dir) == 0) su_leave(&none);
        } else status("An earlier update was interrupted. Restart PkgManager to repair it.");
        return;
    }
    {
        /* The self-update of arospkg 0.8 replaced a file of the system: it can
           be put back, when all of it is proved (apkg self-update --repair). */
        static char said[1200], wide[1500];
        int doubt = 0, hits = su_system_copies(0, said, sizeof said, &doubt);
        if (hits || doubt) logline("system copies: %d to put back, %d in doubt: %s", hits, doubt, said);
        if (!hits || auto_yes) return;
        wrap_text(said, 72, wide, sizeof wide);
        if (MUI_Request(app, win, 0, (STRPTR)"Repair the system's apkg", (STRPTR)"_Restore|_Not now",
                        (STRPTR)"%s\nThe system's own file can be restored from the copy saved by that update.\n"
                                "Until then, the system reports a changed file and its next update may stop.", (IPTR)wide) != 1) return;
        hits = su_system_copies(1, said, sizeof said, &doubt);
        logline("system copies put back: %d, %d in doubt: %s", hits, doubt, said);
        wrap_text(said[0] ? said : "No files to restore.", 72, wide, sizeof wide);
        MUI_Request(app, win, 0, (STRPTR)"Repair the system's apkg", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)wide);
    }
}

/* ------------------------------------------------------- preferences */

static APTR src_on, src_off;
static time_t box_clicked;     /* the last click on a source's box */
static Object *src_onobj, *src_offobj;
static char sys_line[1200];

AROS_UFH3S(void, src_display_func,
    AROS_UFHA(struct Hook *, hook,  A0),
    AROS_UFHA(char **,       array, A2),
    AROS_UFHA(pm_source *,   s,     A1))
{
    AROS_USERFUNC_INIT
    (void)hook;
    if (!s) {
        array[0] = (char *)"\33bOn"; array[1] = (char *)"\33bName";
        array[2] = (char *)"\33bCatalogue"; array[3] = (char *)"\33bAddress";
    } else {
        static char mark[24], fresh[96];
        if (s->enabled && src_on) snprintf(mark, sizeof mark, "\33O[%08lx]", (unsigned long)(IPTR)src_on);
        else if (!s->enabled && src_off) snprintf(mark, sizeof mark, "\33O[%08lx]", (unsigned long)(IPTR)src_off);
        else snprintf(mark, sizeof mark, "%s", s->enabled ? "[x]" : "[ ]");
        pm_source_freshness(s, now_utc(), fresh, sizeof fresh);
        array[0] = mark;
        array[1] = s->name;
        array[2] = fresh;
        array[3] = s->endpoint;
    }
    AROS_USERFUNC_EXIT
}
static struct Hook src_display_hook;

static pm_source *src_selected(void)
{
    IPTR act = (IPTR)MUIV_List_Active_Off; pm_source *s = NULL;
    GetAttr(MUIA_List_Active, lst_src, &act);
    if ((LONG)act == MUIV_List_Active_Off) return NULL;
    DoMethod(lst_src, MUIM_List_GetEntry, act, (IPTR)&s);
    return s;
}

static void src_show(void)
{
    static char text[1200];
    pm_source *s = src_selected();
    int off = busy_now();
    if (s == &arch_src) {
        snprintf(text, sizeof text, "\33b%s\33n (%s)\n"
                                    "address %s\n"
                                    "catalogue: %s\n"
                                    "Archives are not signed. Each installation is confirmed separately.", s->name, s->enabled ? "enabled" : "disabled",
                 s->endpoint, s->has_index ? "kept" : "none");
        lk_show1(LK_PREFS, text);
    } else if (!s) lk_show1(LK_PREFS, srcs.n ? "Select a source." : "No software sources configured.");
    else {
        snprintf(text, sizeof text, "\33b%s\33n (%s)\naddress %s\nchannel %s\nindex: %s%s%s%s%s",
                 s->name, s->enabled ? "enabled" : "disabled", s->endpoint, s->channel,
                 s->has_index ? "kept" : "none", s->published[0] ? ", published " : "", s->published,
                 s->sequence[0] ? ", sequence " : "", s->sequence);
        lk_show1(LK_PREFS, text);
    }
    SetAttrs(btn_src_remove,  MUIA_Disabled, off || !s || s == &arch_src, TAG_DONE);
    SetAttrs(btn_src_toggle,  MUIA_Disabled, off || !s, TAG_DONE);
    SetAttrs(btn_src_refresh, MUIA_Disabled, off || !s || !s->enabled, TAG_DONE);
    SetAttrs(btn_src_add,     MUIA_Disabled, off, TAG_DONE);
}

/* Where the update source is described in words: its name, else the host
   of its address. */
static void source_words(char *out, size_t n)
{
    const char *h;
    if (sys_src.name[0] && strcmp(sys_src.name, "-")) { snprintf(out, n, "%s", sys_src.name); return; }
    h = strstr(sys_src.endpoint, "://");
    snprintf(out, n, "%s", h ? h + 3 : sys_src.endpoint);
}

/* The volume of the managed system by the name on the disk, which it keeps
   when the computer is started from an ISO; DH0: and the like may be another
   disk there. Not given when two mounted volumes share the name, or when a
   Shell could not take it as one plain word. */
static int system_volume(char *out, size_t n)
{
    char name[PKG_MAXPATH], *c;
    struct DosList *d;
    int same = 0;
    BPTR l = Lock((CONST_STRPTR)sys_root, SHARED_LOCK);
    if (!l) return 0;
    if (!NameFromLock(l, (STRPTR)name, sizeof name)) name[0] = 0;
    UnLock(l);
    if (!(c = strchr(name, ':')) || c[1] || c == name) return 0;
    *c = 0;
    if (strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") != strlen(name)) return 0;
    d = LockDosList(LDF_VOLUMES | LDF_READ);
    while ((d = NextDosEntry(d, LDF_VOLUMES))) {
        LONG k = d->dol_Name ? (LONG)AROS_BSTR_strlen(d->dol_Name) : 0;
        if (k == (LONG)strlen(name) && !strncasecmp((const char *)AROS_BSTR_ADDR(d->dol_Name), name, (size_t)k)) same++;
    }
    UnLockDosList(LDF_VOLUMES | LDF_READ);
    if (same != 1) return 0;
    snprintf(out, n, "%s:", name);
    return 1;
}

/* How a system update is installed. */
static const char *system_update_words(void)
{
    static char text[400];
    char volume[PKG_MAXPATH];
    if (system_volume(volume, sizeof volume))
        snprintf(text, sizeof text, "System update requires a newer AROS ISO.\n\nBoot from the ISO and run:\n\n"
                 "Execute S:apkg-update-system %s", volume);
    else
        snprintf(text, sizeof text, "System update requires a newer AROS ISO.\n\nBoot from the ISO and run:\n\n"
                 "Execute S:apkg-update-system DH0:\n\nReplace DH0: with the volume this system is installed on.");
    return text;
}

/* The records of the system root name a system package: AROS itself is
   managed there, and not only applications that somebody put into SYS:. */
static int sys_package_known(void)
{
    pm_common_installed *in = NULL;
    size_t i;
    int found = 0;
    if (strcmp(sys_state, "ready") || pm_common_installed_read(sys_root, NULL, &in, NULL) != APKG_OK || !in) return 0;
    for (i = 0; i < in->count && !found; i++) {
        static const char kind[] = "\"kind\":\"system\"";
        const char *r = (const char *)in->rows[i].view.record.data, *end = r + in->rows[i].view.record.size;
        for (; r && r + sizeof kind - 1 <= end && !found; r++) found = !memcmp(r, kind, sizeof kind - 1);
    }
    FreeVec(in);
    return found;
}

static pm_system_state sys_facts(pm_system_facts *f)
{
    static char from[160], volume[PKG_MAXPATH];
    BPTR l = Lock((CONST_STRPTR)sys_root, SHARED_LOCK);
    char *c;
    memset(f, 0, sizeof *f);
    volume[0] = from[0] = 0;
    if (l) {
        if (!NameFromLock(l, (STRPTR)volume, sizeof volume) || !(c = strchr(volume, ':')) || c[1]) volume[0] = 0;
        else *c = 0;
        UnLock(l);
    }
    if (sys_src.set) source_words(from, sizeof from);
    f->root_state = sys_state; f->diagnostic = sys_diag;
    f->has_system_package = sys_package_known();
    f->cpu = pkg_arch(); f->abi = pkg_abi();
    /* The kernel that runs is this system's only when SYS: is. */
    f->exec = !strcasecmp(sys_root, "SYS:") ? (const char *)SysBase->LibNode.lib_IdString : NULL;
    f->root = sys_root; f->volume = volume;
    f->distribution = rel.distribution; f->version = rel.version;
    f->build = !rel.read ? "" : rel.snapshot[0] && strncmp(rel.snapshot, "not recorded", 12) ? rel.snapshot : rel.commit;
    f->source = from; f->how = system_update_words();
    f->check = sys_check; f->check_failed = sys_check_failed;
    return pm_system_state_of(f);
}

static void sys_show(void)
{
    pm_system_facts f;
    pm_system_state st = sys_facts(&f);
    int source = st == PM_SYS_READY || st == PM_SYS_UNREACHABLE;
    pm_system_text(&f, sys_line, sizeof sys_line);
    SetAttrs(txt_sys, MUIA_Text_Contents, (IPTR)sys_line, TAG_DONE);
    SetAttrs(btn_sys_check, MUIA_ShowMe, source, MUIA_Disabled, busy_now(), TAG_DONE);
    SetAttrs(btn_sys_details, MUIA_ShowMe, source || st == PM_SYS_NO_SOURCE, TAG_DONE);
}

/* Preferences > Downloads: the archives kept for the drawer and the limit
   that is the user's, as in `apkg cache`. */
static const unsigned dl_mib[] = { 0, 32, 64, 128, 256, 512, 1024 };
static const char *const dl_names[] = { "Keep none", "32 MB", "64 MB", "128 MB", "256 MB", "512 MB", "1 GB", NULL };
static void dl_show(void)
{
    static char text[400];
    uint64_t files = 0, bytes = 0, limit = 0;
    apkg_error *err = NULL;
    size_t i = 0;
    if (apkg_client_downloads(root, &files, &bytes, &limit, &err) != APKG_OK) {
        apkg_error_free(err);
        SetAttrs(txt_dl, MUIA_Text_Contents, (IPTR)"The downloaded archives cannot be read now.", TAG_DONE);
        SetAttrs(cyc_dl, MUIA_Disabled, TRUE, TAG_DONE);
        SetAttrs(btn_dl_clear, MUIA_Disabled, TRUE, TAG_DONE);
        return;
    }
    pm_downloads_text(files, bytes, limit, text, sizeof text);
    SetAttrs(txt_dl, MUIA_Text_Contents, (IPTR)text, TAG_DONE);
    /* A limit given with apkg cache may lie between two of these. */
    while (i + 1 < sizeof dl_mib / sizeof dl_mib[0] && ((uint64_t)dl_mib[i] << 20) < limit) i++;
    SetAttrs(cyc_dl, MUIA_NoNotify, TRUE, MUIA_Cycle_Active, (IPTR)i, MUIA_Disabled, busy_now(), TAG_DONE);
    SetAttrs(btn_dl_clear, MUIA_Disabled, busy_now() || !files, TAG_DONE);
}

static void dl_change(int clear)
{
    apkg_error *err = NULL;
    apkg_status code = APKG_OK;
    IPTR at = 0;
    if (busy_now()) return;
    if (!clear) {
        GetAttr(MUIA_Cycle_Active, cyc_dl, &at);
        if (at >= sizeof dl_mib / sizeof dl_mib[0]) return;
        code = apkg_client_downloads_limit(dl_mib[at], &err);
    }
    if (!code) code = apkg_client_downloads_clear(root, clear, NULL, NULL, &err);
    logline("downloads: %s, status %d", clear ? "clear" : "limit", (int)code);
    if (code) {
        const apkg_error_view *v = err ? apkg_error_get(err) : NULL;
        char why[300];
        snprintf(why, sizeof why, "%.*s", v && v->message.size ? (int)v->message.size : 13,
                 v && v->message.size ? v->message.data : "unknown error");
        MUI_Request(app, win_prefs, 0, (STRPTR)"PkgManager: Downloads", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)why);
    }
    apkg_error_free(err);
    dl_show();
}

static void sys_details(void)
{
    char text[1600];
    snprintf(text, sizeof text,
             "System root: %s\nUpdate source: %s\nAddress: %s\nChannel id: %s\nSystem package: %s\n%s%s%s%s%s%s"
             "\n\n%s\n\nIn a Shell on this system: apkg system-source %s",
             sys_root, sys_src.set ? sys_src.name : "none", sys_src.set ? sys_src.endpoint : "-",
             sys_src.set ? sys_src.channel : "-", sys_src.package[0] ? sys_src.package : "aros-base",
             rel.read ? "Distribution: " : "", rel.read ? rel.distribution : "", rel.read ? "\nAROS commit: " : "",
             rel.read ? rel.commit : "", rel.read ? "\nBase snapshot: " : "", rel.read ? rel.snapshot : "", system_update_words(), sys_root);
    MUI_Request(app, win_prefs, 0, (STRPTR)"System Updates: details", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)text);
}

static void sys_check_start(void)
{
    job_args ja;
    if (busy_now() || !sys_src.set) return;
    memset(&ja, 0, sizeof ja);
    ja.endpoint = sys_src.endpoint; ja.channel = sys_src.channel;
    begin_args(JOB_COMMON_SYSTEM_CHECK, &ja, "window");
}

/* The update check's answer (channel-updates JSON): the entry of the
   system package and how the published build compares. */
static void sys_check_read(const char *json, int code, const char *why)
{
    const char *want = sys_src.package[0] ? sys_src.package : "aros-base";
    char key[96], cmp[32] = "", ver[64] = "", have[64] = "";
    const char *at, *p;
    sys_check_failed = code != APKG_OK || !json;
    if (sys_check_failed) {
        snprintf(sys_check, sizeof sys_check, "\33b%s\33n\n%s",
                 code == APKG_NETWORK ? "The update source cannot be reached." : "Could not check for updates.", why);
        return;
    }
    snprintf(key, sizeof key, "\"name\":\"%s\"", want);
    at = strstr(json, key);
    if (!at) { snprintf(sys_check, sizeof sys_check, "The update source does not offer %s.", want); return; }
    /* The fields of one entry sit between its braces. */
    while (at > json && *at != '{') at--;
    if ((p = strstr(at, "\"comparison\":\""))) sscanf(p + 14, "%31[^\"]", cmp);
    if ((p = strstr(at, "\"installed_version\":\""))) sscanf(p + 21, "%63[^\"]", have);
    if ((p = strstr(at, ",\"version\":\""))) sscanf(p + 12, "%63[^\"]", ver);
    if (!strcmp(cmp, "newer"))
        snprintf(sys_check, sizeof sys_check, "\33bA newer system is available:\33n %s %s (installed: %s).\n"
                 "Boot from a newer AROS ISO to install it (see Details...).", want, ver, have[0] ? have : "unknown");
    else if (!strcmp(cmp, "current"))
        snprintf(sys_check, sizeof sys_check, "The system is up to date (%s %s).", want, ver);
    else
        snprintf(sys_check, sizeof sys_check, "The update source offers %s %s (%s).", want, ver, cmp[0] ? cmp : "not compared");
}

static int prefs_open(void)
{
    IPTR open = FALSE;
    if (win_prefs) GetAttr(MUIA_Window_Open, win_prefs, &open);
    return open != FALSE;
}

static void prefs_fill(const char *keep)
{
    int i, again = -1;
    if (!prefs_open()) return;
    if (!src_onobj) {
        /* The list's images can be made once its window is open. */
        if ((src_onobj = pic_new(12, 12, 0, 1, 0))) {
            pic_set_glyph(src_onobj, glyph_on, 12, 12);
            src_on = (APTR)DoMethod(lst_srclist, MUIM_List_CreateImage, (IPTR)src_onobj, 0);
        }
        if ((src_offobj = pic_new(12, 12, 0, 1, 0))) {
            pic_set_glyph(src_offobj, glyph_off, 12, 12);
            src_off = (APTR)DoMethod(lst_srclist, MUIM_List_CreateImage, (IPTR)src_offobj, 0);
        }
    }
    SetAttrs(lst_src, MUIA_List_Quiet, TRUE, TAG_DONE);
    DoMethod(lst_src, MUIM_List_Clear);
    for (i = 0; i < srcs.n; i++) {
        DoMethod(lst_src, MUIM_List_InsertSingle, (IPTR)&srcs.v[i], MUIV_List_Insert_Bottom);
        if (keep && !strcmp(keep, srcs.v[i].name)) again = i;
    }
    if (arch_src.name[0]) {
        DoMethod(lst_src, MUIM_List_InsertSingle, (IPTR)&arch_src, MUIV_List_Insert_Bottom);
        if (keep && !strcmp(keep, arch_src.name)) again = srcs.n;
    }
    SetAttrs(lst_src, MUIA_List_Quiet, FALSE, TAG_DONE);
    if (again >= 0) SetAttrs(lst_src, MUIA_List_Active, again, TAG_DONE);
    src_show();
    sys_show();
    dl_show();
}

static void prefs_busy(void)
{
    if (prefs_open()) { src_show(); sys_show(); dl_show(); }
}

/* The catalogue again, and the source list here again: srcs is read anew
   by the refill, so the list must not keep pointers into the old one. */
static void sources_changed(const char *keep, const char *why)
{
    if (prefs_open()) DoMethod(lst_src, MUIM_List_Clear);
    refill_keep(why);
    prefs_fill(keep);
}

static void src_toggle(void)
{
    pm_source *s = src_selected();
    char name[PM_SOURCE_NAME], line[400];
    apkg_error *e = NULL;
    apkg_status code;
    int want;
    if (!s || busy_now()) return;
    snprintf(name, sizeof name, "%s", s->name);
    want = !s->enabled;
    code = apkg_client_source_enable(root, name, want, &e);
    if (code == APKG_OK) snprintf(line, sizeof line, "%s %s", name, want ? "enabled" : "disabled");
    else err_line(want ? "cannot enable the source" : "cannot disable the source", e, code, line, sizeof line);
    logline("source %s %s: %d", name, want ? "enable" : "disable", (int)code);
    apkg_error_free(e);
    sources_changed(name, "source enabled");
    status(line);
    /* Turned on for the first time: its catalogue is what the user wants. */
    if (code == APKG_OK && want && !strcmp(name, PM_ARCHIVES_NAME) && !arch_src.has_index)
        begin(JOB_COMMON_SOURCES_REFRESH, name, "window");
}

static void add_show_mode(void)
{
    SetAttrs(grp_add_adv, MUIA_ShowMe, !add_by_address, TAG_DONE);
    SetAttrs(btn_add_adv, MUIA_Text_Contents, (IPTR)(add_by_address ? "Advanced..." : "Address only"), TAG_DONE);
    SetAttrs(btn_add_ok, MUIA_Text_Contents, (IPTR)(add_by_address ? "Continue" : "Add"), TAG_DONE);
}

static void add_open(void)
{
    if (busy_now()) return;
    SetAttrs(str_add_name, MUIA_String_Contents, (IPTR)"", TAG_DONE);
    SetAttrs(str_add_url,  MUIA_String_Contents, (IPTR)"", TAG_DONE);
    SetAttrs(str_add_id,   MUIA_String_Contents, (IPTR)"", TAG_DONE);
    add_by_address = 1;
    add_show_mode();
    SetAttrs(win_add, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
    SetAttrs(win_add, MUIA_Window_ActiveObject, (IPTR)str_add_url, TAG_DONE);
}

/* Add a repository by its address: what it says about itself first. */
static void add_address(const char *address)
{
    job_args ja;
    memset(&ja, 0, sizeof ja);
    ja.endpoint = address; ja.channel = "";
    begin_args(JOB_COMMON_SOURCE_DISCOVER, &ja, "window");
}

static void add_ok(void)
{
    IPTR n = 0, u = 0, c = 0;
    char id[33], why[200], name[PM_SOURCE_NAME], url[PM_SOURCE_URL];
    job_args ja;
    GetAttr(MUIA_String_Contents, str_add_name, &n);
    GetAttr(MUIA_String_Contents, str_add_url, &u);
    GetAttr(MUIA_String_Contents, str_add_id, &c);
    if (add_by_address) {
        if (!u || (strncmp((const char *)u, "https://", 8) && strncmp((const char *)u, "http://", 7)) ||
            strlen((const char *)u) >= sizeof url) {
            MUI_Request(app, win_add, 0, (STRPTR)"Add Software Source", (STRPTR)"*_OK", (STRPTR)"%s",
                        (IPTR)"Enter the repository's address (https://...).");
            return;
        }
        snprintf(url, sizeof url, "%s", (const char *)u);
        SetAttrs(win_add, MUIA_Window_Open, FALSE, TAG_DONE);
        add_address(url);
        return;
    }
    if (pm_source_check_add(&srcs, (const char *)n, (const char *)u, (const char *)c, id, why, sizeof why) != 0) {
        MUI_Request(app, win_add, 0, (STRPTR)"Add Software Source", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)why);
        return;
    }
    snprintf(name, sizeof name, "%s", (const char *)n);
    snprintf(url, sizeof url, "%s", (const char *)u);
    SetAttrs(win_add, MUIA_Window_Open, FALSE, TAG_DONE);
    memset(&ja, 0, sizeof ja);
    ja.id = name; ja.endpoint = url; ja.channel = id;
    begin_args(JOB_COMMON_SOURCE_ADD, &ja, "window");
}

/* A JSON string member of the discovery answer; "" when absent or null. */
static void json_member(const char *json, const char *key, char *out, size_t n)
{
    char k[48];
    const char *p;
    out[0] = 0;
    snprintf(k, sizeof k, "\"%s\":\"", key);
    if (!(p = strstr(json, k))) return;
    p += strlen(k);
    {
        size_t i = 0;
        while (*p && *p != '"' && i + 1 < n) {
            if (*p == '\\' && p[1]) p++;
            out[i++] = *p++;
        }
        out[i] = 0;
    }
}

/* What the repository said about itself, and the choice to add it. */
static void add_discovered(const char *json, int code, const char *why)
{
    char name[64], pub[128], target[64], endpoint[PM_SOURCE_URL], channel[40], listed[64], text[1400];
    job_args ja;
    if (code != APKG_OK || !json) {
        MUI_Request(app, win, 0, (STRPTR)"Add Software Source", (STRPTR)"*_OK",
                    (STRPTR)"\33bThis address cannot be added.\33n\n\n%s", (IPTR)why);
        return;
    }
    json_member(json, "name", name, sizeof name);
    json_member(json, "publisher", pub, sizeof pub);
    json_member(json, "target", target, sizeof target);
    json_member(json, "endpoint", endpoint, sizeof endpoint);
    json_member(json, "channel", channel, sizeof channel);
    json_member(json, "listed", listed, sizeof listed);
    if (listed[0]) {
        MUI_Request(app, win, 0, (STRPTR)"Add Software Source", (STRPTR)"*_OK",
                    (STRPTR)"%s is already a software source (listed as %s).", (IPTR)name, (IPTR)listed);
        return;
    }
    snprintf(text, sizeof text, "\33b%s\33n\n\nPublisher:  %s\nPlatform:  %s\nAddress:  %s\nChannel:  %s\n\n"
                                "It can be added only if this system already trusts its publisher's key.",
             name, pub[0] ? pub : "not given", target, endpoint, channel);
    if (MUI_Request(app, win, 0, (STRPTR)"Add Software Source", (STRPTR)"_Add Source|_Cancel", (STRPTR)"%s", (IPTR)text) != 1)
        return;
    memset(&ja, 0, sizeof ja);
    ja.id = name; ja.endpoint = endpoint; ja.channel = "";
    /* By the address again: the engine reads the repository's own words. */
    {
        static char address[PM_SOURCE_URL];
        snprintf(address, sizeof address, "%s", endpoint);
        ja.endpoint = address;
    }
    begin_args(JOB_COMMON_SOURCE_ADD, &ja, "window");
}

/* The policy that came with PkgManager (Install puts it beside it). */
static int setup_policy(char *out, size_t n)
{
    /* Installed: beside PkgManager. Unpacked archive: its Config drawer. */
    static const char *const at[] = { "PROGDIR:policy-apps.json", "PROGDIR:Config/policy-apps.json" };
    size_t i;
    for (i = 0; i < sizeof at / sizeof at[0]; i++) {
        BPTR l = Lock((STRPTR)at[i], ACCESS_READ);
        if (l) { UnLock(l); snprintf(out, n, "%s", at[i]); return 1; }
    }
    return 0;
}

static void setup_start(void)
{
    char policy[PKG_MAXPATH];
    job_args ja;
    if (busy_now()) return;
    if (takeover_offer(0)) return;
    /* None beside it (updated from arospkg 0.8): the engine carries it. */
    if (!setup_policy(policy, sizeof policy)) policy[0] = 0;
    if (MUI_Request(app, win, 0, (STRPTR)"Set up apkg", (STRPTR)"_Set up AROS Packages|_Cancel", (STRPTR)"%s%s%s",
                    (IPTR)"Set up ", (IPTR)root,
                    (IPTR)" and add AROS Packages as its software source?\n\n"
                          "Packages signed with the AROS Packages key will be trusted\n"
                          "for applications, not for system files.") != 1)
        return;
    memset(&ja, 0, sizeof ja);
    ja.endpoint = policy; ja.channel = "";
    begin_args(JOB_COMMON_SETUP, &ja, "window");
}

/* ---------------------------------------------------- install locations */

/* A drawer from the user; "" when they cancel. */
static void ask_drawer(const char *title, const char *first, char *out, size_t n)
{
    struct FileRequester *fr = MUI_AllocAslRequestTags(ASL_FileRequest, ASLFR_TitleText, (IPTR)title, ASLFR_DrawersOnly, TRUE,
                                                       ASLFR_RejectIcons, TRUE, ASLFR_InitialDrawer, (IPTR)first, TAG_DONE);
    struct Window *w = NULL;
    out[0] = 0;
    if (!fr) return;
    GetAttr(MUIA_Window_Window, win, (IPTR *)&w);
    SetAttrs(app, MUIA_Application_Sleep, TRUE, TAG_DONE);
    if (MUI_AslRequestTags(fr, ASLFR_Window, (IPTR)w, TAG_DONE) && fr->fr_Drawer && fr->fr_Drawer[0])
        snprintf(out, n, "%s", (const char *)fr->fr_Drawer);
    SetAttrs(app, MUIA_Application_Sleep, FALSE, TAG_DONE);
    MUI_FreeAslRequest(fr);
}

/* 1 when the user can install there, with the drawer as apkg names it. */
static int drawer_fits(const char *drawer, char *path, size_t n)
{
    int there = 0;
    apkg_error *e = NULL;
    char line[600];
    apkg_status code = apkg_client_place_check(root, drawer, path, n, &there, &e);
    if (code) {
        err_line("Applications cannot be installed there", e, code, line, sizeof line);
        MUI_Request(app, win, 0, (STRPTR)"Install location", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)line);
    }
    apkg_error_free(e);
    return code == APKG_OK;
}

static int rule_set(const char *kind, const char *name, const char *place)
{
    apkg_error *e = NULL;
    char line[600];
    apkg_status code = apkg_client_place_rule(kind, name, place, &e);
    if (code) {
        err_line("The choice could not be saved", e, code, line, sizeof line);
        MUI_Request(app, win, 0, (STRPTR)"Install location", (STRPTR)"*_OK", (STRPTR)"%s", (IPTR)line);
    }
    logline("place rule %s %s -> %s: %d", kind, name ? name : "-", place ? place : "(taken back)", (int)code);
    apkg_error_free(e);
    return code == APKG_OK;
}

static void install_to(const pm_app *a, const char *place) { ask_for(PM_Q_INSTALL, a, place); }

/* Package > Install in...: where it would go and why, another drawer, and for
   what that drawer is to be used from now on. */
static void install_in(void)
{
    static char id[256], name[200], category[64];
    char to[PKG_MAXPATH], why[200], drawer[PKG_MAXPATH], path[PKG_MAXPATH], buttons[300];
    pm_app *a = selected();
    LONG said;
    if (!a || busy_now()) return;
    if (!can.install) {
        status(a->installed ? "It is already installed. Installed applications are not moved." : "It cannot be installed now.");
        return;
    }
    /* The package manager itself stays in the main drawer. */
    if (legacy_root() || !strcmp(a->name, "apkg") || !strcmp(a->name, "arospkg")) {
        begin(JOB_COMMON_SOURCE_INSTALL, a->name, "window");
        return;
    }
    snprintf(id, sizeof id, "%s", a->name);
    snprintf(name, sizeof name, "%.190s", pm_app_title(a));
    snprintf(category, sizeof category, "%s", a->category);
    if (apkg_client_place_for(root, id, category, to, sizeof to, why, sizeof why, NULL) != APKG_OK) return;
    said = MUI_Request(app, win, 0, (STRPTR)"Install location", (STRPTR)"_Install|_Another drawer...|_Cancel",
                       (STRPTR)"%s will be installed in\n\33b%s\33n\n(%s).", (IPTR)name, (IPTR)to, (IPTR)why);
    if (said == 1) { install_to(a, to); return; }
    if (said != 2) return;
    ask_drawer("Install in this drawer", to, drawer, sizeof drawer);
    if (!drawer[0] || !drawer_fits(drawer, path, sizeof path)) return;
    snprintf(buttons, sizeof buttons, "Only _this time|_Always for %.40s|%s%.40s%sFor _all applications|_Cancel", name,
             category[0] ? "For the _category " : "", category, category[0] ? "|" : "");
    said = MUI_Request(app, win, 0, (STRPTR)"Install location", (STRPTR)buttons,
                       (STRPTR)"Install %s in\n\33b%s\33n\n\nUse this drawer:\n\n"
                               "Installed applications are not moved.", (IPTR)name, (IPTR)path);
    if (!said) return;
    if (said > 2 && !category[0]) said++;
    if (said == 2 && !rule_set("app", id, path)) return;
    if (said == 3 && !rule_set("category", category, path)) return;
    if (said == 4 && !rule_set("default", NULL, path)) return;
    a = selected();
    if (a && !strcmp(a->name, id)) install_to(a, path);
}

/* Package > Download archive..., Unpack archive... */
static void archive_get(job_kind kind)
{
    static char last[PKG_MAXPATH] = "RAM:";
    char drawer[PKG_MAXPATH], id[256];
    pm_app *a = selected();
    job_args ja;
    if (!a || !can.fetch || busy_now()) return;
    snprintf(id, sizeof id, "%s", a->name);
    ask_drawer(kind == JOB_ARCHIVE_EXTRACT ? "Extract the archive to this drawer" : "Download the archive to this drawer", last, drawer, sizeof drawer);
    if (!drawer[0]) return;
    snprintf(last, sizeof last, "%s", drawer);
    memset(&ja, 0, sizeof ja);
    ja.id = id; ja.place = drawer;
    begin_args(kind, &ja, "window");
}

/* Settings > Install locations...: what is in use and what the user chose. */
static void places_settings(void)
{
    static char text[3000];
    char *rules = NULL, *p, drawer[PKG_MAXPATH], path[PKG_MAXPATH];
    size_t k;
    int i, chosen = 0, usual = 0;
    LONG said;
    if (busy_now()) return;
    k = (size_t)snprintf(text, sizeof text, "\33bApplications are in\33n\n%s\n", root);
    for (i = 0; i < places.n && k < sizeof text; i++)
        k += (size_t)snprintf(text + k, sizeof text - k, "%.300s: %.200s%s\n", places.v[i].path, places.v[i].names[0] ? places.v[i].names : "none",
                              places.v[i].here ? "" : " (not available)");
    if (k < sizeof text) k += (size_t)snprintf(text + k, sizeof text - k, "\n\33bNew applications are installed in\33n\n");
    if (apkg_client_place_rules(&rules, NULL) == APKG_OK && rules)
        for (p = rules; *p && k < sizeof text; p += strcspn(p, "\n"), p += *p == '\n') {
            char kind[12] = "", what[204] = "", to[300] = "";
            if (sscanf(p, "%11[^\t\n]\t%203[^\t\n]\t%299[^\n]", kind, what, to) != 3) continue;
            if (!strcmp(kind, "default")) { usual = 1; snprintf(path, sizeof path, "%s", to); continue; }
            chosen++;
            k += (size_t)snprintf(text + k, sizeof text - k, "%s%s: %s\n", strcmp(kind, "app") ? "category " : "", what, to);
        }
    apkg_client_text_free(rules);
    if (k < sizeof text)
        snprintf(text + k, sizeof text - k, "%s%s\n\nTo choose for one application or category, select an application\n"
                 "and use Package > Install in...%s", chosen || places.n ? "default: " : "", usual ? path : root,
                 chosen ? "\nTo remove such a rule, see apkg place --help in a Shell." : "");
    said = MUI_Request(app, win, 0, (STRPTR)"Install locations", (STRPTR)(usual ? "_OK|_Change default...|_Reset default"
                                                                                : "_OK|_Change default..."), (STRPTR)"%s", (IPTR)text);
    if (said == 2) {
        ask_drawer("Default drawer for new applications", usual ? path : root, drawer, sizeof drawer);
        if (drawer[0] && drawer_fits(drawer, path, sizeof path) && rule_set("default", NULL, path)) {
            snprintf(text, sizeof text, "New applications are installed in %s.", path);
            status(text);
        }
    } else if (said == 0 && usual && rule_set("default", NULL, NULL)) {
        snprintf(text, sizeof text, "New applications are installed in %s.", root);
        status(text);
    }
}

/* At the start, in a drawer that is not ready to use: what to do now. */
static void first_run_offer(void)
{
    if (!busy_now() && !strcmp(apps_state, "ready") && !srcs.n && pm_source_due(root)) {
        /* Agreed to with the takeover: nothing to ask again. */
        job_args ja;
        memset(&ja, 0, sizeof ja);
        ja.endpoint = ""; ja.channel = "";
        begin_args(JOB_COMMON_SETUP, &ja, "start");
        return;
    }
    if (auto_yes || no_auto || busy_now()) return;
    if (takeover_offer(1)) return;
    if (!strcmp(apps_state, "absent")) { setup_start(); return; }
    if (!strcmp(apps_state, "ready") && !srcs.n) {
        LONG r = MUI_Request(app, win, 0, (STRPTR)"Software Sources", (STRPTR)"Add _AROS Packages|Add _another source...|_Cancel",
                             (STRPTR)"%s", (IPTR)"\33bNo software sources configured.\33n");
        if (r == 1) add_address(apkg_client_packages_address());
        else if (r == 2) {
            SetAttrs(win_prefs, MUIA_Window_Open, TRUE, TAG_DONE);
            prefs_fill(NULL);
            add_open();
        }
    }
}

static void src_remove(void)
{
    pm_source *s = src_selected();
    if (!s || busy_now()) return;
    begin(JOB_COMMON_SOURCE_REMOVE, s->name, "window");
}

/* ------------------------------------------------------------ messages */

static void close_requested(void);

/* The newest progress of the job, drawn once per batch of messages: the
 * worker may send many between two looks at the port. */
static pm_msg progress_last;
static int progress_dirty;

/* At most ten times a second, whatever the engine sends. What comes sooner is
 * kept, and the timer draws the newest of it, so nothing is lost when the
 * messages stop. Cancel and the end of a job do not wait for it. */
#define PROGRESS_MICROS 100000
static struct MsgPort *tick_port;
static struct timerequest *tick;
static int tick_out;

static void tick_open(void)
{
    if (!(tick_port = CreateMsgPort())) return;
    tick = (struct timerequest *)CreateIORequest(tick_port, sizeof *tick);
    if (tick && !OpenDevice((CONST_STRPTR)"timer.device", UNIT_VBLANK, (struct IORequest *)tick, 0)) return;
    if (tick) DeleteIORequest((struct IORequest *)tick);
    DeleteMsgPort(tick_port);
    tick = NULL; tick_port = NULL;      /* then every batch is drawn */
}

static void tick_close(void)
{
    if (!tick) return;
    if (tick_out) { AbortIO((struct IORequest *)tick); WaitIO((struct IORequest *)tick); }
    CloseDevice((struct IORequest *)tick);
    DeleteIORequest((struct IORequest *)tick);
    DeleteMsgPort(tick_port);
    tick = NULL; tick_port = NULL; tick_out = 0;
}

static ULONG tick_signal(void) { return tick_port ? 1UL << tick_port->mp_SigBit : 0; }

static void progress_show(void)
{
    static char info[200];
    const pm_msg *m = &progress_last;
    char what[160];
    int pct;
    if (tick_out && GetMsg(tick_port)) tick_out = 0;
    if (!progress_dirty) return;
    SetAttrs(btn_cancel, MUIA_Disabled, !m->can_cancel || quit_pending, TAG_DONE);
    if (tick_out) return;
    progress_dirty = 0;
    pct = pm_progress_text(m->common_phase, m->common_unit, m->common_subject, m->common_done, m->common_total,
                           m->common_total_known, what, sizeof what);
    if (m->common_cached) snprintf(what, sizeof what, "Using cached archive");
    /* Update all says which name of how many, and whether its plan is
       being made (before the one confirmation) or carried out (after). */
    if (cur.kind == JOB_COMMON_UPGRADE_ALL && m->all_current[0]) {
        if (snprintf(info, sizeof info, "Update all, %s %d of %d: %s", m->all_pass == 1 ? "planning" : "installing",
                     m->all_at, upall_count, what) >= (int)sizeof info)
            info[sizeof info - 1] = 0;
    } else snprintf(info, sizeof info, "%s", what);
    if (queue.n) { size_t k = strlen(info); snprintf(info + k, sizeof info - k, "%s", queue_waits()); }
    pic_bar_set(gauge, pct, info);
    if (tick) {
        tick->tr_node.io_Command = TR_ADDREQUEST;
        tick->tr_time.tv_secs = 0;
        tick->tr_time.tv_micro = PROGRESS_MICROS;
        SendIO((struct IORequest *)tick);
        tick_out = 1;
    }
}

/* Returns 1 when the window should now quit. */
/* TEXT in lines of about WIDTH characters: broken at spaces, and a word
   longer than that, an address, after one of its slashes. */
static void wrap_text(const char *text, int width, char *out, size_t n)
{
    size_t k = 0, space = 0, slash = 0;
    int col = 0;
    for (; *text && k + 2 < n; text++) {
        out[k++] = *text;
        col++;
        if (*text == '\n') { col = 0; space = slash = 0; continue; }
        if (*text == ' ') space = k;
        else if (*text == '/') slash = k;
        if (col < width) continue;
        if (space) { out[space - 1] = '\n'; col = (int)(k - space); if (slash < space) slash = 0; }
        else if (slash) { memmove(out + slash + 1, out + slash, k - slash); out[slash] = '\n'; k++; col = (int)(k - slash - 1); slash = 0; }
        space = 0;
    }
    out[k] = 0;
}

/* Whether this window runs from the package "apkg". Asked at the start: an
   update puts another drawer in the place of the one it was started from. */
static int from_package;
static int runs_from_package(void)
{
    char drawer[PKG_MAXPATH];
    BPTR at, mine;
    int same = 0;
    if (!GetProgramDir()) return 0;
    snprintf(drawer, sizeof drawer, "%s", root);
    AddPart((STRPTR)drawer, (STRPTR)"apkg", sizeof drawer);
    if (!(at = Lock((CONST_STRPTR)drawer, SHARED_LOCK))) return 0;
    /* PROGDIR: is that drawer, or the one its archive has in it. */
    same = SameLock(at, GetProgramDir()) == LOCK_SAME;
    if (!same && (mine = ParentDir(GetProgramDir()))) { same = SameLock(at, mine) == LOCK_SAME; UnLock(mine); }
    UnLock(at);
    return same;
}

/* The version of it that is installed now, when it is not this one. The
   program in memory stays what it was. */
static const char *another_self(void)
{
    int i;
    for (i = 0; from_package && i < apps.n; i++)
        if (!strcmp(apps.v[i].name, "apkg") && apps.v[i].installed && strcmp(apps.v[i].installed_version, PM_VERSION))
            return apps.v[i].installed_version;
    return NULL;
}

/* A job that changes no installed package. */
static int plain_job(job_kind kind)
{
    return kind == JOB_RUN || kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT;
}

static int on_message(pm_msg *m)
{
    if (!in_flight || m->seq != cur.seq) {
        logline("message for job %ld ignored: job %ld is out%s", m->seq, cur.seq, in_flight ? "" : " (none)");
        FreeVec(m->common_preview); m->common_preview = NULL;
        FreeVec(m->common_record); m->common_record = NULL;
        FreeVec(m->common_catalogue); m->common_catalogue = NULL;
        return 0;
    }
    if (m->kind == PM_COMMON_PREVIEW) {
        /* The engine's plan; the window shows it in words, and the engine's
           own text one click away. */
        if (quit_pending || cur.cancel) { cur.common_decision = -1; FreeVec(m->common_preview); m->common_preview = NULL; return 0; }
        FreeVec(common_preview_text);
        common_preview_text = m->common_preview; m->common_preview = NULL;
        common_waiting = confirming = 1;
        rx_common_confirmation(active, 0);
        snprintf(last_phase, sizeof last_phase, "confirm"); last_can_cancel = 1;
        /* Said once: the confirmation itself is in front. */
        progress_dirty = 0;
        pic_bar_set(gauge, 0, "Waiting for confirmation");
        SetAttrs(btn_cancel, MUIA_Disabled, FALSE, TAG_DONE);
        status("");
        confirm_build();
        logline("plan shown: %s, %d package%s%s", confirm_readable ? "summarised" : "as the engine wrote it", plan_shown.n,
                plan_shown.n == 1 ? "" : "s", confirm_blocked ? ", changes the running system: cannot be accepted here" : "");
        if (auto_yes) {
            if (confirm_blocked) decline("declined automatically (--yes): the plan changes the running system");
            else proceed("confirmed automatically (--yes)");
            return 0;
        }
        if (script_unattended()) { proceed("agreed to before, and nothing else changes"); return 0; }
        SetAttrs(win_confirm, MUIA_Window_Open, TRUE, TAG_DONE);
        /* Floattext lays its text out only in an open window. */
        confirm_show();
        SetAttrs(win_confirm, MUIA_Window_ActiveObject, (IPTR)(confirm_blocked ? btn_decline : btn_proceed), TAG_DONE);
        return 0;
    }
    if (m->kind == PM_COMMON_PROGRESS) {
        /* Kept, and drawn once the messages waiting now are read. */
        rx_common_progress(active, m->common_phase, m->common_done, m->common_total, m->common_total_known, m->can_cancel);
        if (active) snprintf(last_phase, sizeof last_phase, "%s", active->phase);
        last_can_cancel = m->can_cancel;
        progress_last = *m;
        progress_dirty = 1;
        return 0;
    }
    if (m->kind == PM_DONE) {
        job_kind kind = cur.kind;
        rx_job *j = active;
        int code = m->common_status, ok = code == APKG_OK, declined = cur.common_decision < 0 && !cur.cancel;
        /* Started by a button or a menu: the user is there to read a
           requester. Not at the start, nor from a script. */
        int from_window = j && !strcmp(j->origin, "window"), from_queue = origin_is("queue");
        pm_restart restart = PM_RESTART_NONE;
        static char line[1000];
        char why[700], todo[700] = "", name[256], shown[256];
        snprintf(name, sizeof name, "%s", cur.id);
        snprintf(shown, sizeof shown, "%s", title_of(name));
        /* As the Shell says it, and what to do about it. */
        if (!ok && code != APKG_CANCELLED)
            restart = (plain_job(kind) ? pm_explain_plain : pm_explain)(code, m->err.summary, m->err.subject, cur.root,
                                                                       why, sizeof why, todo, sizeof todo);
        else common_err_text(why, sizeof why, &m->err, code);
        in_flight = 0; common_waiting = 0;
        progress_dirty = 0;
        if (confirming) confirm_close();
        FreeVec(common_preview_text); common_preview_text = NULL;
        free(confirm_readable); confirm_readable = NULL;
        apkg_cancel_free(cur.common_cancel); cur.common_cancel = NULL;
        logline("done %s %s status=%d outcome=%d%s%s", opname(kind), name, code, m->common_outcome, ok ? "" : " ", ok ? "" : why);
        if (kind == JOB_CHECK_RELEASE || kind == JOB_SU_LOCATE || kind == JOB_SU_STAGE) {
            static char text[900];
            if (!ok && m->err.detail[0]) snprintf(text, sizeof text, "%s\n%s", why, m->err.detail);
            else snprintf(text, sizeof text, "%s", why);
            if (kind == JOB_CHECK_RELEASE) {
                if (ok) su_offer = pm_su_check_text(&sujob, &m->rel, PM_VERSION, text, sizeof text);
                else {
                    su_offer = 0;
                    snprintf(text, sizeof text, "Could not check for updates: %s", why);
                }
                about_text(text);
                logline("release check: status=%d found=%d version=%s offer=%d", code, m->rel.found, m->rel.version, su_offer);
            }
            if (j) finish(j, ok ? RXJ_DONE : code == APKG_CANCELLED ? RXJ_CANCELLED : RXJ_FAILED,
                          ok || code == APKG_CANCELLED ? "" : code == APKG_NETWORK ? "NETWORK" : "FAILED", text);
            if (quit_pending) {
                if (kind == JOB_SU_STAGE && sujob.stage_dir[0]) u_deltree(sujob.stage_dir);
                return 1;
            }
            if (kind != JOB_CHECK_RELEASE) { su_done(kind, code, text); return 0; }
            busy(0);
            status(!ok ? "Could not check for updates." : su_offer ? "Update available. See About." : "Checked for updates. See About.");
            return 0;
        }
        if (kind == JOB_TAKEOVER) {
            static char text[2400];
            if (ok) pm_takeover_text(m->common_record, root, start_note, text, sizeof text);
            else snprintf(text, sizeof text, "%s%sCould not import the applications in %s:\n%s\n\nThe applications were not changed. "
                          "To try again, choose Settings > Set up AROS Packages.", start_note, start_note[0] ? "\n\n" : "", root, why);
            if (!ok) {
                static char broken[sizeof text];
                wrap_text(text, 72, broken, sizeof broken);
                strcpy(text, broken);
            }
            start_note[0] = 0;
            logline("takeover: %s", m->common_record ? m->common_record : why);
            FreeVec(m->common_record); m->common_record = NULL;
            snprintf(line, sizeof line, "%s", ok ? "Applications imported." : "Could not import applications from arospkg 0.8.");
            if (j) finish(j, ok ? RXJ_DONE : RXJ_FAILED, ok ? "" : "FAILED", line);
            if (quit_pending) return 1;
            busy(0);
            sources_changed(NULL, "takeover");
            /* Said once: in the requester, or here when there is none. */
            status(ok && !auto_yes ? "" : line);
            if (!auto_yes)
                MUI_Request(app, win, 0, (STRPTR)(ok ? "PkgManager" : "Import applications"), (STRPTR)"*_OK",
                            (STRPTR)"%s", (IPTR)text);
            if (ok && !no_auto && srcs.n) begin(JOB_COMMON_SOURCES_REFRESH, NULL, "start");
            return 0;
        }
        if (kind == JOB_VERIFY) {
            if (ok && m->common_record) {
                snprintf(last_verify.name, sizeof last_verify.name, "%s", name);
                FreeVec(last_verify.text); last_verify.text = m->common_record; m->common_record = NULL;
                {
                    char counts[200];
                    if (pm_view_verified(last_verify.text, counts, sizeof counts) == 0)
                        snprintf(line, sizeof line, "Checked %s: %s. See Details.", shown, counts);
                    else snprintf(line, sizeof line, "Checked the files of %s. See Details.", shown);
                }
            } else snprintf(line, sizeof line, "Could not check %s: %s", shown, why);
        } else if (kind == JOB_RUN) {
            if (ok) snprintf(line, sizeof line, "%s", m->run.how[0] ? m->run.how : "Started.");
            else snprintf(line, sizeof line, "Could not start %s: %s", shown, why);
        } else if (kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT) {
            if (ok) snprintf(line, sizeof line, "%s", m->run.how);
            else if (code == APKG_CANCELLED) snprintf(line, sizeof line, "Download cancelled.");
            else snprintf(line, sizeof line, "Could not %s %s: %s", kind == JOB_ARCHIVE_EXTRACT ? "extract" : "download", shown, why);
        } else if (kind == JOB_PRESENT_FETCH || kind == JOB_PRESENT_GALLERY) {
            /* Pictures and dates are optional: a failure is said, not shown
               as an error of the catalogue. */
            if (ok) snprintf(line, sizeof line, "%s", kind == JOB_PRESENT_FETCH ? "Downloaded pictures and dates."
                                                                               : "Downloaded the screenshots.");
            else if (code == APKG_CANCELLED) snprintf(line, sizeof line, "Picture download cancelled.");
            else snprintf(line, sizeof line, "Could not download the %s: %s",
                          kind == JOB_PRESENT_FETCH ? "pictures and dates" : "screenshots", why);
            todo[0] = 0;
        } else if (kind == JOB_COMMON_SOURCE_DISCOVER) {
            snprintf(line, sizeof line, "%s", ok ? "Read the repository." : "Could not read the repository.");
            todo[0] = 0;
        } else if (kind == JOB_COMMON_SYSTEM_CHECK) {
            sys_check_read(m->common_record, code, why);
            snprintf(line, sizeof line, "%s", ok ? "Checked for system updates. See Preferences > System Updates."
                                                 : "Could not check for system updates.");
            todo[0] = 0;
        } else if (kind == JOB_COMMON_SETUP) {
            if (ok) snprintf(line, sizeof line, "AROS Packages is set up.");
            else if (code == APKG_CANCELLED) snprintf(line, sizeof line, "Setup cancelled.");
            else snprintf(line, sizeof line, "Could not set up apkg: %s", why);
        } else if (kind == JOB_SIMILAR) {
            /* The answer and the reason are the similar window's: the
               main window says only that it is there. */
            unsigned long listed = similar_done(m->common_record, ok, why);
            if (ok) snprintf(line, sizeof line, "The project index listed %lu project%s", listed, listed == 1 ? "" : "s");
            else snprintf(line, sizeof line, "Could not search for similar projects: %s", why);
            todo[0] = 0;
            restart = PM_RESTART_NONE;
        } else if (kind == JOB_COMMON_SOURCES_REFRESH) {
            /* What it brought is said once the new record is read, below. */
            if (ok) snprintf(line, sizeof line, "Refreshed %s%s%s", *name ? name : "the software sources", m->note[0] ? "; " : "", m->note);
            else snprintf(line, sizeof line, "Could not refresh: %s", why);
            pm_trouble_note(&trouble, m->common_record);
            logline("refresh report: %s", m->common_record ? m->common_record : "-");
        } else if (kind == JOB_COMMON_UPGRADE_ALL) {
            size_t k;
            if (declined) { k = (size_t)snprintf(line, sizeof line, "Update cancelled."); todo[0] = 0; }
            else if (!m->all_done && !m->all_failed && !m->all_stopped)
                k = (size_t)snprintf(line, sizeof line, "All applications are up to date.");
            else k = (size_t)snprintf(line, sizeof line, "Updated %d of %d application%s", m->all_done, m->all_n,
                                      m->all_n == 1 ? "" : "s");
            if (!declined && m->all_report[0] && k < sizeof line)
                /* Each name and what happened to it: updated, not updated
                   and why, changed since shown, not reached. */
                k += (size_t)snprintf(line + k, sizeof line - k, ": %s", m->all_report);
            else if (!declined && m->all_failed && k < sizeof line)
                k += (size_t)snprintf(line + k, sizeof line - k, "; %d could not be updated (first: %s, %s)", m->all_failed,
                                      m->all_first, why);
            if (!declined && m->all_stopped && k < sizeof line)
                k += (size_t)snprintf(line + k, sizeof line - k, "; stopped before the others");
            if (m->note[0] && !m->all_report[0] && k < sizeof line) snprintf(line + k, sizeof line - k, " (%s)", m->note);
            if (!declined && m->all_report[0]) logline("update all: %s", m->all_report);
            /* A no to the list, or a stop, is one to what would follow it. */
            if (declined || m->all_stopped) queue.n = 0;
            if (!from_window && !declined && apps.archive_updates && k < sizeof line)
                snprintf(line + k, sizeof line - k, ".%s", upall_archives(0));
            ok = !m->all_failed;
            if (m->all_stopped || declined) todo[0] = 0;
        } else if (kind == JOB_COMMON_SELF_UPDATE) {
            about_text(m->common_record ? m->common_record : ok ? "apkg is up to date." : why);
            if (ok && kind == JOB_COMMON_SELF_UPDATE && m->common_outcome == APKG_COMMITTED) {
                snprintf(line, sizeof line, "Updated apkg. Restart PkgManager to use the new version.");
                restart = PM_RESTART_PROGRAM;
            } else if (ok) snprintf(line, sizeof line, "%s", "apkg is up to date.");
            else if (code == APKG_CANCELLED) snprintf(line, sizeof line, "Update cancelled.");
            else snprintf(line, sizeof line, "Could not update apkg: %s", why);
        } else {
            const char *verb = kind == JOB_COMMON_SOURCE_INSTALL ? (was_installed ? "update" : "install") : kind == JOB_COMMON_SOURCE_ADD ? "add the source"
                             : kind == JOB_COMMON_SOURCE_REMOVE ? "remove the source"
                             : cur.common_action == APKG_CLIENT_REMOVE ? "remove" : "roll back";
            const char *past = kind == JOB_COMMON_SOURCE_INSTALL ? (was_installed ? "Updated" : "Installed")
                             : kind == JOB_COMMON_SOURCE_ADD ? "Added the source" : kind == JOB_COMMON_SOURCE_REMOVE ? "Removed the source"
                             : cur.common_action == APKG_CLIENT_REMOVE ? "Removed" : "Rolled back";
            if (ok && kind == JOB_COMMON_SOURCE_INSTALL && m->common_outcome == APKG_UNCHANGED)
                snprintf(line, sizeof line, "%s is already up to date.", shown);
            else if (ok && kind == JOB_COMMON_SOURCE_INSTALL && !was_installed && cur.common_main[0])
                snprintf(line, sizeof line, "Installed %s in %s.", shown, cur.root);
            else if (ok) snprintf(line, sizeof line, "%s %s.", past, shown);
            else if (code == APKG_CANCELLED) snprintf(line, sizeof line, "Cancelled.");
            else snprintf(line, sizeof line, "Could not %s %s: %s", verb, shown, why);
        }
        if (kind == JOB_COMMON_SOURCE_ADD && (code == APKG_TRUST || code == APKG_SIGNATURE)) {
            snprintf(line, sizeof line, code == APKG_TRUST
                     ? "%s was not added: this system does not trust its publisher's key."
                     : "%s was not added: its signature is not valid.", name);
            todo[0] = 0;
            if (code == APKG_TRUST) snprintf(todo, sizeof todo, "To trust this publisher, add the trust policy supplied by the repository\n"
                                        "(apkg policy), or contact the maker of your distribution.");
        }
        if (m->common_outcome == APKG_NEEDS_RECOVERY) {
            snprintf(line, sizeof line, "The operation was interrupted. Recovery is required before further changes.");
            restart = PM_RESTART_RECOVER;
            {
                char again[PKG_MAXPATH + 64];
                pm_recover_command(cur.root, again, sizeof again);
                snprintf(todo, sizeof todo, "In a Shell, run: %s\nIf it reports that a file is in use, restart AROS "
                         "first.", again);
            }
        }
        if (origin_is("queue")) {
            /* The user's own No needs no explaining at the end. */
            if (code == APKG_CANCELLED) queue.skipped++;
            else pm_queue_ended(&queue, &queued_now, ok, why);
        }
        /* Nothing else may change before the recovery. */
        if (restart == PM_RESTART_RECOVER) { queue.skipped += queue.n; queue.n = 0; }
        if (j) {
            rx_jobstate st = kind == JOB_COMMON_UPGRADE_ALL
                ? (declined ? RXJ_DECLINED : m->all_failed ? RXJ_FAILED : m->all_stopped ? RXJ_CANCELLED : RXJ_DONE)
                : rx_common_result(code, m->common_outcome, cur.cancel ? 0 : cur.common_decision);
            finish(j, st, ok ? "" : kind == JOB_COMMON_UPGRADE_ALL && code == APKG_OK ? "FAILED"
                   : m->common_outcome == APKG_NEEDS_RECOVERY ? "UNRESOLVED"
                   : pm_view_error_code(code, m->err.summary, kind == JOB_RUN), line);
        }
        {
            char *record = m->common_record; m->common_record = NULL;
            FreeVec(m->common_catalogue); m->common_catalogue = NULL;
            if (quit_pending) { FreeVec(record); return 1; }
            busy(0);
            if (kind == JOB_COMMON_SOURCE_DISCOVER) {
                status(line);
                add_discovered(record, code, why);
                FreeVec(record);
                return 0;
            }
            FreeVec(record);
        }
        if (kind == JOB_COMMON_SYSTEM_CHECK) { prefs_fill(NULL); status(line); return 0; }
        if (kind == JOB_VERIFY || kind == JOB_RUN || kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT) show_detail();
        else if (kind == JOB_PRESENT_FETCH) {
            present_load();
            refill_keep("pictures");
            /* What the refresh before it brought is the news, not this. */
            if (ok && refresh_said[0]) snprintf(line, sizeof line, "%s", refresh_said);
            refresh_said[0] = 0;
        } else if (kind == JOB_PRESENT_GALLERY) {
            pm_app *a = selected();
            if (a && !strcmp(a->name, name)) show_media(a);
        } else if (kind == JOB_COMMON_SETUP) {
            sources_changed(NULL, "setup");
            if (ok && !no_auto && srcs.n) {
                status(line);
                begin(JOB_COMMON_SOURCES_REFRESH, NULL, "window");
                return 0;
            }
        } else if (kind == JOB_SIMILAR) {
            /* Nothing of the catalogue or the root has changed. */
        } else if (kind == JOB_COMMON_SOURCE_ADD || kind == JOB_COMMON_SOURCE_REMOVE || kind == JOB_COMMON_SOURCES_REFRESH) {
            sources_changed(name, "sources");
            if (kind == JOB_COMMON_SOURCES_REFRESH && ok) {
                char done[200];
                snprintf(done, sizeof done, "%s", line);
                pm_last_done(&last, done, line, sizeof line);
                logline("last refresh: recorded=%d first=%d new=%d builds=%d updated=%d installed=%d", last.recorded, last.first,
                        last.apps, last.builds, last.updated, last.updated_installed);
            }
            /* A new source has no index yet: it is fetched at once. */
            if (kind == JOB_COMMON_SOURCE_ADD && ok && !no_auto) {
                status(line);
                begin(JOB_COMMON_SOURCES_REFRESH, name, "window");
                return 0;
            }
            /* After a refresh of every source, the catalogue's pictures and
               dates, which describe what the sources now offer. */
            if (kind == JOB_COMMON_SOURCES_REFRESH && !*name && j && strcmp(j->origin, "arexx") && !no_auto && !auto_yes && !queue.n) {
                snprintf(refresh_said, sizeof refresh_said, "%s", line);
                status(line);
                begin(JOB_PRESENT_FETCH, NULL, "window");
                return 0;
            }
        } else {
            IPTR t = 0;
            pm_app *now = selected();
            /* The user went on to another row meanwhile: they stay there,
               also when its page is open. */
            int elsewhere = now && strcmp(now->name, name);
            GetAttr(MUIA_String_Contents, str_search, &t);
            if (elsewhere) refill_keep("done");
            else refill((const char *)t, name[0] ? name : NULL, "done");
            /* Removed while its page was open, and the list shows installed
               ones only: there is nothing left for the page to show. */
            {
                pm_app *a = selected();
                IPTR page = 0;
                GetAttr(MUIA_Group_ActivePage, pg_main, &page);
                if (page == 1 && (!a || (!elsewhere && strcmp(a->name, name)))) page_close();
            }
        }
        if (ok && (m->common_outcome == APKG_COMMITTED || m->all_done) && another_self()) {
            size_t k = strlen(line);
            snprintf(line + k, sizeof line - k, " Start PkgManager again to use %s.", another_self());
            restart = PM_RESTART_PROGRAM;
        }
        status(line);
        /* What went wrong and what to do, or what a restart has to do with
           it, in a requester when the user started it here. */
        if (!auto_yes && ((from_window && (todo[0] || (!ok && code != APKG_CANCELLED && plain_job(kind)))) || ((from_window || from_queue) && restart == PM_RESTART_PROGRAM))) {
            const char *title = restart == PM_RESTART_SYSTEM ? "System update"
                              : restart == PM_RESTART_PROGRAM ? "Restart PkgManager"
                              : restart == PM_RESTART_RECOVER ? "Recovery required"
                              : restart == PM_RESTART_CLOSE ? "A file is in use" : "PkgManager";
            if (restart == PM_RESTART_PROGRAM)
                MUI_Request(app, win, 0, (STRPTR)title, (STRPTR)"*_OK",
                            (STRPTR)"apkg and PkgManager were changed.\n"
                                    "Restart PkgManager to use the installed version.", NULL);
            else
                {
                    /* An address in it is longer than the screen is wide. */
                    static char broken[1000];
                    wrap_text(line, 72, broken, sizeof broken);
                    MUI_Request(app, win, 0, (STRPTR)title, (STRPTR)"*_OK", (STRPTR)"\33b%s\33n%s%s", (IPTR)broken, (IPTR)(todo[0] ? "\n\n" : ""), (IPTR)todo);
                }
        }
        return 0;
    }
    return 0;
}

/* A close while a job runs: cancel it where that is free, and leave when it
 * reports done -- the worker runs this program's code until then. */
static void close_requested(void)
{
    if (!in_flight) return;
    quit_pending = 1;
    queue.n = 0;
    cur.cancel = 1;
    apkg_cancel_request(cur.common_cancel);
    if (active) active->cancel_asked = 1;
    logline("close requested during %s can_cancel=%d", last_phase[0] ? last_phase : "start", last_can_cancel);
    status(last_can_cancel ? "Cancelling, then closing..." : "Waiting for the current operation to finish...");
    SetAttrs(btn_cancel, MUIA_Disabled, TRUE, TAG_DONE);
}

static void still_waiting(long ms)
{
    char line[96];
    snprintf(line, sizeof line, "waiting for the worker to end (%ld s)...", ms / 1000);
    status(line);
    logline("worker still present %ld ms after done", ms);
}

/* ----------------------------------------------------------------- ARexx */

/* Queries read the same rows as the window; operations go through begin()
 * like the buttons, with the same confirmation. */
static char rxout[RX_MAXRESULT + 1];
static char last_cmd[128];
static long repeats;
static int quiet;

static void log_command(const char *line)
{
    if (strlen(line) < sizeof last_cmd && !strcmp(line, last_cmd)) { repeats++; quiet = 1; return; }
    if (repeats) logline("arexx> (the line above %ld more times)", repeats);
    repeats = 0; quiet = 0;
    snprintf(last_cmd, sizeof last_cmd, "%s", line);
    logline("arexx> %s", line);
}

static const char *self_sha(void)
{
    static char sha[65];
    if (!sha[0] && pkg_self_sha256(sha) != 0) snprintf(sha, sizeof sha, "unknown");
    return sha;
}

static void rx_ok(rexx_msg *m, const char *result)
{
    if (rexx_reply(m, RX_RC_OK, result, NULL) != RX_RC_OK)
        logline("arexx< rc=%d NOMEM no memory for the answer", RX_RC_ERROR);
    else if (!quiet) logline("arexx< rc=0 len=%lu", (unsigned long)strlen(result));
}

static void rx_fail(rexx_msg *m, int rc, const char *fmt, ...)
{
    char error[600];
    va_list ap;
    va_start(ap, fmt); vsnprintf(error, sizeof error, fmt, ap); va_end(ap);
    if (!quiet) logline("arexx< rc=%d %s", rc, error);
    rexx_reply(m, rc, NULL, error);
}

static void reply_job(rexx_msg *m, const rx_job *j, const char *field)
{
    static char out[2048];
    if (rx_format_job(j, field, out, sizeof out) != 0)
        rx_fail(m, RX_RC_FAIL, "BADARGS unknown field \"%s\"; fields: %s", field, rx_job_fields());
    else rx_ok(m, out);
}

static const pm_app *app_named(const char *name)
{
    int i;
    for (i = 0; i < apps.n; i++) if (!strcmp(apps.v[i].name, name)) return &apps.v[i];
    return NULL;
}

/* The rows a query reads. While the window is busy its list keeps the rows
   it shows (the model under them is not replaced); otherwise afresh. */
static void rx_rows(void)
{
    if (!busy_now() && !rows_current()) refill_keep("arexx");
}

/* LIST [INSTALLED] [MATCH m] [SOURCE s] [MATURITY l]: names, from the same rows as the window. */
static void rx_list(rexx_msg *m, const rx_req *r)
{
    size_t k = 0; int i, over = 0, offered = 0;
    if (r->maturity[0] && strcasecmp(r->maturity, "stable") && strcasecmp(r->maturity, "testing")
        && strcasecmp(r->maturity, "experimental") && strcasecmp(r->maturity, "unknown")) {
        rx_fail(m, RX_RC_FAIL, "BADARGS MATURITY takes stable, testing, experimental or unknown");
        return;
    }
    rx_rows();
    rxout[0] = 0;
    for (i = 0; i < apps.n && !over; i++) {
        size_t n = strlen(apps.v[i].name);
        offered += apps.v[i].source[0] != 0;
        if (r->installed && !apps.v[i].installed) continue;
        if (!r->installed && !apps.v[i].source[0]) continue;
        if (r->source[0] && strcasecmp(apps.v[i].source, r->source)) continue;
        if (r->match[0] && !pm_app_matches(&apps.v[i], r->match)) continue;
        if (r->maturity[0] && strcasecmp(apps.v[i].maturity[0] ? apps.v[i].maturity : "unknown", r->maturity)) continue;
        if (k + n + 2 > sizeof rxout) { over = 1; break; }
        if (k) rxout[k++] = ' ';
        memcpy(rxout + k, apps.v[i].name, n + 1); k += n;
    }
    if (!r->installed && !offered) rx_fail(m, RX_RC_ERROR, "NOINDEX there is no catalogue yet; UPDATE fetches it");
    else if (over) rx_fail(m, RX_RC_ERROR, "TOOLONG the list does not fit in one ARexx result; narrow it with MATCH");
    else rx_ok(m, rxout);
}

/* INFO beside the fields of arospkg 0.8 (pm_view.h): what a system with
   several sources adds. `offer` is what the engine makes of the offer. */
static const char app_fields[] = "name source publisher signature offer action installed location file uploaded maturity preview";

static int app_field(const pm_app *a, const char *f, char *out, size_t n)
{
    if (!strcmp(f, "name")) snprintf(out, n, "%s", a->name);
    else if (!strcmp(f, "source")) snprintf(out, n, "%s", a->source);
    else if (!strcmp(f, "publisher")) snprintf(out, n, "%s", a->authority);
    else if (!strcmp(f, "signature")) snprintf(out, n, "%s", a->archive ? "none" : a->source[0] ? "verified" : "");
    else if (!strcmp(f, "file")) snprintf(out, n, "%s", a->file);
    else if (!strcmp(f, "uploaded")) snprintf(out, n, "%s", a->uploaded);
    else if (!strcmp(f, "maturity")) snprintf(out, n, "%s", a->maturity[0] ? a->maturity : "unknown");
    else if (!strcmp(f, "preview")) snprintf(out, n, "%s%s%s", a->preview, a->preview[0] ? " " : "", a->preview_maturity);
    else if (!strcmp(f, "offer")) snprintf(out, n, "%s", a->state);
    else if (!strcmp(f, "action")) snprintf(out, n, "%s", pm_action_label(a->action));
    else if (!strcmp(f, "installed")) snprintf(out, n, "%s", a->installed ? "yes" : "no");
    else if (!strcmp(f, "location")) snprintf(out, n, "%s", a->installed || a->place ? where_is(a) : "");
    else return -1;
    return 0;
}

/* The engine's own fields of an installed package that are not above. */
static size_t info_more(const char *text, size_t k)
{
    const char *p;
    for (p = text; *p;) {
        size_t len = strcspn(p, "\n"), word = strcspn(p, " \n");
        if (word && !pm_view_has_field(p, word) && k + len + 2 < sizeof rxout) {
            rxout[k++] = '\n';
            memcpy(rxout + k, p, len); k += len;
            rxout[k] = 0;
        }
        p += len;
        if (*p) p++;
    }
    return k;
}

/* An archive that is only offered: the engine of arospkg 0.8's fields does
   not know it, so its row answers. */
static int rx_archive_info(rexx_msg *m, const rx_req *r)
{
    static const char own[] = "id version state summary category size";
    const pm_app *a;
    const char *lists[2] = { own, app_fields }, *f;
    size_t k = 0;
    int l, found = 0;
    rx_rows();
    a = app_named(r->package);
    if (!a || !a->archive || a->installed) return 0;
    rxout[0] = 0;
    for (l = 0; l < 2; l++)
        for (f = lists[l]; *f; f += strcspn(f, " "), f += *f == ' ') {
            char name[24], value[300];
            snprintf(name, sizeof name, "%.*s", (int)strcspn(f, " "), f);
            if (r->field[0] && strcmp(r->field, name)) continue;
            if (l) app_field(a, name, value, sizeof value);
            else if (!strcmp(name, "size")) snprintf(value, sizeof value, "%llu", a->archive_bytes);
            else snprintf(value, sizeof value, "%s", !strcmp(name, "id") ? a->name : !strcmp(name, "version") ? a->version
                          : !strcmp(name, "state") ? "available" : !strcmp(name, "summary") ? a->summary : a->category);
            found = 1;
            if (r->field[0]) { rx_ok(m, value); return 1; }
            k += (size_t)snprintf(rxout + k, sizeof rxout - k, "%s%s %s", k ? "\n" : "", name, value);
        }
    if (found) rx_ok(m, rxout);
    else rx_fail(m, RX_RC_FAIL, "BADARGS unknown field \"%s\"; fields of an archive: %s %s", r->field, own, app_fields);
    return 1;
}

static void rx_info(rexx_msg *m, const rx_req *r)
{
    const pm_app *a;
    char *text = NULL;
    size_t k;
    int rc;
    if (rx_archive_info(m, r)) return;
    rc = (view_fresh(), pm_view_info(root, r->package, r->field, rxout, sizeof rxout));
    if (rc > 0) { rx_fail(m, rc, "%s", rxout); return; }
    if (rc == 0 && r->field[0]) { rx_ok(m, rxout); return; }
    rx_rows();
    a = app_named(r->package);
    if (rc < 0) {
        apkg_status code = APKG_INVALID;
        if (!a) { rx_fail(m, RX_RC_ERROR, "NOTFOUND %s is neither in the catalogue nor installed", r->package); return; }
        if (app_field(a, r->field, rxout, sizeof rxout) == 0) { rx_ok(m, rxout); return; }
        if (a->installed) code = pm_common_rexx_info(where_is(a), r->package, r->field, &text);
        if (code == APKG_OK) rx_ok(m, text);
        else if (code == APKG_INVALID)
            rx_fail(m, RX_RC_FAIL, "BADARGS unknown field \"%s\"; fields: %s %s", r->field, pm_view_fields(), app_fields);
        else rx_fail(m, RX_RC_ERROR, "%s the package could not be read", pm_view_error_code(code, NULL, 0));
        apkg_client_text_free(text);
        return;
    }
    k = strlen(rxout);
    if (a) {
        const char *f = app_fields;
        while (*f && k + 400 < sizeof rxout) {
            char name[24], value[300];
            size_t len = strcspn(f, " ");
            snprintf(name, sizeof name, "%.*s", (int)len, f);
            app_field(a, name, value, sizeof value);
            k += (size_t)snprintf(rxout + k, sizeof rxout - k, "\n%s %s", name, value);
            f += len;
            while (*f == ' ') f++;
        }
        if (a->installed && pm_common_rexx_info(where_is(a), r->package, NULL, &text) == APKG_OK && text) info_more(text, k);
        apkg_client_text_free(text);
    }
    rx_ok(m, rxout);
}

static void rx_requirements(rexx_msg *m, const rx_req *r)
{
    int rc = (view_fresh(), pm_view_requirements(root, r->package, rxout, sizeof rxout));
    if (rc) rx_fail(m, rc, "%s", rxout);
    else rx_ok(m, rxout);
}

static void window_front(void)
{
    SetAttrs(app, MUIA_Application_Iconified, FALSE, TAG_DONE);
    SetAttrs(win, MUIA_Window_Open, TRUE, TAG_DONE);
    DoMethod(win, MUIM_Window_ToFront);
    SetAttrs(win, MUIA_Window_Activate, TRUE, TAG_DONE);
}

static void filters_clear(int view)
{
    SetAttrs(str_search, MUIA_NoNotify, TRUE, MUIA_String_Contents, (IPTR)"", TAG_DONE);
    last_term[0] = 0; cat_chosen[0] = 0;
    view_state = view;
    only_installed = 0;
    source_chosen[0] = 0;
    release_chosen = 0;
    SetAttrs(cyc_release, MUIA_NoNotify, TRUE, MUIA_Cycle_Active, 0, TAG_DONE);
    if (cyc_source) SetAttrs(cyc_source, MUIA_NoNotify, TRUE, MUIA_Cycle_Active, 0, TAG_DONE);
    SetAttrs(chk_inst, MUIA_NoNotify, TRUE, MUIA_Selected, FALSE, TAG_DONE);
    page_close();
}

static void rx_show(rexx_msg *m, const rx_req *r)
{
    pm_app *sel;
    /* During an operation the list is the one already read, as when searching. */
    if (busy_now() && !apps.n) { rx_fail(m, RX_RC_WARN, "BUSY wait for the current operation before SHOW"); return; }
    filters_clear(ST_ALL);
    rows_kept = apps.n > 0 && (busy_now() || rows_current());
    refill("", r->package, "arexx show");
    rows_kept = 0;
    sel = selected();
    if (!sel || strcmp(sel->name, r->package)) { rx_fail(m, RX_RC_ERROR, "NOTFOUND %s is not in the catalogue", r->package); return; }
    DoMethod(lst, MUIM_List_Jump, MUIV_List_Jump_Active);
    window_front();
    rx_ok(m, "");
}

/* OUTDATED [SHOW]: the counts and the names as apkg outdated has them. With
   FIELD count or names, only the number or the names of the updates the
   window lists. */
static void rx_outdated(rexx_msg *m, const rx_req *r)
{
    size_t k = 0;
    int i, rc, names = !strcmp(r->field, "names"), count = !strcmp(r->field, "count");
    if (r->field[0] && !names && !count) { rx_fail(m, RX_RC_FAIL, "BADARGS unknown field \"%s\"; fields: count names", r->field); return; }
    if (r->show && (!busy_now() || apps.n)) { filters_clear(ST_UPDATES); rows_kept = apps.n > 0 && (busy_now() || rows_current()); refill("", NULL, "arexx outdated show"); rows_kept = 0; window_front(); }
    else if (r->field[0]) rx_rows();
    if (!r->field[0]) {
        view_fresh();
        rc = pm_view_outdated(root, rxout, sizeof rxout);
        if (rc) rx_fail(m, rc, "%s", rxout); else rx_ok(m, rxout);
        return;
    }
    if (count) { snprintf(rxout, sizeof rxout, "%d", apps.updates + apps.archive_updates); rx_ok(m, rxout); return; }
    rxout[0] = 0;
    for (i = 0; i < apps.n; i++) {
        size_t n = strlen(apps.v[i].name);
        if (apps.v[i].action != PM_ACT_UPDATE) continue;
        if (k + n + 2 > sizeof rxout) { rx_fail(m, RX_RC_ERROR, "TOOLONG the answer does not fit in one ARexx result"); return; }
        if (k) rxout[k++] = ' ';
        memcpy(rxout + k, apps.v[i].name, n + 1); k += n;
    }
    rx_ok(m, rxout);
}

static void rx_start(rexx_msg *m, const rx_req *r)
{
    job_kind kind = r->cmd == RXC_UPDATE ? JOB_COMMON_SOURCES_REFRESH : r->cmd == RXC_INSTALL ? JOB_COMMON_SOURCE_INSTALL :
                    r->cmd == RXC_REMOVE ? JOB_REMOVE : r->cmd == RXC_UPGRADE ? JOB_UPGRADE :
                    r->cmd == RXC_RUN ? JOB_RUN : r->cmd == RXC_VERIFY ? JOB_VERIFY :
                    r->cmd == RXC_UPGRADEALL ? JOB_COMMON_UPGRADE_ALL :
                    r->cmd == RXC_DOWNLOAD ? JOB_ARCHIVE_DOWNLOAD : r->cmd == RXC_EXTRACT ? JOB_ARCHIVE_EXTRACT : JOB_ROLLBACK;
    rx_job *j;
    if (quit_pending || rexx_quit) { rx_fail(m, RX_RC_ERROR, "CLOSING PkgManager is closing"); return; }
    if (busy_now()) {
        rx_job *a = active;
        if (a) rx_fail(m, RX_RC_WARN, "BUSY job %ld (%s%s%s) is %s", a->id, a->op,
                       a->package[0] ? " " : "", a->package, rx_statename(a->state));
        else rx_fail(m, RX_RC_WARN, "BUSY another operation is running");
        return;
    }
    if (kind != JOB_COMMON_SOURCES_REFRESH && kind != JOB_COMMON_UPGRADE_ALL) {
        const pm_app *a;
        rx_rows();
        a = app_named(r->package);
        if (!a || (kind == JOB_COMMON_SOURCE_INSTALL && !a->source[0])) {
            rx_fail(m, RX_RC_ERROR, "NOTFOUND %s %s", r->package,
                    kind == JOB_COMMON_SOURCE_INSTALL ? "is not in the catalogue" : "is neither in the catalogue nor installed");
            return;
        }
        if ((kind == JOB_ARCHIVE_DOWNLOAD || kind == JOB_ARCHIVE_EXTRACT) && !pm_app_can_get(a)) {
            rx_fail(m, RX_RC_ERROR, "NOTALLOWED %s is not an archive of AROS Archives", r->package);
            return;
        }
    }
    snprintf(rxout, sizeof rxout, "%ld", next_job);
    if (!rexx_prepare(m, rxout)) { rx_fail(m, RX_RC_ERROR, "NOMEM no memory for the answer; nothing was started"); return; }
    {
        job_args ja;
        memset(&ja, 0, sizeof ja);
        ja.id = r->package[0] ? r->package : NULL;
        ja.place = r->to;
        j = begin_args(kind, &ja, "arexx");
    }
    if (!j || (j->state == RXJ_FAILED && !strcmp(j->error, "CANNOTSTART"))) { rx_fail(m, RX_RC_ERROR, "CANNOTSTART could not start the worker"); return; }
    rx_ok(m, rxout);
}

/* SOURCES: "on|off signed|unsigned NAME" lines; SOURCE name ON|OFF. */
static void rx_sources(rexx_msg *m)
{
    size_t k = 0;
    int i;
    rx_rows();
    rxout[0] = 0;
    for (i = 0; i <= srcs.n; i++) {
        const pm_source *s = i < srcs.n ? &srcs.v[i] : &arch_src;
        if (s->name[0]) k += (size_t)snprintf(rxout + k, sizeof rxout - k, "%s%s %s %s", k ? "\n" : "", s->enabled ? "on" : "off",
                                              s == &arch_src ? "unsigned" : "signed", s->name);
    }
    rx_ok(m, rxout);
}
static void rx_source(rexx_msg *m, const rx_req *r)
{
    apkg_error *e = NULL;
    apkg_status code;
    char line[400];
    if (busy_now()) { rx_fail(m, RX_RC_WARN, "BUSY wait for the current operation before SOURCE"); return; }
    code = apkg_client_source_enable(root, r->package, r->on, &e);
    if (code == APKG_OK) { sources_changed(r->package, "arexx source"); rx_ok(m, r->on ? "on" : "off"); }
    else {
        err_line("the source was not changed", e, code, line, sizeof line);
        rx_fail(m, RX_RC_ERROR, "%s %s", pm_view_error_code(code, NULL, 0), line);
    }
    apkg_error_free(e);
}

static void rx_jobcmd(rexx_msg *m, const rx_req *r)
{
    rx_job *j = find_job(r->job);
    int i;
    if (!j) {
        if (r->job) rx_fail(m, RX_RC_ERROR, "NOJOB there is no job %ld", r->job);
        else rx_fail(m, RX_RC_ERROR, "NOJOB no job has been started");
        return;
    }
    if (rx_format_job(j, r->field, rxout, sizeof rxout) == -1) {
        rx_fail(m, RX_RC_FAIL, "BADARGS unknown field \"%s\"; fields: %s", r->field, rx_job_fields());
        return;
    }
    if (r->cmd == RXC_WAIT && !rx_final(j->state)) {
        for (i = 0; i < MAXWAITS; i++) if (!waits[i].m) break;
        if (i == MAXWAITS) { rx_fail(m, RX_RC_WARN, "BUSY %d scripts are already waiting", MAXWAITS); return; }
        waits[i].m = m; waits[i].job = j->id;
        snprintf(waits[i].field, sizeof waits[i].field, "%s", r->field);
        logline("arexx wait for job %ld (%s)", j->id, rx_statename(j->state));
        return;
    }
    rx_ok(m, rxout);
}

static void rx_cancel(rexx_msg *m, const rx_req *r)
{
    rx_job *j = find_job(r->job);
    if (!j) { rx_fail(m, RX_RC_ERROR, "NOJOB there is no job %ld", r->job); return; }
    if (rx_final(j->state)) { rx_fail(m, RX_RC_WARN, "FINISHED job %ld is already %s", j->id, rx_statename(j->state)); return; }
    if (j->state == RXJ_CONFIRM) {
        if (!rexx_prepare(m, "declined")) { rx_fail(m, RX_RC_ERROR, "NOMEM no memory for the answer; nothing was done"); return; }
        decline("declined (ARexx CANCEL)"); rx_ok(m, "declined"); return;
    }
    if (j != active || !in_flight || !j->can_cancel) {
        rx_fail(m, RX_RC_WARN, "NOTCANCELLABLE job %ld is in phase %s, which cannot be cancelled",
                j->id, j->phase[0] ? j->phase : "start");
        return;
    }
    if (!rexx_prepare(m, "requested")) { rx_fail(m, RX_RC_ERROR, "NOMEM no memory for the answer; nothing was done"); return; }
    cur.cancel = 1; j->cancel_asked = 1;
    apkg_cancel_request(cur.common_cancel);
    status("Cancelling...");
    rx_ok(m, "requested");
}

static void rexx_dispatch(rexx_msg *m, const char *line)
{
    rx_req r; char err[300];
    log_command(line);
    if (rx_parse(line, &r, err, sizeof err) != RX_RC_OK) { rx_fail(m, RX_RC_FAIL, "%s", err); return; }
    switch (r.cmd) {
    case RXC_VERSION:
        snprintf(rxout, sizeof rxout, "PkgManager %s ARexx %d sha256 %s", PM_VERSION, RX_INTERFACE, self_sha());
        rx_ok(m, rxout); break;
    case RXC_HELP:         rx_ok(m, rx_help()); break;
    case RXC_LIST:         rx_list(m, &r); break;
    case RXC_INFO:         rx_info(m, &r); break;
    case RXC_REQUIREMENTS: rx_requirements(m, &r); break;
    case RXC_SHOW:         rx_show(m, &r); break;
    case RXC_OUTDATED:     rx_outdated(m, &r); break;
    case RXC_UPDATE: case RXC_INSTALL: case RXC_REMOVE: case RXC_UPGRADE: case RXC_ROLLBACK:
    case RXC_RUN: case RXC_VERIFY: case RXC_UPGRADEALL: case RXC_DOWNLOAD: case RXC_EXTRACT:
        rx_start(m, &r); break;
    case RXC_SOURCES:      rx_sources(m); break;
    case RXC_SOURCE:       rx_source(m, &r); break;
    case RXC_JOB: case RXC_WAIT: rx_jobcmd(m, &r); break;
    case RXC_CANCEL:       rx_cancel(m, &r); break;
    case RXC_QUIT:
        if (!rexx_prepare(m, "closing")) { rx_fail(m, RX_RC_ERROR, "NOMEM no memory for the answer; nothing was done"); break; }
        if (confirming) decline("declined (ARexx QUIT)");
        if (in_flight) close_requested(); else rexx_quit = 1;
        rx_ok(m, "closing");
        break;
    case RXC_LASTERROR: {
        char text[600];
        snprintf(text, sizeof text, "%s", rexx_lasterror(m));
        rexx_reply(m, RX_RC_OK, text, REXX_KEEP);
    } break;
    default: rx_fail(m, RX_RC_FAIL, "BADCOMMAND"); break;
    }
}

static void rexx_command(rexx_msg *m, const char *line)
{
    rexx_dispatch(m, line);
    quiet = 0;
}

/* ------------------------------------------------------------------ main */

static Object *help_button(const char *label, const char *help)
{
    Object *o = SimpleButton(label);
    if (o) SetAttrs(o, MUIA_ShortHelp, (IPTR)help, TAG_DONE);
    return o;
}

int ak_unpack_author_archive(const char *, const char *, char[160]);
extern char *(*ak_legacy_describe)(const char *record);
char *ak_day_describe(const char *record);
static int real_main(int argc, char **argv)
{
    ULONG sigs = 0, portsig, rxsig;
    IPTR ret;
    int i, quit = 0;
    const char *rexxlib = NULL;
    static char title[64];
    static const char *prefs_pages[] = { "Software Sources", "System Updates", "Downloads", NULL };

    /* Channel archives may be rebuilt from authors' ZIP and LHA archives,
     * with the readers this program installs apkg 0.8 packages with. */
    apkg_client_unpacker(ak_unpack_author_archive);
    ak_legacy_describe = ak_day_describe;
    apkg_client_own_program("SYS:Packages", PM_VERSION);

    self.wb = argc == 0;
    {
        /* A newer PkgManager in the package "apkg" runs instead of the
           system's (src/apkg/handover.c), as with apkg in a Shell. */
        char newer[PKG_MAXPATH];
        int here = 0, rc = 0;
        for (i = 1; i < argc; i++) here |= !strcmp(argv[i], "--system") || !strcmp(argv[i], "--root") || !strcmp(argv[i], "--after-update");
        if (!here && !self.wb && apkg_client_hand_over("SYS:Packages", "PkgManager", PM_VERSION, &rc)) return rc;
        if (!here && self.wb && apkg_client_newer_program("SYS:Packages", "PkgManager", PM_VERSION, newer, sizeof newer)) {
            struct Library *WorkbenchBase;
            BOOL opened = FALSE;
            BPTR at = Lock((CONST_STRPTR)newer, SHARED_LOCK), in = at ? ParentDir(at) : BNULL;
            /* Never itself, whatever the record says. */
            int self_again = !in || (GetProgramDir() && SameLock(in, GetProgramDir()) == LOCK_SAME);
            if (in) UnLock(in);
            if (at) UnLock(at);
            WorkbenchBase = self_again ? NULL : OpenLibrary((CONST_STRPTR)"workbench.library", 0);
            if (WorkbenchBase) { opened = OpenWorkbenchObjectA((STRPTR)newer, NULL); CloseLibrary(WorkbenchBase); }
            if (opened) return RETURN_OK;
        }
    }
    for (i = 1; i < argc; i++) if (!strcmp(argv[i], "--after-update")) after_update = 1;
    for (i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--log") && i + 1 < argc) {
            snprintf(log_path, sizeof log_path, "%s", argv[++i]);
            logf = fopen(log_path, after_update ? "a" : "w");
        }
        else if (!strcmp(argv[i], "--root") && i + 1 < argc) snprintf(root, sizeof root, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--system-root") && i + 1 < argc) snprintf(sys_root, sizeof sys_root, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--slow") && i + 1 < argc) job_set_slow(atoi(argv[++i]));
        else if (!strcmp(argv[i], "--yes")) auto_yes = 1;
        else if (!strcmp(argv[i], "--no-text-view")) no_view = 1;
        else if (!strcmp(argv[i], "--no-auto")) no_auto = 1;
        else if (!strcmp(argv[i], "--updates") || !strcasecmp(argv[i], "UPDATES")) start_updates = 1;
        else if (!strcmp(argv[i], "--system-updates") || !strcasecmp(argv[i], "SYSTEMUPDATES")) start_sysupdates = 1;
        else if (!strcmp(argv[i], "--rexxlib") && i + 1 < argc) rexxlib = argv[++i];
        else if (!strcmp(argv[i], "--release-from") && i + 1 < argc) su_set_base(argv[++i]);  /* tests */
        else if (!strcmp(argv[i], "--similar") && i + 1 < argc) snprintf(start_similar, sizeof start_similar, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--catalogue") && i + 1 < argc) snprintf(catalogue_url, sizeof catalogue_url, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--test-nomem") && i + 1 < argc) {
            const char *w = argv[++i];
            if (!strcmp(w, "start")) job_test_nomem();
            else if (!strcmp(w, "result")) rexx_test_nomem();
            else if (!strcmp(w, "prepare")) rexx_test_nomem_prepare();
        }

    {
        /* This program's file: what a self-update replaces. */
        char name[256] = "", drawer[PKG_MAXPATH] = "";
        if (!GetProgramName((STRPTR)name, sizeof name) || !name[0]) snprintf(name, sizeof name, "PkgManager");
        if (GetProgramDir() && name_from_lock(GetProgramDir(), drawer, sizeof drawer)) {
            snprintf(self_program, sizeof self_program, "%s", drawer);
            AddPart((STRPTR)self_program, FilePart((STRPTR)name), sizeof self_program);
        }
        /* Said while it runs, so that a self-update knows whether a window
           runs from the drawer it is about to replace, and that the new one
           has started. */
        snprintf(self.program, sizeof self.program, "%s", self_program);
        snprintf(self.drawer, sizeof self.drawer, "%s", drawer);
        self.root = root; self.system_root = sys_root; self.log = log_path;
        self.updates = start_updates;
        self.say = logline;
        su_announce_start(self.drawer, self.nonce, sizeof self.nonce);
        from_package = runs_from_package();
    }
    display_hook.h_Entry = (HOOKFUNC)(APTR)AROS_ASMSYMNAME(display_func);
    src_display_hook.h_Entry = (HOOKFUNC)(APTR)AROS_ASMSYMNAME(src_display_func);

    port = CreateMsgPort();
    if (!port) { su_announce_stop(); return RETURN_FAIL; }
    portsig = 1UL << port->mp_SigBit;

    rexx_open(rexxlib);
    rxsig = rexx_sigmask();
    logline("start PkgManager %s root %s: %s", PM_VERSION, root, rexx_state());
    snprintf(title, sizeof title, "%s", rexx_active() ? "PkgManager" : "PkgManager (no ARexx port)");

    {
        lk_setup ls;
        memset(&ls, 0, sizeof ls);
        ls.status = status_plain;
        ls.log = logline;
        ls.no_view = no_view;
        lk_init(&ls);
    }
    if (!pic_init()) {
        rexx_close("CLOSING PkgManager could not start");
        lk_finish(); lk_free(); DeleteMsgPort(port); su_announce_stop();
        return RETURN_FAIL;
    }
    {
        /* Everything a button does is in the menu too, by name. */
        static struct NewMenu nm[] = {
            { NM_TITLE, (STRPTR)"Project",        NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"About...",       (STRPTR)"?", 0, 0, (APTR)ID_ABOUT },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Quit",           (STRPTR)"Q", 0, 0, (APTR)ID_QUIT },
            { NM_TITLE, (STRPTR)"Catalogue",      NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Refresh",        (STRPTR)"U", 0, 0, (APTR)ID_UPDATE },
            { NM_ITEM,  (STRPTR)"Update all...",  NULL, 0, 0, (APTR)ID_UPGRADEALL },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Similar projects...", (STRPTR)"S", 0, 0, (APTR)ID_SIMILAR },
            { NM_TITLE, (STRPTR)"Package",        NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Details...",     (STRPTR)"D", 0, 0, (APTR)ID_DETAILS },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Install",        (STRPTR)"I", 0, 0, (APTR)ID_INSTALL },
            { NM_ITEM,  (STRPTR)"Install in...",  NULL, 0, 0, (APTR)ID_INSTALL_IN },
            { NM_ITEM,  (STRPTR)"Update",         NULL, 0, 0, (APTR)ID_UPGRADE },
            { NM_ITEM,  (STRPTR)"Testing or experimental release...", NULL, 0, 0, (APTR)ID_PREVIEW },
            { NM_ITEM,  (STRPTR)"Run",            (STRPTR)"R", 0, 0, (APTR)ID_RUN },
            { NM_ITEM,  (STRPTR)"Roll back",      NULL, 0, 0, (APTR)ID_ROLLBACK },
            { NM_ITEM,  (STRPTR)"Verify",         (STRPTR)"V", 0, 0, (APTR)ID_VERIFY },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Open folder",    (STRPTR)"O", 0, 0, (APTR)ID_OPEN },
            { NM_ITEM,  (STRPTR)"Remove",         NULL, 0, 0, (APTR)ID_REMOVE },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Download archive...", NULL, 0, 0, (APTR)ID_GET },
            { NM_ITEM,  (STRPTR)"Extract archive...",   NULL, 0, 0, (APTR)ID_UNPACK },
            { NM_TITLE, (STRPTR)"Settings",       NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Preferences...", (STRPTR)"P", 0, 0, (APTR)ID_PREFS },
            { NM_ITEM,  (STRPTR)"Install locations...", NULL, 0, 0, (APTR)ID_PLACES },
            { NM_ITEM,  (STRPTR)"System Updates...", NULL, 0, 0, (APTR)ID_SYSUPDATES },
            { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
            { NM_ITEM,  (STRPTR)"Set up AROS Packages...", NULL, 0, 0, (APTR)ID_SETUP },
            { NM_END,   NULL,                     NULL, 0, 0, NULL }
        };
        menus = MUI_MakeObject(MUIO_MenustripNM, (IPTR)nm, 0);
    }
    title_font_open();
    pic_icon2 = pic_new(PM_ICON_W, PM_ICON_H, 0, 0, 0);
    for (i = 0; i < PM_SHOTS; i++) pic_car[i] = pic_new(car_w, car_h, 0, 0, 0);
    app = ApplicationObject,
        MUIA_Application_Title,       (IPTR)"PkgManager",
        MUIA_Application_Author,      (IPTR)AROSPKG_AUTHOR,
        MUIA_Application_Version,     (IPTR)"$VER: PkgManager " PM_VERSION " (" PM_DATE ")",
        MUIA_Application_Description, (IPTR)"Finds, installs and updates software",
        MUIA_Application_Base,        (IPTR)"PKGMANAGER",
        SubWindow, (win = WindowObject,
            MUIA_Window_Title, (IPTR)title,
            MUIA_Window_ID,    MAKE_ID('P','K','G','M'),
            MUIA_Window_Menustrip, (IPTR)menus,
            MUIA_Window_LeftEdge, 100, MUIA_Window_TopEdge, 40,
            MUIA_Window_Width, first_width(), MUIA_Window_Height, 560,
            WindowContents, (VGroup,
                Child, (pg_main = PageGroup,
                    /* The list and the selected application under it. */
                    Child, (VGroup,
                        Child, (HGroup,
                            Child, (VGroup,
                                MUIA_HorizWeight, 28,
                                Child, (HGroup,
                                    Child, Label2("Search:"),
                                    Child, (str_search = StringObject,
                                        MUIA_Frame, MUIV_Frame_String,
                                        MUIA_CycleChain, 1,
                                        MUIA_ShortHelp, (IPTR)"Searches names and summaries. Press Return to search.",
                                    End),
                                End),
                                Child, (lst_side = ListviewObject,
                                    MUIA_CycleChain, 1,
                                    MUIA_Listview_List, (lst_sidelist = ListObject,
                                        MUIA_Frame, MUIV_Frame_InputList,
                                    End),
                                End),
                            End),
                            Child, (BalanceObject, End),
                            Child, (VGroup,
                                Child, (HGroup,
                                    Child, (txt_view = name_text()),
                                    Child, HSpace(0),
                                    Child, (chk_inst = ImageObject,
                                        ImageButtonFrame,
                                        MUIA_InputMode,      MUIV_InputMode_Toggle,
                                        MUIA_Image_Spec,     MUII_CheckMark,
                                        MUIA_Image_FreeVert, TRUE,
                                        MUIA_Background,     MUII_ButtonBack,
                                        MUIA_ShowSelState,   FALSE,
                                        MUIA_CycleChain,     1,
                                        MUIA_ShortHelp,      (IPTR)"Show only installed applications.",
                                    End),
                                    Child, Label1("Installed only"),
                                    Child, (btn_upall  = SimpleButton("Update all...")),
                                    Child, (btn_update = SimpleButton("Refresh")),
                                End),
                                Child, (grp_all = HGroup,
                                    MUIA_ShowMe, FALSE,
                                    Child, (grp_release = HGroup,
                                        MUIA_ShowMe, FALSE,
                                        Child, Label1("Release:"),
                                        Child, (cyc_release = CycleObject, ButtonFrame, MUIA_CycleChain, 1,
                                            MUIA_Cycle_Entries, (IPTR)release_entries,
                                            MUIA_ShortHelp, (IPTR)"Filter by release type: Stable, Testing or Experimental.",
                                        End),
                                    End),
                                    Child, (grp_origin = HGroup,
                                    MUIA_ShowMe, FALSE,
                                    Child, Label1("Source:"),
                                    Child, (grp_source = HGroup, Child, (cyc_source = source_cycle()), End),
                                    Child, HSpace(0),
                                    Child, (chk_all = ImageObject,
                                        ImageButtonFrame,
                                        MUIA_InputMode,      MUIV_InputMode_Toggle,
                                        MUIA_Image_Spec,     MUII_CheckMark,
                                        MUIA_Image_FreeVert, TRUE,
                                        MUIA_Background,     MUII_ButtonBack,
                                        MUIA_ShowSelState,   FALSE,
                                        MUIA_CycleChain,     1,
                                        MUIA_ShortHelp,      (IPTR)"Include AROS Archives entries for other systems. They can "
                                                                   "be downloaded or extracted, but not installed.",
                                    End),
                                    Child, Label1("Archives for other systems"),
                                    End),
                                    Child, HSpace(0),
                                End),
                                Child, (lst = ListviewObject,
                                    MUIA_CycleChain, 1,
                                    MUIA_Listview_List, (lst_list = ListObject,
                                        MUIA_Frame,           MUIV_Frame_InputList,
                                        MUIA_List_Format,     (IPTR)",BAR,BAR,BAR,",
                                        MUIA_List_Title,      TRUE,
                                        MUIA_List_DisplayHook, (IPTR)&display_hook,
                                    End),
                                End),
                                Child, (HGroup,
                                    Child, (VGroup,
                                        Child, (txt_name = name_text()),
                                        Child, (txt_facts = TextObject,
                                            MUIA_Font, MUIV_Font_Tiny,
                                            MUIA_Text_Contents, (IPTR)"",
                                            MUIA_Text_SetMin, FALSE,
                                            MUIA_Text_Shorten, MUIV_Text_Shorten_ElideRight,
                                        End),
                                    End),
                                    Child, (VGroup, MUIA_HorizWeight, 0,
                                        Child, VSpace(0),
                                        Child, (HGroup,
                                            Child, (btn_open    = SimpleButton("Open folder")),
                                            Child, (btn_details = SimpleButton("Details...")),
                                            Child, (btn_similar = help_button("Similar...",
                                                "Search the project index by name or description.")),
                                        End),
                                        Child, VSpace(0),
                                    End),
                                End),
                                Child, lk_view(LK_SELECTED, 3, LK_V_FRAME, 64),
                            End),
                        End),
                    End),
                    /* The page of one application. */
                    Child, (VGroup,
                        Child, (HGroup,
                            Child, (btn_back = glyph_button(glyph_back, 12, "Back", "Back to the list")),
                            Child, HSpace(0),
                        End),
                        Child, (grp_head = HGroup,
                            MUIA_Frame, MUIV_Frame_Group,
                            MUIA_Background, MUII_GroupBack,
                            Child, (VGroup, MUIA_HorizWeight, 0,
                                Child, pic_icon2,
                                Child, VSpace(0),
                            End),
                            Child, (VGroup,
                                Child, (txt_name2 = name_text()),
                                Child, (txt_sum2 = summary_text()),
                                Child, (txt_facts2 = TextObject,
                                    MUIA_Font, MUIV_Font_Tiny,
                                    MUIA_Text_Contents, (IPTR)"\n",
                                    MUIA_Text_SetMin, FALSE,
                                    MUIA_Text_Shorten, MUIV_Text_Shorten_ElideRight,
                                End),
                            End),
                            Child, (VGroup, MUIA_HorizWeight, 0,
                                Child, (btn_main2 = main_button()),
                                Child, (HGroup,
                                    Child, (btn_open2   = SimpleButton("Open folder")),
                                    Child, (btn_remove2 = SimpleButton("Remove")),
                                End),
                                Child, (HGroup,
                                    Child, (btn_get2    = help_button("Download...", "Download the archive to a drawer without installing it.")),
                                    Child, (btn_unpack2 = help_button("Extract...", "Extract the archive to a drawer without installing it.")),
                                End),
                                Child, (btn_preview2 = help_button(" ", "Install the newer Testing or Experimental release.")),
                                Child, VSpace(0),
                            End),
                        End),
                        /* The screenshots in a strip, one shown at a time. */
                        Child, (grp_car = ScrollgroupObject,
                            MUIA_ShowMe, FALSE,
                            MUIA_Scrollgroup_FreeVert, FALSE,
                            MUIA_Scrollgroup_FreeHoriz, TRUE,
                            MUIA_FixHeight, car_h + 24,
                            MUIA_Scrollgroup_Contents, (virt_car = VirtgroupObject,
                                MUIA_Group_Horiz, TRUE,
                                MUIA_Group_HorizSpacing, CAR_GAP,
                                Child, pic_car[0], Child, pic_car[1], Child, pic_car[2],
                                Child, pic_car[3], Child, pic_car[4], Child, pic_car[5],
                            End),
                        End),
                        Child, (grp_carnav = HGroup,
                            MUIA_ShowMe, FALSE,
                            Child, (btn_prev = SimpleButton("_Previous")),
                            Child, (txt_caption = TextObject,
                                MUIA_Text_Contents, (IPTR)"",
                                MUIA_Text_SetMin, FALSE,
                                MUIA_HorizWeight, 400,
                            End),
                            Child, (btn_next = SimpleButton("_Next")),
                        End),
                        Child, (reg_page = RegisterGroup(page_titles),
                            MUIA_CycleChain, 1,
                            Child, lk_view(LK_PKGABOUT, 6, LK_V_SCROLL, 72),
                            Child, lk_view(LK_DETAIL, 6, LK_V_SCROLL, 72),
                        End),
                    End),
                End),
                /* In the window only while something runs. */
                Child, (grp_progress = HGroup,
                    MUIA_ShowMe, FALSE,
                    Child, (gauge = pic_bar()),
                    Child, (btn_cancel = SimpleButton("Cancel")),
                End),
                Child, lk_view(LK_STATUS, 2, LK_V_FRAME, 48),
            End),
        End),
        SubWindow, (win_about = WindowObject,
            MUIA_Window_Title, (IPTR)"About PkgManager",
            /* Not PKGA: the size remembered for the About of 0.8 is a row too low. */
            MUIA_Window_ID, MAKE_ID('P','K','G','B'),
            MUIA_Window_Width, 460,
            WindowContents, (VGroup,
                Child, lk_view(LK_ABOUT, 12, 0, 50),
                Child, lk_view(LK_RELEASE, 6, LK_V_FRAME, 46),
                Child, (HGroup,
                    Child, (btn_check = SimpleButton("C_heck for updates")),
                    Child, (btn_selfupdate = SimpleButton("_Update apkg")),
                End),
                Child, (HGroup,
                    Child, (btn_sysupdates = SimpleButton("System Updates...")),
                    Child, (btn_about_close = SimpleButton("Close")),
                End),
            End),
        End),
        SubWindow, (win_confirm = WindowObject,
            MUIA_Window_Title, (IPTR)"PkgManager: Confirm",
            MUIA_Window_ID,    MAKE_ID('P','K','G','C'),
            MUIA_Window_LeftEdge, 200, MUIA_Window_TopEdge, 140,
            MUIA_Window_Width, 580,
            WindowContents, (VGroup,
                Child, lk_view(LK_CONFIRM, 16, LK_V_SCROLL, 64),
                Child, (HGroup,
                    Child, (btn_proceed = SimpleButton("Proceed")),
                    Child, (btn_tech = SimpleButton("_Technical details")),
                    Child, (btn_decline = SimpleButton("_Cancel")),
                End),
            End),
        End),
        SubWindow, (win_prefs = WindowObject,
            MUIA_Window_Title, (IPTR)"PkgManager: Preferences",
            MUIA_Window_ID,    MAKE_ID('P','K','G','P'),
            MUIA_Window_Width, 620,
            WindowContents, (VGroup,
                Child, (reg_prefs = RegisterGroup(prefs_pages),
                    MUIA_CycleChain, 1,
                    Child, (VGroup,
                        Child, (lst_src = ListviewObject,
                            MUIA_CycleChain, 1,
                            MUIA_Listview_List, (lst_srclist = ListObject,
                                MUIA_Frame,           MUIV_Frame_InputList,
                                MUIA_List_Format,     (IPTR)",BAR,BAR,",
                                MUIA_List_Title,      TRUE,
                                MUIA_List_DisplayHook, (IPTR)&src_display_hook,
                            End),
                        End),
                        Child, lk_view(LK_PREFS, 4, LK_V_FRAME, 64),
                        Child, (HGroup,
                            Child, (btn_src_add     = help_button("Add...", "Add a software source.")),
                            Child, (btn_src_remove  = help_button("Remove...", "Remove the selected source. Installed "
                                                                               "applications are kept.")),
                            Child, (btn_src_toggle  = help_button("Enable/Disable", "Enable or disable the selected source.")),
                            Child, (btn_src_refresh = help_button("Refresh", "Download the selected source's catalogue now.")),
                        End),
                    End),
                    Child, (VGroup,
                        /* Room for the longest page (twelve lines): a text
                           object keeps the height it was made with. */
                        Child, (txt_sys = TextObject,
                            TextFrame,
                            MUIA_Background, MUII_TextBack,
                            MUIA_Text_Contents, (IPTR)"\n\n\n\n\n\n\n\n\n\n\n\n",
                            MUIA_Text_PreParse, (IPTR)"\33l",
                            MUIA_Text_SetMin, FALSE,
                        End),
                        Child, VSpace(0),
                        Child, (HGroup,
                            Child, (btn_sys_check = help_button("Check for updates",
                                "Check this system's update source for a newer version.")),
                            Child, (btn_sys_details = help_button("Details...",
                                "The update source's address and channel id, and the command that installs an update.")),
                            Child, HSpace(0),
                        End),
                    End),
                    Child, (VGroup,
                        Child, (txt_dl = TextObject,
                            TextFrame,
                            MUIA_Background, MUII_TextBack,
                            MUIA_Text_Contents, (IPTR)"\n\n\n\n\n",
                            MUIA_Text_PreParse, (IPTR)"\33l",
                            MUIA_Text_SetMin, FALSE,
                        End),
                        Child, VSpace(0),
                        Child, (HGroup,
                            Child, Label2("Keep at most:"),
                            Child, (cyc_dl = CycleObject,
                                MUIA_CycleChain, 1,
                                MUIA_Cycle_Entries, (IPTR)dl_names,
                                MUIA_ShortHelp, (IPTR)"Maximum space for downloaded archives. The least recently "
                                                      "used are removed first.",
                            End),
                            Child, (btn_dl_clear = help_button("Clear", "Remove all downloaded archives. Installed applications and rollback are not affected.")),
                            Child, HSpace(0),
                        End),
                    End),
                End),
                Child, (HGroup,
                    Child, HSpace(0),
                    Child, (btn_prefs_close = SimpleButton("Close")),
                End),
            End),
        End),
        SubWindow, (win_add = WindowObject,
            MUIA_Window_Title, (IPTR)"Add Software Source",
            MUIA_Window_ID,    MAKE_ID('P','K','G','N'),
            MUIA_Window_Width, 460,
            WindowContents, (VGroup,
                Child, (ColGroup(2),
                    Child, Label2("Address:"),
                    Child, (str_add_url = StringObject, MUIA_Frame, MUIV_Frame_String, MUIA_CycleChain, 1,
                        MUIA_String_MaxLen, PM_SOURCE_URL, MUIA_ShortHelp,
                        (IPTR)"The repository's address, for example https://apkg.cc/packages.", End),
                End),
                Child, (grp_add_adv = ColGroup(2),
                    MUIA_ShowMe, FALSE,
                    Child, Label2("Name:"),
                    Child, (str_add_name = StringObject, MUIA_Frame, MUIV_Frame_String, MUIA_CycleChain, 1,
                        MUIA_String_MaxLen, PM_SOURCE_NAME, MUIA_ShortHelp, (IPTR)"A short name for this source.", End),
                    Child, Label2("Channel id:"),
                    Child, (str_add_id = StringObject, MUIA_Frame, MUIV_Frame_String, MUIA_CycleChain, 1,
                        MUIA_String_MaxLen, 33, MUIA_ShortHelp, (IPTR)"32 hexadecimal digits, published with the source.", End),
                End),
                Child, (HGroup,
                    Child, (btn_add_adv = SimpleButton("Advanced...")),
                    Child, HSpace(0),
                    Child, (btn_add_ok = SimpleButton("Continue")),
                    Child, (btn_add_cancel = SimpleButton("Cancel")),
                End),
            End),
        End),
        SubWindow, (win_similar = WindowObject,
            MUIA_Window_Title, (IPTR)"PkgManager: similar projects",
            MUIA_Window_ID,    MAKE_ID('P','K','G','S'),
            MUIA_Window_Width, 620, MUIA_Window_Height, 440,
            WindowContents, (VGroup,
                Child, (HGroup,
                    Child, Label2("Words:"),
                    Child, (str_similar = StringObject, MUIA_Frame, MUIV_Frame_String, MUIA_CycleChain, 1,
                        MUIA_String_MaxLen, PM_SIMILAR_WORDS + 1,
                        MUIA_ShortHelp, (IPTR)"A name or a few words of description.", End),
                    Child, (btn_similar_go = SimpleButton("_Search")),
                End),
                Child, lk_view(LK_SIMILAR, 14, LK_V_SCROLL, 72),
                Child, (HGroup,
                    Child, (txt_similar = TextObject,
                        MUIA_Text_Contents, (IPTR)"",
                        MUIA_Text_SetMin, FALSE,
                        MUIA_Text_Shorten, MUIV_Text_Shorten_ElideRight,
                    End),
                    Child, (btn_similar_close = SimpleButton("Close")),
                End),
            End),
        End),
    End;

    if (!app) { rexx_close("CLOSING PkgManager could not open its window"); lk_finish(); lk_free(); pic_exit(); DeleteMsgPort(port); su_announce_stop(); return RETURN_FAIL; }

    lk_owner(LK_ABOUT, win_about); lk_owner(LK_RELEASE, win_about);
    lk_owner(LK_DETAIL, win); lk_owner(LK_PKGABOUT, win);
    lk_owner(LK_STATUS, win); lk_owner(LK_SELECTED, win); lk_owner(LK_CONFIRM, win_confirm);
    lk_owner(LK_PREFS, win_prefs);
    lk_owner(LK_SIMILAR, win_similar);
    lk_begin(LK_ABOUT);
    lk_add(LK_ABOUT, "\33bPkgManager " PM_VERSION "\33n\n"
           "apkg " APKG_RELEASE ", build " APKG_COMMIT "\n\n" AROSPKG_ABOUT_HEAD "\n", NULL, 0);
    lk_add_field(LK_ABOUT, "Project website", AROSPKG_HOMEPAGE);
    lk_add(LK_ABOUT, "\n\n" AROSPKG_ABOUT_TAIL, NULL, 0);
    lk_end(LK_ABOUT);
    about_text("Not checked for updates.");
    SetAttrs(btn_selfupdate, MUIA_Disabled, TRUE, MUIA_ShortHelp,
             (IPTR)"Install the available update of apkg and PkgManager.", TAG_DONE);

#define NOTIFY_PRESS(o, id) DoMethod(o, MUIM_Notify, MUIA_Pressed, FALSE, (IPTR)app, 2, MUIM_Application_ReturnID, id)
    DoMethod(win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, MUIV_Application_ReturnID_Quit);
    DoMethod(str_search, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SEARCH);
    DoMethod(lst_side, MUIM_Notify, MUIA_List_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_FILTER);
    DoMethod(chk_all, MUIM_Notify, MUIA_Selected, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ALLSYS);
    DoMethod(cyc_source, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SOURCE);
    DoMethod(chk_inst, MUIM_Notify, MUIA_Selected, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ONLYINST);
    /* Both on the list itself, not on the view around it. */
    DoMethod(lst_list, MUIM_Notify, MUIA_Listview_ClickColumn, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ROWCLICK);
    DoMethod(lst_list, MUIM_Notify, MUIA_Listview_DoubleClick, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ROWDOUBLE);
    DoMethod(lst, MUIM_Notify, MUIA_List_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SELECT);
    NOTIFY_PRESS(btn_about_close, ID_ABOUT_CLOSE);
    NOTIFY_PRESS(btn_sysupdates, ID_SYSUPDATES);
    NOTIFY_PRESS(btn_check, ID_CHECK);
    NOTIFY_PRESS(btn_selfupdate, ID_SELFUPDATE);
    DoMethod(win_about, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ABOUT_CLOSE);
    NOTIFY_PRESS(btn_main2, ID_MAIN);
    NOTIFY_PRESS(btn_remove2, ID_REMOVE);
    NOTIFY_PRESS(btn_open, ID_OPEN);
    NOTIFY_PRESS(btn_open2, ID_OPEN);
    NOTIFY_PRESS(btn_get2, ID_GET);
    NOTIFY_PRESS(btn_unpack2, ID_UNPACK);
    NOTIFY_PRESS(btn_preview2, ID_PREVIEW);
    DoMethod(cyc_release, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_RELEASE);
    NOTIFY_PRESS(btn_details, ID_DETAILS);
    NOTIFY_PRESS(btn_upall, ID_UPGRADEALL);
    NOTIFY_PRESS(btn_update, ID_UPDATE);
    SetAttrs(btn_upall,  MUIA_HorizWeight, 0, MUIA_ShortHelp, (IPTR)"Update all installed applications.", TAG_DONE);
    SetAttrs(btn_update, MUIA_HorizWeight, 0, MUIA_ShortHelp, (IPTR)"Download the current catalogues of all enabled sources.", TAG_DONE);
    NOTIFY_PRESS(btn_back, ID_BACK);
    NOTIFY_PRESS(btn_cancel, ID_CANCEL);
    NOTIFY_PRESS(btn_proceed, ID_PROCEED);
    NOTIFY_PRESS(btn_decline, ID_DECLINE);
    NOTIFY_PRESS(btn_tech, ID_TECH);
    NOTIFY_PRESS(btn_prev, ID_PREV);
    NOTIFY_PRESS(btn_next, ID_NEXT);
    SetAttrs(btn_tech, MUIA_ShortHelp, (IPTR)"Show every file, size and checksum.", TAG_DONE);
    /* Esc is Zune's window-close key: in the confirmation it declines. */
    DoMethod(win_confirm, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_DECLINE);
    DoMethod(win_prefs, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_PREFS_CLOSE);
    NOTIFY_PRESS(btn_prefs_close, ID_PREFS_CLOSE);
    DoMethod(lst_src, MUIM_Notify, MUIA_List_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SRC_SELECT);
    DoMethod(lst_srclist, MUIM_Notify, MUIA_Listview_ClickColumn, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SRC_CLICK);
    /* Return on a row, or a double click, enables or disables it. */
    DoMethod(lst_srclist, MUIM_Notify, MUIA_Listview_DoubleClick, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SRC_DOUBLE);
    NOTIFY_PRESS(btn_src_add, ID_SRC_ADD);
    NOTIFY_PRESS(btn_src_remove, ID_SRC_REMOVE);
    NOTIFY_PRESS(btn_src_toggle, ID_SRC_TOGGLE);
    NOTIFY_PRESS(btn_src_refresh, ID_SRC_REFRESH);
    NOTIFY_PRESS(btn_sys_check, ID_SYS_CHECK);
    DoMethod(cyc_dl, MUIM_Notify, MUIA_Cycle_Active, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_DL_LIMIT);
    NOTIFY_PRESS(btn_dl_clear, ID_DL_CLEAR);
    NOTIFY_PRESS(btn_sys_details, ID_SYS_DETAILS);
    NOTIFY_PRESS(btn_add_adv, ID_ADD_ADVANCED);
    /* Add: Return moves to the next field and adds from the last; Esc or
       Cancel leaves without a change. */
    NOTIFY_PRESS(btn_add_ok, ID_ADD_OK);
    NOTIFY_PRESS(btn_add_cancel, ID_ADD_CANCEL);
    DoMethod(win_add, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ADD_CANCEL);
    DoMethod(str_add_url, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ADD_OK);
    DoMethod(str_add_name, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, (IPTR)win_add, 3, MUIM_Set, MUIA_Window_ActiveObject, (IPTR)str_add_id);
    DoMethod(str_add_id, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_ADD_OK);
    /* Similar projects: Return in the field searches, as the button does. */
    /* The button is there when an index was chosen; the menu item says how. */
    SetAttrs(btn_similar, MUIA_ShowMe, getenv("APKG_DISCOVER") != NULL, TAG_DONE);
    NOTIFY_PRESS(btn_similar, ID_SIMILAR);
    NOTIFY_PRESS(btn_similar_go, ID_SIMILAR_GO);
    NOTIFY_PRESS(btn_similar_close, ID_SIMILAR_CLOSE);
    DoMethod(str_similar, MUIM_Notify, MUIA_String_Acknowledge, MUIV_EveryTime, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SIMILAR_GO);
    DoMethod(win_similar, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (IPTR)app, 2, MUIM_Application_ReturnID, ID_SIMILAR_CLOSE);
    SetAttrs(btn_similar_go, MUIA_HorizWeight, 0, TAG_DONE);
    SetAttrs(btn_similar_close, MUIA_HorizWeight, 0, TAG_DONE);
#undef NOTIFY_PRESS

    SetAttrs(btn_cancel, MUIA_Disabled, TRUE, MUIA_HorizWeight, 0, TAG_DONE);
    tick_open();
    SetAttrs(win, MUIA_Window_Open, TRUE, TAG_DONE);
    if (start_updates) view_state = ST_UPDATES;
    present_load();
    refill("", NULL, start_updates ? "start updates" : "start");
    /* At the start: enabled sources without an index, or with one older
       than two weeks, are fetched, and the catalogue's pictures and dates
       after them; else those alone when there are none or they are a week
       old. Not under --yes or --no-auto. */
    su_at_start();
    if (su_handed_off) quit = 1;
    else if (start_sysupdates) {
        SetAttrs(win_prefs, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
        prefs_fill(NULL);
        SetAttrs(reg_prefs, MUIA_Group_ActivePage, 1, TAG_DONE);
    } else
        first_run_offer();
    if (!auto_yes && !no_auto && !busy_now() && !su_handed_off && !strcmp(apps_state, "ready") && pm_sources_stale(&srcs, now_utc())) {
        logline("sources stale or not fetched: refreshing at start");
        begin(JOB_COMMON_SOURCES_REFRESH, NULL, "start");
    } else if (!auto_yes && !no_auto && !busy_now() && !su_handed_off && srcs.n) {
        long long age = pm_media_age(root, now_utc());
        if (age < 0 || age > PM_CATALOGUE_DAYS * 86400LL) {
            logline("pictures and dates %s: fetching at start", age < 0 ? "not here" : "old");
            begin(JOB_PRESENT_FETCH, NULL, "start");
        }
    }

    /* --similar WORDS: the similar-projects window, asking at once. */
    if (start_similar[0]) similar_open(start_similar, 1);

    while (!quit) {
        ret = DoMethod(app, MUIM_Application_NewInput, (IPTR)&sigs);
        if (ret == MUIV_Application_ReturnID_Quit || ret == ID_QUIT) {
            if (confirming) decline("declined (window closed)");
            if (in_flight) close_requested(); else break;
        }
        switch (ret) {
        case ID_ABOUT: {
            /* About has the button only where apkg has something to say or to
               do; the page itself stays in the menu and says why. */
            pm_system_facts f;
            SetAttrs(btn_sysupdates, MUIA_ShowMe, sys_facts(&f) != PM_SYS_UNREGISTERED, TAG_DONE);
            SetAttrs(win_about, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
        } break;
        case ID_CHECK: if (!busy_now()) { logline("check for a newer version pressed"); begin(JOB_CHECK_RELEASE, NULL, "window"); } break;
        case ID_SELFUPDATE: logline("update pressed"); su_begin(); break;
        case ID_ABOUT_CLOSE: SetAttrs(win_about, MUIA_Window_Open, FALSE, TAG_DONE); break;
        case ID_PREFS:
            SetAttrs(win_prefs, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
            prefs_fill(NULL);
            SetAttrs(win_prefs, MUIA_Window_ActiveObject, (IPTR)lst_src, TAG_DONE);
            break;
        case ID_PREFS_CLOSE:
            SetAttrs(win_add, MUIA_Window_Open, FALSE, TAG_DONE);
            SetAttrs(win_prefs, MUIA_Window_Open, FALSE, TAG_DONE);
            break;
        case ID_SRC_SELECT: src_show(); break;
        case ID_SRC_CLICK: {
            /* A click on the box toggles it at once. */
            IPTR col = 0;
            GetAttr(MUIA_Listview_ClickColumn, lst_srclist, &col);
            if ((LONG)col == 0) { src_toggle(); box_clicked = time(NULL); }
        } break;
        case ID_SRC_DOUBLE:
            /* Return or a double click on the row; a double click on the
               box was two clicks there and is not a third. */
            if (time(NULL) - box_clicked > 1) src_toggle();
            break;
        case ID_SRC_TOGGLE: src_toggle(); break;
        case ID_SRC_ADD: add_open(); break;
        case ID_SRC_REMOVE: src_remove(); break;
        case ID_SRC_REFRESH: { pm_source *s = src_selected(); if (s && !busy_now()) begin(JOB_COMMON_SOURCES_REFRESH, s->name, "window"); } break;
        case ID_SYS_CHECK: sys_check_start(); break;
        case ID_DL_LIMIT: dl_change(0); break;
        case ID_DL_CLEAR: dl_change(1); break;
        case ID_SYS_DETAILS: sys_details(); break;
        case ID_ADD_ADVANCED: add_by_address = !add_by_address; add_show_mode(); break;
        case ID_SETUP: setup_start(); break;
        case ID_ADD_OK: add_ok(); break;
        case ID_ADD_CANCEL: SetAttrs(win_add, MUIA_Window_Open, FALSE, TAG_DONE); break;
        case ID_SIMILAR: similar_open(NULL, 0); break;
        case ID_SIMILAR_GO: similar_go("window"); break;
        case ID_SIMILAR_CLOSE: SetAttrs(win_similar, MUIA_Window_Open, FALSE, TAG_DONE); break;
        case ID_SEARCH: search_acknowledged(); break;
        case ID_FILTER: {
            IPTR a = (IPTR)MUIV_List_Active_Off;
            char want_cat[32] = "";
            int want_view = ST_ALL;
            GetAttr(MUIA_List_Active, lst_side, &a);
            if ((LONG)a == MUIV_List_Active_Off) break;
            if ((LONG)a >= SIDE_FIRST_CAT && (LONG)a - SIDE_FIRST_CAT < cat_count)
                snprintf(want_cat, sizeof want_cat, "%s", cat_names[a - SIDE_FIRST_CAT]);
            else want_view = (LONG)a < SIDE_VIEWS ? (int)a : ST_ALL;
            /* Only a choice that differs is one: refill sets the row too. */
            if (!strcmp(want_cat, cat_chosen) && want_view == view_state) break;
            snprintf(cat_chosen, sizeof cat_chosen, "%s", want_cat);
            view_state = want_view;
            relist_keep("filter");
        } break;
        case ID_ONLYINST: {
            IPTR on = 0;
            GetAttr(MUIA_Selected, chk_inst, &on);
            if (!!on == only_installed) break;
            only_installed = !!on;
            relist_keep("installed only");
        } break;
        case ID_SELECT:  show_detail(); break;
        case ID_DETAILS: page_open(-1); break;
        case ID_ROWDOUBLE: {
            /* Return or a double click opens the row's page, except on its
               button, where it was two presses of that button. */
            IPTR col = 0;
            GetAttr(MUIA_Listview_ClickColumn, lst_list, &col);
            if ((LONG)col != ACTION_COLUMN) page_open(-1);
        } break;
        case ID_ROWCLICK: {
            IPTR col = 0;
            GetAttr(MUIA_Listview_ClickColumn, lst_list, &col);
            if ((LONG)col == ACTION_COLUMN && selected() && (!busy_now() || may_queue())) {
                pm_rowdoes does;
                show_detail();
                if (pm_queue_has(&queue, selected()->name)) { unqueue(selected()); break; }
                does = pm_row_does(selected());
                if (busy_now() && does != PM_ROW_INSTALL && does != PM_ROW_UPDATE) break;
                /* An installed application is started; without a program to
                   start its drawer is opened. */
                if (pm_row_does(selected()) == PM_ROW_PAGE) page_open(-1);
                else if (main_action) DoMethod(app, MUIM_Application_ReturnID, main_action);
                else page_open(0);      /* its page says why it cannot */
            }
        } break;
        case ID_BACK:    page_close(); break;
        case ID_MAIN:    if (main_action) DoMethod(app, MUIM_Application_ReturnID, main_action); break;
        case ID_UPDATE:  if (!busy_now()) begin(JOB_COMMON_SOURCES_REFRESH, NULL, "window"); break;
        case ID_UPGRADEALL:
            if (busy_now()) break;
            if (apps.archive_updates) upall_queue_archives();
            if (apps.updates) begin(JOB_COMMON_UPGRADE_ALL, NULL, "window");
            break;
        case ID_INSTALL: { pm_app *a = selected(); if (a && can.install) ask_for(PM_Q_INSTALL, a, NULL); } break;
        case ID_INSTALL_IN: install_in(); break;
        case ID_GET: archive_get(JOB_ARCHIVE_DOWNLOAD); break;
        case ID_UNPACK: archive_get(JOB_ARCHIVE_EXTRACT); break;
        case ID_PREVIEW: take_preview(); break;
        case ID_RELEASE: {
            IPTR at = 0;
            GetAttr(MUIA_Cycle_Active, cyc_release, &at);
            if ((LONG)at < 0 || at > 4 || (int)at == release_chosen) break;
            release_chosen = (int)at;
            relist_keep("release filter");
        } break;
        case ID_SOURCE: {
            IPTR at = 0;
            GetAttr(MUIA_Cycle_Active, cyc_source, &at);
            if ((LONG)at < 0 || (LONG)at > PM_SOURCES_MAX || !source_entries[at]) break;
            if (!strcmp(source_chosen, at ? source_names[at] : "")) break;
            snprintf(source_chosen, sizeof source_chosen, "%s", at ? source_names[at] : "");
            relist_keep("source filter");
        } break;
        case ID_ALLSYS: {
            IPTR on = 0;
            GetAttr(MUIA_Selected, chk_all, &on);
            if (!!on == all_systems) break;
            all_systems = !!on;
            refill_keep("all systems");
        } break;
        case ID_PLACES: places_settings(); break;
        case ID_UPGRADE: { pm_app *a = selected(); if (a && can.upgrade) ask_for(PM_Q_UPDATE, a, NULL); } break;
        case ID_REMOVE:  { pm_app *a = selected(); if (a && can.remove) ask_for(PM_Q_REMOVE, a, NULL); } break;
        case ID_UNQUEUE: unqueue(selected()); break;
        case ID_OPEN:    { pm_app *a = selected(); if (a && can.open) open_folder(a->name); } break;
        case ID_RUN:     { pm_app *a = selected(); if (a && can.run) begin(JOB_RUN, a->name, "window"); } break;
        case ID_VERIFY:  { pm_app *a = selected(); if (a && can.verify) begin(JOB_VERIFY, a->name, "window"); } break;
        case ID_ROLLBACK:{ pm_app *a = selected(); if (a && can.rollback) begin(JOB_ROLLBACK, a->name, "window"); } break;
        case ID_SYSUPDATES:
            SetAttrs(win_about, MUIA_Window_Open, FALSE, TAG_DONE);
            SetAttrs(win_prefs, MUIA_Window_Open, TRUE, MUIA_Window_Activate, TRUE, TAG_DONE);
            prefs_fill(NULL);
            SetAttrs(reg_prefs, MUIA_Group_ActivePage, 1, TAG_DONE);
            break;
        case ID_CANCEL:
            if (in_flight && queue.n && !auto_yes) {
                long seq = cur.seq;
                LONG said = MUI_Request(app, win, 0, (STRPTR)"Cancel", (STRPTR)"_Stop this one|Stop _all|_Continue",
                                        (STRPTR)"Stop the current operation?\n\nOperations in the queue: %ld", (IPTR)queue.n);
                if (!said || !in_flight || cur.seq != seq) break;
                if (said == 2) queue.n = 0;
            }
            if (in_flight) {
                cur.cancel = 1;
                apkg_cancel_request(cur.common_cancel);
                if (active) active->cancel_asked = 1;
                status("Cancelling...");
            }
            break;
        case ID_PROCEED: proceed("confirmed"); break;
        case ID_DECLINE: decline("declined"); break;
        case ID_TECH:    if (confirming && confirm_readable) { confirm_tech = !confirm_tech; confirm_show(); } break;
        case ID_PREV:    show_shot(shot_now - 1); break;
        case ID_NEXT:    show_shot(shot_now + 1); break;
        }
        if (su_handed_off) break;
        if (sigs) {
            sigs = Wait(sigs | portsig | rxsig | lk_signal() | tick_signal() | SIGBREAKF_CTRL_C);
            if (sigs & SIGBREAKF_CTRL_C) {
                if (confirming) decline("declined (break)");
                if (in_flight) close_requested(); else break;
            }
            if (sigs & portsig) {
                pm_msg *m;
                while ((m = (pm_msg *)GetMsg(port))) { if (on_message(m)) quit = 1; FreeVec(m); }
                progress_show();
            }
            if (sigs & tick_signal()) progress_show();
            if (sigs & rxsig) rexx_poll(rexx_command);
            if (sigs & lk_signal()) lk_poll();
        }
        queue_step();
        if (!busy_now()) progress_row(0);
        /* The summary column is sized to the list's width, so a window that
           changed size has its rows made again, once for each size. */
        if (row_list_width && list_rows_width() > 0 && list_rows_width() != row_list_width && !busy_now()) {
            relist_keep("resize");
            row_list_width = list_rows_width();
        }
        if (rexx_quit && !busy_now()) break;
    }

    /* The worker's last message says the operation ended; the code it ran
       is unloaded only once the worker is gone. */
    logline("worker gone %ld ms after done", job_wait_gone(3000, still_waiting));
    {
        pm_msg *pending;
        while ((pending = (pm_msg *)GetMsg(port))) {
            FreeVec(pending->common_preview); FreeVec(pending->common_record);
            FreeVec(pending->common_catalogue); FreeVec(pending->listing);
            FreeVec(pending);
        }
    }
    for (i = 0; i < MAXWAITS; i++)
        if (waits[i].m) { rexx_reply(waits[i].m, RX_RC_ERROR, NULL, "CLOSING PkgManager has quit"); waits[i].m = NULL; }
    rexx_close("CLOSING PkgManager has quit");
    row_images_free();
    if (side_badge) DoMethod(lst_sidelist, MUIM_List_DeleteImage, (IPTR)side_badge);
    if (side_badgeobj) MUI_DisposeObject(side_badgeobj);
    if (src_on) DoMethod(lst_srclist, MUIM_List_DeleteImage, (IPTR)src_on);
    if (src_off) DoMethod(lst_srclist, MUIM_List_DeleteImage, (IPTR)src_off);
    if (src_onobj) MUI_DisposeObject(src_onobj);
    if (src_offobj) MUI_DisposeObject(src_offobj);
    MUI_DisposeObject(app);
    tick_close();
    lk_finish();
    lk_free();
    pic_exit();
    if (title_font) CloseFont(title_font);
    FreeVec(common_preview_text);
    FreeVec(last_verify.text);
    apkg_cancel_free(cur.common_cancel);
    free(upall_names);
    free(upall_roots);
    pm_places_free(&places);
    free(confirm_readable);
    pm_present_free(&pres);
    pm_apps_free(&apps);
    DeleteMsgPort(port);
    su_announce_stop();
    logline("quit");
    if (logf) fclose(logf);
    return RETURN_OK;
}

int main(int argc, char **argv)
{
    /* An install place on a volume that is away is shown as such; DOS does not
       ask for the disk. From a Shell the process is the Shell's. */
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR asks = me->pr_WindowPtr;
    int rc;
    me->pr_WindowPtr = (APTR)-1;
    rc = pkg_run_with_stack(real_main, argc, argv);
    me->pr_WindowPtr = asks;
    return rc;
}
