%include "probe.inc"
COUNT equ 4096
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
jne .registers
mov si,setup
mov cx,sections-setup
call commands
mov dx,22ah
in al,dx
mov [version],al
in al,dx
.registers:
mov si,voice
mov cx,(setup-voice)/2
.register:
lodsw
call opl
loop .register
push 1000h
pop es
xor di,di
mov cx,COUNT
.wave:
mov ax,di
shl al,3
stosb
loop .wave
mov si,sections
.section:
lodsb
cmp al,0feh
jne .marked
cmp byte [version],4
je .section
mov al,0ffh
.marked:
cmp al,0ffh
je .done
movzx cx,al
jcxz .play
.volume:
mov dx,224h
lodsb
out dx,al
inc dx
lodsb
out dx,al
loop .volume
.play:
push si
cmp byte [version],0
je .fm
call dma
mov si,transfer
mov cx,3
call commands
.wait:
hlt
cmp byte [raised],0
je .wait
mov byte [raised],0
mov bl,40h
mov cx,128
.level:
push cx
mov al,10h
call dsp
mov al,bl
call dsp
mov cx,800
loop $
xor bl,80h
pop cx
loop .level
mov al,10h
call dsp
mov al,80h
call dsp
.fm:
mov ax,31b0h
call opl
mov cx,4
call ticks
mov ax,11b0h
call opl
mov cx,1
call ticks
pop si
jmp .section
.done:
mov si,done
call print
jmp idle
ticks:
mov ax,[46ch]
.tick:
hlt
cmp ax,[46ch]
je .tick
loop ticks
ret
opl:
push cx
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
pop cx
ret
dma:
mov al,5
out 0ah,al
xor al,al
out 0ch,al
out 02h,al
out 02h,al
inc ax
out 83h,al
mov al,(COUNT-1) & 255
out 03h,al
mov al,(COUNT-1) >> 8
out 03h,al
mov al,49h
out 0bh,al
mov al,1
out 0ah,al
ret
commands:
lodsb
call dsp
loop commands
ret
dsp:
push ax
mov dx,22ch
.busy:
in al,dx
test al,80h
jnz .busy
pop ax
out dx,al
ret
irq:
push ax
push dx
inc byte [raised]
mov dx,22eh
in al,dx
mov al,20h
out 20h,al
pop dx
pop ax
iret
raised: db 0
version: db 0
done: db 'Volume done',0
transfer: db 14h,(COUNT-1) & 255,(COUNT-1) >> 8
voice: db 01h,20h,20h,21h,23h,21h,40h,3fh,43h,00h
db 60h,0f0h,63h,0f0h,80h,0fh,83h,0fh,0c0h,00h,0a0h,98h
setup: db 0d1h,40h,256-1000000/22050,0e1h
sections:
db 0
db 2,04h,0f0h,26h,0f0h
db 2,04h,0fh,26h,0fh
db 2,04h,77h,26h,77h
db 2,04h,0a4h,26h,6eh
db 1,22h,0bdh
db 2,04h,0ffh,26h,0ffh
db 1,00h,00h
db 0feh
db 4,32h,0a8h,33h,58h,34h,88h,35h,0e0h
db 2,30h,0c0h,31h,0d8h
db 0ffh
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
