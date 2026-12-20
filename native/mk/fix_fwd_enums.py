#!/usr/bin/env python3
# mk/fix_fwd_enums.py [-n] - one-shot patch helper (run from native/, then mk/mkpatch.sh --all).
#
# MSVC accepts forward declarations of enums without a fixed underlying type (`enum Foo;`);
# clang only with -fms-compatibility, which the port cannot use. Every enum that is forward
# declared somewhere in the staged game tree gets the underlying type `int` (what MSVC uses for
# every unscoped enum, so sizes/values do not change) on ALL of its declarations and on its
# definition, in the staged copies (build/src-utf8, build/src-ext). -n: only list.
import os, re, sys

DRY = '-n' in sys.argv
ROOTS = ['build/src-utf8/GAME', 'build/src-utf8/ENGINE/sdk/inc', 'build/src-utf8/SHARED', 'build/src-ext/Shared']
# enums with enumerators >= 0x80000000 (MSVC: int, the value wraps): unsigned int instead
UNSIGNED = {'EnumAISenseType'}
EXTS = ('.h', '.cpp', '.inl', '.hpp')
TAG = ' /* native port: fixed underlying type (MSVC forward-declared enum) */'

files = []
for r in ROOTS:
    for dp, dn, fn in os.walk(r):
        if '/Debug' in dp:
            continue
        files += [os.path.join(dp, f) for f in fn if f.endswith(EXTS)]

def utype(n):
    return 'unsigned int' if n in UNSIGNED else 'int'

fwd_re = re.compile(r'^(\s*)enum(\s+)(\w+)\s*;', re.M)
names = set()
text = {}
for f in files:
    s = open(f, encoding='latin-1').read()
    text[f] = s
    for m in fwd_re.finditer(s):
        names.add(m.group(3))
    for m in re.finditer(r'enum\s+(\w+) : (?:unsigned )?int;' + re.escape(TAG), s):   # already fixed
        names.add(m.group(1))

print('forward-declared enums:', len(names))
changed = {}
for f, s in text.items():
    n0 = s
    # forward declarations
    s = fwd_re.sub(lambda m: m.group(0) if m.group(3) not in names else
                   '%senum%s%s : %s;%s' % (m.group(1), m.group(2), m.group(3), utype(m.group(3)), TAG), s)
    # definitions: enum Name {  /  enum Name \n {   (also after typedef)
    def_re = re.compile(r'\benum(\s+)(\w+)(\s*)(?=\{)')
    def repl(m):
        if m.group(2) not in names:
            return m.group(0)
        ws = m.group(3)
        t = utype(m.group(2))
        if '\n' in ws:   # brace on the next line: put the type + tag on the name line
            return 'enum%s%s : %s%s%s' % (m.group(1), m.group(2), t, TAG, ws)
        return 'enum%s%s : %s%s%s' % (m.group(1), m.group(2), t, TAG, ws if ws else ' ')
    s = def_re.sub(repl, s)
    for n in UNSIGNED:   # re-run after a first pass that used int
        s = s.replace('enum %s : int' % n, 'enum %s : unsigned int' % n)
        s = re.sub(r'(enum\s+%s) : int;' % n, r'\1 : unsigned int;', s)
    if s != n0:
        changed[f] = s

for f in sorted(changed):
    print(('would patch ' if DRY else 'patched ') + f)
    if not DRY:
        open(f, 'w', encoding='latin-1').write(changed[f])
