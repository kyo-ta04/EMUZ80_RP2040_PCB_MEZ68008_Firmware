/*
 * minishell_host_test.c - host-side semantics test for
 * minishell.h (0.05 mini-shell pure part).
 *
 * Build & run (no Pico SDK needed):
 *   gcc -std=c11 -Wall -Wextra -I.. -o /tmp/minishell_host_test \
 *       tools/minishell_host_test.c && /tmp/minishell_host_test
 * (run from the firmware folder)
 *
 * Covers spec parsing, read/write resolution (bare A->B
 * fallback, explicit-drive containment, duplicate and
 * self-copy rules), DIR visibility and byte-exact DIR rows
 * against the BASIC FILES format.
 */
#include <stdio.h>
#include <string.h>
#include "../minishell.h"

static int fails;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); fails++; } \
    else { printf("ok: %s\n", msg); } \
} while (0)

#define AC 4u   /* A: slots 0..3 */
#define NV 7u   /* valid slots 0..6 (B: 4..6) */

/* Fake slot table mirroring the shipped state plus test files:
 *   0 ART.BAS    314 RW D05D   (A: copy of the catalog file)
 *   1 (unnamed)    0
 *   2 (unnamed)  100 RW 1234   (SLOT2 row)
 *   3 EMPTY.BAS    0 RW        (named empty)
 *   4 ASCIIART.BAS 314 R- D05D
 *   5 MIDSOAK.BAS 2294 R- 815D
 *   6 S7PROBE.BAS 199 R- 7210
 */
static ms_view_t V[NV] = {
    { "ART.BAS",      7,  314, 0xD05D, true  },
    { "",             0,    0, 0x0000, true  },
    { "",             0,  100, 0x1234, true  },
    { "EMPTY.BAS",    9,    0, 0x0000, true  },
    { "ASCIIART.BAS", 12, 314, 0xD05D, false },
    { "MIDSOAK.BAS",  11, 2294, 0x815D, false },
    { "S7PROBE.BAS",  11, 199, 0x7210, false },
};

static ms_err_t parse(const char *s, ms_spec_t *sp) {
    return ms_parse_spec(s, sp);
}

static ms_err_t resolve_read(const char *s, uint32_t *slot) {
    ms_spec_t sp;
    ms_err_t e = parse(s, &sp);
    if (e != MS_OK) return e;
    return ms_resolve_read(V, NV, AC, &sp, slot);
}

int main(void) {
    ms_spec_t sp;
    uint32_t slot;
    char row[64];
    char dname[MS_NAME_MAX + 1];
    bool ow;

    /* --- parsing --- */
    CHECK(parse("ASCIIART.BAS", &sp) == MS_OK && sp.drive == 0 &&
          sp.has_name && strcmp(sp.name, "ASCIIART.BAS") == 0,
          "parse bare name");
    CHECK(parse("b:asciiart.bas", &sp) == MS_OK && sp.drive == 2 &&
          strcmp(sp.name, "ASCIIART.BAS") == 0,
          "parse B: lowercase, name uppercased");
    CHECK(parse("A:", &sp) == MS_OK && sp.drive == 1 && sp.drive_only,
          "parse drive-only A:");
    CHECK(parse("7", &sp) == MS_OK && sp.has_slot && sp.slot == 7 &&
          !sp.has_name, "parse numeric slot");
    CHECK(parse("2:FOO.BAS", &sp) == MS_OK && sp.has_slot &&
          sp.slot == 2 && strcmp(sp.name, "FOO.BAS") == 0,
          "parse slot:name");
    CHECK(parse("", &sp) == MS_INVALID, "parse empty invalid");
    CHECK(parse("C:X.BAS", &sp) == MS_INVALID, "parse drive C invalid");
    CHECK(parse("*.BAS", &sp) == MS_INVALID, "parse wildcard invalid");
    CHECK(parse("A.BAS?", &sp) == MS_INVALID, "parse ? invalid");
    CHECK(parse("12345678901234567", &sp) == MS_INVALID,
          "parse 17-char name invalid");
    CHECK(parse("1A", &sp) == MS_INVALID, "parse digits+letter invalid");
    CHECK(parse("A:B:C", &sp) == MS_INVALID, "parse colon in name invalid");
    CHECK(parse("MY-PROG_1.BAS", &sp) == MS_OK, "parse . _ - ok");

    /* --- read resolution --- */
    CHECK(resolve_read("ASCIIART.BAS", &slot) == MS_OK && slot == 4,
          "bare read falls back to B:");
    CHECK(resolve_read("ART.BAS", &slot) == MS_OK && slot == 0,
          "bare read finds A:");
    CHECK(resolve_read("B:ART.BAS", &slot) == MS_NOT_FOUND,
          "explicit B: does not see A: file");
    CHECK(resolve_read("A:ASCIIART.BAS", &slot) == MS_NOT_FOUND,
          "explicit A: does not fall back to B:");
    CHECK(resolve_read("NOSUCH.BAS", &slot) == MS_NOT_FOUND,
          "bare unknown not found");
    CHECK(resolve_read("0", &slot) == MS_OK && slot == 0,
          "numeric present slot");
    CHECK(resolve_read("1", &slot) == MS_NOT_FOUND,
          "numeric empty slot not found");
    CHECK(resolve_read("2", &slot) == MS_OK && slot == 2,
          "numeric unnamed nonempty slot");
    CHECK(resolve_read("9", &slot) == MS_NOT_FOUND,
          "numeric beyond catalog not found");
    CHECK(resolve_read("0:ART.BAS", &slot) == MS_OK && slot == 0,
          "slot:name match");
    CHECK(resolve_read("0:OTHER.BAS", &slot) == MS_NOT_FOUND,
          "slot:name mismatch");
    CHECK(resolve_read("A:", &slot) == MS_INVALID,
          "drive-only is not a file spec");

    /* A: shadows B: for the same name. */
    V[1].name = "ASCIIART.BAS"; V[1].name_len = 12; V[1].len = 10;
    CHECK(resolve_read("ASCIIART.BAS", &slot) == MS_OK && slot == 1,
          "A: shadows B: on bare read");
    V[1].name = ""; V[1].name_len = 0; V[1].len = 0;

    /* --- COPY destination resolution --- */
    /* Omitted dest: source name, allocate first empty (slot 1). */
    CHECK(ms_resolve_copy_dest(V, NV, AC, NULL, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_OK &&
          slot == 1 && strcmp(dname, "ASCIIART.BAS") == 0 && !ow,
          "copy dest omitted allocates same name");
    /* Named dest existing on A: overwrite target. */
    CHECK(parse("ART.BAS", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_OK &&
          slot == 0 && ow, "copy dest named overwrite");
    /* Self-copy via name. */
    CHECK(parse("ART.BAS", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 0, "ART.BAS",
                               &slot, dname, &ow) == MS_SELF_COPY,
          "copy onto itself by name rejected");
    /* Self-copy via omitted dest (A: source). */
    CHECK(ms_resolve_copy_dest(V, NV, AC, NULL, 0, "ART.BAS",
                               &slot, dname, &ow) == MS_SELF_COPY,
          "copy onto itself omitted dest rejected");
    /* B: destination denied. */
    CHECK(parse("B:X.BAS", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_ACCESS_DENIED,
          "copy dest B: denied");
    CHECK(parse("B:", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_ACCESS_DENIED,
          "copy dest B: drive-only denied");
    /* Numeric dest: source name registered. */
    CHECK(parse("1", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_OK &&
          slot == 1 && strcmp(dname, "ASCIIART.BAS") == 0 && !ow,
          "copy numeric dest takes source name");
    /* Numeric dest with explicit name; duplicate vs other slot. */
    CHECK(parse("1:ART.BAS", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_DUPLICATE,
          "copy numeric dest duplicate name rejected");
    /* Numeric dest into occupied unnamed slot: overwrite. */
    CHECK(parse("2", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_OK &&
          slot == 2 && ow, "copy numeric dest occupied overwrites");
    /* B-band numeric dest denied. */
    CHECK(parse("5", &sp) == MS_OK &&
          ms_resolve_copy_dest(V, NV, AC, &sp, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_ACCESS_DENIED,
          "copy numeric B dest denied");
    /* No free slot: fill slot 1, then allocate fails. */
    V[1].name = "FILL.BAS"; V[1].name_len = 8; V[1].len = 3;
    CHECK(ms_resolve_copy_dest(V, NV, AC, NULL, 4, "ASCIIART.BAS",
                               &slot, dname, &ow) == MS_NO_FREE,
          "copy dest no free slot");
    V[1].name = ""; V[1].name_len = 0; V[1].len = 0;

    /* --- REN target resolution --- */
    CHECK(parse("ART.BAS", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_OK &&
          slot == 0, "ren target A: name");
    CHECK(parse("ASCIIART.BAS", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_ACCESS_DENIED,
          "ren bare B-only name denied");
    CHECK(parse("B:ASCIIART.BAS", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_ACCESS_DENIED,
          "ren explicit B: denied");
    CHECK(parse("2", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_OK &&
          slot == 2, "ren numeric unnamed slot (naming)");
    CHECK(parse("1", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_OK &&
          slot == 1, "ren numeric empty slot (naming)");
    CHECK(parse("4", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_ACCESS_DENIED,
          "ren numeric B slot denied");
    CHECK(parse("NOSUCH.BAS", &sp) == MS_OK &&
          ms_resolve_ren_target(V, NV, AC, &sp, &slot) == MS_NOT_FOUND,
          "ren unknown not found");
    CHECK(ms_name_taken_a(V, AC, "ART.BAS", 0) == false,
          "name_taken: own name not duplicate");
    CHECK(ms_name_taken_a(V, AC, "ART.BAS", 2) == true,
          "name_taken: other slot duplicate");
    CHECK(ms_name_taken_a(V, AC, "ASCIIART.BAS", 0) == false,
          "name_taken: B: name does not block A:");

    /* --- DIR visibility / free count --- */
    CHECK(ms_dir_visible(V, 0, AC) && !ms_dir_visible(V, 1, AC) &&
          ms_dir_visible(V, 2, AC) && ms_dir_visible(V, 3, AC) &&
          ms_dir_visible(V, 4, AC), "dir visibility rules");
    CHECK(ms_free_a_slots(V, AC) == 1, "free A: slots = 1");

    /* --- DIR rows, byte-exact vs BASIC FILES --- */
    CHECK(ms_format_dir_row(row, sizeof row, V, 4) == 35 &&
          strcmp(row, "ASCIIART.BAS         314 R- D05D  4") == 0,
          "dir row B: file");
    CHECK(ms_format_dir_row(row, sizeof row, V, 0) == 35 &&
          strcmp(row, "ART.BAS              314 RW D05D  0") == 0,
          "dir row A: file");
    CHECK(ms_format_dir_row(row, sizeof row, V, 3) == 35 &&
          strcmp(row, "EMPTY.BAS              0 RW       3") == 0,
          "dir row named empty, sum field blank");
    CHECK(ms_format_dir_row(row, sizeof row, V, 2) == 35 &&
          strcmp(row, "SLOT2                100 RW 1234  2") == 0,
          "dir row SLOTn");
    CHECK(ms_format_dir_row(row, sizeof row, V, 5) == 35 &&
          strcmp(row, "MIDSOAK.BAS         2294 R- 815D  5") == 0,
          "dir row 4-digit length");

    printf(fails ? "RESULT: %d FAIL\n" : "RESULT: ALL PASS\n", fails);
    return fails ? 1 : 0;
}
