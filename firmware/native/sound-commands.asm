%include "probe.inc"
%ifdef CARD
mov bx,requests
mov ax,0200h + (requests_end-requests+511)/512
mov cx,2
xor dh,dh
int 13h
jc idle
cli
%endif
mov si,requests
.next:
lodsw
mov dx,ax
lodsw
test ah,ah
jnz .read
out dx,al
jmp .advance
.read:
mov bl,al
in al,dx
cmp al,bl
%ifdef CARD
jne .failed
%else
jne idle
%endif
mov cx,128
.delay:
loop .delay
.advance:
cmp si,requests_end
jb .next
%ifdef CARD
mov si,success
call print
jmp idle
.failed:
sub si,requests+4
movzx eax,si
mov si,failure
push eax
call print
pop eax
call decimal
jmp idle
failure:
db 'Card mismatch at byte ',0
success:
db 'Card rows OK',0
times 510-($-$$) db 0
dw 0aa55h
requests:
incbin "sound-card.bin"
requests_end:
times 18*512-($-$$) db 0
%else
mov dx,22eh
in ax,dx
cmp ax,0ff7fh
jne idle
mov dx,225h
in al,dx
cmp al,20h
jne idle
mov dx,388h
mov ax,0ff02h
call opl
mov ax,2104h
call opl
mov cx,100
.poll:
in al,dx
cmp al,0c6h
loopne .poll
jne idle
mov ax,6004h
call opl
mov ax,8004h
call opl
in al,dx
cmp al,6
jne idle
cli
mov dx,22ch
mov al,0d1h
out dx,al
xor bl,bl
.ramp:
mov al,10h
out dx,al
mov al,bl
out dx,al
mov cx,1000
.hold:
loop .hold
add bl,8
jnz .ramp
mov al,0d3h
out dx,al
sti
mov si,success
call print
xor ah,ah
int 16h
jmp negative

opl:
out dx,al
inc dx
mov al,ah
out dx,al
dec dx
ret

success:
db 'DSP replies 8/16-bit IRQ OPL timer OK',0

negative:
mov dx,22ch
mov al,0ffh
times 100h-($-$$) db 90h
out dx,al
mov dx,22ah
in al,dx
mov dx,224h
in al,dx
mov dx,38ah
mov al,2
out dx,al
inc dx
out dx,al
in al,dx
jmp idle

%macro write 2
dw %1,%2
%endmacro
%macro read 2
dw %1,100h+%2
%endmacro
requests:
write 0ch,0
write 83h,1
write 02h,34h
write 02h,12h
write 03h,0ffh
write 03h,0fh
write 0bh,49h
read 388h,6
read 222h,0ffh
read 223h,0ffh
read 38ah,0ffh
read 38bh,0ffh
read 227h,0ffh
read 22bh,0ffh
read 22dh,0ffh
read 22ah,0
write 224h,30h
write 225h,0c0h
read 225h,0c0h
write 226h,1
write 226h,0
read 22eh,0ffh
read 22ah,0aah
read 22eh,7fh
write 22ch,0e1h
write 22ah,0
read 22eh,0ffh
read 22ah,4
read 22ah,5
write 22ch,0e0h
write 22ch,55h
read 22ah,0aah
write 22ch,0e4h
write 22ch,5ah
write 22ch,0e8h
read 22ah,5ah
write 224h,82h
write 22ch,0f2h
read 225h,20h
read 225h,21h
read 22eh,7fh
read 225h,20h
write 22ch,0f3h
read 225h,22h
requests_end:
times 510-($-$$) db 0
dw 0aa55h
%endif
times 1474560-($-$$) db 0
