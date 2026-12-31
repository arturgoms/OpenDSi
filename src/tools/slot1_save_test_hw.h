#pragma once
// Host fixture replaces only hardware IO; the production backup/file algorithm is compiled unchanged.
#define BIT(n) (1u << (n))
#define BUS_OWNER_ARM9 0
#define BUS_OWNER_ARM7 1
#define CARD_nRESET BIT(29)
#define BOOTLOG(...) ((void)0)
static unsigned REG_EXMEMCNT, REG_ROMCTRL, crash_main_beat;
static unsigned test_reads, test_headers, test_mode;
bool slot1_present(void) { return true; }
static void sysSetCardOwner(unsigned owner) { REG_EXMEMCNT = owner ? BIT(11) : 0; }
static void disableSlot1(void) {}
static void enableSlot1(void) {}
static void swiWaitForVBlank(void) {}
static void save_close(void) {}
static bool save_header(char code[5])
{
    test_headers++;
    strcpy(code, test_mode == 3 && test_headers > 1 ? "IPKJ" : "IPKE");
    return true;
}
static bool save_read(uint32_t address, uint8_t *out)
{
    test_reads++;
    if (test_mode == 4 && test_reads > 2) return false;
    for (unsigned i = 0; i < 4096; i++) out[i] = (address + i + (address >> 12)) % 251;
    if (test_mode == 1 && test_reads > 128) out[17] ^= 1;
    if (test_mode == 2) memset(out, 255, 4096);
    return true;
}
