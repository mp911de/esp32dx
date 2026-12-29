	.text
	.option norelax

	.macro FUNCTION name
	.globl \name
	.type \name,@function
	.balign 4
\name:
	.endm

	.macro END_FUNCTION name
	.size \name,.-\name
	.endm

	.macro BLEND a, b, half
	esp.xorq \half,\a,\b
	esp.andq \a,\a,\b
	esp.vsr.s32 \half,\half
	esp.andq \half,\half,q7
	esp.vadd.u16 \half,\half,\a
	.endm

	.macro ROW q
	esp.vld.128.xp \q,t4,a1
	.endm

	.macro HOLD q
	esp.vld.128.ip \q,t4,0
	.endm

	.macro MIDDLE q
	esp.vld.128.ip \q,t5,16
	.endm

	.macro TURN
	esp.vzip.16 q0,q4
	esp.vzip.16 q1,q5
	esp.vzip.16 q2,q6
	esp.vzip.16 q3,q7
	esp.vzip.16 q0,q2
	esp.vzip.16 q1,q3
	esp.vzip.16 q4,q6
	esp.vzip.16 q5,q7
	esp.vzip.16 q0,q1
	esp.vzip.16 q2,q3
	esp.vzip.16 q4,q5
	esp.vzip.16 q6,q7
	mv t6,a2
	esp.vst.128.xp q0,t6,a3
	esp.vst.128.xp q1,t6,a4
	esp.vst.128.xp q2,t6,a3
	esp.vst.128.xp q3,t6,a4
	esp.vst.128.xp q4,t6,a3
	esp.vst.128.xp q5,t6,a4
	esp.vst.128.xp q6,t6,a3
	esp.vst.128.xp q7,t6,a4
	addi a2,a2,16
	.endm

	FUNCTION scale_turn
	addi sp,sp,-144
	li t3,1
	esp.movx.w.sar t3
	li t3,0x7bef
	sh t3,128(sp)
1:	addi t3,sp,128
	esp.vldbc.16.ip q7,t3,0
	mv t4,a0
	mv t5,sp
	.rept 4
	ROW q0
	ROW q1
	ROW q2
	ROW q3
	BLEND q0,q1,q4
	BLEND q2,q3,q5
	esp.vst.128.ip q4,t5,16
	esp.vst.128.ip q5,t5,16
	.endr
	mv a6,t4
	mv t4,a0
	mv t5,sp
	HOLD q0
	ROW q1
	MIDDLE q2
	HOLD q3
	ROW q4
	HOLD q5
	ROW q6
	MIDDLE q7
	TURN
	HOLD q0
	ROW q1
	HOLD q2
	ROW q3
	MIDDLE q4
	HOLD q5
	ROW q6
	HOLD q7
	TURN
	ROW q0
	MIDDLE q1
	HOLD q2
	ROW q3
	HOLD q4
	ROW q5
	MIDDLE q6
	HOLD q7
	TURN
	ROW q0
	HOLD q1
	ROW q2
	MIDDLE q3
	HOLD q4
	ROW q5
	HOLD q6
	ROW q7
	TURN
	MIDDLE q0
	HOLD q1
	ROW q2
	HOLD q3
	ROW q4
	MIDDLE q5
	HOLD q6
	ROW q7
	TURN
	mv a0,a6
	addi a5,a5,-1
	bnez a5,1b
	addi sp,sp,144
	ret
	END_FUNCTION scale_turn

	FUNCTION scale_blend
	addi sp,sp,-16
	li t3,1
	esp.movx.w.sar t3
	li t3,0x7bef
	sh t3,0(sp)
	mv t3,sp
	esp.vldbc.16.ip q7,t3,0
	andi a6,a3,1
	srli a3,a3,1
	beqz a3,2f
1:	esp.vld.128.ip q0,a0,16
	esp.vld.128.ip q1,a1,16
	esp.vld.128.ip q2,a0,16
	esp.vld.128.ip q3,a1,16
	BLEND q0,q1,q4
	BLEND q2,q3,q5
	addi a3,a3,-1
	esp.vst.128.ip q4,a2,16
	esp.vst.128.ip q5,a2,16
	bnez a3,1b
2:	beqz a6,3f
	esp.vld.128.ip q0,a0,16
	esp.vld.128.ip q1,a1,16
	BLEND q0,q1,q4
	esp.vst.128.ip q4,a2,16
3:	addi sp,sp,16
	ret
	END_FUNCTION scale_blend

	.macro WRAP a, b
	esp.vmul.s32.s16xs16 q3,q4,\a,\b
	nop
	esp.vunzip.16 q3,q4
	.endm

	FUNCTION scale_sum
	la t4,scale_sum_factors
	esp.vld.128.ip q6,t4,16
	esp.vld.128.ip q7,t4,0
	li t3,0
	esp.movx.w.sar t3
	li t5,5
	esp.movx.w.sar.bytes t5
	esp.orq q1,q7,q7
	esp.orq q2,q6,q6
	esp.vld.128.ip q0,a0,16
	addi a1,a1,-1
1:	esp.xorq q1,q1,q0
	addi a1,a1,-1
	esp.vld.128.ip q0,a0,16
	WRAP q1,q6
	esp.xorq q2,q2,q3
	esp.src.q q1,q3,q3
	WRAP q2,q7
	esp.src.q q2,q3,q3
	bnez a1,1b
	esp.xorq q1,q1,q0
	WRAP q1,q6
	esp.orq q1,q3,q3
	esp.xorq q2,q2,q1
	WRAP q2,q7
	esp.vst.128.ip q1,a2,16
	esp.vst.128.ip q3,a2,0
	ret
	END_FUNCTION scale_sum

	.section .rodata
	.balign 16
scale_sum_factors:
	.short 0x9e37,0x79b9,0x85eb,0xca6b,0x1b87,0x3593,0xcc9f,0x2d51
	.short 0x27d5,0xeb2f,0x1657,0x67b1,0xc2b3,0xae3d,0x9e3f,0x4cf5
