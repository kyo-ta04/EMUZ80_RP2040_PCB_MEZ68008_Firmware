/*
 * minishell.h - MEZ68008 mini-shell (DOS-face subset) pure part.
 *
 * Spec parsing, name resolution and DIR row formatting for the
 * 0.05 boot-menu file verbs (DIR / COPY / DEL / REN / TYPE).
 * SDK-free and I/O-free (EMUC shell_core.h style): the slot
 * table arrives as ms_view_t rows built by the caller, so
 * tools/minishell_host_test.c can test the semantics with gcc.
 * The .c side owns the line reader, confirmations, printing
 * and the slotdev mutation helpers.
 *
 * Semantics mirror the BASIC file face (70-ext1-drive.asm /
 * 70-ext1-direct.asm FILESH):
 *   - bare-name reads search A: first, then fall back to B:
 *   - writes land on A: only; B: is read-only
 *   - a name must not duplicate another A: slot (FSP_DUP)
 *   - DIR rows are byte-identical to BASIC FILES rows
 *     (name 17, length width 7, RW, sum, slot %2d last;
 *     length-0 rows blank-pad the sum field)
 * Subset divergences (recon rulings): no wildcards, no SLOTn
 * input form (numeric slot only), no RUN verb.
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
    MS_TOO_BIG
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

/* Read resolution (TYPE, COPY source, DEL, REN target base):
 * bare names search A: then fall back to B:; explicit drives
 * stay in their band.  Slot forms must name a present slot;
 * "n:NAME" also requires the name to match.  drive_only is
 * not a file spec here. */
static inline ms_err_t ms_resolve_read(const ms_view_t *v, uint32_t nvalid,
                                       uint32_t acount, const ms_spec_t *sp,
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
    } else {
        s = ms_find_name(v, 0, acount, sp->name);
        if (s < 0) s = ms_find_name(v, acount, nvalid, sp->name);
    }
    if (s < 0) return MS_NOT_FOUND;
    *slot_out = (uint32_t)s;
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

/* COPY destination resolution.  dst_sp may be NULL (omitted):
 * the source name is used.  On MS_OK, *slot_out is the A:
 * destination slot, dst_name (MS_NAME_MAX+1) the name to
 * register, and *overwrite says the slot already holds a
 * file (caller confirms).  src_slot/src_name describe the
 * already-resolved source. */
static inline ms_err_t ms_resolve_copy_dest(const ms_view_t *v,
                                            uint32_t nvalid, uint32_t acount,
                                            const ms_spec_t *dst_sp,
                                            uint32_t src_slot,
                                            const char *src_name,
                                            uint32_t *slot_out,
                                            char *dst_name,
                                            bool *overwrite) {
    (void)nvalid;
    char want[MS_NAME_MAX + 1];
    int32_t dst = -1;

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

/* REN target resolution: A: only.  A bare name found only on
 * B: (or an explicit B: / B-band numeric) is ACCESS_DENIED,
 * mirroring BASIC KILL's band ?FC.  Numeric A: slots resolve
 * even when unnamed+empty (naming an empty slot is allowed). */
static inline ms_err_t ms_resolve_ren_target(const ms_view_t *v,
                                             uint32_t nvalid, uint32_t acount,
                                             const ms_spec_t *sp,
                                             uint32_t *slot_out) {
    if (sp->drive_only) return MS_INVALID;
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

#endif /* MINISHELL_H */
