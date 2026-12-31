// Read-only HeartGold save backup. AUXSPI IR selection/read sequence follows
// GodMode9i arm9/source/auxspi.cpp and auxspi_core.inc (Pokedoc, GPL-2.0-or-later).
// No save write, write-enable, erase, status-write or size-detection commands.
#ifndef SLOT1_SAVE_HOST
#include <nds.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "slot1.h"
#ifndef SLOT1_SAVE_HOST
#include "telemetry.h"
#include "crash.h"
#else
#include "slot1_save_test_hw.h"
#endif
#ifndef SLOT1_SAVE_HOST
#define COLD __attribute__((noinline, section(".latez")))
#else
#define COLD
#endif
#define SAVE_SIZE 524288u
#define CHUNK 4096u
#ifndef BACKUP_ROOT
#define BACKUP_ROOT "/OpenDSi/backups"
#endif
#define BACKUPS BACKUP_ROOT "/slot1"
#ifndef SLOT1_SAVE_HOST
static bool save_wait(void)
{
    uint32_t start = tm_ms();
    while (REG_AUXSPICNT & CARD_SPI_BUSY)
        if (tm_ms() - start > 20 || !slot1_present()) return false;
    return slot1_present();
}
static bool save_byte(uint8_t out, uint8_t *in)
{
    if (!save_wait()) return false;
    REG_AUXSPIDATA = out;
    if (!save_wait()) return false;
    if (in) *in = REG_AUXSPIDATA;
    return true;
}
static void save_close(void) { REG_AUXSPICNT = 0; }
COLD static bool save_read(uint32_t address, uint8_t *out)
{
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    if (!save_wait()) return false;
    swiDelay(1200);
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD | CARD_SPI_BAUD_1MHz;
    if (!save_byte(0, NULL)) return false; // Select EEPROM behind the IR controller.
    swiDelay(1200);
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    if (!save_byte(SPI_EEPROM_READ, NULL) || !save_byte(address >> 16, NULL) ||
        !save_byte(address >> 8, NULL) || !save_byte(address, NULL)) return false;
    for (unsigned i = 0; i < CHUNK; i++)
        if (!save_byte(0, out + i)) return false;
    // Final dummy clock releases chip select, matching the reference reader.
    bool ok = save_byte(0, NULL);
    save_close();
    return ok;
}
COLD static bool header_transfer(uint8_t op, uint32_t *header)
{
    const uint8_t cmd[8] = {0,0,0,0,0,0,0,op};
    REG_AUXSPICNT = CARD_ENABLE;
    cardWriteCommand(cmd);
    REG_ROMCTRL = CARD_nRESET | CARD_CLK_SLOW | CARD_DELAY1(0x1fff) |
                  CARD_DELAY2(0x3f) | CARD_BLK_SIZE(1) | CARD_ACTIVATE;
    unsigned got = 0;
    uint32_t start = tm_ms();
    do {
        if (REG_ROMCTRL & CARD_DATA_READY) {
            uint32_t word = REG_CARD_DATA_RD;
            if (header && got < 128) header[got] = word;
            got++;
        }
        if (tm_ms() - start > 300 || !slot1_present()) {
            BOOTLOG("SLOT1_HEADER", "op=%02x timeout=1 words=%u present=%d", op, got, slot1_present());
            return false;
        }
    } while (REG_ROMCTRL & CARD_BUSY);
    return !header || got == 128;
}
COLD static bool save_header(char code[5])
{
    uint32_t header[128] = {0};
    if (!header_transfer(CARD_CMD_HEADER_READ, header)) return false;
    const uint8_t *h = (const uint8_t *)header;
    unsigned crc = swiCRC16(0xffff, h, 0x15e), stored = h[0x15e] | h[0x15f] << 8;
    memcpy(code, h + 12, 4); code[4] = 0;
    BOOTLOG("SLOT1_HEADER", "code=%02x%02x%02x%02x crc=%04x stored=%04x", h[12],h[13],h[14],h[15],crc,stored);
    return crc == stored;
}

#endif
COLD bool slot1_backup_heartgold(const char *expected, char *path, unsigned path_n,
                                char *error, unsigned error_n,
                                bool (*tick)(unsigned done, unsigned total))
{
    const char *why = "Could not read HeartGold cartridge";
    bool ok = false, owner = (REG_EXMEMCNT & BIT(11)) != 0;
    FILE *f = NULL;
    char temporary[160] = {0}, target[160] = {0}, code[5] = {0};
    uint8_t *data = NULL, *check = NULL;
    if (!expected || strlen(expected) != 4 || memcmp(expected, "IPK", 3)) goto end;
    for (int i = 0; i < 4; i++) if (expected[i] < 'A' || expected[i] > 'Z') goto end;
    if (path_n < 160) { why = "Backup path buffer too small"; goto end; }
    if (!slot1_present()) goto end;
    sysSetCardOwner(BUS_OWNER_ARM9);
    disableSlot1();
    for (int i = 0; i < 25; i++) { crash_main_beat++; swiWaitForVBlank(); }
    enableSlot1();
    for (int i = 0; i < 15; i++) { crash_main_beat++; swiWaitForVBlank(); }
    REG_ROMCTRL = 0; save_close();
    for (int i = 0; i < 25; i++) { crash_main_beat++; swiWaitForVBlank(); }
    REG_ROMCTRL = CARD_nRESET;
#ifndef SLOT1_SAVE_HOST
    // Wake the ROM bus after reset before requesting the plain header.
    if (!header_transfer(CARD_CMD_DUMMY, NULL)) { why = "Cartridge wake-up failed"; goto end; }
#endif
    if (!save_header(code)) { why = "Cartridge header read failed"; goto end; }
    if (strcmp(code, expected)) { why = "Cartridge identity changed"; goto end; }
    REG_ROMCTRL = CARD_nRESET;
    save_close();
    data = malloc(CHUNK); check = malloc(CHUNK);
    if (!data || !check) { why = "Not enough memory"; goto end; }
    mkdir(BACKUP_ROOT, 0777); mkdir(BACKUPS, 0777);
    int fd = -1;
    for (unsigned i = 0; i < 10000; i++) {
        snprintf(target, sizeof(target), BACKUPS "/%.4s-%04u.sav", code, i);
        struct stat st;
        if (!stat(target, &st)) continue;
        snprintf(temporary, sizeof(temporary), "%s.part", target);
        fd = open(temporary, O_RDWR | O_CREAT | O_EXCL, 0666);
        if (fd >= 0) break;
        temporary[0] = 0;
    }
    if (fd < 0) { why = "Could not create unique backup"; goto end; }
    f = fdopen(fd, "w+b");
    if (!f) { close(fd); why = "Could not open backup"; goto end; }
    bool nonzero = false, nonff = false;
    for (unsigned pass = 0; pass < 2; pass++) {
        if (pass && (fflush(f) || fseek(f, 0, SEEK_SET))) { why = "SD backup seek failed"; goto end; }
        for (unsigned offset = 0; offset < SAVE_SIZE; offset += CHUNK) {
            if (!save_read(offset, data)) goto end;
            if (!pass) {
                for (unsigned i = 0; i < CHUNK; i++) { nonzero |= data[i] != 0; nonff |= data[i] != 255; }
                if (fwrite(data, 1, CHUNK, f) != CHUNK) { why = "SD backup write failed"; goto end; }
            } else if (fread(check, 1, CHUNK, f) != CHUNK || memcmp(check, data, CHUNK)) {
                why = "Cartridge reads did not match"; goto end;
            }
            crash_main_beat++;
            if (tick && !tick(pass * SAVE_SIZE + offset + CHUNK, 2 * SAVE_SIZE)) {
                why = "Backup cancelled"; goto end;
            }
        }
    }
    if (!nonzero || !nonff) { why = "Empty or unreadable cartridge save"; goto end; }
    if (!save_header(code)) { why = "Final cartridge header read failed"; goto end; }
    if (strcmp(code, expected)) { why = "Cartridge changed during backup"; goto end; }
    if (fflush(f) || fsync(fileno(f))) { why = "Could not flush SD backup"; goto end; }
    { int result = fclose(f); f = NULL; if (result) { why = "Could not close SD backup"; goto end; } }
    if (rename(temporary, target)) { why = "Could not finalize SD backup"; goto end; }
    temporary[0] = 0;
    snprintf(path, path_n, "%s", target);
    ok = true;
end:
    if (f) fclose(f);
    if (temporary[0]) remove(temporary);
    free(data); free(check);
    REG_ROMCTRL = 0; save_close(); disableSlot1();
    if (owner) sysSetCardOwner(BUS_OWNER_ARM7);
    snprintf(error, error_n, "%s", ok ? "" : why);
    BOOTLOG("SLOT1_BACKUP", "ok=%d expected=%.4s got=%.4s bytes=%u error=%s", ok, expected ? expected : "", code, ok ? SAVE_SIZE : 0, ok ? "none" : why);
    return ok;
}
