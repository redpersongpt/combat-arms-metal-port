#!/usr/bin/env python3
# mk/vcproj2mk.py - generates mk/game_srcs.mk from the VS2008 .vcproj files of the game modules
# (Release_BR|Win32 configuration). Run from native/:   python3 mk/vcproj2mk.py > mk/game_srcs.mk
#
# For every module it emits (all paths relative to the source tree root $(SRC), in their real
# on-disk case, so they match the staged file names):
#   G_<mod>_SRCS   the .c/.cpp files the project compiles (none is excluded in Release_BR)
#   G_<mod>_INCS   AdditionalIncludeDirectories that exist ($(SRC)-relative; "@ext/..." = Source/src/...)
#   G_<mod>_PCH    the precompiled header (UsePrecompiledHeader=Use), G_<mod>_NOPCH files that
#                  do not use it (mk/game.mk force-includes the PCH header, see there)
#   G_<mod>_DEFS   the project's own PreprocessorDefinitions, without WIN32 (never defined, see
#                  native/README.md) and NDEBUG/_WINDOWS (global). The property-sheet defines
#                  (VSProperties/Release_BR.vsprops -> Shared/VSProperties/Contents_BR.vsprops) are
#                  shared with the engine: mk/contents.mk.
# The Final_BR|Win32 configurations (CA_CONFIG=final, the default build) list the same sources,
# project defines and PCH settings; they differ only by the EAC include directory (CSShared,
# DClient) and the DirectX SDK path - `python3 mk/vcproj2mk.py Final_BR` shows it. _FINAL/__FINAL
# come from the property sheet (mk/contents.mk), so one generated file serves both.
import os, re, sys

SRC = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..',
                                    'Source', 'src', 'CombatArms_UC', 'CombatArms'))
EXT = os.path.normpath(os.path.join(SRC, '..', '..'))      # Source/src (for Source/src/Shared)
CFG = (sys.argv[1] if len(sys.argv) > 1 else 'Release_BR') + '|Win32'

MODULES = [
    # name           vcproj                                               kind
    ('ClientFx',     'GAME/ClientFxDLL/ClientFxDLL.vcproj'),
    ('CSShared',     'GAME/ClientShellDLL/ClientShellShared/ClientShellShared.vcproj'),
    ('CShell',       'GAME/ClientShellDLL/CombatArms/ClientShellDLL.vcproj'),
    ('ObjShared',    'GAME/ObjectDLL/ObjectShared/ObjectShared_Client.vcproj'),
    ('Object',       'GAME/ObjectDLL/CombatArms/Object_Client.vcproj'),
    ('GUIControls',  'GAME/Libs/GUIControls/GUIControls.vcproj'),
    ('DClient',      'GAME/Libs/DoobicClientInterface/DoobicClientInterface.vcproj'),
    ('NMWrapper',    'GAME/Libs/NMWrapper/NMWrapper.vcproj'),
    # static libraries CShell gets through ClientShellShared's solution dependencies
    # (VS2008 "Link Library Dependencies"): UiLib (-> TinyXML), CAHashLib; CryptMgr is a Phase 1 lib.
    ('UiLib',        'LIBS/UiLib/UiLib.vcproj'),
    ('TinyXML',      'LIBS/tinyxml/TinyXML.vcproj', 'Release|Win32'),   # sln: Release_BR -> Release
    ('CAHashLib',    '../../Tools/CAHash/CAHashLib/CAHashLib.vcproj', 'Release|Win32'),
]

def load(p):
    b = open(p, 'rb').read()
    for enc in ('utf-8-sig', 'cp949', 'latin-1'):
        try:
            return b.decode(enc)
        except UnicodeDecodeError:
            pass

def realpath_ci(base, rel):
    """Resolve rel (backslashes, any case) against base on disk; returns the real path or None."""
    cur = base
    for part in re.split(r'[\\/]+', rel):
        if part in ('', '.'):
            continue
        if part == '..':
            cur = os.path.dirname(cur)
            continue
        try:
            names = os.listdir(cur)
        except OSError:
            return None
        m = [n for n in names if n.lower() == part.lower()]
        if not m:
            return None
        cur = os.path.join(cur, m[0])
    return cur

def sheet_defs(path):
    s = load(path)
    out = []
    for m in re.finditer(r'Name="VCCLCompilerTool"\s+PreprocessorDefinitions="([^"]*)"', s):
        out += [d for d in m.group(1).split(';') if d]
    inh = re.search(r'InheritedPropertySheets="([^"]*)"', s)
    if inh:
        for sh in inh.group(1).split(';'):
            p = realpath_ci(os.path.dirname(path), sh)
            if p:
                out = sheet_defs(p) + out
    return out

def rel(p):
    p = os.path.normpath(p)
    if p.startswith(SRC + os.sep) or p == SRC:
        return os.path.relpath(p, SRC)
    return '@ext/' + os.path.relpath(p, EXT)

def parse(vcproj, cfg=CFG):
    path = os.path.join(SRC, vcproj)
    d = os.path.dirname(path)
    s = load(path)
    m = re.search(r'<Configuration\s+Name="%s"(.*?)</Configuration>' % re.escape(cfg), s, re.S)
    c = m.group(1)
    t = re.search(r'Name="VCCLCompilerTool"(.*?)/>', c, re.S).group(1)
    defs = re.search(r'PreprocessorDefinitions="([^"]*)"', t)
    defs = [x for x in (defs.group(1).split(';') if defs else []) if x]
    incs = re.search(r'AdditionalIncludeDirectories="([^"]*)"', t)
    incs = [x.replace('&quot;', '').strip().strip('"') for x in re.split(r'[;,]', incs.group(1).replace('&quot;', '') if incs else '') if x.strip()]
    # precompiled header: MSVC replaces everything up to `#include "<through>"` by the PCH built
    # from the project's own <through> header, whichever file that include would find by path.
    pch_mode = re.search(r'UsePrecompiledHeader="(\d)"', t)
    pch_mode = pch_mode.group(1) if pch_mode else '0'
    pch_thr = re.search(r'PrecompiledHeaderThrough="([^"]*)"', t)
    pch_thr = pch_thr.group(1) if pch_thr else 'stdafx.h'
    pch = None
    if pch_mode in ('1', '2'):
        pp = realpath_ci(d, pch_thr)
        pch = rel(pp) if pp else None
    nopch = []
    srcs, missing = [], []
    for f in re.finditer(r'<File\s+RelativePath="([^"]+)"\s*(/?)>(.*?)(?=<File\s|</Filter>|</Files>)', s, re.S):
        rp, body = f.group(1), f.group(3)
        if not re.search(r'\.(c|cpp|cc|cxx)$', rp, re.I):
            continue
        excl = any(fc.group(1) == cfg and 'ExcludedFromBuild="true"' in fc.group(2)
                   for fc in re.finditer(r'<FileConfiguration\s+Name="([^"]+)"([^>]*)>', body))
        if excl:
            continue
        p = realpath_ci(d, rp)
        mode = pch_mode
        for fc in re.finditer(r'<FileConfiguration\s+Name="([^"]+)"[^>]*>(.*?)</FileConfiguration>', body, re.S):
            if fc.group(1) == cfg:
                mm = re.search(r'UsePrecompiledHeader="(\d)"', fc.group(2))
                if mm:
                    mode = mm.group(1)
        if p:
            srcs.append(rel(p))
            if mode == '0' and pch:
                nopch.append(rel(p))
        else:
            missing.append(rp)
    inc_out, inc_missing = [], []
    for i in incs:
        p = realpath_ci(d, i)
        if p and os.path.isdir(p) and ' ' not in rel(p):   # (the DirectX SDK path: d3d9metal instead)
            r = rel(p)
            if r not in inc_out:
                inc_out.append(r)
        else:
            inc_missing.append(i)
    seen, ddefs = set(), []
    for x in defs:
        if x in ('WIN32', 'NDEBUG', '_WINDOWS') or x in seen:
            continue
        seen.add(x)
        ddefs.append(x)
    return srcs, missing, inc_out, inc_missing, ddefs, pch, nopch

def wrap(name, items):
    if not items:
        return '%s :=\n' % name
    return '%s := \\\n    %s\n' % (name, ' \\\n    '.join(items))

print('# mk/game_srcs.mk - GENERATED by mk/vcproj2mk.py from the game .vcproj files (%s).' % CFG)
print('# Do not edit by hand: change the generator or the exclusion lists in mk/game.mk.\n')
for mod in MODULES:
    name, vc = mod[0], mod[1]
    srcs, missing, incs, inc_missing, defs, pch, nopch = parse(vc, *mod[2:])
    print('# ---- %s: %s (%d sources)' % (name, vc, len(srcs)))
    if missing:
        print('#   missing on disk: %s' % ' '.join(missing))
    if inc_missing:
        print('#   include dirs not in the tree: %s' % ' '.join(inc_missing))
    print('G_%s_VCPROJ := %s' % (name, vc))
    sys.stdout.write(wrap('G_%s_SRCS' % name, srcs))
    sys.stdout.write(wrap('G_%s_INCS' % name, incs))
    sys.stdout.write(wrap('G_%s_DEFS' % name, ['-D' + x for x in defs]))
    print('G_%s_PCH := %s' % (name, pch or ''))
    sys.stdout.write(wrap('G_%s_NOPCH' % name, nopch))
    print()
