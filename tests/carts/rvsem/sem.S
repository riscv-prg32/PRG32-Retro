/*
 * RISC-V semantics test cartridge for the PRG32-retro recompiler.
 * init prints, through prg32_debug, the results that C leaves undefined or
 * implementation-defined and RISC-V defines (ISA manual, chapters 2 and 7).
 * tests/test_rv.py compares the debug output with the expected values.
 */
.option norelax
.equ MINUS_ONE, -1

.section .rodata
fmt: .asciz "%x %x %x %x"

.section .data
word: .word 0x80FF7F01
buf:  .word 0, 0

.section .text
.global sem_init
.global sem_update
.global sem_draw

/* print(a0..a3): prg32_debug("%x %x %x %x", a0, a1, a2, a3) */
print:
    addi sp, sp, -16
    sw ra, 12(sp)
    mv a4, a3
    mv a3, a2
    mv a2, a1
    mv a1, a0
    la a0, fmt
    call prg32_debug
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

sem_init:
    addi sp, sp, -16
    sw ra, 12(sp)
    /* 1: division by zero */
    li t0, 7
    li t1, 0
    div a0, t0, t1          /* -1 */
    divu a1, t0, t1         /* 0xffffffff */
    rem a2, t0, t1          /* 7 */
    remu a3, t0, t1         /* 7 */
    call print
    /* 2: signed overflow */
    li t0, 0x80000000
    li t1, MINUS_ONE
    div a0, t0, t1          /* 0x80000000 */
    rem a1, t0, t1          /* 0 */
    li t2, -7
    li t3, 2
    div a2, t2, t3          /* -3: rounds toward zero */
    rem a3, t2, t3          /* -1 */
    call print
    /* 3: shifts use the low 5 bits; sra is arithmetic */
    li t0, 1
    li t1, 33
    sll a0, t0, t1          /* 2 */
    li t0, 0x80000000
    sra a1, t0, t1          /* 0xc0000000 */
    srl a2, t0, t1          /* 0x40000000 */
    srai a3, t0, 31         /* 0xffffffff */
    call print
    /* 4: high multiplications */
    li t0, -2
    li t1, 3
    mulh a0, t0, t1         /* 0xffffffff */
    mulhu a1, t0, t1        /* 2 */
    mulhsu a2, t0, t1       /* 0xffffffff */
    li t2, 0x12345678
    li t3, 0x9abcdef0
    mulhu a3, t2, t3        /* 0x0b00ea4e */
    call print
    /* 5: loads sign- and zero-extend; stores write little-endian bytes */
    la t0, word
    lb a0, 3(t0)            /* 0xffffff80 */
    lbu a1, 3(t0)           /* 0x80 */
    lh a2, 2(t0)            /* 0xffff80ff */
    la t1, buf
    li t2, 0x11223344
    sw t2, 0(t1)
    lbu a3, 1(t1)           /* 0x33 */
    call print
    /* 6: comparisons and wrap-around */
    li t0, -1
    li t1, 1
    slt a0, t0, t1          /* 1 */
    sltu a1, t0, t1         /* 0 */
    li t2, 0x7fffffff
    addi a2, t2, 1          /* 0x80000000 */
    sltiu a3, t1, -1        /* 1: the immediate is sign-extended, then compared unsigned */
    call print
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

sem_update:
    ret

sem_draw:
    ret
