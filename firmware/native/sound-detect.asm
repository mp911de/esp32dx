bits 16
org 7c00h
jmp 0:s
s: cli
xor ax,ax
mov ds,ax
mov es,ax
mov ss,ax
mov sp,7c00h
%ifdef VIRTUAL_8086
lgdt [gd]
mov eax,cr0
or al,1
mov cr0,eax
jmp 8:pm
bits 32
pm: mov ax,16
mov ds,ax
mov es,ax
mov ss,ax
mov esp,7c00h
cld
mov edi,9000h
mov ecx,(68h+8192+4)/4
xor eax,eax
rep stosd
mov dword [9004h],7c00h
mov dword [9008h],16
mov word [9066h],68h
mov byte [9000h+68h+8192],0ffh
mov ax,24
ltr ax
push dword 0
push dword 0
push dword 0
push dword 0
push dword 0
push dword 7a00h
push dword 20002h
push dword 0
push dword go
iretd
gdt: dq 0,00cf9a000000ffffh,00cf92000000ffffh
dw 2069h,9000h,8900h,0
gd: dw $-gdt-1
dd gdt
bits 16
%endif
go: mov dx,388h
mov ax,6004h
call put
mov ax,8004h
call put
in al,dx
mov bl,al
mov ax,0ff02h
call put
mov ax,2104h
call put
mov cx,100
w: in al,dx
loop w
in al,dx
mov bh,al
and bx,0e0e0h
xor ax,ax
mov ds,ax
cmp bx,0c000h
jne $
mov byte [500h],1
jmp $
put: out dx,al
inc dx
mov al,ah
out dx,al
dec dx
ret
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
