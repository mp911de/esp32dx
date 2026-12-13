%include "probe.inc"
fninit
mov word [status],5a5ah
fnstsw [status]
mov si,absent
cmp byte [status],0
jne report_clock
mov si,present
report_clock:
call print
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
mov si,loops
call print
mov eax,ecx
call decimal
mov si,menu
call print
choose:
xor ah,ah
int 16h
cmp al,'1'
je controller
cmp al,'2'
je fast_reset
cmp al,'3'
je triple_fault
cmp al,'4'
je warm_jump
jmp choose
controller:
mov al,0feh
out 64h,al
jmp $
fast_reset:
in al,92h
or al,1
out 92h,al
jmp $
triple_fault:
cli
lidt [no_vectors]
mov eax,cr0
or al,1
mov cr0,eax
int 3
jmp $
warm_jump:
jmp 0f000h:0fff0h

status dw 0
no_vectors dw 0
dd 0
present db 13,10,'387 present',0
absent db 13,10,'387 absent',0
loops db 13,10,'Loops in 36 BIOS ticks: ',0
menu db 13,10,'Reset by 1 port 64h, 2 port 92h, 3 triple fault, 4 jump',13,10,0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
