#!/usr/bin/env python3
"""mez64K PHYSICAL gate: the MEZ08P variants (mez08p /
ext-mez08p) -- the MEZ08 layout with physical BASIC-visible
addressing (ADDRBASE 0), under emu_mez08.

The spec (Kyo, 2026-11-28): from BASIC, USR()/PEEK/POKE-
family addresses are physical $0000-$FFFF used as-is --
PEEK/POKE read and write exactly what a memory dump
shows, USR's vector holds the physical entry point, the
ACIA answers at its real $E000/$E001, and out-of-range
addresses (negative, or 65536 and above) are ?IQ ERROR
with no silent masking.

Gates, in order:
  1. build.py builds mez08p / ext-mez08p; sizes and BSD
     sums match the pins recorded at the first build
     (2026-11-28).
  2. Branch checkers on the ext-mez08p listing ("0 bad").
  2b. Odd-address parity checker on both listings.
  3. Banner: "MEZ08-P REV.1" / "MEZ08-EXT-P REV.1" and
     "38656 BYTES FREE", in order before READY, on both
     images.
  4. The physical spec session against ext-mez08p:
     run_ext1.py's SESSION with its two address blocks
     translated from ZPBASE-relative logical notation to
     physical notation (the DEEK block's logical $9000
     becomes physical $D200 -- the same cells the logical
     session exercised on MEZ; the USR routine moves from
     logical $6000 to physical $A200 and its vector from
     logical $334 to physical $4534), plus physical-only
     checks the logical family cannot pass: the reset
     vector bytes at PEEK(0..3), WAIT on the ACIA status
     register at its real $E001, and ?IQ at 65536.
  4b. A PEEK/POKE mini-session against the faithful
     mez08p (the faithful flavour has no EXT1 family, but
     its PEEK/POKE/WAIT are the same physical core).
  5. ASCIIART == CBM golden byte for byte on ext-mez08p,
     cycles compared like-for-like against ext-sim, as
     in run_mez08.py.

Exit status 0 = PASS.
"""
import re
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SIM = Path.home() / "workspace/mc68000-selfhost/sim"
EMU_MEZ = str(SIM / "emu_mez08")
EMU = str(SIM / "emu")

sys.path.insert(0, str(HERE))
import run_ext1 as x1  # SESSION, run_session, regions68, num, ...

MEZ_BIN = HERE / "msbasic68k-mez08p.bin"
MEZ_LST = HERE / "msbasic68k-mez08p.lst"
EXTMEZ_BIN = HERE / "msbasic68k-mez08p-ext.bin"
EXTMEZ_LST = HERE / "msbasic68k-mez08p-ext.lst"
EXTSIM_BIN = HERE / "msbasic68k-ext.bin"

PINS = {"msbasic68k-mez08p.bin": (13374, 5900),
        "msbasic68k-mez08p-ext.bin": (14346, 55274)}
BYTES_FREE = 38656

BAS = ROOT / "research" / "mez6502" / "ASCIIART.BAS"
GOLDEN_PATH = ROOT / "golden" / "asciiart-output.txt"

# Logical -> physical translation of the spec session's
# address literals (physical = $4200 + logical, the MEZ
# ZPBASE).  Only the DEEK block ($9000 page) and the USR
# block ($6000 routine) carry addresses; every other
# literal in SESSION is data, not an address.
ADDR_REPL = {"36864": "53760", "36865": "53761",
             "36866": "53762", "36867": "53763",
             "24576": "41472", "24577": "41473"}
VECTOR_LOGICAL = "POKE 820,96: POKE 821,0"
VECTOR_PHYSICAL = "POKE 17716,162: POKE 17717,0"


def physical_session():
    out = []
    changed = 0
    for kind, cmd, arg, want in x1.SESSION:
        new = cmd
        if new == VECTOR_LOGICAL:
            new = VECTOR_PHYSICAL
            changed += 1
        else:
            hit = False
            for src, dst in ADDR_REPL.items():
                if src in new:
                    new = new.replace(src, dst)
                    hit = True
            if hit:
                changed += 1
        out.append((kind, new, arg, want))
    return out, changed


def run_art(emu, image, tag, check):
    """ASCIIART on (emu, image); returns the emu's reported
    cycle count (100k-slice rounded, settle included) or None."""
    prog = [ln for ln in BAS.read_text().splitlines() if ln.strip()]
    lines = prog + ["RUN", 'PRINT "ZZX1";"END"']
    script = HERE / f"mez08p-{tag}-art.script"
    out = HERE / f"mez08p-{tag}-art.out"
    script.write_bytes(
        "".join(x1.fed_bytes(("L", ln, "", None)) for ln in lines)
        .encode("latin-1"))
    r = subprocess.run(
        [emu, "--image", str(image),
         "--masters", str(SIM / "masters"),
         "--script", str(script), "--out", str(out),
         "--until", "ZZX1END", "--settle", "2000000",
         "--maxcycles", "5000000000"],
        capture_output=True, text=True, timeout=1800)
    print(f"emu[{tag} art]:", r.stdout.strip(), f"(rc={r.returncode})")
    check(f"{tag}: art emu exit code 0", r.returncode == 0)
    m = re.search(r"after (\d+) cycles", r.stdout)
    cycles = int(m.group(1)) if m else None
    txb = out.read_bytes()
    golden = GOLDEN_PATH.read_bytes()
    pic = None
    i = txb.find(b"RUN\r\n")
    if i >= 0:
        pic = txb[i + 5: i + 5 + len(golden)]
    ok = pic is not None and pic == golden
    detail = ""
    if ok:
        detail = (f"sum16={x1.sum16(pic)} crc32="
                  f"{zlib.crc32(pic) & 0xFFFFFFFF:08X} "
                  f"cycles={cycles}")
    elif pic is not None and len(pic) == len(golden):
        k = next(n for n in range(len(golden)) if pic[n] != golden[n])
        detail = f"first mismatch at byte {k}"
    else:
        detail = "picture not extracted"
    check(f"{tag}: ASCIIART picture == golden (byte exact)", ok,
          detail)
    return cycles


def main() -> int:
    checks = []

    def check(name, ok, detail=""):
        checks.append((name, ok))
        print(("PASS" if ok else "FAIL"), "-", name, detail)

    # ---- 1. builds + pins ----
    for variant in ("mez08p", "ext-mez08p"):
        r = subprocess.run([sys.executable, str(HERE / "build.py"),
                            variant],
                           capture_output=True, text=True)
        check(f"build.py {variant} exit 0", r.returncode == 0,
              "" if r.returncode == 0 else r.stdout[-400:])
    for name, want in PINS.items():
        data = (HERE / name).read_bytes()
        got = (len(data), x1.bsd_sum(data))
        check(f"{name} size/BSD sum pin", got == want,
              f"{got[0]} bytes, sum {got[1]}")

    # ---- 2. branch checkers on the ext-mez08p listing ----
    for chk in ("check_branches.py", "check_short_branches.py"):
        r = subprocess.run([sys.executable, str(HERE / chk),
                            str(EXTMEZ_LST), str(EXTMEZ_BIN)],
                           capture_output=True, text=True)
        tail = (r.stdout + r.stderr).strip().splitlines()
        check(f"branch checker {chk} on ext-mez08p",
              bool(tail) and tail[-1].startswith("0 bad"),
              tail[-1] if tail else "(no output)")

    # ---- 2b. odd-address parity checker on both listings ----
    for tag, lst in (("mez08p", MEZ_LST), ("ext-mez08p", EXTMEZ_LST)):
        r = subprocess.run([sys.executable, str(HERE / "check_parity.py"),
                            str(lst)],
                           capture_output=True, text=True)
        tail = (r.stdout + r.stderr).strip().splitlines()
        check(f"parity checker check_parity.py on {tag}",
              bool(tail) and tail[-1].startswith("0 bad"),
              tail[-1] if tail else "(no output)")

    # ---- 3. banner on both images ----
    for image, tag, rev in ((MEZ_BIN, "mez08p", "MEZ08-P REV.1"),
                            (EXTMEZ_BIN, "ext-mez08p",
                             "MEZ08-EXT-P REV.1")):
        entries = [("C", x1.ENDMARK, "", None)]
        tx = x1.run_session(EMU_MEZ, image, entries,
                            HERE / f"{tag}-banner.script",
                            HERE / f"{tag}-banner.out",
                            f"{tag} banner", check)
        i_b = tx.find("### MS-BASIC 68K ###")
        i_c = tx.find("COPYRIGHT 1977 BY MICROSOFT CO.")
        i_p = tx.find("PORTED FROM 6502 TO MC68000")
        i_v = tx.find(rev)
        i_f = tx.find(f"{BYTES_FREE} BYTES FREE")
        i_r = tx.find("READY.")
        check(f"{tag}: banner + {rev} + {BYTES_FREE} BYTES FREE "
              f"+ READY, in order",
              0 <= i_b < i_c < i_p < i_v < i_f < i_r,
              f"banner@{i_b} copy@{i_c} port@{i_p} rev@{i_v} "
              f"free@{i_f} ready@{i_r}")

    # ---- 4. physical spec session against ext-mez08p ----
    sess, n_changed = physical_session()
    check("session translation rewrote the address blocks",
          n_changed == 17, f"{n_changed} entries changed (want 17)")
    physical_only = [
        # the reset SSP long $00010000, as a dump shows it
        ("C", "PRINT PEEK(0); PEEK(1); PEEK(2); PEEK(3)", "",
         " 0  1  0  0 \r\n\r\nREADY.\r\n"),
        # the ACIA status register at its real address:
        # WAIT for TDRE (bit 1) at $E001, in datasheet notation
        ("C", "WAIT 57345,2: PRINT \"WOK\"", "",
         "WOK\r\n\r\nREADY.\r\n"),
        # strict range on PEEK too: no masking at 65536
        ("C", "PRINT PEEK(65536)", "", x1.IQ_R),
        ("C", "PRINT PEEK(-1)", "", x1.IQ_R),
    ]
    # insert the physical-only checks just before the USR
    # block (after the DEEK block, whose last entry is the
    # "still 0 after errors" LEEK read)
    at = next(i for i, e in enumerate(sess)
              if e[1].startswith("POKE 41472,78"))
    entries = (sess[:at] + physical_only + sess[at:]
               + [("C", x1.ENDMARK, "", None)])
    tx = x1.run_session(EMU_MEZ, EXTMEZ_BIN, entries,
                        HERE / "mez08p-ext1.script",
                        HERE / "mez08p-ext1.out",
                        "ext-mez08p spec", check)
    got = x1.regions68(tx, entries)
    check("ext-mez08p: endmark region",
          got[-1] == "ZZX1END\r\n\r\nREADY.\r\n", f"got {got[-1]!r}")
    for idx, e in enumerate(entries):
        if e[0] == "L" or e[3] is None:
            continue
        check(f"ext-mez08p: [{e[1]}]", got[idx] == e[3],
              f"got {got[idx]!r} want {e[3]!r}"
              if got[idx] != e[3] else "")

    # ---- 4b. faithful mez08p mini-session ----
    mini = [
        ("C", "POKE 53760,72: POKE 53761,105: "
              "PRINT PEEK(53760); PEEK(53761)", "",
         " 72  105 \r\n\r\nREADY.\r\n"),
        ("C", "PRINT PEEK(1)", "", x1.num(1)),
        ("C", "PRINT PEEK(65536)", "", x1.IQ_R),
        ("C", "WAIT 57345,2: PRINT \"WOK\"", "",
         "WOK\r\n\r\nREADY.\r\n"),
        ("C", x1.ENDMARK, "", None),
    ]
    tx = x1.run_session(EMU_MEZ, MEZ_BIN, mini,
                        HERE / "mez08p-mini.script",
                        HERE / "mez08p-mini.out",
                        "mez08p mini", check)
    got = x1.regions68(tx, mini)
    for idx, e in enumerate(mini):
        if e[3] is None:
            continue
        want = "ZZX1END\r\n\r\nREADY.\r\n" if e[1] == x1.ENDMARK \
            else e[3]
        check(f"mez08p: [{e[1][:40]}]", got[idx] == want,
              f"got {got[idx]!r} want {want!r}"
              if got[idx] != want else "")

    # ---- 5. ASCIIART golden + cycles, like-for-like ----
    ref_cycles = run_art(EMU, EXTSIM_BIN, "ext-sim-ref", check)
    mez_cycles = run_art(EMU_MEZ, EXTMEZ_BIN, "ext-mez08p", check)
    if ref_cycles and mez_cycles:
        ratio = mez_cycles / ref_cycles
        check("ext-mez08p art cycles within 10% of ext-sim "
              "(same measurement)", 0.90 <= ratio <= 1.10,
              f"mez08p {mez_cycles} vs sim {ref_cycles} "
              f"(ratio {ratio:.4f}); at 10 MHz the mez08p "
              f"figure is ~{mez_cycles / 10_000_000:.1f} s")

    n_fail = sum(1 for _, ok in checks if not ok)
    print(f"run_mez08p: {len(checks) - n_fail}/{len(checks)} checks "
          f"passed")
    return 1 if n_fail else 0


if __name__ == "__main__":
    sys.exit(main())
