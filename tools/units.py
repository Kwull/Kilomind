#!/usr/bin/env python3
"""Cut the program's source into movable units and write the linker script that orders them.

The packer predicts every byte from the bytes before it, so the order of routines and tables
changes the size of the packed file, and text and tables pack better when they are not mixed
into code. This tool gives every routine and every table or string group its own section:

  units.py split SRC_DIR OUT_DIR     copies of the sources with a section directive in front
                                     of every unit; OUT_DIR/units.txt lists them
  units.py ld ORDER OUT.ld           linker script: boot code, code units in the order given
                                     in the file ORDER (one name per line; units not named
                                     follow in source order), then data units, then the font

A unit starts at a label in column 0 that has a comment in front of it, or whose name starts
with s_, when the code before it cannot run into it (it ends with ret, b, br or data).
Code units are sections .u.c.NAME, data units (no instructions) .u.d.NAME.
"""
import os
import re
import sys

LABEL = re.compile(r"^([A-Za-z_]\w*):")
DIRECTIVE = re.compile(r"^\s*(\.|//|$|[A-Za-z_0-9]+:\s*(\.|//|$))")
ENDS = re.compile(r"^\s*(?:[A-Za-z_0-9]+:\s*)?(ret|b|br)\b(?!\.)|^\s*(?:[A-Za-z_0-9]+:\s*)?\.(asciz|ascii|word|byte|hword|quad|balign|incbin)\b")


def is_instruction(line):
    s = line.split("//")[0].strip()
    s = re.sub(r"^[A-Za-z_0-9]+:\s*", "", s)
    return bool(s) and not s.startswith(".") and not re.match(r"^[A-Z][A-Z0-9_]*(\s|$)", s) or bool(re.match(r"^(LDI|PTAG|BYTES16)\b", s))


def split_file(path, out, units, whole=None):
    lines = open(path).read().split("\n")
    starts = []
    depth = 0                                       # inside .macro: never split
    last_code = None
    for i, line in enumerate(lines):
        t = line.strip()
        if t.startswith(".macro"):
            depth += 1
        if t.startswith(".endm"):
            depth -= 1
        m = LABEL.match(line)
        if m and depth == 0 and whole is None:
            j = i - 1
            while j >= 0 and not lines[j].strip():
                j -= 1
            commented = j >= 0 and lines[j].lstrip().startswith("//")
            safe = last_code is None or bool(ENDS.match(lines[last_code]))
            if safe and (commented or m.group(1).startswith("s_")):
                while j >= 0 and lines[j].lstrip().startswith("//"):
                    j -= 1
                starts.append((j + 1, m.group(1)))
        if t and not t.startswith("//") and not t.startswith(".if") and not t.startswith(".endif") and not t.startswith(".else"):
            last_code = i
    outl = []
    pos = 0
    base = os.path.basename(path)
    if whole:
        outl.append(f'    .section {whole},"ax"')
    for k, (at, name) in enumerate(starts):
        end = starts[k + 1][0] if k + 1 < len(starts) else len(lines)
        body = lines[at:end]
        kind = "c" if any(is_instruction(x) for x in body) else "d"
        outl += lines[pos:at]
        outl.append(f'    .section .u.{kind}.{name},"ax"')
        outl.append("    .balign 4")
        units.append((name, kind, base))
        pos = at
    outl += lines[pos:]
    open(out, "w").write("\n".join(outl))


def cmd_split(src, dst):
    os.makedirs(dst, exist_ok=True)
    units = []
    for f in sorted(os.listdir(src)):
        p = os.path.join(src, f)
        if f in ("boot.inc",):
            split_file(p, os.path.join(dst, f), units, whole=".u.boot")
        elif f in ("defs.inc", "font.inc", "uncm.S", "probe.S", "sdprobe.inc"):
            open(os.path.join(dst, f), "w").write(open(p).read())
        elif f == "kilomind.S":
            split_file(p, os.path.join(dst, f), units)
            s = open(os.path.join(dst, f)).read()
            assert s.count("\nfont:\n") == 1
            s = s.replace("\nfont:\n", '\n    .section .tail,"ax"\n    .balign 4\nfont:\n')
            assert s.count("    .balign 4096, 0\n_image_end:") == 1
            s = s.replace("    .balign 4096, 0\n_image_end:", '    .section .bssmark,"ax"\n    .balign 4096, 0\n_image_end:')
            open(os.path.join(dst, f), "w").write(s)
        else:
            split_file(p, os.path.join(dst, f), units)
    open(os.path.join(dst, "units.txt"), "w").write("".join(f"{n} {k} {f}\n" for n, k, f in units))


def cmd_ld(order_file, out):
    order = [x.strip() for x in open(order_file)] if order_file != "-" and os.path.exists(order_file) else []
    order = [x for x in order if x]
    code = "".join(f"        *(.u.c.{n})\n" for n in order)
    data = "".join(f"        *(.u.d.{n})\n" for n in order)
    open(out, "w").write(f"""/* made by tools/units.py */
SECTIONS {{
    . = 0x80000;
    .text : {{
        *(.u.boot)
        *(.text)
{code}        *(.u.c.*)
        . = ALIGN(4);
        _code_end = .;
{data}        *(.u.d.*)
        . = ALIGN(4);
        _data_end = .;
        *(.tail)
        *(.bssmark)
    }}
    /DISCARD/ : {{ *(.note*) *(.comment) *(.ARM.*) }}
}}
""")


def cmd_parts():
    """nm output on stdin -> "CODE_END DATA_END" as byte offsets from _start."""
    sym = {l.split()[2]: int(l.split()[0], 16) for l in sys.stdin if len(l.split()) == 3}
    print(sym["_code_end"] - sym["_start"], sym["_data_end"] - sym["_start"])


if __name__ == "__main__":
    if sys.argv[1] == "parts":
        cmd_parts()
    elif sys.argv[1] == "split":
        cmd_split(sys.argv[2], sys.argv[3])
    else:
        cmd_ld(sys.argv[2], sys.argv[3])
