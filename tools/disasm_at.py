#!/usr/bin/env python3
"""Disassemble a rebased module around a VA: py -3 tools/disasm_at.py MW2 MERCSW.DLL 0x10253AE0 [count]"""
import sys
import capstone
import pefile

t, mod, va = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
n = int(sys.argv[4]) if len(sys.argv) > 4 else 60
pe = pefile.PE('work/%s/rebased/%s' % (t, mod))
img = pe.get_memory_mapped_image()
base = pe.OPTIONAL_HEADER.ImageBase
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
for i, ins in enumerate(md.disasm(img[va - base:va - base + 16 * n], va)):
    if i >= n:
        break
    print('%08X  %-8s %s' % (ins.address, ins.mnemonic, ins.op_str))
