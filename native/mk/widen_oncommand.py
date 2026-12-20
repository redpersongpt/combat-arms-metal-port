#!/usr/bin/env python3
# mk/widen_oncommand.py - one-shot patch helper (run from native/, patches are regenerated).
#
# 64-bit: the GUI command interfaces (GUIControls' GUICommandHandler, UiLib's CUICommandHandler and
# every OnCommand override in the game) pass pointers (controls, popups, items) in their two
# uint32 parameters. Both parameters become uintptr_t in every declaration/definition; the
# command id and the return value stay uint32. Callers that cast a pointer to (uint32) for these
# parameters are fixed at the call site (cast to uintptr_t).
import os, re, subprocess, sys
ROOTS = ['build/src-utf8/GAME/ClientShellDLL', 'build/src-utf8/GAME/Libs/GUIControls', 'build/src-utf8/LIBS/UiLib',
         'build/src-utf8/GAME/Shared']
TAG = ' /* native port: uintptr_t params */'
sig = re.compile(r'\b(OnCommand|SendCommand)(\s*\(\s*)(?:uint32|DWORD|UINT32|unsigned int)(\s+\w+\s*,\s*)'
                 r'(?:uint32|DWORD|UINT32|unsigned int)(\s+\w+\s*,\s*)(?:uint32|DWORD|UINT32|unsigned int)(\s+\w+\s*\))')
changed = []
for r in ROOTS:
    for dp, dn, fn in os.walk(r):
        for f in fn:
            if not f.endswith(('.h', '.cpp')):
                continue
            p = os.path.join(dp, f)
            s = open(p, encoding='latin-1').read()
            n = sig.sub(lambda m: '%s%suint32%suintptr_t%suintptr_t%s%s' % (m.group(1), m.group(2), m.group(3), m.group(4), m.group(5), TAG), s)
            if n != s:
                open(p, 'w', encoding='latin-1').write(n)
                changed.append(p[len('build/src-utf8/'):])
for rel in changed:
    subprocess.call(['sh', 'mk/mkpatch.sh', rel])
print(len(changed), 'files')
