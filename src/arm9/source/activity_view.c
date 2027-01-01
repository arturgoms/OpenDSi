#include "activity_view.h"
#include "activity.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef __arm__
#define COLD __attribute__((noinline, section(".latez")))
#else
#define COLD
#endif

COLD void activity_view_free(activity_view_t *view)
{
    free(view->games);
    memset(view, 0, sizeof(*view));
}

COLD static activity_game_t *find_game(activity_view_t *view, const activity_record_t *r)
{
    char key[256];
    activity_game_key(r, key, sizeof(key));
    bool nds_family = r->kind == ACT_NDS || r->kind == ACT_EXTERNAL;
    for (size_t i = 0; i < view->count; i++) {
        activity_game_t *g = view->games + i;
        bool same_kind = nds_family ? (g->kind == ACT_NDS || g->kind == ACT_EXTERNAL) : g->kind == r->kind;
        bool same_identity = !strcmp(g->key, key);
        // The same ROM can have legacy path-keyed records and newer sampled
        // identity records. Keep them in one visible game entry when their
        // exact SD path matches, so the Activity Log and browser card agree.
        bool same_path = r->kind != ACT_SLOT && g->kind != ACT_SLOT && !strcmp(g->path, r->path);
        if (same_kind && (same_identity || same_path)) {
            uint64_t end = (uint64_t)r->started + r->seconds;
            if (r->kind != ACT_SLOT && end >= g->last)
                snprintf(g->path, sizeof(g->path), "%s", r->path);
            return g;
        }
    }
    if (view->count == view->capacity) {
        size_t cap = view->capacity ? view->capacity * 2 : 16;
        if (cap > SIZE_MAX / sizeof(*view->games)) { view->partial = true; return NULL; }
        activity_game_t *next = realloc(view->games, cap * sizeof(*next));
        if (!next) { view->partial = true; return NULL; }
        view->games = next;
        view->capacity = cap;
    }
    activity_game_t *g = view->games + view->count++;
    memset(g, 0, sizeof(*g));
    g->kind = nds_family ? ACT_NDS : r->kind;
    snprintf(g->key,sizeof(g->key),"%s",key);
    snprintf(g->path, sizeof(g->path), "%s", r->kind==ACT_SLOT?key:r->path);
    snprintf(g->title, sizeof(g->title), "%s", r->title);
    g->first = r->started;
    return g;
}

// Allocate sessions spanning midnight to each date by actual overlap.
COLD static uint32_t overlap(const activity_record_t *r, uint32_t day)
{
    uint64_t end = (uint64_t)r->started + r->seconds;
    uint64_t from = r->started > day ? r->started : day;
    uint64_t until = end < (uint64_t)day + ACT_DAY_SECONDS ? end : (uint64_t)day + ACT_DAY_SECONDS;
    return until > from ? (uint32_t)(until - from) : 0;
}

typedef struct { uint32_t day; uint64_t seconds; } played_day_t;
COLD static bool add_day(played_day_t **days, size_t *count, size_t *capacity, uint32_t day, uint32_t seconds)
{
    size_t lo = 0, hi = *count;
    while (lo < hi) { size_t mid = lo + (hi - lo) / 2; if ((*days)[mid].day < day) lo = mid + 1; else hi = mid; }
    if (lo < *count && (*days)[lo].day == day) { (*days)[lo].seconds += seconds; return true; }
    if (*count == *capacity) {
        size_t cap = *capacity ? *capacity * 2 : 32;
        played_day_t *next = realloc(*days, cap * sizeof(*next));
        if (!next) return false;
        *days = next; *capacity = cap;
    }
    memmove(*days + lo + 1, *days + lo, (*count - lo) * sizeof(**days));
    (*days)[lo] = (played_day_t){day, seconds}; (*count)++;
    return true;
}

COLD void activity_view_load_tick(activity_view_t *view, uint32_t day, bool (*tick)(void))
{
    activity_view_free(view);
    FILE *f = fopen(ACTIVITY_LOG, "rb");
    if (!f) return;
    static activity_record_t r, previous;
    bool have_previous = false;
    played_day_t *days = NULL;
    size_t day_count = 0, day_capacity = 0;
    uint32_t first_day = day >= (ACT_GRAPH_DAYS - 1) * ACT_DAY_SECONDS ? day - (ACT_GRAPH_DAYS - 1) * ACT_DAY_SECONDS : 0;
    unsigned tick_records = 0;
    while (fread(&r, sizeof(r), 1, f) == 1) {
        if (tick && ++tick_records >= 32) {
            tick_records = 0;
            if (!tick()) { view->partial = true; break; }
        }
        if (!activity_valid(&r) || r.state == ACT_PENDING) continue;
        if (have_previous && previous.id == r.id && previous.started == r.started && !strcmp(previous.path, r.path)) continue;
        previous = r;
        have_previous = true;
        if (!day) {
            // Count launch-only sessions too; an exact midnight end does not add a day.
            uint64_t end = (uint64_t)r.started + r.seconds;
            uint64_t last = r.seconds ? end - 1 : r.started;
            if (last > UINT32_MAX) last = UINT32_MAX;
            for (uint64_t date = r.started / ACT_DAY_SECONDS * (uint64_t)ACT_DAY_SECONDS;
                 date <= last; date += ACT_DAY_SECONDS) {
                if (!add_day(&days, &day_count, &day_capacity, (uint32_t)date, overlap(&r, (uint32_t)date))) {
                    view->partial = true; break;
                }
            }
        }
        uint32_t seconds = day ? overlap(&r, day) : r.seconds;
        if (day) {
            for (unsigned i = 0; i < ACT_GRAPH_DAYS; i++) view->graph[i] += overlap(&r, first_day + i * ACT_DAY_SECONDS);
            // A session lasting less than one measured second still counts as a launch.
            if (!seconds && (r.seconds || r.started / ACT_DAY_SECONDS != day / ACT_DAY_SECONDS)) continue;
        }
        view->total += seconds;
        activity_game_t *g = find_game(view, &r);
        if (!g) continue;
        g->total += seconds;
        g->plays++;
        if (r.started < g->first) g->first = r.started;
        uint64_t end = (uint64_t)r.started + r.seconds;
        uint32_t last = end > UINT32_MAX ? UINT32_MAX : (uint32_t)end;
        if (r.title[0] && (!g->title[0] || (g->kind == ACT_SLOT && last >= g->last)))
            snprintf(g->title, sizeof(g->title), "%s", r.title);
        if (last > g->last) g->last = last;
    }
    if (tick && tick_records && !view->partial && !tick()) view->partial = true;
    fclose(f);
    uint32_t streak = 0;
    for (size_t i = 0; i < day_count; i++) {
        streak = i && days[i].day - days[i - 1].day == ACT_DAY_SECONDS ? streak + 1 : 1;
        if (streak > view->longest_streak) view->longest_streak = streak;
        // A tie goes to the most recent day.
        if (days[i].seconds >= view->best_day_seconds) {
            view->best_day_seconds = days[i].seconds; view->best_day = days[i].day;
        }
    }
    free(days);
}

COLD void activity_view_load(activity_view_t *view, uint32_t day)
{
    activity_view_load_tick(view, day, NULL);
}

static int current_order;
COLD static const char *game_name(const activity_game_t *g)
{
    if (g->title[0]) return g->title;
    const char *name = strrchr(g->path, '/');
    return name ? name + 1 : g->path;
}

COLD static int compare_games(const void *pa, const void *pb)
{
    const activity_game_t *a = pa, *b = pb;
    uint64_t x = a->total, y = b->total;
    switch (current_order) {
    case ACT_ORDER_LAST: x = a->last; y = b->last; break;
    case ACT_ORDER_PLAYS: x = a->plays; y = b->plays; break;
    case ACT_ORDER_AVERAGE: x = a->plays ? a->total / a->plays : 0; y = b->plays ? b->total / b->plays : 0; break;
    case ACT_ORDER_FIRST: x = b->first; y = a->first; break;
    case ACT_ORDER_NAME: x = y = 0; break;
    default: break;
    }
    if (x != y) return x > y ? -1 : 1;
    int cmp = strcasecmp(game_name(a), game_name(b));
    return cmp ? cmp : strcmp(a->path, b->path);
}

COLD void activity_view_sort(activity_view_t *view, int order)
{
    current_order = order;
    if (view->count > 1) qsort(view->games, view->count, sizeof(*view->games), compare_games);
}

COLD const char *activity_order_name(int order)
{
    static const char *const names[] = {"By play time", "By last played", "By times played", "By average time", "By first played", "By name"};
    return names[order >= 0 && order < ACT_ORDER_COUNT ? order : 0];
}
