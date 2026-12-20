#!/usr/bin/env python3
# mk/shorten_report.py DIR   (make shorten-report, mk/game.mk)
# Summarizes the -Wshorten-64-to-32 warnings of the game modules' syntax-only pass (DIR holds one
# compiler output per translation unit). Report only (PLAN_1TO1.md 2.2 item 5): warnings are
# de-duplicated by file:line (headers repeat across TUs); the sites on the UI command / user-data
# paths (OnCommand, SendCommand, Get/SetUserData, HandleCallback) - where a pointer travels in an
# integer - and every intptr_t/uintptr_t -> 32-bit narrowing (the widened OnCommand parameters and
# user data) are listed first; the pointer-carrying ones must be 0 once WP-GAMEFIX B17 is in.
import os, re, sys, collections

root = sys.argv[1] if len(sys.argv) > 1 else 'build/shorten'
W = re.compile(r'^(.*?):(\d+):(\d+): warning: (implicit conversion loses integer precision: .*?) \[-Wshorten-64-to-32\]$')
sites = {}
errors = 0
for dp, dn, fn in os.walk(root):
    for f in fn:
        p = os.path.join(dp, f)
        lines = open(p, errors='replace').read().split('\n')
        for i, l in enumerate(lines):
            m = W.match(l)
            if m:
                key = (os.path.normpath(m.group(1)), int(m.group(2)))
                src = lines[i + 1].strip() if i + 1 < len(lines) else ''
                sites.setdefault(key, (m.group(4), src))
            elif ': error:' in l:
                errors += 1
UI = re.compile(r'OnCommand|SendCommand|GetUserData|SetUserData|HandleCallback|UserData')
PTR = re.compile(r"'u?intptr_t'")
ui = sorted(k for k, v in sites.items() if UI.search(v[1]) or PTR.search(v[0]))
byfile = collections.Counter(k[0] for k in sites)
print('# -Wshorten-64-to-32 report (game modules): %d distinct sites in %d files%s'
      % (len(sites), len(byfile), ', %d compile errors in the pass' % errors if errors else ''))
print('# UI command / user-data sites (OnCommand/SendCommand parameters, user data: intptr_t/uintptr_t'
      ' narrowed to 32 bits): %d' % len(ui))
for k in ui:
    print('%s:%d: %s | %s' % (k[0], k[1], sites[k][0], sites[k][1][:120]))
print('\n# files with the most sites')
for f, n in byfile.most_common(40):
    print('%5d %s' % (n, f))
print('\n# all sites')
for k in sorted(sites):
    print('%s:%d: %s | %s' % (k[0], k[1], sites[k][0], sites[k][1][:120]))
