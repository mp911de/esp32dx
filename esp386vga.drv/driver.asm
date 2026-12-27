.386

PORT            equ 01D0h
TEXT_MODE       equ 0003h
GET_VECTOR      equ 352Fh
SET_VECTOR      equ 252Fh
SWITCHES_ON     equ 4000h
TO_BACKGROUND   equ 4001h
TO_FOREGROUND   equ 4002h
SWITCHES_OFF    equ 4007h
INQUIRE_INFO    equ 0001h
INFO_CONTEXT    equ 8000h
DEFAULT_WIDTH   equ 960
DEFAULT_HEIGHT  equ 600
DEFAULT_DEPTH   equ 16
REPAINT_ORDINAL  equ 275

OP_DISABLE      equ 4
OP_ENABLE       equ 5
OP_OBJECT       equ 200
OP_SWITCH       equ 201

extrn GETMODULEHANDLE:far
extrn GETPROCADDRESS:far
extrn GETPRIVATEPROFILEINT:far

DGROUP group _DATA

_DATA segment word public use16 'DATA'
previous        dd 0
repaint         dd 0
held            db 0
due             db 0
user            db 'USER', 0
ini_file        db 'SYSTEM.INI', 0
ini_section     db 'display', 0
width_key       db 'Width', 0
height_key      db 'Height', 0
depth_key       db 'Depth', 0
_DATA ends

_TEXT segment word public use16 'CODE'
assume cs:_TEXT, ds:DGROUP, es:nothing, ss:nothing

thunk proc near
        xor     ax, ax
        push    ax
        push    ax
        push    ax
        push    ax
again:
        mov     bx, sp
        mov     ax, ss
        shl     eax, 16
        mov     ax, bx
        mov     dx, PORT
        out     dx, eax
        mov     cx, ss:[bx]
        jcxz    done
        mov     es, ss:[bx+6]
        mov     ebx, ss:[bx+2]
        mov     al, es:[ebx]
        dec     cx
        jz      again
        mov     es:[ebx], al
        jmp     again
done:
        mov     ax, ss:[bx+2]
        mov     dx, ss:[bx+4]
        add     sp, 8
        ret     2
thunk endp

forward macro entry, op, bytes
        public  entry
entry proc far
        push    op
        call    thunk
        retf    bytes
entry endp
endm

forward BitBlt, 1, 32
forward ColorInfo, 2, 12
forward Control, 3, 14
forward Output, 8, 28
forward Pixel, 9, 16
forward RealizeObject, 10, 18
forward StrBlt, 11, 30
forward ScanLR, 12, 14
forward ExtTextOut, 14, 40
forward GetCharWidth, 15, 24
forward FastBorder, 17, 28
forward DeviceBitmapBits, 19, 26
forward DIBtoDevice, 21, 32
forward SetPalette, 22, 8
forward GetPalette, 23, 8
forward SetPaletteTranslate, 24, 4
forward GetPaletteTranslate, 25, 4
forward UpdateColors, 26, 12
forward Inquire, 101, 4
forward SetCursor, 102, 4
forward MoveCursor, 103, 4
forward enable_call, OP_ENABLE, 24
forward disable_call, OP_DISABLE, 4
forward object_call, OP_OBJECT, 8
forward switch_call, OP_SWITCH, 2

setting proc near
        push    ds
        push    offset ini_section
        push    ds
        push    cx
        push    dx
        push    ds
        push    offset ini_file
        call    GETPRIVATEPROFILEINT
        ret
setting endp

hook proc near
        cmp     word ptr previous+2, 0
        jne     hooked
        mov     ax, GET_VECTOR
        int     21h
        mov     word ptr previous, bx
        mov     word ptr previous+2, es
        push    ds
        push    cs
        pop     ds
        mov     dx, offset handler
        mov     ax, SET_VECTOR
        int     21h
        pop     ds
hooked:
        ret
hook endp

unhook proc near
        cmp     word ptr previous+2, 0
        je      unhooked
        push    ds
        lds     dx, previous
        mov     ax, SET_VECTOR
        int     21h
        pop     ds
        mov     dword ptr previous, 0
unhooked:
        ret
unhook endp

repaint_screen proc near
        cmp     word ptr repaint+2, 0
        jne     found
        push    ds
        push    offset user
        call    GETMODULEHANDLE
        push    ax
        push    0
        push    REPAINT_ORDINAL
        call    GETPROCADDRESS
        mov     word ptr repaint, ax
        mov     word ptr repaint+2, dx
found:
        call    dword ptr repaint
        ret
repaint_screen endp

handler proc far
        cmp     ax, TO_BACKGROUND
        je      switch
        cmp     ax, TO_FOREGROUND
        jne     chain
switch:
        pusha
        push    ds
        push    es
        mov     bx, DGROUP
        mov     ds, bx
        cmp     ax, TO_FOREGROUND
        je      foreground
        push    0
        push    cs
        call    near ptr switch_call
        jmp     switched
foreground:
        push    1
        push    cs
        call    near ptr switch_call
        mov     due, 1
        cmp     held, 0
        jne     switched
        mov     due, 0
        call    repaint_screen
switched:
        pop     es
        pop     ds
        popa
        push    bp
        mov     bp, sp
        and     word ptr [bp+6], not 1
        pop     bp
        iret
chain:
        sub     sp, 4
        push    bp
        mov     bp, sp
        push    ax
        push    ds
        mov     ax, DGROUP
        mov     ds, ax
        mov     ax, word ptr previous
        mov     [bp+2], ax
        mov     ax, word ptr previous+2
        mov     [bp+4], ax
        pop     ds
        pop     ax
        pop     bp
        retf
handler endp

        public  Enable
Enable proc far
        push    bp
        mov     bp, sp
        push    ds
        mov     ax, DGROUP
        mov     ds, ax
        push    dword ptr [bp+20]
        push    word ptr [bp+18]
        push    dword ptr [bp+14]
        push    dword ptr [bp+10]
        push    dword ptr [bp+6]
        mov     cx, offset width_key
        mov     dx, DEFAULT_WIDTH
        call    setting
        push    ax
        mov     cx, offset height_key
        mov     dx, DEFAULT_HEIGHT
        call    setting
        push    ax
        mov     cx, offset depth_key
        mov     dx, DEFAULT_DEPTH
        call    setting
        push    ax
        push    cs
        call    near ptr enable_call
        test    word ptr [bp+18], INQUIRE_INFO or INFO_CONTEXT
        jnz     enabled
        or      ax, ax
        jz      enabled
        push    ax
        call    hook
        mov     ax, SWITCHES_ON
        int     2Fh
        pop     ax
enabled:
        pop     ds
        pop     bp
        retf    18
Enable endp

        public  Disable
Disable proc far
        push    bp
        mov     bp, sp
        push    dword ptr [bp+6]
        push    cs
        call    near ptr disable_call
        push    ds
        mov     ax, DGROUP
        mov     ds, ax
        mov     ax, TEXT_MODE
        int     10h
        mov     ax, SWITCHES_OFF
        int     2Fh
        call    unhook
        pop     ds
        mov     ax, -1
        pop     bp
        retf    4
Disable endp

        public  EnumObj
EnumObj proc far
        push    bp
        mov     bp, sp
        sub     sp, 16
        push    si
        xor     si, si
next:
        push    word ptr [bp+14]
        push    si
        push    ss
        lea     ax, [bp-16]
        push    ax
        push    cs
        call    near ptr object_call
        or      ax, ax
        mov     ax, 1
        jz      last
        push    ss
        lea     ax, [bp-16]
        push    ax
        push    dword ptr [bp+6]
        call    dword ptr [bp+10]
        inc     si
        or      ax, ax
        jnz     next
last:
        pop     si
        mov     sp, bp
        pop     bp
        retf    14
EnumObj endp

        public  UserRepaintDisable
UserRepaintDisable proc far
        push    bp
        mov     bp, sp
        push    ds
        mov     ax, DGROUP
        mov     ds, ax
        mov     al, [bp+6]
        mov     held, al
        or      al, al
        jnz     kept
        xchg    al, due
        or      al, al
        jz      kept
        call    repaint_screen
kept:
        pop     ds
        pop     bp
        retf    2
UserRepaintDisable endp

        public  EnumDFonts
EnumDFonts proc far
        mov     ax, 1
        retf    16
EnumDFonts endp

        public  GetDriverResourceID
GetDriverResourceID proc far
        push    bp
        mov     bp, sp
        mov     ax, [bp+10]
        pop     bp
        retf    6
GetDriverResourceID endp

        public  DeviceMode
DeviceMode proc far
        mov     ax, -1
        retf    12
DeviceMode endp

        public  DeviceBitmap
DeviceBitmap proc far
        xor     ax, ax
        retf    14
DeviceBitmap endp

        public  SetAttribute
SetAttribute proc far
        xor     ax, ax
        retf    10
SetAttribute endp

        public  CreateBitmap
CreateBitmap proc far
        xor     ax, ax
        retf
CreateBitmap endp

        public  CheckCursor
CheckCursor proc far
        retf
CheckCursor endp

        public  WEP
WEP proc far
        mov     ax, 1
        retf    2
WEP endp

start proc far
        mov     ax, 1
        retf
start endp

_TEXT ends

end start
