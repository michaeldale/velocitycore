; Linked last. Marks the end of the driver's code and data; see velcore.asm.
; The segments are those of VMM.INC and of Open Watcom's C compiler.
.386p
public velcore_code_end
public velcore_data_end
_LDATA segment dword public use32 'LCODE'
velcore_code_end label byte
_LDATA ends
_LGROUP group _LDATA
_BSS segment dword public use32 'BSS'
velcore_data_end label byte
_BSS ends
DGROUP group _BSS
end
