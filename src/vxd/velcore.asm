; VELCORE.VXD: the VelocityCore driver. Phase 0 version: it starts no cores.
;
; It only proves the way in and out: Configuration Manager loads it for a
; root-enumerated device (INF: DevLoader=*CONFIGMG, DeviceDriver=VELCORE.VXD),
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
velcore_dynamic     dd 0            ; loaded while Windows was running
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

BeginProc VELCORE_Dynamic_Init
    mov     [velcore_dynamic], 1
    clc
    ret
EndProc VELCORE_Dynamic_Init

; No cores are running and nothing is hooked, so there is nothing to undo.
BeginProc VELCORE_Dynamic_Exit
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
    inc     [velcore_stops]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Remove:
    inc     [velcore_removes]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Shutdown:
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
    jne     short VELCORE_Dioc_Unknown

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
VELCORE_Dioc_Unknown:
    mov     eax, 1                  ; ERROR_INVALID_FUNCTION
    ret
EndProc VELCORE_DeviceIoControl

Begin_Control_Dispatch VELCORE
    Control_Dispatch Sys_Dynamic_Device_Init, VELCORE_Dynamic_Init
    Control_Dispatch Sys_Dynamic_Device_Exit, VELCORE_Dynamic_Exit
    Control_Dispatch PNP_New_Devnode, VELCORE_New_Devnode
    Control_Dispatch W32_DeviceIoControl, VELCORE_DeviceIoControl
End_Control_Dispatch VELCORE

VxD_LOCKED_CODE_ENDS

end
