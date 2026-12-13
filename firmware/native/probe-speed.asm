%include "probe.inc"
mov bx,[46ch]
first_tick:
cmp bx,[46ch]
je first_tick
mov bx,[46ch]
add bx,36
xor ecx,ecx
count:
inc ecx
cmp bx,[46ch]
jne count
mov si,label
call print
mov eax,ecx
call decimal
mov si,newline
call print
jmp idle

label db 13,10,'Loops in 36 BIOS ticks: ',0
newline db ' loops counted',13,10,0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
