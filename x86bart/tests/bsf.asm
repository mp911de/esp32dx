bits 16
cpu 386
org 0x100

%macro case 4
    mov eax, [known]
    mov ebx, [%3]
    mov cl, %4
    or cl, cl
    %1 %2
    setz dl
    call report
%endmacro

start:
    case bsf, {ax, bx}, zero, 1
    case bsr, {ax, bx}, zero, 1
    case bsf, {eax, ebx}, zero, 1
    case bsr, {eax, ebx}, zero, 1
    case bsf, {ax, [zero]}, zero, 1
    case bsr, {eax, [zero]}, zero, 1
    case bsf, {ax, bx}, eight, 0
    mov ax, 0x4c00
    int 0x21

report:
    mov ebp, eax
    mov bh, dl
    mov si, 8
.digit:
    rol ebp, 4
    mov ax, bp
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .put
    add al, 'A' - '0' - 10
.put:
    mov dl, al
    mov ah, 2
    int 0x21
    dec si
    jnz .digit
    mov dl, ' '
    mov ah, 2
    int 0x21
    mov dl, bh
    add dl, '0'
    mov ah, 2
    int 0x21
    mov dl, 13
    mov ah, 2
    int 0x21
    mov dl, 10
    mov ah, 2
    int 0x21
    ret

zero dd 0
known dd 0x89abcdef
eight dd 8
