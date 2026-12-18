%include "probe.inc"
COUNT equ 4096
mov word [0dh*4],irq
mov word [0dh*4+2],0
in al,21h
and al,0dfh
out 21h,al
call reset
push 1000h
pop es
xor di,di
mov cx,COUNT
.wave:
mov ax,di
shl al,3
stosb
loop .wave
mov al,0d1h
call dsp
mov cx,5
mov si,setup
.setup:
lodsb
call dsp
loop .setup
call play
mov al,0d3h
call dsp
call play
xor bl,bl
.level:
mov al,10h
call dsp
mov al,bl
call dsp
mov cx,1000
.hold:
loop .hold
add bl,8
jnz .level
mov al,0d3h
call dsp
xor di,di
mov cx,COUNT
mov al,80h
rep stosb
mov al,59h
call dma
mov al,90h
call dsp
in al,dx
and al,80h
mov si,busy
call report
mov dx,22ch
mov al,0e1h
out dx,al
mov dx,22eh
in al,dx
and al,80h
mov si,ready
call report
call reset
mov si,done
call print
jmp idle
report:
movzx eax,al
push eax
call print
pop eax
call decimal
ret
play:
mov al,49h
call dma
mov al,91h
call dsp
.wait:
hlt
cmp byte [raised],0
je .wait
mov byte [raised],0
ret
reset:
mov dx,226h
mov al,1
out dx,al
xor al,al
out dx,al
.ready:
mov dx,22eh
in al,dx
test al,80h
jz .ready
mov dx,22ah
in al,dx
cmp al,0aah
jne .ready
ret
dma:
push ax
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
pop ax
out 0bh,al
mov al,1
out 0ah,al
ret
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
inc byte [raised]
mov dx,22eh
in al,dx
mov al,20h
out 20h,al
pop dx
pop ax
iret
raised: db 0
setup: db 40h,(65536-256000000/44100) >> 8,48h,(COUNT-1) & 255,(COUNT-1) >> 8
busy: db 'Busy ',0
ready: db ' Reply ',0
done: db 13,10,'Fast done',13,10,0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
