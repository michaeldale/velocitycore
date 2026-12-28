; VCBLOCK.COM: a made-up w9xSMP block, for testing that the driver leaves the
; cores alone. Run from AUTOEXEC.BAT, before Windows. scripts\run-w9xsmp.ps1
; does that in a guest. It starts no core and is not part of the package.
;   VCBLOCK      the cores are in use: the driver must refuse to start them
;   VCBLOCK S    they were told to stop, and did: the driver may start them
; Stays resident, and prints the block's address. The layout is described in
; src\common\w9xsmp.c.

.386
code segment use16 para public 'CODE'
    assume cs:code, ds:code, ss:code
    org 100h

REGION_PARAS equ 700h               ; 7000h bytes
CORES        equ 3

begin:
    mov     sp, offset stack_top
    mov     bx, (offset resident_end - offset begin + 100h + 15) / 16
    mov     ah, 4Ah                 ; keep only this program's own memory
    int     21h
    jc      failed
    mov     bx, REGION_PARAS + 100h ; with room to begin on a page boundary
    mov     ah, 48h
    int     21h
    jc      failed
    add     ax, 0FFh
    and     ax, 0FF00h
    mov     es, ax
    xor     di, di
    xor     ax, ax
    mov     cx, REGION_PARAS * 8
    cld
    rep stosw

    mov     edx, 2                  ; running, and each core's status "runs"
    mov     ecx, 1
    mov     al, ds:[82h]            ; the first letter after "VCBLOCK "
    and     al, 0DFh
    cmp     byte ptr ds:[80h], 2
    jb      short fill
    cmp     al, 'S'
    jne     short fill
    mov     edx, 3                  ; stop, and "done"
    mov     ecx, 2
fill:
    mov     dword ptr es:[4000h], 50430098h
    mov     es:[4004h], edx
    mov     dword ptr es:[4010h], CORES
    xor     eax, eax
    mov     ax, es
    shl     eax, 4
    mov     es:[4018h], eax
    mov     es:[4210h], ecx
    mov     es:[4410h], ecx
    mov     es:[4610h], ecx

    mov     cx, 5                   ; the address, five digits
    mov     di, offset digits + 4
next_digit:
    mov     bx, ax
    and     bx, 15
    mov     bl, hex[bx]
    mov     [di], bl
    dec     di
    shr     eax, 4
    loop    next_digit
    mov     dx, offset text
    mov     ah, 9
    int     21h
    mov     bx, 1                   ; if it goes to a file, that is complete now
    mov     ah, 3Eh
    int     21h
    mov     dx, (offset resident_end - offset begin + 100h + 15) / 16
    mov     ax, 3100h               ; stay resident. The block stays allocated
    int     21h
failed:
    mov     dx, offset no_memory
    mov     ah, 9
    int     21h
    mov     ax, 4C01h
    int     21h

text        db 'Made-up w9xSMP block at '
digits      db '00000', 13, 10, '$'
no_memory   db 'No DOS memory for the block', 13, 10, '$'
hex         db '0123456789ABCDEF'
            align 2
            db 256 dup (0)
stack_top   label byte
resident_end label byte

code ends
end begin
