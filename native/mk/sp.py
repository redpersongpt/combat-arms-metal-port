#!/usr/bin/env python3
# Helper for the patch workflow (see mk/mkpatch.sh): edits the staged copy of a source file.
# mk/sp.py REL 'old' 'new' [count]  -- literal replace in staged file (latin-1 safe); asserts found
# mk/sp.py -r REL 'regex' 'repl'     -- regex replace
import sys
ST='build/src-utf8/'
args=sys.argv[1:]
rx=False
if args[0]=='-r': rx=True; args=args[1:]
rel,old,new=args[0],args[1],args[2]
cnt=int(args[3]) if len(args)>3 else 0
p=ST+rel
s=open(p,encoding='latin-1').read()
if rx:
    import re
    n,k=re.subn(old,new,s)
else:
    k=s.count(old)
    n=s.replace(old,new) if cnt==0 else s.replace(old,new,cnt)
if k==0:
    print('NOT FOUND in',rel,':',old[:60]); sys.exit(1)
open(p,'w',encoding='latin-1').write(n)
print('  edit',rel,'(%d)'%k)
