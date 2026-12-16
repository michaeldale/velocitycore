; The code a worker runs once it is in protected mode. Assembled to plain bytes
; and copied into the driver's locked block by src\vxd\cores.c, so it contains
; no absolute addresses. EBX always points to the worker's own structure.
;
; Interrupts stay off on a worker. Only an NMI, which the driver sends to wake
; a halted one, and its own faults arrive.

.686p
.xmm3

; struct velcore_worker, src\vxd\cores.h
W_STATE         equ 0
W_DONE          equ 4
W_COMMAND       equ 8
W_APIC_ID       equ 12
W_USE_MWAIT     equ 16
W_WAKES         equ 20
W_VECTOR        equ 24
W_ERROR         equ 28
W_EIP           equ 32
W_CR2           equ 36
W_DIFFERENT     equ 40
W_SHARED        equ 44
W_START         equ 48
W_ASLEEP        equ 52
W_REMAINING     equ 56                  ; settings that still differ afterwards
W_REQUEST       equ 128                 ; alone in its cache line for MONITOR

; struct velcore_shared
S_BACK16        equ 208h
S_MSR_COUNT     equ 210h
S_MSRS          equ 220h                ; {number, low, high, 0}

T_STAGE         equ 104h

STATE_IDLE      equ 2
STATE_STOPPED   equ 3
STATE_FAULTED   equ 4

COMMAND_PING    equ 1
COMMAND_STOP    equ 2
COMMAND_FAULT   equ 3                   ; test: read an address not mapped
COMMAND_HANG    equ 4                   ; test: never come back

CODE32 segment para public use32 'CODE'
        assume  cs:CODE32, ds:nothing, es:nothing, ss:nothing
        org     0

        dd      offset entry            ; read by cores.c
        dd      offset faults
        dd      offset nmi

entry:
        mov     ax, 10h
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        xor     eax, eax
        mov     fs, ax
        mov     gs, ax
        lea     esp, [ebx+2000h]        ; the structure and stack share 8 KB
        cld
        fninit
        mov     ebp, ebx
        mov     eax, 1
        cpuid
        shr     ebx, 24
        mov     [ebp+W_APIC_ID], ebx
        mov     ebx, ebp
        mov     edx, [ebx+W_START]
        mov     dword ptr [edx+T_STAGE], 2
        call    match_settings
        mov     dword ptr [ebx+W_STATE], STATE_IDLE
        mov     edx, [ebx+W_START]
        mov     dword ptr [edx+T_STAGE], 3

idle:
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     work
        mov     dword ptr [ebx+W_ASLEEP], 1
        cmp     dword ptr [ebx+W_USE_MWAIT], 0
        je      halt_check
        lea     eax, [ebx+W_REQUEST]
        xor     ecx, ecx
        xor     edx, edx
        db      0Fh, 01h, 0C8h          ; MONITOR: watch the request word
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     work
        xor     eax, eax
        db      0Fh, 01h, 0C9h          ; MWAIT: sleep until it is written
        inc     dword ptr [ebx+W_WAKES]
        jmp     idle

; An NMI between the test and HLT would be lost, so the NMI handler sends a
; worker caught in here back to idle.
halt_check:
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     work
        hlt
halt_woken:
        inc     dword ptr [ebx+W_WAKES]
        jmp     idle

work:
        mov     dword ptr [ebx+W_ASLEEP], 0
        mov     esi, eax
        mov     eax, [ebx+W_COMMAND]
        cmp     eax, COMMAND_STOP
        je      stop
        cmp     eax, COMMAND_FAULT
        jne     work_not_fault
        mov     eax, ds:[7FFF0000h]
work_not_fault:
        cmp     eax, COMMAND_HANG
        je      hang
        mov     [ebx+W_DONE], esi       ; ping, or anything unknown
        jmp     idle
hang:
        db      0F3h, 90h               ; PAUSE
        jmp     hang
stop:
        mov     dword ptr [ebx+W_STATE], STATE_STOPPED
        mov     [ebx+W_DONE], esi
        mov     edx, [ebx+W_SHARED]
        jmp     fword ptr [edx+S_BACK16]

; Makes this core's MTRRs and PAT equal to core 0's. Intel SDM vol. 3 requires
; that, and gives this order ("MTRR Considerations in MP Systems"). Most BIOSes
; have done it already; then nothing is written.
match_settings:
        call    compare_settings
        mov     [ebx+W_DIFFERENT], edi
        mov     [ebx+W_REMAINING], edi
        test    edi, edi
        jz      settings_done
        call    write_settings
        call    compare_settings
        mov     [ebx+W_REMAINING], edi
settings_done:
        ret

; EDI = how many differ from core 0.
compare_settings:
        mov     edi, [ebx+W_SHARED]
        mov     ebp, [edi+S_MSR_COUNT]
        lea     esi, [edi+S_MSRS]
        xor     edi, edi
        test    ebp, ebp
        jz      compare_done
compare_next:
        mov     ecx, [esi]
        rdmsr
        cmp     eax, [esi+4]
        jne     compare_different
        cmp     edx, [esi+8]
        je      compare_same
compare_different:
        inc     edi
compare_same:
        add     esi, 16
        dec     ebp
        jnz     compare_next
compare_done:
        ret

write_settings:
        mov     esi, [ebx+W_SHARED]
        mov     ebp, [esi+S_MSR_COUNT]
        lea     esi, [esi+S_MSRS]
        mov     eax, cr0
        push    eax
        or      eax, 40000000h          ; no new cache lines
        and     eax, 0DFFFFFFFh
        mov     cr0, eax
        wbinvd
        mov     eax, cr3
        mov     cr3, eax
        mov     ecx, 2FFh               ; MTRRs off while they change
        rdmsr
        and     eax, not 0C00h
        wrmsr
write_next:
        mov     ecx, [esi]              ; 2FFh is the last in the list
        mov     eax, [esi+4]
        mov     edx, [esi+8]
        wrmsr
        add     esi, 16
        dec     ebp
        jnz     write_next
        wbinvd
        mov     eax, cr3
        mov     cr3, eax
        pop     eax
        mov     cr0, eax
        ret

; Vector 2. Wakes a halted worker and changes nothing else.
nmi:
        push    eax
        push    ebx
        call    nmi_here
nmi_here:
        pop     ebx
        sub     ebx, offset nmi_here    ; where this code was copied to
        mov     eax, [esp+8]
        sub     eax, ebx
        cmp     eax, offset halt_check
        jb      nmi_done
        cmp     eax, offset halt_woken
        jae     nmi_done
        lea     eax, [ebx+offset idle]
        mov     [esp+8], eax
nmi_done:
        pop     ebx
        pop     eax
        iretd

; 32 entries of 16 bytes, one for each vector.
        align   16
faults:
vector = 0
        rept    32
        align   16
        if      (vector eq 8) or ((vector ge 10) and (vector le 14)) or (vector eq 17)
        nop                             ; the processor pushed an error code
        nop
        else
        push    0
        endif
        push    vector
        jmp     near ptr fault_common
vector = vector + 1
        endm

; Records the fault and stops. The driver restarts the core from outside.
fault_common:
        mov     ebx, esp
        and     ebx, 0FFFFE000h         ; structure at the bottom of the 8 KB
        pop     eax
        mov     [ebx+W_VECTOR], eax
        pop     eax
        mov     [ebx+W_ERROR], eax
        pop     eax
        mov     [ebx+W_EIP], eax
        mov     eax, cr2
        mov     [ebx+W_CR2], eax
        mov     dword ptr [ebx+W_STATE], STATE_FAULTED
fault_halt:
        cli
        hlt
        jmp     fault_halt
CODE32 ends
end
