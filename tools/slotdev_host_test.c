/*
 * slotdev_host_test.c - host-side semantics test for slotdev.h.
 *
 * Build & run (no Pico SDK needed):
 *   gcc -std=c11 -Wall -Wextra -I.. -o /tmp/slotdev_host_test \
 *       tools/slotdev_host_test.c && /tmp/slotdev_host_test
 * (run from the firmware folder)
 *
 * Covers the recon section 2.1 contract: select/rewind/EOF,
 * CMD2 on B:, LEN 3-byte LE, name register/readback with
 * uppercase + 16-char cap, CMD6 length reset, CMD5 sum,
 * full-write error, the ruling-7 CMD4-under-bit3 deviation,
 * catalog read, SYSCTL ignored, per-slot RP persistence.
 */
#include <stdio.h>
#include <string.h>
#include "../slotdev.h"

/* Host definitions for the catalog image externs: the real
 * baked arrays, so B: readback/COPY checks see true bytes. */
#include "../ehbasic.c"
#include "../msbasic68k.c"

static int fails;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); fails++; } \
    else { printf("ok: %s\n", msg); } \
} while (0)

static uint16_t bsd(const uint8_t *p, uint32_t n) {
    uint16_t s = 0;
    for (uint32_t i = 0; i < n; i++) s = slot_bsd_update(s, p[i]);
    return s;
}

static void sel(uint8_t s) { slotdev_write(2, s); }
static void cmd(uint8_t c) { slotdev_write(3, c); }
static void ncmd(uint8_t c) { slotdev_write(8, c); }
static uint8_t sta(void) { return slotdev_read(1); }
static uint8_t nstat(void) { return slotdev_read(8); }

static void write_str(const char *s) {
    while (*s) slotdev_write(0, (uint8_t)*s++);
}

static uint32_t read_all(uint8_t *buf, uint32_t cap) {
    uint32_t n = 0;
    while ((sta() & 0x01) && n < cap) buf[n++] = slotdev_read(0);
    return n;
}

static void read_name(char *buf) {
    ncmd(4);
    uint32_t n = nstat();
    uint32_t i = 0;
    for (; i < n; i++) buf[i] = (char)slotdev_read(7);
    buf[i] = '\0';
}

int main(void) {
    slotdev_init();
    uint8_t buf[64];
    char nm[32];

    /* --- A: write / read / rewind / EOF --- */
    sel(1);
    cmd(2);
    write_str("HELLO\r\n");
    CHECK(slotdev_read(4) == 7 && slotdev_read(5) == 0 && slotdev_read(6) == 0,
          "LEN 3-byte LE = 7");
    CHECK((sta() & 0x03) == 0x03, "STA bit0+bit1 after write");
    cmd(1);
    uint32_t n = read_all(buf, sizeof buf);
    CHECK(n == 7 && memcmp(buf, "HELLO\r\n", 7) == 0, "readback after rewind");
    CHECK((sta() & 0x01) == 0, "EOF bit0 clear");
    CHECK(slotdev_read(0) == 0, "EOF read returns 0");

    /* --- CMD5 sum --- */
    ncmd(5);
    uint16_t got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == bsd((const uint8_t *)"HELLO\r\n", 7), "CMD5 BSD sum");

    /* --- name register: CMD6 resets, uppercase, 16 cap --- */
    ncmd(6);
    CHECK(nstat() == 0, "CMD6 stat 0");
    const char *raw = "myprog.bas0123456789";
    for (const char *p = raw; *p; p++) slotdev_write(7, (uint8_t)*p);
    ncmd(1);
    read_name(nm);
    CHECK(strcmp(nm, "MYPROG.BAS012345") == 0, "name uppercased, capped at 16");
    ncmd(6);
    slotdev_write(7, 'X');
    ncmd(1);
    read_name(nm);
    CHECK(strcmp(nm, "X") == 0, "CMD6 resets name length");
    ncmd(3);
    read_name(nm);
    CHECK(nm[0] == '\0' && nstat() == 0, "CMD3 clears name");

    /* --- per-slot RP persistence (select does not rewind) --- */
    sel(1); cmd(1);
    CHECK(slotdev_read(0) == 'H', "slot1 first byte");
    sel(2); cmd(2); write_str("AB");
    sel(1);
    CHECK(slotdev_read(0) == 'E', "slot1 RP persisted across select");

    /* --- invalid select: bit3, selection unchanged, CMD4 = 0 --- */
    CHECK(FLASH_CATALOG_COUNT == 3 && SLOT_VALID == 7,
          "catalog count 3, valid slots 0..6");
    sel(7);  /* first invalid (VALID = 4 + 3 = 7) */
    CHECK((sta() & 0x08) != 0, "invalid select sets bit3");
    read_name(nm);
    CHECK(nstat() == 0 && nm[0] == '\0', "CMD4 under bit3 returns length 0 (ruling 7)");
    CHECK(slotdev_read(7) == 0, "NAMEDAT under bit3 leaks nothing");
    sel(1);
    CHECK((sta() & 0x08) == 0, "valid select clears bit3");

    /* --- B: catalog read, CMD2/CMD6/CMD3 guarded --- */
    sel(4);  /* ASCIIART.BAS */
    CHECK((sta() & 0x04) != 0 && (sta() & 0x02) == 0, "B: STA bit2 set, bit1 clear");
    uint32_t len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == 314, "catalog LEN = 314");
    cmd(1);
    CHECK(slotdev_read(0) == '1' && slotdev_read(0) == '0', "catalog DATA read");
    cmd(2);
    CHECK((sta() & 0x08) != 0, "CMD2 on B: sets error");
    sel(4);
    ncmd(6);
    CHECK(nstat() == 0xFF, "CMD6 on B: -> $FF");
    ncmd(3);
    CHECK(nstat() == 0xFF, "CMD3 on B: -> $FF");
    read_name(nm);
    CHECK(strcmp(nm, "ASCIIART.BAS") == 0, "catalog name intact");
    slotdev_write(0, 'Z');
    CHECK((sta() & 0x08) != 0, "DATA write on B: sets error");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == 0xD05D, "catalog CMD5 sum D05D");

    /* --- B: baked-image entries (slots 5/6) --- */
    sel(5);  /* EHBASIC.COM */
    read_name(nm);
    CHECK(strcmp(nm, "EHBASIC.COM") == 0, "slot5 name EHBASIC.COM");
    len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == 16384, "slot5 LEN = 16384");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == 0x090C && got == bsd(EhBASIC, 16384),
          "slot5 CMD5 sum 090C");
    cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 64 && memcmp(buf, EhBASIC, 64) == 0,
          "slot5 DATA matches EhBASIC array");
    sel(6);  /* MSBASIC.COM */
    read_name(nm);
    CHECK(strcmp(nm, "MSBASIC.COM") == 0, "slot6 name MSBASIC.COM");
    len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == 29424, "slot6 LEN = 29424");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == 0x334F && got == MSBASIC68K_BSD_SUM,
          "slot6 CMD5 sum 334F");
    cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 64 && memcmp(buf, MSBASIC68K, 64) == 0 &&
          buf[0] == 0x00 && buf[1] == 0x01 && buf[6] == 0x0A &&
          buf[7] == 0x32,
          "slot6 DATA matches MSBASIC68K header vectors");
    CHECK(slotdev_copy_to_a(0, 6, NULL), "copy MSBASIC.COM B:->A: ok");
    sel(0);
    len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == 29424, "copy MSBASIC.COM LEN = 29424");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == 0x334F, "copy MSBASIC.COM sum equals catalog");
    read_name(nm);
    CHECK(strcmp(nm, "MSBASIC.COM") == 0, "copy MSBASIC.COM name");
    cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 64 && memcmp(buf, MSBASIC68K, 64) == 0,
          "copy MSBASIC.COM bytes match image");
    slotdev_clear_a(0);

    /* --- full write --- */
    sel(3); cmd(2);
    for (uint32_t i = 0; i < SLOT_SIZE; i++) slotdev_write(0, (uint8_t)i);
    CHECK((sta() & 0x02) == 0, "full: bit1 clear");
    slotdev_write(0, 0xAA);
    CHECK((sta() & 0x08) != 0, "full write sets error");
    len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == SLOT_SIZE, "full: LEN = SLOT_SIZE");

    /* --- SYSCTL ignored, write-only regs read 0 --- */
    slotdev_write(11, 0x01);
    CHECK(slotdev_read(11) == 0 && slotdev_read(2) == 0 && slotdev_read(3) == 0,
          "SYSCTL/SLT/CMD read as 0");

    /* --- core0 store/clear helpers --- */
    CHECK(slotdev_store_a(0, (const uint8_t *)"10 END\r\n", 8, "t.bas"),
          "store_a ok");
    sel(0); cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 8 && memcmp(buf, "10 END\r\n", 8) == 0, "store_a readback");
    read_name(nm);
    CHECK(strcmp(nm, "T.BAS") == 0, "store_a name uppercased");
    CHECK(!slotdev_store_a(4, buf, 1, "X"), "store_a rejects B: slot");
    slotdev_clear_a(0);
    CHECK(slotdev_read(4) == 0, "clear_a empties slot");

    /* --- commit_a (in-place decode path) --- */
    memcpy(slot_data[2], "20 GOTO 20\r\n", 12);
    CHECK(slotdev_commit_a(2, 12, "loop.bas"), "commit_a ok");
    sel(2); cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 12 && memcmp(buf, "20 GOTO 20\r\n", 12) == 0,
          "commit_a readback");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == bsd((const uint8_t *)"20 GOTO 20\r\n", 12),
          "commit_a sum");
    read_name(nm);
    CHECK(strcmp(nm, "LOOP.BAS") == 0, "commit_a name");

    /* --- session reset (halt-menu R soft return) --- */
    sel(2); cmd(1);
    (void)slotdev_read(0); (void)slotdev_read(0);  /* RP = 2 */
    sel(99);                                        /* error state */
    CHECK((sta() & 0x08) != 0, "pre-reset error set");
    slotdev_session_reset();
    CHECK((sta() & 0x08) == 0, "session reset clears error");
    sel(2);  /* no CMD1: RP must already be 0 */
    n = read_all(buf, sizeof buf);
    CHECK(n == 12 && memcmp(buf, "20 GOTO 20\r\n", 12) == 0,
          "session reset rewinds RP, A: content preserved");
    read_name(nm);
    CHECK(strcmp(nm, "LOOP.BAS") == 0, "session reset preserves A: name");
    sel(4);
    len = slotdev_read(4) | (slotdev_read(5) << 8) | (slotdev_read(6) << 16);
    CHECK(len == 314, "session reset preserves B: catalog");

    /* --- mini-shell helpers (0.05) --- */
    /* State here: slot0 empty, slot1 "HELLO\r\n" unnamed,
     * slot2 LOOP.BAS 12B, slot3 full (SLOT_SIZE) unnamed. */
    CHECK(slotdev_alloc_a() == 0, "alloc_a first empty slot");
    CHECK(slotdev_rename_a(1, "hello.txt"), "rename_a ok");
    sel(1);
    read_name(nm);
    CHECK(strcmp(nm, "HELLO.TXT") == 0, "rename_a uppercases");
    CHECK(!slotdev_rename_a(4, "X"), "rename_a rejects B: slot");
    CHECK(!slotdev_rename_a(1, ""), "rename_a rejects empty name");
    CHECK(slotdev_name_taken_a("HELLO.TXT", 2), "name_taken: duplicate");
    CHECK(!slotdev_name_taken_a("HELLO.TXT", 1), "name_taken: self exempt");
    CHECK(!slotdev_name_taken_a("ASCIIART.BAS", 0),
          "name_taken: B: name does not block A:");
    CHECK(slotdev_name_taken_a("loop.bas", 0), "name_taken: case-fold");

    /* COPY B:->A: into the allocated slot, source name kept. */
    int32_t dst = slotdev_alloc_a();
    CHECK(dst == 0 && slotdev_copy_to_a((uint32_t)dst, 4, NULL),
          "copy B:->A: ok");
    sel(0); cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 64 && memcmp(buf, "10 FOR Y=-12 TO 12\r\n", 20) == 0,
          "copy B:->A: bytes match catalog");
    ncmd(5);
    got = (uint16_t)(slotdev_read(9) | (slotdev_read(10) << 8));
    CHECK(got == 0xD05D, "copy B:->A: sum equals catalog D05D");
    read_name(nm);
    CHECK(strcmp(nm, "ASCIIART.BAS") == 0, "copy B:->A: name registered");
    CHECK(slotdev_alloc_a() == -1, "alloc_a none when all occupied");

    /* COPY A:->A: with explicit name (overwrite slot 3 is full;
     * use slot 1 as destination over HELLO.TXT). */
    CHECK(slotdev_copy_to_a(1, 0, "ART2.BAS"), "copy A:->A: ok");
    sel(1); cmd(1);
    n = read_all(buf, sizeof buf);
    CHECK(n == 64 && memcmp(buf, "10 FOR Y=-12 TO 12\r\n", 20) == 0,
          "copy A:->A: bytes match");
    read_name(nm);
    CHECK(strcmp(nm, "ART2.BAS") == 0, "copy A:->A: explicit name");
    CHECK(!slotdev_copy_to_a(1, 1, NULL), "copy self rejected");
    CHECK(!slotdev_copy_to_a(4, 0, NULL), "copy B: dest rejected");
    CHECK(!slotdev_copy_to_a(0, 99, NULL), "copy bad src rejected");

    /* TYPE accessor: bytes + RP untouched. */
    sel(2); cmd(1);
    (void)slotdev_read(0); (void)slotdev_read(0);  /* RP = 2 */
    uint32_t tlen = 0;
    const uint8_t *tp = slotdev_data_ptr(2, &tlen);
    CHECK(tp && tlen == 12 && memcmp(tp, "20 GOTO 20\r\n", 12) == 0,
          "data_ptr A: bytes");
    CHECK(slotdev_read(0) == ' ', "data_ptr leaves RP unmoved");
    tp = slotdev_data_ptr(6, &tlen);
    CHECK(tp && tlen == 29424 && tp == MSBASIC68K, "data_ptr B: length");
    CHECK(slotdev_data_ptr(99, &tlen) == NULL, "data_ptr bad slot NULL");

    /* DEL path (clear_a): name resolution gone afterwards. */
    slotdev_clear_a(1);
    CHECK(slotdev_alloc_a() == 1, "clear_a frees slot for alloc");
    CHECK(!slotdev_name_taken_a("ART2.BAS", UINT32_MAX),
          "clear_a removes name");

    /* SYSCTL exit request (BASIC SYSTEM writes 2). */
    CHECK(!slotdev_exit_requested(), "sysctl: no exit at start");
    slotdev_write(11, 1);
    CHECK(!slotdev_exit_requested(), "sysctl: write 1 ignored");
    slotdev_write(11, 0);
    CHECK(!slotdev_exit_requested(), "sysctl: write 0 ignored");
    slotdev_write(11, 2);
    CHECK(slotdev_exit_requested(), "sysctl: write 2 requests exit");
    CHECK(slotdev_read(11) == 0, "sysctl: reads as 0");
    slotdev_exit_clear();
    CHECK(!slotdev_exit_requested(), "sysctl: exit_clear works");
    slotdev_write(11, 2);
    slotdev_session_reset();
    CHECK(!slotdev_exit_requested(),
          "sysctl: session reset clears exit");

    printf(fails ? "RESULT: %d FAIL\n" : "RESULT: ALL PASS\n", fails);
    return fails ? 1 : 0;
}
