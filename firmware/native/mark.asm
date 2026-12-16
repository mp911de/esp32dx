bits 16
org 100h
mov si,81h
xor bx,bx
next:
lodsb
cmp al,' '
je next
sub al,'0'
cmp al,9
ja send
xchg al,bl
mov ah,10
mul ah
add bl,al
jmp next
send:
mov al,bl
mov dx,8910h
out dx,al
ret
