#!/usr/bin/env python3
"""mez64K gate: MS-BASIC 68K Phase 1 (EXT flavour) on the
MEZ68008/MEZ68030 64 KB envelope, under emu_mez08 (16-bit
address masking, ACIA at $E000/$E001).

Gates, in order:
  1. build.py builds mez08 / ext-mez08; sizes and BSD sums
     match the pins recorded at the first build (2026-11-25).
  2. Branch checkers on the ext-mez08 listing ("0 bad").
  3. Banner: "38656 BYTES FREE" (= MEMSIZ $E000 - TXTTAB
     $4900), in order before READY, on BOTH mez08 images.
  4. The EXT1 spec session (run_ext1.py's SESSION, which is
     written in ZPBASE-relative logical addresses and is
     therefore portable) passes against ext-mez08.
  5. ASCIIART == CBM golden byte for byte on ext-mez08,
     with the cycle count reported and compared like-for-like
     against ext-sim on the plain emu (same slice-rounded
     measurement; the mez08 count may run a few percent
     lower because sub-$8000 absolute operands assemble to
     Abs.W instead of Abs.L).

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

MEZ_BIN = HERE / "msbasic68k-mez08.bin"
MEZ_LST = HERE / "msbasic68k-mez08.lst"
EXTMEZ_BIN = HERE / "msbasic68k-mez08-ext.bin"
EXTMEZ_LST = HERE / "msbasic68k-mez08-ext.lst"
EXTSIM_BIN = HERE / "msbasic68k-ext.bin"

PINS = {"msbasic68k-mez08.bin": (13372, 26914),
        "msbasic68k-mez08-ext.bin": (14344, 40766)}
BYTES_FREE = 38656

BAS = ROOT / "research" / "mez6502" / "ASCIIART.BAS"
GOLDEN_PATH = ROOT / "golden" / "asciiart-output.txt"


def run_art(emu, image, tag, check):
    """ASCIIART on (emu, image); returns the emu's reported
    cycle count (100k-slice rounded, settle included) or None."""
    prog = [ln for ln in BAS.read_text().splitlines() if ln.strip()]
    lines = prog + ["RUN", 'PRINT "ZZX1";"END"']
    script = HERE / f"mez08-{tag}-art.script"
    out = HERE / f"mez08-{tag}-art.out"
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
    for variant in ("mez08", "ext-mez08"):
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

    # ---- 2. branch checkers on the ext-mez08 listing ----
    for chk in ("check_branches.py", "check_short_branches.py"):
        r = subprocess.run([sys.executable, str(HERE / chk),
                            str(EXTMEZ_LST), str(EXTMEZ_BIN)],
                           capture_output=True, text=True)
        tail = (r.stdout + r.stderr).strip().splitlines()
        check(f"branch checker {chk} on ext-mez08",
              bool(tail) and tail[-1].startswith("0 bad"),
              tail[-1] if tail else "(no output)")

    # ---- 2b. odd-address parity checker on both mez08 listings ----
    # (sim cannot see odd-PC faults; this is the only gate that can)
    for tag, lst in (("mez08", MEZ_LST), ("ext-mez08", EXTMEZ_LST)):
        r = subprocess.run([sys.executable, str(HERE / "check_parity.py"),
                            str(lst)],
                           capture_output=True, text=True)
        tail = (r.stdout + r.stderr).strip().splitlines()
        check(f"parity checker check_parity.py on {tag}",
              bool(tail) and tail[-1].startswith("0 bad"),
              tail[-1] if tail else "(no output)")

    # ---- 3. banner on both mez08 images ----
    for image, tag, rev in ((MEZ_BIN, "mez08", "MEZ08 REV.1"),
                            (EXTMEZ_BIN, "ext-mez08",
                             "MEZ08-EXT REV.1")):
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

    # ---- 4. EXT1 spec session against ext-mez08 ----
    entries = x1.SESSION + [("C", x1.ENDMARK, "", None)]
    tx = x1.run_session(EMU_MEZ, EXTMEZ_BIN, entries,
                        HERE / "mez08-ext1.script",
                        HERE / "mez08-ext1.out",
                        "ext-mez08 spec", check)
    got = x1.regions68(tx, entries)
    check("ext-mez08: endmark region",
          got[-1] == "ZZX1END\r\n\r\nREADY.\r\n", f"got {got[-1]!r}")
    for idx, e in enumerate(entries):
        if e[0] == "L" or e[3] is None:
            continue
        check(f"ext-mez08: [{e[1]}]", got[idx] == e[3],
              f"got {got[idx]!r} want {e[3]!r}"
              if got[idx] != e[3] else "")

    # ---- 5. ASCIIART golden + cycles, like-for-like ----
    ref_cycles = run_art(EMU, EXTSIM_BIN, "ext-sim-ref", check)
    mez_cycles = run_art(EMU_MEZ, EXTMEZ_BIN, "ext-mez08", check)
    if ref_cycles and mez_cycles:
        ratio = mez_cycles / ref_cycles
        check("ext-mez08 art cycles within 10% of ext-sim "
              "(same measurement)", 0.90 <= ratio <= 1.10,
              f"mez {mez_cycles} vs sim {ref_cycles} "
              f"(ratio {ratio:.4f}); at 10 MHz the mez08 "
              f"figure is ~{mez_cycles / 10_000_000:.1f} s")

    n_fail = sum(1 for _, ok in checks if not ok)
    print(f"run_mez08: {len(checks) - n_fail}/{len(checks)} checks "
          f"passed")
    return 1 if n_fail else 0


if __name__ == "__main__":
    sys.exit(main())
