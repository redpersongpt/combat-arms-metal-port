#!/usr/bin/env python3
# mk/fix_casts.py [-n] - one-shot patch helper for the 64-bit cast errors of the game compile
# logs (run from native/ after `make game-k`; patches are regenerated).
#
# Only the two mechanical, lossless cases are rewritten; every other site is listed for review:
#   (a) an integer stored in a pointer slot - "cast to 'void *' from smaller integer type"
#       (UI user data, message-box data, ...):  (LPVOID)i            -> (LPVOID)(intptr_t)i
#   (b) such an integer read back from a 'void *':                   (int)p -> (int)(intptr_t)p
#       (the value was an int to begin with; the truncation is the Win32 behaviour)
#   (c) a pointer passed as an OnCommand/SendCommand parameter (widened to uintptr_t):
#       (uint32)pCtrl -> (uintptr_t)pCtrl
#
# Kind (c) has priority over (b) (WP-GAMEFIX B17, PLAN_1TO1.md 2.9): a 'void *' narrowed for a
# parameter of an OnCommand/SendCommand call (any argument but the command id) is passed whole,
# (uint32)pData -> (uintptr_t)pData. Message-box data and control user data are integers in most
# places but real pointers in others (edit-box callbacks hand over the wchar_t* text, the
# inventory controls an Item_Info_str*), and the handlers cast the parameter back to a pointer;
# an int passed this way still arrives with its Win32 value (the handlers read it as int/BOOL).
# The B17 sites (ScreenXMLWaitingRoom, ScreenHost, ScreenJoinLAN, ScreenXMLOption, ModStatusCtrl,
# EquipListCtrl, the OnUICommand forwarders) were fixed in place in the staged copies; this
# script is not rerun (its input, the cast errors of the compile logs, no longer exists).
import os, re, subprocess, sys
DRY = '-n' in sys.argv
pat = re.compile(r"^(build/src[^:]+):(\d+):(\d+): error: cast to (.*?) \[-Werror,-W([\w-]+)\]")
sites = {}
for dp, dn, fn in os.walk('build/obj/game'):
    for f in fn:
        if f.endswith('.log'):
            for line in open(os.path.join(dp, f), encoding='latin-1'):
                m = pat.match(line)
                if m:
                    sites[(os.path.normpath(m.group(1)), int(m.group(2)), int(m.group(3)))] = m.group(4)
cast_re = re.compile(r'\(\s*([A-Za-z_][\w\s:]*?\**)\s*\)')
by_file = {}
for (p, l, c), msg in sites.items():
    by_file.setdefault(p, []).append((l, c, msg))
manual = []
touched = []
for p, lst in sorted(by_file.items()):
    lines = open(p, encoding='latin-1').read().split('\n')
    # right-to-left within a line so columns stay valid
    for l, c, msg in sorted(lst, key=lambda x: (x[0], -x[1])):
        s = lines[l - 1]
        i = c - 1
        m = cast_re.match(s, i)
        kind = None
        if m:
            in_cmd = re.search(r'\b(OnCommand|SendCommand)\s*\([^,]*,', s[:i]) \
                and m.group(1).strip() in ('uint32', 'DWORD', 'UINT32', 'unsigned int', 'int')
            if msg.startswith("'void *' from smaller integer type"):
                kind = 'a'
            elif in_cmd and msg.startswith('smaller integer type'):
                # (c) before (b): a parameter (not the command id) of an OnCommand/SendCommand call
                kind = 'c'
            elif msg.startswith('smaller integer type') and msg.endswith("from 'void *'"):
                kind = 'b'
        if kind in ('a', 'b'):
            s = s[:m.end()] + '(intptr_t)' + s[m.end():]
        elif kind == 'c':
            s = s[:i] + '(uintptr_t)' + s[m.end():]
        else:
            manual.append('%s:%d:%d\t%s\t%s' % (p, l, c, msg, lines[l - 1].strip()[:150]))
            continue
        lines[l - 1] = s
        if p not in touched:
            touched.append(p)
    if p in touched and not DRY:
        txt = '\n'.join(lines)
        open(p, 'w', encoding='latin-1').write(txt)
for p in touched:
    rel = p[len('build/src-utf8/'):] if p.startswith('build/src-utf8/') else '_src/' + p[len('build/src-ext/'):]
    # one "native port" marker per file (the casts themselves are too many to annotate one by one)
    if not DRY:
        path = p
        t = open(path, encoding='latin-1').read()
        mark = '// native port: 64-bit casts: integers kept in pointer slots go through intptr_t; pointers passed\n// as OnCommand/SendCommand parameters are uintptr_t (mk/fix_casts.py)\n'
        if 'mk/fix_casts.py' not in t:
            open(path, 'w', encoding='latin-1').write(mark + t)
        subprocess.call(['sh', 'mk/mkpatch.sh', rel])
print('%d sites, %d files changed, %d left for review' % (len(sites), len(touched), len(manual)))
open('build/cast_manual.txt', 'w').write('\n'.join(manual) + '\n')
