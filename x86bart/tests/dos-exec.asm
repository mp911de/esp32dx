bits 16
org 100h

push cs
pop ss
mov sp,stacktop
mov bx,(stacktop-$$+100h+15)/16
mov ah,4ah
int 21h
jc fail
xor bx,bx
mov bl,[80h]
mov byte [bx+81h],0
mov si,81h
skip:
lodsb
cmp al,' '
je skip
or al,al
jz fail
lea dx,[si-1]
mov [params+4],cs
mov [params+8],cs
mov [params+12],cs
mov bx,params
mov ax,4b00h
int 21h
jc fail
mov ah,4dh
int 21h
mov [result],ax
mov dx,report
mov ax,3d02h
int 21h
jnc append
mov dx,report
xor cx,cx
mov ah,3ch
int 21h
jc fail
append:
mov bx,ax
mov ax,4202h
xor cx,cx
xor dx,dx
int 21h
jc fail
mov dx,result
mov cx,2
mov ah,40h
int 21h
jc fail
cmp ax,2
jne fail
mov ah,3eh
int 21h
jc fail
mov ax,[result]
mov ah,4ch
int 21h
fail:
mov ax,4cffh
int 21h

result dw 0
report db 'STATUS.BIN',0
params dw 0,tail,0,5ch,0,6ch,0
tail db 0,13
times 512 db 0
stacktop:
