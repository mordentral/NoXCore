// The mist in the exits (view3d_mist.hpp): its pipeline, which exits a map has, and what colour each one's is.
#include "view3d_mist.hpp"

#include "gpu_shader_code.hpp"
#include "view3d.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace noxsdl {

namespace {

constexpr float kDrawDistance = 760; // (view3d.cpp's)
constexpr float kFogStart = 340;
constexpr float kNear = 2, kFar = 4000;

// The ways in that a building's model has, by the floor it stands for: on the model, how far across from its middle, where
// the mist begins and ends (south of its middle: more), and how high it is there.
struct Gate {
    std::string_view floor;
    float left, right, mouth, end, high;
};
constexpr std::array<Gate, 2> kGates{{{"DunMirFacade", -142, 142, 6, -92, 230}, {"GalavaGateFacade", -60, 40, -112, -236, 180}}};
constexpr float kToGate = 190; // units: what takes one away is no further from its mouth

} // namespace

std::unique_ptr<MistPass> MistPass::create(DepthPass& pass)
{
    if (!pass.depthReadable()) {
        return nullptr;
    }
    std::unique_ptr<MistPass> out(new MistPass);
    SDL_GPUDevice* const device = out->device_ = pass.device();
    SDL_GPUShader* const vertex = shadowShader(device, ShaderId::view3d_mist_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader* const fragment = shadowShader(device, ShaderId::view3d_mist, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (vertex && fragment) {
        // (Its colour is there by its own share already.)
        SDL_GPUColorTargetDescription target{};
        target.format = pass.colourFormat();
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_color_blendfactor = target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        const SDL_GPUColorTargetDescription both[2] = {target, target};
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = both;
        info.target_info.num_color_targets = 2;
        out->pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &info);
        SDL_GPUSamplerCreateInfo sampler{};
        sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        out->nearest_ = SDL_CreateGPUSampler(device, &sampler);
    }
    for (SDL_GPUShader* s : {vertex, fragment}) {
        if (s) {
            SDL_ReleaseGPUShader(device, s);
        }
    }
    if (!out->pipeline_ || !out->nearest_) {
        SDL_Log("view3d: no mist: %s", SDL_GetError());
        return nullptr;
    }
    return out;
}

MistPass::~MistPass()
{
    if (pipeline_) {
        SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_);
    }
    if (nearest_) {
        SDL_ReleaseGPUSampler(device_, nearest_);
    }
}

void MistPass::begin(const ModelStore::View& view, SDL_FColor fog, double seconds, float share)
{
    view_ = view;
    fog_ = fog;
    seconds_ = static_cast<float>(std::fmod(seconds, 7200.0));
    share_ = share;
    mists_.clear();
}

void MistPass::add(const exits::Exit& exit, const std::array<float, 3>& colour)
{
    mists_.push_back({exit, colour});
}

void MistPass::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTexture* depth) const
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline_);
    const SDL_GPUTextureSamplerBinding world{depth, nearest_};
    SDL_BindGPUFragmentSamplers(pass, 0, &world, 1);
    for (const auto& [e, colour] : mists_) {
        const float corners[20] = {view_.eyeX, view_.eyeY,  view_.eyeZ, view_.across, view_.cos,   view_.sin,  view_.yDepth, view_.yUp, e.x, e.y,
                                   e.outX,     e.outY,      e.before,   e.after,      e.deep,      e.high,     view_.zDepth, view_.zNear, 0, 0};
        SDL_PushGPUVertexUniformData(cmd, 0, corners, sizeof(corners));
        const float dx = view_.eyeX - e.x, dy = view_.eyeY - e.y;
        const float look[24] = {view_.zDepth, view_.zNear, seconds_, share_,
                                -dx * e.outY + dy * e.outX, dx * e.outX + dy * e.outY, view_.eyeZ, exits::kThick,
                                e.before, e.after, e.deep, e.high,
                                colour[0], colour[1], colour[2], static_cast<float>((e.openBefore ? 1 : 0) + (e.openAfter ? 2 : 0)),
                                fog_.r, fog_.g, fog_.b, view_.fogEnd,
                                view_.fogLength, std::fmod(e.x * 1.7f + e.y, 512.0f), 0, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, look, sizeof(look));
        SDL_DrawGPUPrimitives(pass, 36, 1, 0, 0);
    }
}

// An exit through an arch that stands free in its room: the arch's opening, not all of the room behind it. (An arch is
// two things, its far post and its near one.)
void View3D::intoArch(const Frame& f, exits::Exit& e)
{
    constexpr float kReach = 90, kPosts = 80, kPast = 6; // (units: from the exit's mouth; between the posts; the mist past them)
    constexpr float kBefore = 16, kDeep = 30;             // (how far before the arch's middle it begins, and its depth: a wall is right behind)
    for (const MapView::Object& a : f.view.objects_) {
        if (!a.art || !a.art->name.ends_with("ArchFront") || std::hypot(a.x - e.x, a.y - e.y) > kReach) {
            continue;
        }
        for (const MapView::Object& b : f.view.objects_) {
            const float apart = std::hypot(a.x - b.x, a.y - b.y);
            if (!b.art || !b.art->name.ends_with("ArchBack") || apart > kPosts) {
                continue;
            }
            e.x = (a.x + b.x) / 2 - e.outX * kBefore;
            e.y = (a.y + b.y) / 2 - e.outY * kBefore;
            e.deep = kDeep;
            e.before = e.after = apart / 2 + kPast;
            e.openBefore = e.openAfter = false;
            return;
        }
    }
}

// The map's exits, worked out once (again as its buildings' models are there).
void View3D::findExits(const Frame& f)
{
    const std::pair<std::uint64_t, std::size_t> map{f.view.serial(), placed_.size()};
    if (exitsOf_ == map) {
        return;
    }
    exitsOf_ = map;
    exits_.clear();
    mistColours_.clear();
    std::vector<exits::Place> places;
    for (const auto& way : f.view.waysOut_) {
        places.push_back({way.x, way.y, way.within});
    }
    if (places.empty()) {
        return;
    }
    // (Stairs show where they lead.)
    std::erase_if(places, [&](const exits::Place& p) {
        return std::ranges::any_of(f.view.objects_, [&](const MapView::Object& o) {
            return o.art && std::hypot(o.x - p.x, o.y - p.y) < 70 && o.art->name.find("Stairs") != std::string::npos;
        });
    });
    // A building's gate: where its model has it, whatever the map's floor there.
    for (const AssetPack::Placement* p : placed_) {
        for (const Gate& g : kGates) {
            if (!p->facade || p->tiles.empty() || p->tiles.front().name != g.floor) {
                continue;
            }
            const auto m = ModelStore::Matrix::stood(p->x, p->y, 0, p->yaw).m; // (its south, the third column, on the map)
            const float middle = (g.left + g.right) / 2;
            exits::Exit e;
            e.x = m[3] + m[0] * middle + m[2] * g.mouth;
            e.y = m[7] + m[4] * middle + m[6] * g.mouth;
            e.outX = -m[2];
            e.outY = -m[6];
            e.before = e.after = (g.right - g.left) / 2;
            e.deep = g.mouth - g.end;
            e.high = g.high;
            if (std::erase_if(places, [&](const exits::Place& q) { return std::hypot(q.x - e.x, q.y - e.y) < kToGate; }) > 0) {
                exits_.push_back(e);
            }
        }
    }
    if (!places.empty()) {
        exits::Grid grid = exits::emptyGrid();
        for (const auto& t : f.view.tiles_) {
            exits::putFloor(grid, t.x + 23, t.y + 23);
        }
        for (const nox::map::Wall& w : f.view.mapWalls_) {
            if (!f.view.doorWalls_.test(MapView::wallKey(w.x, w.y))) {
                exits::putWall(grid, w.x, w.y);
            }
        }
        std::vector<exits::Dark> darks;
        for (const auto& l : f.view.lights()) {
            if (l.light.anti) {
                darks.push_back({l.light.x, l.light.y});
            }
        }
        for (const exits::Exit& e : exits::find(places, darks, grid)) {
            exits_.push_back(e);
            intoArch(f, exits_.back());
        }
    }
    if (SDL_getenv("NOXSDL_VIEW3D_DEBUG")) {
        for (const exits::Exit& e : exits_) {
            SDL_Log("view3d: an exit at %.0f %.0f, out %.2f %.2f, across %.0f%s %.0f%s, deep %.0f, high %.0f", e.x, e.y, e.outX, e.outY, e.before,
                    e.openBefore ? " open" : "", e.after, e.openAfter ? " open" : "", e.deep, e.high);
        }
    }
}

// This frame's mist: the exits in view, each in the colour of the light before it.
void View3D::addMist(const Frame& f)
{
    if (!mistTried_) {
        mistTried_ = true;
        mist_ = MistPass::create(*depth_);
    }
    depth_->setMist(mist_.get());
    if (!mist_) {
        return;
    }
    findExits(f);
    ModelStore::View view;
    view.eyeX = camX_;
    view.eyeY = camY_;
    view.eyeZ = eyeZ_;
    view.cos = cos_;
    view.sin = sin_;
    view.across = focal_ / (static_cast<float>(viewW_) / 2);
    view.yDepth = 1 - 2 * horizon_ / static_cast<float>(viewH_);
    view.yUp = 2 * focal_ / static_cast<float>(viewH_);
    const float away = std::max(kFar, top_ + 2000), nearest = std::max(kNear, top_ - 2000); // (drawDepth's)
    view.zDepth = away / (away - nearest);
    view.zNear = -nearest * away / (away - nearest);
    view.fogEnd = kDrawDistance + clearer() + top_;
    view.fogLength = kDrawDistance - kFogStart;
    mist_->begin(view, skyHorizon_, f.time / 30, fromGround());
    if (fromGround() <= 0) {
        return;
    }
    mistColours_.resize(exits_.size());
    for (std::size_t i = 0; i < exits_.size(); ++i) {
        const exits::Exit& e = exits_[i];
        const float wide = e.before + e.after, middle = (e.after - e.before) / 2;
        const float x = e.x - e.outY * middle + e.outX * e.deep / 2, y = e.y + e.outX * middle + e.outY * e.deep / 2;
        const float reach = std::hypot(wide, e.deep) / 2;
        if (std::hypot(x - eyeX_, y - eyeY_) > kDrawDistance + reach || !inSight(x, y, reach)) {
            continue;
        }
        // The light where one stands before it, and of the place.
        std::array<float, 3> near{};
        if (f.light) {
            for (const float side : {-0.3f, 0.0f, 0.3f}) {
                const float across = middle + side * std::min(wide, 160.0f);
                const Rgb l = f.light->sample(e.x - e.outY * across - e.outX * 40, e.y + e.outX * across - e.outY * 40);
                for (std::size_t c = 0; c < 3; ++c) {
                    near[c] += static_cast<float>(l[c]) / (3 * 255.0f);
                }
            }
        } else {
            near = {1, 1, 1};
        }
        const std::array<float, 3> now = exits::mistColour(near, {skyHorizon_.r, skyHorizon_.g, skyHorizon_.b});
        // (Eased: a torch's flicker isn't the mist's.)
        auto& kept = mistColours_[i];
        const float by = kept[0] <= 0 || sideEye_ ? 1.0f : 1 - std::exp(-frameDt_ * 2.5f);
        std::array<float, 3> colour{};
        for (std::size_t c = 0; c < 3; ++c) {
            colour[c] = kept[c] + (now[c] - kept[c]) * by;
        }
        if (!sideEye_) {
            kept = colour;
        }
        mist_->add(e, colour);
    }
}

} // namespace noxsdl
