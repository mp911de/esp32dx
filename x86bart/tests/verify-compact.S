.option norelax
.option arch, +zcb, +zcmt
.text
.macro same number, a, b
    beq \a, \b, 1f
    li a0, \number
    jr s1
1:
.endm
.macro wide insn:vararg
    .option push
    .option norvc
    \insn
    .option pop
.endm
.globl start
start:
    mv s1, ra
    mv s0, a0
    lla t0, table
    csrw 0x017, t0
    li s2, 0
again:
    lw a2, 0(s0)
    lw a3, 4(s0)
    c.lbu a4, 3(s0)
    wide lbu a5, 3(s0)
    same 1, a4, a5
    c.lhu a4, 2(s0)
    wide lhu a5, 2(s0)
    same 2, a4, a5
    c.lh a4, 2(s0)
    wide lh a5, 2(s0)
    same 3, a4, a5
    addi a1, s0, 8
    sw zero, 0(a1)
    sw zero, 4(a1)
    c.sb a2, 1(a1)
    wide sb a2, 5(a1)
    c.sh a3, 2(a1)
    wide sh a3, 6(a1)
    lw a4, 0(a1)
    lw a5, 4(a1)
    same 4, a4, a5
    beqz a4, 2f
    mv a4, a2
    c.mul a4, a3
    wide mul a5, a2, a3
    same 5, a4, a5
    mv a4, a2
    c.zext.b a4
    wide slli a5, a2, 24
    wide srli a5, a5, 24
    same 6, a4, a5
    mv a4, a2
    c.not a4
    li a5, -1
    wide sub a5, a5, a2
    same 7, a4, a5
2:
    li a4, 0
    cm.jalt 32
back:
    lla a5, back
    same 8, ra, a5
    li a5, 77
    same 9, a4, a5
    lla ra, back
    cm.jt 1
    li a0, 10
    jr s1
called:
    li a4, 77
    ret
jumped:
    lla a5, back
    same 11, ra, a5
    lw a2, 0(s0)
    lw a3, 4(s0)
    slli a4, a2, 13
    xor a2, a2, a4
    srli a4, a2, 17
    xor a2, a2, a4
    slli a4, a2, 5
    xor a2, a2, a4
    add a3, a3, a2
    sw a2, 0(s0)
    sw a3, 4(s0)
    addi s2, s2, 1
    li a5, 100
    bne s2, a5, again
    li a0, 0
    jr s1
.balign 64
table:
    .word 0, jumped
    .fill 30, 4, 0
    .word called
