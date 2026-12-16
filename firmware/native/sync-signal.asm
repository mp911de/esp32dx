%include "probe.inc"
mov ax,13h
int 10h
mov word [08h*4],tick
mov word [08h*4+2],0
in al,61h
and al,0fch
out 61h,al
mov al,34h
out 43h,al
mov al,1193 & 0ffh
out 40h,al
mov al,1193 >> 8
out 40h,al
mov byte [500h],1
jmp idle
tick:
push ax
push dx
dec word [left]
jnz .done
shr word [state],1
jnc .kept
xor word [state],0b400h
.kept:
mov ax,[state]
and ax,1ffh
add ax,250
mov [left],ax
xor byte [level],1
mov dx,3c8h
xor al,al
out dx,al
inc dx
mov al,[level]
neg al
and al,3fh
out dx,al
out dx,al
out dx,al
in al,61h
xor al,2
out 61h,al
.done:
mov al,20h
out 20h,al
pop dx
pop ax
iret
left dw 1000
state dw 0ace1h
level db 0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
