#!/usr/bin/env python3
# mk/fix_cstring_varargs.py - one-shot patch helper (run from native/ after `make game-k`).
# MSVC passes a CString through "..." as its character pointer (CStringT's only data member);
# clang rejects non-trivial objects in varargs. Every reported argument gets an explicit
# (const char*) / (const wchar_t*) conversion at the logged location; patches are regenerated.
import os, re, subprocess
pat = re.compile(r"^(build/src[^:]+):(\d+):(\d+): error: cannot pass (?:non-trivial )?object of (?:non-trivial )?type '(CStringW?)")
sites = {}
for dp, dn, fn in os.walk('build/obj/game'):
    for f in fn:
        if f.endswith('.log'):
            for line in open(os.path.join(dp, f), encoding='latin-1'):
                m = pat.match(line)
                if m:
                    sites[(os.path.normpath(m.group(1)), int(m.group(2)), int(m.group(3)))] = m.group(4)
by_file = {}
for (p, l, c), t in sites.items():
    by_file.setdefault(p, []).append((l, c, t))
for p, lst in sorted(by_file.items()):
    lines = open(p, encoding='latin-1').read().split('\n')
    for l, c, t in sorted(lst, key=lambda x: (x[0], -x[1])):
        s = lines[l - 1]
        cast = '(const wchar_t*)' if t == 'CStringW' else '(const char*)'
        if s[c - 1:].startswith(cast):
            continue
        lines[l - 1] = s[:c - 1] + cast + s[c - 1:]
        if '// native port' not in lines[l - 1]:
            lines[l - 1] += ' // native port: CString through varargs'
    open(p, 'w', encoding='latin-1').write('\n'.join(lines))
    rel = p[len('build/src-utf8/'):] if p.startswith('build/src-utf8/') else '_src/' + p[len('build/src-ext/'):]
    subprocess.call(['sh', 'mk/mkpatch.sh', rel])
print(len(sites), 'arguments in', len(by_file), 'files')
