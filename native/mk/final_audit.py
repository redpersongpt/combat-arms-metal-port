#!/usr/bin/env python3
# mk/final_audit.py - the _FINAL audit of PLAN_1TO1.md 2.2 item 2 (WP-FINAL).
#
# Lists every translation unit / header of the native build that has preprocessor branches on
# _FINAL/__FINAL, and inside the code that is compiled ONLY in the Final configuration
# (CA_CONFIG=final) the constructs that need a look on macOS:
#   win32   Windows API / compiler-specific calls (registry, processes, windows, debugger, asm,
#           SecureEngine/XignCode macros, ...)
#   path    string literals with a backslash or a data-file extension (file names: Final file names
#           such as C_P.txt / CartList.txt, and backslash paths that need ltc_resolve_path)
#   key     crypt keys (the Final keys of ProfileMgr, the XML loaders, Game\Etc managers)
# and, for the code compiled ONLY in Release (CA_CONFIG=release), the files it writes (fopen/
# ofstream/CreateFile with "w") - those are the Test*.txt debug writers that Final drops.
#
# usage: python3 mk/final_audit.py [-v] [--all] [--files LIST] [--build DIR] > $(BUILD)/final-audit.txt
#   -v: also print every final-only line
#   default: the files of the native build (staged engine + game trees, <build>/src-utf8 and
#   <build>/src-ext); --all: the whole source tree. --build: the build directory (default $BUILD or
#   build) - its staged trees and its obj/ (the "built" column).
# Condition evaluation (both configurations): _FINAL/__FINAL are on in Final only; LTCOMPAT_RETAIL_DATA
# (mk/game.mk) in Release only; the defines of mk/contents.mk + the engine/game ones are on; every
# other switch the Windows projects define (VSProperties/*.vsprops|props, *.vcproj|vcxproj:
# VERSION_US, _DEBUG, WIN32, _ENABLE_XIGNCODE, ...) is off, as are macros #undef'd in the file;
# macros #defined earlier in the same file are on. A condition with any other identifier cannot be
# evaluated: its lines count for both configurations (an over-approximation, never a false "Final
# only").
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVE = os.path.dirname(HERE)
SRC = os.path.normpath(os.path.join(NATIVE, '..', 'Source', 'src', 'CombatArms_UC', 'CombatArms'))
SRCROOT = os.path.normpath(os.path.join(NATIVE, '..', 'Source', 'src'))

def build_dir(args):
    b = args[args.index('--build') + 1] if '--build' in args else os.environ.get('BUILD') or 'build'
    return b if os.path.isabs(b) else os.path.join(NATIVE, b)

def mk_defines():
    """Defines of mk/contents.mk (RELEASE_BR_DEFS + CONTENTS_BR_DEFS) + the engine/game ones."""
    s = open(os.path.join(HERE, 'contents.mk')).read()
    d = set(re.findall(r'-D(\w+)', s))
    d.discard('_FINAL'); d.discard('__FINAL'); d.discard('_USE_EAC')
    d |= {'DE_CLIENT_COMPILE', 'DE_LOCAL_SERVERBIND', 'DIRECTENGINE_COMPILE', '__D3D', '__D3DREND',
          '_WINDOWS', 'LTCOMPAT_GAME', '_CLIENTBUILD', 'CLIENT_OBJECT', '__APPLE__', 'NDEBUG'}
    return d

def project_switches():
    """Every preprocessor switch the Windows projects/property sheets define (any configuration)."""
    names = set()
    for dp, dn, fn in os.walk(SRCROOT):
        for f in fn:
            if not f.lower().endswith(('.vsprops', '.props', '.vcproj', '.vcxproj')):
                continue
            try:
                t = open(os.path.join(dp, f), 'rb').read().decode('latin-1')
            except OSError:
                continue
            for v in re.findall(r'PreprocessorDefinitions="([^"]*)"', t) + \
                     re.findall(r'<PreprocessorDefinitions>([^<]*)<', t):
                for n in re.split(r'[;,\s]+', v.replace('&quot;', '')):
                    n = n.split('=')[0].strip()
                    if re.match(r'^[A-Za-z_]\w*$', n):
                        names.add(n)
    return names

DEFS = mk_defines()
CONFIG_ON = {True: {'_FINAL', '__FINAL'}, False: {'LTCOMPAT_RETAIL_DATA'}}   # final / release only
CONFIG_NAMES = CONFIG_ON[True] | CONFIG_ON[False]
KNOWN_OFF = (project_switches() | {'_USE_EAC', 'WIN32', '_WIN32', '_WIN64', '_DEBUG', '_MSC_VER', '__LINUX',
             '_XBOX', '_PS2', '__PS2', '__XBOX'}) - DEFS - CONFIG_NAMES

def eval_cond(expr, final, local):
    """Evaluate a #if expression for one configuration: True/False, or None if it cannot be
    evaluated (an unknown identifier). local: macros #defined (True) / #undef'd (False) so far."""
    e = re.sub(r'//.*', '', expr)
    e = re.sub(r'/\*.*?\*/', '', e)
    unknown = []
    def value(name):
        if name in CONFIG_NAMES:
            return name in CONFIG_ON[final]
        if name in local:
            return local[name]
        if name in DEFS:
            return True
        if name in KNOWN_OFF:
            return False
        return None
    def dfn(m):
        v = value(m.group(1) or m.group(2))
        if v is None:
            unknown.append(m.group(0))
            return '0'
        return '1' if v else '0'
    e = re.sub(r'defined\s*\(\s*(\w+)\s*\)|defined\s+(\w+)', dfn, e)
    def ident(m):
        name = m.group(0)
        if name in ('and', 'or', 'not'):
            return name
        v = value(name)
        if v is None or (v and name not in CONFIG_NAMES):
            unknown.append(name)       # a defined macro's numeric value is not known either
            return '0'
        return '1' if v else '0'
    e = re.sub(r'\b[A-Za-z_]\w*\b', ident, e)
    if unknown:
        return None
    e = re.sub(r'\b(\d+)[uUlL]+\b', r'\1', e)
    e = e.replace('&&', ' and ').replace('||', ' or ')
    e = re.sub(r'!(?!=)', ' not ', e)
    try:
        return bool(eval(e, {}, {}))
    except Exception:
        return None

def classify(lines):
    """Per line: 'F' (Final only), 'R' (Release only), '' (both/unknown/neither). Conditional lines
    (#if/#else/#endif...) are ''; #define/#undef lines are classified like code.
    Each line's state is (possibly active in Final, possibly active in Release); a branch whose
    condition cannot be evaluated is possibly active wherever its group is not definitely taken."""
    out = [''] * len(lines)
    stack = []                # entries: parent state, definitely-taken (final, release)
    cur = (True, True)
    local = {}
    def ev(expr):
        vf, vr = eval_cond(expr, True, local), eval_cond(expr, False, local)
        return vf, vr
    def branch(top, expr):
        p, (df, dr) = top['parent'], top['taken']
        vf, vr = ev(expr) if expr is not None else (True, True)
        af = p[0] and not df and (vf is not False)
        ar = p[1] and not dr and (vr is not False)
        top['taken'] = (df or vf is True, dr or vr is True)
        return (af, ar)
    for i, raw in enumerate(lines):
        line = raw.strip()
        m = re.match(r'#\s*(if|ifdef|ifndef|elif|else|endif|define|undef)\b(.*)', line)
        if m:
            kw, rest = m.group(1), m.group(2).strip()
            if kw in ('if', 'ifdef', 'ifndef'):
                if kw == 'ifdef':
                    expr = 'defined(%s)' % rest.split()[0] if rest else '0'
                elif kw == 'ifndef':
                    expr = '!defined(%s)' % rest.split()[0] if rest else '0'
                else:
                    expr = rest
                top = {'parent': cur, 'taken': (False, False)}
                stack.append(top)
                cur = branch(top, expr)
            elif kw == 'elif' and stack:
                cur = branch(stack[-1], rest)
            elif kw == 'else' and stack:
                cur = branch(stack[-1], None)
            elif kw == 'endif' and stack:
                cur = stack.pop()['parent']
            if kw not in ('define', 'undef'):
                continue
            if cur[0] or cur[1]:      # #define/#undef: tracked, and classified like code below
                name = re.match(r'(\w*)', rest).group(1)
                if name and name not in CONFIG_NAMES:
                    local[name] = kw == 'define'
        if cur == (True, False):
            out[i] = 'F'
        elif cur == (False, True):
            out[i] = 'R'
    return out

WIN32_RE = re.compile(r'\b(Reg(?:Open|Create|Query|Set|Close|Delete|Enum)\w*|CreateProcess\w*|ShellExecute\w*|WinExec|'
    r'MessageBox\w*|FindWindow\w*|SetWindow\w*|GetWindow\w*|PostMessage\w*|SendMessage\w*|GetAsyncKeyState|'
    r'GetModuleFileName\w*|GetModuleHandle\w*|LoadLibrary\w*|GetProcAddress|VirtualProtect|IsDebuggerPresent|'
    r'CheckRemoteDebuggerPresent|OutputDebugString\w*|ExitProcess|TerminateProcess|CreateMutex\w*|OpenMutex\w*|'
    r'GetPrivateProfile\w*|WritePrivateProfile\w*|SHGetFolderPath\w*|SHGetSpecialFolder\w*|GetTempPath\w*|'
    r'CreateFile\w*|DeleteFile\w*|CopyFile\w*|MoveFile\w*|FindFirstFile\w*|GetVersionEx\w*|GetComputerName\w*|'
    r'Internet\w+|Http\w+Request\w*|URLDownload\w*|CoCreateInstance|CoInitialize\w*|Crypt\w+|Nt\w+|Zw\w+|'
    r'__try|__except|_asm|__asm|int\s+3|DebugBreak|SetUnhandledExceptionFilter|MiniDump\w*|'
    r'XignCode\w*|Xigncode\w*|ZCWAVE\w*|EAC\w*|VM_START\w*|VM_END\w*|CODEREPLACE_\w+|ENCODE_START|ENCODE_END|'
    r'CLEAR_START|CLEAR_END|SECURE_\w+|WL\w+_\w+|CHECK_PROTECTION|CHECK_CODE_INTEGRITY|'
    r'GetSystemMetrics|EnumDisplay\w+|ChangeDisplaySettings\w*|timeBeginPeriod|SetThreadPriority|'
    r'SetPriorityClass|GetCursorPos|SetCursorPos|ClipCursor|ShowCursor|GetForegroundWindow|SetForegroundWindow|'
    r'ImmGetContext|Imm\w+|GetKeyboardLayout\w*|GetTickCount\w*|timeGetTime|timeEndPeriod|QueryPerformance\w+|'
    r'Sleep|SleepEx|GetLocalTime|GetSystemTime\w*|CreateThread|WaitFor\w+Object\w*|Interlocked\w+|'
    r'CreateEvent\w*|SetEvent|ResetEvent|EnterCriticalSection|LeaveCriticalSection|GetLastError|'
    r'GetCurrentProcess\w*|GetCurrentThread\w*|MultiByteToWideChar|WideCharToMultiByte|lstrcpy\w*|lstrlen\w*|'
    r'wsprintf\w*|GetDC|ReleaseDC|CreateFont\w*|SelectObject|TextOut\w*|GetTextExtent\w*)\b')
# MSVC-only CRT forms (compat/ provides most; listed so each Final-only use gets a look)
CRT_RE = re.compile(r'\b(_snprintf|_snwprintf|_vsnprintf|_vsnwprintf|_\w+_s|\w+_s(?=\s*\()|_itoa|_itow|_ltoa|_ultoa|'
    r'_i64toa|_atoi64|_strlwr|_strupr|_wcslwr|_wcsupr|_stricmp|_strnicmp|_wcsicmp|_wcsnicmp|_strdup|_wcsdup|'
    r'_splitpath|_wsplitpath|_makepath|_fullpath|_access|_waccess|_mkdir|_wmkdir|_rmdir|_getcwd|_wgetcwd|'
    r'_chdir|_findfirst\w*|_findnext\w*|_findclose|_beginthread\w*|_endthread\w*|_tcs\w+|_t(?:printf|fopen)|'
    r'_wfopen|_wtoi|_wtof|_wcstoi64|_fseeki64|_ftelli64|_stat64|_wstat\w*|_controlfp|_control87|_ftime\w*|'
    r'__noop|_countof|_alloca|__debugbreak|__cpuid|_byteswap\w+|_rotl|_rotr)\b')
PATH_RE = re.compile(r'"((?:[^"\\]|\\.)*(?:\\\\|\.(?:txt|xml|cfg|ini|prf|dat|log|rez|dtx|wav|bik|dll|exe|lto|fxd|jpg|bmp|tga))(?:[^"\\]|\\.)*)"', re.I)
KEY_RE = re.compile(r'(?i)(crypt\w*key|\bkey\b\s*=|pszKey|szKey|pCryptKey|_KEY\b|XmlKey|cryptkey)')
WRITE_RE = re.compile(r'(fopen\w*\s*\([^;]*"[wa]b?\+?"|ofstream|_wfopen|CreateFile\w*\s*\([^;]*GENERIC_WRITE|SaveFile|WriteFile)')

# The patches the Final build needed outside WP-FINAL's listed files (PLAN_1TO1.md 2.2: "_FINAL
# denetiminin gerektirdiği, başka WP'ye ait olmayan oyun ve motor yamaları" - published with the audit).
AUDIT_PATCHES = [
    ('engine/sys/mac/render_link_null.cpp', 'GetFrameStats under #ifndef _FINAL: Final rendererframestats.h '
     'defines it inline (headless null renderer only)'),
    ('mk/wirelayout.py, game/wire/wire_layout_game.cpp', 'layout checker measures both configurations; '
     'CA_NAIgnoreSSo/CA_NAIgnoreSSoEx (Release-only structs) under #ifndef _FINAL'),
    ('native/Makefile', 'includes mk/flags.mk (flags stamp); documents CA_CONFIG'),
]

def read(p):
    b = open(p, 'rb').read()
    for enc in ('utf-8', 'cp949', 'latin-1'):
        try:
            return b.decode(enc)
        except UnicodeDecodeError:
            pass

def build_files(build):
    files = []
    for root in (os.path.join(build, 'src-utf8'), os.path.join(build, 'src-ext')):
        for dp, dn, fn in os.walk(root):
            for f in fn:
                if re.search(r'\.(c|cpp|cc|h|hpp|inl)$', f, re.I):
                    files.append(os.path.join(dp, f))
    return files

def main():
    args = sys.argv[1:]
    verbose = '-v' in args
    build = build_dir(args)
    if '--all' in args:
        files = []
        for dp, dn, fn in os.walk(SRC):
            for f in fn:
                if re.search(r'\.(c|cpp|cc|h|hpp|inl)$', f, re.I):
                    files.append(os.path.join(dp, f))
    elif '--files' in args:
        files = open(args[args.index('--files') + 1]).read().split()
    else:
        files = build_files(build)
    objs = set()
    objroot = os.path.join(build, 'obj')
    for dp, dn, fn in os.walk(objroot):
        for f in fn:
            if f.endswith('.o'):
                objs.add(os.path.splitext(f)[0].lower())
    nfiles = nf = nr = 0
    report = []
    for p in sorted(files):
        try:
            text = read(p)
        except OSError:
            continue
        if 'FINAL' not in text:
            continue
        lines = text.split('\n')
        if not any(re.match(r'\s*#\s*(if|ifdef|ifndef|elif).*\b_?_FINAL\b', l) for l in lines):
            continue
        nfiles += 1
        cls = classify(lines)
        fl = [(i, lines[i]) for i in range(len(lines)) if cls[i] == 'F']
        rl = [(i, lines[i]) for i in range(len(lines)) if cls[i] == 'R']
        nf += len(fl); nr += len(rl)
        rel = os.path.relpath(p, NATIVE)
        base = os.path.splitext(os.path.basename(p))[0].lower()
        built = 'built' if (base in objs or p.endswith(('.h', '.hpp', '.inl'))) else 'not built'
        items = []
        for i, l in fl:
            code = re.sub(r'//.*', '', l)
            for m in WIN32_RE.finditer(code):
                items.append('  F:%d win32 %s | %s' % (i + 1, m.group(1), l.strip()[:120]))
            for m in CRT_RE.finditer(code):
                items.append('  F:%d crt   %s | %s' % (i + 1, m.group(1), l.strip()[:120]))
            for m in PATH_RE.finditer(code):
                items.append('  F:%d path "%s"' % (i + 1, m.group(1)[:100]))
            if (KEY_RE.search(code) and '"' in code) or 'COMBAT_CRYPT_' in code:
                items.append('  F:%d key  %s' % (i + 1, l.strip()[:120]))
        if verbose:
            items += ['  F:%d      %s' % (i + 1, l.rstrip()[:140]) for i, l in fl if l.strip()]
        for i, l in rl:
            code = re.sub(r'//.*', '', l)
            if WRITE_RE.search(code):
                items.append('  R:%d write %s' % (i + 1, l.strip()[:120]))
        report.append('%s  [%s] final-only %d lines, release-only %d lines%s' % (rel, built, len(fl), len(rl),
                      '' if items else ''))
        report.extend(sorted(set(items), key=lambda s: int(re.search(r':(\d+)', s).group(1))))
    print('# _FINAL audit (mk/final_audit.py): %d files with _FINAL branches, %d final-only lines, '
          '%d release-only lines' % (nfiles, nf, nr))
    print('# F:<line> = compiled only with CA_CONFIG=final, R:<line> = only with CA_CONFIG=release')
    print('# win32 = Windows API, crt = MSVC-only CRT form, key = crypt key, path = file name/backslash path,')
    print('# write = file writer (Release-only Test*.txt writers). Patches the Final build needed outside')
    print('# WP-FINAL\'s files:')
    for f, why in AUDIT_PATCHES:
        print('#   %s: %s' % (f, why))
    print('\n'.join(report))

if __name__ == '__main__':
    main()
