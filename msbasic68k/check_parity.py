# check_parity.py -- odd-address code checker for asm68k-py listings.
#
# The 68000/68008 faults (address error) when it fetches an instruction
# word from an odd address, but the Musashi sim executes odd PCs, so a
# build whose code labels land on odd addresses passes every sim gate
# and only fails on real hardware (the mez08 REV.1 banner incident:
# an odd-length banner shifted the image and all 13 EXT1 entry points
# went odd).  This checker closes that hole at build/gate time.
#
# Rule: every listing line that emits an INSTRUCTION must start at an
# even address.  Lines that emit data (DC.x / DS.x) are exempt -- data
# labels such as BANNER ($3489) or TWOPI ($335B) are legitimately odd,
# because they are only ever read as bytes/words by explicit code.
# Classification is fail-safe: a token that is not a known data
# directive is treated as an instruction and checked.
#
# Usage: check_parity.py <listing> [ignored...]
# Prints one BAD line per offender and a final "{n} bad odd code
# addresses" line (the run_*.py gates key on a leading "0 bad",
# same convention as check_branches.py / check_short_branches.py).
# Exit status 1 if any offender is found.
import re, sys

lst = open(sys.argv[1]).read().splitlines()

# symbol table (labels only) -- used to skip a leading label token on
# a source line and to name offenders.
labels = {}
addr_label = {}
for l in lst:
    m2 = re.match(r'^(\S+)\s+([0-9A-F]{6,8})\s+label', l)
    if m2:
        a = int(m2.group(2), 16)
        labels[m2.group(1)] = a
        addr_label.setdefault(a, m2.group(1))

DATA = {'DC.B', 'DC.W', 'DC.L', 'DC',
        'DS.B', 'DS.W', 'DS.L', 'DS',
        'ORG', 'EVEN', 'ALIGN'}

bad = 0
for l in lst:
    m = re.match(r'^([0-9A-F]{6})\s+([0-9A-F ]{2,})\s+\d+\s+(.*)$', l)
    if not m:
        continue
    addr = int(m.group(1), 16)
    src = m.group(3).split(';')[0].strip()
    if not src:
        continue
    toks = src.split()
    op = toks[0]
    if op in labels and len(toks) > 1:
        op = toks[1]
    if op in DATA:
        continue
    if addr & 1:
        name = addr_label.get(addr, '')
        print(f'BAD ${addr:06X}: instruction at odd address'
              + (f' ({name})' if name else ''))
        bad += 1
print(f'{bad} bad odd code addresses')
sys.exit(1 if bad else 0)
