// main.mm - caviewer: native Metal viewer for Combat Arms LTB models.
//
//   caviewer MODEL.ltb [--anim NAME|--list] [--time SEC] [--tex SPEC]...
//            [--png out.png --size 1280x800] [--yaw/--pitch/--dist] ...
//
// Without --png an NSWindow + CAMetalLayer viewer opens (orbit camera,
// animation playback).  See README.md.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#include "anim.h"
#include "attr.h"
#include "dtx.h"
#include "ltb.h"
#include "renderer.h"
#include "util.h"

static const char* kDefaultGameRoot = "../../MacPort/Client/Game";

struct TexSpec {
    int model = 0;          // 0 = primary, k = k-th --attach
    std::string target;     // "" = all pieces, number = texture index, else piece name
    std::string file;
};

struct Options {
    std::string modelPath;
    std::vector<std::string> attach;
    std::string animName;
    bool list = false;
    float time = 0.0f;
    std::string blendAnim, weightSet;
    float blendTime = -1.0f;
    std::vector<TexSpec> tex;
    std::string hands;
    std::string gameRoot;
    bool useAttr = true, children = true, loop = true, cpuDecode = false, pv = false;
    int lod = 0;
    std::vector<std::string> hide;
    std::string png;
    int width = 1280, height = 800;
    float yaw = 0, pitch = 10, dist = -1, fov = 50;
    vm::Vec3 pvPos;
    bool targetSet = false;
    vm::Vec3 target;  // orbit target override   // weapon "Pos" offset in camera space (WEAPONS.TXT)
    bool yawSet = false;
    ShadeMode shade = ShadeMode::Textured;
    int cull = 1;
    bool alphaTest = false, wire = false;
    std::string dtxIn, dtxOut;
    bool verbose = false;
    int exitAfter = 0;   // window mode: quit after N frames (smoke test)
};

static void usage() {
    fprintf(stderr,
            "usage: caviewer MODEL.ltb [options]\n"
            "  --list                 list pieces, textures and animations, then exit\n"
            "  --anim NAME|INDEX      animation (own or child model); 'none' = bind pose\n"
            "  --time SEC             time inside the animation (default 0, wraps)\n"
            "  --clamp                clamp time instead of looping\n"
            "  --blend NAME --wset W  blend a second animation through weight set W (upper/Lower)\n"
            "  --attach MODEL.ltb     extra model posed by node name from the primary (repeatable)\n"
            "  --tex SPEC             texture override: file.dtx | IDX=file.dtx | PIECE=file.dtx,\n"
            "                         prefix @K: for the K-th attached model (repeatable)\n"
            "  --hands FILE.dtx       texture for the 'Hands' skin placeholder\n"
            "  --game DIR             game resource root (default: auto)\n"
            "  --no-attr              do not read ATTRIBUTES/*.TXT for skins\n"
            "  --no-children          ignore child-model animations\n"
            "  --lod N  --hide PIECE  LOD to draw / hide a piece (repeatable)\n"
            "  --shade tex|color|normal|weights   --cull none|back|front   --alphatest  --wire\n"
            "  --png OUT.png --size WxH           offscreen render (headless)\n"
            "  --yaw DEG --pitch DEG --dist D --fov DEG   orbit camera (dist<0: auto)\n"
            "  --target X,Y,Z         orbit target (default: centre of the posed bounds)\n"
            "  --pv                   first-person camera: eye at origin looking down +Z\n"
            "                         (engine 'really close' path: identity view, PVModelFOV=50)\n"
            "  --pvpos X,Y,Z          weapon offset in camera space (WEAPONS.TXT Pos=), implies --pv\n"
            "  --rgba                 decode BC textures on the CPU (RGBA8 + mips)\n"
            "  --dtx2png IN.dtx OUT.png           decode a DTX (CPU) and exit\n"
            "  --exit-after N         window mode: quit after N frames (smoke test)\n"
            "window keys: Space/Right next anim, Left prev, Up/Down speed, P pause,\n"
            "             , . step frame, T shade mode, W wireframe, C cull, R reset camera\n");
}

static bool parseArgs(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&](const char* what) -> std::string {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value for %s\n", what);
                exit(2);
            }
            return argv[++i];
        };
        if (a == "--list") o.list = true;
        else if (a == "--anim") o.animName = next("--anim");
        else if (a == "--time") o.time = (float)atof(next("--time").c_str());
        else if (a == "--clamp") o.loop = false;
        else if (a == "--blend") o.blendAnim = next("--blend");
        else if (a == "--wset") o.weightSet = next("--wset");
        else if (a == "--blend-time") o.blendTime = (float)atof(next("--blend-time").c_str());
        else if (a == "--attach") o.attach.push_back(next("--attach"));
        else if (a == "--tex") {
            std::string s = next("--tex");
            TexSpec t;
            if (s.size() > 2 && s[0] == '@') {
                size_t c = s.find(':');
                t.model = atoi(s.substr(1, c - 1).c_str());
                s = s.substr(c + 1);
            }
            size_t eq = s.find('=');
            if (eq != std::string::npos) {
                t.target = s.substr(0, eq);
                t.file = s.substr(eq + 1);
            } else {
                t.file = s;
            }
            o.tex.push_back(t);
        } else if (a == "--hands") o.hands = next("--hands");
        else if (a == "--game") o.gameRoot = next("--game");
        else if (a == "--no-attr") o.useAttr = false;
        else if (a == "--no-children") o.children = false;
        else if (a == "--lod") o.lod = atoi(next("--lod").c_str());
        else if (a == "--hide") o.hide.push_back(next("--hide"));
        else if (a == "--png") o.png = next("--png");
        else if (a == "--size") {
            std::string s = next("--size");
            if (sscanf(s.c_str(), "%dx%d", &o.width, &o.height) != 2) return false;
        } else if (a == "--yaw") { o.yaw = (float)atof(next("--yaw").c_str()); o.yawSet = true; }
        else if (a == "--pitch") o.pitch = (float)atof(next("--pitch").c_str());
        else if (a == "--dist") o.dist = (float)atof(next("--dist").c_str());
        else if (a == "--fov") o.fov = (float)atof(next("--fov").c_str());
        else if (a == "--pv") o.pv = true;
        else if (a == "--target") {
            o.targetSet = true;
            if (sscanf(next("--target").c_str(), "%f,%f,%f", &o.target.x, &o.target.y, &o.target.z) != 3) return false;
        }
        else if (a == "--pvpos") {
            o.pv = true;
            if (sscanf(next("--pvpos").c_str(), "%f,%f,%f", &o.pvPos.x, &o.pvPos.y, &o.pvPos.z) != 3) return false;
        }
        else if (a == "--shade") {
            std::string s = next("--shade");
            o.shade = s == "color" ? ShadeMode::PieceColor : s == "normal" ? ShadeMode::Normals
                    : s == "weights" ? ShadeMode::Weights : ShadeMode::Textured;
        } else if (a == "--cull") {
            std::string s = next("--cull");
            o.cull = s == "none" ? 0 : s == "front" ? 2 : 1;
        } else if (a == "--alphatest") o.alphaTest = true;
        else if (a == "--wire") o.wire = true;
        else if (a == "--rgba") o.cpuDecode = true;
        else if (a == "-v" || a == "--verbose") o.verbose = true;
        else if (a == "--exit-after") o.exitAfter = atoi(next("--exit-after").c_str());
        else if (a == "--dtx2png") { o.dtxIn = next("--dtx2png"); o.dtxOut = next("--dtx2png"); }
        else if (a == "-h" || a == "--help") return false;
        else if (!a.empty() && a[0] == '-') { fprintf(stderr, "unknown option %s\n", a.c_str()); return false; }
        else if (o.modelPath.empty()) o.modelPath = a;
        else { fprintf(stderr, "extra argument %s\n", a.c_str()); return false; }
    }
    return !o.modelPath.empty() || !o.dtxIn.empty();
}

// ---------------------------------------------------------------------------

struct LoadedModel {
    std::unique_ptr<ltb::Model> model;
    std::string rel;        // game-relative path ("GUNS_M_PV_AR\\PV_AR_M4A1_SH.ltb")
    int gpu = -1;
    anim::Pose pose;
    std::vector<std::string> pieceTexInfo;
};

struct App {
    Options opt;
    std::string gameRoot;
    std::vector<LoadedModel> models;   // [0] = primary
    anim::AnimSet anims;
    Renderer renderer;
    std::unique_ptr<attr::Resolver> resolver;
    int animIndex = -1;
    vm::Vec3 center;
    float radius = 50;
    // window state
    float time = 0, speed = 1;
    bool paused = false;
    float yaw = 0, pitch = 10, dist = -1;
};

static std::string relToRoot(const std::string& root, const std::string& path) {
    char a[PATH_MAX], b[PATH_MAX];
    if (!realpath(root.c_str(), a) || !realpath(path.c_str(), b)) return "";
    std::string r(a), p(b);
    if (p.size() > r.size() + 1 && !strncasecmp(p.c_str(), r.c_str(), r.size()) && p[r.size()] == '/') {
        std::string rel = p.substr(r.size() + 1);
        for (auto& c : rel) if (c == '/') c = '\\';
        return rel;
    }
    return "";
}

static std::string detectGameRoot(const std::string& model) {
    std::string d = util::dirname(model);
    for (int i = 0; i < 4 && d.size() > 1; i++) {
        if (!util::findFileCI(d, "ATTRIBUTES").empty() || !util::findFileCI(d, "TEXTURES").empty()) return d;
        d = util::dirname(d);
    }
    return util::isDir(kDefaultGameRoot) ? kDefaultGameRoot : "";
}

static std::string resolveTexPath(const App& app, const std::string& f) {
    if (util::isFile(f)) return f;
    if (!app.gameRoot.empty()) {
        std::string p = util::resolveGamePath(app.gameRoot, f);
        if (!p.empty()) return p;
    }
    return "";
}

static bool isFillerSkin(const std::string& s) {
    std::string l = util::lower(s);
    return l.find("blank") != std::string::npos || l.find("clouds") != std::string::npos ||
           l.find("spec") != std::string::npos || l.find("8xnone") != std::string::npos;
}

static int pieceTexIndex(const ltb::Piece& p, int lod) {
    if (p.lods.empty()) return 0;
    const ltb::LOD& l = p.lods[std::min<size_t>(std::max(lod, 0), p.lods.size() - 1)];
    return l.numTextures > 0 ? l.textures[0] : 0;
}

static void assignTextures(App& app, int mi) {
    LoadedModel& lm = app.models[mi];
    const ltb::Model& m = *lm.model;
    Renderer& R = app.renderer;
    std::string hands = app.opt.hands;
    attr::SkinList skins;
    bool haveSkins = false;
    bool aniCompanion = false;
    if (app.resolver && app.opt.useAttr && !lm.rel.empty()) {
        haveSkins = app.resolver->lookup(lm.rel, skins);
        if (!haveSkins) {
            // ANI_* models (first-person arms + weapon skeleton/animations) are
            // only referenced as child models of PV_* models: borrow their skins.
            std::string base = util::basename(lm.rel);
            if (!strncasecmp(base.c_str(), "ANI_", 4)) {
                std::string companion = util::dirname(lm.rel) + "\\PV_" + base.substr(4);
                haveSkins = app.resolver->lookup(companion, skins);
                if (haveSkins) {
                    aniCompanion = true;
                    skins.origin += " (via " + util::basename(companion) + ", per-piece heuristic)";
                }
            }
        }
        if (hands.empty()) hands = app.resolver->defaultHandsSkin();
    }
    std::string guessed;
    if (!haveSkins && app.resolver) guessed = app.resolver->guessTexture(m.path);
    lm.pieceTexInfo.assign(m.pieces.size(), "");
    for (size_t pi = 0; pi < m.pieces.size(); pi++) {
        const ltb::Piece& p = m.pieces[pi];
        int ti = pieceTexIndex(p, app.opt.lod);
        std::string file, why;
        // 1. command line
        int best = -1;
        for (const TexSpec& t : app.opt.tex) {
            if (t.model != mi) continue;
            int rank = -1;
            if (t.target.empty()) rank = 0;
            else if (!strcasecmp(t.target.c_str(), p.name.c_str())) rank = 2;
            else if (isdigit((unsigned char)t.target[0]) && atoi(t.target.c_str()) == ti) rank = 1;
            if (rank > best) {
                best = rank;
                file = t.file;
                why = "--tex";
            }
        }
        // 2. attribute files
        if (file.empty() && haveSkins) {
            if (aniCompanion) {
                std::string l = util::lower(p.name);
                bool isArm = l.find("arm") != std::string::npos || l.find("hand") != std::string::npos ||
                             l.rfind("object", 0) == 0;
                if (isArm) file = hands;
                else
                    for (auto& s : skins.skins)
                        if (!isFillerSkin(s.second) && strcasecmp(s.second.c_str(), hands.c_str())) {
                            file = s.second;
                            break;
                        }
            } else {
                auto it = skins.skins.find(ti);
                if (it != skins.skins.end()) file = it->second;
            }
            why = skins.origin;
        }
        // 3. name heuristic
        if (file.empty() && !guessed.empty()) {
            file = guessed;
            why = "name heuristic";
        }
        int tex = -1;
        std::string path = file.empty() ? "" : resolveTexPath(app, file);
        if (!path.empty()) {
            std::string err;
            tex = R.loadTexture(path, &err, app.opt.cpuDecode);
            if (tex < 0) why += " (load failed: " + err + ")";
        } else if (!file.empty()) {
            why += " (not found: " + file + ")";
        }
        if (tex < 0) {
            tex = R.checkerTexture();
            if (why.empty()) why = "no mapping";
            why += " -> checker";
        }
        R.setPieceTexture(lm.gpu, pi, tex);
        // translucent render styles (RS/TRANSPARENT.LTB, MARKTRANSPARENT, ENV_ALPHA_MASK):
        // approximated with alpha test
        if (haveSkins && !p.lods.empty()) {
            int rsi = p.lods[std::min<size_t>(std::max(app.opt.lod, 0), p.lods.size() - 1)].renderStyle;
            auto rs = skins.renderStyles.find(rsi);
            if (rs != skins.renderStyles.end()) {
                std::string l = util::lower(rs->second);
                if (l.find("transparent") != std::string::npos || l.find("alpha") != std::string::npos) {
                    R.setPieceAlphaTest(lm.gpu, pi, true);
                    why += ", " + util::basename(rs->second) + " -> alpha test";
                }
            }
        }
        char buf[1024];
        snprintf(buf, sizeof buf, "tex[%d] = %s  [%s]  {%s}", ti, path.empty() ? "<checker>" : path.c_str(),
                 why.c_str(), R.textureInfo(tex).c_str());
        lm.pieceTexInfo[pi] = buf;
        for (auto& h : app.opt.hide)
            if (!strcasecmp(h.c_str(), p.name.c_str())) R.setPieceVisible(lm.gpu, pi, false);
    }
}

static void poseAll(App& app, float t) {
    const auto& list = app.anims.anims();
    const anim::AnimRef* ref = app.animIndex >= 0 ? &list[app.animIndex] : nullptr;
    anim::BlendLayer layer;
    anim::BlendLayer* lp = nullptr;
    if (!app.opt.blendAnim.empty()) {
        int bi = app.anims.find(app.opt.blendAnim);
        if (bi >= 0) {
            layer.ref = &list[bi];
            layer.timeSec = app.opt.blendTime >= 0 ? app.opt.blendTime : t;
            int ws = app.models[0].model->findWeightSet(app.opt.weightSet);
            layer.weights = ws >= 0 ? &app.models[0].model->weightSets[ws] : nullptr;
            lp = &layer;
        }
    }
    LoadedModel& p = app.models[0];
    anim::evaluate(*p.model, ref, t, app.opt.loop, p.pose, lp);
    for (size_t i = 1; i < app.models.size(); i++)
        anim::poseFromNamed(*app.models[i].model, *p.model, p.pose, app.models[i].pose);
}

static void uploadPoses(App& app) {
    for (auto& lm : app.models) app.renderer.setPose(lm.gpu, lm.pose);
}

// Bounds of the skinned meshes for the current poses.
static void computeBounds(App& app) {
    vm::Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
    bool any = false;
    for (auto& lm : app.models) {
        const ltb::Model& m = *lm.model;
        for (size_t pi = 0; pi < m.pieces.size(); pi++) {
            const ltb::Piece& p = m.pieces[pi];
            bool hidden = false;
            for (auto& h : app.opt.hide) hidden |= !strcasecmp(h.c_str(), p.name.c_str());
            if (hidden || p.lods.empty()) continue;
            const ltb::LOD& l = p.lods[std::min<size_t>(std::max(app.opt.lod, 0), p.lods.size() - 1)];
            if (!l.hasMesh) continue;
            const ltb::Mesh& me = l.mesh;
            std::vector<float> vapos;
            const bool va = me.kind == ltb::RO_VERTEX_ANIM;
            const std::vector<float>& P = (va && anim::vertexAnimPositions(me, lm.pose, vapos)) ? vapos : me.pos;
            for (uint32_t v = 0; v < me.vertCount; v++) {
                vm::Vec3 pos(P[3 * v], P[3 * v + 1], P[3 * v + 2]), acc;
                if (va) {   // frames are in the bone effector's space
                    uint32_t be = me.boneEffector < lm.pose.global.size() ? me.boneEffector : 0;
                    acc = lm.pose.global.empty() ? pos : lm.pose.global[be].xformPoint(pos);
                    lo = vm::Vec3(std::min(lo.x, acc.x), std::min(lo.y, acc.y), std::min(lo.z, acc.z));
                    hi = vm::Vec3(std::max(hi.x, acc.x), std::max(hi.y, acc.y), std::max(hi.z, acc.z));
                    any = true;
                    continue;
                }
                float ws = 0;
                for (int k = 0; k < 4; k++) {
                    float w = me.weights[4 * v + k];
                    uint16_t j = me.joints[4 * v + k];
                    if (w <= 0 || j >= lm.pose.skin.size()) continue;
                    acc += lm.pose.skin[j].xformPoint(pos) * w;
                    ws += w;
                }
                if (ws <= 0) continue;
                acc = acc * (1.0f / ws);
                lo = vm::Vec3(std::min(lo.x, acc.x), std::min(lo.y, acc.y), std::min(lo.z, acc.z));
                hi = vm::Vec3(std::max(hi.x, acc.x), std::max(hi.y, acc.y), std::max(hi.z, acc.z));
                any = true;
            }
        }
    }
    if (!any) {
        app.center = vm::Vec3();
        app.radius = 50;
        return;
    }
    app.center = (lo + hi) * 0.5f;
    app.radius = std::max(1.0f, vm::length(hi - lo) * 0.5f);
}

static Camera makeCamera(const App& app, int w, int h) {
    Camera c;
    const float aspect = (float)w / (float)std::max(1, h);
    const float fov = app.opt.fov * (float)M_PI / 180.0f;
    if (app.opt.pv) {
        // Player-view weapons are posed in camera space: eye at origin, +Z forward.
        c.eye = vm::Vec3();
        c.view = vm::Mat4::identity();   // d3d_SetReallyClose: identity view
        c.view.setTranslation(app.opt.pvPos);
        c.proj = vm::perspectiveLH(fov, aspect, 0.5f, 2000.0f);
        c.lightDir = vm::normalize(vm::Vec3(0.35f, -0.5f, 0.8f));
        return c;
    }
    float yaw = app.yaw * (float)M_PI / 180.0f, pitch = app.pitch * (float)M_PI / 180.0f;
    float dist = app.dist > 0 ? app.dist : app.radius / std::sin(fov * 0.5f) * 0.8f;
    // yaw 0: camera on the model's +Z side looking towards -Z
    vm::Vec3 dir(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    c.eye = app.center + dir * dist;
    c.view = vm::lookAtLH(c.eye, app.center, vm::Vec3(0, 1, 0));
    float zn = std::max(0.5f, dist - app.radius * 2.0f), zf = dist + app.radius * 2.0f;
    c.proj = vm::perspectiveLH(fov, aspect, std::min(zn, dist * 0.1f), zf);
    vm::Vec3 fwd = vm::normalize(app.center - c.eye);
    vm::Vec3 right = vm::normalize(vm::cross(vm::Vec3(0, 1, 0), fwd));
    c.lightDir = vm::normalize(fwd + vm::Vec3(0, -0.7f, 0) + right * 0.45f);
    return c;
}

static void listModel(App& app) {
    for (size_t mi = 0; mi < app.models.size(); mi++) {
        const LoadedModel& lm = app.models[mi];
        const ltb::Model& m = *lm.model;
        printf("%s %s (v%u, %zu nodes, %zu pieces, %zu own anims, %zu weight sets, children: %zu)\n",
               mi ? "attach" : "model", m.path.c_str(), m.version, m.nodes.size(), m.pieces.size(), m.anims.size(),
               m.weightSets.size(), m.childModels.size());
        for (size_t pi = 0; pi < m.pieces.size(); pi++) {
            const ltb::Piece& p = m.pieces[pi];
            const char* kind = "none";
            uint32_t nv = 0, nt = 0;
            if (!p.lods.empty()) {
                const ltb::LOD& l = p.lods[0];
                kind = l.type == 4 ? "rigid" : l.type == 5 ? "skeletal" : l.type == 6 ? "vertex-anim" : "null";
                nv = l.mesh.vertCount;
                nt = l.mesh.polyCount;
            }
            printf("  piece %-20s %-11s %5u verts %5u tris  %s\n", p.name.c_str(), kind, nv, nt,
                   lm.pieceTexInfo.size() > pi ? lm.pieceTexInfo[pi].c_str() : "");
        }
        for (auto& w : m.warnings) printf("  warning: %s\n", w.c_str());
    }
    const auto& list = app.anims.anims();
    printf("animations (%zu):\n", list.size());
    for (size_t i = 0; i < list.size(); i++) {
        const ltb::Anim& a = *list[i].anim;
        printf("  %4zu  %-28s %4zu keys %6u ms  %-14s %s\n", i, a.name.c_str(), a.times.size(), a.durationMs(),
               a.compression == 0 ? "none" : a.compression == 1 ? "relevant" : a.compression == 2 ? "relevant_16" : "rot16",
               list[i].source.c_str());
    }
}

// ---------------------------------------------------------------------------
// window mode

@interface ViewerView : NSView
@property(nonatomic) App* app;
@property(nonatomic, strong) NSTimer* timer;
@property(nonatomic) double lastTick;
@property(nonatomic) int frames;
@end

@implementation ViewerView
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)wantsUpdateLayer { return YES; }
- (CALayer*)makeBackingLayer {
    CAMetalLayer* l = [CAMetalLayer layer];
    l.device = self.app->renderer.device();
    l.pixelFormat = MTLPixelFormatBGRA8Unorm;
    l.framebufferOnly = YES;
    return l;
}
- (void)updateTitle {
    App& a = *self.app;
    const auto& list = a.anims.anims();
    NSString* an = a.animIndex >= 0 ? @(list[a.animIndex].anim->name.c_str()) : @"<bind pose>";
    self.window.title = [NSString stringWithFormat:@"caviewer - %s - [%d/%zu] %@  t=%.2fs x%.2f%@",
                                                   util::basename(a.opt.modelPath).c_str(), a.animIndex,
                                                   list.size(), an, a.time, a.speed, a.paused ? @" (paused)" : @""];
}
- (void)tick {
    App& a = *self.app;
    double now = CACurrentMediaTime();
    double dt = self.lastTick > 0 ? now - self.lastTick : 0;
    self.lastTick = now;
    if (!a.paused) a.time += (float)dt * a.speed;
    CAMetalLayer* layer = (CAMetalLayer*)self.layer;
    CGFloat scale = self.window.backingScaleFactor;
    CGSize sz = CGSizeMake(self.bounds.size.width * scale, self.bounds.size.height * scale);
    if (sz.width < 1 || sz.height < 1) return;
    if (!CGSizeEqualToSize(layer.drawableSize, sz)) layer.drawableSize = sz;
    a.renderer.beginFrame();
    poseAll(a, a.time);
    uploadPoses(a);
    a.renderer.setCamera(makeCamera(a, (int)sz.width, (int)sz.height));
    a.renderer.drawToLayer(layer);
    [self updateTitle];
    if (++self.frames == a.opt.exitAfter) {
        printf("window mode: rendered %d frames (%dx%d drawable), last title: %s\n", self.frames, (int)sz.width,
               (int)sz.height, self.window.title.UTF8String);
        [NSApp terminate:nil];
    }
}
- (void)switchAnim:(int)delta {
    App& a = *self.app;
    int n = (int)a.anims.anims().size();
    if (n == 0) return;
    a.animIndex = ((a.animIndex + delta) % n + n) % n;
    a.time = 0;
}
- (void)keyDown:(NSEvent*)e {
    App& a = *self.app;
    NSString* ch = e.charactersIgnoringModifiers;
    unichar c = ch.length ? [ch characterAtIndex:0] : 0;
    switch (c) {
        case ' ':
        case NSRightArrowFunctionKey: [self switchAnim:+1]; break;
        case NSLeftArrowFunctionKey: [self switchAnim:-1]; break;
        case NSUpArrowFunctionKey: a.speed *= 1.25f; break;
        case NSDownArrowFunctionKey: a.speed /= 1.25f; break;
        case 'p': case 'P': a.paused = !a.paused; break;
        case '.': a.time += 1.0f / 30.0f; break;
        case ',': a.time = std::max(0.0f, a.time - 1.0f / 30.0f); break;
        case 't': case 'T': {
            auto& s = a.renderer.options().shade;
            s = (ShadeMode)(((int)s + 1) % 4);
            break;
        }
        case 'w': case 'W': a.renderer.options().wireframe = !a.renderer.options().wireframe; break;
        case 'c': case 'C': a.renderer.options().cull = (a.renderer.options().cull + 1) % 3; break;
        case 'r': case 'R': a.yaw = a.opt.yaw; a.pitch = a.opt.pitch; a.dist = a.opt.dist; break;
        case 27: [NSApp terminate:nil]; break;
        default: [super keyDown:e];
    }
}
- (void)mouseDragged:(NSEvent*)e {
    App& a = *self.app;
    a.yaw -= (float)e.deltaX * 0.4f;
    a.pitch = std::max(-89.0f, std::min(89.0f, a.pitch + (float)e.deltaY * 0.4f));
}
- (void)scrollWheel:(NSEvent*)e {
    App& a = *self.app;
    if (a.dist <= 0) a.dist = a.radius / std::sin(a.opt.fov * (float)M_PI / 360.0f) * 0.8f;
    a.dist *= std::pow(1.01f, -(float)e.scrollingDeltaY);
}
@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end
@implementation AppDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)s { return YES; }
@end

static int runWindow(App& app) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        AppDelegate* del = [AppDelegate new];
        NSApp.delegate = del;
        NSRect r = NSMakeRect(100, 100, app.opt.width, app.opt.height);
        NSWindow* win = [[NSWindow alloc]
            initWithContentRect:r
                      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable |
                                NSWindowStyleMaskMiniaturizable
                        backing:NSBackingStoreBuffered
                          defer:NO];
        ViewerView* v = [[ViewerView alloc] initWithFrame:r];
        v.app = &app;
        v.wantsLayer = YES;
        win.contentView = v;
        [win makeFirstResponder:v];
        [win makeKeyAndOrderFront:nil];
        v.timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60.0
                                                   target:v
                                                 selector:@selector(tick)
                                                 userInfo:nil
                                                  repeats:YES];
        [[NSRunLoop currentRunLoop] addTimer:v.timer forMode:NSRunLoopCommonModes];
        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];
    }
    return 0;
}

// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    @autoreleasepool {
        App app;
        if (!parseArgs(argc, argv, app.opt)) {
            usage();
            return 2;
        }
        Options& o = app.opt;
        if (!o.dtxIn.empty()) {
            dtx::Image img;
            std::string err;
            if (!dtx::load(o.dtxIn, img, &err)) {
                fprintf(stderr, "dtx: %s\n", err.c_str());
                return 1;
            }
            std::vector<uint8_t> rgba;
            if (!dtx::decodeRGBA(img, 0, rgba)) {
                fprintf(stderr, "dtx: cannot decode %s\n", dtx::bppName(img.bpp));
                return 1;
            }
            printf("%s: %ux%u %s, %zu mips, flags 0x%x, group %u\n", o.dtxIn.c_str(), img.width, img.height,
                   dtx::bppName(img.bpp), img.mips.size(), img.flags, img.textureGroup);
            // DXT5 alpha is mostly a specular/env mask in CA skins: write RGB opaque.
            for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
            return writePNG(o.dtxOut, (int)img.width, (int)img.height, rgba) ? 0 : 1;
        }
        app.gameRoot = o.gameRoot.empty() ? detectGameRoot(o.modelPath) : o.gameRoot;
        if (!app.gameRoot.empty()) app.resolver = std::make_unique<attr::Resolver>(app.gameRoot);

        std::vector<std::string> paths{o.modelPath};
        paths.insert(paths.end(), o.attach.begin(), o.attach.end());
        for (auto& p : paths) {
            std::string err;
            LoadedModel lm;
            lm.model = ltb::load(p, true, &err);
            if (!lm.model) {
                fprintf(stderr, "%s: %s\n", p.c_str(), err.c_str());
                return 1;
            }
            lm.rel = app.gameRoot.empty() ? "" : relToRoot(app.gameRoot, p);
            app.models.push_back(std::move(lm));
        }
        std::vector<std::string> log;
        app.anims.build(*app.models[0].model, app.gameRoot, o.children, &log);
        for (auto& l : log) fprintf(stderr, "%s\n", l.c_str());

        std::string err;
        if (!app.renderer.init(&err)) {
            fprintf(stderr, "metal: %s\n", err.c_str());
            return 1;
        }
        RenderOptions& ro = app.renderer.options();
        ro.shade = o.shade;
        ro.cull = o.cull;
        ro.alphaTest = o.alphaTest;
        ro.wireframe = o.wire;
        for (size_t i = 0; i < app.models.size(); i++) {
            app.models[i].gpu = app.renderer.addModel(app.models[i].model.get(), o.lod);
            assignTextures(app, (int)i);
        }
        if (app.resolver)
            for (auto& l : app.resolver->log) fprintf(stderr, "attr: %s\n", l.c_str());

        if (o.list) {
            listModel(app);
            return 0;
        }

        if (o.animName == "none") app.animIndex = -1;
        else if (!o.animName.empty()) {
            app.animIndex = app.anims.find(o.animName);
            if (app.animIndex < 0) {
                fprintf(stderr, "animation '%s' not found (use --list)\n", o.animName.c_str());
                return 1;
            }
        } else app.animIndex = app.anims.anims().empty() ? -1 : 0;

        // frame the camera on the pose at t=0 so different --time values share a camera
        poseAll(app, 0.0f);
        computeBounds(app);
        if (o.targetSet) app.center = o.target;
        app.yaw = o.yaw;
        app.pitch = o.pitch;
        app.dist = o.dist;
        app.time = o.time;

        if (o.verbose || !o.png.empty()) {
            for (size_t mi = 0; mi < app.models.size(); mi++)
                for (size_t pi = 0; pi < app.models[mi].model->pieces.size(); pi++)
                    printf("%s/%s: %s\n", util::basename(app.models[mi].model->path).c_str(),
                           app.models[mi].model->pieces[pi].name.c_str(), app.models[mi].pieceTexInfo[pi].c_str());
        }

        if (!o.png.empty()) {
            poseAll(app, o.time);
            uploadPoses(app);
            app.renderer.setCamera(makeCamera(app, o.width, o.height));
            std::vector<uint8_t> px;
            if (!app.renderer.renderOffscreen(o.width, o.height, px, &err)) {
                fprintf(stderr, "render: %s\n", err.c_str());
                return 1;
            }
            if (!writePNG(o.png, o.width, o.height, px)) {
                fprintf(stderr, "cannot write %s\n", o.png.c_str());
                return 1;
            }
            const auto& list = app.anims.anims();
            anim::KeyRef k = app.animIndex >= 0 ? anim::findKeys(*list[app.animIndex].anim, o.time, o.loop) : anim::KeyRef();
            printf("wrote %s (%dx%d) on %s: anim %s t=%.3fs keys %d->%d %.2f, center (%.1f %.1f %.1f) radius %.1f\n",
                   o.png.c_str(), o.width, o.height, app.renderer.deviceName(),
                   app.animIndex >= 0 ? list[app.animIndex].anim->name.c_str() : "<bind>", o.time, k.prev, k.cur,
                   k.percent, app.center.x, app.center.y, app.center.z, app.radius);
            return 0;
        }
        return runWindow(app);
    }
}
