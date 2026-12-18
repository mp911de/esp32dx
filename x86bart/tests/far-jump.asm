bits 16
dw 0x5a4d, end_file % 512, (end_file + 511) / 512, 1, 2, 0x10, 0xfffe
dw 0, 0x400, 0, 0, 0, 0x1c, 0
dw selector - program, 0
program:
mov ax, word 0x1234
mov bx, word 0x5678
mov cx, word 0x2345
mov dx, word 0x3456
mov si, word 0x4567
mov di, word 0x6789
db 0xea
dw 0x80
selector: dw 0x10
times 0x80-($-program) db 0
mov ax,0x4c07
int 0x21
times 0x180-($-program) db 0
mov ax,0x4c03
int 0x21
end_file equ $-$$
