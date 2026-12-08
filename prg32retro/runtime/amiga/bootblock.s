| PRG32-retro trackloader bootblock (assembled at build time with --defsym).
| Kickstart calls it with a6 = exec.library and a1 = trackdisk IOStdReq.
| It allocates memory (any kind on Kickstart 2.0 and later, whose trackdisk
| can read into fast RAM; chip RAM on 1.x, whose trackdisk cannot), reads the program from byte 1024 of the disk,
| applies the relocation table that follows the image and jumps to it.
|   IMAGE   bytes of code and data
|   READLEN bytes to read (image + table, whole sectors)
|   ALLOC   bytes to allocate (max of READLEN and image + bss)

        .text
        .ascii  "DOS"
        .byte   0
        .long   0                       | checksum, filled in by the packer
        .long   880
boot:
        move.l  %a1,%a5
        move.l  #ALLOC,%d0
        move.l  #0x10002,%d1            | MEMF_CHIP | MEMF_CLEAR
        cmp.w   #36,20(%a6)             | exec LIB_VERSION
        bcs.s   0f
        move.l  #0x10000,%d1            | MEMF_ANY | MEMF_CLEAR
0:      jsr     -198(%a6)               | AllocMem
        tst.l   %d0
        beq.s   fail
        move.l  %d0,%a4
        move.l  %a5,%a1
        move.w  #2,28(%a1)              | CMD_READ
        move.l  #READLEN,36(%a1)
        move.l  %a4,40(%a1)
        move.l  #1024,44(%a1)
        jsr     -456(%a6)               | DoIO
        move.l  %a5,%a1
        move.w  #9,28(%a1)              | TD_MOTOR off
        clr.l   36(%a1)
        jsr     -456(%a6)
        move.l  %a4,%a0
        add.l   #IMAGE,%a0
        move.l  (%a0)+,%d0              | relocation count
        move.l  %a4,%d2
        bra.s   2f
1:      move.l  (%a0)+,%d1
        add.l   %d2,(%a4,%d1.l)
2:      subq.l  #1,%d0
        bpl.s   1b
        move.l  #0x424f4f54,%d7         | "BOOT": no OS to return to
        jmp     (%a4)
fail:   moveq   #-1,%d0
        rts
