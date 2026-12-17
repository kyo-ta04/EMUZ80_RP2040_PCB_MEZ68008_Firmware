/*
 * minishell.h - MEZ68008 mini-shell (DOS-face subset) pure part.
 *
 * Command-line parsing, spec parsing, name resolution and DIR
 * row formatting for the 0.05 DOS-style shell prompt (A> / B>):
 * DIR / COPY / DEL / REN / TYPE / DUMP (PUNCH) / HELP / BASIC /
 * EHBASIC / TRANSFER, the A: / B: drive switch, and DOS-style
 * COM launch by name (an unknown verb resolves NAME.COM).
 * SDK-free and
 * I/O-free (EMUC shell_core.h style): the slot table arrives
 * as ms_view_t rows built by the caller, so
 * tools/minishell_host_test.c can test the semantics with gcc.
 * The .c side owns the line reader, confirmations, printing
 * and the slotdev mutation helpers.
 *
 * Semantics mirror the BASIC file face (70-ext1-drive.asm /
 * 70-ext1-direct.asm FILESH), extended with a current drive:
 *   - bare-name reads search the current drive first, then
 *     fall back to the other drive (A->B at A>, B->A at B>)
 *   - writes land on A: only; B: is read-only.  A bare write
 *     name at B> is a write-protect error; explicit A: forms
 *     and numeric A: slots always work
 *   - a name must not duplicate another A: slot (FSP_DUP)
 *   - DIR rows are byte-identical to BASIC FILES rows
 *     (name 17, length width 7, RW, sum, slot %2d last;
 *     length-0 rows blank-pad the sum field); DIR lists the
 *     current drive (DIR A: / DIR B: override)
 * Subset divergences (recon rulings): no wildcards, no SLOTn
 * input form (numeric slot only), no RUN verb.  COM launch
 * takes no arguments (a command tail is a Bad command).
 */

#ifndef MINISHELL_H
#define MINISHELL_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define MS_NAME_MAX 16u

typedef enum {
    MS_OK = 0,
    MS_NOT_FOUND,
    MS_INVALID,
    MS_ACCESS_DENIED,
    MS_DUPLICATE,
    MS_NO_FREE,
    MS_SELF_COPY,
    MS_TOO_BIG,
    MS_WRITE_PROTECT
} ms_err_t;

/* One slot as the shell sees it.  name is "" (name_len 0) for
 * an unnamed slot; stored names are uppercase.  writable is
 * the slot-device STA bit1 equivalent (A: band, not full). */
typedef struct {
    const char *name;
    uint32_t name_len;
    uint32_t len;
    uint16_t sum;
    bool writable;
} ms_view_t;

/* A parsed filespec.  drive: 0 = bare, 1 = A:, 2 = B:.
 * Slot forms ("n", "n:NAME") set has_slot.  "A:" / "B:" alone
 * set drive_only.  name is validated and uppercased. */
typedef struct {
    int drive;
    bool drive_only;
    bool has_slot;
    uint32_t slot;
    bool has_name;
    char name[MS_NAME_MAX + 1];
} ms_spec_t;

static inline bool ms_name_char_ok(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

static inline char ms_up(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* Validate a bare file name (1..16 chars) and uppercase it
 * into out (MS_NAME_MAX+1 bytes). */
static inline ms_err_t ms_name_norm(const char *s, char *out) {
    uint32_t n = 0;
    for (; s[n]; n++) {
        if (!ms_name_char_ok(s[n])) return MS_INVALID;
        if (n < MS_NAME_MAX) out[n] = ms_up(s[n]);
    }
    if (n < 1 || n > MS_NAME_MAX) return MS_INVALID;
    out[n] = '\0';
    return MS_OK;
}

static inline ms_err_t ms_parse_spec(const char *s, ms_spec_t *sp) {
    memset(sp, 0, sizeof *sp);
    if (!s || !*s) return MS_INVALID;

    /* Drive prefix "A:" / "B:" (either case). */
    if (s[1] == ':' && (ms_up(s[0]) == 'A' || ms_up(s[0]) == 'B')) {
        sp->drive = (ms_up(s[0]) == 'A') ? 1 : 2;
        if (!s[2]) {
            sp->drive_only = true;
            return MS_OK;
        }
        ms_err_t e = ms_name_norm(s + 2, sp->name);
        if (e != MS_OK) return e;
        sp->has_name = true;
        return MS_OK;
    }

    /* Numeric forms: "n" or "n:NAME". */
    if (s[0] >= '0' && s[0] <= '9') {
        uint32_t v = 0;
        uint32_t i = 0;
        for (; s[i] >= '0' && s[i] <= '9'; i++) {
            v = v * 10u + (uint32_t)(s[i] - '0');
            if (v > 9999u) return MS_INVALID;
        }
        sp->has_slot = true;
        sp->slot = v;
        if (!s[i]) return MS_OK;
        if (s[i] != ':') return MS_INVALID;
        ms_err_t e = ms_name_norm(s + i + 1, sp->name);
        if (e != MS_OK) return e;
        sp->has_name = true;
        return MS_OK;
    }

    /* Bare name. */
    ms_err_t e = ms_name_norm(s, sp->name);
    if (e != MS_OK) return e;
    sp->has_name = true;
    return MS_OK;
}

/* ---- command-line parsing (A> / B> prompt face) ---- */

typedef enum {
    MS_V_NONE = 0,      /* empty line: reprompt */
    MS_V_DIR,
    MS_V_COPY,
    MS_V_DEL,
    MS_V_REN,
    MS_V_TYPE,
    MS_V_DUMP,          /* uuencode dump (alias PUNCH) */
    MS_V_HELP,
    MS_V_BASIC,         /* launch MS-BASIC 68K R2.10-64KB */
    MS_V_EHBASIC,       /* launch EhBASIC */
    MS_V_TRANSFER,      /* payload receive into an A: slot */
    MS_V_DRIVESW,       /* "A:" / "B:" alone: switch drive */
    MS_V_UNKNOWN
} ms_verb_t;

#define MS_ARG_MAX 24u  /* drive prefix + 16-char name + slack */

typedef struct {
    ms_verb_t verb;
    int drive;                  /* DRIVESW target: 1 = A, 2 = B */
    int nargs;                  /* argument tokens seen (0..) */
    bool arg_too_long;          /* an argument exceeded MS_ARG_MAX */
    bool verb_too_long;         /* verb token exceeded MS_ARG_MAX */
    char verb_tok[MS_ARG_MAX + 1];  /* raw first token (COM launch) */
    char arg1[MS_ARG_MAX + 1];
    char arg2[MS_ARG_MAX + 1];
} ms_cmd_t;

static inline bool ms_tok_eq(const char *tok, uint32_t len,
                             const char *word) {
    uint32_t i = 0;
    while (word[i]) {
        if (i >= len || ms_up(tok[i]) != word[i]) return false;
        i++;
    }
    return i == len;
}

/* Parse one command line.  Tokens split on spaces/tabs; the
 * verb match is case-insensitive; argument tokens are copied
 * raw (spec validation happens in ms_parse_spec).  A line
 * that is exactly "A:" or "B:" (either case) is a drive
 * switch.  "?" is HELP.  nargs counts every argument token
 * so the caller can reject extras ("Too many parameters"). */
static inline void ms_parse_cmd(const char *line, ms_cmd_t *cmd) {
    memset(cmd, 0, sizeof *cmd);
    cmd->verb = MS_V_NONE;
    if (!line) return;

    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return;

    const char *tok = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    uint32_t tlen = (uint32_t)(p - tok);

    if (tlen == 2 && tok[1] == ':' &&
        (ms_up(tok[0]) == 'A' || ms_up(tok[0]) == 'B')) {
        /* Drive switch only when nothing follows. */
        const char *q = p;
        while (*q == ' ' || *q == '\t') q++;
        if (!*q) {
            cmd->verb = MS_V_DRIVESW;
            cmd->drive = (ms_up(tok[0]) == 'A') ? 1 : 2;
            return;
        }
    }

    /* Keep the raw first token: an unknown verb falls back
     * to DOS-style COM launch by name (ms_resolve_program). */
    if (tlen > MS_ARG_MAX) cmd->verb_too_long = true;
    {
        uint32_t n = tlen > MS_ARG_MAX ? MS_ARG_MAX : tlen;
        memcpy(cmd->verb_tok, tok, n);
        cmd->verb_tok[n] = '\0';
    }

    if (ms_tok_eq(tok, tlen, "DIR")) cmd->verb = MS_V_DIR;
    else if (ms_tok_eq(tok, tlen, "COPY")) cmd->verb = MS_V_COPY;
    else if (ms_tok_eq(tok, tlen, "DEL")) cmd->verb = MS_V_DEL;
    else if (ms_tok_eq(tok, tlen, "REN")) cmd->verb = MS_V_REN;
    else if (ms_tok_eq(tok, tlen, "TYPE")) cmd->verb = MS_V_TYPE;
    else if (ms_tok_eq(tok, tlen, "DUMP") || ms_tok_eq(tok, tlen, "PUNCH"))
        cmd->verb = MS_V_DUMP;
    else if (ms_tok_eq(tok, tlen, "HELP") || ms_tok_eq(tok, tlen, "?"))
        cmd->verb = MS_V_HELP;
    else if (ms_tok_eq(tok, tlen, "BASIC")) cmd->verb = MS_V_BASIC;
    else if (ms_tok_eq(tok, tlen, "EHBASIC")) cmd->verb = MS_V_EHBASIC;
    else if (ms_tok_eq(tok, tlen, "TRANSFER")) cmd->verb = MS_V_TRANSFER;
    else cmd->verb = MS_V_UNKNOWN;

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        tok = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        tlen = (uint32_t)(p - tok);
        cmd->nargs++;
        char *dst = (cmd->nargs == 1) ? cmd->arg1
                  : (cmd->nargs == 2) ? cmd->arg2 : NULL;
        if (tlen > MS_ARG_MAX) cmd->arg_too_long = true;
        if (dst) {
            uint32_t n = tlen > MS_ARG_MAX ? MS_ARG_MAX : tlen;
            memcpy(dst, tok, n);
            dst[n] = '\0';
        }
    }
}

/* DIR slot range for one drive: A: -> [0, acount),
 * B: -> [acount, nvalid). */
static inline void ms_dir_range(int drive, uint32_t acount,
                                uint32_t nvalid,
                                uint32_t *lo, uint32_t *hi) {
    if (drive == 2) {
        *lo = acount;
        *hi = nvalid;
    } else {
        *lo = 0;
        *hi = acount;
    }
}

static inline bool ms_slot_present(const ms_view_t *v) {
    return v->name_len > 0 || v->len > 0;
}

static inline bool ms_name_eq(const ms_view_t *v, const char *name) {
    uint32_t n = (uint32_t)strlen(name);
    return v->name_len == n && memcmp(v->name, name, n) == 0;
}

/* Find `name` in slots [lo, hi).  Returns slot or -1. */
static inline int32_t ms_find_name(const ms_view_t *v, uint32_t lo,
                                   uint32_t hi, const char *name) {
    for (uint32_t s = lo; s < hi; s++) {
        if (ms_name_eq(&v[s], name)) return (int32_t)s;
    }
    return -1;
}

/* Read resolution (TYPE, COPY source, DEL, REN target base)
 * with a current drive: bare names search the current drive
 * first, then fall back to the other drive; explicit drives
 * stay in their band.  Slot forms must name a present slot;
 * "n:NAME" also requires the name to match.  drive_only is
 * not a file spec here.  cur is 1 (A) or 2 (B). */
static inline ms_err_t ms_resolve_read_cur(const ms_view_t *v,
                                           uint32_t nvalid,
                                           uint32_t acount,
                                           const ms_spec_t *sp,
                                           int cur,
                                           uint32_t *slot_out) {
    if (sp->drive_only) return MS_INVALID;
    if (sp->has_slot) {
        if (sp->slot >= nvalid) return MS_NOT_FOUND;
        if (!ms_slot_present(&v[sp->slot])) return MS_NOT_FOUND;
        if (sp->has_name && !ms_name_eq(&v[sp->slot], sp->name)) {
            return MS_NOT_FOUND;
        }
        *slot_out = sp->slot;
        return MS_OK;
    }
    int32_t s;
    if (sp->drive == 2) {
        s = ms_find_name(v, acount, nvalid, sp->name);
    } else if (sp->drive == 1) {
        s = ms_find_name(v, 0, acount, sp->name);
    } else if (cur == 2) {
        s = ms_find_name(v, acount, nvalid, sp->name);
        if (s < 0) s = ms_find_name(v, 0, acount, sp->name);
    } else {
        s = ms_find_name(v, 0, acount, sp->name);
        if (s < 0) s = ms_find_name(v, acount, nvalid, sp->name);
    }
    if (s < 0) return MS_NOT_FOUND;
    *slot_out = (uint32_t)s;
    return MS_OK;
}

/* COM launch resolution (DOS behavior): the raw first token
 * of an unknown-verb line names a program.  An optional A:/B:
 * drive prefix is honored; the name part gets ".COM" appended
 * when it carries no extension, an explicit ".COM" is kept,
 * and any other extension is MS_INVALID (Bad command).  Bare
 * names search the current drive first, then the other (the
 * read order).  The candidate must fit the 16-char name cap,
 * so a dotless name longer than 12 chars can never match.
 * Numeric slot forms are not programs here. */
static inline ms_err_t ms_resolve_program(const ms_view_t *v,
                                          uint32_t nvalid,
                                          uint32_t acount,
                                          const char *tok,
                                          int cur,
                                          uint32_t *slot_out) {
    if (!tok || !*tok) return MS_INVALID;
    int drive = 0;
    const char *namepart = tok;
    if (tok[1] == ':' && (ms_up(tok[0]) == 'A' || ms_up(tok[0]) == 'B')) {
        drive = (ms_up(tok[0]) == 'A') ? 1 : 2;
        namepart = tok + 2;
        if (!*namepart) return MS_INVALID;
    }
    char name[MS_NAME_MAX + 1];
    ms_err_t e = ms_name_norm(namepart, name);
    if (e != MS_OK) return e;

    char cand[MS_NAME_MAX + 1];
    uint32_t nl = (uint32_t)strlen(name);
    int32_t dot = -1;
    for (uint32_t i = 0; i < nl; i++) {
        if (name[i] == '.') dot = (int32_t)i;
    }
    if (dot < 0) {
        if (nl + 4u > MS_NAME_MAX) return MS_NOT_FOUND;
        memcpy(cand, name, nl);
        memcpy(cand + nl, ".COM", 5u);
    } else {
        if (dot == 0) return MS_INVALID;      /* empty base */
        if (strcmp(name + dot, ".COM") != 0) return MS_INVALID;
        memcpy(cand, name, nl + 1u);
    }

    int32_t s;
    if (drive == 2) {
        s = ms_find_name(v, acount, nvalid, cand);
    } else if (drive == 1) {
        s = ms_find_name(v, 0, acount, cand);
    } else if (cur == 2) {
        s = ms_find_name(v, acount, nvalid, cand);
        if (s < 0) s = ms_find_name(v, 0, acount, cand);
    } else {
        s = ms_find_name(v, 0, acount, cand);
        if (s < 0) s = ms_find_name(v, acount, nvalid, cand);
    }
    if (s < 0) return MS_NOT_FOUND;
    *slot_out = (uint32_t)s;
    return MS_OK;
}

/* Current-drive-A form (the pre-prompt-face rule). */
static inline ms_err_t ms_resolve_read(const ms_view_t *v, uint32_t nvalid,
                                       uint32_t acount, const ms_spec_t *sp,
                                       uint32_t *slot_out) {
    return ms_resolve_read_cur(v, nvalid, acount, sp, 1, slot_out);
}

/* Bare-write guard: a bare write name (no drive prefix, no
 * slot form) is allowed only at A>; at B> it is a
 * write-protect error.  Explicit A:/B: and numeric forms
 * pass the guard (their own band rules apply downstream). */
static inline ms_err_t ms_write_guard(const ms_spec_t *sp, int cur) {
    if (sp->drive == 0 && !sp->has_slot && !sp->drive_only && cur == 2) {
        return MS_WRITE_PROTECT;
    }
    return MS_OK;
}

/* First empty A: slot (unnamed, length 0), FSP_ALLOC's rule.
 * Returns slot or -1. */
static inline int32_t ms_alloc_a(const ms_view_t *v, uint32_t acount) {
    for (uint32_t s = 0; s < acount; s++) {
        if (v[s].name_len == 0 && v[s].len == 0) return (int32_t)s;
    }
    return -1;
}

/* Is `name` already registered on an A: slot other than
 * `except` (FSP_DUP's rule)?  except may be UINT32_MAX. */
static inline bool ms_name_taken_a(const ms_view_t *v, uint32_t acount,
                                   const char *name, uint32_t except) {
    for (uint32_t s = 0; s < acount; s++) {
        if (s != except && ms_name_eq(&v[s], name)) return true;
    }
    return false;
}

/* COPY destination resolution with a current drive.
 * dst_sp may be NULL (omitted): the source name is used and
 * the copy lands on A: at either prompt (the B> COPY src
 * idiom).  A bare destination name at B> is a write-protect
 * error; explicit A: forms and numeric A: slots always
 * work.  On MS_OK, *slot_out is the A: destination slot,
 * dst_name (MS_NAME_MAX+1) the name to register, and
 * *overwrite says the slot already holds a file (caller
 * confirms).  src_slot/src_name describe the resolved
 * source. */
static inline ms_err_t ms_resolve_copy_dest_cur(const ms_view_t *v,
                                                uint32_t nvalid,
                                                uint32_t acount,
                                                const ms_spec_t *dst_sp,
                                                int cur,
                                                uint32_t src_slot,
                                                const char *src_name,
                                                uint32_t *slot_out,
                                                char *dst_name,
                                                bool *overwrite) {
    (void)nvalid;
    char want[MS_NAME_MAX + 1];
    int32_t dst = -1;

    if (dst_sp) {
        ms_err_t g = ms_write_guard(dst_sp, cur);
        if (g != MS_OK) return g;
    }

    if (!dst_sp || dst_sp->drive_only) {
        if (dst_sp && dst_sp->drive == 2) return MS_ACCESS_DENIED;
        /* Omitted or "A:": source name, name-form resolution. */
        if (!src_name || !src_name[0]) return MS_INVALID;
        strcpy(want, src_name);
        dst = ms_find_name(v, 0, acount, want);
        if (dst < 0) dst = ms_alloc_a(v, acount);
        if (dst < 0) return MS_NO_FREE;
    } else if (dst_sp->has_slot) {
        if (dst_sp->slot >= acount) return MS_ACCESS_DENIED;
        dst = (int32_t)dst_sp->slot;
        if (dst_sp->has_name) {
            strcpy(want, dst_sp->name);
        } else {
            if (!src_name || !src_name[0]) return MS_INVALID;
            strcpy(want, src_name);
        }
        if (ms_name_taken_a(v, acount, want, (uint32_t)dst)) {
            return MS_DUPLICATE;
        }
    } else {
        if (dst_sp->drive == 2) return MS_ACCESS_DENIED;
        strcpy(want, dst_sp->name);
        dst = ms_find_name(v, 0, acount, want);
        if (dst < 0) dst = ms_alloc_a(v, acount);
        if (dst < 0) return MS_NO_FREE;
    }

    if ((uint32_t)dst == src_slot) return MS_SELF_COPY;
    strcpy(dst_name, want);
    *slot_out = (uint32_t)dst;
    *overwrite = ms_slot_present(&v[dst]);
    return MS_OK;
}

/* Current-drive-A form. */
static inline ms_err_t ms_resolve_copy_dest(const ms_view_t *v,
                                            uint32_t nvalid, uint32_t acount,
                                            const ms_spec_t *dst_sp,
                                            uint32_t src_slot,
                                            const char *src_name,
                                            uint32_t *slot_out,
                                            char *dst_name,
                                            bool *overwrite) {
    return ms_resolve_copy_dest_cur(v, nvalid, acount, dst_sp, 1,
                                    src_slot, src_name,
                                    slot_out, dst_name, overwrite);
}

/* REN target resolution: A: only.  A bare target name at B>
 * is a write-protect error (bare writes need A>).  A bare
 * name found only on B: (or an explicit B: / B-band numeric)
 * is ACCESS_DENIED, mirroring BASIC KILL's band ?FC.
 * Numeric A: slots resolve even when unnamed+empty (naming
 * an empty slot is allowed). */
static inline ms_err_t ms_resolve_ren_target_cur(const ms_view_t *v,
                                                 uint32_t nvalid,
                                                 uint32_t acount,
                                                 const ms_spec_t *sp,
                                                 int cur,
                                                 uint32_t *slot_out) {
    if (sp->drive_only) return MS_INVALID;
    {
        ms_err_t g = ms_write_guard(sp, cur);
        if (g != MS_OK) return g;
    }
    if (sp->has_slot) {
        if (sp->slot >= nvalid) return MS_NOT_FOUND;
        if (sp->slot >= acount) return MS_ACCESS_DENIED;
        if (sp->has_name && v[sp->slot].name_len > 0 &&
            !ms_name_eq(&v[sp->slot], sp->name)) {
            return MS_NOT_FOUND;
        }
        *slot_out = sp->slot;
        return MS_OK;
    }
    if (sp->drive == 2) return MS_ACCESS_DENIED;
    int32_t s = ms_find_name(v, 0, acount, sp->name);
    if (s >= 0) {
        *slot_out = (uint32_t)s;
        return MS_OK;
    }
    if (sp->drive == 0 &&
        ms_find_name(v, acount, nvalid, sp->name) >= 0) {
        return MS_ACCESS_DENIED;    /* exists, but read-only */
    }
    return MS_NOT_FOUND;
}

/* Current-drive-A form. */
static inline ms_err_t ms_resolve_ren_target(const ms_view_t *v,
                                             uint32_t nvalid, uint32_t acount,
                                             const ms_spec_t *sp,
                                             uint32_t *slot_out) {
    return ms_resolve_ren_target_cur(v, nvalid, acount, sp, 1, slot_out);
}

/* DIR visibility, FILES' rule: named slots always show;
 * unnamed B: slots hide; unnamed empty A: slots hide. */
static inline bool ms_dir_visible(const ms_view_t *v, uint32_t slot,
                                  uint32_t acount) {
    if (v[slot].name_len > 0) return true;
    if (slot >= acount) return false;
    return v[slot].len > 0;
}

static inline uint32_t ms_free_a_slots(const ms_view_t *v, uint32_t acount) {
    uint32_t n = 0;
    for (uint32_t s = 0; s < acount; s++) {
        if (v[s].name_len == 0 && v[s].len == 0) n++;
    }
    return n;
}

/* Format one DIR row, byte-identical to a BASIC FILES row
 * (without the trailing newline):
 *   name(17) len(7) SP R[W-] SP sum4|4SP SP slot(2)
 * Returns the length written (35), or -1 if cap is short. */
static inline int ms_format_dir_row(char *buf, uint32_t cap,
                                    const ms_view_t *v, uint32_t slot) {
    char namebuf[MS_NAME_MAX + 1];
    const char *nm;
    if (v[slot].name_len > 0) {
        nm = v[slot].name;
    } else {
        /* "SLOTn" (A: slots only reach here, n < 10 in
         * practice; format generically anyway). */
        uint32_t n = slot;
        char dig[12];
        uint32_t d = 0;
        if (n == 0) dig[d++] = '0';
        while (n > 0) { dig[d++] = (char)('0' + (n % 10u)); n /= 10u; }
        uint32_t p = 0;
        namebuf[p++] = 'S'; namebuf[p++] = 'L';
        namebuf[p++] = 'O'; namebuf[p++] = 'T';
        while (d > 0) namebuf[p++] = dig[--d];
        namebuf[p] = '\0';
        nm = namebuf;
    }

    /* length, width 7 right-aligned */
    char lenbuf[12];
    {
        uint32_t n = v[slot].len;
        char dig[12];
        uint32_t d = 0;
        if (n == 0) dig[d++] = '0';
        while (n > 0) { dig[d++] = (char)('0' + (n % 10u)); n /= 10u; }
        uint32_t p = 0;
        while (p + d < 7u) lenbuf[p++] = ' ';
        while (d > 0) lenbuf[p++] = dig[--d];
        lenbuf[p] = '\0';
    }

    char sumbuf[5];
    if (v[slot].len > 0) {
        static const char hexd[] = "0123456789ABCDEF";
        sumbuf[0] = hexd[(v[slot].sum >> 12) & 0xFu];
        sumbuf[1] = hexd[(v[slot].sum >> 8) & 0xFu];
        sumbuf[2] = hexd[(v[slot].sum >> 4) & 0xFu];
        sumbuf[3] = hexd[v[slot].sum & 0xFu];
    } else {
        sumbuf[0] = sumbuf[1] = sumbuf[2] = sumbuf[3] = ' ';
    }
    sumbuf[4] = '\0';

    /* Assemble: %-17s %7s " R" W/- " " sum4 " " %2u */
    uint32_t need = 17u + 7u + 1u + 2u + 1u + 4u + 1u + 2u + 1u;
    if (cap < need) return -1;
    uint32_t p = 0;
    uint32_t nl = (uint32_t)strlen(nm);
    for (uint32_t i = 0; i < 17u; i++) buf[p++] = (i < nl) ? nm[i] : ' ';
    for (uint32_t i = 0; i < 7u; i++) buf[p++] = lenbuf[i];
    buf[p++] = ' ';
    buf[p++] = 'R';
    buf[p++] = v[slot].writable ? 'W' : '-';
    buf[p++] = ' ';
    for (uint32_t i = 0; i < 4u; i++) buf[p++] = sumbuf[i];
    buf[p++] = ' ';
    buf[p++] = (slot >= 10u) ? (char)('0' + (slot / 10u) % 10u) : ' ';
    buf[p++] = (char)('0' + (slot % 10u));
    buf[p] = '\0';
    return (int)p;
}

/* ---- uuencode (DUMP / PUNCH paper-tape punch) ---- */

/* One uuencode character for a 6-bit value (0 -> '`', the
 * space-free form; the transfer receiver accepts both). */
static inline char ms_uu_enc(int v) {
    return v == 0 ? '`' : (char)(v + 32);
}

/* Encode one uuencode line (no newline) for chunk p[0..n),
 * n <= 45: a length character plus 4 chars per 3 bytes.
 * Writes at most 61 chars + NUL (buf needs 62 bytes) and
 * returns the length written.  n == 0 yields the "`"
 * terminator line. */
static inline uint32_t ms_uu_encode_line(const uint8_t *p, uint32_t n,
                                         char *buf) {
    if (n > 45u) n = 45u;
    uint32_t o = 0;
    buf[o++] = ms_uu_enc((int)n);
    for (uint32_t j = 0; j < n; j += 3u) {
        uint8_t g[3] = {0, 0, 0};
        for (uint32_t t = 0; t < 3u && j + t < n; t++) g[t] = p[j + t];
        buf[o++] = ms_uu_enc(g[0] >> 2);
        buf[o++] = ms_uu_enc(((g[0] & 3) << 4) | (g[1] >> 4));
        buf[o++] = ms_uu_enc(((g[1] & 15) << 2) | (g[2] >> 6));
        buf[o++] = ms_uu_enc(g[2] & 63);
    }
    buf[o] = '\0';
    return o;
}

#endif /* MINISHELL_H */
