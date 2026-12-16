"""Build Glidulator's GLSMP.VXD and VXDLOAD.EXE with Open Watcom, for Phase 0.

These are reference tests only. Nothing here goes into VelocityCore: the output
stays in build/ and is never shipped (Glidulator is GPL).

glsmp.asm is assembled unchanged. Two things differ from Glidulator's own build,
because this PC has no GCC:
- the start-up trampoline (aptramp.S) is read from Glidulator's folder and
  assembled by the few lines below, instead of by GNU as;
- vxdload.c is compiled from a copy with GCC's inline assembly and attributes
  replaced, and local arrays filled in separately. VXDLDHT.EXE is the same
  program asking the driver to use hyperthreads in its run modes.
"""
import argparse
import os
import pathlib
import re
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "glsmp"
WATCOM = pathlib.Path(os.environ.get("WATCOM", "C:/WATCOM"))

# Encodings of the 16-bit instructions aptramp.S uses. {} is an address.
ENCODINGS = {
    "cli": "fa", "cld": "fc", "movw %cs,%ax": "8cc8", "movw %ax,%ds": "8ed8",
    "lock incl {}": "f066ff06{}", "movw {},%dx": "8b16{}",
    "lgdtl {}": "660f0116{}", "lidtl {}": "660f011e{}", "movl {},%eax": "66a1{}",
    "movl %eax,%cr0": "0f22c0", "movl %eax,%cr3": "0f22d8", "movl %eax,%cr4": "0f22e0",
    "ljmpl *{}": "66ff2e{}",
}


def assemble_trampoline(path):
    """Assemble Glidulator's aptramp.S. Stops at anything it does not know."""
    text = re.sub(r"/\*.*?\*/", "", path.read_text(), flags=re.S)
    names, code = {}, b""
    for line in filter(None, (part.strip() for part in text.splitlines())):
        if line.startswith(".set"):
            name, value = line[4:].split(",")
            names[name.strip()] = int(value, 0)
        elif line.startswith(".org"):
            code = code.ljust(int(line[4:], 0), b"\0")
        elif line.startswith(".byte"):
            code += bytes([int(line[5:], 0)])
        elif line not in (".text", ".code16", "start:"):
            line = re.sub(r"\s*,\s*", ",", re.sub(r"\s+", " ", line))
            used = [name for name in names if re.search(rf"\b{name}\b", line)]
            form, address = line, ""
            if used:
                form = line.replace(used[0], "{}")
                address = names[used[0]].to_bytes(2, "little").hex()
            if form not in ENCODINGS:
                raise SystemExit(f"aptramp.S changed: cannot assemble {line!r}")
            code += bytes.fromhex(ENCODINGS[form].format(address))
    return code


def run(*args):
    env = dict(os.environ, WATCOM=str(WATCOM),
               INCLUDE=f"{WATCOM / 'h'};{WATCOM / 'h' / 'nt'}",
               PATH=f"{WATCOM / 'binnt64'};{WATCOM / 'binnt'};{os.environ['PATH']}")
    done = subprocess.run([str(a) for a in args], cwd=OUT, env=env,
                          capture_output=True, text=True)
    if done.returncode:
        raise SystemExit(f"{args[0]} failed:\n{done.stdout}{done.stderr}")
    return done.stdout


def swap(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f"vxdload.c changed: expected one {old!r}")
    return text.replace(old, new)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--glidulator", default="C:/everything/Glidulator")
    args = parser.parse_args()
    source = pathlib.Path(args.glidulator)
    OUT.mkdir(parents=True, exist_ok=True)

    trampoline = assemble_trampoline(source / "platform/win98/vxd/aptramp.S")
    rows = [trampoline[i:i + 16] for i in range(0, len(trampoline), 16)]
    (OUT / "aptramp.inc").write_text(
        "AP_TRAMP label byte\n"
        + "".join("    db " + ",".join(map(str, row)) + "\n" for row in rows)
        + "AP_TRAMP_LEN equ $ - AP_TRAMP\n")
    bin_dir = WATCOM / "binnt64"
    run(bin_dir / "wasm.exe", "-zq", f"-i={OUT}", "-fo=glsmp.obj",
        source / "platform/win98/vxd/glsmp.asm")
    (OUT / "glsmp.lnk").write_text(
        "form windows vxd dynamic\nfile glsmp.obj\nname GLSMP.VXD\n"
        "export GLSMP_DDB\noption map=glsmp.map\n")
    run(bin_dir / "wlink.exe", "@glsmp.lnk")

    text = (source / "tools/win98vxd/vxdload.c").read_text()
    text = re.sub(r"__attribute__\(\(noinline\)\) ?", "", text)
    text = swap(text, '__asm__ volatile ("fnstcw %0" : "=m"(cw));', "_asm { fnstcw cw };")
    # Open Watcom wants constants when it initialises a local array.
    text = swap(text, "DWORD in[2] = { (DWORD)p, bytes }, st = 99, r = 0;",
                "DWORD in[2], st = 99, r = 0; in[0] = (DWORD)p; in[1] = bytes;")
    text = swap(text, "_asm { fnstcw cw };\n  DWORD in[5] = { ap, (DWORD)fn, (DWORD)arg, "
                "cw, 0x1F80 }, st = 99, r = 0;",
                "DWORD in[5], st = 99, r = 0; _asm { fnstcw cw };\n  in[0] = ap; "
                "in[1] = (DWORD)fn; in[2] = (DWORD)arg; in[3] = cw; in[4] = 0x1F80;")
    hyper = swap(text, "s[10] = {0}, x[2] = {0,0};", "s[10] = {0}, x[3] = {0,0,1};")
    for name, body in (("VXDLOAD", text), ("VXDLDHT", hyper)):
        (OUT / f"{name}.c").write_text(body)
        # -s: no stack checks, because work() runs on the other cores without
        # a Windows stack.
        run(bin_dir / "wcl386.exe", "-zq", "-za99", "-s", "-ox", "-5r", "-fp5",
            "-fpi87", "-bt=nt", "-l=nt_win", f"-fe={name}.EXE", f"{name}.c")
    for name in ("GLSMP.VXD", "VXDLOAD.EXE", "VXDLDHT.EXE"):
        print(name, (OUT / name).stat().st_size)


if __name__ == "__main__":
    main()
