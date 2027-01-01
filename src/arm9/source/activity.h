#pragma once
#include <stdbool.h>
#include <stdio.h>
#include "../../common/activity_record.h"
#ifndef ACTIVITY_LOG
#define ACTIVITY_LOG "/OpenDSi/activity.v1"
#endif
#ifndef ACTIVITY_PENDING
#define ACTIVITY_PENDING "/OpenDSi/activity.pending"
#endif
extern bool activity_track_nds;
// Pending record survives a power cycle. The card engine updates its sector.
bool activity_begin(unsigned kind, const char *path, const char *title);
bool activity_begin_slot(const char *self_path, const char code[5], const char *title);
// Canonical identity: DSPI and WRFU firmware share DSPI, original carts use game code.
void activity_slot_code(const char *gamecode, const char *header, const char *banner, char code[5]);
void activity_game_key(const activity_record_t *record, char *out, size_t size);
bool activity_link_rom(const char *path,const uint8_t hash[32]);
bool activity_remove_game(unsigned kind, const char *key, const char *path);
bool activity_slot_icon_stage(const uint16_t pixels[1024]);
bool activity_slot_icon_read(const char *key, uint16_t pixels[1024]);
void activity_finish(uint32_t seconds);
void activity_checkpoint(uint32_t seconds);
void activity_cancel(void);
void activity_recover(void);
bool activity_pending(activity_record_t *record);
bool activity_valid(const activity_record_t *r);
uint32_t activity_nds_begin(const char *path, bool card_engine, void *buffer);
