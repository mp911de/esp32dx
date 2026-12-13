%include "probe.inc"
fninit
mov word [status],5a5ah
fnstsw [status]
mov si,absent
cmp byte [status],0
jne report_equipment
mov si,present
report_equipment:
call print
int 11h
mov si,equipment0
test al,2
jz report_cr0
mov si,equipment1
report_cr0:
call print
smsw ax
mov si,et0
test al,10h
jz report_end
mov si,et1
report_end:
call print
jmp idle

status dw 0
present db 13,10,'387 present',0
absent db 13,10,'387 absent',0
equipment0 db ', equipment bit 0',0
equipment1 db ', equipment bit 1',0
et0 db ', CR0.ET 0',13,10,0
et1 db ', CR0.ET 1',13,10,0
times 510-($-$$) db 0
dw 0aa55h
times 1474560-($-$$) db 0
