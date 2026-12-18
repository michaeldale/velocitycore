; The code a worker runs once it is in protected mode. Assembled to plain bytes
; and copied into the driver's locked block by src\vxd\cores.c, so it contains
; no absolute addresses. EBX always points to the worker's own structure, at
; the bottom of 16 KB that also hold its ring 0 stack.
;
; Interrupts stay off on a worker. Only an NMI, its own faults and the call
; below (int 3Eh) arrive.
;
; Choosing a job and recording its result is C, in src\vxd\jobs.c. It runs here
; on the worker, through the pointers W_BEGIN to W_WAITING. This file goes in
; and out of a job, and gets the worker back when a job goes wrong.
;
; The page with this code can be read in ring 3, for user_return.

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
W_TR            equ 60                  ; selector of W_TSS; W_TSS2 is the next
W_BASE_CR3      equ 64
W_FEATURES      equ 68
W_SPIN          equ 72                  ; cycles it looks for work before sleep
W_IN_JOB        equ 76                  ; job code is running; it may be ended
W_ABORT         equ 80                  ; not 0: end the job with this result
W_RESULT        equ 84
W_SLOT          equ 88
W_JOB_FN        equ 92
W_JOB_ARG       equ 96
W_JOB_CR3       equ 100
W_JOB_RING0     equ 104
W_JOB_STACK     equ 108                 ; ring 3: where its argument goes
W_JOB_RETURN    equ 112                 ; ring 3: address of user_return
W_JOB_X87       equ 116
W_JOB_MXCSR     equ 120
W_SEEN_WORK     equ 124
W_REQUEST       equ 128                 ; this line is watched by MONITOR
W_BELL          equ 132
W_BEGIN         equ 192
W_NEXT          equ 196
W_FINISH        equ 200
W_WAITING       equ 204
W_NMIS_SENT     equ 240
W_NMIS_SEEN     equ 244
W_SETTINGS_SEEN equ 248
W_TSS           equ 256
W_SIZE          equ 4000h

TSS_EIP         equ 20h

; struct velcore_shared
S_BACK16        equ 208h
S_MSR_COUNT     equ 210h
S_WORK          equ 214h                ; raised when a job is added
S_GENERATION    equ 218h                ; raised when the settings change
S_MSRS          equ 220h                ; {number, low, high, 0}

; struct vc_slot, include\velocitycore\driver.h
SLOT_SIGNAL     equ 20h
SLOT_STOP       equ 24h
SLOT_SLEEPING   equ 28h
SLOT_PAUSE      equ 2Ch

T_STAGE         equ 104h

STATE_IDLE      equ 2
STATE_STOPPED   equ 3
STATE_FAULTED   equ 4

COMMAND_PING    equ 1
COMMAND_STOP    equ 2
COMMAND_FAULT   equ 3                   ; test: read an address not mapped
COMMAND_HANG    equ 4                   ; test: never come back

RESULT_DONE     equ 1
RESULT_FAULT    equ 2
CALL_WAIT       equ 1
FEATURE_SSE     equ 2

DATA0           equ 10h
CODE3           equ 2Bh
DATA3           equ 33h

CODE32 segment para public use32 'CODE'
        assume  cs:CODE32, ds:nothing, es:nothing, ss:nothing
        org     0

        dd      offset entry            ; read by cores.c
        dd      offset faults
        dd      offset nmi
        dd      offset service
        dd      offset double_fault
        dd      offset user_return

entry:
        mov     ax, DATA0
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        xor     eax, eax
        mov     fs, ax
        mov     gs, ax
        lea     esp, [ebx+W_SIZE]
        cld
        fninit
        ltr     word ptr [ebx+W_TR]
        mov     ebp, ebx
        mov     eax, 1
        cpuid
        shr     ebx, 24
        mov     [ebp+W_APIC_ID], ebx
        mov     ebx, ebp
        mov     edx, [ebx+W_START]
        mov     dword ptr [edx+T_STAGE], 2
        call    match_settings
        push    ebx
        call    dword ptr [ebx+W_BEGIN]
        mov     dword ptr [ebx+W_STATE], STATE_IDLE
        mov     edx, [ebx+W_START]
        mov     dword ptr [edx+T_STAGE], 3

; Looks for a request from the driver, then for a job, then sleeps. What has
; been seen of W_REQUEST and S_WORK is checked again just before sleeping.
idle:
        lea     esp, [ebx+W_SIZE]
        mov     dword ptr [ebx+W_ASLEEP], 0
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     request
        call    new_settings
        mov     edx, [ebx+W_SHARED]
        mov     eax, [edx+S_WORK]
        mov     [ebx+W_SEEN_WORK], eax
        push    ebx
        call    dword ptr [ebx+W_NEXT]
        test    eax, eax
        jnz     run_job

; W_SPIN is in cycles, so the time does not depend on how long a PAUSE takes:
; from about 10 cycles to over 100 between processors.
        mov     ecx, [ebx+W_SPIN]
        jecxz   sleep
        db      0Fh, 31h                ; RDTSC
        push    eax                     ; when it began to look
        mov     edx, [ebx+W_SHARED]
        mov     esi, [ebx+W_SEEN_WORK]
        mov     edi, [ebx+W_DONE]
spin:
        cmp     esi, [edx+S_WORK]
        jne     idle
        cmp     edi, [ebx+W_REQUEST]
        jne     idle
        db      0F3h, 90h               ; PAUSE
        push    edx
        db      0Fh, 31h                ; RDTSC
        sub     eax, [esp+4]
        pop     edx
        cmp     eax, ecx
        jb      spin
        add     esp, 4

sleep:
        mov     edx, [ebx+W_SHARED]
        mov     esi, [ebx+W_SEEN_WORK]
        mov     eax, 1
        xchg    [ebx+W_ASLEEP], eax     ; XCHG: seen before the checks are made
        cmp     dword ptr [ebx+W_USE_MWAIT], 0
        je      halt_check
        push    edx
        lea     eax, [ebx+W_REQUEST]
        xor     ecx, ecx
        xor     edx, edx
        db      0Fh, 01h, 0C8h          ; MONITOR: watch the request line
        pop     edx
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     idle
        cmp     esi, [edx+S_WORK]
        jne     idle
        xor     eax, eax
        db      0Fh, 01h, 0C9h          ; MWAIT: sleep until it is written
        inc     dword ptr [ebx+W_WAKES]
        jmp     idle

; An NMI between a test and HLT would be lost, so the NMI handler sends a
; worker caught in here back to idle.
halt_check:
        mov     eax, [ebx+W_REQUEST]
        cmp     eax, [ebx+W_DONE]
        jne     idle
        cmp     esi, [edx+S_WORK]
        jne     idle
        hlt
halt_woken:
        inc     dword ptr [ebx+W_WAKES]
        jmp     idle

request:
        mov     esi, eax
        mov     eax, [ebx+W_COMMAND]
        cmp     eax, COMMAND_STOP
        je      stop
        cmp     eax, COMMAND_FAULT
        jne     request_not_fault
        mov     eax, ds:[7FFF0000h]
request_not_fault:
        cmp     eax, COMMAND_HANG
        je      hang
        mov     [ebx+W_DONE], esi       ; ping, or anything unknown
        jmp     idle
hang:
        db      0F3h, 90h
        jmp     hang
; The NMI that came with the request may still be on its way if this worker was
; awake. In real mode it would run the BIOS's handler, so wait for it here.
stop:
        mov     ecx, 20000              ; two sent close together arrive as one
stop_wait:
        mov     eax, [ebx+W_NMIS_SEEN]
        cmp     eax, [ebx+W_NMIS_SENT]
        je      stop_go
        db      0F3h, 90h
        dec     ecx
        jnz     stop_wait
stop_go:
        mov     dword ptr [ebx+W_STATE], STATE_STOPPED
        mov     [ebx+W_DONE], esi
        mov     edx, [ebx+W_SHARED]
        jmp     fword ptr [edx+S_BACK16]

; ---- jobs ----

; W_NEXT has filled in the W_JOB fields. Registers start clean, so nothing
; passes from one client to another.
run_job:
        fninit
        fldcw   word ptr [ebx+W_JOB_X87]
        test    dword ptr [ebx+W_FEATURES], FEATURE_SSE
        jz      run_no_sse
        xorps   xmm0, xmm0
        xorps   xmm1, xmm1
        xorps   xmm2, xmm2
        xorps   xmm3, xmm3
        xorps   xmm4, xmm4
        xorps   xmm5, xmm5
        xorps   xmm6, xmm6
        xorps   xmm7, xmm7
        ldmxcsr dword ptr [ebx+W_JOB_MXCSR]
run_no_sse:
        mov     eax, [ebx+W_JOB_CR3]
        mov     cr3, eax
        cmp     dword ptr [ebx+W_JOB_RING0], 0
        jne     run_ring0

        mov     edx, [ebx+W_JOB_STACK]
        mov     eax, [ebx+W_JOB_ARG]
        mov     [edx], eax
        mov     eax, [ebx+W_JOB_RETURN]
        mov     [edx-4], eax
        sub     edx, 4
        push    DATA3
        push    edx
        push    2                       ; flags: no interrupts, no port access
        push    CODE3
        push    dword ptr [ebx+W_JOB_FN]
        mov     dword ptr [ebx+W_IN_JOB], 1
        mov     ax, DATA3
        mov     ds, ax
        mov     es, ax
        xor     eax, eax
        xor     ebx, ebx
        xor     ecx, ecx
        xor     edx, edx
        xor     esi, esi
        xor     edi, edi
        xor     ebp, ebp
        iretd

run_ring0:
        lea     esp, [ebx+W_SIZE-32]    ; its argument, aligned to 32 bytes
        mov     eax, [ebx+W_JOB_ARG]
        mov     [esp], eax
        mov     ecx, [ebx+W_JOB_FN]
        mov     dword ptr [ebx+W_IN_JOB], 1
        xor     eax, eax
        xor     ebx, ebx
        xor     edx, edx
        xor     esi, esi
        xor     edi, edi
        xor     ebp, ebp
        call    ecx
; Where a ring 3 job returns to. Also used by the line above.
user_return:
        xor     eax, eax
        int     3Eh

; The job is over, with W_RESULT. From ring 0 again, on any stack. The job may
; have left anything in the segment registers, and an NMI does not change them.
job_end:
        mov     ax, DATA0
        mov     ds, ax
        mov     es, ax
        xor     eax, eax
        mov     fs, ax
        mov     gs, ax
        mov     dword ptr [ebx+W_IN_JOB], 0
        lea     esp, [ebx+W_SIZE]
        cld
        fninit                          ; drops a pending x87 exception
        mov     eax, [ebx+W_BASE_CR3]
        mov     cr3, eax
        push    ebx
        call    dword ptr [ebx+W_FINISH]
        jmp     idle

; int 3Eh, from a job. EAX = 0: finished. 1: wait until signalled.
service:
        pushad
        push    ds
        push    es
        mov     dx, DATA0
        mov     ds, dx
        mov     es, dx
        cld
        mov     ebx, esp
        and     ebx, 0FFFFC000h
        mov     ebp, esp
        cmp     eax, CALL_WAIT
        je      wait_service
        test    eax, eax
        jz      service_finished
        mov     dword ptr [ebp+8+28], -1 ; a call this driver does not know
        pop     es
        pop     ds
        popad
        iretd
service_finished:
        mov     dword ptr [ebx+W_RESULT], RESULT_DONE
        jmp     job_end

; A core thread sleeps. This is also where the driver may change its memory:
; W_WAITING tells it so, and the job's CR3 is loaded again on the way back.
wait_service:
        mov     dword ptr [ebx+W_IN_JOB], 0
        mov     eax, [ebx+W_BASE_CR3]
        mov     cr3, eax
        mov     esi, ecx                ; the last signal it has seen
        push    1
        push    ebx
        call    dword ptr [ebx+W_WAITING]
        add     esp, 8
        mov     edi, [ebx+W_SLOT]
wait_loop:
        cmp     dword ptr [ebx+W_ABORT], 0
        jne     wait_ended
        call    new_settings
        cmp     dword ptr [edi+SLOT_PAUSE], 0
        jne     wait_sleep
        cmp     esi, [edi+SLOT_SIGNAL]
        jne     wait_over
        cmp     dword ptr [edi+SLOT_STOP], 0
        jne     wait_over
wait_sleep:
        mov     eax, 1
        xchg    [edi+SLOT_SLEEPING], eax
        cmp     dword ptr [ebx+W_USE_MWAIT], 0
        je      wait_halt
        lea     eax, [edi+SLOT_SIGNAL]
        xor     ecx, ecx
        xor     edx, edx
        db      0Fh, 01h, 0C8h          ; MONITOR: the whole slot
        cmp     dword ptr [ebx+W_ABORT], 0
        jne     wait_loop
        cmp     dword ptr [edi+SLOT_PAUSE], 0
        jne     wait_mwait
        cmp     esi, [edi+SLOT_SIGNAL]
        jne     wait_loop
        cmp     dword ptr [edi+SLOT_STOP], 0
        jne     wait_loop
wait_mwait:
        xor     eax, eax
        xor     ecx, ecx
        db      0Fh, 01h, 0C9h
        inc     dword ptr [ebx+W_WAKES]
        jmp     wait_loop
; As halt_check above.
wait_halt:
        cmp     dword ptr [ebx+W_ABORT], 0
        jne     wait_loop
        cmp     dword ptr [edi+SLOT_PAUSE], 0
        jne     wait_hlt
        cmp     esi, [edi+SLOT_SIGNAL]
        jne     wait_loop
        cmp     dword ptr [edi+SLOT_STOP], 0
        jne     wait_loop
wait_hlt:
        hlt
wait_halted:
        inc     dword ptr [ebx+W_WAKES]
        jmp     wait_loop

wait_over:
        mov     dword ptr [edi+SLOT_SLEEPING], 0
        push    0
        push    ebx
        call    dword ptr [ebx+W_WAITING] ; 0: paused or ended meanwhile
        add     esp, 8
        test    eax, eax
        jz      wait_loop
        mov     eax, [edi+SLOT_STOP]
        mov     [ebp+8+28], eax         ; EAX of the PUSHAD
        mov     eax, [ebx+W_JOB_CR3]
        mov     cr3, eax
        mov     dword ptr [ebx+W_IN_JOB], 1
        pop     es
        pop     ds
        popad
        iretd
wait_ended:
        mov     dword ptr [edi+SLOT_SLEEPING], 0
        mov     eax, [ebx+W_ABORT]
        mov     [ebx+W_RESULT], eax
        jmp     job_end

; The memory type settings again, if core 0's have changed. Only between jobs, or
; in a core thread's wait. Keeps EBX, ESI, EDI and EBP.
new_settings:
        mov     edx, [ebx+W_SHARED]
        mov     eax, [edx+S_GENERATION]
        cmp     eax, [ebx+W_SETTINGS_SEEN]
        je      new_settings_done
        push    eax
        push    esi
        push    edi
        push    ebp
        call    match_settings
        pop     ebp
        pop     edi
        pop     esi
        pop     dword ptr [ebx+W_SETTINGS_SEEN]
new_settings_done:
        ret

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

; Vector 2. Sent to wake a halted worker, or to end the job it runs. An NMI is
; held back until the next IRET, so every way out of here has one.
nmi:
        push    eax
        push    ebx
        push    ecx
        push    ds
        mov     ax, DATA0
        mov     ds, ax
        mov     ebx, esp
        and     ebx, 0FFFFC000h
        inc     dword ptr [ebx+W_NMIS_SEEN]
        call    nmi_here
nmi_here:
        pop     ecx
        sub     ecx, offset nmi_here    ; where this code was copied to
        mov     eax, [ebx+W_ABORT]
        test    eax, eax
        jz      nmi_wake
        cmp     dword ptr [ebx+W_IN_JOB], 0
        je      nmi_wake
        mov     [ebx+W_RESULT], eax
        mov     eax, [esp+16]
        mov     [ebx+W_EIP], eax        ; where it was, for the report
        lea     esp, [ebx+W_SIZE]
        push    2
        push    8
        lea     eax, [ecx+offset job_end]
        push    eax
        iretd
nmi_wake:
        cmp     dword ptr [esp+20], 8   ; CS
        jne     nmi_done
        mov     eax, [esp+16]           ; EIP
        sub     eax, ecx
        cmp     eax, offset halt_check
        jb      nmi_not_idle
        cmp     eax, offset halt_woken
        jae     nmi_not_idle
        lea     eax, [ecx+offset idle]
        mov     [esp+16], eax
        jmp     nmi_done
nmi_not_idle:
        cmp     eax, offset wait_halt
        jb      nmi_done
        cmp     eax, offset wait_halted
        jae     nmi_done
        lea     eax, [ecx+offset wait_loop]
        mov     [esp+16], eax
nmi_done:
        pop     ds
        pop     ecx
        pop     ebx
        pop     eax
        iretd

; Vector 8 comes through a task gate, because a ring 0 job may have run out of
; stack. EBX was set by the driver. Goes back to the worker's normal task.
double_fault:
        add     esp, 4                  ; error code
        clts                            ; a task switch makes x87 use fault
        mov     eax, [ebx+W_TSS+TSS_EIP]
        mov     [ebx+W_EIP], eax
        mov     eax, cr2
        mov     [ebx+W_CR2], eax
        mov     dword ptr [ebx+W_VECTOR], 8
        mov     dword ptr [ebx+W_ERROR], 0
        mov     edx, [ebx+W_SHARED]
        mov     ecx, [ebx+W_TR]
        and     dword ptr [edx+ecx+4], not 200h  ; neither task is busy
        and     dword ptr [edx+ecx+12], not 200h
        ltr     cx
        pushfd
        and     dword ptr [esp], not 4000h       ; not a nested task
        popfd
        push    2                       ; IRET, because an NMI may have led here
        push    8                       ; and the next ones wait for that
        call    double_here
double_here:
        add     dword ptr [esp], offset fault_known - offset double_here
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

; A job that faults is over and the worker goes on. A fault in the driver's own
; code stops the worker; the driver starts the core again from outside.
fault_common:
        mov     ax, DATA0
        mov     ds, ax
        mov     es, ax
        mov     ebx, esp
        and     ebx, 0FFFFC000h
        pop     dword ptr [ebx+W_VECTOR]
        pop     dword ptr [ebx+W_ERROR]
        pop     dword ptr [ebx+W_EIP]
        mov     eax, cr2
        mov     [ebx+W_CR2], eax
fault_known:
        cmp     dword ptr [ebx+W_IN_JOB], 0
        je      fault_stop
        mov     dword ptr [ebx+W_RESULT], RESULT_FAULT
        jmp     job_end
fault_stop:
        mov     dword ptr [ebx+W_STATE], STATE_FAULTED
fault_halt:
        cli
        hlt
        jmp     fault_halt
CODE32 ends
end
