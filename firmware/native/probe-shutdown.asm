%include "probe.inc"
mov si,reached
call print
mov al,6eh
out 70h,al
in al,71h
cmp al,0a5h
je idle
mov al,6eh
out 70h,al
mov al,0a5h
out 71h,al
call shown
mov si,leaving
call print
call shown
cli
lidt [no_vectors]
mov eax,cr0
or al,1
mov cr0,eax
int 3
jmp idle

shown:
mov bx,[46ch]
add bx,2
wait_tick:
cmp bx,[46ch]
jne wait_tick
ret

reached db 13,10,'Shutdown probe reached',13,10,0
leaving db 'Interrupt without a vector table',13,10,0
no_vectors dw 0
dd 0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
