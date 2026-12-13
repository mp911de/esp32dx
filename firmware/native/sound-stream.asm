%include "probe.inc"
%if BITS_DMA = 8
mask_port equ 0ah
clear_port equ 0ch
page_port equ 83h
address_port equ 2
count_port equ 3
status_port equ 8
mode_port equ 0bh
mode_byte equ 49h
command equ 0c0h
format equ 0
ack equ 22eh
%else
mask_port equ 0d4h
clear_port equ 0d8h
page_port equ 8bh
address_port equ 0c4h
count_port equ 0c6h
status_port equ 0d0h
mode_port equ 0d6h
mode_byte equ 59h
command equ 0b6h
format equ 10h
ack equ 22fh
%endif

%macro dsp 1
mov dx,22ch
mov al,%1
out dx,al
%endmacro

cli
cld
mov word [0dh*4],irq
mov word [0dh*4+2],0
mov al,0dfh
out 21h,al
mov dx,226h
mov al,1
out dx,al
xor al,al
out dx,al
mov dx,22ah
in al,dx
cmp al,0aah
jne idle
mov di,8000h
mov cx,1024
.wave:
mov ax,di
shl al,3
stosb
loop .wave
mov al,5
out mask_port,al
xor al,al
out clear_port,al
out page_port,al
out address_port,al
mov al,80h*8/BITS_DMA
out address_port,al
mov al,0ffh
out count_port,al
mov al,1
out count_port,al
mov al,mode_byte
out mode_port,al
mov al,1
out mask_port,al
mov dx,224h
mov al,82h
out dx,al
mov di,500h
mov byte [600h],0
mov al,34h
out 43h,al
xor al,al
out 40h,al
out 40h,al
sti
dsp 41h
dsp 56h
dsp 22h
dsp 0d1h
dsp command
dsp format
dsp 0ffh
dsp 1
call observe
mov al,5
out mask_port,al
call observe
mov al,1
out mask_port,al
call observe
dsp 0d0h
call observe
dsp 0d4h
call observe
dsp 41h
dsp 0ach
dsp 44h
call observe
%if BITS_DMA = 16
.first:
cmp byte [600h],1
jne .first
call observe
%endif
dsp 0dah
call observe
.wait:
cmp byte [600h],BITS_DMA/8
jne .wait
call observe
mov cx,60000
.drain:
loop .drain
call observe
cli
mov si,500h
.row:
mov cx,6
.byte:
lodsb
call hex
loop .byte
mov al,13
call char
mov al,10
call char
cmp si,di
jb .row
mov si,label
call print
jmp idle

observe:
mov cx,6000
.delay:
loop .delay
sample:
xor al,al
out 43h,al
in al,40h
stosb
in al,40h
stosb
in al,count_port
stosb
in al,count_port
stosb
in al,status_port
stosb
mov dx,225h
in al,dx
stosb
ret

irq:
push ax
push dx
call sample
mov dx,ack
in al,dx
mov al,20h
out 20h,al
inc byte [600h]
pop dx
pop ax
iret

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
db 'STREAM done',0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
