%include "probe.inc"
SEED equ 0ACE1h
TAPS equ 0B400h
%ifdef SIGNAL_SB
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
push 1000h
pop es
xor di,di
.wave:
call random
mov ax,[state]
or al,1
stosb
test di,di
jnz .wave
mov al,5
out 0ah,al
xor al,al
out 0ch,al
out 02h,al
out 02h,al
inc ax
out 83h,al
mov al,0ffh
out 03h,al
out 03h,al
mov al,59h
out 0bh,al
mov al,1
out 0ah,al
mov si,commands
mov cx,end-commands
.command:
lodsb
call dsp
loop .command
%else
mov word [08h*4],tick
mov word [08h*4+2],0
in al,61h
and al,0fch
out 61h,al
%ifdef SIGNAL_ADLIB
mov si,commands
mov cx,(end-commands)/2
.register:
lodsw
call opl
loop .register
%endif
mov al,34h
out 43h,al
mov al,1193 & 0ffh
out 40h,al
mov al,1193 >> 8
out 40h,al
%endif
mov byte [500h],1
%ifdef BUSY
jmp $
%else
jmp idle
%endif
random:
shr word [state],1
jnc .done
xor word [state],TAPS
.done:
ret
state dw SEED
%ifdef SIGNAL_SB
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
mov dx,22eh
in al,dx
mov al,20h
out 20h,al
pop dx
pop ax
iret
commands:
db 41h,22050 >> 8,22050 & 0ffh,0d1h,0c6h,0,0ffh,0fh
end:
%elifdef SIGNAL_ADLIB
opl:
push cx
push dx
mov dx,388h
out dx,al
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
pop dx
pop cx
ret
tick:
push ax
dec byte [left]
jnz .done
mov byte [left],50
call random
mov ax,[state]
and al,1
shl al,5
or al,11h
mov ah,al
mov al,0b0h
call opl
.done:
mov al,20h
out 20h,al
pop ax
iret
left db 50
commands:
db 01h,20h,20h,21h,23h,21h,40h,3fh,43h,00h
db 60h,0f0h,63h,0f0h,80h,0fh,83h,0fh,0c0h,00h,0a0h,98h
end:
%else
tick:
push ax
call random
in al,61h
and al,0fch
test byte [state],1
jz .low
or al,2
.low:
out 61h,al
mov al,20h
out 20h,al
pop ax
iret
%endif
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
