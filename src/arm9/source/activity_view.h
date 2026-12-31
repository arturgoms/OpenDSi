#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "../../common/activity_record.h"

#define ACT_DAY_SECONDS 86400u
#define ACT_GRAPH_DAYS 7

typedef struct {
    char path[256], title[128], key[256];
    unsigned kind, plays;
    uint64_t total;
    uint32_t first, last;
} activity_game_t;

typedef struct {
    activity_game_t *games;
    size_t count, capacity;
    uint64_t total, graph[ACT_GRAPH_DAYS];
    uint64_t best_day_seconds;
    uint32_t best_day, longest_streak;
    bool partial;
} activity_view_t;

enum { ACT_ORDER_TIME, ACT_ORDER_LAST, ACT_ORDER_PLAYS, ACT_ORDER_AVERAGE, ACT_ORDER_FIRST, ACT_ORDER_NAME, ACT_ORDER_COUNT };
// day == 0: complete library. Otherwise local RTC midnight in seconds.
void activity_view_load(activity_view_t *view, uint32_t day);
void activity_view_load_tick(activity_view_t *view, uint32_t day, bool (*tick)(void));
void activity_view_sort(activity_view_t *view, int order);
void activity_view_free(activity_view_t *view);
const char *activity_order_name(int order);
