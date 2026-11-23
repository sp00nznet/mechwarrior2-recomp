#!/usr/bin/env python3
r"""Unpack your Titanium Trilogy discs into game/, without mounting them.

    py -3 tools/gamefiles.py disc_image\MW2_TT_1.iso disc_image\GBL_TT_2.iso disc_image\MERCS_TT_3.iso

Each image is read as raw CD sectors (2352 bytes, as IsoBuster writes them;
2048-byte ISOs work too). The ISO9660 data track is walked and copied into
game/<MW2|GBL|MERCS>/. The redbook music tracks that follow it are written
to game/<title>/cdda/trackNN.raw (44.1 kHz 16-bit stereo PCM) from the .cue.

Then each title is installed the way its setup lays it out, without running
setup: game/<title>/install/ is INSTALL/DATA with INSTALL/16BIT over it (the
Titanium, high-colour build; 8BIT is the older 256-colour one). The disc tree
stays where it is and the host presents it as the CD-ROM drive.

The launcher (MW2WIN.EXE / GBLWIN.EXE / MERCSWIN.EXE) is Shrinker-compressed.
It is unpacked to work/<title>/ by pcrecomp's emu_unpack.py, which emulates the
decompression stub headless (Unicorn); nothing is launched.

Nothing is patched: the files are exactly what is on your disc.
"""
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TITLES = {'MW2_TT': 'MW2', 'GBL_TT': 'GBL', 'MERCS_TT': 'MERCS'}
LAUNCHER = {'MW2': 'MW2WIN.EXE', 'GBL': 'GBLWIN.EXE', 'MERCS': 'MERCSWIN.EXE'}
PCRECOMP = os.environ.get('PCRECOMP', os.path.join(ROOT, '..', 'tools'))
STUB_END = 0x401A00   # Shrinker's stub fills the launcher's first .text page


class Disc:
    def __init__(self, path):
        self.f = open(path, 'rb')
        size = os.path.getsize(path)
        self.raw = size % 2352 == 0 and self._probe(2352)
        self.ss, self.hdr = (2352, 16) if self.raw else (2048, 0)
        self.nsect = size // self.ss

    def _probe(self, ss):
        self.f.seek(16 * ss + 16)
        return self.f.read(6) == b'\x01CD001'

    def read(self, lba, n):
        out = bytearray()
        for i in range((n + 2047) // 2048):
            self.f.seek((lba + i) * self.ss + self.hdr)
            out += self.f.read(2048)
        return bytes(out[:n])


def walk(d, lba, size, rel=''):
    data = d.read(lba, size)
    off = 0
    while off < len(data):
        ln = data[off]
        if ln == 0:
            off = (off // 2048 + 1) * 2048
            continue
        ext, sz = struct.unpack_from('<I', data, off + 2)[0], struct.unpack_from('<I', data, off + 10)[0]
        flags, nl = data[off + 25], data[off + 32]
        name = data[off + 33:off + 33 + nl]
        off += ln
        if name in (b'\0', b'\1'):
            continue
        name = name.decode('latin-1').split(';')[0].rstrip('.')
        path = rel + '/' + name if rel else name
        if flags & 2:
            yield from walk(d, ext, sz, path)
        else:
            yield path, ext, sz


def cue_tracks(cue):
    lbas = [int(m) for m in re.findall(r'REM LBA:\s*(\d+)', open(cue).read())]
    return lbas


def unpack(img):
    stem = os.path.splitext(os.path.basename(img))[0]
    title = next((v for k, v in TITLES.items() if stem.upper().startswith(k)), stem)
    out = os.path.join(ROOT, 'game', title)
    d = Disc(img)
    pvd = d.read(16, 2048)
    root = pvd[156:190]
    rlba, rsz = struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0]
    n = total = 0
    for path, lba, sz in walk(d, rlba, rsz):
        dst = os.path.join(out, *path.split('/'))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, 'wb') as w:
            left, at = sz, lba
            while left:
                k = min(left, 2048 * 512)
                w.write(d.read(at, k))
                at += 512
                left -= k
        n += 1
        total += sz
    print('%s: %d files, %.1f MB -> %s' % (title, n, total / 1e6, out))
    cue = os.path.splitext(img)[0] + '.cue'
    if d.raw and os.path.exists(cue):
        lbas = cue_tracks(cue)[1:] + [d.nsect]
        cd = os.path.join(out, 'cdda')
        os.makedirs(cd, exist_ok=True)
        for i in range(len(lbas) - 1):
            with open(os.path.join(cd, 'track%02d.raw' % (i + 2)), 'wb') as w:
                d.f.seek(lbas[i] * 2352)
                w.write(d.f.read((lbas[i + 1] - lbas[i]) * 2352))
        print('%s: %d audio tracks' % (title, len(lbas) - 1))


def install(title):
    disc = os.path.join(ROOT, 'game', title)
    out = os.path.join(disc, 'install')
    for sub in ('DATA', '16BIT'):
        shutil.copytree(os.path.join(disc, 'INSTALL', sub), out, dirs_exist_ok=True)
    work = os.path.join(ROOT, 'work', title)
    os.makedirs(work, exist_ok=True)
    exe = LAUNCHER[title]
    subprocess.run([sys.executable, os.path.join(PCRECOMP, 'tools', 'drm', 'emu_unpack.py'),
                    os.path.join(out, exe), os.path.join(work, exe), '--stop-at', hex(STUB_END)], check=True)
    print('%s: installed to %s' % (title, out))


if __name__ == '__main__':
    for a in sys.argv[1:]:
        unpack(a)
        stem = os.path.basename(a).upper()
        install(next(v for k, v in TITLES.items() if stem.startswith(k)))
