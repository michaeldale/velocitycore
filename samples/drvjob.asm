; DRVJOB.VXD: the smallest driver that runs work on another core. DRVJOB.EXE
; loads it and asks for one job. tools\diag\vctestd.c is a fuller example.
;
; The driver finds VELCORE.VXD, opens a client, lets the cores reach its code
; and a buffer, starts the job with a callback, and sleeps until the callback.
; If anything on the way is missing, it calls the same function itself.
;
; Build, with the Windows 98 DDK, its bin and bin\win98 in PATH and inc\win98 in
; INCLUDE:
;   ml -coff -DBLD_COFF -DIS_32 -W2 -c -Cx -DMASM6 -Sg drvjob.asm
;   link /VXD /NOD /IGNORE:4078 drvjob.obj /DEF:drvjob.def

.386p

.xlist
include VMM.INC
include VWIN32.INC
.list

Declare_Virtual_Device DRVJOB, 0, 1, DRVJOB_Control, \
                       Undefined_Device_ID, Undefined_Init_Order, , ,

DRVJOB_RUN      equ 1           ; out: the sum, and 1 if a worker made it
WORDS           equ 65536
BUFFER_BYTES    equ WORDS * 4
ERROR_BUSY      equ 170
ERROR_SMALL     equ 122

; From include\velocitycore\driver.h and velcore.h, version 1. It is frozen, so
; these stay right.
VC_API_VERSION  equ 10000h
VC_PENDING      equ 0
VC_DONE         equ 1
VC_ANY_SLOT     equ 0FFFFFFFFh

vc_table struct                 ; vc_driver_table
    t_bytes     dd ?
    t_version   dd ?
    t_open      dd ?
    t_close     dd ?
    t_info      dd ?
    t_alloc     dd ?
    t_free      dd ?
    t_register  dd ?
    t_unregister dd ?
    t_submit    dd ?
vc_table ends

vc_submit struct
    s_bytes     dd ?
    s_slot      dd ?
    s_flags     dd ?
    s_fn        dd ?
    s_arg       dd ?
    s_needs     dd ?
    s_limit_ms  dd ?
    s_x87       dd ?
    s_mxcsr     dd ?
    s_callback  dd ?
    s_reference dd ?
vc_submit ends
SLOT_RESULT     equ 4           ; vc_slot.result

VxD_LOCKED_DATA_SEG
velcore_name    db 'VELCORE '
busy            dd 0            ; one request at a time: what follows is shared
table           dd 0
client          dd 0
buffer          dd 0
physical        dd 0
semaphore       dd 0
outcome         dd 0            ; from the callback
own_buffer      dd 0            ; without VelocityCore
submit          vc_submit <>
reply           dd 16 dup (0)   ; vc_open_reply
VxD_LOCKED_DATA_ENDS

VxD_LOCKED_CODE_SEG

code_start      label byte

; ---- this runs on the other core, or here ----
;
; void __cdecl work(void *arg): fills the buffer and leaves the sum in its first
; word. It uses its argument and its stack only. No VMM services.
work proc near
    push    ebx
    push    edi
    mov     edi, [esp+12]
    mov     ecx, WORDS - 1
    mov     eax, 1
    xor     ebx, ebx
Work_Next:
    imul    eax, eax, 69069
    inc     eax
    mov     [edi+ecx*4], eax
    rol     ebx, 1
    xor     ebx, eax
    dec     ecx
    jnz     short Work_Next
    mov     [edi], ebx
    pop     edi
    pop     ebx
    ret
work endp

code_end        label byte

; ---- the normal processor ----

; void __cdecl done(void *reference, const struct vc_slot *slot). VELCORE calls
; it as a global event, up to 20 ms after the job has ended, however it ended.
done proc near
    push    ebx
    push    esi
    push    edi
    mov     ecx, [esp+20]
    mov     ecx, [ecx+SLOT_RESULT]
    mov     [outcome], ecx
    mov     eax, [semaphore]
    VMMCall Signal_Semaphore
    pop     edi
    pop     esi
    pop     ebx
    ret
done endp

; Gives EAX = 1 if a worker did the work in [buffer]. Whatever happens the client
; is left in [client] and the semaphore in [semaphore], for the caller to close.
; The calls through the table may change EAX, ECX and EDX, as C functions do.
on_worker proc near
    mov     edi, OFFSET32 velcore_name
    mov     eax, Undefined_Device_ID
    VMMCall Get_DDB             ; ECX = 0: VelocityCore is not here
    test    ecx, ecx
    jz      Not_On_Worker
    mov     ebx, [ecx.DDB_Reference_Data]
    test    ebx, ebx
    jz      Not_On_Worker
    mov     [table], ebx

    mov     [reply], 64         ; vc_open_reply.bytes
    push    OFFSET32 reply
    push    OFFSET32 client
    push    VC_API_VERSION
    call    [ebx.vc_table.t_open]
    add     esp, 12
    test    eax, eax
    jnz     No_Client

    push    OFFSET32 physical
    push    OFFSET32 buffer
    push    0
    push    BUFFER_BYTES
    push    [client]
    call    [ebx.vc_table.t_alloc]
    add     esp, 20
    test    eax, eax
    jnz     Not_On_Worker

    push    OFFSET32 code_end - OFFSET32 code_start
    push    OFFSET32 code_start
    push    [client]
    call    [ebx.vc_table.t_register]
    add     esp, 12
    test    eax, eax
    jnz     Not_On_Worker

    xor     ecx, ecx            ; tokens
    VMMCall Create_Semaphore
    jc      Not_On_Worker
    mov     [semaphore], eax

    mov     [submit.s_bytes], size vc_submit
    mov     [submit.s_slot], VC_ANY_SLOT
    mov     [submit.s_fn], OFFSET32 work
    mov     eax, [buffer]
    mov     [submit.s_arg], eax
    mov     [submit.s_limit_ms], 2000 ; ended after this long, and then called back
    mov     [submit.s_x87], 37Fh
    mov     [submit.s_mxcsr], 1F80h
    mov     [submit.s_callback], OFFSET32 done
    push    OFFSET32 submit
    push    [client]
    call    [ebx.vc_table.t_submit]
    add     esp, 8
    cmp     eax, VC_PENDING     ; anything else: no core can take it
    jne     Not_On_Worker

    mov     eax, [semaphore]
    mov     ecx, BLOCK_SVC_INTS or BLOCK_THREAD_IDLE
    VMMCall Wait_Semaphore
    xor     eax, eax
    cmp     [outcome], VC_DONE
    sete    al
    ret
No_Client:
    mov     [client], 0
    mov     [table], 0
Not_On_Worker:
    xor     eax, eax
    ret
on_worker endp

; EDI: two dwords for the answer. EAX: a Win32 error.
run proc near
    push    edi
    call    on_worker
    pop     edi
    mov     [edi+4], eax
    test    eax, eax
    jz      short Run_Here
    mov     eax, [buffer]
    jmp     short Run_Answer
Run_Here:
    push    edi
    VMMCall _HeapAllocate, <BUFFER_BYTES, 0>
    pop     edi
    mov     [own_buffer], eax
    test    eax, eax
    jz      short Run_No_Memory
    push    eax
    call    work
    pop     eax
Run_Answer:
    mov     eax, [eax]
    mov     [edi], eax
    xor     esi, esi
    jmp     short Run_Clean
Run_No_Memory:
    mov     esi, 8              ; ERROR_NOT_ENOUGH_MEMORY
Run_Clean:
    cmp     [own_buffer], 0
    je      short Run_No_Heap
    VMMCall _HeapFree, <[own_buffer], 0>
Run_No_Heap:
    mov     ebx, [table]
    test    ebx, ebx
    jz      short Run_No_Table
    push    [client]            ; frees the buffer as well
    call    [ebx.vc_table.t_close]
    add     esp, 4
Run_No_Table:
    mov     eax, [semaphore]
    test    eax, eax
    jz      short Run_Done
    VMMCall Destroy_Semaphore
Run_Done:
    xor     eax, eax
    mov     [own_buffer], eax
    mov     [table], eax
    mov     [semaphore], eax
    mov     eax, esi
    ret
run endp

BeginProc DRVJOB_DeviceIoControl
    cmp     [esi.dwIoControlCode], DRVJOB_RUN
    je      short Dioc_Run
    xor     eax, eax            ; DIOC_GETVERSION, on loading: accepted
    ret
Dioc_Run:
    mov     eax, ERROR_SMALL
    cmp     [esi.cbOutBuffer], 8
    jb      short Dioc_Return
    mov     eax, 1
    xchg    eax, [busy]
    test    eax, eax
    mov     eax, ERROR_BUSY
    jnz     short Dioc_Return
    push    ebx
    push    esi
    push    edi
    mov     edi, [esi.lpvOutBuffer]
    mov     ebx, [esi.lpcbBytesReturned]
    test    ebx, ebx
    jz      short Dioc_No_Count
    mov     dword ptr [ebx], 8
Dioc_No_Count:
    call    run
    mov     [busy], 0
    pop     edi
    pop     esi
    pop     ebx
Dioc_Return:
    ret
EndProc DRVJOB_DeviceIoControl

Begin_Control_Dispatch DRVJOB
    Control_Dispatch W32_DeviceIoControl, DRVJOB_DeviceIoControl
End_Control_Dispatch DRVJOB

VxD_LOCKED_CODE_ENDS

end
