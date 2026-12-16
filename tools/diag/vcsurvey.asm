; VCSURVEY.VXD: read-only helper for VCSURVEY.EXE. Loaded while the survey runs
; and unloaded after it; never installed.
;
; It reads physical memory and a fixed set of registers. It writes no hardware
; register. It is a test tool: letting any program read physical memory has no
; place in the real driver.

.586p

.xlist
include VMM.INC
include VWIN32.INC
.list

Declare_Virtual_Device VCSURVEY, 0, 1, VCSURVEY_Control, \
                       Undefined_Device_ID, Undefined_Init_Order, , ,

CODE_READ           equ 1
CODE_REGISTERS      equ 2

HAVE_APIC           equ 1
HAVE_MTRR           equ 2
HAVE_PAT            equ 4
HAVE_APIC_REGISTERS equ 8

VxD_LOCKED_DATA_SEG
; Keep in step with struct vcsurvey_registers in velocitycore\phase0.h.
survey_registers    label dword
s_have              dd 0
s_cr0               dd 0
s_cr3               dd 0
s_cr4               dd 0
s_apic              dd 2 dup (0)
s_pat               dd 2 dup (0)
s_mtrr_cap          dd 2 dup (0)
s_mtrr_default      dd 2 dup (0)
s_mtrr              dd 32 dup (0)
s_apic_id           dd 0
s_apic_version      dd 0
s_apic_spurious     dd 0
s_apic_lint0        dd 0
s_apic_lint1        dd 0
survey_registers_end label dword
VxD_LOCKED_DATA_ENDS

VxD_LOCKED_CODE_SEG

; Only registers CPUID says exist are read: a missing MSR faults in ring 0.
BeginProc Survey_Read_Registers
    pushad
    mov     [s_have], 0
    mov     eax, cr0
    mov     [s_cr0], eax
    mov     eax, cr3
    mov     [s_cr3], eax

    mov     eax, 1
    cpuid
    mov     edi, edx                ; feature bits
    mov     eax, cr4
    mov     [s_cr4], eax
    test    edi, 20h                ; bit 5: MSRs
    jz      Survey_Registers_Done

    test    edi, 200h               ; bit 9: local APIC. It reads 0 when
    jnz     short Survey_Apic       ; Windows has switched the APIC off, so
                                    ; family 6 and up is accepted as well.
    mov     eax, 1
    cpuid
    shr     eax, 8
    and     eax, 15
    cmp     eax, 6
    jb      Survey_No_Apic
Survey_Apic:
    mov     ecx, 1Bh
    rdmsr
    mov     [s_apic], eax
    mov     [s_apic+4], edx
    or      [s_have], HAVE_APIC
    ; Its registers are in memory only while it is on (bit 11) and not in
    ; x2APIC mode (bit 10). Each must be read as one aligned dword.
    mov     ecx, eax
    and     ecx, 0C00h
    cmp     ecx, 800h
    jne     short Survey_No_Apic
    and     eax, 0FFFFF000h
    VMMCall _MapPhysToLinear, <eax, 1000h, 0>
    cmp     eax, -1
    je      short Survey_No_Apic
    mov     ecx, [eax+20h]
    mov     [s_apic_id], ecx
    mov     ecx, [eax+30h]
    mov     [s_apic_version], ecx
    mov     ecx, [eax+0F0h]
    mov     [s_apic_spurious], ecx
    mov     ecx, [eax+350h]
    mov     [s_apic_lint0], ecx
    mov     ecx, [eax+360h]
    mov     [s_apic_lint1], ecx
    or      [s_have], HAVE_APIC_REGISTERS
Survey_No_Apic:
    test    edi, 10000h             ; bit 16: PAT
    jz      short Survey_No_Pat
    mov     ecx, 277h
    rdmsr
    mov     [s_pat], eax
    mov     [s_pat+4], edx
    or      [s_have], HAVE_PAT
Survey_No_Pat:
    test    edi, 1000h              ; bit 12: MTRRs
    jz      short Survey_Registers_Done
    mov     ecx, 0FEh
    rdmsr
    mov     [s_mtrr_cap], eax
    mov     [s_mtrr_cap+4], edx
    mov     esi, eax
    and     esi, 0FFh               ; variable ranges, two MSRs each
    cmp     esi, 8
    jbe     short Survey_Mtrr_Count
    mov     esi, 8
Survey_Mtrr_Count:
    add     esi, esi
    mov     ecx, 2FFh
    rdmsr
    mov     [s_mtrr_default], eax
    mov     [s_mtrr_default+4], edx
    xor     ebx, ebx
Survey_Mtrr_Next:
    cmp     ebx, esi
    jae     short Survey_Mtrr_Done
    lea     ecx, [ebx+200h]
    rdmsr
    mov     [s_mtrr+ebx*8], eax
    mov     [s_mtrr+ebx*8+4], edx
    inc     ebx
    jmp     short Survey_Mtrr_Next
Survey_Mtrr_Done:
    or      [s_have], HAVE_MTRR
Survey_Registers_Done:
    popad
    ret
EndProc Survey_Read_Registers

; ESI -> DIOCParams. EAX = 0 on success, or a Win32 error code.
BeginProc VCSURVEY_DeviceIoControl
    push    ebx
    push    esi
    push    edi
    mov     ebx, esi
    mov     ecx, [ebx.dwIoControlCode]
    cmp     ecx, DIOC_OPEN
    je      Survey_Ok
    cmp     ecx, DIOC_CLOSEHANDLE
    je      Survey_Ok
    cmp     ecx, CODE_READ
    je      short Survey_Read
    cmp     ecx, CODE_REGISTERS
    jne     Survey_Bad

    call    Survey_Read_Registers
    mov     ecx, survey_registers_end - survey_registers
    cmp     [ebx.cbOutBuffer], ecx
    jb      Survey_Bad
    mov     esi, OFFSET32 survey_registers
    jmp     short Survey_Copy

Survey_Read:
    cmp     [ebx.cbInBuffer], 4
    jb      short Survey_Bad
    mov     ecx, [ebx.cbOutBuffer]
    test    ecx, ecx
    jz      short Survey_Bad
    cmp     ecx, 1000h
    ja      short Survey_Bad
    mov     esi, [ebx.lpvInBuffer]
    mov     esi, [esi]
    ; The mapping cannot be freed on Windows 98. The survey makes a few dozen.
    VMMCall _MapPhysToLinear, <esi, ecx, 0>
    cmp     eax, -1
    je      short Survey_Bad
    mov     esi, eax
    mov     ecx, [ebx.cbOutBuffer]

Survey_Copy:
    mov     edi, [ebx.lpvOutBuffer]
    mov     edx, [ebx.lpcbBytesReturned]
    test    edx, edx
    jz      short Survey_Copy_Bytes
    mov     [edx], ecx
Survey_Copy_Bytes:
    cld
    rep movsb
Survey_Ok:
    xor     eax, eax
    jmp     short Survey_Return
Survey_Bad:
    mov     eax, 87                 ; ERROR_INVALID_PARAMETER
Survey_Return:
    pop     edi
    pop     esi
    pop     ebx
    ret
EndProc VCSURVEY_DeviceIoControl

BeginProc VCSURVEY_Nothing
    clc
    ret
EndProc VCSURVEY_Nothing

Begin_Control_Dispatch VCSURVEY
    Control_Dispatch Sys_Dynamic_Device_Init, VCSURVEY_Nothing
    Control_Dispatch Sys_Dynamic_Device_Exit, VCSURVEY_Nothing
    Control_Dispatch W32_DeviceIoControl, VCSURVEY_DeviceIoControl
End_Control_Dispatch VCSURVEY

VxD_LOCKED_CODE_ENDS

end
