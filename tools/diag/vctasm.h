#ifndef VELOCITYCORE_VCTASM_H
#define VELOCITYCORE_VCTASM_H

/* The instructions VCTEST needs, most of them wrong on purpose, for Open Watcom and
 * for GCC (MinGW). */

struct registers {
    vc_u32 flags, cs, fs, gs, esp, x87, mxcsr, tag;
    vc_u32 xmm[4];
};

#ifdef __WATCOMC__

#define BUILT_WITH "Open Watcom"

extern void read_registers(struct registers *r);
#pragma aux read_registers = ".686" ".xmm" \
    "pushfd" "pop [esi]" "xor eax, eax" "mov ax, cs" "mov [esi+4], eax" \
    "mov ax, fs" "mov [esi+8], eax" "mov ax, gs" "mov [esi+12], eax" \
    "fnstcw word ptr [esi+20]" \
    parm [esi] modify [eax];
extern void read_sse(vc_u32 *mxcsr, vc_u32 *xmm);
#pragma aux read_sse = ".686" ".xmm" "stmxcsr [esi]" "movups [edi], xmm3" \
    parm [esi] [edi];
extern void dirty_sse(const vc_u32 *from);
#pragma aux dirty_sse = ".686" ".xmm" "movups xmm3, [esi]" "movups xmm7, [esi]" \
    parm [esi];
extern void set_x87(vc_u32 *control);
#pragma aux set_x87 = "fldcw word ptr [esi]" parm [esi];

extern void do_cli(void);
#pragma aux do_cli = "cli";
extern void do_port(void);
#pragma aux do_port = "in al, 60h" modify [eax];
extern void do_int21(void);
#pragma aux do_int21 = "mov ah, 30h" "int 21h" modify [eax ebx ecx edx];
extern void do_int3(void);
#pragma aux do_int3 = 0xCC;
extern void do_ud2(void);
#pragma aux do_ud2 = 0x0F 0x0B;
extern void do_x87_fault(vc_u32 *control);
#pragma aux do_x87_fault = "fldcw word ptr [esi]" "fldz" "fld1" "fdivrp st(1), st" "fwait" parm [esi];
extern void spoil_segments(void);
#pragma aux spoil_segments = "xor eax, eax" "mov es, ax" "mov ax, ds" "mov fs, ax" \
    "mov gs, ax" modify [eax];
extern vc_u32 fs_now(void);
#pragma aux fs_now = "xor eax, eax" "mov ax, fs" value [eax];
extern vc_u32 call_worker(vc_u32 number);
#pragma aux call_worker = "int 3Eh" parm [eax] value [eax];

#else

#define BUILT_WITH "GCC " __VERSION__

static __inline__ void read_registers(struct registers *r)
{
    __asm__ __volatile__("pushfl\n\tpopl (%0)\n\txorl %%eax, %%eax\n\t"
                         "movw %%cs, %%ax\n\tmovl %%eax, 4(%0)\n\t"
                         "movw %%fs, %%ax\n\tmovl %%eax, 8(%0)\n\t"
                         "movw %%gs, %%ax\n\tmovl %%eax, 12(%0)\n\t"
                         "fnstcw 20(%0)" : : "S"(r) : "eax", "memory", "cc");
}

static __inline__ void read_sse(vc_u32 *mxcsr, vc_u32 *xmm)
{
    __asm__ __volatile__("stmxcsr (%0)\n\tmovups %%xmm3, (%1)" : : "S"(mxcsr), "D"(xmm)
                         : "memory");
}

/* GCC is not told of the registers: nothing here is compiled to use SSE. */
static __inline__ void dirty_sse(const vc_u32 *from)
{
    __asm__ __volatile__("movups (%0), %%xmm3\n\tmovups (%0), %%xmm7" : : "S"(from) : "memory");
}

static __inline__ void set_x87(vc_u32 *control)
{
    __asm__ __volatile__("fldcw (%0)" : : "S"(control) : "memory");
}

static __inline__ void do_cli(void) { __asm__ __volatile__("cli"); }
static __inline__ void do_port(void) { __asm__ __volatile__("inb $0x60, %%al" : : : "eax"); }
static __inline__ void do_int21(void)
{
    __asm__ __volatile__("movb $0x30, %%ah\n\tint $0x21" : : : "eax", "ebx", "ecx", "edx", "cc");
}
static __inline__ void do_int3(void) { __asm__ __volatile__("int3"); }
static __inline__ void do_ud2(void) { __asm__ __volatile__(".byte 0x0F, 0x0B"); }

/* DE F1: Intel's FDIVRP ST(1), ST, 1 / 0. As bytes, because assemblers disagree on
 * the name. */
static __inline__ void do_x87_fault(vc_u32 *control)
{
    __asm__ __volatile__("fldcw (%0)\n\tfldz\n\tfld1\n\t.byte 0xDE, 0xF1\n\tfwait\n\t"
                         "fstp %%st(0)" : : "S"(control) : "memory");
}

static __inline__ void spoil_segments(void)
{
    __asm__ __volatile__("xorl %%eax, %%eax\n\tmovw %%ax, %%es\n\tmovw %%ds, %%ax\n\t"
                         "movw %%ax, %%fs\n\tmovw %%ax, %%gs" : : : "eax", "cc");
}

static __inline__ vc_u32 fs_now(void)
{
    vc_u32 value = 0;

    __asm__ __volatile__("movw %%fs, %w0" : "+r"(value));
    return value;
}

static __inline__ vc_u32 call_worker(vc_u32 number)
{
    __asm__ __volatile__("int $0x3E" : "+a"(number) : : "memory", "cc");
    return number;
}

#endif

#endif
