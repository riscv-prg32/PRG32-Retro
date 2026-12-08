| PRG32-retro Amiga start-up, level 3 interrupt stub and 68000 integer helpers
| (GNU as, m68k). The program is linked at address 0 and relocated by the
| loader (AmigaDOS LoadSeg or the PRG32-retro bootblock), and lives in chip RAM.

        .section .text.start,"ax"
        .globl  _start
_start:
        move.l  4.w,%a6                 | exec.library
        move.l  %a6,rt_sysbase_keep
        jsr     -150(%a6)             | SuperState(): supervisor mode for good
        move.w  #0x2700,%sr             | no interrupts while we set up
        lea     rt_stack_top,%sp
        | clear .bss
        lea     __bss_start,%a0
        lea     __bss_end,%a1
1:      cmp.l   %a1,%a0
        bcc.s   2f
        clr.l   (%a0)+
        bra.s   1b
2:      move.l  rt_sysbase_keep,%a6     | survived the clear (in .data)
        move.l  %a6,rt_sysbase
        | vector base register: 0 on a 68000, movec on 68010 and later
        moveq   #0,%d0
        btst    #0,297(%a6)             | AttnFlags & AFF_68010
        beq.s   3f
        .short  0x4e7a,0x0801           | movec vbr,d0
3:      move.l  %d0,rt_vbr
        jsr     main
4:      bra.s   4b

        .text
        .globl  rt_level3
rt_level3:
        movem.l %d0-%d1/%a0-%a1,-(%sp)
        move.w  0xdff01e,%d0            | INTREQR
        btst    #5,%d0                  | VERTB
        beq.s   1f
        jsr     rt_vblank
        move.w  #0x0020,0xdff09c
        move.w  #0x0020,0xdff09c        | twice: fast CPUs
1:      move.w  #0x0050,0xdff09c        | drop COPER/BLIT requests
        movem.l (%sp)+,%d0-%d1/%a0-%a1
        rte

        .globl  rt_ignore_int
rt_ignore_int:
        move.w  #0x3fff,0xdff09c
        rte

| ---- 32-bit multiply and divide (the 68000 has only 16-bit mulu/divu) ----

        .globl  __mulsi3
__mulsi3:
        move.w  4(%sp),%d0              | a.hi
        mulu.w  10(%sp),%d0             | a.hi * b.lo
        move.w  8(%sp),%d1              | b.hi
        mulu.w  6(%sp),%d1              | b.hi * a.lo
        add.w   %d1,%d0
        swap    %d0
        clr.w   %d0
        move.w  6(%sp),%d1
        mulu.w  10(%sp),%d1             | a.lo * b.lo
        add.l   %d1,%d0
        rts

| d0 / d1 -> d0 quotient, d1 remainder (unsigned). Uses d2; keeps d3.
udiv32:
        cmp.l   #0xffff,%d1
        bhi.s   5f
        swap    %d0
        moveq   #0,%d2
        move.w  %d0,%d2
        divu.w  %d1,%d2
        move.w  %d2,%d0
        swap    %d0
        move.w  %d0,%d2
        divu.w  %d1,%d2
        move.w  %d2,%d0
        clr.w   %d2
        swap    %d2
        move.l  %d2,%d1
        rts
5:      move.l  %d3,-(%sp)
        move.l  %d1,%d3
        moveq   #0,%d2
        moveq   #31,%d1
6:      add.l   %d0,%d0
        addx.l  %d2,%d2
        bcs.s   7f
        cmp.l   %d3,%d2
        bcs.s   8f
7:      sub.l   %d3,%d2
        addq.l  #1,%d0
8:      dbf     %d1,6b
        move.l  %d2,%d1
        move.l  (%sp)+,%d3
        rts

        .globl  __udivsi3
__udivsi3:
        move.l  %d2,-(%sp)
        move.l  8(%sp),%d0
        move.l  12(%sp),%d1
        bsr.s   udiv32
        move.l  (%sp)+,%d2
        rts

        .globl  __umodsi3
__umodsi3:
        move.l  %d2,-(%sp)
        move.l  8(%sp),%d0
        move.l  12(%sp),%d1
        bsr.s   udiv32
        move.l  %d1,%d0
        move.l  (%sp)+,%d2
        rts

        .globl  __divsi3
__divsi3:
        move.l  %d2,-(%sp)
        move.l  8(%sp),%d0
        move.l  12(%sp),%d1
        sub.l   %a1,%a1
        tst.l   %d0
        bpl.s   1f
        neg.l   %d0
        addq.l  #1,%a1
1:      tst.l   %d1
        bpl.s   2f
        neg.l   %d1
        addq.l  #1,%a1
2:      bsr     udiv32
        move.l  %a1,%d2
        btst    #0,%d2
        beq.s   3f
        neg.l   %d0
3:      move.l  (%sp)+,%d2
        rts

        .globl  __modsi3
__modsi3:
        move.l  %d2,-(%sp)
        move.l  8(%sp),%d0
        move.l  12(%sp),%d1
        sub.l   %a1,%a1
        tst.l   %d0
        bpl.s   1f
        neg.l   %d0
        addq.l  #1,%a1
1:      tst.l   %d1
        bpl.s   2f
        neg.l   %d1
2:      bsr     udiv32
        move.l  %d1,%d0
        move.l  %a1,%d2
        tst.l   %d2
        beq.s   3f
        neg.l   %d0
3:      move.l  (%sp)+,%d2
        rts

        .data
        .globl  rt_sysbase
rt_sysbase_keep:
        .long   0
        .bss
        .align  4
rt_sysbase:     .space 4
        .globl  rt_vbr
rt_vbr:         .space 4
        .align  4
rt_stack:       .space 16384
rt_stack_top:

        .section .note.GNU-stack,"",%progbits
