#!/usr/bin/env python3
# mk/wirelayout.py - wire layout checks of the lobby/launch/auth protocol structs (run from native/).
#
# The client talks to the Windows lobby/auth/launch servers with raw, #pragma pack(1) structs
# (Source/src/Shared/{Client_Lobby,Lobby_Client,TypeDefine}.h and
# GAME/Libs/DoobicClientInterface/Protocol_*.h). Their sizes must be identical to the 32-bit
# Windows build. This script
#   1. stages the PRISTINE headers (no native port patches) to build/wire-win and compiles a probe
#      for i686-pc-windows-msvc (MSVC x86 layout rules, no system headers: game/wire/win32_prelude.h)
#      that records sizeof() of every top-level struct, with the Release_BR defines;
#   2. compiles the same probe natively (arm64, the game's flags, the PATCHED headers);
#   3. writes game/wire/wire_layout_game.cpp: one static_assert(sizeof(T) == <Win32 size>) per
#      struct, compiled into the DoobicClientInterface library (mk/game.mk), and prints mismatches.
# The Win32 reference is measured for both build configurations (mk/contents.mk: Release_BR, and
# Final_BR = + _FINAL __FINAL); structs that exist in one configuration only (Protocol_Client_Auth.h:
# CA_NAIgnoreSSo* are !_FINAL) are emitted under #ifndef _FINAL / #ifdef _FINAL. The native probe
# uses the game flags of the configured build (CA_CONFIG).
# usage: python3 mk/wirelayout.py   (needs `make game-stage`)
import os, re, subprocess, sys

SRC = '../Source/src/CombatArms_UC/CombatArms'
WIN = 'build/wire-win'
DCI = 'GAME/Libs/DoobicClientInterface'
HEADERS = ['Protocol_Client_Lobby.h', 'Protocol_Lobby.h', 'Protocol_Client_Auth.h', 'Protocol_Auth.h',
           'Protocol_Client_Launch.h', 'Protocol_Launch.h', 'Protocol_Game.h']
SCAN = [WIN + '/Shared/' + h for h in ('TypeDefine.h', 'Client_Lobby.h', 'Lobby_Client.h', 'Dserver_Launch.h', 'Launch_Dserver.h')] + \
       [WIN + '/dci/' + h for h in ['Protocol_Base.h', 'Protocol_TypeDefine.h', 'AuthServer_TypeDefine.h'] + HEADERS]

def sh(cmd):
    r = subprocess.run(cmd, shell=True, capture_output=True, text=True, errors='replace')
    return r.returncode, r.stdout + r.stderr

def make_vars():
    # flags of the game build: ask make for them
    # (-W: print the compile command even when the object is up to date)
    rc, out = sh("make -s -n -W build/src-utf8/GAME/Libs/DoobicClientInterface/Msge.cpp "
                 "build/obj/game/DClient/GAME/Libs/DoobicClientInterface/Msge.o 2>/dev/null | grep -- '-c '")
    m = re.search(r'clang\+\+ (.*?) -c build/', out)
    return m.group(1) if m else None

def main():
    for sub, src in (('Shared', '../Source/src/Shared'), ('dci', SRC + '/' + DCI)):
        for f in os.listdir(src):
            if f.endswith('.h'):
                sh('sh mk/stage.sh "%s/%s" "%s/%s/%s" auto /nonexistent' % (src, f, WIN, sub, f))
    os.makedirs(WIN + '/_/_/_/_/_', exist_ok=True)

    defs = open('mk/contents.mk').read()
    final_defs = ('-D_FINAL', '-D__FINAL')
    base = [d for d in re.findall(r'-D\w+', defs) if d not in final_defs]
    seen = set()
    base = [d for d in base if not (d in seen or seen.add(d))]
    cfgs = {'release': ' '.join(base), 'final': ' '.join(base + list(final_defs))}
    with open('build/wire-names.cpp', 'w') as f:
        for h in HEADERS:
            f.write('#include "%s"\n' % h)

    def wflags_for(cdefs):
        return ('-target i686-pc-windows-msvc -std=c++17 -fms-extensions -fms-compatibility -fshort-wchar '
                '-nostdinc -nostdinc++ -Wno-everything -include game/wire/win32_prelude.h %s -I%s/dci -I%s/_/_/_/_/_'
                % (cdefs, WIN, WIN))

    def struct_names(wflags):
        # struct names: from the preprocessed headers (only what the configuration compiles), top level only
        rc, pp = sh('clang++ %s -E build/wire-names.cpp' % wflags)
        if rc:
            print(pp[:4000]); sys.exit('preprocessing failed')
        text, keep = [], False
        for line in pp.split('\n'):
            m = re.match(r'# \d+ "([^"]+)"', line)
            if m:
                fn = os.path.normpath(m.group(1))
                keep = any(fn.endswith(os.path.basename(x)) for x in SCAN)
                text.append('\n')
                continue
            text.append(line + '\n' if keep else '\n')
        s2 = ''.join(text)
        names, depth = [], 0
        for m in re.finditer(r'\{|\}|\bstruct\s+(\w+)\s*(?::[^{;]*)?\{', s2):
            t = m.group(0)
            if t == '{':
                depth += 1
            elif t == '}':
                depth -= 1
            else:
                pre = s2[max(0, m.start() - 60):m.start()]
                if depth == 0 and not re.search(r'template\s*<[^>]*>\s*$', pre) and m.group(1) not in names:
                    names.append(m.group(1))
                depth += 1
        return names

    def write_probe(probe, names):
        with open(probe, 'w') as f:
            for h in HEADERS:
                f.write('#include "%s"\n' % h)
            f.write('extern "C" const unsigned g_wire_sizes[] = {\n')
            for n in names:
                f.write('  sizeof(%s),\n' % n)
            f.write('};\n')

    def sizes(ll):
        t = open(ll).read()
        m = re.search(r'@g_wire_sizes = [^\[]*\[\d+ x i32\] \[([^\]]*)\]', t)
        return [int(x.split()[-1]) for x in m.group(1).split(',')]

    # 1. Win32 reference, per configuration
    ref = {}
    for cfg in ('release', 'final'):
        wf = wflags_for(cfgs[cfg])
        nm = struct_names(wf)
        probe = 'build/wire-probe-%s.cpp' % cfg
        write_probe(probe, nm)
        rc, out = sh('clang++ %s -S -emit-llvm -o build/wire-win-%s.ll %s' % (wf, cfg, probe))
        if rc:
            print(out[:6000]); sys.exit('Win32 probe failed (%s)' % cfg)
        ref[cfg] = (nm, sizes('build/wire-win-%s.ll' % cfg))
    # 2. native probe with the game flags of the configured build
    flags = make_vars()
    if not flags:
        sys.exit('could not get the game compile flags from make')
    cur = 'final' if re.search(r'-D_FINAL\b', flags) else 'release'
    names, w = ref[cur]
    probe = 'build/wire-probe.cpp'
    write_probe(probe, names)
    flags = re.sub(r'\s-M\S*', ' ', flags)
    rc, out = sh('clang++ %s -Wno-everything -S -emit-llvm -o build/wire-mac.ll %s' % (flags, probe))
    if rc:
        print(out[:6000]); sys.exit('native probe failed')
    n = sizes('build/wire-mac.ll')
    bad = [(names[i], w[i], n[i]) for i in range(len(names)) if w[i] != n[i]]
    out = ['// game/wire/wire_layout_game.cpp - GENERATED by mk/wirelayout.py: sizes of the lobby / auth /',
           '// launch protocol structs in the 32-bit Windows build (i686-pc-windows-msvc probe of the',
           '// original headers). The native build must match them byte for byte.',
           '#include "stdafx.h"']
    out += ['#include "%s"' % h for h in HEADERS]
    out.append('')
    rs = dict(zip(*ref['release'])); fs = dict(zip(*ref['final']))
    order = list(ref['release'][0]) + [x for x in ref['final'][0] if x not in rs]
    def sa(nm, size):
        return 'static_assert(sizeof(%s) == %d, "%s: Win32 size %d");' % (nm, size, nm, size)
    for nm in order:
        if nm in rs and nm in fs and rs[nm] == fs[nm]:
            out.append(sa(nm, rs[nm]))
        else:
            if nm in rs:
                out += ['#ifndef _FINAL   // Release_BR only', sa(nm, rs[nm]), '#endif']
            if nm in fs:
                out += ['#ifdef _FINAL    // Final_BR only', sa(nm, fs[nm]), '#endif']
    open('game/wire/wire_layout_game.cpp', 'w').write('\n'.join(out) + '\n')
    print('%d structs (%s), %d mismatches; %d Release_BR-only, %d Final_BR-only' % (len(names), cur, len(bad),
          len([x for x in rs if x not in fs]), len([x for x in fs if x not in rs])))
    for b in bad:
        print('  %-40s win32 %6d  native %6d' % b)

main()
