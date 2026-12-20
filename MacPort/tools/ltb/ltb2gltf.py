#!/usr/bin/env python3
"""
ltb2gltf.py - convert LithTech Jupiter EX / Combat Arms .ltb models to glTF 2.0 binary (.glb)

    python3 ltb2gltf.py in.ltb out.glb [--anim NAME[,NAME..]] [options]
    python3 ltb2gltf.py --all-dir DIR --out OUTDIR [options]
    python3 ltb2gltf.py --validate file.glb [file2.glb ...]

Pure Python 3.9, stdlib only.

What is exported
  * skeleton: every LTB node becomes a glTF node (same hierarchy, same order);
    rest pose = local transform derived from the stored global bind matrices,
    local = inverse(parentGlobal) * global (model_load.cpp SetNodeParentOffsets).
  * meshes: every piece (LOD 0 by default) as one primitive with POSITION, NORMAL,
    TEXCOORD_n, JOINTS_0/WEIGHTS_0.  Skeletal pieces use their real bone weights,
    rigid / vertex-animated pieces are skinned 100% to their "bone effector"
    node, so everything follows the skeleton in Blender.
  * one skin (joints = all nodes, inverseBindMatrices = inverse global bind).
  * sockets as child nodes ("socket_<name>") of their bone.
  * every animation (including animations of child models such as
    ST_M_CHILD.LTB, resolved by file name) as a glTF animation with LINEAR
    translation + rotation channels for every node; times = keyframe ms / 1000.
    Keyframe strings (sound / fx commands) are kept in animation "extras".

Coordinate conversion (default --axis x)
  LithTech is left-handed (+X right, +Y up, +Z forward).  glTF is right-handed
  (+Y up, +Z forward = asset front, -X right).  We mirror X:
      position (x, y, z)      -> (-x, y, z)
      quaternion (x, y, z, w) -> (x, -y, -z, w)
      matrix M                -> S M S, S = diag(-1, 1, 1)
  and reverse the triangle winding (mirroring flips handedness).  --axis z mirrors
  Z instead ((x, y, -z), quat (-x, -y, z, w)); --axis none keeps raw data.
"""

import argparse
import fnmatch
import json
import math
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ltb  # noqa: E402

FLOAT, USHORT, UBYTE, UINT = 5126, 5123, 5121, 5125
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963
_COMP_FMT = {FLOAT: "f", USHORT: "H", UBYTE: "B", UINT: "I"}
_COMP_SIZE = {FLOAT: 4, USHORT: 2, UBYTE: 1, UINT: 4}
_TYPE_N = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


# ----------------------------------------------------------------------------
# glTF builder
# ----------------------------------------------------------------------------
class GLTF(object):
    def __init__(self):
        self.bin = bytearray()
        self._pack = None
        self._pack_accs = []
        self._const = {}
        self._const_bin = bytearray()
        self.j = {
            "asset": {"version": "2.0", "generator": "ltb2gltf.py (Combat Arms MacPort)"},
            "scene": 0, "scenes": [{"nodes": []}], "nodes": [], "buffers": [],
            "bufferViews": [], "accessors": [],
        }

    def _view(self, data, target=None, stride=None):
        while len(self.bin) % 4:
            self.bin.append(0)
        v = {"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data)}
        if target:
            v["target"] = target
        if stride:
            v["byteStride"] = stride
        self.bin += data
        self.j["bufferViews"].append(v)
        return len(self.j["bufferViews"]) - 1

    def begin_pack(self):
        """Following accessor(..., pack=True) calls share one bufferView (used for
        animation data, keeps the JSON small)."""
        self._pack = bytearray()
        self._pack_accs = []

    def end_pack(self):
        if self._pack_accs:
            view = self._view(bytes(self._pack))
            for a in self._pack_accs:
                self.j["accessors"][a]["bufferView"] = view
        self._pack = None
        self._pack_accs = []

    def const_accessor(self, flat, atype):
        """Small float accessor (single animation key) de-duplicated across the
        whole file; all of them live in one bufferView created by write()."""
        data = struct.pack("<%df" % len(flat), *flat)
        hit = self._const.get((atype, data))
        if hit is not None:
            return hit
        acc = {"bufferView": -2, "componentType": FLOAT, "count": len(flat) // _TYPE_N[atype], "type": atype}
        if self._const_bin:
            acc["byteOffset"] = len(self._const_bin)
        self._const_bin += data
        self.j["accessors"].append(acc)
        idx = len(self.j["accessors"]) - 1
        self._const[(atype, data)] = idx
        return idx

    def accessor(self, flat, ctype, atype, target=None, minmax=False, normalized=False, pack=False):
        n = _TYPE_N[atype]
        count = len(flat) // n
        if count * n != len(flat) or count == 0:
            raise ValueError("bad accessor data (%d values for %s)" % (len(flat), atype))
        data = struct.pack("<%d%s" % (len(flat), _COMP_FMT[ctype]), *flat)
        if pack:
            while len(self._pack) % 4:
                self._pack.append(0)
            acc = {"bufferView": -1, "byteOffset": len(self._pack), "componentType": ctype,
                   "count": count, "type": atype}
            if acc["byteOffset"] == 0:
                del acc["byteOffset"]
            self._pack += data
            self._pack_accs.append(len(self.j["accessors"]))
        else:
            view = self._view(data, target)
            acc = {"bufferView": view, "componentType": ctype, "count": count, "type": atype}
        if normalized:
            acc["normalized"] = True
        if minmax:
            mins = [min(flat[i::n]) for i in range(n)]
            maxs = [max(flat[i::n]) for i in range(n)]
            if ctype == FLOAT:
                # round-trip through float32 so bounds match stored values exactly
                mins = list(struct.unpack("<%df" % n, struct.pack("<%df" % n, *mins)))
                maxs = list(struct.unpack("<%df" % n, struct.pack("<%df" % n, *maxs)))
            acc["min"], acc["max"] = mins, maxs
        self.j["accessors"].append(acc)
        return len(self.j["accessors"]) - 1

    def add(self, key, obj):
        self.j.setdefault(key, []).append(obj)
        return len(self.j[key]) - 1

    def write(self, path):
        if self._const_bin:
            view = self._view(bytes(self._const_bin))
            for a in self.j["accessors"]:
                if a["bufferView"] == -2:
                    a["bufferView"] = view
            self._const_bin = bytearray()
        while len(self.bin) % 4:
            self.bin.append(0)
        self.j["buffers"] = [{"byteLength": len(self.bin)}]
        for k in [k for k, v in self.j.items() if isinstance(v, list) and not v]:
            del self.j[k]
        js = json.dumps(self.j, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        js += b" " * ((4 - len(js) % 4) % 4)
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        d = os.path.dirname(os.path.abspath(path))
        if not os.path.isdir(d):
            os.makedirs(d)
        with open(path, "wb") as f:
            f.write(struct.pack("<4sII", b"glTF", 2, total))
            f.write(struct.pack("<I4s", len(js), b"JSON"))
            f.write(js)
            f.write(struct.pack("<I4s", len(self.bin), b"BIN\x00"))
            f.write(self.bin)
        return total


# ----------------------------------------------------------------------------
# coordinate conversion
# ----------------------------------------------------------------------------
class Conv(object):
    def __init__(self, axis="x", scale=1.0):
        self.s = {"x": (-1.0, 1.0, 1.0), "z": (1.0, 1.0, -1.0), "none": (1.0, 1.0, 1.0)}[axis]
        self.k = float(scale)
        sx, sy, sz = self.s
        self.qs = (sy * sz, sx * sz, sx * sy)
        self.flip_winding = (sx * sy * sz) < 0

    def pos(self, p):
        sx, sy, sz = self.s
        k = self.k
        return (sx * p[0] * k, sy * p[1] * k, sz * p[2] * k)

    def dir(self, n):
        sx, sy, sz = self.s
        x, y, z = sx * n[0], sy * n[1], sz * n[2]
        L = math.sqrt(x * x + y * y + z * z)
        if L < 1e-12:
            return (0.0, 1.0, 0.0)
        return (x / L, y / L, z / L)

    def quat(self, q):
        a, b, c = self.qs
        x, y, z, w = q[0] * a, q[1] * b, q[2] * c, q[3]
        L = math.sqrt(x * x + y * y + z * z + w * w)
        if L < 1e-12:
            return (0.0, 0.0, 0.0, 1.0)
        return (x / L, y / L, z / L, w / L)

    def mat(self, m):
        # S M S with S = diag(sx, sy, sz, 1); translation additionally scaled by k
        s = self.s + (1.0,)
        out = [[m[i][j] * s[i] * s[j] for j in range(4)] for i in range(4)]
        for i in range(3):
            out[i][3] *= self.k
        return out


def _col_major(m):
    return [m[r][c] for c in range(4) for r in range(4)]


def _close(a, b, eps=1e-6):
    return all(abs(x - y) <= eps for x, y in zip(a, b))


# ----------------------------------------------------------------------------
# child model resolution
# ----------------------------------------------------------------------------
_index_cache = {}


def _build_index(root):
    if root in _index_cache:
        return _index_cache[root]
    idx = {}
    for dp, dn, fn in os.walk(root):
        for f in fn:
            if f.lower().endswith(".ltb"):
                idx.setdefault(f.lower(), []).append(os.path.join(dp, f))
    _index_cache[root] = idx
    return idx


def resolve_child(name, parent_path, search_dirs):
    base = os.path.basename(name.replace("\\", "/")).lower()
    pdir = os.path.dirname(os.path.abspath(parent_path))
    try:
        for f in os.listdir(pdir):
            if f.lower() == base:
                return os.path.join(pdir, f)
    except OSError:
        pass
    rel = name.replace("\\", "/").lower()
    for root in search_dirs:
        hits = _build_index(root).get(base, [])
        for h in hits:
            if h.replace("\\", "/").lower().endswith(rel):
                return h
        if hits:
            return hits[0]
    return None


def default_search_dirs(path):
    """Directory of the file, its parent (the game resource root for files like
    Game/CHARS_M_BODY/x.ltb) - searched recursively."""
    d = os.path.dirname(os.path.abspath(path))
    p = os.path.dirname(d)
    return [d, p] if p and p != d else [d]


# ----------------------------------------------------------------------------
# export
# ----------------------------------------------------------------------------
def _match_any(name, patterns):
    if not patterns:
        return True
    n = name.lower()
    return any(fnmatch.fnmatchcase(n, p.lower()) for p in patterns)


def collect_anims(model, path, opts, log):
    """-> list of (display_name, Anim, node_map, translation, source)"""
    out = []
    used = set()

    def uniq(n):
        base, k = n, 1
        while n.lower() in used:
            k += 1
            n = "%s.%d" % (base, k)
        used.add(n.lower())
        return n

    ident = list(range(len(model.nodes)))
    for i, a in enumerate(model.anims):
        if _match_any(a.name, opts.anim):
            tr = ltb.anim_translation(model, i) if opts.anim_translation else (0.0, 0.0, 0.0)
            out.append((uniq(a.name), a, ident, tr, os.path.basename(path or "")))
    if opts.children and model.child_models and path:
        sdirs = opts.search_dir or default_search_dirs(path)
        for cname in model.child_models:
            cp = resolve_child(cname, path, sdirs)
            if not cp:
                log("  warning: child model %r not found (searched %s)" % (cname, sdirs))
                continue
            try:
                child = ltb.load(cp, decode_meshes=False)
            except Exception as e:  # noqa
                log("  warning: child model %r failed to load: %s" % (cp, e))
                continue
            # The engine indexes child anim nodes with the parent's node index, so
            # trees must match; map by name (case-insensitive) to be safe.
            byname = {}
            for n in child.nodes:
                byname.setdefault(n.name.lower(), n.index)
            nmap = []
            missing = 0
            for n in model.nodes:
                ci = byname.get(n.name.lower())
                if ci is None and len(child.nodes) == len(model.nodes):
                    ci = n.index
                if ci is None:
                    missing += 1
                nmap.append(ci)
            if missing:
                log("  note: %d parent nodes not in child %s (kept at bind pose)" % (missing, os.path.basename(cp)))
            cnt = 0
            for i, a in enumerate(child.anims):
                if _match_any(a.name, opts.anim):
                    tr = ltb.anim_translation(child, i) if opts.anim_translation else (0.0, 0.0, 0.0)
                    out.append((uniq(a.name), a, nmap, tr, os.path.basename(cp)))
                    cnt += 1
            log("  child model %s: %d animations" % (os.path.relpath(cp, os.path.dirname(os.path.abspath(path))), cnt))
    if opts.max_anims and len(out) > opts.max_anims:
        out = out[:opts.max_anims]
    return out


def _va_targets(g, me, anims, conv, prim, mesh_obj, stats, pname, max_targets=4096):
    """Vertex-animated LOD -> glTF morph targets, one per keyframe of every
    animation that carries vertex data for me.anim_node (CD3DVAMesh::UpdateVA:
    frame positions replace the first m_iUnDupVertCount vertex positions, the
    dup-map copies src -> dst)."""
    base = [conv.pos(p) for p in me.positions]
    targets = []
    amap = {}
    for (aname, a, nmap, _tr, _src) in anims:
        ci = nmap[me.anim_node] if me.anim_node < len(nmap) else None
        if ci is None:
            continue
        tr = a.tracks[ci]
        frames = tr.get("vertex")
        if not frames:
            continue
        if len(targets) + len(frames) > max_targets:
            stats["warnings"].append("piece %r: morph target limit reached, some vertex animations skipped" % pname)
            break
        first = len(targets)
        for fr in frames:
            if len(fr) < me.undup_vert_count:
                fr = list(fr) + [me.positions[i] for i in range(len(fr), me.undup_vert_count)]
            full = list(me.positions)
            for i in range(min(me.undup_vert_count, len(full))):
                full[i] = fr[i]
            for (src, dst) in me.dup_map:
                if dst < len(full) and src < len(full):
                    full[dst] = full[src]
            delta = []
            for i, p in enumerate(full):
                q = conv.pos(p)
                b = base[i]
                delta += [q[0] - b[0], q[1] - b[1], q[2] - b[2]]
            targets.append(delta)
        amap[aname] = (first, len(frames))
    if not targets:
        stats["warnings"].append("piece %r is vertex-animated but no vertex frames found" % pname)
        return None
    prim["targets"] = [{"POSITION": g.accessor(d, FLOAT, "VEC3", ARRAY_BUFFER, minmax=True)} for d in targets]
    mesh_obj["weights"] = [0.0] * len(targets)
    mesh_obj["extras"]["targetNames"] = ["%s_%d" % (n, k) for n, (f, c) in amap.items() for k in range(c)]
    return len(targets), amap


def _fix_times(times_ms):
    t = []
    prev = None
    fixed = False
    for v in times_ms:
        s = v / 1000.0
        if prev is not None and s <= prev:
            s = prev + 0.001
            fixed = True
        t.append(s)
        prev = s
    return t, fixed


def export(path, out_path, opts, log=print):
    t0 = time.time()
    model = ltb.load(path, decode_meshes=not opts.no_mesh)
    conv = Conv(opts.axis, opts.scale)
    g = GLTF()
    nodes = model.nodes
    N = len(nodes)
    stats = {"nodes": N, "meshes": 0, "anims": 0, "skipped_meshes": [], "warnings": []}

    # --- skeleton --------------------------------------------------------
    gmats = [conv.mat(n.matrix) for n in nodes]
    bind_local = []
    for n in nodes:
        lm = model.local_bind_matrix(n.index)
        lc = conv.mat(lm)
        t, r, s = ltb.mat_decompose(lc)
        bind_local.append((t, r, s, lm))
        gn = {"name": n.name}
        if not _close(t, (0, 0, 0)):
            gn["translation"] = list(t)
        if not _close(r, (0, 0, 0, 1)):
            gn["rotation"] = list(r)
        if not _close(s, (1, 1, 1), 1e-5):
            gn["scale"] = list(s)
        if n.children:
            gn["children"] = [c.index for c in n.children]
        ex = {"ltb_index": n.index}
        if n.flags:
            ex["ltb_flags"] = n.flags
        gn["extras"] = ex
        g.add("nodes", gn)
    g.j["scenes"][0]["nodes"].append(0)

    # sockets
    if not opts.no_sockets:
        for s in model.sockets:
            sn = {"name": "socket_" + s.name, "extras": {"ltb_socket": True}}
            t = conv.pos(s.pos)
            r = conv.quat(s.rot)
            if not _close(t, (0, 0, 0)):
                sn["translation"] = list(t)
            if not _close(r, (0, 0, 0, 1)):
                sn["rotation"] = list(r)
            if not _close(s.scale, (1, 1, 1), 1e-5) and all(abs(c) > 1e-6 for c in s.scale):
                sn["scale"] = list(s.scale)
            si = g.add("nodes", sn)
            g.j["nodes"][s.node].setdefault("children", []).append(si)

    # --- skin ------------------------------------------------------------
    ibm = []
    for gm in gmats:
        try:
            ibm += _col_major(ltb.mat_inverse(gm))
        except ValueError:
            ibm += _col_major(ltb.mat_identity())
    skin_idx = None

    anims = [] if opts.no_anims else collect_anims(model, path, opts, log)
    morphs = []   # (gltf node index, target count, {anim display name: (first target, frames)})

    # --- meshes ----------------------------------------------------------
    if not opts.no_mesh and model.pieces:
        skin_idx = g.add("skins", {"name": "skin", "joints": list(range(N)), "skeleton": 0,
                                   "inverseBindMatrices": g.accessor(ibm, FLOAT, "MAT4")})
        jtype = UBYTE if N <= 256 else USHORT
        for pi, piece in enumerate(model.pieces):
            lod_range = range(len(piece.lods)) if opts.all_lods else [min(opts.lod, len(piece.lods) - 1)]
            for li in lod_range:
                if li < 0:
                    continue
                lod = piece.lods[li]
                me = lod.mesh
                pname = piece.name if not opts.all_lods else "%s_LOD%d" % (piece.name, li)
                if me is None or me.kind == "null" or not me.positions or not me.indices:
                    if lod.type != 7:
                        stats["skipped_meshes"].append("%s (%s: %s)" % (pname, lod.type_name, lod.mesh_error or "no geometry"))
                    continue
                nv = me.vert_count
                pos = []
                for p in me.positions:
                    pos.extend(conv.pos(p))
                attrs = {"POSITION": g.accessor(pos, FLOAT, "VEC3", ARRAY_BUFFER, minmax=True)}
                if me.normals:
                    nor = []
                    for n in me.normals:
                        nor.extend(conv.dir(n))
                    attrs["NORMAL"] = g.accessor(nor, FLOAT, "VEC3", ARRAY_BUFFER)
                for ui, uvset in enumerate(me.uvs):
                    uv = []
                    for u in uvset:
                        uv.extend((u[0], u[1]))
                    attrs["TEXCOORD_%d" % ui] = g.accessor(uv, FLOAT, "VEC2", ARRAY_BUFFER)
                # joints / weights
                js, ws = [], []
                if me.joints is not None:
                    for j, w in zip(me.joints, me.weights):
                        w = [max(0.0, x) if (j[k] < N) else 0.0 for k, x in enumerate(w)]
                        tot = sum(w)
                        if tot <= 1e-8:
                            j = (me.bone_effector or (lod.used_nodes[0] if lod.used_nodes else 0), 0, 0, 0)
                            w = [1.0, 0.0, 0.0, 0.0]
                        else:
                            w = [x / tot for x in w]
                        js.extend((j[k] if w[k] > 0 else 0) for k in range(4))
                        ws.extend(w)
                else:
                    be = me.bone_effector if (me.bone_effector is not None and me.bone_effector < N) else 0
                    js = [be, 0, 0, 0] * nv
                    ws = [1.0, 0.0, 0.0, 0.0] * nv
                attrs["JOINTS_0"] = g.accessor(js, jtype, "VEC4", ARRAY_BUFFER)
                attrs["WEIGHTS_0"] = g.accessor(ws, FLOAT, "VEC4", ARRAY_BUFFER)
                idx = list(me.indices)
                if conv.flip_winding:
                    for t in range(0, len(idx), 3):
                        idx[t + 1], idx[t + 2] = idx[t + 2], idx[t + 1]
                itype = USHORT if nv <= 65535 else UINT
                ia = g.accessor(idx, itype, "SCALAR", ELEMENT_ARRAY_BUFFER)
                mat = g.add("materials", {
                    "name": pname,
                    "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.8, 1.0],
                                             "metallicFactor": 0.0, "roughnessFactor": 1.0},
                    "extras": {"ltb_textures": lod.textures[:max(lod.num_textures, 0)],
                               "ltb_render_style": lod.render_style,
                               "ltb_render_priority": lod.render_priority}})
                prim = {"attributes": attrs, "indices": ia, "material": mat, "mode": 4}
                mesh_obj = {"name": pname, "primitives": [prim],
                            "extras": {"ltb_render_object": me.kind, "ltb_lod": li,
                                       "ltb_lod_dist": piece.lod_dists[li] if li < len(piece.lod_dists) else 0.0}}
                morph_info = None
                if me.kind == "vertex_anim" and anims:
                    morph_info = _va_targets(g, me, anims, conv, prim, mesh_obj, stats, piece.name)
                mi = g.add("meshes", mesh_obj)
                ni = g.add("nodes", {"name": pname, "mesh": mi, "skin": skin_idx})
                g.j["scenes"][0]["nodes"].append(ni)
                stats["meshes"] += 1
                if morph_info:
                    morphs.append((ni, morph_info[0], morph_info[1]))

    # --- animations --------------------------------------------------------
    if anims:
        zero_acc = None
        rotonly = [bool(n.flags & ltb.MNODE_ROTATIONONLY) for n in nodes]
        for (aname, a, nmap, atrans, source) in anims:
            if not a.keyframes:
                continue
            nkf = len(a.keyframes)
            times, fixed = _fix_times(a.times)
            if zero_acc is None:
                zero_acc = g.accessor([0.0], FLOAT, "SCALAR", minmax=True)
            g.begin_pack()
            in_full = g.accessor(times, FLOAT, "SCALAR", minmax=True, pack=True)
            in_one = zero_acc if times[0] == 0.0 else g.accessor([times[0]], FLOAT, "SCALAR", minmax=True, pack=True)
            samplers, channels = [], []
            has_vertex = False
            for ni, node in enumerate(nodes):
                ci = nmap[ni]
                bt, br, bs, blm = bind_local[ni]
                if ci is None:
                    plist = [bt]
                    qlist = [br]
                else:
                    tr = a.tracks[ci]
                    if "vertex" in tr:
                        has_vertex = True   # engine: null pos/rot channel for VA nodes
                    rp = tr.get("pos") or []
                    rq = tr.get("rot") or []
                    if rotonly[ni]:
                        raw_p = [(blm[0][3], blm[1][3], blm[2][3])]
                    elif not rp:
                        raw_p = [(0.0, 0.0, 0.0)]
                    else:
                        raw_p = rp
                    if ni == 0 and any(atrans):
                        raw_p = [(p[0] + atrans[0], p[1] + atrans[1], p[2] + atrans[2]) for p in raw_p]
                    raw_q = rq if rq else [(0.0, 0.0, 0.0, 1.0)]
                    # arrays shorter than the keyframe count are clamped like GetData would read
                    if 1 < len(raw_p) < nkf:
                        raw_p = list(raw_p) + [raw_p[-1]] * (nkf - len(raw_p))
                    if 1 < len(raw_q) < nkf:
                        raw_q = list(raw_q) + [raw_q[-1]] * (nkf - len(raw_q))
                    plist = [conv.pos(p) for p in raw_p[:nkf]]
                    qlist = []
                    prev = None
                    for q in raw_q[:nkf]:
                        q = conv.quat(q)
                        if prev is not None and (q[0] * prev[0] + q[1] * prev[1] + q[2] * prev[2] + q[3] * prev[3]) < 0:
                            q = (-q[0], -q[1], -q[2], -q[3])
                        qlist.append(q)
                        prev = q
                    if len(plist) > 1 and all(_close(p, plist[0], 1e-7) for p in plist):
                        plist = plist[:1]
                    if len(qlist) > 1 and all(_close(q, qlist[0], 1e-7) for q in qlist):
                        qlist = qlist[:1]
                for path_name, vals, ncomp in (("translation", plist, 3), ("rotation", qlist, 4)):
                    flat = [c for v in vals for c in v]
                    inp = in_full if len(vals) == nkf and nkf > 1 else in_one
                    if len(vals) == 1:
                        inp = in_one
                    atype = "VEC3" if ncomp == 3 else "VEC4"
                    if len(vals) == 1:
                        out = g.const_accessor(flat, atype)
                    else:
                        out = g.accessor(flat, FLOAT, atype, pack=True)
                    samplers.append({"input": inp, "output": out})  # interpolation defaults to LINEAR
                    channels.append({"sampler": len(samplers) - 1, "target": {"node": ni, "path": path_name}})
            # morph target weights for vertex-animated meshes (one-hot per keyframe)
            for (mnode, ntargets, amap) in morphs:
                if aname in amap:
                    first, nfr = amap[aname]
                    w = []
                    for k in range(nkf):
                        row = [0.0] * ntargets
                        row[first + min(k, nfr - 1)] = 1.0
                        w += row
                    inp = in_full if nkf > 1 else in_one
                else:
                    w = [0.0] * ntargets
                    inp = in_one
                out = g.accessor(w, FLOAT, "SCALAR", pack=True)
                samplers.append({"input": inp, "output": out})
                channels.append({"sampler": len(samplers) - 1, "target": {"node": mnode, "path": "weights"}})
            g.end_pack()
            extras = {"ltb_source": source, "interpolation_ms": a.interpolation_ms,
                      "dims": list(a.dims), "compression": ltb.COMPRESSION_NAMES.get(a.compression, a.compression),
                      "duration_ms": a.duration_ms, "keyframe_count": nkf}
            kstr = [[t, s] for (t, s) in a.keyframes if s]
            if kstr:
                extras["keyframe_strings"] = kstr
            if any(atrans):
                extras["root_translation"] = list(atrans)
            if fixed:
                extras["note"] = "non-increasing keyframe times were spread by 1 ms"
            if has_vertex:
                extras["vertex_animation"] = "converted to morph target weights" if morphs else "not exported"
            if channels:
                g.add("animations", {"name": aname, "samplers": samplers, "channels": channels, "extras": extras})
                stats["anims"] += 1

    g.j["asset"]["extras"] = {"source": os.path.basename(path), "ltb_model_version": model.version,
                              "axis_conversion": opts.axis, "scale": opts.scale,
                              "command_string": model.command_string,
                              "child_models": model.child_models}
    size = g.write(out_path)
    stats["bytes"] = size
    stats["seconds"] = time.time() - t0
    return stats


# ----------------------------------------------------------------------------
# structural validation
# ----------------------------------------------------------------------------
def validate_glb(path):
    """Returns list of problems (empty == OK)."""
    errs = []
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 20:
        return ["file too small"]
    magic, ver, total = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF" or ver != 2:
        errs.append("bad header")
    if total != len(data):
        errs.append("header length %d != file size %d" % (total, len(data)))
    if total % 4:
        errs.append("file length not 4-aligned")
    jl, jt = struct.unpack_from("<I4s", data, 12)
    if jt != b"JSON":
        return errs + ["first chunk is not JSON"]
    if jl % 4:
        errs.append("JSON chunk not 4-aligned")
    try:
        j = json.loads(data[20:20 + jl].decode("utf-8"))
    except Exception as e:  # noqa
        return errs + ["JSON parse error: %s" % e]
    off = 20 + jl
    binc = b""
    if off < len(data):
        bl, bt = struct.unpack_from("<I4s", data, off)
        if bt != b"BIN\x00":
            errs.append("second chunk is not BIN")
        if bl % 4:
            errs.append("BIN chunk not 4-aligned")
        binc = data[off + 8: off + 8 + bl]
        if len(binc) != bl:
            errs.append("BIN chunk truncated")
    bufs = j.get("buffers", [])
    if bufs and bufs[0].get("byteLength", 0) > len(binc):
        errs.append("buffer byteLength %d > BIN chunk %d" % (bufs[0]["byteLength"], len(binc)))
    views = j.get("bufferViews", [])
    for i, v in enumerate(views):
        if v.get("byteOffset", 0) % 4:
            errs.append("bufferView %d offset not 4-aligned" % i)
        if v.get("byteOffset", 0) + v["byteLength"] > len(binc):
            errs.append("bufferView %d out of range" % i)
    accs = j.get("accessors", [])
    for i, a in enumerate(accs):
        v = views[a["bufferView"]]
        esz = _COMP_SIZE[a["componentType"]] * _TYPE_N[a["type"]]
        need = a.get("byteOffset", 0) + esz * a["count"]
        if need > v["byteLength"]:
            errs.append("accessor %d needs %d bytes, view has %d" % (i, need, v["byteLength"]))
        if a.get("byteOffset", 0) % _COMP_SIZE[a["componentType"]]:
            errs.append("accessor %d byteOffset misaligned" % i)
        if ("min" in a) != ("max" in a):
            errs.append("accessor %d has only one of min/max" % i)
        if "min" in a:
            n = _TYPE_N[a["type"]]
            fmt = "<%d%s" % (n * a["count"], _COMP_FMT[a["componentType"]])
            vals = struct.unpack_from(fmt, binc, v.get("byteOffset", 0) + a.get("byteOffset", 0))
            for c in range(n):
                lo, hi = min(vals[c::n]), max(vals[c::n])
                if abs(lo - a["min"][c]) > 1e-6 * max(1, abs(lo)) or abs(hi - a["max"][c]) > 1e-6 * max(1, abs(hi)):
                    errs.append("accessor %d min/max mismatch comp %d (%r..%r vs %r..%r)"
                                % (i, c, lo, hi, a["min"][c], a["max"][c]))
                    break
    nnodes = len(j.get("nodes", []))
    for mi, m in enumerate(j.get("meshes", [])):
        for p in m["primitives"]:
            at = p["attributes"]
            if "POSITION" not in at:
                errs.append("mesh %d without POSITION" % mi)
                continue
            pa = accs[at["POSITION"]]
            if "min" not in pa:
                errs.append("mesh %d POSITION without min/max" % mi)
            cnt = pa["count"]
            for k, ai in at.items():
                if accs[ai]["count"] != cnt:
                    errs.append("mesh %d attribute %s count %d != %d" % (mi, k, accs[ai]["count"], cnt))
            if "indices" in p:
                ia = accs[p["indices"]]
                if ia["count"] % 3:
                    errs.append("mesh %d index count not multiple of 3" % mi)
                iv = views[ia["bufferView"]]
                vals = struct.unpack_from("<%d%s" % (ia["count"], _COMP_FMT[ia["componentType"]]), binc, iv.get("byteOffset", 0) + ia.get("byteOffset", 0))
                if vals and max(vals) >= cnt:
                    errs.append("mesh %d index out of range" % mi)
            if "WEIGHTS_0" in at:
                wa = accs[at["WEIGHTS_0"]]
                wv = views[wa["bufferView"]]
                vals = struct.unpack_from("<%df" % (4 * wa["count"]), binc, wv.get("byteOffset", 0) + wa.get("byteOffset", 0))
                bad = sum(1 for q in range(wa["count"]) if abs(sum(vals[4 * q:4 * q + 4]) - 1.0) > 1e-3)
                if bad:
                    errs.append("mesh %d: %d vertices with weight sum != 1" % (mi, bad))
    for si, s in enumerate(j.get("skins", [])):
        ia = accs[s["inverseBindMatrices"]]
        if ia["count"] != len(s["joints"]):
            errs.append("skin %d IBM count != joints" % si)
        if any(x >= nnodes for x in s["joints"]):
            errs.append("skin %d joint out of range" % si)
    for ai, an in enumerate(j.get("animations", [])):
        paths = {c["sampler"]: c["target"]["path"] for c in an["channels"]}
        for si, s in enumerate(an["samplers"]):
            ia, oa = accs[s["input"]], accs[s["output"]]
            if "min" not in ia or "max" not in ia:
                errs.append("animation %d input accessor without min/max" % ai)
            if paths.get(si) == "weights":
                if oa["count"] % ia["count"]:
                    errs.append("animation %d weights output not a multiple of input count" % ai)
            elif ia["count"] != oa["count"]:
                errs.append("animation %d sampler input/output count mismatch" % ai)
            iv = views[ia["bufferView"]]
            tv = struct.unpack_from("<%df" % ia["count"], binc, iv.get("byteOffset", 0) + ia.get("byteOffset", 0))
            if any(tv[k + 1] <= tv[k] for k in range(len(tv) - 1)):
                errs.append("animation %d input not strictly increasing" % ai)
        for c in an["channels"]:
            if c["target"]["node"] >= nnodes:
                errs.append("animation %d channel node out of range" % ai)
    return errs


# ----------------------------------------------------------------------------
# CLI
# ----------------------------------------------------------------------------
def build_parser():
    ap = argparse.ArgumentParser(description="Convert LithTech/Combat Arms .ltb models to glTF 2.0 .glb")
    ap.add_argument("input", nargs="?", help="input .ltb")
    ap.add_argument("output", nargs="?", help="output .glb (default: input name with .glb)")
    ap.add_argument("--anim", action="append", default=[],
                    help="only export animations whose name matches (fnmatch, case-insensitive; "
                         "comma separated, may be repeated), e.g. --anim 'reload*,fire'")
    ap.add_argument("--all-dir", metavar="DIR", help="batch: convert every .ltb under DIR (recursive)")
    ap.add_argument("--out", metavar="OUTDIR", help="batch output directory")
    ap.add_argument("--axis", choices=["x", "z", "none"], default="x",
                    help="handedness conversion: mirror X (default), mirror Z, or none")
    ap.add_argument("--scale", type=float, default=1.0,
                    help="uniform scale for positions/translations (e.g. 0.01 for metres-ish)")
    ap.add_argument("--lod", type=int, default=0, help="LOD index to export (default 0)")
    ap.add_argument("--all-lods", action="store_true", help="export every LOD as its own mesh")
    ap.add_argument("--no-mesh", action="store_true", help="skeleton + animations only")
    ap.add_argument("--no-anims", action="store_true", help="no animations")
    ap.add_argument("--no-sockets", action="store_true", help="do not add socket nodes")
    ap.add_argument("--no-children", dest="children", action="store_false",
                    help="do not pull animations from child models (e.g. ST_M_CHILD.LTB)")
    ap.add_argument("--search-dir", action="append", default=[],
                    help="where to look for child model files (default: file dir and its parent, recursive)")
    ap.add_argument("--no-anim-translation", dest="anim_translation", action="store_false",
                    help="ignore per-animation root translation from the anim bindings")
    ap.add_argument("--max-anims", type=int, default=0, help="limit number of animations (0 = all)")
    ap.add_argument("--validate", nargs="+", metavar="GLB", help="structurally validate .glb files and exit")
    ap.add_argument("-q", "--quiet", action="store_true")
    return ap


def main(argv=None):
    ap = build_parser()
    opts = ap.parse_args(argv)
    pats = []
    for a in opts.anim:
        pats += [p.strip() for p in a.split(",") if p.strip()]
    opts.anim = pats
    log = (lambda *a: None) if opts.quiet else print

    if opts.validate:
        bad = 0
        for p in opts.validate:
            e = validate_glb(p)
            print("%s: %s" % (p, "OK" if not e else "%d problem(s)" % len(e)))
            for x in e[:20]:
                print("   ", x)
            bad += bool(e)
        return 1 if bad else 0

    if opts.all_dir:
        if not opts.out:
            ap.error("--all-dir needs --out")
        files = sorted(os.path.join(dp, f) for dp, dn, fn in os.walk(opts.all_dir)
                       for f in fn if f.lower().endswith(".ltb"))
        ok = fail = skipped = 0
        for p in files:
            with open(p, "rb") as f:
                head = f.read(1)
            rel = os.path.relpath(p, opts.all_dir)
            if head != b"\x01":
                skipped += 1
                log("skip (not a model): %s" % rel)
                continue
            outp = os.path.join(opts.out, os.path.splitext(rel)[0] + ".glb")
            try:
                st = export(p, outp, opts, log=lambda *a: None)
                ok += 1
                log("ok   %s  nodes=%d meshes=%d anims=%d %.1fs" % (rel, st["nodes"], st["meshes"], st["anims"], st["seconds"]))
            except Exception as e:  # noqa
                fail += 1
                log("FAIL %s: %s" % (rel, e))
        print("batch done: %d ok, %d failed, %d skipped (non-model LTB)" % (ok, fail, skipped))
        return 1 if fail else 0

    if not opts.input:
        ap.error("need an input file (or --all-dir / --validate)")
    outp = opts.output or os.path.splitext(opts.input)[0] + ".glb"
    log("converting %s" % opts.input)
    st = export(opts.input, outp, opts, log=log)
    log("wrote %s (%.1f MB): %d nodes, %d meshes, %d animations in %.1fs"
        % (outp, st["bytes"] / 1048576.0, st["nodes"], st["meshes"], st["anims"], st["seconds"]))
    for s in st["skipped_meshes"]:
        log("  skipped mesh: %s" % s)
    for w in sorted(set(st["warnings"])):
        log("  note: %s" % w)
    return 0


if __name__ == "__main__":
    sys.exit(main())
