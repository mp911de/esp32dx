bits 16
org 100h

%define BASELINE_SB_BASE 0220h

push cs
pop ds
mov ax,3533h
int 21h
mov ax,es
or ax,bx
jz mouse_absent
xor ax,ax
int 33h
jmp mouse_result
mouse_absent:
xor ax,ax
mouse_result:
push ax
mov dx,mouse_text
call print
pop ax
push ax
call hex16
call newline
pop ax
cmp ax,0ffffh
je sound
mov byte [failed],1

sound:
mov dx,BASELINE_SB_BASE+6
mov al,1
out dx,al
xor al,al
out dx,al
call dsp_read
jc sound_failed
cmp al,0aah
jne sound_failed
mov al,0e1h
call dsp_write
jc sound_failed
call dsp_read
jc sound_failed
mov [major],al
call dsp_read
jc sound_failed
mov [minor],al
mov dx,sound_text
call print
mov al,[major]
call hex8
mov dl,'.'
mov ah,2
int 21h
mov al,[minor]
call hex8
call newline
jmp finish

sound_failed:
mov byte [failed],1
mov dx,sound_failure
call print

finish:
mov al,[failed]
mov ah,4ch
int 21h

dsp_read:
push cx
push dx
mov cx,0ffffh
mov dx,BASELINE_SB_BASE+0eh
.wait:
in al,dx
test al,80h
jnz .ready
loop .wait
stc
jmp .done
.ready:
mov dx,BASELINE_SB_BASE+0ah
in al,dx
clc
.done:
pop dx
pop cx
ret

dsp_write:
push bx
push cx
push dx
mov bl,al
mov cx,0ffffh
mov dx,BASELINE_SB_BASE+0ch
.wait:
in al,dx
test al,80h
jz .ready
loop .wait
stc
jmp .done
.ready:
mov al,bl
out dx,al
clc
.done:
pop dx
pop cx
pop bx
ret

hex16:
push ax
mov al,ah
call hex8
pop ax
call hex8
ret

hex8:
push ax
shr al,4
call nibble
pop ax
call nibble
ret

nibble:
push ax
push dx
and al,0fh
add al,'0'
cmp al,'9'
jbe .digit
add al,7
.digit:
mov dl,al
mov ah,2
int 21h
pop dx
pop ax
ret

newline:
mov dx,line_end
print:
mov ah,9
int 21h
ret

failed db 0
major db 0
minor db 0
mouse_text db 'MOUSE_INT33=$'
sound_text db 'SB_DSP=$'
sound_failure db 'SB_DSP=FAILED',13,10,'$'
line_end db 13,10,'$'
