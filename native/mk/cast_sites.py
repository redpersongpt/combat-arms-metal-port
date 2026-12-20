#!/usr/bin/env python3
# mk/cast_sites.py - lists the 64-bit pointer<->int cast errors of the game compile logs with the
# source line, de-duplicated (used to review/fix them; see mk/fix_casts.py).
import os, re, sys
pat = re.compile(r"^(build/src[^:]+):(\d+):(\d+): error: (cast to .*?) \[-Werror,-W([\w-]+)\]")
sites = {}
for dp, dn, fn in os.walk('build/obj/game'):
    for f in fn:
        if f.endswith('.log'):
            for line in open(os.path.join(dp, f), encoding='latin-1'):
                m = pat.match(line)
                if m:
                    p = os.path.normpath(m.group(1))
                    sites[(p, int(m.group(2)), int(m.group(3)))] = (m.group(4), m.group(5))
for (p, l, c), (msg, w) in sorted(sites.items()):
    src = open(p, encoding='latin-1').read().split('\n')[l - 1]
    print('%s:%d:%d\t%s\t%s' % (p, l, c, msg, src.strip()[:160]))
