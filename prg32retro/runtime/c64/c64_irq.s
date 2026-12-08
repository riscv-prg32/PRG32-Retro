; PRG32-retro C64 runtime: machine takeover and raster interrupt (ca65).
;
; After _rt_irq_install the BASIC and KERNAL ROMs are banked out ($01=$35),
; the CIA interrupts are off and one raster interrupt at line 251 (lower
; border) runs every frame. It counts frames, performs a requested page flip
; (VIC bank switch through $DD00) while the beam is in the border, and gates
; off SID voices whose note length has run out.

        .export _rt_irq_install
        .export _rt_frames, _rt_flip_req, _rt_dd00, _rt_ms, _rt_ms_steps
        .export _rt_snd_lo, _rt_snd_hi, _rt_snd_ctrl

        .data
_rt_frames:     .dword 0
_rt_ms:         .dword 0
_rt_ms_steps:   .byte 20, 20, 20
ms_phase:       .byte 0
_rt_flip_req:   .byte 0
_rt_dd00:       .byte 0
_rt_snd_lo:     .byte 0, 0, 0
_rt_snd_hi:     .byte 0, 0, 0
_rt_snd_ctrl:   .byte 0, 0, 0

        .code
_rt_irq_install:
        sei
        lda #$7f
        sta $dc0d               ; CIA 1 interrupts off
        sta $dd0d               ; CIA 2 NMIs off
        lda $dc0d               ; acknowledge pending ones
        lda $dd0d
        lda #$35                ; RAM at $A000-$BFFF and $E000-$FFFF, I/O on
        sta $01
        lda #<irq
        sta $fffe
        lda #>irq
        sta $ffff
        lda #<nmi
        sta $fffa
        lda #>nmi
        sta $fffb
        lda #<irq_body          ; the KERNAL's vectors too: banked code of an
        sta $0314               ; EasyFlash build runs with the KERNAL mapped in
        lda #>irq_body          ; ($01 = $37), whose IRQ entry pushes A, X, Y
        sta $0315               ; like irq below and jumps through $0314
        lda #<nmi
        sta $0318
        lda #>nmi
        sta $0319
        lda #251
        sta $d012
        lda $d011
        and #$7f
        sta $d011
        lda #$01
        sta $d01a               ; raster interrupt on
        sta $d019
        cli
        rts

nmi:    rti                     ; RESTORE key does nothing

irq:    pha
        txa
        pha
        tya
        pha
irq_body:
        lda #$01
        sta $d019               ; acknowledge the raster interrupt

        inc _rt_frames
        bne @counted
        inc _rt_frames+1
        bne @counted
        inc _rt_frames+2
        bne @counted
        inc _rt_frames+3
@counted:
        ldx ms_phase            ; milliseconds: += 20 (PAL) or 17,17,16 (NTSC)
        lda _rt_ms
        clc
        adc _rt_ms_steps,x
        sta _rt_ms
        bcc @msdone
        inc _rt_ms+1
        bne @msdone
        inc _rt_ms+2
        bne @msdone
        inc _rt_ms+3
@msdone:
        inx
        cpx #3
        bne :+
        ldx #0
:       stx ms_phase
        lda _rt_flip_req
        beq @noflip
        lda _rt_dd00
        sta $dd00
        lda #0
        sta _rt_flip_req
@noflip:
        ldx #0
        ldy #0
@voice: lda _rt_snd_lo,x
        ora _rt_snd_hi,x
        beq @next
        lda _rt_snd_lo,x
        bne @declo
        dec _rt_snd_hi,x
@declo: dec _rt_snd_lo,x
        lda _rt_snd_lo,x
        ora _rt_snd_hi,x
        bne @next
        lda _rt_snd_ctrl,x
        and #$fe                ; gate off: release
        sta $d404,y
@next:  tya
        clc
        adc #7
        tay
        inx
        cpx #3
        bne @voice

        pla
        tay
        pla
        tax
        pla
        rti
