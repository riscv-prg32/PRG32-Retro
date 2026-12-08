| PRG32-retro Amiga start-up, level 3 interrupt stub and 68000 integer helpers
| (GNU as, m68k). The program is linked at address 0 and relocated by the
| loader (AmigaDOS LoadSeg or the PRG32-retro bootblock) into any memory, fast
| RAM included; what the custom chips read is allocated here in chip RAM.

        .section .text.start,"ax"
        .globl  _start
_start:
        move.l  %sp,rt_os_sp_keep       | the caller's stack: return address on top
        moveq   #0,%d1
        cmp.l   #0x424f4f54,%d7         | started by the bootblock?
        beq.s   0f
        moveq   #1,%d1                  | no: by AmigaDOS, which we can return to
0:      move.b  %d1,rt_from_os_keep
        move.l  4.w,%a6                 | exec.library
        move.l  %a6,rt_sysbase_keep
        lea     gfxname(%pc),%a1
        jsr     -408(%a6)               | OldOpenLibrary("graphics.library")
        move.l  %d0,rt_gfxbase_keep
        move.l  rt_chip_bytes,%d0       | screens, copper list, audio
        move.l  #0x10002,%d1            | MEMF_CHIP | MEMF_CLEAR
        jsr     -198(%a6)               | AllocMem
        move.l  %d0,rt_chip_keep
        bne.s   5f
        move.l  rt_gfxbase_keep,%a1
        jsr     -414(%a6)               | CloseLibrary
        moveq   #20,%d0                 | RETURN_FAIL: not enough chip RAM
        rts
5:      jsr     -150(%a6)               | SuperState(): supervisor mode
        move.l  %d0,rt_os_ssp_keep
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

| Back to AmigaDOS (finding A11): amiga.c has restored the interrupt
| vectors, DMA and interrupt enables; this restores the OS copper list and
| view, leaves supervisor mode and returns 0 to the shell.
        .globl  rt_return_to_os
rt_return_to_os:
        move.w  #0x2700,%sr
        move.l  rt_gfxbase_keep,%a6
        move.l  38(%a6),0xdff080        | COP1LC = GfxBase->copinit
        move.w  #0,0xdff088             | COPJMP1
        move.l  rt_os_sp_keep,%sp
        move.l  rt_sysbase_keep,%a6
        move.l  rt_os_ssp_keep,%d0
        jsr     -156(%a6)               | UserState(ssp)
        move.l  rt_gfxbase_keep,%a6
        move.l  34(%a6),%a1             | GfxBase->ActiView
        jsr     -222(%a6)               | LoadView
        jsr     -270(%a6)               | WaitTOF
        jsr     -270(%a6)
        move.l  %a6,%a1
        move.l  rt_sysbase_keep,%a6
        jsr     -414(%a6)               | CloseLibrary(graphics)
        move.l  rt_chip_keep,%a1
        move.l  rt_chip_bytes,%d0
        jsr     -210(%a6)               | FreeMem
        moveq   #0,%d0
        rts

gfxname:
        .asciz  "graphics.library"
        .even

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

| Level 2 (PORTS): the CIA-A serial port, i.e. the keyboard.
        .globl  rt_level2
rt_level2:
        movem.l %d0-%d1/%a0-%a1,-(%sp)
        move.w  0xdff01e,%d0
        btst    #3,%d0
        beq.s   1f
        jsr     rt_ports
        move.w  #0x0008,0xdff09c
        move.w  #0x0008,0xdff09c
1:      movem.l (%sp)+,%d0-%d1/%a0-%a1
        rte

        .globl  rt_ignore_int
rt_ignore_int:
        move.w  #0x3fff,0xdff09c
        rte

| Bus and address errors on the 68000 (installed only when the vector base
| is 0, i.e. no 68010+ frame format): the group 0 frame is the function
| code word, the access address, the instruction register, SR and PC.
| rt_fault reports both on the serial port, paints the screen red and stops,
| instead of leaving the OS handler to run on a machine taken over.
        .globl  rt_bus_error
rt_bus_error:
        move.w  #0x2700,%sr
        moveq   #2,%d0
        bra.s   1f
        .globl  rt_address_error
rt_address_error:
        move.w  #0x2700,%sr
        moveq   #3,%d0
1:      move.l  10(%sp),-(%sp)          | PC
        move.l  6(%sp),-(%sp)           | access address (2 + 4 pushed)
        move.l  %d0,-(%sp)              | vector
        jsr     rt_fault                | does not return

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
        .globl  rt_sysbase, rt_from_os_keep, rt_chip_keep
rt_chip_keep:
        .long   0
rt_sysbase_keep:
        .long   0
rt_gfxbase_keep:
        .long   0
rt_os_sp_keep:
        .long   0
rt_os_ssp_keep:
        .long   0
rt_from_os_keep:
        .byte   0
        .even
        .bss
        .align  4
rt_sysbase:     .space 4
        .globl  rt_vbr
rt_vbr:         .space 4
        .align  4
rt_stack:       .space 16384
rt_stack_top:

        .section .note.GNU-stack,"",%progbits
