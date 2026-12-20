// anim.cpp - see anim.h.
#include "anim.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <strings.h>

#include "util.h"

namespace anim {

using vm::Mat4;
using vm::Quat;
using vm::Vec3;

std::vector<int> AnimSet::mapNodes(const ltb::Model& target, const ltb::Model& owner) {
    // The engine indexes child anim nodes with the parent's node index (trees
    // must match); map by name to be safe, fall back to index when counts match.
    std::map<std::string, int> byName;
    for (size_t i = 0; i < owner.nodes.size(); i++) byName.emplace(util::lower(owner.nodes[i].name), (int)i);
    std::vector<int> map(target.nodes.size(), -1);
    for (size_t i = 0; i < target.nodes.size(); i++) {
        auto it = byName.find(util::lower(target.nodes[i].name));
        if (it != byName.end()) map[i] = it->second;
        else if (owner.nodes.size() == target.nodes.size()) map[i] = (int)i;
    }
    return map;
}

void AnimSet::build(const ltb::Model& target, const std::string& gameRoot, bool loadChildren,
                    std::vector<std::string>* log) {
    anims_.clear();
    std::vector<int> ident(target.nodes.size());
    for (size_t i = 0; i < ident.size(); i++) ident[i] = (int)i;
    std::string self = util::basename(target.path);
    for (size_t i = 0; i < target.anims.size(); i++) {
        AnimRef r;
        r.owner = &target;
        r.anim = &target.anims[i];
        r.nodeMap = ident;
        r.translation = target.animTranslation(i);
        r.source = self;
        anims_.push_back(std::move(r));
    }
    if (!loadChildren) return;
    for (const std::string& cname : target.childModels) {
        std::string cp = util::findFileCI(util::dirname(target.path), util::basename(cname));
        if (cp.empty() && !gameRoot.empty()) cp = util::resolveGamePath(gameRoot, cname);
        if (cp.empty() && !gameRoot.empty()) cp = util::findInTree(gameRoot, util::basename(cname));
        if (cp.empty()) {
            if (log) log->push_back("child model '" + cname + "' not found");
            continue;
        }
        std::string err;
        auto child = ltb::load(cp, false, &err);
        if (!child) {
            if (log) log->push_back("child model '" + cp + "' failed: " + err);
            continue;
        }
        std::vector<int> map = mapNodes(target, *child);
        int missing = 0;
        for (int v : map) missing += v < 0;
        if (log) {
            char buf[512];
            snprintf(buf, sizeof buf, "child model %s: %zu animations%s", util::basename(cp).c_str(),
                     child->anims.size(), missing ? (" (" + std::to_string(missing) + " nodes kept at bind pose)").c_str() : "");
            log->push_back(buf);
        }
        for (size_t i = 0; i < child->anims.size(); i++) {
            AnimRef r;
            r.owner = child.get();
            r.anim = &child->anims[i];
            r.nodeMap = map;
            r.translation = child->animTranslation(i);
            r.source = util::basename(cp);
            anims_.push_back(std::move(r));
        }
        children_.push_back(std::move(child));
    }
}

int AnimSet::find(const std::string& name) const {
    for (size_t i = 0; i < anims_.size(); i++)
        if (!strcasecmp(anims_[i].anim->name.c_str(), name.c_str())) return (int)i;
    for (size_t i = 0; i < anims_.size(); i++)
        if (!strncasecmp(anims_[i].anim->name.c_str(), name.c_str(), name.size())) return (int)i;
    // numeric index
    char* end = nullptr;
    long v = strtol(name.c_str(), &end, 10);
    if (end && *end == 0 && !name.empty() && v >= 0 && (size_t)v < anims_.size()) return (int)v;
    return -1;
}

KeyRef findKeys(const ltb::Anim& a, float timeSec, bool loop) {
    KeyRef k;
    const size_t n = a.times.size();
    if (n <= 1) return k;
    double t = timeSec * 1000.0;
    double dur = a.times.back();
    if (dur <= 0.0) {
        // zero-length multi-key anims (prefire/postfire): show last key
        k.prev = k.cur = (int)n - 1;
        return k;
    }
    if (loop) {
        t = std::fmod(t, dur);
        if (t < 0) t += dur;
    }
    if (t <= a.times[0]) return k;
    if (t >= dur) {
        k.prev = k.cur = (int)n - 1;
        return k;
    }
    size_t i = 0;
    while (i + 1 < n && a.times[i + 1] <= t) i++;
    k.prev = (int)i;
    k.cur = (int)std::min(i + 1, n - 1);
    uint32_t t0 = a.times[k.prev], t1 = a.times[k.cur];
    k.percent = t1 > t0 ? (float)((t - t0) / (double)(t1 - t0)) : 0.0f;
    return k;
}

namespace {

// AnimNode::GetData
void getData(const ltb::NodeTrack& tr, int frame, Vec3& p, Quat& q) {
    if (tr.pos.size() > 1) p = tr.pos[std::min<size_t>(frame, tr.pos.size() - 1)];
    else if (tr.pos.size() == 1) p = tr.pos[0];
    else p = Vec3();
    if (tr.rot.size() > 1) q = tr.rot[std::min<size_t>(frame, tr.rot.size() - 1)];
    else if (tr.rot.size() == 1) q = tr.rot[0];
    else q = Quat();
}

// TransformMaker::InitTransform for one anim (no cross-anim blending).
bool initTransform(const ltb::Model& model, const AnimRef& ref, const KeyRef& k, size_t node, Quat& q, Vec3& p) {
    int ti = node < ref.nodeMap.size() ? ref.nodeMap[node] : -1;
    if (ti < 0 || (size_t)ti >= ref.anim->tracks.size()) return false;
    const ltb::NodeTrack& tr = ref.anim->tracks[ti];
    Vec3 p1, p2;
    Quat q1, q2;
    getData(tr, k.prev, p1, q1);
    getData(tr, k.cur, p2, q2);
    q = vm::slerp(q1, q2, k.percent);
    p = vm::lerp(p1, p2, k.percent);
    if (node == 0) p += ref.translation;   // per-animation translation on the root
    (void)model;
    return true;
}

void finish(const ltb::Model& model, Pose& out) {
    out.skin.resize(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); i++) out.skin[i] = out.global[i] * model.nodes[i].invBind;
}

}  // namespace

void bindPose(const ltb::Model& model, Pose& out) {
    out.global.resize(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); i++) out.global[i] = model.nodes[i].bind;
    out.ref = nullptr;
    finish(model, out);
}

void evaluate(const ltb::Model& model, const AnimRef* ref, float timeSec, bool loop, Pose& out,
              const BlendLayer* layer) {
    if (!ref) {
        bindPose(model, out);
        return;
    }
    const size_t N = model.nodes.size();
    out.global.resize(N);
    out.ref = ref;
    out.keys = findKeys(*ref->anim, timeSec, loop);
    KeyRef lk;
    if (layer && layer->ref) lk = findKeys(*layer->ref->anim, layer->timeSec, loop);
    for (size_t i = 0; i < N; i++) {   // preorder: parents come first
        const ltb::Node& n = model.nodes[i];
        Quat q;
        Vec3 p;
        Mat4 local;
        bool animated = initTransform(model, *ref, out.keys, i, q, p);
        if (layer && layer->ref) {
            float w = 1.0f;
            if (layer->weights && i < layer->weights->weights.size()) w = layer->weights->weights[i];
            Quat q2;
            Vec3 p2;
            if (w != 0.0f && initTransform(model, *layer->ref, lk, i, q2, p2)) {
                if (!animated) { q = Quat(); p = n.localBind.translation(); animated = true; }
                if (w == 2.0f) {
                    // additive: frame relative to the layer's first key (InitTransformAdditive)
                    Quat bq; Vec3 bp;
                    int ti = layer->ref->nodeMap[i];
                    getData(layer->ref->anim->tracks[ti], 0, bp, bq);
                    Quat inv{-bq.x, -bq.y, -bq.z, bq.w};
                    // q = q * (~bq * q2)
                    auto mul = [](const Quat& a, const Quat& b) {
                        return Quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                                    a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                                    a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                                    a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
                    };
                    q = mul(q, mul(inv, q2));
                    p = p + (p2 - bp);
                } else {
                    q = vm::slerp(q, q2, w);
                    p = vm::lerp(p, p2, w);
                }
            }
        }
        if (animated) {
            local = vm::quatToMat(q);
            // MNODE_ROTATIONONLY: use the bind offset from the parent
            local.setTranslation((n.flags & ltb::MNODE_ROTATIONONLY) ? n.localBind.translation() : p);
        } else {
            local = n.localBind;
        }
        out.global[i] = n.parent >= 0 ? out.global[n.parent] * local : local;
    }
    finish(model, out);
}

void poseFromNamed(const ltb::Model& model, const ltb::Model& srcModel, const Pose& src, Pose& out) {
    std::vector<int> map = AnimSet::mapNodes(model, srcModel);
    out.global.resize(model.nodes.size());
    out.ref = nullptr;
    for (size_t i = 0; i < model.nodes.size(); i++) {
        const ltb::Node& n = model.nodes[i];
        int s = map[i];
        if (s >= 0 && (size_t)s < src.global.size()) out.global[i] = src.global[s];
        else out.global[i] = n.parent >= 0 ? out.global[n.parent] * n.localBind : n.bind;
    }
    finish(model, out);
}

bool vertexAnimPositions(const ltb::Mesh& mesh, const Pose& pose, std::vector<float>& out) {
    if (mesh.kind != ltb::RO_VERTEX_ANIM || !pose.ref) return false;
    const AnimRef& ref = *pose.ref;
    int ti = mesh.animNode < ref.nodeMap.size() ? ref.nodeMap[mesh.animNode] : -1;
    if (ti < 0) return false;
    const ltb::NodeTrack& tr = ref.anim->tracks[ti];
    if (!tr.isVertex || tr.vertexFrames.empty()) return false;
    const auto& f0 = tr.vertexFrames[std::min<size_t>(pose.keys.prev, tr.vertexFrames.size() - 1)];
    const auto& f1 = tr.vertexFrames[std::min<size_t>(pose.keys.cur, tr.vertexFrames.size() - 1)];
    out = mesh.pos;
    size_t n = std::min<size_t>(mesh.undupVertCount, mesh.vertCount);
    float t = pose.keys.percent;
    for (size_t v = 0; v < n; v++)
        for (int c = 0; c < 3; c++) {
            size_t k = 3 * v + c;
            if (k < f0.size() && k < f1.size()) out[k] = f0[k] + (f1[k] - f0[k]) * t;
        }
    for (auto& d : mesh.dupMap)
        if (d.first < mesh.vertCount && d.second < mesh.vertCount)
            for (int c = 0; c < 3; c++) out[3 * d.second + c] = out[3 * d.first + c];
    return true;
}

}  // namespace anim
