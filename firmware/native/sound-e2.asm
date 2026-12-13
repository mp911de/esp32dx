%include "probe.inc"
mov word [9000h],0
mov byte [9002h],0
mov byte [0ffffh],0
mov ax,1000h
mov fs,ax
mov word [fs:0],0
mov byte [fs:0ffffh],0
mov ax,2000h
mov gs,ax
mov byte [gs:0],0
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
xor al,al
mov bx,9000h
mov ah,45h
call channel
mov ax,6e2h
call answer
mov ax,6be2h
call answer
mov ax,11e2h
call answer
mov si,label
call print
mov al,[9000h]
call hex
mov al,[9001h]
call hex
mov al,[9002h]
call hex
in al,08h
and al,2
add al,'0'
call char
mov al,1
mov bx,0ffffh
mov ah,45h
call channel
mov ax,22e2h
call answer
mov ax,33e2h
call answer
mov si,up
call print
mov al,[fs:0ffffh]
call hex
mov al,[fs:0]
call hex
mov al,[gs:0]
call hex
mov al,1
xor bx,bx
mov ah,65h
call channel
mov ax,44e2h
call answer
mov ax,55e2h
call answer
mov si,down
call print
mov al,[fs:0]
call hex
mov al,[fs:0ffffh]
call hex
mov al,[0ffffh]
call hex
jmp idle
channel:
push ax
mov al,5
out 0ah,al
out 0ch,al
pop ax
out 83h,al
mov al,ah
out 0bh,al
mov al,bl
out 02h,al
mov al,bh
out 02h,al
mov al,1
out 03h,al
xor al,al
out 03h,al
in al,08h
mov al,1
out 0ah,al
ret
answer:
call dsp
mov al,ah
call dsp
mov cx,0
.settle:
loop .settle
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
hex:
push ax
shr al,4
call nibble
pop ax
call nibble
mov al,' '
char:
mov ah,0eh
mov bx,7
int 10h
ret
nibble:
and al,0fh
add al,'0'
cmp al,'9'
jbe char
add al,7
jmp char
label:
db 'E2 DMA ',0
up:
db 13,10,'E2 UP ',0
down:
db 13,10,'E2 DOWN ',0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
