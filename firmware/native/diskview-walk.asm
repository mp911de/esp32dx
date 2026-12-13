bits 16
cpu 386
org 100h
  mov di,folders
  xor eax,eax
  mov cx,4
  rep stosd
  mov di,table
  xor ecx,ecx
.entry:
  mov eax,ecx
  mov bl,8
.bit:
  shr eax,1
  jnc .even
  xor eax,0EDB88320h
.even:
  dec bl
  jnz .bit
  stosd
  inc cl
  jnz .entry
  mov si,81h
.skip:
  lodsb
  cmp al,' '
  je .skip
  cmp al,13
  je failed
  and al,0DFh
  mov [path],al
  mov dx,ready
  mov ah,9
  int 21h
  xor ax,ax
  int 16h
  mov di,path+3
  mov bp,dtas
  call walk
  mov dx,result
  mov ah,9
  int 21h
  mov eax,[folders]
  call decimal
  mov eax,[files]
  call decimal
  mov eax,[bytes]
  call decimal
  mov dl,' '
  mov ah,2
  int 21h
  mov eax,[sum]
  mov cx,8
.hex:
  rol eax,4
  push eax
  and al,15
  add al,'0'
  cmp al,'9'
  jbe .digit
  add al,7
.digit:
  mov dl,al
  mov ah,2
  int 21h
  pop eax
  loop .hex
  mov dx,done
  mov ah,9
  int 21h
  mov ax,4c00h
  int 21h

walk:
  mov dword [di],'*.*'
  mov dx,bp
  mov ah,1Ah
  int 21h
  mov dx,path
  mov cx,16h
  mov ah,4Eh
  int 21h
  jnc .found
  cmp ax,12h
  je .end
  cmp ax,2
  je .end
  jmp failed
.found:
  test byte [bp+15h],8
  jnz .next
  cmp byte [bp+1Eh],'.'
  je .next
  lea si,[bp+1Eh]
  mov bx,di
.name:
  lodsb
  mov [bx],al
  inc bx
  or al,al
  jnz .name
  dec bx
  mov dword [crc],0FFFFFFFFh
  mov si,path+3
  mov cx,bx
  sub cx,si
  inc cx
  call checksum
  mov al,[bp+15h]
  and al,37h
  mov [bp+15h],al
  lea si,[bp+15h]
  mov cx,9
  call checksum
  test byte [bp+15h],10h
  jz .file
  call tally
  inc dword [folders]
  mov byte [bx],'\'
  push di
  push bp
  lea di,[bx+1]
  add bp,30h
  call walk
  pop bp
  pop di
  mov dx,bp
  mov ah,1Ah
  int 21h
  jmp .next
.file:
  mov dx,path
  mov ax,3D00h
  int 21h
  jc failed
  mov [handle],ax
.read:
  mov bx,[handle]
  mov dx,buffer
  mov cx,8000h
  mov ah,3Fh
  int 21h
  jc failed
  or ax,ax
  jz .close
  mov si,buffer
  mov cx,ax
  call checksum
  jmp .read
.close:
  mov ah,3Eh
  int 21h
  inc dword [files]
  mov eax,[bp+1Ah]
  add [bytes],eax
  call tally
.next:
  mov ah,4Fh
  int 21h
  jnc .found
.end:
  ret

tally:
  mov eax,[crc]
  not eax
  add [sum],eax
  ret

checksum:
  jcxz .end
  push ebx
  mov edx,[crc]
.byte:
  lodsb
  xor al,dl
  movzx ebx,al
  shr edx,8
  xor edx,[table+ebx*4]
  loop .byte
  mov [crc],edx
  pop ebx
.end:
  ret

decimal:
  mov ebx,10
  xor cx,cx
.divide:
  xor edx,edx
  div ebx
  push dx
  inc cx
  or eax,eax
  jnz .divide
  mov dl,' '
  mov ah,2
  int 21h
.print:
  pop dx
  add dl,'0'
  mov ah,2
  int 21h
  loop .print
  ret

failed:
  mov dx,error
  mov ah,9
  int 21h
  mov ax,4c01h
  int 21h

ready: db 13,10,'WALK_READY',13,10,'$'
result: db 13,10,'WALK$'
done: db 13,10,'WALK_DONE',13,10,'$'
error: db 13,10,'WALK_FAILED',13,10,'$'
path: db 'A:\'
absolute path+128
folders: resd 1
files: resd 1
bytes: resd 1
sum: resd 1
crc: resd 1
handle: resw 1
table: resd 256
dtas: resb 16*30h
buffer: resb 8000h
