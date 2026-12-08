; PRG32-retro C64 runtime: EasyFlash bank switching for banked code (ca65).
; Linked only into EasyFlash builds; see prg32retro/c64_cart.py for the ABI.
;
; rt_bank_set A: A = $FF maps the cartridge out ($DE02 = $04) and gives $01
; back the value it had when the cartridge was mapped in ($36 while the
; KERNAL still runs, $35 once the runtime has taken over); any other value
; maps bank A at $8000-$9FFF ($DE00) with the EasyFlash in 8 KB mode
; ($DE02 = $06) and $01 = $37, the only setting in which the CPU sees ROML.
; Keeps X and Y.
; rt_far_ret: the common tail of every stub: keep A, pull the caller's bank
; from the stack, map it, return with A (and X, Y, sreg) as the callee left them.

        .export rt_cart_bank, rt_far_a, rt_bank_set, rt_far_ret

        .data
rt_cart_bank:   .byte $ff       ; the bank mapped now, $FF for none
rt_far_a:       .byte 0
saved01:        .byte $36

        .code
rt_bank_set:
        cmp #$ff
        beq @off
        bit rt_cart_bank        ; N: the cartridge is out now
        bpl @on
        sta rt_cart_bank
        lda $01
        sta saved01
        lda rt_cart_bank
@on:    sta rt_cart_bank
        sta $de00
        lda #$06
        sta $de02
        lda #$37
        sta $01
        rts
@off:   bit rt_cart_bank
        bmi @done
        sta rt_cart_bank
        lda #$04
        sta $de02
        lda saved01
        sta $01
@done:  rts

rt_far_ret:
        sta rt_far_a
        pla
        jsr rt_bank_set
        lda rt_far_a
        rts
