bits 16
dw 0x5a4d, (end_file - $$) % 512, (end_file - $$ + 511) / 512, 3, 3, 0x80, 0xffff
dw stack_segment, 0x400, 0, 0, 0, 0x1c, 0
dw segment_a - program, 0, segment_b - program, 0, segment_c - program, 0
times 0x30-($-$$) db 0
%macro mark 1
    rol bx, 3
    add bx, %1
%endmacro
program:
    push cs
    pop ds
    xor bx, bx
passes:
    mov cx, 3000
again:
    call plain
    mark 0x1111
    call rewritten
    mark 0x2222
    jmp short popped
instead:
    mark 0x3333
popped:
    call outer
    mark 0x4444
    mov ax, pushed - program
    push ax
    ret
    mark 0x5555
pushed:
    mark 0x6666
    call near_to_far
    mark 0x7777
    db 0x9a
    dw 0
segment_b: dw (part_b - program) / 16
    mark 0x1234
    db 0x9a
    dw far_to_near - program
segment_a: dw 0
    mark 0x2345
    mov ax, 3
    push ax
    push ax
    call arguments
    mark 0x3456
    mov si, 150
    call deep
    mark 0x4567
    call other_segment
    mark 0x5678
    call patched
    loop near_again
    dec word [rounds - program]
    jz finished
    jmp passes
finished:
    jmp done
near_again:
    jmp again
plain:
%rep 12
    mark 0x0101
%endrep
    ret
rewritten:
    push bp
    mov bp, sp
    test cl, 1
    jz .keep
    mov word [bp + 2], instead - program
.keep:
    pop bp
    ret
outer:
    call inner
    mark 0x0202
    ret
inner:
    test cl, 2
    jz .keep
    pop ax
    mark 0x0303
.keep:
    ret
near_to_far:
    pop ax
    push cs
    push ax
    mark 0x0404
    retf
far_to_near:
    pop ax
    pop dx
    push ax
    mark 0x0505
    ret
arguments:
    push bp
    mov bp, sp
    mark [bp + 4]
    pop bp
    ret 4
deep:
    mark si
    dec si
    jz .end
    call deep
    mark si
    inc si
.end:
    ret
other_segment:
    push cs
    mov ax, same_b - program
    push ax
    mov ax, [segment_b - program]
    test cl, 1
    jz .other
    mov ax, [segment_c - program]
.other:
    push ax
    mov ax, 0x40
    push ax
    retf
same_b:
    mark 0x0606
    ret
patched:
    mov byte [value + 1 - program], cl
    call change
value:
    mov al, 0
    xor ah, ah
    mark ax
    ret
change:
    mark 0x0707
    ret
done:
    mov cx, 4
.digit:
    rol bx, 4
    mov al, bl
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .show
    add al, 7
.show:
    mov dl, al
    mov ah, 2
    int 0x21
    loop .digit
    mov ax, 0x4c00
    int 0x21
align 16, db 0
part_b:
    mark 0x0808
    retf
times 0x40-($-part_b) db 0
    mark 0x0909
    retf
align 16, db 0
part_c:
times 0x40-($-part_c) db 0
    mark 0x0a0a
    retf
segment_c: dw (part_c - program) / 16
rounds: dw 4
align 16, db 0
end_file:
stack_segment equ (end_file - program) / 16
