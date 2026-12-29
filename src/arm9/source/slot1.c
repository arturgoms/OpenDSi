// Read-only NTR cartridge initialization, adapted from TWiLightMenu
// universal/source/read_card.c and encryption.c (NitroHax, Michael Chishm
// Chisholm, copyright 2008, GPL-3.0-or-later). No save commands are used.
#include <nds.h>
#include <stdlib.h>
#include <string.h>
#include "slot1.h"
#include "slot1_key.h"
#include "telemetry.h"
#include "crash.h"

#define COLD __attribute__((noinline, section(".latez")))
#define FLAGS (CARD_nRESET | CARD_CLK_SLOW | CARD_DELAY1(0x1fff) | CARD_DELAY2(0x3f))

typedef struct {
    u32 key[0x412], code[3];
    u32 iii, jjj, k, l, m, n;
    u32 header[0x200 / 4];
    u32 banner[0xc00 / 4];
} slot_read_t;

COLD bool slot1_present(void)
{
    return isDSiMode() && (REG_SCFG_EXT & BIT(31)) && (REG_SCFG_MC & 1) == 0;
}

// Every transfer has a deadline, including when the card is pulled mid-read.
COLD static bool transfer(u32 flags, const u8 *cmd, u32 *data, unsigned bytes)
{
    if (!slot1_present()) return false;
    REG_AUXSPICNT = CARD_ENABLE;
    cardWriteCommand(cmd);
    REG_ROMCTRL = flags | CARD_ACTIVATE;
    unsigned got = 0;
    u32 start = tm_ms();
    do {
        if (REG_ROMCTRL & CARD_DATA_READY) {
            u32 value = REG_CARD_DATA_RD;
            if (data && got < bytes) data[got / 4] = value;
            got += 4;
        }
        if (tm_ms() - start > 300 || !slot1_present()) return false;
    } while (REG_ROMCTRL & CARD_BUSY);
    return !data || got == bytes;
}
COLD static bool command(u8 op, u32 offset, u32 flags, u32 *data, unsigned bytes)
{
    u8 cmd[8] = {0, 0, 0, (u8)offset, (u8)(offset >> 8), (u8)(offset >> 16), (u8)(offset >> 24), op};
    return transfer(flags, cmd, data, bytes);
}
COLD static void crypt(slot_read_t *s, u32 *p)
{
    u32 x = p[1], y = p[0];
    for (int i = 0; i < 16; i++) {
        u32 z = s->key[i] ^ x;
        x = s->key[0x12 + (z >> 24)];
        x += s->key[0x112 + ((z >> 16) & 255)];
        x ^= s->key[0x212 + ((z >> 8) & 255)];
        x += s->key[0x312 + (z & 255)];
        x ^= y; y = z;
    }
    p[0] = x ^ s->key[16]; p[1] = y ^ s->key[17];
}
COLD static void key_schedule(slot_read_t *s, u32 id)
{
    memcpy(s->key, gEncrData, sizeof(s->key));
    s->code[0] = id; s->code[1] = id / 2; s->code[2] = id * 2;
    for (int round = 0; round < 2; round++) {
        crypt(s, s->code + 1); crypt(s, s->code);
        u32 scratch[2] = {0};
        for (int i = 0; i < 18; i++) s->key[i] ^= __builtin_bswap32(s->code[i % 2]);
        for (int i = 0; i < 0x412; i += 2) {
            crypt(s, scratch); s->key[i] = scratch[1]; s->key[i + 1] = scratch[0];
        }
    }
}
COLD static void encrypted(slot_read_t *s, u8 op, u32 block, u32 cmd[2])
{
    u32 iii = op == CARD_CMD_ACTIVATE_SEC ? s->m : s->iii;
    u32 jjj = op == CARD_CMD_ACTIVATE_SEC ? s->n : s->jjj;
    if (op != CARD_CMD_SECURE_READ) block = s->l;
    cmd[1] = ((u32)op << 24) | (block << 12) | iii;
    cmd[0] = (jjj << 20) | (s->k++ & 0xfffff);
    crypt(s, cmd);
}
COLD static bool wait_frames(unsigned n)
{
    while (n--) { crash_main_beat++; swiWaitForVBlank(); if (!slot1_present()) return false; }
    return true;
}
COLD static bool secure_command(slot_read_t *s, u8 op, u32 block, u32 flags, bool normal, u32 size)
{
    u32 cmd[2]; encrypted(s, op, block, cmd);
    if (normal) {
        if (!transfer(flags, (u8 *)cmd, NULL, 0)) return false;
        // Same delay as the TWiLight timer-based readTimeout, using OpenDSi's clock.
        u32 delay = (((s->header[0x6c / 4] >> 16) & 0x3fff) + 3) * 8;
        u32 begin = tm_us();
        while (tm_us() - begin < delay) if (!slot1_present()) return false;
    }
    if (op == CARD_CMD_SECURE_READ) {
        for (int i = 0; i < (normal ? 8 : 1); i++)
            if (!transfer(flags | (normal ? CARD_BLK_SIZE(1) : CARD_BLK_SIZE(4) | CARD_SEC_LARGE), (u8 *)cmd, NULL, 0)) return false;
        return true;
    }
    return transfer(flags | size, (u8 *)cmd, NULL, 0);
}
COLD static bool read_banner(slot_read_t *s, slot1_info_t *info)
{
    u32 id;
    if (!command(CARD_CMD_DUMMY, 0, FLAGS | CARD_BLK_SIZE(1), NULL, 0) ||
        !command(CARD_CMD_HEADER_CHIPID, 0, FLAGS | CARD_BLK_SIZE(7), &id, 4) ||
        !command(CARD_CMD_HEADER_READ, 0, FLAGS | CARD_BLK_SIZE(1), s->header, 0x200)) return false;
    u8 *h = (u8 *)s->header;
    if (swiCRC16(0xffff, h, 0x15e) != (h[0x15e] | h[0x15f] << 8)) return false;
    memcpy(info->gamecode, h + 12, 4);
    memcpy(info->header_title, h, 12);
    u32 offset = s->header[0x68 / 4];
    if (offset < 0x8000 || offset > 0x7ffff000) return false;
    u32 flags = (s->header[0x60 / 4] & ~(CARD_BLK_SIZE(7) | CARD_ACTIVATE));
    u32 bf = s->header[0x64 / 4];
    u32 key_flags = CARD_nRESET | (flags & (CARD_WR | CARD_CLK_SLOW)) |
        ((bf & (CARD_CLK_SLOW | CARD_DELAY1(0x1fff))) + ((bf & CARD_DELAY2(0x3f)) >> 16));
    bool normal = (id & BIT(31)) != 0;
    if (!normal) key_flags |= CARD_SEC_LARGE;
    key_schedule(s, s->header[3]);
    s->iii = rand() & 0xfff; s->jjj = rand() & 0xfff; s->k = rand() & 0xfffff;
    s->l = rand() & 0xffff; s->m = rand() & 0xfff; s->n = rand() & 0xfff;
    u32 start[2] = {0};
    // Activation is 3C ii ij jj xx kk kk kk in wire order.
    u8 *c = (u8 *)start;
    c[7] = CARD_CMD_ACTIVATE_BF; c[6] = s->iii >> 4; c[5] = (s->iii << 4) | (s->jjj >> 8);
    c[4] = s->jjj; c[3] = s->k >> 16; c[2] = s->k >> 8; c[1] = s->k; c[0] = 0;
    if (!transfer(CARD_nRESET | (flags & (CARD_WR | CARD_CLK_SLOW)), c, NULL, 0) ||
        !secure_command(s, CARD_CMD_ACTIVATE_SEC, 0, key_flags, normal, 0)) return false;
    static const u8 seeds[] = {0xe8,0x4d,0x5a,0xb1,0x17,0x8f,0x99,0xd5};
    REG_ROMCTRL = 0;
    REG_CARD_1B0 = seeds[h[0x13] & 7] | (s->n << 15) | (s->m << 27) | 0x6000;
    REG_CARD_1B4 = 0x879b9b05; REG_CARD_1B8 = s->m >> 5; REG_CARD_1BA = 0x5c;
    REG_ROMCTRL = CARD_nRESET | CARD_SEC_SEED | CARD_SEC_EN | CARD_SEC_DAT;
    key_flags |= CARD_SEC_EN | CARD_SEC_DAT;
    if (!secure_command(s, CARD_CMD_SECURE_CHIPID, 0, key_flags, normal, CARD_BLK_SIZE(7))) return false;
    u32 sf = (bf & (CARD_CLK_SLOW | CARD_DELAY1(0x1fff) | CARD_DELAY2(0x3f))) | CARD_nRESET | CARD_SEC_EN | CARD_SEC_DAT;
    for (int i = 4; i < 8; i++) if (!secure_command(s, CARD_CMD_SECURE_READ, i, sf, normal, 0)) return false;
    if (!secure_command(s, CARD_CMD_DATA_MODE, 0, key_flags, normal, 0)) return false;
    // Transfer complete 512-byte pages, then select the unaligned banner range.
    u32 base = offset & ~0x1ffu;
    for (unsigned i = 0; i < sizeof(s->banner); i += 0x200)
        if (!command(CARD_CMD_DATA_READ, base + i, flags | CARD_nRESET | CARD_BLK_SIZE(1), s->banner + i / 4, 0x200)) return false;
    memmove(s->banner, (u8 *)s->banner + (offset - base), 0x840);
    return true;
}
COLD bool slot1_banner(uint16_t *pixels, char *title, slot1_info_t *info)
{
    memset(info, 0, sizeof(*info));
    if (!slot1_present()) return false;
    slot_read_t *s = malloc(sizeof(*s));
    if (!s) return false;
    bool arm7_owner = (REG_EXMEMCNT & BIT(11)) != 0;
    sysSetCardOwner(BUS_OWNER_ARM9);
    disableSlot1();
    bool ok = wait_frames(25);
    if (ok) { enableSlot1(); ok = wait_frames(15); }
    if (ok) {
        REG_ROMCTRL = 0; REG_AUXSPICNT = 0;
        ok = wait_frames(25);
        REG_ROMCTRL = CARD_nRESET;
        if (ok) ok = read_banner(s, info);
    }
    REG_ROMCTRL = 0; REG_AUXSPICNT = 0;
    disableSlot1();
    if (arm7_owner) sysSetCardOwner(BUS_OWNER_ARM7);
    if (ok) ok = rom_banner_decode((u8 *)s->banner, 0x840, pixels, title);
    if (ok && (!title[0] || title[0] == '\n')) {
        memcpy(title, s->header, 12); title[12] = 0;
    }
    BOOTLOG("SLOT1_BANNER", "ok=%d present=%d gamecode=%.4s", ok, slot1_present(), info->gamecode);
    free(s);
    return ok;
}
