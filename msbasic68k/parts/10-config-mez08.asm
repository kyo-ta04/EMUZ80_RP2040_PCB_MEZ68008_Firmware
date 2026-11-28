; Configuration -- MEZ08 variant ($0 image, 64 KB machine).
; Part of msbasic68k-mez08.asm -- assembled only as part of
; the combined source produced by build.py.  Do not
; assemble this file on its own.
; Memory-layout comment + the variant address EQUs.
;
; Target: EMUZ80_RP2040_PCB + MEZ68008 / MEZ68030 (RP2040
; emulates 64 KB RAM and an MC6850-style ACIA at $E000/$E001;
; CPU clock 10 MHz).  The payload-visible envelope is the
; same on both machines; the image boots from its own reset
; vectors, exactly like the SIM variant, but every address
; fits inside 64 KB.
;
; Memory layout (MEZ08 variant):
;   $000000-  code image (reset vectors at $0/$4)
;   $004200   virtual zero page (ZP mirror)
;   $004600   FN definition table ($300 = 64 records x 12)
;   $004900   TXTTAB (BASIC program text area)
;   $00E000   MEMSIZ (top of user RAM; string space grows
;             down -- kept below the ACIA page, see below)
;   $010000   stack top (initial SSP; see the wrap note)
;
; The ACIA occupies the whole page $E000-$E0FF on the MEZ
; firmware (data $E000, status $E001; reads of the rest of
; the page return 0).  MEMSIZ stops at $E000 so BASIC's
; string space never descends into the page.
;
; Wrap note: only A0-A15 leave the CPU on the MEZ boards,
; so the initial SSP value $10000 appears on the bus as
; $0000 and the stack descends from $FFFF -- i.e. it grows
; down through the free RAM above the ACIA page ($E100-
; $FFFF, ordinary RAM on the firmware).  The CPU keeps the
; full 32-bit SP internally, so the interpreter's STACKTOP
; sentinel comparisons (FORSP/GOSUBSP) stay exact.
;
; Logical-window note (PEEK/POKE/USR family): the 16-bit
; logical window is ZPBASE-relative, so on this layout it
; covers physical $4200-$FFFF and wraps to $0000-$41FF.
; The ACIA page shows up in the window at logical $9E00;
; the console (PRINT/INPUT/GET) remains the intended way
; to talk to it.

ZPBASE  EQU     $004200         ; virtual zero page base
ADDRBASE EQU    ZPBASE          ; BASIC-visible address base:
                                ; ZPBASE = the logical family (the
                                ; PEEK/POKE/USR window is ZP-relative);
                                ; 0 = the physical family (mez08p)
TXTTABV EQU     $004900         ; initial TXTTAB value
MEMSIZV EQU     $00E000         ; initial MEMSIZ value
STACKTOP EQU    $010000         ; initial SSP

FNTABV  EQU     $004600         ; M5c: FN definition table base
                                ; (fixed side area; see GETFNM
                                ; for why the records do not
                                ; live in the scalar variable
                                ; area as in the original)

ACIADAT EQU     $00E000         ; ACIA data register
ACIASTA EQU     $00E001         ; ACIA status (bit0 RDRF, bit1 TDRE)
