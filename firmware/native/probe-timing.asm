%include "probe.inc"
mov ax,0204h
mov cx,0002h
xor dh,dh
mov bx,main
int 13h
jmp main
times 510-($-$$) db 0
dw 0aa55h

%define TICKS 18
%define WINDOWS 64
%define DIVISOR 2521

main:
cld
mov si,head
call print

call window
reg_loop:
%rep 8
add ax,cx
sub dx,si
xor di,cx
inc ax
%endrep
inc ebp
cmp bx,[46ch]
jne reg_loop
mov si,reg_label
call report

call window
mem_loop:
%rep 6
add ax,[cell]
add [cell+2],ax
mov cx,[cell+4]
mov [cell+6],cx
%endrep
inc ebp
cmp bx,[46ch]
jne mem_loop
mov si,mem_label
call report

call window
jump_loop:
%rep 8
cmp ax,ax
jne $+2
je $+2
%endrep
inc ebp
cmp bx,[46ch]
jne jump_loop
mov si,jump_label
call report

mov si,255
mov cx,7
call window
muldiv_loop:
%rep 8
mov ax,1000
mul si
div cx
%endrep
inc ebp
cmp bx,[46ch]
jne muldiv_loop
mov si,muldiv_label
call report

call window
string_loop:
mov cx,64
mov si,1000h
mov di,2000h
rep movsw
inc ebp
cmp bx,[46ch]
jne string_loop
mov si,string_label
call report

%macro port 3+
mov dx,%2
mov ax,0300h
call window
%%loop:
mov si,words
mov di,2000h
%rep 8
%3
%endrep
inc ebp
cmp bx,[46ch]
jne %%loop
mov si,%%label
call report
jmp short %%end
%%label db 13,10,'TIMING ',%1,' ',0
%%end:
%endmacro

port 'in-byte',61h,in al,dx
port 'out-byte',80h,out dx,al
port 'ins-byte',61h,insb
port 'outs-byte',80h,outsb
port 'in-word',1ceh,in ax,dx
port 'out-word',3c4h,out dx,ax
port 'ins-word',1ceh,insw
port 'outs-word',3c4h,outsw

%macro vram 2+
push word 0b800h
pop es
call window
%%loop:
mov si,2000h
mov di,2000h
%rep 8
%2
%endrep
inc ebp
cmp bx,[46ch]
jne %%loop
push ds
pop es
mov si,%%label
call report
jmp short %%end
%%label db 13,10,'TIMING ',%1,' ',0
%%end:
%endmacro

vram 'vram-store-byte',mov [es:di],al
vram 'vram-store-word',mov [es:di],ax
vram 'vram-store-dword',mov [es:di],eax
vram 'vram-load-byte',mov al,[es:di]
vram 'vram-load-word',mov ax,[es:di]
vram 'vram-load-dword',mov eax,[es:di]
push word 0b800h
pop es
call window
vram_string_loop:
mov cx,64
mov si,1000h
mov di,2000h
rep movsw
inc ebp
cmp bx,[46ch]
jne vram_string_loop
push ds
pop es
mov si,vram_string_label
call report

cli
push word [8*4]
push word [8*4+2]
mov word [8*4],tick
mov word [8*4+2],0
mov al,36h
out 43h,al
mov ax,DIVISOR
out 40h,al
mov al,ah
out 40h,al
sti
mov di,WINDOWS
monkey_window:
mov word [flag],0
monkey_sync:
cmp word [flag],0
je monkey_sync
mov word [flag],0
mov word [count],0
monkey_loop:
inc word [count]
cmp word [flag],1
jne monkey_loop
movzx eax,word [count]
add [sum],eax
cmp ax,[most]
jbe monkey_low
mov [most],ax
monkey_low:
cmp ax,[least]
jae monkey_next
mov [least],ax
monkey_next:
dec di
jnz monkey_window
cli
mov al,36h
out 43h,al
xor al,al
out 40h,al
out 40h,al
pop word [8*4+2]
pop word [8*4]
sti
mov ebp,[sum]
mov si,monkey_label
call report
movzx ebp,word [most]
mov si,most_label
call report
movzx ebp,word [least]
mov si,least_label
call report
mov si,done
call print
jmp idle

window:
mov bx,[46ch]
window_edge:
cmp bx,[46ch]
je window_edge
mov bx,[46ch]
add bx,TICKS
xor ebp,ebp
ret

report:
call print
mov eax,ebp
call decimal
mov si,newline
call print
ret

tick:
push ax
mov word [flag],1
mov al,20h
out 20h,al
pop ax
iret

align 4
cell dw 0,0,0,0
times 3 db 0
count dw 0
dw 0
flag dw 0
most dw 0
least dw 0ffffh
sum dd 0
head db 13,10,'TIMING ticks ',%str(TICKS),' windows ',%str(WINDOWS),' divisor ',%str(DIVISOR),0
reg_label db 13,10,'TIMING register ',0
mem_label db 13,10,'TIMING memory ',0
jump_label db 13,10,'TIMING jumps ',0
muldiv_label db 13,10,'TIMING muldiv ',0
string_label db 13,10,'TIMING string ',0
vram_string_label db 13,10,'TIMING vram-string ',0
align 2
words times 8 dw 0300h
monkey_label db 13,10,'TIMING monkey ',0
most_label db 13,10,'TIMING monkey-most ',0
least_label db 13,10,'TIMING monkey-least ',0
done db 13,10,'TIMING done',0
newline db 0
times 1474560-($-$$) db 0
