%include "probe.inc"
%ifndef STEREO
%define STEREO 2
%endif
FRAMES equ 32400
mov word [0dh*4],irq
mov word [0dh*4+2],0
in al,21h
and al,0dfh
out 21h,al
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
push 1000h
pop es
mov byte [es:0],80h
mov al,0d1h
call dsp
call mixer
or al,STEREO
out dx,al
xor cx,cx
call dma
mov si,silence
mov cx,3
call commands
call wait_irq
xor di,di
xor ebx,ebx
mov cx,FRAMES
.frame:
mov al,[wave+ebx]
mov ah,[wave+ebx*2]
stosw
inc bx
cmp bx,54
jb .next
xor bx,bx
.next:
loop .frame
mov cx,FRAMES*2-1
call dma
mov si,block
mov cx,2
call commands
call mixer
push ax
or al,20h
out dx,al
in al,dx
movzx eax,al
push eax
mov si,label
call print
pop eax
call decimal
mov si,block+2
mov cx,4
call commands
call wait_irq
call mixer
pop ax
out dx,al
call mixer
and al,0fdh
out dx,al
mov al,0d3h
call dsp
mov si,done
call print
jmp idle
mixer:
mov dx,224h
mov al,0eh
out dx,al
inc dx
in al,dx
ret
dma:
mov al,5
out 0ah,al
xor al,al
out 0ch,al
out 02h,al
out 02h,al
inc ax
out 83h,al
mov al,cl
out 03h,al
mov al,ch
out 03h,al
mov al,49h
out 0bh,al
mov al,1
out 0ah,al
ret
commands:
lodsb
call dsp
loop commands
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
wait_irq:
hlt
cmp byte [raised],0
je wait_irq
mov byte [raised],0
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
silence: db 14h,0,0
block: db 40h,(65536-256000000/44100) >> 8,48h,(FRAMES*2-1) & 255,(FRAMES*2-1) >> 8,91h
label: db 'Stereo mixer ',0
done: db 13,10,'Stereo done',13,10,0
wave:
%rep 2
%assign i 0
%rep 27
db 128+i*(27-i)/2
%assign i i+1
%endrep
%assign i 0
%rep 27
db 128-i*(27-i)/2
%assign i i+1
%endrep
%endrep
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
