#!/usr/bin/env python3
# mk/sweep64.py - the 64-bit / ARM / clang sweep over every compiled translation unit
# (WP-GAMEFIX, PLAN_1TO1.md 2.9). Run from native/:
#
#   python3 mk/sweep64.py [-j3] [--only REGEX] [--force] [--report-only]
#
# 1. `make -n -B ENGINE_RENDERER=d3d client game` lists the real compile commands (engine with
#    the d3d renderer, support libraries, compat, the three game modules).
# 2. Each command is rerun syntax-only (-fsyntax-only, no object, no .d) with a curated warning
#    set appended (SWEEP_WARN) and -Xclang -ast-dump piped through mk/sweep64/astscan (built on
#    demand into build/sweep64/astscan), which reports the AST patterns that change meaning
#    between MSVC/x86 (ILP32, right-to-left argument evaluation, x87/SSE float conversions) and
#    clang/arm64 (LP64, left-to-right, saturating fcvtzu/fcvtzs) - see the header of astscan.cpp.
# 3. Per-TU outputs go to build/sweep64/tu/<object>.{warn,ast}; build/sweep64/report.txt is the
#    de-duplicated report (headers repeat in many TUs): every finding once, with its source line,
#    grouped by kind; original sources (build/src-utf8, build/src-ext) are separated from the
#    port's own code (compat/, engine/, game/, d3d9metal/, sound/).
#
# A TU is re-scanned only when its staged source is newer than its outputs (or with --force);
# --only limits the run to objects matching REGEX. Nothing in the build tree is modified.
import collections, os, re, shlex, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

OUT = 'build/sweep64'
TU = OUT + '/tu'
SCAN = OUT + '/astscan'

# Warnings that find real porting / clang-vs-MSVC differences (everything else off).
SWEEP_WARN = ' '.join('''
-Wno-everything
-Wreturn-type
-Wsizeof-pointer-memaccess -Wsizeof-array-argument -Wsizeof-pointer-div -Wsizeof-array-decay -Wsizeof-array-div
-Wuninitialized -Wsometimes-uninitialized -Wconditional-uninitialized -Wuninitialized-const-reference
-Wundefined-bool-conversion -Wtautological-undefined-compare -Wnull-dereference -Wnonnull
-Wshift-count-overflow -Wshift-count-negative -Wshift-overflow -Wshift-negative-value
-Wpointer-to-int-cast -Wvoid-pointer-to-int-cast -Wint-to-pointer-cast -Wint-to-void-pointer-cast
-Wpointer-to-enum-cast -Wvoid-pointer-to-enum-cast
-Wfloat-overflow-conversion
-Wreturn-stack-address -Wdangling -Wunsequenced
-Warray-bounds -Warray-bounds-pointer-arithmetic
-Wdynamic-class-memaccess -Wstring-compare -Wdelete-incomplete
-Wformat -Wformat-extra-args -Wformat-insufficient-args -Wvarargs -Wnon-pod-varargs
-Wbitfield-constant-conversion -Wsizeof-pointer-memaccess
'''.split())

W = re.compile(r'^(.*?):(\d+):(\d+): warning: (.*?) \[(-W[\w-]+)(?:,[^\]]*)?\]$')


def norm(p):
    p = os.path.normpath(p)
    # build/src-ext/_/_/_/_/_/../../../../../Shared/X.h -> build/src-ext/Shared/X.h
    return p


def origin(p):
    if p.startswith('build/src-utf8/') or p.startswith('build/src-ext/'):
        return 'orig'
    return 'port'


def compile_commands(regex):
    print('collecting compile commands (make -n -B) ...', file=sys.stderr)
    r = subprocess.run(['make', '-n', '-B', 'ENGINE_RENDERER=d3d', 'client', 'game'],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    cmds = []
    for line in r.stdout.split('\n'):
        if not line.startswith('clang') or ' -c ' not in line:
            continue
        m = re.search(r' -c (\S+) -o (\S+\.o)', line)
        if not m:
            continue
        src, obj = m.group(1), m.group(2)
        if regex and not re.search(regex, obj):
            continue
        head = line[:m.start()]
        head = head.replace(' -MD -MP', ' ')
        cmds.append((obj, src, head))
    return cmds


def build_scanner():
    src = 'mk/sweep64/astscan.cpp'
    os.makedirs(OUT, exist_ok=True)
    if not os.path.exists(SCAN) or os.path.getmtime(SCAN) < os.path.getmtime(src):
        subprocess.check_call(['clang++', '-std=c++17', '-O2', '-o', SCAN, src])


def run_one(item, force):
    obj, src, head = item
    base = TU + '/' + obj[len('build/obj/'):-2] if obj.startswith('build/obj/') else TU + '/' + obj[:-2]
    warn, ast = base + '.warn', base + '.ast'
    if not force and os.path.exists(ast) and os.path.exists(warn) and \
            os.path.getmtime(ast) >= os.path.getmtime(src) and os.path.getsize(ast) >= 0:
        return obj, 'cached', 0.0
    os.makedirs(os.path.dirname(base), exist_ok=True)
    cmd = '%s %s -fsyntax-only -Xclang -ast-dump %s 2>%s | %s > %s.tmp && mv %s.tmp %s' % (
        head, SWEEP_WARN, src, shlex.quote(warn), SCAN, shlex.quote(ast), shlex.quote(ast), shlex.quote(ast))
    t = time.time()
    rc = subprocess.call(cmd, shell=True)
    return obj, 'ok' if rc == 0 else 'rc=%d' % rc, time.time() - t


def srcline(path, line, cache={}):
    if path not in cache:
        try:
            cache[path] = open(path, encoding='utf-8', errors='replace').read().split('\n')
        except OSError:
            cache[path] = []
    ls = cache[path]
    return ls[line - 1].strip() if 0 < line <= len(ls) else ''


def report():
    warns = {}
    finds = {}
    tus = 0
    for dp, dn, fn in os.walk(TU):
        for f in fn:
            p = os.path.join(dp, f)
            if f.endswith('.warn'):
                tus += 1
                for l in open(p, errors='replace'):
                    m = W.match(l.rstrip('\n'))
                    if m:
                        key = (m.group(5), norm(m.group(1)), int(m.group(2)), m.group(4))
                        warns[key] = warns.get(key, 0) + 1
            elif f.endswith('.ast'):
                for l in open(p, errors='replace'):
                    parts = l.rstrip('\n').split('\t')
                    if len(parts) != 4:
                        continue
                    kind, loc, func, info = parts
                    m = re.match(r'^(\S+):(\d+)(.*)$', loc)
                    if not m:
                        continue
                    extra = m.group(3)
                    em = re.search(r'\(operand (\S+):(\d+)\)', extra)
                    if em:
                        extra = ' (operand %s:%s)' % (norm(em.group(1)), em.group(2))
                    key = (kind, norm(m.group(1)), int(m.group(2)), extra, func, info)
                    finds[key] = finds.get(key, 0) + 1
    out = open(OUT + '/report.txt', 'w')
    wcount = collections.Counter(k[0] for k in warns)
    fcount = collections.Counter(k[0] for k in finds)
    print('# mk/sweep64.py report: %d translation units scanned' % tus, file=out)
    print('# warnings (distinct sites): ' + ', '.join('%s %d' % kv for kv in sorted(wcount.items())), file=out)
    print('# AST findings (distinct sites): ' + ', '.join('%s %d' % kv for kv in sorted(fcount.items())), file=out)
    for org in ('orig', 'port'):
        print('\n' + '=' * 100, file=out)
        print('== %s' % ('ORIGINAL SOURCES (build/src-utf8, build/src-ext)' if org == 'orig' else
                         "PORT'S OWN CODE (compat, engine, game, d3d9metal, sound)"), file=out)
        for flag in sorted(wcount):
            rows = sorted(k for k in warns if k[0] == flag and origin(k[1]) == org)
            if not rows:
                continue
            print('\n## warning %s (%d)' % (flag, len(rows)), file=out)
            for k in rows:
                print('%s:%d: %s [%d TU]\n    | %s' % (k[1], k[2], k[3], warns[k], srcline(k[1], k[2])[:160]), file=out)
        for kind in sorted(fcount):
            rows = sorted(k for k in finds if k[0] == kind and origin(k[1]) == org)
            if not rows:
                continue
            print('\n## %s (%d)' % (kind, len(rows)), file=out)
            for k in rows:
                print('%s:%d%s\t%s\t%s [%d TU]\n    | %s' % (k[1], k[2], k[3], k[4], k[5], finds[k],
                                                          srcline(k[1], k[2])[:160]), file=out)
    out.close()
    print(open(OUT + '/report.txt').read().split('\n=')[0])
    print('(full report: %s/report.txt)' % OUT)


def main():
    args = sys.argv[1:]
    jobs, regex, force, only_report = 3, None, False, False
    i = 0
    while i < len(args):
        a = args[i]
        if a.startswith('-j'):
            jobs = int(a[2:] or args[i + 1]); i += 0 if a[2:] else 1
        elif a == '--only':
            regex = args[i + 1]; i += 1
        elif a == '--force':
            force = True
        elif a == '--report-only':
            only_report = True
        i += 1
    if not only_report:
        build_scanner()
        cmds = compile_commands(regex)
        print('%d translation units, -j%d' % (len(cmds), jobs), file=sys.stderr)
        done = 0
        t0 = time.time()
        with ThreadPoolExecutor(jobs) as ex:
            for obj, st, dt in ex.map(lambda c: run_one(c, force), cmds):
                done += 1
                if st not in ('ok', 'cached'):
                    print('  %s: %s' % (obj, st), file=sys.stderr)
                if done % 50 == 0:
                    print('  %d/%d (%.0f s)' % (done, len(cmds), time.time() - t0), file=sys.stderr)
    report()


if __name__ == '__main__':
    main()
