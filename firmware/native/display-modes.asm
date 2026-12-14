%include "probe.inc"
mov byte [500h],0
mov byte [501h],0
mov byte [502h],0
mov si,modes
mov bp,1
next:
lodsw
mov bx,ax
push si
cmp ax,100h
jb standard
mov ax,4f02h
int 10h
cmp ax,004fh
je graphics
mov byte [502h],1
jmp publish
standard:
int 10h
cmp bx,3
jne graphics
mov ax,0b800h
mov es,ax
xor di,di
mov ax,0fdbh
mov cx,2000
rep stosw
jmp publish
graphics:
cmp bx,101h
jb bios_pixels
cmp bx,105h
ja bios_pixels
mov ax,0a000h
mov es,ax
mov byte [es:0],15
pop si
push si
movzx eax,word [si]
movzx ecx,word [si+2]
mul ecx
dec eax
mov di,ax
shr eax,16
mov dx,ax
mov ax,4f05h
xor bx,bx
int 10h
mov byte [es:di],15
jmp publish
bios_pixels:
xor bx,bx
xor cx,cx
xor dx,dx
mov ax,0c0fh
int 10h
pop si
push si
mov cx,[si]
mov dx,[si+2]
dec cx
dec dx
mov ax,0c0fh
int 10h
publish:
pop si
add si,4
mov ax,bp
mov [500h],al
wait_ack:
sti
hlt
cmp [501h],al
jne wait_ack
inc bp
cmp bp,byte 1+(modes_end-modes)/6
jb next
jmp idle

modes:
dw 3,720,400
dw 13h,320,200
dw 12h,640,480
dw 101h,640,480
dw 103h,800,600
dw 105h,1024,768
dw 111h,640,480
dw 114h,800,600
dw 117h,1024,768
dw 3,720,400
modes_end:
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
