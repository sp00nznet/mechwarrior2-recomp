#!/usr/bin/env python3
"""Map every module a title runs to its own fixed VA, before disassembly.

The launcher is an EXE at 0x00400000 (the unpacked copy in work/<title>/).
The shell, the sim and the renderer plugin were all linked at 0x10000000;
Windows relocates them at load, a static recompilation cannot, so they are
relocated here once and the host maps each at exactly this base (MODULES in
src/runtime/host.c). Same bases for all three titles.

    py -3 tools/rebase.py --title MW2      # -> work/MW2/rebased/
"""
import argparse
import importlib.util
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PCRECOMP = os.environ.get('PCRECOMP', os.path.join(ROOT, '..', 'tools'))

LAUNCHER = {'MW2': 'MW2WIN.EXE', 'GBL': 'GBLWIN.EXE', 'MERCS': 'MERCSWIN.EXE'}
# module -> base. Keep in step with src/runtime/host.c.
BASES = [
    ('MW2SHELL.DLL', 0x10000000),         # the shell: menus, mechlab, briefings, Smacker
    ('MERCSW.DLL', 0x10200000),           # the sim (the Mercenaries engine in all three)
    ('PLUGIN/DX5DRAW.DLL', 0x10600000),   # the DirectDraw software rasteriser plugin
]


def modules(title):
    return [(LAUNCHER[title], 0x00400000)] + BASES


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--title', default='MW2', choices=sorted(LAUNCHER))
    t = ap.parse_args().title
    out = os.path.join(ROOT, 'work', t, 'rebased')
    os.makedirs(out, exist_ok=True)
    spans = []
    spec = importlib.util.spec_from_file_location('pcr_rebase', os.path.join(PCRECOMP, 'tools', 'pe', 'rebase.py'))
    pcr = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pcr)
    for name, base in modules(t):
        src = os.path.join(ROOT, 'work', t, name) if base == 0x00400000 else \
            os.path.join(ROOT, 'game', t, 'install', *name.split('/'))
        data, size, _ = pcr.rebase(src, base)
        with open(os.path.join(out, os.path.basename(name)), 'wb') as f:
            f.write(data)
        spans.append((base, base + size, name))
        print('%-20s 0x%08X-0x%08X' % (name, base, base + size))
    spans.sort()
    for (a0, a1, n), (b0, _, m) in zip(spans, spans[1:]):
        if a1 > b0:
            sys.exit('%s overlaps %s' % (n, m))


if __name__ == '__main__':
    main()
