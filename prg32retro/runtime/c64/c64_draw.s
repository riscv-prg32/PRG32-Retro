; PRG32-retro C64 runtime: drawing inner loops in 6502 assembly (ca65).
;
; State of the buffer being drawn (set from C by select_back):
;   _dr_bm  bitmap base      _dr_sc  screen matrix base (cell colours)
;   _dr_fl  drawn-cell flags _dr_lb  drawn-cell list base, _dr_lw list end
; The bitmap of cell n is at bitmap + n*8; a list entry is the 16-bit cell.
; Cell colour byte: high nibble = colour of 1 bits, low nibble = colour of 0
; bits. Painting rules are described in c64.c.

        .importzp ptr1, ptr2, ptr3, ptr4, tmp1, tmp2, sreg
        .export _dr_bm, _dr_sc, _dr_fl, _dr_lb, _dr_lw
        .export _p_cell, _p_r0, _p_r1, _p_mask, _p_ci
        .export _rc_cx0, _rc_cx1, _rc_cy0, _rc_cy1, _rc_ry0, _rc_ry1, _rc_lm, _rc_rm
        .export _gl_rows, _gl_color, _cl_color
        .export _paint1, _rect_cells, _glyph_cell, _clear_cells, _text_cells
        .export _tx_str
        .export _prg32_gfx_rect, _prg32_gfx_rect_indexed
        .import _rt_index_for_rgb565, _cmap, incsp8, _c64_fresh, _c64_first_draw, _dr_used
        .importzp sp
        .import _prg32_font8

        .bss
_dr_bm:   .res 2
_dr_sc:   .res 2
_dr_fl:   .res 2
_dr_lb:   .res 2
_dr_lw:   .res 2
_p_cell:  .res 2
_p_r0:    .res 1
_p_r1:    .res 1
_p_mask:  .res 1
_p_ci:    .res 1
_rc_cx0:  .res 1
_rc_cx1:  .res 1
_rc_cy0:  .res 1
_rc_cy1:  .res 1
_rc_ry0:  .res 1
_rc_ry1:  .res 1
_rc_lm:   .res 1
_rc_rm:   .res 1
_gl_rows: .res 2
_gl_color: .res 1
_cl_color: .res 1
_tx_str:  .res 2
rx:       .res 2
ry:       .res 2
rw:       .res 2
rh:       .res 2
tx_col:   .res 1
pcihi:    .res 1
cy:       .res 1
rowcell:  .res 2

        .rodata
lmask:  .byte $ff, $7f, $3f, $1f, $0f, $07, $03, $01
rmask:  .byte $80, $c0, $e0, $f0, $f8, $fc, $fe, $ff
mul40lo:
        .repeat 25, I
        .byte <(I * 40)
        .endrep
mul40hi:
        .repeat 25, I
        .byte >(I * 40)
        .endrep

        .code

; ptr1 = bitmap, ptr2 = screen, ptr3 = flag of cell _p_cell
setup:
        lda _p_cell
        clc
        adc _dr_sc
        sta ptr2
        lda _p_cell+1
        adc _dr_sc+1
        sta ptr2+1
        lda _p_cell
        clc
        adc _dr_fl
        sta ptr3
        lda _p_cell+1
        adc _dr_fl+1
        sta ptr3+1
        lda _p_cell
        sta ptr1
        lda _p_cell+1
        asl ptr1
        rol a
        asl ptr1
        rol a
        asl ptr1
        rol a
        sta ptr1+1
        lda ptr1
        clc
        adc _dr_bm
        sta ptr1
        lda ptr1+1
        adc _dr_bm+1
        sta ptr1+1
        rts

; Record cell _p_cell in the drawn list once. ptr3 = its flag, ptr4 = list end.
mark:
        ldy #0
        lda (ptr3),y
        bne @done
        lda #1
        sta (ptr3),y
        lda _p_cell
        sta (ptr4),y
        iny
        lda _p_cell+1
        sta (ptr4),y
        lda ptr4
        clc
        adc #2
        sta ptr4
        bcc @done
        inc ptr4+1
@done:  rts

; Paint rows _p_r0.._p_r1 of the cell at ptr1/ptr2 with _p_mask in _p_ci.
paintcell:
        jsr mark
        lda _p_mask
        cmp #$ff
        bne @partial
        lda _p_r0
        bne @partial
        lda _p_r1
        cmp #7
        bne @partial
        lda #0                  ; whole cell: background = colour
        ldy #7
@z:     sta (ptr1),y
        dey
        bpl @z
        iny
        lda (ptr2),y
        and #$f0
        ora _p_ci
        sta (ptr2),y
        rts
@partial:
        ldy #0
        lda (ptr2),y
        and #$0f
        cmp _p_ci
        bne @set
        lda _p_mask             ; drawing in the background colour: clear bits
        eor #$ff
        sta tmp1
        ldy _p_r0
@c:     lda (ptr1),y
        and tmp1
        sta (ptr1),y
        cpy _p_r1
        beq @done
        iny
        bne @c
@set:   ldy _p_r0               ; otherwise set bits, colour becomes foreground
@s:     lda (ptr1),y
        ora _p_mask
        sta (ptr1),y
        cpy _p_r1
        beq @fg
        iny
        bne @s
@fg:    ldy #0
        lda (ptr2),y
        and #$0f
        ora pcihi
        sta (ptr2),y
@done:  rts

load_list:
        lda _dr_lw
        sta ptr4
        lda _dr_lw+1
        sta ptr4+1
        rts

save_list:
        lda ptr4
        sta _dr_lw
        lda ptr4+1
        sta _dr_lw+1
        rts

set_pcihi:
        lda _p_ci
        asl a
        asl a
        asl a
        asl a
        sta pcihi
        rts

; void paint1(void): one cell, parameters in _p_*
_paint1:
        jsr set_pcihi
        jsr load_list
        jsr setup
        jsr paintcell
        jmp save_list

; void rect_cells(void): cells _rc_cx0.._rc_cx1 x _rc_cy0.._rc_cy1
_rect_cells:
        jsr set_pcihi
        jsr load_list
        lda _rc_cy0
        sta cy
@row:   ldx cy
        lda #0
        cpx _rc_cy0
        bne :+
        lda _rc_ry0
:       sta _p_r0
        lda #7
        cpx _rc_cy1
        bne :+
        lda _rc_ry1
:       sta _p_r1
        lda mul40lo,x
        clc
        adc _rc_cx0
        sta _p_cell
        lda mul40hi,x
        adc #0
        sta _p_cell+1
        jsr setup
        ldx _rc_cx0
@col:   lda #$ff
        cpx _rc_cx0
        bne :+
        and _rc_lm
:       cpx _rc_cx1
        bne :+
        and _rc_rm
:       sta _p_mask
        jsr paintcell
        cpx _rc_cx1
        beq @nextrow
        inx
        inc _p_cell             ; next cell: +1 cell, +8 bitmap bytes
        bne :+
        inc _p_cell+1
:       inc ptr2
        bne :+
        inc ptr2+1
:       inc ptr3
        bne :+
        inc ptr3+1
:       lda ptr1
        clc
        adc #8
        sta ptr1
        bcc @col
        inc ptr1+1
        bne @col
@nextrow:
        lda cy
        cmp _rc_cy1
        beq @end
        inc cy
        jmp @row
@end:   jmp save_list

; void glyph_cell(void): 8 bytes from _gl_rows into cell _p_cell, colour _gl_color
_glyph_cell:
        jsr load_list
        jsr setup
        jsr mark
        lda _gl_rows
        sta sreg
        lda _gl_rows+1
        sta sreg+1
        ldy #7
@g:     lda (sreg),y
        sta (ptr1),y
        dey
        bpl @g
        iny
        lda _gl_color
        sta (ptr2),y
        jmp save_list

; void clear_cells(void): wipe every listed cell, colour byte _cl_color
_clear_cells:
        lda _dr_lb
        sta ptr4
        lda _dr_lb+1
        sta ptr4+1
@loop:  lda ptr4
        cmp _dr_lw
        bne @one
        lda ptr4+1
        cmp _dr_lw+1
        beq @done
@one:   ldy #0
        lda (ptr4),y
        sta _p_cell
        iny
        lda (ptr4),y
        sta _p_cell+1
        jsr setup
        ldy #0
        tya
        sta (ptr3),y
        lda _cl_color
        sta (ptr2),y
        lda #0
        ldy #7
@z:     sta (ptr1),y
        dey
        bpl @z
        lda ptr4
        clc
        adc #2
        sta ptr4
        bcc @loop
        inc ptr4+1
        bne @loop
@done:  lda _dr_lb
        sta _dr_lw
        lda _dr_lb+1
        sta _dr_lw+1
        rts

; void text_cells(void): ASCII string _tx_str into consecutive cells from
; _p_cell (same row), colour byte _gl_color, stopping at NUL or column 40.
; _rc_cx0 = starting column.
_text_cells:
        jsr load_list
        jsr setup
        lda _rc_cx0
        sta tx_col
@char:  ldy #0
        lda _tx_str
        sta sreg
        lda _tx_str+1
        sta sreg+1
        lda (sreg),y
        beq @end
        cmp #128
        bcc :+
        lda #'?'
:       cmp #32
        bcs :+
        lda #'?'
:       sec
        sbc #32                 ; glyph = font + (ch - 32) * 8
        sta tmp1
        lda #0
        asl tmp1
        rol a
        asl tmp1
        rol a
        asl tmp1
        rol a
        sta tmp2
        lda tmp1
        clc
        adc #<_prg32_font8
        sta sreg
        lda tmp2
        adc #>_prg32_font8
        sta sreg+1
        jsr mark
        ldy #7
@g:     lda (sreg),y
        sta (ptr1),y
        dey
        bpl @g
        iny
        lda _gl_color
        sta (ptr2),y
        inc _tx_str
        bne :+
        inc _tx_str+1
:       inc tx_col
        lda tx_col
        cmp #40
        bcs @end
        inc _p_cell
        bne :+
        inc _p_cell+1
:       inc ptr2
        bne :+
        inc ptr2+1
:       inc ptr3
        bne :+
        inc ptr3+1
:       lda ptr1
        clc
        adc #8
        sta ptr1
        bcc @char
        inc ptr1+1
        jmp @char
@end:   jmp save_list

; void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color)
; void prg32_gfx_rect_indexed(int x, int y, int w, int h, uint8_t index)
; cc65 fastcall: the last argument is in A/X, the others on the C stack
; (h at (sp),0, w at 2, y at 4, x at 6). Clips like the PRG32 firmware.
_prg32_gfx_rect:
        jsr _rt_index_for_rgb565
_prg32_gfx_rect_indexed:
        tay                     ; mark the index drawn into this buffer
        lda _dr_used
        sta ptr1
        lda _dr_used+1
        sta ptr1+1
        lda #1
        sta (ptr1),y
        tya
        ldx _c64_fresh          ; first drawing of a frame: let c64.c decide
        beq @drawn              ; whether the buffers must be made persistent
        pha
        jsr _c64_first_draw
        pla
@drawn: tax
        lda _cmap,x
        sta _p_ci
        ldy #0
        lda (sp),y
        sta rh
        iny
        lda (sp),y
        sta rh+1
        iny
        lda (sp),y
        sta rw
        iny
        lda (sp),y
        sta rw+1
        iny
        lda (sp),y
        sta ry
        iny
        lda (sp),y
        sta ry+1
        iny
        lda (sp),y
        sta rx
        iny
        lda (sp),y
        sta rx+1
        ; x < 0: w += x, x = 0
        lda rx+1
        bpl @xok
        lda rw
        clc
        adc rx
        sta rw
        lda rw+1
        adc rx+1
        sta rw+1
        lda #0
        sta rx
        sta rx+1
@xok:   lda ry+1
        bpl @yok
        lda rh
        clc
        adc ry
        sta rh
        lda rh+1
        adc ry+1
        sta rh+1
        lda #0
        sta ry
        sta ry+1
@yok:   ; w <= 0 or h <= 0: nothing
        lda rw+1
        bpl :+
        jmp @out
:
        ora rw
        bne :+
        jmp @out
:
        lda rh+1
        bpl :+
        jmp @out
:
        ora rh
        bne :+
        jmp @out
:
        ; x >= 320 or y >= 200: nothing
        lda rx
        cmp #<320
        lda rx+1
        sbc #>320
        bcc :+
        jmp @out
:
        lda ry+1
        beq :+
        jmp @out
:
        lda ry
        cmp #200
        bcc :+
        jmp @out
:
        ; w = min(w, 320 - x)
        lda #<320
        sec
        sbc rx
        sta tmp1
        lda #>320
        sbc rx+1
        sta tmp2
        lda tmp1
        cmp rw
        lda tmp2
        sbc rw+1
        bcs :+
        lda tmp1
        sta rw
        lda tmp2
        sta rw+1
:       ; h = min(h, 200 - y)   (y < 200, so 200 - y fits a byte)
        lda #200
        sec
        sbc ry
        sta tmp1
        lda rh+1
        bne @hclip
        lda rh
        cmp tmp1
        bcc @hok
@hclip: lda tmp1
        sta rh
@hok:   ; first and last cell row / pixel row
        lda ry
        and #7
        sta _rc_ry0
        lda ry
        lsr a
        lsr a
        lsr a
        sta _rc_cy0
        lda ry
        clc
        adc rh
        sec
        sbc #1
        sta tmp1                ; y1
        and #7
        sta _rc_ry1
        lda tmp1
        lsr a
        lsr a
        lsr a
        sta _rc_cy1
        ; columns: x >> 3 and (x + w - 1) >> 3, masks from x & 7 and x1 & 7
        lda rx
        and #7
        tax
        lda lmask,x
        sta _rc_lm
        lda rx+1
        lsr a
        lda rx
        ror a
        lsr a
        lsr a
        sta _rc_cx0
        lda rx
        clc
        adc rw
        sta tmp1
        lda rx+1
        adc rw+1
        sta tmp2
        lda tmp1
        bne :+
        dec tmp2
:       dec tmp1                ; x1 = x + w - 1
        lda tmp1
        and #7
        tax
        lda rmask,x
        sta _rc_rm
        lda tmp2
        lsr a
        lda tmp1
        ror a
        lsr a
        lsr a
        sta _rc_cx1
        jsr _rect_cells
@out:   jmp incsp8
