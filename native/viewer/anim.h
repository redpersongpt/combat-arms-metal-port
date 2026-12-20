// anim.h - animation library (own + child-model animations) and CPU pose
// evaluation that mirrors runtime/model/src/transformmaker.cpp:
//   * keyframe pair (prev, cur) + percent from AnimTracker time,
//   * pos lerp, quaternion slerp, per-anim root translation on node 0,
//   * MNODE_ROTATIONONLY nodes keep their bind offset from the parent,
//   * global = parentGlobal * local (preorder), skin = global * inverse(bind),
//   * optional second anim blended through a weight set (BlendTransform).
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "ltb.h"

namespace anim {

struct AnimRef {
    const ltb::Model* owner = nullptr;   // model that stores the animation
    const ltb::Anim* anim = nullptr;
    std::vector<int> nodeMap;            // target node -> owner track index (-1 = bind pose)
    vm::Vec3 translation;                // AnimInfo::m_vTranslation
    std::string source;                  // file name of the owner
};

class AnimSet {
public:
    // Collects target's own animations plus those of its child models
    // (resolved by file name next to the model / under gameRoot).
    void build(const ltb::Model& target, const std::string& gameRoot, bool loadChildren,
               std::vector<std::string>* log);
    // Re-maps another model's skeleton onto an existing AnimRef (by node name).
    static std::vector<int> mapNodes(const ltb::Model& target, const ltb::Model& owner);

    int find(const std::string& name) const;   // exact (case-insensitive), then prefix
    const std::vector<AnimRef>& anims() const { return anims_; }

private:
    std::vector<std::unique_ptr<ltb::Model>> children_;
    std::vector<AnimRef> anims_;
};

struct KeyRef {
    int prev = 0, cur = 0;
    float percent = 0.0f;
};

// AnimTracker-style time -> keyframe pair.  loop: wrap time by duration.
KeyRef findKeys(const ltb::Anim& a, float timeSec, bool loop);

struct Pose {
    std::vector<vm::Mat4> global;   // node global transforms (model space)
    std::vector<vm::Mat4> skin;     // global * invBind  (matrix palette)
    // per node: keyframe pair for vertex-animated nodes
    const AnimRef* ref = nullptr;
    KeyRef keys;
};

struct BlendLayer {
    const AnimRef* ref = nullptr;
    float timeSec = 0;
    const ltb::WeightSet* weights = nullptr;   // per node blend weight (2.0 = additive)
};

void evaluate(const ltb::Model& model, const AnimRef* ref, float timeSec, bool loop, Pose& out,
              const BlendLayer* layer = nullptr);

// Bind pose (no animation).
void bindPose(const ltb::Model& model, Pose& out);

// Pose of `model` driven by node names of an already evaluated pose of
// another model (used for --attach: hands model + weapon model share the
// ANI_* skeleton in game).  Nodes not found keep parentGlobal * localBind.
void poseFromNamed(const ltb::Model& model, const ltb::Model& srcModel, const Pose& src, Pose& out);

// Vertex animation: fills positions (3*vertCount) for a VA mesh, or returns false.
bool vertexAnimPositions(const ltb::Mesh& mesh, const Pose& pose, std::vector<float>& out);

}  // namespace anim
