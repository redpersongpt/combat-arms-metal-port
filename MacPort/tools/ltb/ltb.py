"""
ltb.py - Pure-Python (3.9+, stdlib only) reader for LithTech Jupiter EX / Combat Arms
D3D model files (.ltb, LTB file type 1, model file version 23..25).

Format reference: engine source
  runtime/model/src/model_load.cpp      (ModelLoader::Load and friends)
  runtime/render_a/src/sys/d3d/d3dmeshrendobj_{rigid,skel,vertanim}.cpp (Load_ObjectData)
  tools/Model_Packer/lta2ltb_d3d.cpp     (writer, same order)
  tools/shared/model/model_save.cpp      (anim/node/socket writer)

All multi-byte values are little endian.  Strings are uint16 length + raw bytes
(no terminator; Korean names are cp949).

File layout (game files are v25 (2314), v23 (160) and one v18; runtime loader
says MIN 23, the tool chain writes 25 - no structural delta between 23 and 25
for D3D models; v18 differences are handled, see load()):

  LTB_Header (20 bytes, natural MSVC packing):
      u8 file_type(=1) u8 pad u16 ltb_version(=9) u8 res1 u8[3] pad u32 res2 res3 res4
  u32 model_version (25)
  ModelAllocations: 15 x u32
  str  command_string
  f32  vis_radius
  u32  num_obb, num_obb * 68 bytes
  u32  num_pieces, pieces...
  node tree (recursive, preorder)
  u32  num_weight_sets, sets...
  u32  num_child_models (>=1, includes self), (n-1) x str filename
  u32  num_anims, anims...
  u32  num_sockets, sockets...
  for each child model: u32 num_bindings, bindings (str name, vec3 dims, vec3 translation)
"""

import struct
import math
import os

__all__ = ["load", "LTBError", "Model", "quat_to_mat", "mat_mul", "mat_inverse",
           "mat_decompose", "COMPRESSION_NAMES", "RENDER_OBJECT_NAMES"]

MODEL_FILE_TYPE = 1
COMPRESSION_NAMES = {0: "none", 1: "relevant", 2: "relevant_16", 3: "relevant_rot16"}
RENDER_OBJECT_NAMES = {4: "rigid", 5: "skeletal", 6: "vertex_anim", 7: "null"}

MNODE_REMOVABLE = 1 << 0
MNODE_ROTATIONONLY = 1 << 1

VDT_POSITION = 0x0001
VDT_NORMAL = 0x0002
VDT_DIFFUSE = 0x0004
VDT_PSIZE = 0x0008
VDT_UVSETS_1 = 0x0010
VDT_UVSETS_2 = 0x0020
VDT_UVSETS_3 = 0x0040
VDT_UVSETS_4 = 0x0080
VDT_BASIS = 0x0100

_HEADER_NAMES = ("keyframes", "parent_anims", "nodes", "pieces", "child_models", "tris",
                 "verts", "vertex_weights", "lods", "sockets", "weight_sets", "strings",
                 "string_lengths", "vert_anim_data_size", "anim_data")


class LTBError(Exception):
    pass


# ----------------------------------------------------------------------------
# binary reader
# ----------------------------------------------------------------------------
class Reader(object):
    __slots__ = ("data", "pos", "end")

    def __init__(self, data, pos=0, end=None):
        self.data = data
        self.pos = pos
        self.end = len(data) if end is None else end

    def need(self, n):
        if self.pos + n > self.end:
            raise LTBError("unexpected end of data at 0x%x (need %d bytes, %d left)"
                           % (self.pos, n, self.end - self.pos))

    def unpack(self, fmt, size):
        self.need(size)
        v = struct.unpack_from(fmt, self.data, self.pos)
        self.pos += size
        return v

    def u8(self):
        self.need(1)
        v = self.data[self.pos]
        self.pos += 1
        return v

    def u16(self):
        return self.unpack("<H", 2)[0]

    def u32(self):
        return self.unpack("<I", 4)[0]

    def i32(self):
        return self.unpack("<i", 4)[0]

    def f32(self):
        return self.unpack("<f", 4)[0]

    def vec3(self):
        return self.unpack("<3f", 12)

    def quat(self):
        return self.unpack("<4f", 16)

    def floats(self, n):
        return self.unpack("<%df" % n, 4 * n)

    def raw(self, n):
        self.need(n)
        v = self.data[self.pos:self.pos + n]
        self.pos += n
        return v

    def string(self):
        n = self.u16()
        b = self.raw(n)
        try:
            return b.decode("ascii")
        except UnicodeDecodeError:
            try:
                return b.decode("cp949")
            except UnicodeDecodeError:
                return b.decode("latin-1")

    def skip(self, n):
        self.need(n)
        self.pos += n


# ----------------------------------------------------------------------------
# small matrix / quaternion helpers (row-major 4x4 lists, column-vector convention
# exactly like LTMatrix: translation lives in m[0][3], m[1][3], m[2][3])
# ----------------------------------------------------------------------------
def mat_identity():
    return [[1.0, 0.0, 0.0, 0.0], [0.0, 1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]


def mat_mul(a, b):
    return [[a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j]
             for j in range(4)] for i in range(4)]


def mat_inverse(m):
    """General 4x4 inverse (Gauss-Jordan)."""
    a = [list(map(float, row)) + [1.0 if i == j else 0.0 for j in range(4)] for i, row in enumerate(m)]
    for c in range(4):
        p = max(range(c, 4), key=lambda r: abs(a[r][c]))
        if abs(a[p][c]) < 1e-20:
            raise ValueError("singular matrix")
        a[c], a[p] = a[p], a[c]
        inv = 1.0 / a[c][c]
        a[c] = [v * inv for v in a[c]]
        for r in range(4):
            if r != c:
                f = a[r][c]
                if f != 0.0:
                    a[r] = [a[r][k] - f * a[c][k] for k in range(8)]
    return [row[4:] for row in a]


def quat_to_mat(q):
    """LithTech quat_ConvertToMatrix (q = x, y, z, w)."""
    x, y, z, w = q
    n = x * x + y * y + z * z + w * w
    s = 2.0 / n if n > 0.0 else 0.0
    xs, ys, zs = x * s, y * s, z * s
    wx, wy, wz = w * xs, w * ys, w * zs
    xx, xy, xz = x * xs, x * ys, x * zs
    yy, yz, zz = y * ys, y * zs, z * zs
    return [[1.0 - (yy + zz), xy - wz, xz + wy, 0.0],
            [xy + wz, 1.0 - (xx + zz), yz - wx, 0.0],
            [xz - wy, yz + wx, 1.0 - (xx + yy), 0.0],
            [0.0, 0.0, 0.0, 1.0]]


def mat_to_quat(m):
    """Rotation part of an orthonormal 3x3 -> quaternion (x, y, z, w)."""
    tr = m[0][0] + m[1][1] + m[2][2]
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        w = 0.25 * s
        x = (m[2][1] - m[1][2]) / s
        y = (m[0][2] - m[2][0]) / s
        z = (m[1][0] - m[0][1]) / s
    elif m[0][0] > m[1][1] and m[0][0] > m[2][2]:
        s = math.sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0
        w = (m[2][1] - m[1][2]) / s
        x = 0.25 * s
        y = (m[0][1] + m[1][0]) / s
        z = (m[0][2] + m[2][0]) / s
    elif m[1][1] > m[2][2]:
        s = math.sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0
        w = (m[0][2] - m[2][0]) / s
        x = (m[0][1] + m[1][0]) / s
        y = 0.25 * s
        z = (m[1][2] + m[2][1]) / s
    else:
        s = math.sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0
        w = (m[1][0] - m[0][1]) / s
        x = (m[0][2] + m[2][0]) / s
        y = (m[1][2] + m[2][1]) / s
        z = 0.25 * s
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
    return (x / n, y / n, z / n, w / n)


def mat_decompose(m):
    """-> (translation, rotation quat xyzw, scale). Handles negative determinant
    by flipping the X scale."""
    t = (m[0][3], m[1][3], m[2][3])
    cols = [[m[0][c], m[1][c], m[2][c]] for c in range(3)]
    sc = [math.sqrt(sum(v * v for v in col)) for col in cols]
    det = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
           - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
           + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))
    if det < 0:
        sc[0] = -sc[0]
    r = [[0.0] * 3 for _ in range(3)]
    for c in range(3):
        s = sc[c] if abs(sc[c]) > 1e-12 else 1.0
        for i in range(3):
            r[i][c] = cols[c][i] / s
    return t, mat_to_quat(r), tuple(sc)


# ----------------------------------------------------------------------------
# data classes
# ----------------------------------------------------------------------------
class Node(object):
    def __init__(self):
        self.name = ""
        self.index = 0          # flat (preorder) index used everywhere at runtime
        self.file_index = 0     # m_NodeIndex as stored in the file
        self.flags = 0
        self.matrix = None      # global bind transform (LithTech space)
        self.children = []      # Node objects
        self.parent = -1        # flat index or -1

    def __repr__(self):
        return "<Node %d %r>" % (self.index, self.name)


class Mesh(object):
    """Decoded D3D render object (one LOD of a piece)."""

    def __init__(self, kind):
        self.kind = kind            # 'rigid' | 'skeletal' | 'vertex_anim' | 'null'
        self.vert_count = 0
        self.poly_count = 0
        self.max_bones_per_tri = 0
        self.max_bones_per_vert = 0
        self.stream_flags = [0, 0, 0, 0]
        self.positions = []         # [(x,y,z)]
        self.normals = []
        self.uvs = []               # list of uv sets, each [(u,v)]
        self.basis = []             # [(Sx,Sy,Sz,Tx,Ty,Tz)] if present
        self.indices = []           # flat list, 3 per triangle
        self.joints = None          # [(n0,n1,n2,n3)] model node indices (skeletal only)
        self.weights = None         # [(w0,w1,w2,w3)]
        self.bone_effector = None   # rigid / VA: node the whole mesh is bound to
        self.anim_node = None       # VA: anim node index holding vertex frames
        self.undup_vert_count = 0   # VA
        self.dup_map = []           # VA: [(src, dst)]
        self.matrix_palettes = False
        self.reindexed_bones = False
        self.reindex_list = []
        self.min_bone = self.max_bone = 0
        self.bone_sets = []         # RD: [(first_vert, vert_count, (b0..b3), index_into_index_buffer)]


class LOD(object):
    def __init__(self):
        self.num_textures = 0
        self.textures = []
        self.render_style = 0
        self.render_priority = 0
        self.type = 0
        self.obj_size = 0
        self.mesh = None
        self.mesh_error = None
        self.used_nodes = []

    @property
    def type_name(self):
        return RENDER_OBJECT_NAMES.get(self.type, "type%d" % self.type)


class Piece(object):
    def __init__(self):
        self.name = ""
        self.lod_dists = []
        self.min_lod_offset = 0
        self.max_lod_offset = 0
        self.lods = []


class WeightSet(object):
    def __init__(self, name, weights):
        self.name = name
        self.weights = weights


class Anim(object):
    def __init__(self):
        self.name = ""
        self.dims = (0.0, 0.0, 0.0)
        self.compression = 0
        self.interpolation_ms = 200
        self.keyframes = []          # [(time_ms, string)]
        # per flat node index: dict(pos=[(x,y,z)...], rot=[(x,y,z,w)...]) or
        # dict(vertex=[[(x,y,z)...] per keyframe]) for vertex animated nodes
        self.tracks = []

    @property
    def times(self):
        return [k[0] for k in self.keyframes]

    @property
    def duration_ms(self):
        return self.keyframes[-1][0] if self.keyframes else 0

    def sample(self, node_index, frame):
        """Exactly what AnimNode::GetData does: (pos, quat) for a keyframe index."""
        tr = self.tracks[node_index]
        pos = tr.get("pos") or []
        rot = tr.get("rot") or []
        p = pos[frame] if len(pos) > 1 else (pos[0] if pos else (0.0, 0.0, 0.0))
        q = rot[frame] if len(rot) > 1 else (rot[0] if rot else (0.0, 0.0, 0.0, 1.0))
        return p, q


class Socket(object):
    def __init__(self):
        self.node = 0
        self.name = ""
        self.rot = (0.0, 0.0, 0.0, 1.0)
        self.pos = (0.0, 0.0, 0.0)
        self.scale = (1.0, 1.0, 1.0)


class Model(object):
    def __init__(self):
        self.path = None
        self.file_type = 0
        self.ltb_version = 0
        self.version = 0
        self.alloc = {}
        self.command_string = ""
        self.vis_radius = 0.0
        self.obbs = []
        self.pieces = []
        self.root = None
        self.nodes = []            # flat preorder list
        self.weight_sets = []
        self.child_models = []     # filenames of child models 1..n-1 (child 0 = self)
        self.num_child_models = 1
        self.anims = []
        self.sockets = []
        self.anim_bindings = []    # per child model: [(name, dims, translation)]
        self.file_size = 0
        self.end_offset = 0
        self.trailing = b""
        self.legacy_block = b""
        self.warnings = []

    def node_by_name(self, name):
        for n in self.nodes:
            if n.name.lower() == name.lower():
                return n
        return None

    def anim_by_name(self, name):
        for a in self.anims:
            if a.name.lower() == name.lower():
                return a
        return None

    def local_bind_matrix(self, i):
        """local = inverse(parent global) * global (model_load.cpp SetNodeParentOffsets)."""
        n = self.nodes[i]
        if n.parent < 0:
            return [row[:] for row in n.matrix]
        return mat_mul(mat_inverse(self.nodes[n.parent].matrix), n.matrix)


# ----------------------------------------------------------------------------
# mesh decoding
# ----------------------------------------------------------------------------
def _uv_sets(flags):
    if flags & VDT_UVSETS_1:
        return 1
    if flags & VDT_UVSETS_2:
        return 2
    if flags & VDT_UVSETS_3:
        return 3
    if flags & VDT_UVSETS_4:
        return 4
    return 0


def _vertex_layout(flags, n_blend, indexed):
    """Mirror of GetVertexFlags_and_Size (d3d_utils.h).  Returns (size, layout)
    where layout is a list of (field, count, fmtchar)."""
    layout = []
    size = 0
    if (flags & VDT_POSITION) and (flags & VDT_NORMAL):
        layout.append(("pos", 3, "f"))
        size += 12
        if n_blend:
            layout.append(("blend", n_blend, "f"))
            size += 4 * n_blend
        if indexed:
            layout.append(("index", 4, "B"))
            size += 4
        layout.append(("normal", 3, "f"))
        size += 12
    nuv = _uv_sets(flags)
    if nuv:
        layout.append(("uv", nuv * 2, "f"))
        size += 8 * nuv
    if flags & VDT_BASIS:
        layout.append(("basis", 6, "f"))
        size += 24
    return size, layout


def _read_streams(r, mesh, n_blend, indexed):
    """Reads the up-to-4 vertex streams. Returns per-vertex blend/index lists."""
    blends = None
    idx = None
    n = mesh.vert_count
    for s in range(4):
        flags = mesh.stream_flags[s]
        if not flags:
            continue
        vsize, layout = _vertex_layout(flags, n_blend, indexed)
        fmt = "<" + "".join("%d%s" % (c, t) for (_, c, t) in layout)
        if struct.calcsize(fmt) != vsize:
            raise LTBError("vertex layout mismatch")
        r.need(vsize * n)
        data = r.data
        base = r.pos
        unp = struct.Struct(fmt).unpack_from
        rows = [unp(data, base + i * vsize) for i in range(n)]
        r.pos += vsize * n
        off = 0
        for (field, cnt, _) in layout:
            sl = slice(off, off + cnt)
            if field == "pos":
                mesh.positions = [row[sl] for row in rows]
            elif field == "normal":
                mesh.normals = [row[sl] for row in rows]
            elif field == "blend":
                blends = [row[sl] for row in rows]
            elif field == "index":
                idx = [row[sl] for row in rows]
            elif field == "uv":
                for k in range(cnt // 2):
                    a = off + 2 * k
                    mesh.uvs.append([(row[a], row[a + 1]) for row in rows])
            elif field == "basis":
                mesh.basis = [row[sl] for row in rows]
            off += cnt
    return blends, idx


def _read_indices(r, mesh):
    n = mesh.poly_count * 3
    mesh.indices = list(r.unpack("<%dH" % n, 2 * n)) if n else []
    for i in mesh.indices:
        if i >= mesh.vert_count:
            raise LTBError("index %d out of range (%d verts)" % (i, mesh.vert_count))


def _decode_rigid(r):
    m = Mesh("rigid")
    m.vert_count, m.poly_count, m.max_bones_per_tri, m.max_bones_per_vert = r.unpack("<4I", 16)
    m.stream_flags = list(r.unpack("<4I", 16))
    m.bone_effector = r.u32()
    _read_streams(r, m, 0, False)
    _read_indices(r, m)
    return m


def _decode_va(r):
    m = Mesh("vertex_anim")
    (m.vert_count, m.undup_vert_count, m.poly_count, m.max_bones_per_tri,
     m.max_bones_per_vert) = r.unpack("<5I", 20)
    m.stream_flags = list(r.unpack("<4I", 16))
    m.anim_node = r.u32()
    m.bone_effector = r.u32()
    _read_streams(r, m, 0, False)
    _read_indices(r, m)
    nd = r.u32()
    if nd > 1000000:
        raise LTBError("bad VA dup map count %d" % nd)
    flat = r.unpack("<%dH" % (2 * nd), 4 * nd) if nd else ()
    m.dup_map = [(flat[2 * i], flat[2 * i + 1]) for i in range(nd)]
    return m


def _finish_weights(blends, nweights):
    """D3D blending: stored weights w0..w(n-2), last = 1 - sum."""
    out = []
    for b in blends:
        b = list(b[:nweights - 1])
        last = 1.0 - sum(b)
        if last < 0.0:
            last = 0.0
        b.append(last)
        while len(b) < 4:
            b.append(0.0)
        out.append(tuple(b[:4]))
    return out


def _decode_skel(r):
    m = Mesh("skeletal")
    m.vert_count, m.poly_count, m.max_bones_per_tri, m.max_bones_per_vert = r.unpack("<4I", 16)
    m.reindexed_bones = bool(r.u8())
    m.stream_flags = list(r.unpack("<4I", 16))
    m.matrix_palettes = bool(r.u8())
    if not m.matrix_palettes:
        # eD3DRenderDirect: verts grouped by bone set, weights follow set bone order
        nbt = m.max_bones_per_tri
        if nbt < 1 or nbt > 4:
            raise LTBError("bad max bones per tri %d" % nbt)
        blends, _ = _read_streams(r, m, nbt - 1, False)
        _read_indices(r, m)
        nsets = r.u32()
        if nsets > 100000:
            raise LTBError("bad bone set count %d" % nsets)
        for _ in range(nsets):
            first, cnt, b0, b1, b2, b3, iib = r.unpack("<2H4BI", 12)
            m.bone_sets.append((first, cnt, (b0, b1, b2, b3), iib))
        joints = [(0, 0, 0, 0)] * m.vert_count
        weights = [(1.0, 0.0, 0.0, 0.0)] * m.vert_count
        wl = _finish_weights(blends, nbt) if blends is not None else None
        for (first, cnt, bones, _) in m.bone_sets:
            nb = 0
            while nb < 4 and bones[nb] != 0xFF:
                nb += 1
            js = tuple((bones[k] if k < nb else 0) for k in range(4))
            for v in range(first, min(first + cnt, m.vert_count)):
                if wl is not None:
                    w = list(wl[v])
                else:
                    w = [1.0, 0.0, 0.0, 0.0]
                for k in range(nb, 4):
                    w[k] = 0.0
                joints[v] = js
                weights[v] = tuple(w)
        m.joints, m.weights = joints, weights
    else:
        m.min_bone, m.max_bone = r.unpack("<2I", 8)
        nbv = m.max_bones_per_vert
        if nbv < 2 or nbv > 4:
            raise LTBError("bad max bones per vert %d" % nbv)
        if m.reindexed_bones:
            nb = r.u32()
            if nb >= 10000:
                raise LTBError("crazy reindexed bone count %d" % nb)
            m.reindex_list = list(r.unpack("<%dI" % nb, 4 * nb)) if nb else []
        blends, idx = _read_streams(r, m, nbv - 1, True)
        _read_indices(r, m)
        wl = _finish_weights(blends, nbv) if blends is not None else [(1.0, 0, 0, 0)] * m.vert_count
        joints = []
        weights = []
        rl = m.reindex_list
        for v in range(m.vert_count):
            ii = idx[v] if idx is not None else (0, 0, 0, 0)
            w = list(wl[v])
            js = []
            for k in range(4):
                j = ii[k]
                if k >= nbv:
                    w[k] = 0.0
                if m.reindexed_bones:
                    j = rl[j] if j < len(rl) else 0
                js.append(j)
            joints.append(tuple(js))
            weights.append(tuple(w))
        m.joints, m.weights = joints, weights
    return m


_DECODERS = {4: _decode_rigid, 5: _decode_skel, 6: _decode_va}


# ----------------------------------------------------------------------------
# model sections
# ----------------------------------------------------------------------------
def _read_piece(r, model, decode_meshes):
    p = Piece()
    p.name = r.string()
    nlods = r.u32()
    if nlods > 64:
        raise LTBError("bad LOD count %d in piece %r" % (nlods, p.name))
    p.lod_dists = list(r.floats(nlods)) if nlods else []
    p.min_lod_offset = r.u32()
    p.max_lod_offset = r.u32()
    for _ in range(nlods):
        lod = LOD()
        lod.num_textures = r.u32()
        lod.textures = list(r.unpack("<4i", 16))
        lod.render_style = r.i32()
        # v18 files have no render priority byte (it was added before v23)
        lod.render_priority = r.u8() if model.version >= 23 else 0
        lod.type = r.u32()
        lod.obj_size = r.u32()
        start = r.pos
        r.need(lod.obj_size)
        if lod.type in _DECODERS and decode_meshes and lod.obj_size:
            sub = Reader(r.data, start, start + lod.obj_size)
            try:
                lod.mesh = _DECODERS[lod.type](sub)
                if sub.pos != sub.end:
                    lod.mesh_error = "render object not fully consumed (%d of %d bytes)" % (
                        sub.pos - start, lod.obj_size)
            except (LTBError, struct.error, IndexError) as e:
                lod.mesh = None
                lod.mesh_error = str(e)
            if lod.mesh_error:
                model.warnings.append("piece %r: %s" % (p.name, lod.mesh_error))
        elif lod.type == 7:
            lod.mesh = Mesh("null")
        elif lod.type not in (4, 5, 6, 7):
            model.warnings.append("piece %r: unknown render object type %d" % (p.name, lod.type))
        r.pos = start + lod.obj_size
        if model.version >= 23:     # v18 has no used-node list either
            n_used = r.u8()
            lod.used_nodes = list(r.raw(n_used))
        p.lods.append(lod)
    return p


def _read_nodes(r, model):
    flat = []

    def rec(parent_index, depth):
        if depth > 512:
            raise LTBError("node tree too deep")
        n = Node()
        n.name = r.string()
        n.file_index = r.u16()
        n.flags = r.u8()
        vals = r.floats(16)
        n.matrix = [list(vals[0:4]), list(vals[4:8]), list(vals[8:12]), list(vals[12:16])]
        n.index = len(flat)
        n.parent = parent_index
        flat.append(n)
        nchild = r.u32()
        if nchild > 4096:
            raise LTBError("bad child count %d" % nchild)
        for _ in range(nchild):
            n.children.append(rec(n.index, depth + 1))
        return n

    model.root = rec(-1, 0)
    model.nodes = flat


def _read_anim(r, model):
    a = Anim()
    a.dims = r.vec3()
    a.name = r.string()
    a.compression = r.u32()
    a.interpolation_ms = r.u32()
    nkf = r.u32()
    if nkf > 1000000:
        raise LTBError("bad keyframe count %d" % nkf)
    for _ in range(nkf):
        t = r.u32()
        s = r.string()
        a.keyframes.append((t, s))
    comp = a.compression
    if comp not in COMPRESSION_NAMES:
        raise LTBError("anim %r: unknown compression type %d" % (a.name, comp))
    tracks = [None] * len(model.nodes)
    # node data follows the node hierarchy recursively == flat preorder order
    for node in model.nodes:
        tr = {}
        if comp == 0:
            is_vertex = r.u8()
            if nkf <= 0:
                raise LTBError("anim %r has no keyframes" % a.name)
            if is_vertex:
                frames = []
                for _ in range(nkf):
                    nv = r.u32()
                    fl = r.floats(nv * 3) if nv else ()
                    frames.append([fl[3 * i:3 * i + 3] for i in range(nv)])
                tr["vertex"] = frames
            else:
                fl = r.floats(nkf * 3)
                tr["pos"] = [fl[3 * i:3 * i + 3] for i in range(nkf)]
                fl = r.floats(nkf * 4)
                tr["rot"] = [fl[4 * i:4 * i + 4] for i in range(nkf)]
        else:
            pos16 = comp == 2
            rot16 = comp in (2, 3)
            npos = r.u32()
            if npos > max(nkf, 1):
                raise LTBError("anim %r node %r: %d pos keys > %d keyframes" % (a.name, node.name, npos, nkf))
            if pos16:
                iv = r.unpack("<%dh" % (3 * npos), 6 * npos) if npos else ()
                tr["pos"] = [(iv[3 * i] / 16.0, iv[3 * i + 1] / 16.0, iv[3 * i + 2] / 16.0) for i in range(npos)]
            else:
                fl = r.floats(3 * npos) if npos else ()
                tr["pos"] = [fl[3 * i:3 * i + 3] for i in range(npos)]
            nrot = r.u32()
            if nrot > max(nkf, 1):
                raise LTBError("anim %r node %r: %d rot keys > %d keyframes" % (a.name, node.name, nrot, nkf))
            if rot16:
                iv = r.unpack("<%dh" % (4 * nrot), 8 * nrot) if nrot else ()
                k = 1.0 / 32767.0
                tr["rot"] = [(iv[4 * i] * k, iv[4 * i + 1] * k, iv[4 * i + 2] * k, iv[4 * i + 3] * k)
                             for i in range(nrot)]
            else:
                fl = r.floats(4 * nrot) if nrot else ()
                tr["rot"] = [fl[4 * i:4 * i + 4] for i in range(nrot)]
            if 1 < npos != nkf or 1 < nrot != nkf:
                model.warnings.append("anim %r node %r: key count (%d/%d) != keyframes %d"
                                      % (a.name, node.name, npos, nrot, nkf))
        tracks[node.index] = tr
    a.tracks = tracks
    return a


def _skip_legacy_block(r, m):
    want = m.alloc.get("parent_anims", 0)
    start = r.pos
    for off in range(0, 512, 4):
        p = start + off
        if p + 4 > r.end:
            break
        if struct.unpack_from("<I", r.data, p)[0] != want:
            continue
        t = Reader(r.data, p + 4, r.end)
        try:
            if want:
                _read_anim(t, m)
        except (LTBError, struct.error):
            continue
        blk = r.data[start:p]
        r.pos = p
        m.warnings.append("v%d: skipped %d-byte legacy block before animations" % (m.version, len(blk)))
        return blk
    raise LTBError("could not locate animation section in v%d file" % m.version)


def load(path_or_bytes, decode_meshes=True):
    """Parse an .ltb model.  Returns Model.  Raises LTBError on malformed files."""
    if isinstance(path_or_bytes, (bytes, bytearray)):
        data = bytes(path_or_bytes)
        path = None
    else:
        path = path_or_bytes
        with open(path, "rb") as f:
            data = f.read()
    m = Model()
    m.path = path
    m.file_size = len(data)
    r = Reader(data)
    if len(data) < 24:
        raise LTBError("file too small")
    m.file_type = data[0]
    if m.file_type != MODEL_FILE_TYPE:
        kind = {5: "D3D render style", 6: "PS2 render style", 7: "render object",
                9: "chunked 'LTBHeader' container (not a D3D model)"}.get(m.file_type, "unknown")
        raise LTBError("LTB file type %d (%s) - not a D3D model file" % (m.file_type, kind))
    m.ltb_version = struct.unpack_from("<H", data, 2)[0]
    r.pos = 20
    m.version = r.u32()
    if m.version < 18 or m.version > 25:
        m.warnings.append("unexpected model version %d" % m.version)
    # versions < 23 (one file in the game data is v18) lack the trailing
    # m_nAnimData allocation field; everything else is identical.
    nalloc = 15 if m.version >= 23 else 14
    vals = r.unpack("<%dI" % nalloc, 4 * nalloc)
    m.alloc = dict(zip(_HEADER_NAMES, vals))
    m.command_string = r.string()
    m.vis_radius = r.f32()
    nobb = r.u32()
    if nobb > 10000:
        raise LTBError("bad OBB count %d" % nobb)
    for _ in range(nobb):
        f = r.unpack("<15fIf", 68)
        m.obbs.append({"pos": f[0:3], "size": f[3:6], "basis": (f[6:9], f[9:12], f[12:15]),
                       "node": f[15], "radius": f[16]})
    npieces = r.u32()
    if npieces > 1024:
        raise LTBError("bad piece count %d" % npieces)
    for _ in range(npieces):
        m.pieces.append(_read_piece(r, m, decode_meshes))
    _read_nodes(r, m)
    nws = r.u32()
    if nws > 10000:
        raise LTBError("bad weight set count %d" % nws)
    for _ in range(nws):
        name = r.string()
        nw = r.u32()
        if nw != len(m.nodes):
            raise LTBError("weight set %r has %d weights for %d nodes" % (name, nw, len(m.nodes)))
        m.weight_sets.append(WeightSet(name, list(r.floats(nw))))
    nchild = r.u32()
    if nchild < 1 or nchild > 256:
        raise LTBError("bad child model count %d" % nchild)
    m.num_child_models = nchild
    for _ in range(1, nchild):
        m.child_models.append(r.string())
    if m.version < 23:
        # Pre-23 files (only FX/WATERFALL2.LTB, v18) carry an extra block of
        # unknown meaning before the animation count (observed: 32 bytes,
        # u32 0x2a, 6 x u32 0, f32 1.0).  Locate the anim count by scanning
        # for alloc['parent_anims'] followed by a sane anim header.
        m.legacy_block = _skip_legacy_block(r, m)
    nanims = r.u32()
    if nanims > 100000:
        raise LTBError("bad anim count %d" % nanims)
    for _ in range(nanims):
        m.anims.append(_read_anim(r, m))
    nsock = r.u32()
    if nsock > 10000:
        raise LTBError("bad socket count %d" % nsock)
    for _ in range(nsock):
        s = Socket()
        s.node = r.u32()
        if s.node >= len(m.nodes):
            raise LTBError("socket node index %d out of range" % s.node)
        s.name = r.string()
        s.rot = r.quat()
        s.pos = r.vec3()
        s.scale = r.vec3()
        m.sockets.append(s)
    for _ in range(nchild):
        nb = r.u32()
        if nb > 100000:
            raise LTBError("bad anim binding count %d" % nb)
        lst = []
        for _ in range(nb):
            name = r.string()
            dims = r.vec3()
            trans = r.vec3()
            lst.append((name, dims, trans))
        m.anim_bindings.append(lst)
    m.end_offset = r.pos
    m.trailing = data[r.pos:]
    return m


def anim_translation(model, anim_index):
    """Per-animation root translation (AnimInfo::m_vTranslation) from the self
    child-model bindings, or (0,0,0)."""
    if model.anim_bindings and anim_index < len(model.anim_bindings[0]):
        return model.anim_bindings[0][anim_index][2]
    return (0.0, 0.0, 0.0)
