bits 16

init:
	push cs
	call near init
	push ds
	push ax
	push si
	call .here
.here:
	pop si
	xor ax, ax
	mov ds, ax
	mov ax, [0x40]
	mov [cs:si + previous - .here], ax
	mov ax, [0x42]
	mov [cs:si + previous + 2 - .here], ax
	lea ax, [si + video - .here]
	mov [0x40], ax
	mov [0x42], cs
	pop si
	pop ax
	pop ds
	retf

video:
	cmp ax, 0x0003
	je .text_mode
	sub sp, 4
	push bp
	mov bp, sp
	push ax
	push si
	call .here
.here:
	pop si
	mov ax, [cs:si + previous - .here]
	mov [bp + 2], ax
	mov ax, [cs:si + previous + 2 - .here]
	mov [bp + 4], ax
	pop si
	pop ax
	pop bp
	retf

.text_mode:
	push si
	push ds
	push bx
	push cx
	push dx
	call .there
.there:
	pop si
	pushf
	call far [cs:si + previous - .there]
	push ax
	xor ax, ax
	mov ds, ax
	mov ax, [cs:si + previous - .there]
	mov [0x40], ax
	mov ax, [cs:si + previous + 2 - .there]
	mov [0x42], ax
	add si, cells - .there
	cld
.next:
	cs lodsw
	mov dx, ax
	or al, al
	jz .done
	xor bh, bh
	cmp al, 0x20
	jb .advance
	mov bl, dh
	mov ah, 0x09
	mov cx, 1
	int 0x10
.advance:
	mov al, dl
	mov ah, 0x0e
	int 0x10
	jmp .next
.done:
	pop ax
	pop dx
	pop cx
	pop bx
	pop ds
	pop si
	iret

previous:
	dd 0
cells:
