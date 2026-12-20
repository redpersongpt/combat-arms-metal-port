#!/usr/bin/env python3
"""
ltbinfo.py - list the contents of LithTech / Combat Arms .ltb model files.

    python3 ltbinfo.py model.ltb [more.ltb ...] [--nodes] [--keys] [--meshes] [--all]
    python3 ltbinfo.py --scan DIR          # parse every .ltb under DIR, print a summary

Default output: header, pieces/LODs, animation table (name, keyframes,
duration, compression), weight sets, sockets, child models.
"""

import argparse
import collections
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ltb  # noqa: E402


def fmt_v(v, n=3):
    return "(" + ", ".join("%.*f" % (n, x) for x in v) + ")"


def print_model(path, opts):
    m = ltb.load(path, decode_meshes=True)
    print("=" * 78)
    print("%s" % path)
    print("  LTB type %d, ltb version %d, model version %d, %d bytes (parsed to 0x%x, trailing %d)"
          % (m.file_type, m.ltb_version, m.version, m.file_size, m.end_offset, len(m.trailing)))
    if m.command_string:
        print("  command string: %r" % m.command_string)
    print("  vis radius %.2f, OBBs %d" % (m.vis_radius, len(m.obbs)))
    print("  allocations: " + ", ".join("%s=%d" % kv for kv in m.alloc.items()))

    print("\n  PIECES (%d)" % len(m.pieces))
    for p in m.pieces:
        for li, l in enumerate(p.lods):
            me = l.mesh
            geo = ""
            if me is not None and me.kind != "null":
                geo = "verts=%d tris=%d" % (me.vert_count, me.poly_count)
                if me.kind == "skeletal":
                    geo += " bones/tri=%d bones/vert=%d %s" % (
                        me.max_bones_per_tri, me.max_bones_per_vert,
                        "matrix-palette" if me.matrix_palettes else "render-direct(%d sets)" % len(me.bone_sets))
                elif me.bone_effector is not None:
                    bn = m.nodes[me.bone_effector].name if me.bone_effector < len(m.nodes) else "?"
                    geo += " node=%s" % bn
                geo += " streams=%s uvsets=%d" % ("/".join("0x%x" % s for s in me.stream_flags if s), len(me.uvs))
            print("    %-28s LOD%d dist=%-7g %-11s tex=%s rs=%d %s%s" % (
                p.name, li, p.lod_dists[li] if li < len(p.lod_dists) else 0, l.type_name,
                l.textures[:l.num_textures], l.render_style, geo,
                ("  ERROR: " + l.mesh_error) if l.mesh_error else ""))

    print("\n  NODES (%d)" % len(m.nodes))
    if opts.nodes:
        def rec(n, d):
            t = (n.matrix[0][3], n.matrix[1][3], n.matrix[2][3])
            print("    %3d %s%s%s  pos=%s" % (n.index, "  " * d, n.name,
                                            " [flags %d]" % n.flags if n.flags else "", fmt_v(t, 2)))
            for c in n.children:
                rec(c, d + 1)
        rec(m.root, 0)
    else:
        print("    " + ", ".join(n.name for n in m.nodes[:40]) + (" ..." if len(m.nodes) > 40 else ""))

    print("\n  WEIGHT SETS (%d)" % len(m.weight_sets))
    for w in m.weight_sets:
        nz = sum(1 for x in w.weights if x != 0)
        print("    %-28s nonzero=%d/%d" % (w.name, nz, len(w.weights)))

    print("\n  SOCKETS (%d)" % len(m.sockets))
    for s in m.sockets:
        print("    %-28s node=%-24s pos=%s rot=%s" % (s.name, m.nodes[s.node].name, fmt_v(s.pos, 2), fmt_v(s.rot, 3)))

    print("\n  CHILD MODELS (%d incl. self)" % m.num_child_models)
    for c in m.child_models:
        print("    %s" % c)

    print("\n  ANIMATIONS (%d)" % len(m.anims))
    print("    %-4s %-32s %6s %9s %-15s %s" % ("#", "name", "keys", "dur(ms)", "compression", "dims / root translation"))
    for i, a in enumerate(m.anims):
        tr = ltb.anim_translation(m, i)
        nvert = sum(1 for t in a.tracks if "vertex" in t)
        print("    %-4d %-32s %6d %9d %-15s dims=%s%s%s" % (
            i, a.name, len(a.keyframes), a.duration_ms, ltb.COMPRESSION_NAMES.get(a.compression, a.compression),
            fmt_v(a.dims, 1), (" trans=" + fmt_v(tr, 1)) if any(tr) else "",
            (" vertex-anim nodes=%d" % nvert) if nvert else ""))
        if opts.keys:
            print("         times: %s" % " ".join(str(k[0]) for k in a.keyframes))
            for t, s in a.keyframes:
                if s:
                    print("         @%dms: %r" % (t, s))
    if m.warnings:
        print("\n  WARNINGS (%d)" % len(m.warnings))
        for w in m.warnings[:30]:
            print("    " + w)


def scan(root):
    files = sorted(os.path.join(dp, f) for dp, dn, fn in os.walk(root) for f in fn if f.lower().endswith(".ltb"))
    t0 = time.time()
    kinds = collections.Counter()
    ok = fail = 0
    tot = collections.Counter()
    fails = []
    trailing = []
    for p in files:
        with open(p, "rb") as f:
            data = f.read()
        if not data or data[0] != 1:
            kinds["type %d (non-model)" % (data[0] if data else -1)] += 1
            continue
        kinds["type 1 (D3D model)"] += 1
        try:
            m = ltb.load(data, decode_meshes=True)
        except Exception as e:  # noqa
            fail += 1
            fails.append((os.path.relpath(p, root), str(e)))
            continue
        ok += 1
        tot["anims"] += len(m.anims)
        tot["keyframes"] += sum(len(a.keyframes) for a in m.anims)
        tot["nodes"] += len(m.nodes)
        tot["pieces"] += len(m.pieces)
        tot["sockets"] += len(m.sockets)
        tot["v%d" % m.version] += 1
        for pc in m.pieces:
            for l in pc.lods:
                tot["lod_" + l.type_name] += 1
                if l.mesh_error:
                    tot["mesh_errors"] += 1
        if m.trailing:
            trailing.append(os.path.relpath(p, root))
    print("scanned %d .ltb files in %.1fs" % (len(files), time.time() - t0))
    for k, v in kinds.items():
        print("  %-24s %d" % (k, v))
    print("  models parsed OK: %d, failed: %d, with trailing bytes: %d" % (ok, fail, len(trailing)))
    for k in sorted(tot):
        print("  %-24s %d" % (k, tot[k]))
    for f, e in fails[:50]:
        print("  FAIL %s: %s" % (f, e))
    for f in trailing[:20]:
        print("  TRAILING %s" % f)
    return 1 if fail else 0


def main():
    ap = argparse.ArgumentParser(description="List contents of LithTech .ltb model files")
    ap.add_argument("files", nargs="*")
    ap.add_argument("--nodes", action="store_true", help="print the node tree")
    ap.add_argument("--keys", action="store_true", help="print keyframe times and strings")
    ap.add_argument("--all", action="store_true", help="--nodes --keys")
    ap.add_argument("--scan", metavar="DIR", help="parse all .ltb files under DIR and summarise")
    opts = ap.parse_args()
    if opts.all:
        opts.nodes = opts.keys = True
    if opts.scan:
        return scan(opts.scan)
    if not opts.files:
        ap.error("no input files")
    rc = 0
    for f in opts.files:
        try:
            print_model(f, opts)
        except ltb.LTBError as e:
            print("%s: %s" % (f, e))
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main())
