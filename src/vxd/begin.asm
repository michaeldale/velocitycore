; Linked before the C code. Marks the start of the C code's data; see velcore.asm.
.386p
public velcore_data_start
CONST segment dword public use32 'DATA'
velcore_data_start label byte
CONST ends
DGROUP group CONST
end
