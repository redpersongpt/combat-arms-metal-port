// renderer.h - Metal renderer for LTB models (groundwork for the render_a
// Metal backend).
//
// Conventions kept identical to the D3D9 engine so the data needs no
// conversion:
//   * left-handed world (+X right, +Y up, +Z forward), D3DX-style LH
//     view/projection with clip z in [0,1]  == Metal clip space;
//   * matrices row-major with column vectors (LTMatrix); transposed on
//     upload into MSL float4x4 (column-major);
//   * D3D default cull mode (CCW culled) == Metal frontFacing = Clockwise +
//     cullMode Back;
//   * texture origin top-left in both APIs: DTX rows / UVs used unchanged;
//   * GPU skinning: matrix palette (global * inverse(bind)) indexed by model
//     node, up to 4 weights per vertex (rigid and VA meshes = 1 bone).
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "anim.h"
#include "dtx.h"
#include "ltb.h"
#include "vmath.h"

#ifdef __OBJC__
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#endif

enum class ShadeMode { Textured = 0, PieceColor = 1, Normals = 2, Weights = 3 };

struct Camera {
    vm::Mat4 view = vm::Mat4::identity();
    vm::Mat4 proj = vm::Mat4::identity();
    vm::Vec3 eye;
    vm::Vec3 lightDir{0.3f, -0.6f, 0.7f};   // direction the light travels (world)
};

struct RenderOptions {
    ShadeMode shade = ShadeMode::Textured;
    int cull = 1;              // 0 none, 1 back (D3D default), 2 front
    bool alphaTest = false;
    bool wireframe = false;
    float clearColor[4] = {0.18f, 0.20f, 0.23f, 1.0f};
    int msaa = 4;
};

class Renderer {
public:
    Renderer();
    ~Renderer();
    bool init(std::string* err);
    const char* deviceName() const;

    // Textures (cached by path).  Returns -1 on failure (*err set).
    int loadTexture(const std::string& path, std::string* err, bool cpuDecode = false);
    int checkerTexture();
    std::string textureInfo(int tex) const;

    // Models: uploads LOD `lod` of every piece.  Returns model handle.
    int addModel(const ltb::Model* model, int lod);
    size_t pieceCount(int model) const;
    void setPieceTexture(int model, size_t piece, int tex);
    void setPieceVisible(int model, size_t piece, bool visible);
    void setPieceAlphaTest(int model, size_t piece, bool on);
    // Uploads the matrix palette (and vertex-animation positions).
    void setPose(int model, const anim::Pose& pose);

    void setCamera(const Camera& cam) { camera_ = cam; }
    RenderOptions& options() { return opts_; }

    // Window path: waits for a free frame slot (3 in flight) before setPose().
    void beginFrame();

    // Offscreen render -> RGBA8 pixels (top row first).
    bool renderOffscreen(int width, int height, std::vector<uint8_t>& rgba, std::string* err);

#ifdef __OBJC__
    id<MTLDevice> device() const;
    // Window path: draws one frame into the layer's next drawable.
    void drawToLayer(CAMetalLayer* layer);
#endif

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
    Camera camera_;
    RenderOptions opts_;
};

bool writePNG(const std::string& path, int width, int height, const std::vector<uint8_t>& rgba);
