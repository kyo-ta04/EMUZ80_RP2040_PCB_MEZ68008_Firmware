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
#define NV 9u   /* valid slots 0..8 (B: 4..8) */

/* Fake slot table mirroring the shipped state plus test files:
 *   0 ART.BAS    314 RW D05D   (A: copy of the catalog file)
 *   1 (unnamed)    0
 *   2 (unnamed)  100 RW 1234   (SLOT2 row)
 *   3 EMPTY.BAS    0 RW        (named empty)
 *   4 ASCIIART.BAS 314 R- D05D
 *   5 MIDSOAK.BAS 2294 R- 815D
 *   6 S7PROBE.BAS 199 R- 7210
 *   7 EHBASIC.COM 16384 R- 090C
 *   8 MSBASIC.COM 29424 R- 334F
 */
static ms_view_t V[NV] = {
    { "ART.BAS",      7,  314, 0xD05D, true  },
    { "",             0,    0, 0x0000, true  },
    { "",             0,  100, 0x1234, true  },
    { "EMPTY.BAS",    9,    0, 0x0000, true  },
    { "ASCIIART.BAS", 12, 314, 0xD05D, false },
    { "MIDSOAK.BAS",  11, 2294, 0x815D, false },
    { "S7PROBE.BAS",  11, 199, 0x7210, false },
    { "EHBASIC.COM",  11, 16384, 0x090C, false },
    { "MSBASIC.COM",  11, 29424, 0x334F, false },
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
    CHECK(resolve_read("EHBASIC.COM", &slot) == MS_OK && slot == 7,
          "bare read EHBASIC.COM slot 7");
    CHECK(resolve_read("B:MSBASIC.COM", &slot) == MS_OK && slot == 8,
          "explicit B:MSBASIC.COM slot 8");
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
    /* MSBASIC.COM source: omitted dest allocates same name. */
    CHECK(ms_resolve_copy_dest(V, NV, AC, NULL, 8, "MSBASIC.COM",
                               &slot, dname, &ow) == MS_OK &&
          slot == 1 && strcmp(dname, "MSBASIC.COM") == 0 && !ow,
          "copy MSBASIC.COM dest omitted allocates A:");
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
          ms_dir_visible(V, 4, AC) && ms_dir_visible(V, 7, AC) &&
          ms_dir_visible(V, 8, AC), "dir visibility rules");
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
    CHECK(ms_format_dir_row(row, sizeof row, V, 7) == 35 &&
          strcmp(row, "EHBASIC.COM        16384 R- 090C  7") == 0,
          "dir row EHBASIC.COM slot 7");
    CHECK(ms_format_dir_row(row, sizeof row, V, 8) == 35 &&
          strcmp(row, "MSBASIC.COM        29424 R- 334F  8") == 0,
          "dir row MSBASIC.COM slot 8");

    /* --- command-line parsing (A> / B> face) --- */
    ms_cmd_t cmd;
    ms_parse_cmd("DIR", &cmd);
    CHECK(cmd.verb == MS_V_DIR && cmd.nargs == 0, "cmd DIR bare");
    ms_parse_cmd("dir B:", &cmd);
    CHECK(cmd.verb == MS_V_DIR && cmd.nargs == 1 &&
          strcmp(cmd.arg1, "B:") == 0, "cmd dir lowercase + arg");
    ms_parse_cmd("  COPY  B:ASCIIART.BAS   A:ART.BAS ", &cmd);
    CHECK(cmd.verb == MS_V_COPY && cmd.nargs == 2 &&
          strcmp(cmd.arg1, "B:ASCIIART.BAS") == 0 &&
          strcmp(cmd.arg2, "A:ART.BAS") == 0, "cmd COPY two args, spaces");
    ms_parse_cmd("COPY a b c", &cmd);
    CHECK(cmd.verb == MS_V_COPY && cmd.nargs == 3, "cmd nargs counts extras");
    ms_parse_cmd("B:", &cmd);
    CHECK(cmd.verb == MS_V_DRIVESW && cmd.drive == 2, "cmd drive switch B:");
    ms_parse_cmd("a:", &cmd);
    CHECK(cmd.verb == MS_V_DRIVESW && cmd.drive == 1, "cmd drive switch a:");
    ms_parse_cmd("B:FOO", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN, "cmd B:FOO is not a drive switch");
    ms_parse_cmd("B: FOO", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN, "cmd B: with arg is not a drive switch");
    ms_parse_cmd("?", &cmd);
    CHECK(cmd.verb == MS_V_HELP, "cmd ? is HELP");
    ms_parse_cmd("basic", &cmd);
    CHECK(cmd.verb == MS_V_BASIC, "cmd BASIC lowercase");
    ms_parse_cmd("EHBASIC", &cmd);
    CHECK(cmd.verb == MS_V_EHBASIC, "cmd EHBASIC");
    ms_parse_cmd("TRANSFER 2", &cmd);
    CHECK(cmd.verb == MS_V_TRANSFER && cmd.nargs == 1 &&
          strcmp(cmd.arg1, "2") == 0, "cmd TRANSFER slot arg");
    ms_parse_cmd("TRANSFER", &cmd);
    CHECK(cmd.verb == MS_V_TRANSFER && cmd.nargs == 0, "cmd TRANSFER bare");
    ms_parse_cmd("", &cmd);
    CHECK(cmd.verb == MS_V_NONE, "cmd empty line");
    ms_parse_cmd("   ", &cmd);
    CHECK(cmd.verb == MS_V_NONE, "cmd spaces only");
    ms_parse_cmd("FOO", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN, "cmd unknown verb");
    ms_parse_cmd("DIRX", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN, "cmd DIRX unknown (no prefix match)");
    ms_parse_cmd("TYPE\tART.BAS", &cmd);
    CHECK(cmd.verb == MS_V_TYPE && cmd.nargs == 1, "cmd tab separator");
    ms_parse_cmd("COPY 1234567890123456789012345", &cmd);
    CHECK(cmd.arg_too_long, "cmd overlong arg flagged");

    /* --- current-drive read resolution --- */
    {
        ms_spec_t s2;
        /* B> bare read: B: first. */
        CHECK(parse("ASCIIART.BAS", &s2) == MS_OK &&
              ms_resolve_read_cur(V, NV, AC, &s2, 2, &slot) == MS_OK &&
              slot == 4, "cur B bare read finds B:");
        /* B> bare read falls back to A:. */
        CHECK(parse("ART.BAS", &s2) == MS_OK &&
              ms_resolve_read_cur(V, NV, AC, &s2, 2, &slot) == MS_OK &&
              slot == 0, "cur B bare read falls back to A:");
        /* Shadow: name on both drives; current drive wins. */
        V[1].name = "ASCIIART.BAS"; V[1].name_len = 12; V[1].len = 10;
        CHECK(parse("ASCIIART.BAS", &s2) == MS_OK &&
              ms_resolve_read_cur(V, NV, AC, &s2, 2, &slot) == MS_OK &&
              slot == 4, "cur B shadow: B: wins");
        CHECK(parse("ASCIIART.BAS", &s2) == MS_OK &&
              ms_resolve_read_cur(V, NV, AC, &s2, 1, &slot) == MS_OK &&
              slot == 1, "cur A shadow: A: wins");
        V[1].name = ""; V[1].name_len = 0; V[1].len = 0;
        /* Explicit drive ignores current drive. */
        CHECK(parse("A:ART.BAS", &s2) == MS_OK &&
              ms_resolve_read_cur(V, NV, AC, &s2, 2, &slot) == MS_OK &&
              slot == 0, "cur B explicit A: still A:");
    }

    /* --- write guard / write-protect at B> --- */
    {
        ms_spec_t s2;
        CHECK(parse("X.BAS", &s2) == MS_OK &&
              ms_write_guard(&s2, 2) == MS_WRITE_PROTECT,
              "guard: bare write at B> protected");
        CHECK(parse("X.BAS", &s2) == MS_OK &&
              ms_write_guard(&s2, 1) == MS_OK,
              "guard: bare write at A> ok");
        CHECK(parse("A:X.BAS", &s2) == MS_OK &&
              ms_write_guard(&s2, 2) == MS_OK,
              "guard: explicit A: at B> ok");
        CHECK(parse("1", &s2) == MS_OK &&
              ms_write_guard(&s2, 2) == MS_OK,
              "guard: numeric slot at B> ok");
        /* COPY dest at B>: bare name protected, omitted ok,
         * explicit A: ok. */
        CHECK(parse("NEW.BAS", &s2) == MS_OK &&
              ms_resolve_copy_dest_cur(V, NV, AC, &s2, 2, 4,
                                       "ASCIIART.BAS", &slot, dname, &ow) ==
                  MS_WRITE_PROTECT,
              "copy bare dest at B> protected");
        CHECK(ms_resolve_copy_dest_cur(V, NV, AC, NULL, 2, 4,
                                       "ASCIIART.BAS", &slot, dname, &ow) ==
                  MS_OK && slot == 1,
              "copy omitted dest at B> allocates A:");
        CHECK(parse("A:NEW.BAS", &s2) == MS_OK &&
              ms_resolve_copy_dest_cur(V, NV, AC, &s2, 2, 4,
                                       "ASCIIART.BAS", &slot, dname, &ow) ==
                  MS_OK,
              "copy explicit A: dest at B> ok");
        /* REN target at B>: bare protected, explicit A: ok. */
        CHECK(parse("ART.BAS", &s2) == MS_OK &&
              ms_resolve_ren_target_cur(V, NV, AC, &s2, 2, &slot) ==
                  MS_WRITE_PROTECT,
              "ren bare target at B> protected");
        CHECK(parse("A:ART.BAS", &s2) == MS_OK &&
              ms_resolve_ren_target_cur(V, NV, AC, &s2, 2, &slot) ==
                  MS_OK && slot == 0,
              "ren explicit A: target at B> ok");
    }

    /* --- DIR range per drive --- */
    {
        uint32_t lo, hi;
        ms_dir_range(1, AC, NV, &lo, &hi);
        CHECK(lo == 0 && hi == AC, "dir range A:");
        ms_dir_range(2, AC, NV, &lo, &hi);
        CHECK(lo == AC && hi == NV, "dir range B:");
    }

    /* --- DUMP verb parsing --- */
    ms_parse_cmd("DUMP ASCIIART.BAS", &cmd);
    CHECK(cmd.verb == MS_V_DUMP && cmd.nargs == 1, "cmd DUMP");
    ms_parse_cmd("punch B:MSBASIC.COM", &cmd);
    CHECK(cmd.verb == MS_V_DUMP && cmd.nargs == 1, "cmd PUNCH alias");

    /* --- COM launch by name (program resolution) --- */
    CHECK(ms_resolve_program(V, NV, AC, "MSBASIC", 1, &slot) == MS_OK &&
          slot == 8, "prog bare MSBASIC -> B: slot 8");
    CHECK(ms_resolve_program(V, NV, AC, "EHBASIC", 1, &slot) == MS_OK &&
          slot == 7, "prog bare EHBASIC -> slot 7");
    CHECK(ms_resolve_program(V, NV, AC, "B:MSBASIC", 1, &slot) == MS_OK &&
          slot == 8, "prog B:MSBASIC -> slot 8");
    CHECK(ms_resolve_program(V, NV, AC, "b:msbasic.com", 1, &slot) ==
              MS_OK && slot == 8,
          "prog b:msbasic.com lowercase + ext -> slot 8");
    CHECK(ms_resolve_program(V, NV, AC, "MSBASIC.COM", 2, &slot) ==
              MS_OK && slot == 8,
          "prog MSBASIC.COM at B> -> slot 8");
    CHECK(ms_resolve_program(V, NV, AC, "A:MSBASIC", 1, &slot) ==
              MS_NOT_FOUND,
          "prog A:MSBASIC not on A: (explicit drive honored)");
    CHECK(ms_resolve_program(V, NV, AC, "MSBASIC.BAS", 1, &slot) ==
              MS_INVALID,
          "prog wrong extension invalid");
    CHECK(ms_resolve_program(V, NV, AC, "ASCIIART", 1, &slot) ==
              MS_NOT_FOUND,
          "prog ASCIIART (only .BAS exists) not found");
    CHECK(ms_resolve_program(V, NV, AC, "NOSUCH", 1, &slot) ==
              MS_NOT_FOUND,
          "prog unknown not found");
    CHECK(ms_resolve_program(V, NV, AC, "B:", 1, &slot) == MS_INVALID,
          "prog drive-only invalid");
    CHECK(ms_resolve_program(V, NV, AC, ".COM", 1, &slot) == MS_INVALID,
          "prog empty base invalid");
    CHECK(ms_resolve_program(V, NV, AC, "1234567890123", 1, &slot) ==
              MS_NOT_FOUND,
          "prog 13-char dotless name cannot fit .COM");
    /* A: copy shadows B: at A>, B: wins at B>. */
    V[1].name = "MSBASIC.COM"; V[1].name_len = 11; V[1].len = 29424;
    CHECK(ms_resolve_program(V, NV, AC, "MSBASIC", 1, &slot) == MS_OK &&
          slot == 1, "prog A: copy shadows at A>");
    CHECK(ms_resolve_program(V, NV, AC, "MSBASIC", 2, &slot) == MS_OK &&
          slot == 8, "prog B: wins at B>");
    CHECK(ms_resolve_program(V, NV, AC, "A:MSBASIC", 2, &slot) == MS_OK &&
          slot == 1, "prog explicit A: at B> -> A: copy");
    V[1].name = ""; V[1].name_len = 0; V[1].len = 0;
    /* The parser keeps the raw token for the fallback. */
    ms_parse_cmd("B:MSBASIC", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN && cmd.nargs == 0 &&
          strcmp(cmd.verb_tok, "B:MSBASIC") == 0,
          "cmd B:MSBASIC unknown with raw token");
    ms_parse_cmd("MSBASIC X", &cmd);
    CHECK(cmd.verb == MS_V_UNKNOWN && cmd.nargs == 1,
          "cmd MSBASIC with arg (caller: Bad command)");

    /* --- uuencode encoder (DUMP) --- */
    {
        char ul[62];
        CHECK(ms_uu_encode_line((const uint8_t *)"", 0, ul) == 1 &&
              strcmp(ul, "`") == 0, "uu empty -> terminator");
        CHECK(ms_uu_encode_line((const uint8_t *)"A", 1, ul) == 5 &&
              strcmp(ul, "!00``") == 0, "uu 1 byte");
        CHECK(ms_uu_encode_line((const uint8_t *)"Cat", 3, ul) == 5 &&
              strcmp(ul, "#0V%T") == 0, "uu Cat");
        uint8_t seq[46];
        for (uint32_t i = 0; i < 46; i++) seq[i] = (uint8_t)i;
        CHECK(ms_uu_encode_line(seq, 45, ul) == 61 &&
              strcmp(ul, "M``$\"`P0%!@<(\"0H+#`T.#Q`1$A,4%187&!D:&QP="
                         "'A\\@(2(C)\"4F)R@I*BLL") == 0,
              "uu 45 bytes");
        CHECK(ms_uu_encode_line(seq + 45, 1, ul) == 5 &&
              strcmp(ul, "!+0``") == 0, "uu 46th byte line");
        /* ASCIIART.BAS (CRLF master) first two lines, pinned
         * against the Python uuencode reference (backtick
         * zero form; stdlib uudecode round-trips it). */
        static const char art[] =
            "10 FOR Y=-12 TO 12\r\n20 FOR X=-39 TO 39\r\n30 CX"
            "=X*0.0458\r\n40 CY=Y*0.08333\r\n50 ZX=CX\r\n60 ZY=C";
        CHECK(ms_uu_encode_line((const uint8_t *)art, 45, ul) == 61 &&
              strcmp(ul, "M,3`@1D]2(%D]+3$R(%1/(#$R#0HR,\"!&3U(@6#TM,"
                         "SD@5$\\@,SD-\"C,P($-8") == 0,
              "uu ASCIIART line 1");
        CHECK(ms_uu_encode_line((const uint8_t *)art + 45, 45, ul) == 61 &&
              strcmp(ul, "M/5@J,\"XP-#4X#0HT,\"!#63U9*C`N,#@S,S,-\"C4P"
                         "(%I8/4-8#0HV,\"!:63U#") == 0,
              "uu ASCIIART line 2");
    }

    printf(fails ? "RESULT: %d FAIL\n" : "RESULT: ALL PASS\n", fails);
    return fails ? 1 : 0;
}
