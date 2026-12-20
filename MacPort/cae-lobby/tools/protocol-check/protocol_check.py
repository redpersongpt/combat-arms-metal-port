#!/usr/bin/env python3
"""protocol_check.py - check (and generate) cae-lobby's wire protocol against the game's own headers.

The emulator talks to the Combat Arms BR client, whose wire structs and protocol IDs are defined in
  Source/src/Shared/{Client_Lobby,Lobby_Client,TypeDefine}.h
  Source/src/CombatArms_UC/CombatArms/GAME/Libs/DoobicClientInterface/Protocol_{Client_Auth,Auth,Base}.h
compiled with the defines of the client's own property sheets. Three builds talk to the emulator:
  Release_BR  CombatArms/VSProperties/Release_BR.vsprops + Shared/VSProperties/Contents_BR.vsprops
              (with _USE_EAC) - the reference: the generated IDs, names and layouts come from it
  Final_BR    Final_BR.vsprops + Contents_BR.vsprops: the shipped Engine.exe/CShell.dll (Wine client);
              _FINAL/__FINAL, _ENABLE_XIGNCODE, CHECK_MODULE_INTEGRITY, ENABLE_SECURE_* instead of
              NOT_CHECK_MODULE_INTEGRITY/DISABLE_SECURE_*
  native      native/mk/contents.mk: Release_BR without _USE_EAC (EasyAntiCheat is not ported)
`check` compares cae-lobby with all three: every ID a build has must be in cae-lobby with its value,
and every wire struct must have the same layout. IDs that only some builds have (CL_ANTIHACK exists
only with _USE_EAC) are listed, not errors.

What it does
  1. Win32 reference: compiles a probe of the ORIGINAL headers for i686-pc-windows-msvc (MSVC x86
     layout rules, wchar_t = 2 bytes, no system headers: win32_prelude.h) and reads
       - every enumerator of PROTOCOL_CA / PROTOCOL_AC / PROTOCOL_CL / PROTOCOL_LC (values from the IR),
       - the record layout of every struct (-fdump-record-layouts-canonical),
       - which struct carries which ID (the SetID(...) in its Init()), and whether it is variable
         length (SetCount / computed SetSize).
  2. The same for cae-lobby (native arm64, its own flags): its enums and every wire struct
     (`struct x : c_protocol` / `c_response`, each with `static constexpr std::int32_t ID`).
  3. Compares
       - IDs by name (value equal; cae names that the BR client does not have are errors),
       - each cae wire struct with the game struct of the same ID: sizeof(cae) == sizeof(game) + 8
         (cae structs include the 8-byte CMsge MSGHEAD) and the flattened layout - every primitive
         element (offset, size), arrays and nested structs expanded - must be identical,
       - the names of fields that start at the same offset (Hungarian prefixes, case and
         underscores ignored; reviewed exceptions in ALIASES), which catches shifted fields of equal
         type that the layout alone cannot see,
       - responses sent bare (`send( ID )`: 16-byte Protocol+Response body) against the game struct,
       - IDs and wire struct layouts again for the Final_BR and native define sets.
  4. `gen` writes the generated files (src/protocol_ids.hpp, src/protocol_names.inc,
     src/wire_layout.hpp, tests/wire_win32.json); `check` also fails if they are stale.
  5. `check --dll CShell.dll` (repeatable) also looks for the inlined Init() of every client->server
     struct (ID and Win32 size) in a shipped client binary, e.g. MacPort/Client/Game/CShell.dll.

usage: protocol_check.py [check|gen] [-v] [--dll PATH ...]
"""
import json, os, re, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LOBBY = os.path.normpath(os.path.join(HERE, '..', '..'))
REPO = os.path.normpath(os.path.join(LOBBY, '..', '..'))
SHARED = os.path.join(REPO, 'Source', 'src', 'Shared')
DCI = os.path.join(REPO, 'Source', 'src', 'CombatArms_UC', 'CombatArms', 'GAME', 'Libs', 'DoobicClientInterface')
CONTENTS_MK = os.path.join(REPO, 'native', 'mk', 'contents.mk')
GAME_HEADERS = ['Protocol_Client_Auth.h', 'Protocol_Auth.h', 'Protocol_Client_Lobby.h', 'Protocol_Lobby.h']
ENUMS = ['PROTOCOL_CL', 'PROTOCOL_CA', 'PROTOCOL_AC', 'PROTOCOL_LC']   # order of the generated header
CAE_SRC = os.path.join(LOBBY, 'src')
GEN_IDS = os.path.join(CAE_SRC, 'protocol_ids.hpp')
GEN_NAMES = os.path.join(CAE_SRC, 'protocol_names.inc')
GEN_LAYOUT = os.path.join(CAE_SRC, 'wire_layout.hpp')
GEN_JSON = os.path.join(LOBBY, 'tests', 'wire_win32.json')
MSG_HEAD = 8    # CMsge MSGHEAD {id, size}: part of every cae wire struct, not of the game structs

CLIENT_PROPS = os.path.join(REPO, 'Source', 'src', 'CombatArms_UC', 'CombatArms', 'VSProperties')
# native/mk/contents.mk defines, used only when it is not there (copy of it, 2026-10-06).
FALLBACK_DEFS = ('__BR VERSION_BR NOT_CHECK_MODULE_INTEGRITY DISABLE_SECURE_MACRO DISABLE_SECURE_LIB_LINK '
                 '_NEW_CLIENT_TYPE _KEEPALIVE_CLIENT _RoomNameChange CA_DISABLE_SHIFTING ADD_BANNER _SALE_PROMOTION '
                 '_SeasonalRanking _HourlyLobbyChatLog _RentSystem FREEITEM_ROTATION _PERK_RENEWAL_ _ItemGrade '
                 '_DISCARD_ _PVE_CABIN2_ MYST_CHOICE _MGM _GH _GM_CLIENT_TYPE COVER_MARK _HISEC_MSG_ DT_SYSTEM '
                 '_Name_BG_ _GearOption _WINDOW_MODE _STRICT_CHECK_DEVICELOST _USE_Direct3D9Ex _AUTO_EQUIP_ '
                 'SNOWBALL_RECOVER _WeaponOptionEX INGAME_EQUIP_INFO _MonthlyPass _GM_NickCheck _SinglePlay _OFCR '
                 '_Ladder COMBAT_MARBLE _renew_SinglePlay _BotTutorial _GROUP_INBOX DISPLAY_ITEM_COUNT _REMOVE_CONVERT '
                 'PC_ROOM_IP FREEPASS_GOLD _EchoServer BUY_NORMAL _MILMAN2_GAME_ROOM_PORT').split()

VERBOSE = False


def log(*a):
    if VERBOSE:
        print(*a)


def run(cmd, cwd=None):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace')
    if r.returncode:
        sys.stderr.write(r.stdout[-4000:] + r.stderr[-6000:])
        sys.exit('command failed: %s' % ' '.join(cmd[:6]))
    return r.stdout


def dedup(seq):
    out = []
    for d in seq:
        if d not in out:
            out.append(d)
    return out


def native_defines():
    """the native port's set: native/mk/contents.mk (Release_BR without _USE_EAC)"""
    if os.path.exists(CONTENTS_MK):
        out = dedup(re.findall(r'-D(\w+)', open(CONTENTS_MK).read()))
        if out:
            return out
    return list(FALLBACK_DEFS)


def vsprops_defines(path):
    """compiler defines (VCCLCompilerTool PreprocessorDefinitions) of a VS2008 property sheet,
    those of its InheritedPropertySheets first"""
    if not os.path.exists(path):
        sys.exit('property sheet not found: %s' % path)
    text = open(path, encoding='utf-8-sig', errors='replace').read()
    out = []
    m = re.search(r'InheritedPropertySheets="([^"]*)"', text)
    for rel in (m.group(1).split(';') if m else []):
        if rel.strip():
            out += vsprops_defines(os.path.normpath(os.path.join(os.path.dirname(path), rel.strip().replace('\\', '/'))))
    m = re.search(r'Name="VCCLCompilerTool"[^>]*?PreprocessorDefinitions="([^"]*)"', text)
    if m:
        out += [d.strip() for d in m.group(1).split(';') if d.strip()]
    return dedup(out)


def windows_defines(config):
    """the Windows client's set for `config` (Release_BR, Final_BR): CombatArms/VSProperties/<config>.vsprops
    and the Contents_BR.vsprops it inherits"""
    return vsprops_defines(os.path.join(CLIENT_PROPS, config + '.vsprops'))


# ----------------------------------------------------------------------------------------------
# small C++ text helpers

def strip_comments(s):
    s = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), s, flags=re.S)
    return re.sub(r'//[^\n]*', '', s)


def split_top(s, sep=','):
    out, depth, cur = [], 0, []
    for ch in s:
        if ch in '([{':
            depth += 1
        elif ch in ')]}':
            depth -= 1
        if ch == sep and depth == 0:
            out.append(''.join(cur))
            cur = []
        else:
            cur.append(ch)
    out.append(''.join(cur))
    return out


def enum_names(text, enum):
    m = re.search(r'\benum\s+%s\b[^{;]*\{(.*?)\}\s*;' % enum, text, re.S)
    if not m:
        return []
    names = []
    for e in split_top(m.group(1)):
        mm = re.match(r'\s*([A-Za-z_]\w*)', e)
        if mm:
            names.append(mm.group(1))
    return names


def top_level_structs(text):
    """yield (name, bases, body) of every non-template struct defined at brace depth 0 of `text`
    (namespaces are transparent)."""
    i, n = 0, len(text)
    depth_stack = []          # True for namespace braces (transparent)
    pat = re.compile(r'\b(namespace\s+\w*\s*\{)|\b(struct|class)\s+(\w+)\s*(final\s*)?(:[^{;]*)?\{|[{}]')
    while True:
        m = pat.search(text, i)
        if not m:
            return
        tok = m.group(0)
        if m.group(1):
            depth_stack.append(True)
            i = m.end()
            continue
        if tok == '{':
            depth_stack.append(False)
            i = m.end()
            continue
        if tok == '}':
            if depth_stack:
                depth_stack.pop()
            i = m.end()
            continue
        # struct definition
        start = m.end()
        d, j = 1, start
        while j < n and d:
            if text[j] == '{':
                d += 1
            elif text[j] == '}':
                d -= 1
            j += 1
        at_top = all(depth_stack)
        pre = text[max(0, m.start() - 80):m.start()]
        if at_top and not re.search(r'template\s*<[^;{}]*>\s*$', pre):
            yield m.group(3), (m.group(5) or '').lstrip(':').strip(), text[start:j - 1]
        i = j


# ----------------------------------------------------------------------------------------------
# record layouts (clang -fdump-record-layouts-canonical)

PRIM = {
    'win': {'char': 1, 'signed char': 1, 'unsigned char': 1, 'bool': 1, 'short': 2, 'unsigned short': 2,
            'wchar_t': 2, 'char16_t': 2, 'int': 4, 'unsigned int': 4, 'long': 4, 'unsigned long': 4,
            'float': 4, 'long long': 8, 'unsigned long long': 8, 'double': 8, '__int64': 8,
            'unsigned __int64': 8, '_Bool': 1},
    'mac': {'char': 1, 'signed char': 1, 'unsigned char': 1, 'bool': 1, 'short': 2, 'unsigned short': 2,
            'char16_t': 2, 'int': 4, 'unsigned int': 4, 'float': 4, 'long long': 8, 'unsigned long long': 8,
            'double': 8, 'long': 8, 'unsigned long': 8, '_Bool': 1},
}
LINE = re.compile(r'^\s*(\d+)(?::(\d+)-(\d+))? \| ( *)(.*?)\s*$')


class Record:
    def __init__(self, name):
        self.name, self.size, self.lines = name, None, []   # lines: (offset, indent, text, bitfield)


def parse_layouts(dump):
    recs, cur = {}, None
    for line in dump.split('\n'):
        if line.startswith('*** Dumping AST Record Layout'):
            cur = None
            continue
        m = re.search(r'\[sizeof=(\d+)', line)
        if m and cur is not None:
            cur.size = int(m.group(1))
            recs.setdefault(cur.name, cur)
            cur = None
            continue
        m = LINE.match(line)
        if not m:
            continue
        off, indent, text = int(m.group(1)), len(m.group(4)), m.group(5)
        if cur is None:
            if indent == 0:
                name = re.sub(r'^(struct|class|union)\s+', '', text)
                cur = Record(name)
            continue
        cur.lines.append((off, indent, text, m.group(2) is not None))
    return recs


def field_type_name(text):
    """'unsigned long m_dwRID' -> ('unsigned long', 'm_dwRID'); bases -> (type, None)."""
    t = re.sub(r'\s*\((empty|base|primary base|virtual base|vftable pointer|vbtable pointer)\)', '', text).strip()
    if text.rstrip().endswith('(base)') or '(primary base)' in text or '(virtual base)' in text:
        return t, None
    m = re.match(r'^(.*\S)\s+([A-Za-z_]\w*)$', t)
    if not m:
        return t, None
    return m.group(1), m.group(2)


class Flat:
    """flattened layout: list of (offset, size, path) primitive elements, arrays expanded."""

    def __init__(self, recs, abi):
        self.recs, self.abi, self.memo, self.errors = recs, abi, {}, []

    def prim_size(self, t):
        if t.startswith('enum '):
            return 4
        if '*' in t or '(' in t:
            self.errors.append('pointer/function type on the wire: ' + t)
            return 4 if self.abi == 'win' else 8
        s = PRIM[self.abi].get(t)
        if s is None:
            self.errors.append('unknown primitive type: %r' % t)
            return 0
        return s

    def record(self, name):
        if name in self.memo:
            return self.memo[name]
        r = self.recs.get(name)
        if r is None:
            self.errors.append('no layout dumped for record %r' % name)
            self.memo[name] = (0, [])
            return self.memo[name]
        elems = []
        lines = r.lines
        for k, (off, indent, text, bit) in enumerate(lines):
            nxt = lines[k + 1][1] if k + 1 < len(lines) else -1
            if nxt > indent:
                continue                    # record / base expanded on the following lines
            if '(empty)' in text or 'vftable pointer' in text or 'vbtable pointer' in text:
                continue
            t, fname = field_type_name(text)
            if fname is None:
                continue
            if bit:
                self.errors.append('bit-field %s in %s' % (fname, name))
            path = self.path_of(lines, k, fname)
            elems.extend(self.expand(t, off, path))
        self.memo[name] = (r.size, elems)
        return self.memo[name]

    def path_of(self, lines, k, fname):
        # dotted path from the enclosing named fields (bases are transparent)
        parts, indent = [fname], lines[k][1]
        for j in range(k - 1, -1, -1):
            if lines[j][1] < indent:
                indent = lines[j][1]
                t, n = field_type_name(lines[j][2])
                if n is not None and n not in ('__elems_', '_Elems'):
                    parts.append(n)
        return '.'.join(reversed([p for p in parts if p not in ('__elems_', '_Elems')]))

    def expand(self, t, off, path):
        m = re.match(r'^(.*?)((?:\[\d+\])+)$', t)
        dims = [int(x) for x in re.findall(r'\[(\d+)\]', m.group(2))] if m else []
        et = m.group(1).strip() if m else t
        count = 1
        for d in dims:
            count *= d
        rm = re.match(r'^(struct|class|union)\s+(.*)$', et)
        out = []
        if rm:
            rsize, relems = self.record(rm.group(2))
            for i in range(count):
                base = off + i * rsize
                ip = path + ('[%d]' % i if count > 1 else '')
                out.extend((base + o, s, ip + (('' if p.startswith('[') else '.') + p if p else ''))
                           for o, s, p in relems)
        else:
            s = self.prim_size(et)
            for i in range(count):
                out.append((off + i * s, s, path + ('[%d]' % i if count > 1 else '')))
        return out


def runs(elems, shift=0, start=0):
    """merge contiguous same-size primitives -> [(offset, size, count)]"""
    out = []
    for o, s, _ in elems:
        if o < start:
            continue
        o -= shift
        if out and out[-1][1] == s and out[-1][0] + out[-1][1] * out[-1][2] == o:
            out[-1] = (out[-1][0], s, out[-1][2] + 1)
        else:
            out.append((o, s, 1))
    return out


def first_diff(a, b):
    """first byte offset where the element starts/sizes differ"""
    da = {o: s for o, s, _ in a}
    db = {o: s for o, s, _ in b}
    for o in sorted(set(da) | set(db)):
        if da.get(o) != db.get(o):
            return o
    return None


def path_at(elems, off, shift=0):
    best = None
    for o, s, p in elems:
        o2 = o - shift
        if o2 <= off < o2 + s:
            return p
        if o2 <= off:
            best = p
    return best or '?'


# ----------------------------------------------------------------------------------------------
# probes

def ir_array(ll, name):
    m = re.search(r'@%s = [^\[]*\[(\d+) x i(\d+)\] (?:\[([^\]]*)\]|zeroinitializer)' % name, ll)
    if not m:
        sys.exit('array %s not found in IR' % name)
    if m.group(3) is None:
        return [0] * int(m.group(1))
    vals = []
    for x in m.group(3).split(','):
        v = int(x.split()[-1])
        if v < 0:
            v += 1 << int(m.group(2))
        vals.append(v)
    return vals


class Side:
    """one side of the comparison: enum_order {enum: [names]}, ids {name: value},
    structs {name: info}, recs {name: Record}, flat (Flat)"""


def game_side(defs, tmp, tag):
    wflags = ['clang++', '-target', 'i686-pc-windows-msvc', '-std=c++17', '-fms-extensions',
              '-fms-compatibility', '-fshort-wchar', '-nostdinc', '-nostdinc++', '-Wno-everything',
              '-include', os.path.join(HERE, 'win32_prelude.h')] + ['-D' + d for d in defs] + ['-I' + DCI]
    names_cpp = os.path.join(tmp, 'game_%s_names.cpp' % tag)
    with open(names_cpp, 'w') as f:
        for h in GAME_HEADERS:
            f.write('#include "%s"\n' % h)
    pp = run(wflags + ['-E', names_cpp])
    # keep only the text that comes from the protocol headers (drop the prelude)
    keep, text = False, []
    for line in pp.split('\n'):
        m = re.match(r'# \d+ "([^"]+)"', line)
        if m:
            fn = os.path.normpath(m.group(1))
            keep = fn.startswith(os.path.normpath(SHARED)) or fn.startswith(os.path.normpath(DCI))
            text.append('\n')
            continue
        text.append(line + '\n' if keep and not line.startswith('#') else '\n')
    text = ''.join(text)
    side = Side()
    side.enum_order = {e: enum_names(text, e) for e in ENUMS}
    structs = {}
    for name, bases, body in top_level_structs(text):
        m = re.search(r'\bSetID\s*\(\s*(\w+)\s*\)', body)
        dyn = bool(re.search(r'\bSetCount\b', body)) or bool(re.search(r'SetSize\s*\(\s*\(', body))
        structs[name] = {'id_name': m.group(1) if m else None, 'dynamic': dyn, 'bases': bases}
    side.structs = structs
    all_ids = [n for e in ENUMS for n in side.enum_order[e]]
    probe = os.path.join(tmp, 'game_%s_probe.cpp' % tag)
    with open(probe, 'w') as f:
        for h in GAME_HEADERS:
            f.write('#include "%s"\n' % h)
        f.write('extern "C" const unsigned g_ids[] = {\n%s\n};\n' % ',\n'.join('  (unsigned)(%s)' % n for n in all_ids))
        f.write('extern "C" const unsigned g_sz[] = {\n%s\n};\n' % ',\n'.join('  sizeof(%s)' % n for n in structs))
    ll = os.path.join(tmp, 'game_%s.ll' % tag)
    dump = run(wflags + ['-S', '-emit-llvm', '-o', ll, '-Xclang', '-fdump-record-layouts-canonical', probe])
    vals = ir_array(open(ll).read(), 'g_ids')
    side.ids = dict(zip(all_ids, vals))
    side.recs = parse_layouts(dump)
    side.flat = Flat(side.recs, 'win')
    return side


def cae_side(tmp):
    hdr_ids = GEN_IDS if os.path.exists(GEN_IDS) else os.path.join(CAE_SRC, 'protocol_base.hpp')
    t = strip_comments(open(hdr_ids).read())
    side = Side()
    side.enum_order = {e: enum_names(t, e) for e in ENUMS}
    lob = strip_comments(open(os.path.join(CAE_SRC, 'client_lobby.hpp')).read())
    structs = {}
    for name, bases, body in top_level_structs(lob):
        if not re.search(r'\bc_(protocol|response)\b', bases):
            continue
        m = re.search(r'\bID\s*=\s*(\w+)\s*;', body)
        structs[name] = {'id_name': m.group(1) if m else None, 'bases': bases}
    side.structs = structs
    all_ids = [n for e in ENUMS for n in side.enum_order[e]]
    probe = os.path.join(tmp, 'cae_probe.cpp')
    with open(probe, 'w') as f:
        f.write('#include "pch.hpp"\n#include "client_lobby.hpp"\n')
        f.write('extern "C" const unsigned g_ids[] = {\n%s\n};\n' % ',\n'.join('  (unsigned)(cae::%s)' % n for n in all_ids))
        f.write('extern "C" const unsigned g_sz[] = {\n%s\n};\n' % ',\n'.join('  sizeof(cae::%s)' % n for n in structs))
    ll = os.path.join(tmp, 'cae.ll')
    dump = run(['clang++', '-std=c++20', '-DNDEBUG', '-DCAE_PROTOCOL_CHECK', '-I' + CAE_SRC, '-Wno-everything', '-S', '-emit-llvm',
                '-o', ll, '-Xclang', '-fdump-record-layouts-canonical', probe])
    side.ids = dict(zip(all_ids, ir_array(open(ll).read(), 'g_ids')))
    side.recs = parse_layouts(dump)
    side.flat = Flat(side.recs, 'mac')
    return side


def norm(n):
    return re.sub(r'[^a-z0-9]', '', n.lower())


def game_struct_for(game, id_name, cae_name=None):
    cands = [n for n, s in game.structs.items() if s['id_name'] == id_name]
    if cae_name:
        exact = [n for n in cands if norm(n) == norm(cae_name)]
        if exact:
            return exact[0], cands
    if len(cands) == 1:
        return cands[0], cands
    return None, cands


def handler_sources():
    """client.cpp and the handler files it dispatches to (src/handlers/*.cpp)"""
    names = [os.path.join(CAE_SRC, 'client.cpp')]
    hdir = os.path.join(CAE_SRC, 'handlers')
    if os.path.isdir(hdir):
        names += sorted(os.path.join(hdir, n) for n in os.listdir(hdir) if n.endswith('.cpp'))
    return '\n'.join(strip_comments(open(n).read()) for n in names)


def bare_sends():
    """IDs that client.cpp sends as a bare 16-byte Protocol+Response body"""
    src = handler_sources()
    ids = set(re.findall(r'\bsend\s*(?:<\s*c_response\s*>)?\s*\(\s*([A-Z][A-Z0-9_]+)\s*\)', src))
    ids |= set(re.findall(r'make_response\s*(?:<\s*c_response\s*>)?\s*\(\s*([A-Z][A-Z0-9_]+)\s*\)', src))
    ids |= set(re.findall(r'\bsend_fail\s*\(\s*([A-Z][A-Z0-9_]+)\s*,', src))
    return sorted(ids)


def handled_ids():
    src = handler_sources()
    return sorted(set(re.findall(r'\bcase\s+([A-Z][A-Z0-9_]+)\s*:', src)))


# Hungarian prefixes of the game's member names; 'r' (array, as in m_rdwOpenMap) may precede them
HUNGARIAN = re.compile(r'^(?:m_)?r?(?:dwl|dw|wsz|sz|ft|st|by|ll|ui|ul|uc|dbl|et|n|i|b|f|w|c|e|p|l|s|d)?(?=[A-Z0-9])')
# reviewed (cae leaf name, game leaf name) pairs that mean the same field
ALIASES = {('num_servers', 'm_dwServerNum'), ('num_channels', 'm_dwChannelNum'), ('reply_code', 'm_dwResult')}


def norm_field(component):
    """'m_dwCurrentShopViewNo' / 'current_shop_view_no' -> 'currentshopviewno'"""
    m = re.match(r'^(.*?)((?:\[\d+\])*)$', component)
    base, idx = m.group(1), m.group(2)
    base = HUNGARIAN.sub('', base)
    if base.startswith('m_'):
        base = base[2:]
    return re.sub(r'[^a-z0-9]', '', base.lower()) + idx


def norm_path(path):
    return '.'.join(norm_field(c) for c in path.split('.'))


def field_starts(elems, shift=0):
    """first element of every named field: {offset: path-without-trailing-index}"""
    out = {}
    for o, s, p in elems:
        if o < shift:
            continue
        key = re.sub(r'\[\d+\]$', '', p)
        if o - shift not in out:
            out[o - shift] = key
    return out


HEADER_FIELDS = {'m_dwProtocolID', 'm_dwSize', 'm_nResult', 'm_nReason'}   # IProtocol / Response bases


def leaf(path):
    return re.sub(r'\[\d+\]', '', path.split('.')[-1])


def name_drift(celems, gelems):
    """fields that start at the same offset but whose leaf names differ (Hungarian prefixes and
    case/underscores ignored); one entry per distinct (cae, game) name pair"""
    a, b = field_starts(celems, MSG_HEAD), field_starts(gelems)
    out, seen = [], set()
    for o in sorted(set(a) & set(b)):
        if b[o] in HEADER_FIELDS:
            continue
        la, lb = leaf(a[o]), leaf(b[o])
        if norm_field(la) != norm_field(lb) and (la, lb) not in seen and (la, lb) not in ALIASES:
            seen.add((la, lb))
            out.append((o, a[o], b[o]))
    return out


def field_table(celems, gelems):
    a, b = field_starts(celems, MSG_HEAD), field_starts(gelems)
    for o in sorted(set(a) | set(b)):
        mark = ' ' if (o in a and o in b and norm_path(a[o]) == norm_path(b[o])) else '*'
        print('     %s %6d  %-44s %s' % (mark, o, a.get(o, '-'), b.get(o, '-')))


# ----------------------------------------------------------------------------------------------

def compare(game, cae, variants):
    problems, notes = [], []
    # 1. IDs
    for e in ENUMS:
        for n in cae.enum_order[e]:
            if n not in game.ids:
                problems.append('ID %s exists in cae-lobby but not in the BR client' % n)
            elif game.ids[n] != cae.ids[n]:
                problems.append('ID %s: cae 0x%X, BR client 0x%X' % (n, cae.ids[n], game.ids[n]))
        missing = [n for n in game.enum_order[e] if n not in cae.ids]
        if missing:
            problems.append('%s: %d BR IDs missing in cae-lobby (%s...)' % (e, len(missing), ', '.join(missing[:4])))
    # 2. wire structs
    pairs = []
    for cname, cs in sorted(cae.structs.items()):
        if not cs['id_name']:
            problems.append('cae struct %s has no ID' % cname)
            continue
        gname, cands = game_struct_for(game, cs['id_name'], cname)
        if not gname:
            problems.append('cae %s (%s): no unique game struct (candidates %s)' % (cname, cs['id_name'], cands))
            continue
        pairs.append((cname, gname))
        csize, celems = cae.flat.record('cae::' + cname)
        gsize, gelems = game.flat.record(gname)
        ok = csize == gsize + MSG_HEAD
        ra, rb = runs(celems, MSG_HEAD, MSG_HEAD), runs(gelems)
        same = ra == rb
        if ok and same:
            drift = name_drift(celems, gelems)
            if drift:
                problems.append('%s <-> %s: same layout, but %d field names differ (first: body offset %d '
                                'cae %s / game %s)' % (cname, gname, len(drift), drift[0][0], drift[0][1], drift[0][2]))
                for d in drift:
                    log('       name drift @%-5d cae %-40s game %s' % d)
            else:
                log('  ok   %-28s %-26s %6d' % (cname, gname, gsize))
            continue
        msg = '%s <-> %s: size cae %d - 8 = %d, Win32 %d' % (cname, gname, csize, csize - MSG_HEAD, gsize)
        if not same:
            d = first_diff([(o - MSG_HEAD, s, p) for o, s, p in celems if o >= MSG_HEAD], gelems)
            if d is not None:
                msg += '; first layout difference at body offset %d: cae %s / game %s' % (
                    d, path_at(celems, d, MSG_HEAD), path_at(gelems, d))
        drift = name_drift(celems, gelems)
        if drift:
            msg += '; first field name difference at body offset %d: cae %s / game %s' % drift[0]
        problems.append(msg)
        if VERBOSE:
            field_table(celems, gelems)
    # 3. bare responses
    for idn in bare_sends():
        gname, cands = game_struct_for(game, idn)
        if not gname:
            if idn in game.ids:
                notes.append('bare %s: no game struct with SetID(%s)' % (idn, idn))
            continue
        gsize = game.recs[gname].size
        if gsize != 16:
            problems.append('%s is sent bare (16-byte body) but %s is %d bytes' % (idn, gname, gsize))
        else:
            log('  ok   bare %-23s %-26s %6d' % (idn, gname, gsize))
    # 4. handled requests without a cae struct: fields ignored (informational)
    have = {cs['id_name'] for cs in cae.structs.values()}
    for idn in handled_ids():
        if idn in have:
            continue
        gname, _ = game_struct_for(game, idn)
        if gname and game.recs.get(gname) and game.recs[gname].size > 8:
            notes.append('handled %s: %s body (%d bytes) is not read' % (idn, gname, game.recs[gname].size))
    # 5. the other builds (Final_BR: shipped binaries, native: contents.mk): every ID they have is in
    #    cae-lobby with the same value, and every compared struct has the reference layout
    absent = {}
    for label, other in variants:
        for e in ENUMS:
            for n in other.enum_order[e]:
                if n not in cae.ids:
                    problems.append('%s: ID %s (0x%X) missing in cae-lobby' % (label, n, other.ids[n]))
                elif other.ids[n] != cae.ids[n]:
                    problems.append('%s: ID %s is 0x%X, cae 0x%X' % (label, n, other.ids[n], cae.ids[n]))
        absent[label] = [n for e in ENUMS for n in cae.enum_order[e] if n not in other.ids]
        for _, gname in pairs:
            if gname not in other.recs:
                problems.append('%s: struct %s does not exist' % (label, gname))
                continue
            a, b = game.flat.record(gname), other.flat.record(gname)
            if a[0] != b[0] or runs(a[1]) != runs(b[1]):
                problems.append('%s: %s layout differs (%d vs %d bytes)' % (label, gname, a[0], b[0]))
        for idn in bare_sends():
            gname, _ = game_struct_for(other, idn)
            if gname and other.recs[gname].size != 16:
                problems.append('%s: %s is sent bare but %s is %d bytes' % (label, idn, gname, other.recs[gname].size))
    notes += ['%s: not in this build: %s' % (label, ', '.join(ns)) for label, ns in absent.items() if ns]
    for side, nm in [(game, 'game'), (cae, 'cae')] + [(o, l) for l, o in variants]:
        for e in sorted(set(side.flat.errors)):
            problems.append('%s layout: %s' % (nm, e))
    return problems, notes, pairs, absent


# ----------------------------------------------------------------------------------------------
# generated files

GEN_NOTE = 'GENERATED by tools/protocol-check/protocol_check.py gen - do not edit.'


def gen_ids(game, defs):
    out = ['// src/protocol_ids.hpp - ' + GEN_NOTE,
           '// Protocol IDs of the Combat Arms BR client: the PROTOCOL_CL / CA / AC / LC enums of',
           '// Source/src/Shared/{Client_Lobby,Lobby_Client}.h and',
           '// GAME/Libs/DoobicClientInterface/Protocol_{Client_Auth,Auth}.h, evaluated with the Windows',
           '// Release_BR defines (VSProperties/Release_BR.vsprops + Contents_BR.vsprops, with _USE_EAC) for',
           '// i686-pc-windows-msvc. CL_ANTIHACK exists only in the _USE_EAC builds (Wine client), not in the',
           '// native one (native/mk/contents.mk); every other ID is the same in Release_BR, Final_BR and native.',
           '#ifndef CAE_LOBBY_PROTOCOL_IDS_HPP', '#define CAE_LOBBY_PROTOCOL_IDS_HPP', '', 'namespace cae {', '']
    for e in ENUMS:
        out.append('enum %s : std::int32_t {' % e)
        for n in game.enum_order[e]:
            out.append('\t%s = 0x%X,' % (n, game.ids[n]))
        out += ['};', '']
    out += ['}', '', '#endif // !CAE_LOBBY_PROTOCOL_IDS_HPP', '']
    return '\n'.join(out)


def gen_names(game):
    seen, rows = set(), []
    for e in ENUMS:
        for n in game.enum_order[e]:
            v = game.ids[n]
            if v in seen:
                continue
            seen.add(v)
            rows.append((v, n))
    rows.sort()
    out = ['// src/protocol_names.inc - ' + GEN_NOTE,
           '// (id, name) of every BR protocol ID, sorted by id; included by protocol_base.cpp.']
    out += ['{ 0x%08X, "%s" },' % r for r in rows]
    return '\n'.join(out) + '\n'


def gen_layout(game, cae, pairs):
    out = ['#ifndef CAE_LOBBY_WIRE_LAYOUT_HPP', '#define CAE_LOBBY_WIRE_LAYOUT_HPP', '',
           '// src/wire_layout.hpp - ' + GEN_NOTE,
           '// Every cae wire struct = 8-byte CMsge MSGHEAD + the BR client\'s struct of the same ID, laid out',
           '// with the MSVC x86 rules (i686-pc-windows-msvc probe of the original headers, Release_BR defines;',
           '// the Final_BR and native define sets give the same layouts).',
           '// tools/protocol-check/protocol_check.py also compares every field offset; this file only guards',
           '// the sizes at compile time.', '',
           'static_assert( sizeof( char16_t ) == 2 );', 'static_assert( sizeof( FILETIME ) == 8 );',
           'static_assert( sizeof( SYSTEMTIME ) == 16 );', 'static_assert( sizeof( float ) == 4 );',
           'static_assert( sizeof( bool ) == 1 );', '',
           'static_assert( sizeof( cae::i_protocol ) == 8 );   // MSGHEAD / IProtocol',
           'static_assert( sizeof( cae::c_protocol ) == 8 + %d );   // Protocol' % game.recs['Protocol'].size,
           'static_assert( sizeof( cae::c_response ) == 8 + %d );   // ProtocolResponse' % game.recs['ProtocolResponse'].size]
    w = max(len(c) for c, _ in pairs)
    for c, g in pairs:
        out.append('static_assert( sizeof( cae::%s )%s == 8 + %6d );  // %s' % (c, ' ' * (w - len(c)), game.recs[g].size, g))
    out += ['', '#endif // !CAE_LOBBY_WIRE_LAYOUT_HPP', '']
    return '\n'.join(out)


def gen_json(game, defs, pairs):
    want = []
    for _, g in pairs:
        want.append(g)
    for idn in bare_sends() + handled_ids():
        g, _ = game_struct_for(game, idn)
        if g:
            want.append(g)
    # nested records used by them
    recs = {}

    def add(name):
        if name in recs or name not in game.recs:
            return
        r = game.recs[name]
        fields = {}
        lines = r.lines
        for k, (off, indent, text, bit) in enumerate(lines):
            t, fname = field_type_name(text)
            if fname is None or '(empty)' in text:
                continue
            path = game.flat.path_of(lines, k, fname)
            m = re.match(r'^(.*?)((?:\[\d+\])+)$', t)
            dims = [int(x) for x in re.findall(r'\[(\d+)\]', m.group(2))] if m else []
            et = m.group(1).strip() if m else t
            rm = re.match(r'^(struct|class|union)\s+(.*)$', et)
            if rm:
                esize = game.recs[rm.group(2)].size if rm.group(2) in game.recs else 0
                add(rm.group(2))
                etype = rm.group(2)
            else:
                esize = game.flat.prim_size(et)
                etype = et
            count = 1
            for d in dims:
                count *= d
            fields[path] = [off, esize, count, etype]
        recs[name] = {'size': r.size, 'fields': fields}
        if name in game.structs:
            recs[name]['id'] = game.structs[name]['id_name']
            recs[name]['dynamic'] = game.structs[name]['dynamic']

    for g in want:
        add(g)
    ids = {n: game.ids[n] for e in ENUMS for n in game.enum_order[e]}
    return json.dumps({'note': GEN_NOTE, 'defines': defs, 'ids': ids,
                       'structs': dict(sorted(recs.items()))}, indent=1, sort_keys=False) + '\n'


def scan_dll(path, game, cae):
    """Cross-check against a shipped CShell.dll (Win32, MSVC): every struct the client sends is
    built with an inlined Init() - `mov [mem], <ID>` followed within a few instructions by
    `mov [mem], <sizeof>` - so the (ID, Win32 size) pair of each client->server struct the
    emulator reads must occur in the binary. Returns the problems."""
    dll = open(path, 'rb').read()
    problems, n = [], 0
    for cname, cs in sorted(cae.structs.items()):
        gname, _ = game_struct_for(game, cs['id_name'], cname)
        if not gname or not (gname.startswith('CA_') or gname.startswith('CL_')):
            continue
        idb = struct.pack('<I', game.ids[cs['id_name']])
        szb = struct.pack('<I', game.recs[gname].size)
        hits, i = 0, dll.find(idb)
        while i >= 0:
            if 0xC7 in dll[max(0, i - 7):i] and dll.find(szb, i + 4, i + 28) >= 0:
                hits += 1
            i = dll.find(idb, i + 1)
        n += 1
        log('  dll  %-26s %#9x size %5d: %d Init() sites' % (gname, game.ids[cs['id_name']], game.recs[gname].size, hits))
        if not hits:
            problems.append('%s: no Init() of %s (ID %#x, %d bytes) found in %s' % (
                cname, gname, game.ids[cs['id_name']], game.recs[gname].size, path))
    print('protocol-check: %s: %d client->server structs, %d not found' % (path, n, len(problems)))
    return problems


def write_if_changed(fn, content):
    old = open(fn).read() if os.path.exists(fn) else None
    if old != content:
        open(fn, 'w').write(content)
        print('wrote', os.path.relpath(fn, LOBBY))


def main():
    global VERBOSE
    args = sys.argv[1:]
    VERBOSE = '-v' in args
    mode = 'gen' if 'gen' in args else 'check'
    defs = windows_defines('Release_BR')
    with tempfile.TemporaryDirectory() as tmp:
        game = game_side(defs, tmp, 'rel')
        variants = []
        if mode == 'check':
            variants = [('Final_BR', game_side(windows_defines('Final_BR'), tmp, 'fin')),
                        ('native', game_side(native_defines(), tmp, 'nat'))]
        files = {GEN_IDS: gen_ids(game, defs), GEN_NAMES: gen_names(game)}
        if mode == 'gen':
            # the emulator's own probe needs the IDs
            for fn, content in files.items():
                write_if_changed(fn, content)
        elif not os.path.exists(GEN_IDS):
            sys.exit('src/protocol_ids.hpp is missing: run tools/protocol-check/protocol_check.py gen')
        cae = cae_side(tmp)
    problems, notes, pairs, absent = compare(game, cae, variants)
    for k, a in enumerate(args):
        if a == '--dll' and k + 1 < len(args):
            problems += scan_dll(args[k + 1], game, cae)
    files[GEN_LAYOUT] = gen_layout(game, cae, pairs)
    files[GEN_JSON] = gen_json(game, defs, pairs)
    for fn, content in files.items():
        if mode == 'gen':
            write_if_changed(fn, content)
        elif not os.path.exists(fn) or open(fn).read() != content:
            problems.append('%s is stale: run tools/protocol-check/protocol_check.py gen' % os.path.relpath(fn, LOBBY))
    for n in notes:
        log('  note', n)
    nid = sum(len(v) for v in cae.enum_order.values())
    print('protocol-check: %d IDs, %d wire structs, %d bare responses compared against the BR client '
          '(Release_BR, Win32%s): %d mismatches' % (nid, len(pairs), len(bare_sends()),
                                                    ''.join('; ' + l for l, _ in variants), len(problems)))
    for label, ns in absent.items():
        if ns:
            print('  %s: %d ID(s) not in this build: %s' % (label, len(ns), ', '.join(ns)))
    for p in problems:
        print('  MISMATCH', p)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
