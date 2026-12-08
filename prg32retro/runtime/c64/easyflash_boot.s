; PRG32-retro EasyFlash start-up, bank 0 (ca65; assembled at build time with
; IMAGE_PAGES and START defined). See prg32retro/c64_cart.py.

        .setcpu "6502"

; ---- ROMH, seen at $E000 in Ultimax mode after reset ----
        .segment "RESET"
reset:  sei
        ldx #$ff
        txs
        cld
        ldx #tramp_end - tramp - 1
:       lda tramp,x             ; Ultimax: only $0000-$0FFF is RAM
        sta $0100,x
        dex
        bpl :-
        jmp $0100
tramp:  lda #$07                ; 16 KB mode: ROML $8000, ROMH $A000, KERNAL $E000
        sta $de02
        jmp cold
tramp_end:
nmi:    rti

        .segment "VECTORS"
        .word nmi, reset, nmi

; ---- ROML, at $8000 in 16 KB mode ----
        .segment "COLD"
cold:   sei
        ldx #$ff
        txs
        cld
        jsr $ff84               ; IOINIT
        jsr $ff87               ; RAMTAS
        jsr $ff8a               ; RESTOR
        jsr $ff81               ; CINT
        sei
        ldx #copier_end - copier - 1
:       lda copier,x
        sta $0340,x
        dex
        bpl :-
        jmp $0340

; Runs at $0340 (cassette buffer): copies IMAGE_PAGES pages from banks 1, 2
; ($8000-$BFFF each) to $0801, maps the cartridge out and starts the program.
copier:
        .org $0340
        lda #1
        sta $de00
        sta bank
        lda #$00
        sta $fb
        lda #$80
        sta $fc
        lda #$01
        sta $fd
        lda #$08
        sta $fe
        ldx #IMAGE_PAGES
@page:  ldy #0
@byte:  lda ($fb),y
        sta ($fd),y
        iny
        bne @byte
        inc $fe
        inc $fc
        lda $fc
        cmp #$c0
        bne @next
        lda #$80
        sta $fc
        inc bank
        lda bank
        sta $de00
@next:  dex
        bne @page
        lda #$04                ; cartridge out: the RAM map of a disk load
        sta $de02
        cli
        jmp START
bank:   .byte 0
        .reloc
copier_end:
