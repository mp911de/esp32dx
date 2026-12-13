%include "probe.inc"
mov ax,3
int 10h
cli
call ready_to_write
mov al,60h
out 64h,al
call ready_to_write
mov al,44h
out 60h,al
call ready_to_write
mov al,0a8h
out 64h,al
mov si,mouse_setup
send_next:
lodsb
test al,al
jz configured
mov ah,al
call ready_to_write
mov al,0d4h
out 64h,al
call ready_to_write
mov al,ah
out 60h,al
call read_byte
cmp ah,0f2h
jne send_next
call read_byte
mov [mouse_id],al
jmp send_next
configured:
mov si,id_text
call print
mov al,[mouse_id]
call hex
mov si,ready_text
call print
poll:
in al,64h
test al,1
jz poll
mov ah,al
in al,60h
test ah,20h
jnz mouse_byte
call hex
jmp poll
mouse_byte:
mov bl,[packet_fill]
xor bh,bh
mov [packet+bx],al
inc bl
mov [packet_fill],bl
cmp bl,4
jne poll
mov byte [packet_fill],0
mov si,mouse_text
call print
mov si,packet
mov cx,4
packet_byte:
lodsb
push si
push cx
call hex
pop cx
pop si
loop packet_byte
jmp poll

ready_to_write:
in al,64h
test al,2
jnz ready_to_write
ret

read_byte:
in al,64h
test al,1
jz read_byte
in al,60h
ret

hex:
push ax
shr al,4
call nibble
pop ax
call nibble
mov al,' '
mov ah,0eh
mov bx,7
int 10h
ret

nibble:
and al,0fh
add al,'0'
cmp al,'9'
jbe nibble_out
add al,7
nibble_out:
mov ah,0eh
mov bx,7
int 10h
ret

mouse_setup db 0f6h,0f3h,200,0f3h,100,0f3h,80,0f2h,0f4h,0
mouse_id db 0
packet_fill db 0
packet db 0,0,0,0
id_text db 13,10,'Mouse ID ',0
ready_text db 13,10,'READY',13,10,0
mouse_text db 'M ',0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
