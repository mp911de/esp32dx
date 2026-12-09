bits 16
org 100h
mov ax,1500h
xor dx,dx
int 13h
jc failed
cmp ah,2
jne failed
mov ax,1600h
xor dx,dx
int 13h
mov ax,1600h
xor dx,dx
int 13h
jc failed
or ah,ah
jnz failed
mov dx,ready
mov ah,9
int 21h
xor ax,ax
int 16h
mov ax,1600h
xor dx,dx
int 13h
jnc failed
cmp ah,6
jne failed
mov ax,1600h
xor dx,dx
int 13h
jc failed
or ah,ah
jnz failed
mov dx,passed
mov ah,9
int 21h
mov ax,4c00h
int 21h
failed:
mov dx,error
mov ah,9
int 21h
mov ax,4c01h
int 21h
ready: db 13,10,'CHANGE_NOW',13,10,'$'
passed: db 13,10,'BIOS_FLOPPY_OK',13,10,'$'
error: db 13,10,'BIOS_FLOPPY_FAILED',13,10,'$'
