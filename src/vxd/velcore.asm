; VELCORE.VXD: the VelocityCore driver.
;
; This file is the way in and out, and the Windows services the C code uses.
; src\vxd\cores.c starts and stops cores, and jobs.c runs programs' work on them.
; Configuration Manager loads the driver for a root-enumerated device (INF: DevLoader=*CONFIGMG, DeviceDriver=VELCORE.VXD),
; or a program loads it with CreateFile. It counts what it was asked to do, so
; tools\diag\vcstat.c can show what Device Manager did.

.386p

.xlist
include VMM.INC
include VWIN32.INC
include CONFIGMG.INC
include REGDEF.INC
include VPOWERD.INC
.list

extrn velcore_table:dword          ; for other VxDs, include\velocitycore\driver.h

; The workers run C code of this driver, so its pages are mapped for them.
; This file and src\vxd\begin.asm are linked first, end.asm last.
VxD_LOCKED_CODE_SEG
velcore_code_start  label byte
VxD_LOCKED_CODE_ENDS

extrn velcore_data_start:byte
extrn velcore_code_end:byte
extrn velcore_data_end:byte

Declare_Virtual_Device VELCORE, 0, 1, VELCORE_Control, \
                       Undefined_Device_ID, Undefined_Init_Order, , , velcore_table

VELCORE_DIOC_STATE equ 1            ; out: the block at velcore_state
VC_DIOC_OPEN       equ 32           ; this and above: include\velocitycore\driver.h

VxD_LOCKED_DATA_SEG
include VCBUILD.INC                 ; VELCORE_VERSION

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
; "VelocityCore 0.1.0 <commit>", zeros after: which build this is. A build from
; changed files has the time it was made in it, so no two builds share one.
velcore_build_text  label byte
include VCBTEXT.INC                 ; 64 bytes, from build.ps1
velcore_state_end   label dword

public velcore_image
velcore_image      dd OFFSET32 velcore_code_start, OFFSET32 velcore_code_end
                    dd OFFSET32 velcore_data_start, OFFSET32 velcore_data_end
velcore_mutex       dd 0
velcore_power_on    dd 0            ; 1: the power handler is registered
velcore_settings    db 'Software\VelocityCore', 0    ; panel.h
                    align 4
public velcore_device_stopped
velcore_device_stopped dd 0         ; disabled or removed: do not start cores
VxD_LOCKED_DATA_ENDS

VxD_LOCKED_CODE_SEG

extrn _velcore_cores_stop:near
extrn _velcore_cores_control:near
extrn _velcore_jobs_control:near
extrn _velcore_jobs_close_handle:near
extrn _velcore_jobs_tick:near
extrn _velcore_jobs_unload:near
extrn _velcore_jobs_power:near

; A cdecl function of N doublewords that calls one service, and keeps EBX, ESI
; and EDI. The service finds the arguments at [ebp+8].
Service_Begin macro Name
public Name
Name proc near
    push    ebp
    mov     ebp, esp
    push    ebx
    push    esi
    push    edi
endm
Service_End macro Name
    pop     edi
    pop     esi
    pop     ebx
    pop     ebp
    ret
Name endp
endm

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

; (pages, &handle): linear address or 0. Fixed, but not in one piece.
Service_Begin _velcore_allocate_apart
    VMMCall _PageAllocate, <dword ptr [ebp+8], PG_SYS, 0, 0, 0, 0FFFFFh, 0, PAGEFIXED + PAGEZEROINIT>
    mov     ecx, [ebp+12]
    mov     [ecx], eax
    test    eax, eax
    jz      short Allocate_Apart_Done
    mov     eax, edx
Allocate_Apart_Done:
Service_End _velcore_allocate_apart

Service_Begin _velcore_free
    VMMCall _PageFree, <dword ptr [ebp+8], 0>
Service_End _velcore_free

; (first page, pages): lets ring 3 read and write them.
Service_Begin _velcore_let_programs_use
    VMMCall _PageModifyPermissions, <dword ptr [ebp+8], dword ptr [ebp+12], -1, \
        PC_USER + PC_WRITEABLE>
Service_End _velcore_let_programs_use

Service_Begin _velcore_map_physical
    VMMCall _MapPhysToLinear, <dword ptr [ebp+8], dword ptr [ebp+12], 0>
    cmp     eax, -1
    jne     short Map_Done
    xor     eax, eax
Map_Done:
Service_End _velcore_map_physical

; (first page, pages), in the memory of the current program. 0: could not.
Service_Begin _velcore_lock_pages
    VMMCall _LinPageLock, <dword ptr [ebp+8], dword ptr [ebp+12], 0>
Service_End _velcore_lock_pages

Service_Begin _velcore_unlock_pages
    VMMCall _LinPageUnLock, <dword ptr [ebp+8], dword ptr [ebp+12], 0>
Service_End _velcore_unlock_pages

; (first page, pages, &entries): the processor's page table entries.
Service_Begin _velcore_page_entries
    VMMCall _CopyPageTable, <dword ptr [ebp+8], dword ptr [ebp+12], dword ptr [ebp+16], 0>
    mov     eax, 1
Service_End _velcore_page_entries

; (page): marks a locked page as changed. The lock is counted.
Service_Begin _velcore_mark_changed
    VMMCall _LinPageLock, <dword ptr [ebp+8], 1, PAGEMARKDIRTY>
    test    eax, eax
    jz      short Mark_Done
    VMMCall _LinPageUnLock, <dword ptr [ebp+8], 1, 0>
Mark_Done:
Service_End _velcore_mark_changed

Service_Begin _velcore_enter
    VMMCall _EnterMutex, <velcore_mutex, BLOCK_SVC_INTS>
Service_End _velcore_enter

Service_Begin _velcore_leave
    VMMCall _LeaveMutex, <velcore_mutex>
Service_End _velcore_leave

; (milliseconds): a handle, or 0.
Service_Begin _velcore_tick_after
    mov     eax, [ebp+8]
    xor     edx, edx
    mov     esi, OFFSET32 VELCORE_Tick
    VMMCall Set_Global_Time_Out
    mov     eax, esi
Service_End _velcore_tick_after

; (name of eight letters): 1 if a VxD with that name is loaded.
Service_Begin _velcore_driver_loaded
    xor     eax, eax
    mov     edi, [ebp+8]
    VMMCall Get_DDB
    xor     eax, eax
    test    ecx, ecx
    setnz   al
Service_End _velcore_driver_loaded

; Without VPOWERD, as in Windows 95 with no power management, nothing sleeps.
Service_Begin _velcore_watch_power
    cmp     [velcore_power_on], 0
    jne     short Watch_Done
    VxDCall _VPOWERD_Get_Version
    jc      short Watch_Done
    VxDCall _VPOWERD_Register_Power_Handler, <OFFSET32 VELCORE_Power, 80000000h> ; PHPL_UNKNOWN
    test    eax, eax                ; PR_SUCCESS
    jnz     short Watch_Done
    mov     [velcore_power_on], 1
Watch_Done:
Service_End _velcore_watch_power

; POWERRET cdecl (function, flags). Windows still works in both phases of going
; to sleep, and again in phase 1 of waking. A forced sleep begins with phase 2:
; seen on 98 SE in VMware, which sent 1, 0Bh, 4, 5.
BeginProc VELCORE_Power
    mov     eax, [esp+4]
    cmp     eax, 1                  ; PF_SUSPEND_PHASE1 and 2
    mov     ecx, 0
    jbe     short Power_Tell
    mov     ecx, 1
    cmp     eax, 5                  ; PF_RESUME_PHASE1
    jne     short Power_Done
Power_Tell:
    push    ebx
    push    esi
    push    edi
    push    ecx                     ; 1: awake
    call    _velcore_jobs_power
    add     esp, 4
    pop     edi
    pop     esi
    pop     ebx
Power_Done:
    xor     eax, eax
    ret
EndProc VELCORE_Power

; (name): a doubleword from the settings, or 0.
Service_Begin _velcore_setting
    sub     esp, 16                 ; key, type, size, value
    mov     ebx, esp
    VMMCall _RegOpenKey, <HKEY_LOCAL_MACHINE, OFFSET32 velcore_settings, ebx>
    xor     ecx, ecx
    test    eax, eax
    jnz     short Setting_Done
    mov     dword ptr [ebx+8], 4
    lea     ecx, [ebx+4]
    lea     edx, [ebx+12]
    lea     esi, [ebx+8]
    VMMCall _RegQueryValueEx, <[ebx], [ebp+8], 0, ecx, edx, esi>
    push    eax
    VMMCall _RegCloseKey, <[ebx]>
    pop     eax
    xor     ecx, ecx
    test    eax, eax
    jnz     short Setting_Done
    cmp     dword ptr [ebx+4], REG_DWORD
    jne     short Setting_Done
    mov     ecx, [ebx+12]
Setting_Done:
    mov     eax, ecx
    add     esp, 16
Service_End _velcore_setting

Service_Begin _velcore_tick_cancel
    mov     esi, [ebp+8]
    VMMCall Cancel_Time_Out
Service_End _velcore_tick_cancel

BeginProc VELCORE_Tick
    pushad
    cld
    call    _velcore_jobs_tick
    popad
    ret
EndProc VELCORE_Tick

public _velcore_version
_velcore_version proc near
    mov     eax, VELCORE_VERSION
    ret
_velcore_version endp

public _velcore_milliseconds
_velcore_milliseconds proc near
    VMMCall Get_System_Time
    ret
_velcore_milliseconds endp

BeginProc VELCORE_Dynamic_Init
    mov     [velcore_dynamic], 1
    VMMCall _CreateMutex, <0, MUTEX_MUST_COMPLETE>
    mov     [velcore_mutex], eax
    cmp     eax, 1                  ; carry, so not loaded, if there is none
    ret
EndProc VELCORE_Dynamic_Init

; Unloading. The memory the cores use is about to belong to something else.
BeginProc VELCORE_Dynamic_Exit
    call    _velcore_cores_stop
    call    _velcore_jobs_unload
    cmp     [velcore_power_on], 0
    je      short Exit_No_Power
    VxDCall _VPOWERD_Deregister_Power_Handler, <OFFSET32 VELCORE_Power>
Exit_No_Power:
    VMMCall _DestroyMutex, <velcore_mutex>
    clc
    ret
EndProc VELCORE_Dynamic_Exit

; Shutting down, restarting or leaving for MS-DOS mode.
BeginProc VELCORE_System_Exit
    call    _velcore_cores_stop
    clc
    ret
EndProc VELCORE_System_Exit

; For Device Manager, while programs may be using the driver.
BeginProc VELCORE_Stop_Safely
    call    _velcore_enter
    call    _velcore_cores_stop
    call    _velcore_leave
    ret
EndProc VELCORE_Stop_Safely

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
    mov     [velcore_device_stopped], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Stop:
    mov     [velcore_device_stopped], 1
    call    VELCORE_Stop_Safely
    inc     [velcore_stops]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Remove:
    mov     [velcore_device_stopped], 1
    call    VELCORE_Stop_Safely
    inc     [velcore_removes]
    mov     [velcore_active], 0
    jmp     short VELCORE_Config_Ok
VELCORE_Config_Shutdown:
    call    VELCORE_Stop_Safely
    inc     [velcore_shutdowns]
VELCORE_Config_Ok:
    mov     eax, CR_SUCCESS
    ret
EndProc VELCORE_Config_Handler

; ESI -> DIOCParams. EAX = 0 on success, or a Win32 error code.
BeginProc VELCORE_DeviceIoControl
    mov     ecx, [esi.dwIoControlCode]
    cmp     ecx, DIOC_OPEN
    je      short VELCORE_Dioc_Ok   ; a program becomes a client by VC_DIOC_OPEN
    cmp     ecx, DIOC_CLOSEHANDLE
    je      VELCORE_Dioc_Close
    cmp     ecx, VC_DIOC_OPEN
    jae     VELCORE_Dioc_Jobs
    cmp     ecx, VELCORE_DIOC_STATE
    jne     short VELCORE_Dioc_Cores

    ; Programs built before the build text was added ask for the first 48
    ; bytes only, and get them.
    mov     ecx, velcore_state_end - velcore_state
    cmp     [esi.cbOutBuffer], ecx
    jae     short VELCORE_Dioc_Whole
    mov     ecx, velcore_build_text - velcore_state
    cmp     [esi.cbOutBuffer], ecx
    jb      short VELCORE_Dioc_Small
VELCORE_Dioc_Whole:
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
VELCORE_Dioc_Jobs:
    push    ebx
    push    edi
    push    0                       ; bytes returned
    mov     edx, esp
    push    [esi.tagProcess]
    push    [esi.hDevice]
    push    edx
    push    [esi.cbOutBuffer]
    push    [esi.lpvOutBuffer]
    push    [esi.cbInBuffer]
    push    [esi.lpvInBuffer]
    push    ecx
    call    _velcore_jobs_control
    add     esp, 32
    pop     ecx
    mov     edx, [esi.lpcbBytesReturned]
    test    edx, edx
    jz      short VELCORE_Dioc_Jobs_Done
    mov     [edx], ecx
VELCORE_Dioc_Jobs_Done:
    pop     edi
    pop     ebx
    ret
; Also sent when a program ends without closing its handle.
VELCORE_Dioc_Close:
    push    ebx
    push    edi
    push    [esi.tagProcess]
    push    [esi.hDevice]
    call    _velcore_jobs_close_handle
    add     esp, 8
    pop     edi
    pop     ebx
    xor     eax, eax
    ret
EndProc VELCORE_DeviceIoControl

Begin_Control_Dispatch VELCORE
    Control_Dispatch Sys_Dynamic_Device_Init, VELCORE_Dynamic_Init
    Control_Dispatch Sys_Dynamic_Device_Exit, VELCORE_Dynamic_Exit
    Control_Dispatch System_Exit, VELCORE_System_Exit
    Control_Dispatch PNP_New_Devnode, VELCORE_New_Devnode
    Control_Dispatch W32_DeviceIoControl, VELCORE_DeviceIoControl
End_Control_Dispatch VELCORE

VxD_LOCKED_CODE_ENDS

end
