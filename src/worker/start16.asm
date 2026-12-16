; The page below 1 MB where a core begins. A startup IPI starts it here in real
; mode at page:0000. It is assembled to plain bytes, copied, and filled in by
; src\vxd\cores.c. It also takes a core back to real mode to park it.
;
; Start-up follows Intel SDM vol. 3, "MP Initialization" and "Switching to
; Protected Mode". Parking in a HLT loop of the BIOS ROM, so that no core is
; left in memory that Windows or DOS reuses, is an idea from Glidulator
; (docs\technical-reference.md, 53210fd). No code is taken from it.

.586p
CODE16 segment para public use16 'CODE'
        assume  cs:CODE16, ds:CODE16
        org     0

start:
        cli
        cld
        mov     ax, cs
        mov     ds, ax
        ; Only the first core in may use this page. A core that wakes late, or
        ; a second one, stops here.
        xor     eax, eax
        mov     ecx, 1
        lock cmpxchg ds:[t_owner], ecx
        jnz     halt
        mov     dword ptr ds:[t_stage], 1
        cmp     dword ptr ds:[t_mode], 1
        je      park

        ; 66h: without it only 24 bits of the table's address are loaded.
        db      66h
        lgdt    fword ptr ds:[t_gdtr]
        db      66h
        lidt    fword ptr ds:[t_idtr]
        mov     ebx, ds:[t_worker]
        mov     eax, ds:[t_cr3]
        mov     cr3, eax
        mov     eax, ds:[t_cr0]         ; protection and paging together; this
        mov     cr0, eax                ; page is mapped to its own address
        db      66h, 0FFh, 2Eh          ; jmp far, 32-bit offset
        dw      offset t_entry

park:
        lock inc dword ptr ds:[t_parked]
        db      0FFh, 2Eh               ; jmp far to a HLT loop in the BIOS
        dw      offset t_rom

halt:
        hlt
        jmp     halt

        org     0C0h
; A worker comes here to stop, in 16-bit protected mode with this page as both
; code and data segment.
back16:
        mov     ax, 20h
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     fs, ax
        mov     gs, ax
        lidt    fword ptr ds:[t_real_idtr]
        mov     eax, cr0
        and     eax, 7FFFFFFFh          ; paging off
        mov     cr0, eax
        xor     eax, eax
        mov     cr3, eax
        mov     eax, cr0
        and     al, 0FEh                ; protection off
        mov     cr0, eax
        db      0FFh, 2Eh               ; jmp far, to load a real-mode CS
        dw      offset t_real
real:
        mov     ax, cs
        mov     ds, ax
        jmp     park

        org     100h                    ; offsets are in src\vxd\cores.h
t_owner         dd 0
t_stage         dd 0
t_mode          dd 0
t_parked        dd 0
t_gdtr          dw 0
                dd 0
                dw 0
t_idtr          dw 0
                dd 0
                dw 0
t_cr3           dd 0
t_cr0           dd 0
t_entry         dd 0
                dw 8
                dw 0
t_worker        dd 0
t_rom           dw offset halt, 0       ; offset, segment
t_real_idtr     dw 3FFh
                dd 0
                dw 0
t_real          dw offset real, 0
CODE16 ends
end start
