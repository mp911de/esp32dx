org 0x100
bits 16
SEL_C equ 0x08
SEL_D equ 0x10
SEL_T equ 0x18
SEL_F equ 0x20
LIN_A equ 0xCF000
LIN_B equ 0xD0000
LIN_C equ 0xD1000
LIN_S equ 0xD2000
LIN_X equ 0x90000
%define SVC_LOCK 0x60
%define SVC_STOP 0x61
%define SVC_REMAP_X 0x62
%define SVC_RESTORE_X 0x63
%define SVC_REMAP_CODE 0x64
%define SVC_RESTORE_CODE 0x65

start:
	cli
	mov ax, cs
	mov [pspseg], ax
	movzx eax, ax
	shl eax, 4
	mov [segbase], eax
	mov ebx, eax
	add ebx, 0x10000 + 0xfff
	and ebx, ~0xfff
	mov [bufbase], ebx
	mov edx, eax
	mov di, gdt + SEL_C
	call setbase
	mov di, gdt + SEL_D
	call setbase
	lea edx, [eax + tss]
	mov di, gdt + SEL_T
	call setbase
	add eax, gdt
	mov [gdtr + 2], eax
	mov eax, [segbase]
	add eax, idt
	mov [idtr + 2], eax
	mov dword [tss + 4], r0stack_top
	mov word [tss + 8], SEL_D
	mov word [tss + 102], 0x68
	mov si, gates
.g:	lodsw
	cmp ax, 0xffff
	je .gd
	mov bx, ax
	lodsw
	mov cx, ax
	lodsb
	shl bx, 3
	mov [idt + bx], cx
	mov word [idt + bx + 2], SEL_C
	mov byte [idt + bx + 4], 0
	mov [idt + bx + 5], al
	mov word [idt + bx + 6], 0
	jmp .g
.gd:
	mov ebx, [bufbase]
	shr ebx, 4
	mov es, bx
	xor di, di
	xor eax, eax
	mov cx, 0x7000 / 4
	rep stosd
	mov eax, [bufbase]
	add eax, 0x1000 | 0x67
	mov [es:0], eax
	mov ax, es
	add ax, 0x100
	mov es, ax
	xor di, di
	mov eax, 0x67
	mov cx, 1024
.pt:	stosd
	add eax, 0x1000
	loop .pt
	mov ebx, [bufbase]
	lea eax, [ebx + 0x2000 + 0x67]
	mov [es:(LIN_A >> 12) * 4], eax
	lea eax, [ebx + 0x3000 + 0x66]
	mov [es:(LIN_B >> 12) * 4], eax
	lea eax, [ebx + 0x4000 + 0x65]
	mov [es:(LIN_C >> 12) * 4], eax
	lea eax, [ebx + 0x5000 + 0x63]
	mov [es:(LIN_S >> 12) * 4], eax
	mov ax, es
	add ax, 0x100
	mov fs, ax
	xor di, di
.fill:	mov eax, edi
	shr eax, 2
	or eax, 0xA0A00000
	mov [fs:di], eax
	add di, 4
	cmp di, 0x5000
	jb .fill
	mov ax, LIN_X >> 4
	mov fs, ax
	mov dword [fs:0], 0x90909090
	mov dword [fs:4], 0x91919191
	mov eax, [segbase]
	add eax, rpage
	and eax, ~0xfff
	mov [rlin], eax
	shr eax, 4
	mov ds, ax
	mov ax, es
	add ax, 0x500
	mov es, ax
	xor si, si
	xor di, di
	mov cx, 0x400
	rep movsd
	mov ax, cs
	mov ds, ax
	mov eax, [segbase]
	add eax, r_imm + 1
	sub eax, [rlin]
	mov di, ax
	mov byte [es:di], 0x77
	mov eax, [bufbase]
	mov cr3, eax
	lgdt [gdtr]
	lidt [idtr]
	mov eax, cr0
	or eax, 0x80000001
	mov cr0, eax
	jmp dword SEL_C:pm_entry

setbase:
	mov [di + 2], dx
	push edx
	shr edx, 16
	mov [di + 4], dl
	mov [di + 7], dh
	pop edx
	ret

bits 32
pm_entry:
	mov ax, SEL_D
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov esp, r0stack_top
	mov ax, SEL_T
	ltr ax
	pushfd
	and dword [esp], ~0x4000
	popfd
	movzx eax, word [pspseg]
	push eax
	push eax
	push eax
	push eax
	push eax
	push dword 0xff00
	push dword 0x23002
	push eax
	push dword v86_main
	iretd

%macro STUB 1
stub%1:
%if %1 == 8 || (%1 >= 10 && %1 <= 14) || %1 == 17
%else
	push dword 0
%endif
	push dword %1
	jmp isr_common
%endmacro
%assign i 0
%rep 32
STUB i
%assign i i+1
%endrep
STUB SVC_LOCK
STUB SVC_STOP
STUB SVC_REMAP_X
STUB SVC_RESTORE_X
STUB SVC_REMAP_CODE
STUB SVC_RESTORE_CODE

isr_common:
	pushad
	mov ax, SEL_D
	mov ds, ax
	mov ax, SEL_F
	mov es, ax
	mov ebp, esp
	mov eax, [ebp + 32]
	cmp eax, SVC_LOCK
	jae svc
	mov ebx, [nlog]
	cmp ebx, 16
	jae .full
	imul ebx, ebx, 32
	add ebx, log
	mov [ebx], eax
	mov eax, [ebp + 36]
	mov [ebx + 4], eax
	mov eax, cr2
	mov [ebx + 8], eax
	mov eax, [ebp + 44]
	mov [ebx + 12], eax
	mov eax, [ebp + 40]
	mov [ebx + 16], eax
	mov eax, [ebp + 28]
	mov [ebx + 20], eax
	mov eax, [ebp + 24]
	mov [ebx + 24], eax
	mov eax, [ebp + 0]
	mov [ebx + 28], eax
	inc dword [nlog]
.full:
	cmp dword [ebp + 32], 14
	jne halt
	mov ecx, cr2
	mov ebx, ecx
	shr ebx, 12
	shl ebx, 2
	add ebx, [bufbase]
	add ebx, 0x1000
	or dword [es:ebx], 7
	invlpg [es:ecx]
	jmp done
svc:
	mov ebx, [bufbase]
	add ebx, 0x1000
	cmp eax, SVC_STOP
	je halt
	cmp eax, SVC_LOCK
	jne .s2
	and dword [es:ebx + (LIN_B >> 12) * 4], ~1
	and dword [es:ebx + (LIN_C >> 12) * 4], ~2
	and dword [es:ebx + (LIN_S >> 12) * 4], ~4
	jmp .rel
.s2:	cmp eax, SVC_REMAP_X
	jne .s3
	mov eax, [bufbase]
	add eax, 0x2000 + 0x67
	mov [es:ebx + (LIN_X >> 12) * 4], eax
	jmp .rel
.s3:	cmp eax, SVC_RESTORE_X
	jne .s4
	mov dword [es:ebx + (LIN_X >> 12) * 4], LIN_X + 0x67
	jmp .rel
.s4:	mov ecx, [rlin]
	shr ecx, 12
	cmp eax, SVC_REMAP_CODE
	jne .s5
	mov eax, [bufbase]
	add eax, 0x6000 + 0x67
	mov [es:ebx + ecx * 4], eax
	jmp .rel
.s5:	shl ecx, 12
	or ecx, 0x67
	shr ecx, 0
	push ecx
	mov ecx, [rlin]
	shr ecx, 12
	pop eax
	mov [es:ebx + ecx * 4], eax
.rel:	mov eax, cr3
	mov cr3, eax
done:
	popad
	add esp, 8
	iretd
halt:
	cli
	hlt
	jmp halt

bits 16
v86_main:
	mov dx, 16
.warm:	xor cx, cx
.w2:	loop .w2
	dec dx
	jnz .warm
	mov si, results
	mov ax, LIN_B >> 4
	mov es, ax
	mov ax, [es:0x10]
	mov [si], ax
	int SVC_LOCK
	mov cx, 0x1111
	add [es:0x20], cx
	mov ax, [es:0x20]
	mov [si + 2], ax
	int SVC_LOCK
	mov dx, 0x2222
	mov [es:0x30], dx
	mov ax, [es:0x30]
	mov [si + 4], ax
	int SVC_LOCK
	push ds
	mov ax, LIN_A >> 4
	mov es, ax
	mov di, 0x0ff8
	mov si, pattern
	mov cx, 0x20
	cld
	rep movsb
	pop ds
	mov [results + 6], cx
	mov [results + 8], di
	int SVC_LOCK
	push ds
	mov ax, LIN_A >> 4
	mov ds, ax
	mov si, 0x0ffc
	mov cx, 8
	rep lodsb
	pop ds
	mov [results + 10], ax
	mov [results + 12], si
	int SVC_LOCK
	mov ax, LIN_C >> 4
	mov es, ax
	mov bx, 0x3333
	mov [es:0], bx
	mov ax, [es:0]
	mov [results + 14], ax
	int SVC_LOCK
	mov ax, LIN_S >> 4
	mov es, ax
	mov ax, [es:4]
	mov [results + 16], ax
	int SVC_LOCK
	mov bx, ss
	mov dx, sp
	mov ax, LIN_B >> 4
	mov ss, ax
	mov sp, 0x100
	push word 0x5555
	pop ax
	mov ss, bx
	mov sp, dx
	mov [results + 18], ax
	mov ax, LIN_X >> 4
	mov es, ax
	mov ax, [es:0]
	mov [results + 20], ax
	int SVC_REMAP_X
	mov ax, [es:0]
	mov [results + 22], ax
	mov word [es:8], 0x4444
	int SVC_RESTORE_X
	mov ax, [es:0]
	mov [results + 24], ax
	call rfunc
	mov [results + 26], ax
	int SVC_REMAP_CODE
	call rfunc
	mov [results + 28], ax
	int SVC_RESTORE_CODE
	call rfunc
	mov [results + 30], ax
	mov byte [cs:r_imm + 1], 0x55
	call rfunc
	mov [results + 32], ax
	mov ax, 0xb800
	mov es, ax
	xor di, di
	mov si, title
.t:	lodsb
	or al, al
	jz .td
	mov ah, 0x07
	stosw
	jmp .t
.td:	mov di, 160
	mov si, results
	mov cx, 17
.r:	lodsw
	call hex
	mov ax, 0x0720
	stosw
	loop .r
	mov bp, 0
	mov di, 320
.l:	cmp bp, [nlog]
	jae .ld
	mov si, bp
	shl si, 5
	add si, log
	mov cx, 8
.e:	lodsd
	push eax
	shr eax, 16
	call hex
	pop eax
	call hex
	mov ax, 0x0720
	stosw
	loop .e
	inc bp
	add di, 160 - 8 * 18
	jmp .l
.ld:	mov si, donemsg
	mov di, 160 * 20
.d:	lodsb
	or al, al
	jz .dd
	mov ah, 0x07
	stosw
	jmp .d
.dd:	int SVC_STOP

hex:
	push cx
	mov cx, 4
.h:	rol ax, 4
	push ax
	and al, 15
	add al, '0'
	cmp al, '9'
	jbe .hd
	add al, 7
.hd:	mov ah, 0x07
	stosw
	pop ax
	loop .h
	pop cx
	ret

title: db 'PFTEST results', 0
donemsg: db 'PFTEST DONE', 0
pattern: db 'ABCDEFGHIJKLMNOPQRSTUVWXYZ012345'

align 8
gdt:
	dq 0
	dw 0xffff, 0
	db 0, 0x9a, 0x40, 0
	dw 0xffff, 0
	db 0, 0x92, 0x40, 0
	dw 0x67, 0
	db 0, 0x89, 0x00, 0
	dw 0xffff, 0
	db 0, 0x92, 0xcf, 0
gdt_end:
gdtr: dw gdt_end - gdt - 1
	dd 0
idtr: dw 0x66 * 8 - 1
	dd 0
gates:
%assign i 0
%rep 32
	dw i, stub %+ i
	db 0x8e
%assign i i+1
%endrep
	dw SVC_LOCK, stub %+ SVC_LOCK
	db 0xee
	dw SVC_STOP, stub %+ SVC_STOP
	db 0xee
	dw SVC_REMAP_X, stub %+ SVC_REMAP_X
	db 0xee
	dw SVC_RESTORE_X, stub %+ SVC_RESTORE_X
	db 0xee
	dw SVC_REMAP_CODE, stub %+ SVC_REMAP_CODE
	db 0xee
	dw SVC_RESTORE_CODE, stub %+ SVC_RESTORE_CODE
	db 0xee
	dw 0xffff
pspseg: dw 0
align 4
segbase: dd 0
bufbase: dd 0
rlin: dd 0
nlog: dd 0
results: times 18 dw 0
align 16
log: times 16 * 8 dd 0
tss: times 0x68 db 0
idt: times 0x66 * 8 db 0
align 16
r0stack: times 1024 db 0
r0stack_top:
	times 0x6800 - ($ - $$) - 0x100 db 0
rpage:
rfunc:
r_imm:	mov ax, 0x0011
	ret
	times 0x7800 - ($ - $$) - 0x100 db 0
