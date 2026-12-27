// The 3D view's model pack (view3d_models.hpp).
#include "view3d_models.hpp"

#include "noxcore/io/file.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace noxsdl {

namespace {

constexpr char kMagic[8] = {'N', 'X', 'M', 'O', 'D', 'E', 'L', 'S'};
constexpr std::uint32_t kVersion = 1;

// Reads the pack's little-endian fields in order; any read past the end marks it bad.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}
    bool ok() const { return ok_; }
    bool bytes(void* out, std::size_t n)
    {
        if (!ok_ || n > data_.size() - at_) {
            ok_ = false;
            return false;
        }
        std::memcpy(out, data_.data() + at_, n);
        at_ += n;
        return true;
    }
    template <typename T>
    T get()
    {
        T v{};
        bytes(&v, sizeof(T));
        return v;
    }
    std::string str()
    {
        const auto n = get<std::uint16_t>();
        std::string s(n, '\0');
        bytes(s.data(), n);
        return s;
    }
    /// A count that must fit in what's left at `each` bytes apiece (a bad count isn't allocated).
    std::uint32_t count(std::size_t each)
    {
        const auto n = get<std::uint32_t>();
        if (ok_ && each > 0 && n > (data_.size() - at_) / each) {
            ok_ = false;
            return 0;
        }
        return ok_ ? n : 0;
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

} // namespace

std::unique_ptr<ModelPack> ModelPack::open(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return nullptr;
    }
    const std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    Reader r(data);
    char magic[8]{};
    r.bytes(magic, sizeof(magic));
    const auto version = r.get<std::uint32_t>();
    if (!r.ok() || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0 || version != kVersion) {
        SDL_Log("view3d: %s isn't a model pack this build reads (version %u)", nox::pathUtf8(path).c_str(), version);
        return nullptr;
    }
    std::unique_ptr<ModelPack> pack(new ModelPack);
    pack->built_ = r.str();
    const auto textures = r.get<std::uint32_t>();
    const auto meshes = r.get<std::uint32_t>();
    const auto entries = r.get<std::uint32_t>();
    const auto placements = r.get<std::uint32_t>();
    if (!r.ok() || textures > 65536 || meshes > 65536) {
        SDL_Log("view3d: %s: a bad model pack header", nox::pathUtf8(path).c_str());
        return nullptr;
    }
    pack->pngs_.resize(textures);
    for (auto& png : pack->pngs_) {
        png.resize(r.count(1));
        r.bytes(png.data(), png.size());
    }
    pack->textures_.assign(textures, nullptr);
    pack->failed_.assign(textures, false);
    pack->meshes_.resize(meshes);
    for (Mesh& m : pack->meshes_) {
        r.bytes(m.lo, sizeof(m.lo));
        r.bytes(m.hi, sizeof(m.hi));
        m.parts.resize(r.count(9));
        for (Part& p : m.parts) {
            p.texture = r.get<std::uint32_t>();
            p.linear = (r.get<std::uint8_t>() & 1) != 0;
            p.vertices.resize(r.count(sizeof(Vertex)));
            r.bytes(p.vertices.data(), p.vertices.size() * sizeof(Vertex));
            p.indices.resize(r.count(4));
            r.bytes(p.indices.data(), p.indices.size() * 4);
            // (A bad texture or index would draw nothing, or out of bounds: the pack refused.)
            if (p.texture >= textures || p.indices.size() % 3 != 0 ||
                std::ranges::any_of(p.indices, [&](std::uint32_t i) { return i >= p.vertices.size(); })) {
                SDL_Log("view3d: %s: a bad model", nox::pathUtf8(path).c_str());
                return nullptr;
            }
        }
        m.fires.resize(r.count(sizeof(Fire)));
        r.bytes(m.fires.data(), m.fires.size() * sizeof(Fire));
    }
    for (std::uint32_t i = 0; i < entries && r.ok(); ++i) {
        std::string name = r.str();
        const auto mesh = r.get<std::uint32_t>();
        Entry e;
        e.yaw = r.get<float>();
        e.mountZ = r.get<float>();
        if (mesh < meshes) {
            e.mesh = &pack->meshes_[mesh];
            pack->entries_.emplace(std::move(name), e);
        }
    }
    for (std::uint32_t i = 0; i < placements && r.ok(); ++i) {
        Placement p;
        const auto mesh = r.get<std::uint32_t>();
        p.x = r.get<float>();
        p.y = r.get<float>();
        p.yaw = r.get<float>();
        p.pieces.resize(r.count(10));
        for (auto& piece : p.pieces) {
            piece.name = r.str();
            piece.x = r.get<float>();
            piece.y = r.get<float>();
        }
        if (mesh < meshes && !p.pieces.empty()) {
            p.mesh = &pack->meshes_[mesh];
            pack->placements_.push_back(std::move(p));
        }
    }
    if (!r.ok()) {
        SDL_Log("view3d: %s: the model pack is cut short", nox::pathUtf8(path).c_str());
        return nullptr;
    }
    SDL_Log("view3d: model pack %s (built %s): %zu things, %zu models, %zu placements", nox::pathUtf8(path).c_str(),
            pack->built_.c_str(), pack->entries_.size(), pack->meshes_.size(), pack->placements_.size());
    return pack;
}

ModelPack::~ModelPack()
{
    releaseTextures();
}

const ModelPack::Entry* ModelPack::find(const std::string& name) const
{
    const auto it = entries_.find(name);
    return it != entries_.end() ? &it->second : nullptr;
}

bool ModelPack::linear(std::uint32_t index) const
{
    for (const Mesh& m : meshes_) {
        for (const Part& p : m.parts) {
            if (p.texture == index) {
                return p.linear;
            }
        }
    }
    return true;
}

SDL_Texture* ModelPack::texture(SDL_Renderer* renderer, std::uint32_t index)
{
    if (index >= textures_.size() || failed_[index]) {
        return nullptr;
    }
    if (!textures_[index]) {
        const auto& png = pngs_[index];
        // (As RGBA: an RGB atlas's texture has no alpha to pass the depth pass's cut-off.)
        SDL_Surface* loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
        SDL_Surface* s = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
        textures_[index] = s ? SDL_CreateTextureFromSurface(renderer, s) : nullptr;
        if (s) {
            SDL_DestroySurface(s);
        }
        if (loaded) {
            SDL_DestroySurface(loaded);
        }
        if (!textures_[index]) {
            failed_[index] = true;
            SDL_Log("view3d: model texture %u: %s", index, SDL_GetError());
        }
    }
    return textures_[index];
}

void ModelPack::releaseTextures()
{
    for (auto& t : textures_) {
        if (t) {
            SDL_DestroyTexture(t);
            t = nullptr;
        }
    }
}

} // namespace noxsdl
