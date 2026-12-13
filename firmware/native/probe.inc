bits 16
org 7c00h
jmp 0:start

print:
lodsb
test al,al
jz printed
mov ah,0eh
mov bx,7
int 10h
jmp print
printed:
ret

decimal:
mov ebx,10
xor cx,cx
divide:
xor edx,edx
div ebx
push dx
inc cx
test eax,eax
jnz divide
digit:
pop ax
add al,'0'
mov ah,0eh
mov bx,7
int 10h
loop digit
ret

idle:
sti
hlt
jmp idle

start:
xor ax,ax
mov ds,ax
mov es,ax
mov ss,ax
mov sp,7c00h
sti
