%include "probe.inc"
mov byte [500h],0
%ifdef SOUND_SB
mov word [0dh*4],irq
mov word [0dh*4+2],0
in al,21h
and al,0dfh
out 21h,al
mov dx,226h
mov al,1
out dx,al
xor al,al
out dx,al
mov dx,22eh
.ready:
in al,dx
test al,80h
jz .ready
mov dx,22ah
in al,dx
cmp al,0aah
jne idle
%ifdef SOUND_PRO
mov al,0e1h
call dsp
mov dx,22ah
in al,dx
cmp al,3
jne idle
in al,dx
cmp al,2
jne idle
%endif
mov di,8000h
mov cx,4096
.wave:
mov ax,di
and ax,31
shl al,3
stosb
loop .wave
mov al,5
out 0ah,al
xor al,al
out 0ch,al
out 83h,al
out 02h,al
mov al,80h
out 02h,al
mov al,0ffh
out 03h,al
mov al,0fh
out 03h,al
mov al,49h
out 0bh,al
mov al,1
out 0ah,al
%ifndef SOUND_FREQUENCY
%define SOUND_FREQUENCY 11025
%endif
%ifdef SOUND_PRO
mov al,40h
call dsp
mov al,256-1000000/SOUND_FREQUENCY
call dsp
%else
mov al,41h
call dsp
mov al,SOUND_FREQUENCY >> 8
call dsp
mov al,SOUND_FREQUENCY & 0ffh
call dsp
%endif
mov al,0d1h
call dsp
%ifdef SOUND_PRO
mov al,14h
call dsp
%else
mov al,0c0h
call dsp
xor al,al
call dsp
%endif
mov al,0ffh
call dsp
mov al,0fh
call dsp
mov byte [501h],1
mov si,started
call print
.wait_irq:
hlt
cmp byte [500h],0
je .wait_irq
mov si,completed
call print
jmp idle
started: db 'SB playing',13,10,0
completed: db 'SB complete',13,10,0
dsp:
push ax
mov dx,22ch
.wait:
in al,dx
test al,80h
jnz .wait
pop ax
out dx,al
ret
irq:
push ax
push dx
inc byte [500h]
mov dx,22eh
in al,dx
mov al,20h
out 20h,al
pop dx
pop ax
iret
%else
mov si,registers
mov cx,(end-registers)/2
.register:
lodsw
call opl
loop .register
mov byte [501h],1
jmp idle
opl:
mov dx,388h
out dx,al
push cx
mov cx,6
.address:
in al,dx
loop .address
inc dx
mov al,ah
out dx,al
dec dx
mov cx,35
.data:
in al,dx
loop .data
pop cx
ret
registers:
db 01h,20h,20h,01h,23h,01h,40h,10h,43h,00h
db 60h,0f0h,63h,0f0h,80h,77h,83h,77h,0c0h,00h
db 0a0h,98h,0b0h,31h
end:
%endif
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
