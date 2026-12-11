#!/usr/bin/env python3
"""Dump superblock + one line per path of a bare UBIFS image (read-only).
usage: python -I ubifs_manifest.py <image>"""
import hashlib, stat, sys
from ubireader.ubi_io import ubi_file
from ubireader.ubifs import ubifs, walk
from ubireader.ubifs.misc import process_reg_file

u = ubifs(ubi_file(sys.argv[1], 1))
sb = u.superblock_node
for k in ('fmt_version', 'default_compr', 'flags', 'min_io_size', 'leb_size', 'leb_cnt', 'max_leb_cnt',
          'max_bud_bytes', 'log_lebs', 'lpt_lebs', 'orph_lebs', 'jhead_cnt', 'fanout', 'rp_size', 'ro_compat_version'):
    print('SB', k, getattr(sb, k, None))
inodes, bad = {}, []
walk.index(u, u.master_node.root_lnum, u.master_node.root_offs, inodes, bad)
print('SB bad_blocks', len(bad))

def visit(num, path):
    for d in sorted(inodes[num].get('dent', []), key=lambda d: d.name):
        i = inodes[d.inum]
        n, p = i['ino'], path + '/' + d.name
        extra = ''
        if stat.S_ISREG(n.mode):
            extra = hashlib.sha256(process_reg_file(u, i, p, inodes)).hexdigest()[:16]
        elif stat.S_ISLNK(n.mode):
            extra = '-> ' + n.data.decode(errors='replace')
        elif stat.S_ISCHR(n.mode) or stat.S_ISBLK(n.mode):
            extra = 'rdev ' + n.data.hex()
        print('F', p, oct(n.mode), n.uid, n.gid, n.size, 'nlink=%d' % n.nlink, 'xattr=%d' % n.xattr_cnt, 'mtime=%d' % n.mtime_sec, extra)
        if stat.S_ISDIR(n.mode):
            visit(d.inum, p)
visit(1, '')
