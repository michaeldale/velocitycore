; VELCORE.VXD: the VelocityCore driver. Phase 1 version: it starts, wakes and
; stops cores when the test tool asks, and stops them when Windows does.
;
; This file is the way in and out; src\vxd\cores.c does the work.
; Configuration Manager loads the driver for a root-enumerated device (INF: DevLoader=*CONFIGMG, DeviceDriver=VELCORE.VXD),
; or a program loads it with CreateFile. It counts what it was asked to do, so
; tools\diag\vcstat.c can show what Device Manager did.

.386p

.xlist
include VMM.INC
include VWIN32.INC
include CONFIGMG.INC
.list

Declare_Virtual_Device VELCORE, 0, 1, VELCORE_Control, \
                       Undefined_Device_ID, Undefined_Init_Order, , ,

VELCORE_DIOC_STATE equ 1            ; out: the block at velcore_state

VxD_LOCKED_DATA_SEG
include VCBUILD.INC                 ; velcore_build_text, VELCORE_VERSION

; Keep in step with struct velcore_state in include\velocitycore\phase0.h.
velcore_state       label dword
                    dd velcore_state_end - velcore_state
                    dd VELCORE_VERSION      ; major shl 16 + minor shl 8 + patch
velcore_dynamic     dd 0            ; loaded dynamically. CONFIGMG does so at boot too
velcore_devnodes    dd 0            ; PNP_NEW_DEVNODE messages
velcore_load_type   dd 0            ; DLVXD_LOAD_* of the last one
velcore_register    dd -1           ; result of registering as its driver
velcore_starts      dd 0            ; CONFIG_START
velcore_stops       dd 0            ; CONFIG_STOP
velcore_removes     dd 0            ; CONFIG_REMOVE
velcore_shutdowns   dd 0            ; CONFIG_SHUTDOWN
velcore_last        dd -1           ; last configuration function, any kind
velcore_active      dd 0            ; 1 between a start and a stop
velcore_state_end   label dword
VxD_LOCKED_DATA_ENDS

VxD_LOCKED_CODE_SEG

extrn _velcore_cores_stop:near
extrn _velcore_cores_control:near

; Windows services for cores.c. cdecl, as declared in cores.h.

; (pages, last physical page allowed, &physical, &handle): linear address or 0.
public _velcore_allocate
_velcore_allocate proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    VMMCall _PageAllocate, <dword ptr [ebp+8], PG_SYS, 0, 0, 1, dword ptr [ebp+12], \
        dword ptr [ebp+16], PAGEUSEALIGN + PAGECONTIG + PAGEFIXED + PAGEZEROINIT>
    mov     ecx, [ebp+20]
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
_velcore_allocate endp

public _velcore_free
_velcore_free proc near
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
_velcore_free endp

public _velcore_map_physical
_velcore_map_physical proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
    VMMCall _MapPhysToLinear, <dword ptr [ebp+8], dword ptr [ebp+12], 0>
    cmp     eax, -1
    jne     short Map_Done
    xor     eax, eax
Map_Done:
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
_velcore_map_physical endp

public _velcore_milliseconds
_velcore_milliseconds proc near
    VMMCall Get_System_Time
    ret
_velcore_milliseconds endp

BeginProc VELCORE_Dynamic_Init
    mov     [velcore_dynamic], 1
    clc
    ret
EndProc VELCORE_Dynamic_Init

; Unloading, shutting down, restarting or leaving for MS-DOS mode. The memory
; the cores use is about to belong to something else.
BeginProc VELCORE_Dynamic_Exit
    call    _velcore_cores_stop
    clc
    ret
EndProc VELCORE_Dynamic_Exit

; EBX = devnode, EDX = load type. Returns a CONFIGRET in EAX.
BeginProc VELCORE_New_Devnode
    inc     [velcore_devnodes]
    mov     [velcore_load_type], edx
    cmp     edx, DLVXD_LOAD_DRIVER
    jne     short VELCORE_New_Wrong_Type
    VxDCall _CONFIGMG_Register_Device_Driver, \
            <ebx, OFFSET32 VELCORE_Config_Handler, 0, \
             CM_REGISTER_DEVICE_DRIVER_DISABLEABLE + CM_REGISTER_DEVICE_DRIVER_REMOVABLE>
    mov     [velcore_register], eax
    ret
VELCORE_New_Wrong_Type:
    mov     eax, CR_INVALID_LOAD_TYPE
    ret
EndProc VELCORE_New_Devnode

; CONFIGRET cdecl (function, subfunction, devnode, reference, flags)
BeginProc VELCORE_Config_Handler
    mov     ecx, [esp+4]
    mov     [velcore_last], ecx
    cmp     ecx, CONFIG_START
    je      short VELCORE_Config_Start
    cmp     ecx, CONFIG_STOP
    je      short VELCORE_Config_Stop
    cmp     ecx, CONFIG_REMOVE
    je      short VELCORE_Config_Remove
    cmp     ecx, CONFIG_SHUTDOWN
    je      short VELCORE_Config_Shutdown
    cmp     ecx, CONFIG_TEST
    je      short VELCORE_Config_Ok
    mov     eax, CR_DEFAULT
    ret
VELCORE_Config_Start:
    inc     [velcore_starts]
    mov     [velcore_active], 1
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Stop:
    call    _velcore_cores_stop
    inc     [velcore_stops]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Remove:
    call    _velcore_cores_stop
    inc     [velcore_removes]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Shutdown:
    call    _velcore_cores_stop
    inc     [velcore_shutdowns]
VELCORE_Config_Ok:
    mov     eax, CR_SUCCESS
    ret
EndProc VELCORE_Config_Handler

; ESI -> DIOCParams. EAX = 0 on success, or a Win32 error code.
BeginProc VELCORE_DeviceIoControl
    mov     ecx, [esi.dwIoControlCode]
    cmp     ecx, DIOC_OPEN
    je      short VELCORE_Dioc_Ok
    cmp     ecx, DIOC_CLOSEHANDLE
    je      short VELCORE_Dioc_Ok
    cmp     ecx, VELCORE_DIOC_STATE
    jne     short VELCORE_Dioc_Cores

    mov     ecx, velcore_state_end - velcore_state
    cmp     [esi.cbOutBuffer], ecx
    jb      short VELCORE_Dioc_Small
    mov     edx, [esi.lpcbBytesReturned]
    test    edx, edx
    jz      short VELCORE_Dioc_Copy
    mov     [edx], ecx
VELCORE_Dioc_Copy:
    push    esi
    push    edi
    mov     edi, [esi.lpvOutBuffer]
    mov     esi, OFFSET32 velcore_state
    cld
    rep movsb
    pop     edi
    pop     esi
VELCORE_Dioc_Ok:
    xor     eax, eax
    ret
VELCORE_Dioc_Small:
    mov     eax, 122                ; ERROR_INSUFFICIENT_BUFFER
    ret
VELCORE_Dioc_Cores:
    push    ebx
    push    edi
    push    0                       ; bytes returned
    mov     edx, esp
    push    edx
    push    [esi.cbOutBuffer]
    push    [esi.lpvOutBuffer]
    push    [esi.cbInBuffer]
    push    [esi.lpvInBuffer]
    push    ecx
    call    _velcore_cores_control
    add     esp, 24
    pop     ecx
    mov     edx, [esi.lpcbBytesReturned]
    test    edx, edx
    jz      short VELCORE_Dioc_Cores_Done
    mov     [edx], ecx
VELCORE_Dioc_Cores_Done:
    pop     edi
    pop     ebx
    ret
EndProc VELCORE_DeviceIoControl

Begin_Control_Dispatch VELCORE
    Control_Dispatch Sys_Dynamic_Device_Init, VELCORE_Dynamic_Init
    Control_Dispatch Sys_Dynamic_Device_Exit, VELCORE_Dynamic_Exit
    Control_Dispatch System_Exit, VELCORE_Dynamic_Exit
    Control_Dispatch PNP_New_Devnode, VELCORE_New_Devnode
    Control_Dispatch W32_DeviceIoControl, VELCORE_DeviceIoControl
End_Control_Dispatch VELCORE

VxD_LOCKED_CODE_ENDS

end
