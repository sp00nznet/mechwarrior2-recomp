#!/usr/bin/env python3
r"""Where a module's code pushes/moves an address: py -3 tools/xref.py MW2 MERCSW.DLL "plugin\%s" | 0x1029c388"""
import re
import struct
import sys

import capstone
import pefile

t, mod, what = sys.argv[1:4]
pe = pefile.PE('work/%s/rebased/%s' % (t, mod))
img = pe.get_memory_mapped_image()
base = pe.OPTIONAL_HEADER.ImageBase
if what.startswith('0x'):
    targets = {int(what, 16)}
else:
    targets = {base + m.start() for m in re.finditer(re.escape(what.encode() + b'\0'), img)}
text = [s for s in pe.sections if s.Name.startswith(b'.text')][0]
lo, hi = text.VirtualAddress, text.VirtualAddress + text.Misc_VirtualSize
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
for tg in sorted(targets):
    pat = struct.pack('<I', tg)
    for m in re.finditer(re.escape(pat), img[lo:hi]):
        a = lo + m.start()
        for back in range(1, 8):
            ins = next(md.disasm(img[a - back:a - back + 16], base + a - back), None)
            if ins and ins.size >= back + 4 and ins.address + ins.size >= base + a + 4:
                print('%08X -> %08X  %s %s' % (ins.address, tg, ins.mnemonic, ins.op_str))
                break
