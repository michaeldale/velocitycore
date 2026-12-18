; VCTESTD.VXD: a test driver that uses VELCORE.VXD the way a network or display
; driver would. tools\diag\vctestd.c does the work; VCTEST.EXE loads it.

.386p

.xlist
include VMM.INC
include VWIN32.INC
.list

Declare_Virtual_Device VCTESTD, 0, 1, VCTESTD_Control, \
                       Undefined_Device_ID, Undefined_Init_Order, , ,

VxD_LOCKED_DATA_SEG
velcore_name    db 'VELCORE '
VxD_LOCKED_DATA_ENDS

VxD_LOCKED_CODE_SEG

public test_code_start
test_code_start label byte

extrn _vctestd_start:near
extrn _vctestd_stop:near
extrn _vctestd_result:near
extrn _vctestd_pat:near
extrn _vctestd_read_pat:near
extrn _vctestd_wc:near

; (pages, &handle): linear address of fixed system pages, or 0.
public _vctestd_allocate
_vctestd_allocate proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    VMMCall _PageAllocate, <dword ptr [ebp+8], PG_SYS, 0, 0, 0, 0FFFFFh, 0, \
        PAGEFIXED + PAGEZEROINIT>
    mov     ecx, [ebp+12]
    mov     [ecx], eax
    test    eax, eax
    jz      short Allocate_Done
    mov     eax, edx
Allocate_Done:
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
_vctestd_allocate endp

public _vctestd_free
_vctestd_free proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    VMMCall _PageFree, <dword ptr [ebp+8], 0>
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
_vctestd_free endp

; (physical page address): a linear address for it, or 0.
public _vctestd_map
_vctestd_map proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    VMMCall _MapPhysToLinear, <dword ptr [ebp+8], 4096, 0>
    cmp     eax, -1
    jne     short Map_Done
    xor     eax, eax
Map_Done:
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
_vctestd_map endp

; The address of VELCORE.VXD's table for other drivers, or 0.
public _vctestd_find
_vctestd_find proc near
    push    ebx
    push    esi
    push    edi
    xor     eax, eax
    mov     edi, OFFSET32 velcore_name
    VMMCall Get_DDB
    xor     eax, eax
    jecxz   short Find_Done
    mov     eax, [ecx.DDB_Reference_Data]
Find_Done:
    pop     edi
    pop     esi
    pop     ebx
    ret
_vctestd_find endp

public _vctestd_page_entry
_vctestd_page_entry proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    push    0
    mov     ecx, esp
    mov     eax, [ebp+8]
    shr     eax, 12
    VMMCall _CopyPageTable, <eax, 1, ecx, 0>
    pop     eax
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
_vctestd_page_entry endp

BeginProc VCTESTD_Exit
    call    _vctestd_stop
    clc
    ret
EndProc VCTESTD_Exit

BeginProc VCTESTD_DeviceIoControl
    mov     ecx, [esi.dwIoControlCode]
    cmp     ecx, 1
    je      short Dioc_Start
    cmp     ecx, 2
    je      short Dioc_Result
    cmp     ecx, 3
    je      short Dioc_Pat
    cmp     ecx, 4
    je      short Dioc_Read_Pat
    cmp     ecx, 5
    je      short Dioc_Wc
    xor     eax, eax
    ret
Dioc_Start:
    call    _vctestd_start
    xor     eax, eax
    ret
Dioc_Pat:
    mov     eax, [esi.lpvInBuffer]
    push    dword ptr [eax]
    call    _vctestd_pat
    add     esp, 4
    xor     eax, eax
    ret
Dioc_Read_Pat:
    push    [esi.lpvOutBuffer]
    call    _vctestd_read_pat
    add     esp, 4
    xor     eax, eax
    ret
Dioc_Wc:
    xor     eax, eax
    cmp     [esi.cbOutBuffer], 64
    jb      short Dioc_Wc_Small
    push    [esi.lpvOutBuffer]
    call    _vctestd_wc
    add     esp, 4
    xor     eax, eax
    ret
Dioc_Wc_Small:
    mov     eax, 122                ; ERROR_INSUFFICIENT_BUFFER
    ret
Dioc_Result:
    push    [esi.cbOutBuffer]
    push    [esi.lpvOutBuffer]
    call    _vctestd_result
    add     esp, 8
    xor     eax, eax
    ret
EndProc VCTESTD_DeviceIoControl

Begin_Control_Dispatch VCTESTD
    Control_Dispatch Sys_Dynamic_Device_Exit, VCTESTD_Exit
    Control_Dispatch W32_DeviceIoControl, VCTESTD_DeviceIoControl
End_Control_Dispatch VCTESTD

VxD_LOCKED_CODE_ENDS

end
