// ltb.h - LithTech Jupiter EX / Combat Arms D3D model (.ltb) loader.
//
// C++ port of MacPort/tools/ltb/ltb.py (validated against all 2475 game
// models).  Authoritative engine references:
//   runtime/model/src/model_load.cpp               (ModelLoader::Load)
//   runtime/render_a/src/sys/d3d/d3dmeshrendobj_{rigid,skel,vertanim}.cpp
// All values little endian; strings = u16 length + bytes (cp949 for Korean).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "vmath.h"

namespace ltb {

using vm::Mat4;
using vm::Quat;
using vm::Vec3;

enum : uint8_t { MNODE_REMOVABLE = 1, MNODE_ROTATIONONLY = 2 };
enum RenderObjectType : uint32_t { RO_RIGID = 4, RO_SKELETAL = 5, RO_VERTEX_ANIM = 6, RO_NULL = 7 };
enum Compression : uint32_t { CMP_NONE = 0, CMP_RELEVANT = 1, CMP_RELEVANT_16 = 2, CMP_RELEVANT_ROT16 = 3 };

struct Node {
    std::string name;
    uint16_t fileIndex = 0;
    uint8_t flags = 0;
    Mat4 bind;            // global bind transform (model space)
    Mat4 invBind;         // inverse(bind)
    Mat4 localBind;       // inverse(parent.bind) * bind  (SetNodeParentOffsets)
    int parent = -1;
    std::vector<int> children;
};

// One decoded D3D render object (one LOD of a piece).  Joints are already
// resolved to model node indices (render-direct bone sets and re-indexed
// matrix palettes are flattened), up to 4 influences per vertex.
struct Mesh {
    uint32_t kind = RO_NULL;
    uint32_t vertCount = 0, polyCount = 0;
    uint32_t maxBonesPerTri = 0, maxBonesPerVert = 0;
    uint32_t streamFlags[4] = {0, 0, 0, 0};
    std::vector<float> pos;        // 3 * vertCount
    std::vector<float> nrm;        // 3 * vertCount (may be empty)
    std::vector<float> uv;         // 2 * vertCount, UV set 0 (may be empty)
    int uvSets = 0;
    std::vector<uint16_t> indices; // 3 * polyCount, D3D winding (clockwise = front)
    std::vector<uint16_t> joints;  // 4 * vertCount (node indices)
    std::vector<float> weights;    // 4 * vertCount
    uint32_t boneEffector = 0;     // rigid / VA: node the mesh is attached to
    uint32_t animNode = 0;         // VA: node carrying vertex frames
    uint32_t undupVertCount = 0;   // VA
    std::vector<std::pair<uint16_t, uint16_t>> dupMap;  // VA: (src, dst)
    bool matrixPalettes = false;
};

struct LOD {
    uint32_t numTextures = 0;
    int32_t textures[4] = {0, 0, 0, 0};
    int32_t renderStyle = 0;
    uint8_t renderPriority = 0;
    uint32_t type = 0;
    uint32_t objSize = 0;
    bool hasMesh = false;
    Mesh mesh;
    std::string error;
    std::vector<uint8_t> usedNodes;
};

struct Piece {
    std::string name;
    std::vector<float> lodDists;
    uint32_t minLodOffset = 0, maxLodOffset = 0;
    std::vector<LOD> lods;
};

struct WeightSet {
    std::string name;
    std::vector<float> weights;   // one per node
};

// Per-node animation data.  pos/rot arrays hold 0, 1 or N(=keyframes) keys
// (AnimNode::GetData clamps: size>1 -> [frame], size==1 -> [0]).
struct NodeTrack {
    std::vector<Vec3> pos;
    std::vector<Quat> rot;
    bool isVertex = false;
    std::vector<std::vector<float>> vertexFrames;   // per keyframe: 3*n floats
};

struct Anim {
    std::string name;
    Vec3 dims;
    uint32_t compression = 0;
    uint32_t interpolationMs = 200;
    std::vector<uint32_t> times;          // keyframe times (ms)
    std::vector<std::string> commands;    // keyframe strings (sound/fx)
    std::vector<NodeTrack> tracks;        // one per node (preorder)
    uint32_t durationMs() const { return times.empty() ? 0 : times.back(); }
};

struct Socket {
    uint32_t node = 0;
    std::string name;
    Quat rot;
    Vec3 pos;
    Vec3 scale{1, 1, 1};
};

struct AnimBinding {
    std::string name;
    Vec3 dims;
    Vec3 translation;
};

struct Model {
    std::string path;
    uint32_t version = 0;
    uint32_t alloc[15] = {};
    std::string commandString;
    float visRadius = 0;
    std::vector<Piece> pieces;
    std::vector<Node> nodes;               // flat preorder
    std::vector<WeightSet> weightSets;
    std::vector<std::string> childModels;  // child models 1..n-1 (0 = self)
    std::vector<Anim> anims;
    std::vector<Socket> sockets;
    std::vector<std::vector<AnimBinding>> animBindings;  // per child model
    std::vector<std::string> warnings;

    int findNode(const std::string& name) const;   // case-insensitive
    int findAnim(const std::string& name) const;
    int findWeightSet(const std::string& name) const;
    // AnimInfo::m_vTranslation for anim i (self child-model bindings).
    Vec3 animTranslation(size_t i) const;
};

// Parses an .ltb file.  Returns nullptr and sets *err on failure.
std::unique_ptr<Model> load(const std::string& path, bool decodeMeshes, std::string* err);
std::unique_ptr<Model> loadMemory(const uint8_t* data, size_t size, bool decodeMeshes, std::string* err);

}  // namespace ltb
