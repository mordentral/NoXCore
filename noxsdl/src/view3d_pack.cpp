// The 3D view's asset pack (view3d_pack.hpp): its index, and its data unpacked on request.
#include "view3d_pack.hpp"

#include "noxcore/io/file.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <zstd.h>

namespace noxsdl {

namespace {

constexpr char kMagic[8] = {'N', 'X', 'M', 'O', 'D', 'E', 'L', 'S'};
constexpr std::size_t kHeader = 28;
constexpr std::uint32_t kMostIndex = 256u << 20; // (an index is well under a megabyte; a bad size isn't allocated)
constexpr std::uint32_t kMostBlob = 512u << 20;
constexpr std::uint32_t kMostSide = 16384;

// Reads little-endian fields in order; any read past the end marks it bad.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}
    bool ok() const { return ok_; }
    std::size_t left() const { return data_.size() - at_; }
    bool done() const { return !ok_ || at_ == data_.size(); }
    void fail() { ok_ = false; }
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
    std::span<const std::uint8_t> take(std::size_t n)
    {
        if (!ok_ || n > data_.size() - at_) {
            ok_ = false;
            return {};
        }
        at_ += n;
        return data_.subspan(at_ - n, n);
    }
    template <typename T>
    T get()
    {
        T v{};
        bytes(&v, sizeof(T));
        return v;
    }
    float real()
    {
        const auto v = get<float>();
        if (!std::isfinite(v)) {
            ok_ = false;
        }
        return v;
    }
    std::string str()
    {
        std::string s;
        const auto part = take(get<std::uint16_t>());
        s.assign(reinterpret_cast<const char*>(part.data()), part.size());
        return s;
    }
    /// A count of things of at least `each` bytes: one that can't fit in what's left is bad.
    template <typename T>
    std::size_t count(std::size_t each)
    {
        const std::size_t n = get<T>();
        if (!ok_ || n > (data_.size() - at_) / each) {
            ok_ = false;
            return 0;
        }
        return n;
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

std::uint32_t levelBytes(AssetPack::Format format, std::uint32_t w, std::uint32_t h)
{
    if (const std::uint32_t block = AssetPack::blockBytes(format)) {
        return (w + 3) / 4 * ((h + 3) / 4) * block;
    }
    return w * h * (format == AssetPack::Format::R8 ? 1 : 4);
}

std::vector<SDL_FPoint> points(Reader& r)
{
    std::vector<SDL_FPoint> out(r.count<std::uint16_t>(8));
    for (SDL_FPoint& p : out) {
        p.x = r.real();
        p.y = r.real();
    }
    return out;
}

std::vector<AssetPack::Placement::Piece> pieces(Reader& r)
{
    std::vector<AssetPack::Placement::Piece> out(r.count<std::uint16_t>(10));
    for (auto& p : out) {
        p.name = r.str();
        p.x = r.real();
        p.y = r.real();
    }
    return out;
}

} // namespace

const AssetPack::Variant* AssetPack::Thing::find(Picture picture, std::uint8_t group, std::int16_t frame) const
{
    const Variant* ofGroup = nullptr;
    const Variant* any = nullptr;
    for (const Variant& v : variants) {
        if (v.picture == Picture::Any) {
            any = any ? any : &v;
        } else if (v.picture == picture && v.group == group) {
            if (v.frame == frame) {
                return &v;
            }
            if (v.frame < 0) {
                ofGroup = &v;
            }
        }
    }
    return ofGroup ? ofGroup : any;
}

std::unique_ptr<AssetPack> AssetPack::open(const std::filesystem::path& path)
{
    std::unique_ptr<AssetPack> pack(new AssetPack);
    const std::string name = nox::pathUtf8(path);
    pack->file_.open(path, std::ios::binary);
    if (!pack->file_) {
        return nullptr;
    }
    pack->file_.seekg(0, std::ios::end);
    pack->fileBytes_ = static_cast<std::uint64_t>(pack->file_.tellg());
    pack->file_.seekg(0);
    std::uint8_t header[kHeader]{};
    pack->file_.read(reinterpret_cast<char*>(header), sizeof(header));
    if (pack->file_.gcount() < 12 || std::memcmp(header, kMagic, sizeof(kMagic)) != 0) {
        SDL_Log("view3d: %s isn't a model pack", name.c_str());
        return nullptr;
    }
    std::uint32_t version = 0;
    std::memcpy(&version, header + 8, 4);
    if (version == 1) {
        pack->file_.close();
        auto first = ModelPack::open(path);
        return first && pack->fromFirst(std::move(first)) ? std::move(pack) : nullptr;
    }
    if (version != 2 || pack->file_.gcount() < static_cast<std::streamsize>(kHeader)) {
        SDL_Log("view3d: %s isn't a model pack this build reads (version %u)", name.c_str(), version);
        return nullptr;
    }
    std::uint64_t offset = 0;
    std::uint32_t stored = 0, raw = 0;
    std::memcpy(&offset, header + 12, 8);
    std::memcpy(&stored, header + 20, 4);
    std::memcpy(&raw, header + 24, 4);
    std::vector<std::uint8_t> index;
    bool ok = raw <= kMostIndex && offset <= pack->fileBytes_ && stored <= pack->fileBytes_ - offset;
    if (ok) {
        std::vector<std::uint8_t> in(stored);
        index.resize(raw);
        pack->file_.seekg(static_cast<std::streamoff>(offset));
        pack->file_.read(reinterpret_cast<char*>(in.data()), stored);
        ok = pack->file_.gcount() == static_cast<std::streamsize>(stored) &&
             ZSTD_decompress(index.data(), index.size(), in.data(), in.size()) == raw;
    }
    if (!ok || !pack->parse(index) || !pack->check()) {
        SDL_Log("view3d: %s: a damaged model pack", name.c_str());
        return nullptr;
    }
    SDL_Log("view3d: model pack %s (built %s): %zu things, %zu models, %zu textures, %zu placements", name.c_str(),
            pack->built_.c_str(), pack->things_.size(), pack->meshes_.size(), pack->textures_.size(), pack->placements_.size());
    return pack;
}

bool AssetPack::parse(std::span<const std::uint8_t> index)
{
    Reader all(index);
    while (all.ok() && !all.done()) {
        char tag[4]{};
        all.bytes(tag, 4);
        Reader r(all.take(all.get<std::uint32_t>()));
        const auto is = [&](const char* name) { return std::memcmp(tag, name, 4) == 0; };
        if (is("INFO")) {
            built_ = r.str();
        } else if (is("BLOB")) {
            blobs_.resize(r.count<std::uint32_t>(17));
            for (Blob& b : blobs_) {
                b.offset = r.get<std::uint64_t>();
                b.stored = r.get<std::uint32_t>();
                b.raw = r.get<std::uint32_t>();
                const auto codec = r.get<std::uint8_t>();
                b.codec = static_cast<Blob::Codec>(codec);
                if (codec > 1) {
                    r.fail();
                }
            }
        } else if (is("TEXS")) {
            textures_.resize(r.count<std::uint32_t>(12));
            for (Texture& t : textures_) {
                t.width = r.get<std::uint32_t>();
                t.height = r.get<std::uint32_t>();
                const auto format = r.get<std::uint8_t>();
                t.role = r.get<std::uint8_t>();
                t.levels = r.get<std::uint8_t>();
                t.groups.resize(r.get<std::uint8_t>());
                for (MipGroup& g : t.groups) {
                    g.blob = r.get<std::uint32_t>();
                    g.levels = r.get<std::uint8_t>();
                }
                t.format = static_cast<Format>(format);
                if (format != 0 && (format < 2 || format > 4)) {
                    r.fail();
                }
            }
        } else if (is("GEOM")) {
            geometries_.resize(r.count<std::uint32_t>(21));
            for (Geometry& g : geometries_) {
                g.vertices = r.get<std::uint32_t>();
                g.indices = r.get<std::uint32_t>();
                g.indexBytes = r.get<std::uint8_t>();
                g.vertexBlob = r.get<std::uint32_t>();
                g.indexBlob = r.get<std::uint32_t>();
                g.skinBlob = r.get<std::uint32_t>();
            }
        } else if (is("MESH")) {
            meshes_.resize(r.count<std::uint32_t>(36));
            submeshes_ = 0;
            for (Mesh& m : meshes_) {
                m.name = r.str();
                m.geometry = r.get<std::uint32_t>();
                for (float& v : m.lo) {
                    v = r.real();
                }
                for (float& v : m.hi) {
                    v = r.real();
                }
                m.nodes.resize(r.count<std::uint16_t>(16));
                for (Node& n : m.nodes) {
                    n.name = r.str();
                    n.parent = r.get<std::int16_t>();
                    for (float& v : n.origin) {
                        v = r.real();
                    }
                }
                m.submeshes.resize(r.count<std::uint16_t>(35));
                for (Submesh& s : m.submeshes) {
                    s.node = r.get<std::uint16_t>();
                    s.texture = r.get<std::uint32_t>();
                    s.flags = r.get<std::uint8_t>();
                    s.cutoff = r.real();
                    for (float& v : s.colour) {
                        v = r.real();
                    }
                    s.first = r.get<std::uint32_t>();
                    s.count = r.get<std::uint32_t>();
                    s.vertex = r.get<std::uint32_t>();
                }
                m.hole = points(r);
                m.firstSubmesh = submeshes_;
                submeshes_ += static_cast<std::uint32_t>(m.submeshes.size());
            }
        } else if (is("THNG")) {
            things_.resize(r.count<std::uint32_t>(5));
            for (Thing& t : things_) {
                t.name = r.str();
                t.flags = r.get<std::uint8_t>();
                t.wallLight = (t.flags & Hung) && (t.name.find("Torch") != std::string::npos || t.name.find("Sconse") != std::string::npos);
                t.barrel = t.name.find("Barrel") != std::string::npos && !t.name.starts_with("Large") && !t.name.starts_with("Piled") && t.name.find("Tools") == std::string::npos && t.name.find("Breaking") == std::string::npos;
                t.variants.resize(r.count<std::uint16_t>(37));
                for (Variant& v : t.variants) {
                    v.picture = static_cast<Picture>(r.get<std::uint8_t>());
                    v.group = r.get<std::uint8_t>();
                    v.frame = r.get<std::int16_t>();
                    v.mesh = r.get<std::uint32_t>();
                    v.farMesh = r.get<std::uint32_t>();
                    if (t.name.starts_with("Wall_")) {
                        v.farMesh = kNone; // (packs of before had cheap walls for far off, with holes)
                    }
                    v.yaw = r.real();
                    v.size = r.real();
                    v.mirror = r.get<std::uint8_t>() != 0;
                    v.dx = r.real();
                    v.dy = r.real();
                    v.up = r.real();
                    v.poses.resize(r.count<std::uint16_t>(30));
                    for (Pose& p : v.poses) {
                        p.node = r.get<std::uint16_t>();
                        for (float& q : p.q) {
                            q = r.real();
                        }
                        for (float& m : p.move) {
                            m = r.real();
                        }
                    }
                    v.fires.resize(r.count<std::uint16_t>(sizeof(Fire)));
                    for (Fire& f : v.fires) {
                        for (float* part : {&f.x, &f.y, &f.z, &f.width, &f.height}) {
                            *part = r.real();
                        }
                        f.own = r.get<std::uint32_t>();
                    }
                }
            }
        } else if (is("WALL")) {
            for (std::size_t n = r.count<std::uint32_t>(6); n > 0; --n) {
                std::string set = r.str();
                walls_[std::move(set)] = r.real();
            }
        } else if (is("PLAC")) {
            placements_.resize(r.count<std::uint32_t>(27));
            for (Placement& p : placements_) {
                p.mesh = r.get<std::uint32_t>();
                p.farMesh = r.get<std::uint32_t>();
                p.x = r.real();
                p.y = r.real();
                p.yaw = r.real();
                const auto flags = r.get<std::uint8_t>();
                p.facade = (flags & 1) != 0;
                p.floored = (flags & 2) != 0;
                p.pieces = pieces(r);
                p.tiles = pieces(r);
                p.hidden.resize(r.count<std::uint16_t>(2));
                for (auto& outline : p.hidden) {
                    outline = points(r);
                }
            }
        } else if (is("LIFT")) {
            for (std::size_t n = r.count<std::uint32_t>(20); n > 0; --n) {
                const auto of = r.get<std::uint32_t>();
                Placement::Stairs s;
                s.x = r.real();
                s.y = r.real();
                s.cell = r.real();
                s.across = r.get<std::uint16_t>();
                s.down = r.get<std::uint16_t>();
                if (of >= placements_.size() || s.cell < 1 || s.across < 2 || s.down < 2 || s.across * s.down * 6 > r.left()) {
                    r.fail();
                    break;
                }
                s.over.resize(s.across * s.down);
                for (auto& o : s.over) {
                    for (std::int16_t& v : o) {
                        v = r.get<std::int16_t>();
                    }
                }
                placements_[of].stairs = std::move(s);
            }
        } else if (is("GLOW")) {
            for (std::size_t n = r.count<std::uint32_t>(10); n > 0; --n) {
                const auto mesh = r.get<std::uint32_t>();
                const auto part = r.get<std::uint16_t>();
                const auto texture = r.get<std::uint32_t>();
                if (mesh >= meshes_.size() || part >= meshes_[mesh].submeshes.size()) {
                    r.fail();
                    break;
                }
                meshes_[mesh].submeshes[part].glow = texture;
            }
        } else if (is("SHIN")) {
            for (std::size_t n = r.count<std::uint32_t>(10); n > 0; --n) {
                const auto thing = r.get<std::uint32_t>();
                const auto variant = r.get<std::uint16_t>();
                const float strength = r.real();
                if (thing >= things_.size() || variant >= things_[thing].variants.size()) {
                    r.fail();
                    break;
                }
                things_[thing].variants[variant].shine = std::clamp(strength, 0.0f, 4.0f);
            }
        } else if (is("CUTS")) {
            for (std::size_t n = r.count<std::uint32_t>(10); n > 0; --n) {
                const int g = figure(r.str());
                const auto layer = r.get<std::uint16_t>(), under = r.get<std::uint16_t>();
                const auto blob = r.get<std::uint32_t>();
                if (g < 0 || blob >= blobs_.size() || std::max(layer, under) >= figures_[static_cast<std::size_t>(g)].layers.size()) {
                    r.fail();
                    break;
                }
                figures_[static_cast<std::size_t>(g)].layers[layer].cuts.push_back({under, blob});
            }
        } else if (is("VIEW")) {
            for (std::size_t n = r.count<std::uint32_t>(14); n > 0; --n) {
                const int g = figure(r.str());
                const float from = r.real(), size = r.real(), under = r.real();
                if (g < 0 || !(std::abs(under) <= 64) || !(from >= 30 && from <= 10000) || !(size >= 0.25f && size <= 4)) {
                    r.fail();
                    break;
                }
                figures_[static_cast<std::size_t>(g)].from = from;
                figures_[static_cast<std::size_t>(g)].size = size;
                figures_[static_cast<std::size_t>(g)].under = under;
            }
        } else if (is("LAVA")) {
            lava_.texture = r.get<std::uint32_t>();
            lava_.units = r.real();
            lava_.floors.resize(r.count<std::uint16_t>(2));
            for (std::string& name : lava_.floors) {
                name = r.str();
            }
            if (lava_.units < 1) {
                r.fail();
            }
        } else if (is("FIRE")) {
            for (std::size_t n = r.count<std::uint32_t>(20); n > 0; --n) {
                std::string name = r.str();
                Flame flame;
                flame.flags = r.get<std::uint8_t>();
                for (auto* colour : {&flame.core, &flame.body, &flame.tip}) {
                    for (std::uint8_t& c : *colour) {
                        c = r.get<std::uint8_t>();
                    }
                }
                flame.width = std::clamp(r.real(), 0.0f, 200.0f);
                flame.height = std::clamp(r.real(), 0.0f, 200.0f);
                flames_[std::move(name)] = flame;
            }
        } else if (is("FIGR")) {
            figures_.resize(r.count<std::uint32_t>(20));
            for (Figure& g : figures_) {
                const auto moves = r.get<std::uint32_t>();
                std::vector<std::uint8_t> raw;
                if (!read(moves, raw)) {
                    r.fail();
                    break;
                }
                g.samples.resize(raw.size() / sizeof(g.samples[0]));
                std::memcpy(g.samples.data(), raw.data(), g.samples.size() * sizeof(g.samples[0]));
                g.name = r.str();
                g.height = r.real();
                g.joints.resize(r.count<std::uint16_t>(52));
                for (Figure::Joint& j : g.joints) {
                    j.name = r.str();
                    j.parent = r.get<std::int16_t>();
                    for (float& v : j.inverse) {
                        v = r.real();
                    }
                }
                g.parts.resize(r.count<std::uint16_t>(2));
                for (std::string& p : g.parts) {
                    p = r.str();
                }
                g.clips.resize(r.count<std::uint16_t>(14));
                for (Figure::Clip& c : g.clips) {
                    c.name = r.str();
                    c.keys = r.get<std::uint16_t>();
                    const auto loop = r.get<std::uint8_t>(); // (2 and more: its own pace, a quarter of a second each past the first)
                    c.loop = loop != 0;
                    c.seconds = loop > 1 ? static_cast<float>(loop - 1) * 0.25f : 0.0f;
                    c.perKey = std::max<std::uint8_t>(r.get<std::uint8_t>(), 1);
                    c.layer = r.get<std::int16_t>();
                    c.samples = r.get<std::uint16_t>();
                    c.track = r.get<std::uint32_t>();
                }
                g.layers.resize(r.count<std::uint16_t>(40));
                for (Figure::Layer& l : g.layers) {
                    l.name = r.str();
                    l.mesh = r.get<std::uint32_t>();
                    const auto normals = r.get<std::uint32_t>(), zones = r.get<std::uint32_t>();
                    l.pull = r.real();
                    l.highlight = r.real();
                    l.power = r.real();
                    l.hides = r.get<std::uint64_t>();
                    const auto marks = r.get<std::uint8_t>();
                    if (marks & 2) {
                        for (float& t : l.tint) {
                            t = r.real();
                        }
                    }
                    if (marks & 4) {
                        l.clips = r.get<std::uint64_t>();
                    } else if (marks & 1) {
                        l.clips = 0; // (only where a clip names it)
                    }
                    l.covers.resize(r.count<std::uint16_t>(2));
                    for (std::uint16_t& c : l.covers) {
                        c = r.get<std::uint16_t>();
                    }
                    l.moves.resize(r.count<std::uint16_t>(9));
                    for (Figure::Move& m : l.moves) {
                        m.clip = r.get<std::uint16_t>();
                        const auto joints = r.take(r.get<std::uint8_t>());
                        m.joints.assign(joints.begin(), joints.end());
                        m.samples = r.get<std::uint16_t>();
                        m.track = r.get<std::uint32_t>();
                    }
                    const auto held = r.take(r.get<std::uint8_t>());
                    l.held.assign(held.begin(), held.end());
                    if (l.mesh >= meshes_.size() || normals >= textures_.size() || zones >= textures_.size()) {
                        r.fail();
                        break;
                    }
                    for (Submesh& s : meshes_[l.mesh].submeshes) {
                        s.normals = normals;
                        s.zones = zones;
                    }
                }
            }
        } else if (is("SPOT")) {
            for (std::size_t n = r.count<std::uint32_t>(24); n > 0; --n) {
                const auto of = r.get<std::uint32_t>();
                Placement::Spot s;
                for (float* v : {&s.x, &s.y, &s.east, &s.south, &s.up}) {
                    *v = r.real();
                }
                if (of >= placements_.size()) {
                    r.fail();
                    break;
                }
                placements_[of].spots.push_back(s);
            }
        }
        if (!r.ok()) {
            SDL_Log("view3d: the model pack's %.4s part can't be read", tag);
            return false;
        }
    }
    if (!all.ok()) {
        return false;
    }
    byName_.reserve(things_.size());
    for (std::uint32_t i = 0; i < things_.size(); ++i) {
        byName_.emplace(things_[i].name, i);
    }
    // The sizes the blobs unpack to, by what's in them.
    for (Texture& t : textures_) {
        for (MipGroup& g : t.groups) {
            g.bytes = g.blob < blobs_.size() ? blobs_[g.blob].raw : 0;
        }
    }
    for (Geometry& g : geometries_) {
        g.bytes = g.vertexBlob < blobs_.size() && g.indexBlob < blobs_.size() ? blobs_[g.vertexBlob].raw + blobs_[g.indexBlob].raw : 0;
    }
    return true;
}

bool AssetPack::check() const
{
    for (const Blob& b : blobs_) {
        if ((b.codec == Blob::Codec::Raw || b.codec == Blob::Codec::Zstd) &&
            (b.offset > fileBytes_ || b.stored > fileBytes_ - b.offset || b.raw > kMostBlob ||
             (b.codec == Blob::Codec::Raw && b.stored != b.raw))) {
            return false;
        }
    }
    for (const Texture& t : textures_) {
        if (t.width == 0 || t.height == 0 || t.width > kMostSide || t.height > kMostSide || t.groups.empty() ||
            (blockBytes(t.format) != 0 && (t.width % 4 != 0 || t.height % 4 != 0)) ||
            (t.role == Texture::kInTwo && (&t == &textures_.back() || (&t + 1)->role != Texture::kSecond))) {
            return false;
        }
        std::uint32_t w = t.width, h = t.height;
        unsigned levels = 0;
        for (const MipGroup& g : t.groups) {
            std::uint32_t bytes = 0;
            for (unsigned i = 0; i < g.levels; ++i, ++levels) {
                bytes += levelBytes(t.format, w, h);
                w = std::max(w / 2, 1u);
                h = std::max(h / 2, 1u);
            }
            if (g.blob >= blobs_.size() || blobs_[g.blob].raw != bytes || g.levels == 0) {
                return false;
            }
        }
        if (levels != t.levels || levels > 15) {
            return false;
        }
    }
    for (const Geometry& g : geometries_) {
        if (g.vertexBlob >= blobs_.size() || g.indexBlob >= blobs_.size() || (g.indexBytes != 2 && g.indexBytes != 4) ||
            blobs_[g.vertexBlob].raw != std::uint64_t{g.vertices} * g.stride() || (g.skinBlob != kNone && g.skinBlob != g.vertexBlob) ||
            blobs_[g.indexBlob].raw != std::uint64_t{g.indices} * g.indexBytes) {
            return false;
        }
    }
    for (const Mesh& m : meshes_) {
        if (m.geometry >= geometries_.size() || m.nodes.empty()) {
            return false;
        }
        const Geometry& g = geometries_[m.geometry];
        for (std::size_t i = 0; i < m.nodes.size(); ++i) {
            if (m.nodes[i].parent < -1 || m.nodes[i].parent >= static_cast<int>(i)) {
                return false; // (a parent comes before its own)
            }
        }
        for (const Submesh& s : m.submeshes) {
            if (s.node >= m.nodes.size() || (s.texture != kNone && s.texture >= textures_.size()) || s.first > g.indices ||
                s.count > g.indices - s.first || s.vertex > g.vertices || (s.glow != kNone && s.glow >= textures_.size())) {
                return false;
            }
        }
    }
    if (lava_.texture != kNone && lava_.texture >= textures_.size()) {
        return false;
    }
    for (const Figure& g : figures_) {
        const auto track = [&](std::size_t from, std::size_t samples, std::size_t joints) {
            return samples > 0 && from <= g.samples.size() && samples * joints <= g.samples.size() - from;
        };
        const std::size_t joints = g.joints.size();
        const auto fits = [&](const std::vector<std::uint8_t>& of) { return std::ranges::all_of(of, [&](std::uint8_t j) { return j < joints; }); };
        for (std::size_t i = 0; i < joints; ++i) {
            if (g.joints[i].parent < -1 || g.joints[i].parent >= static_cast<int>(i)) {
                return false;
            }
        }
        if (joints == 0 || joints > 128 || g.layers.empty() || g.parts.size() > 64 ||
            !std::ranges::all_of(g.clips, [&](const Figure::Clip& c) {
                return c.keys > 0 && c.layer < static_cast<int>(g.layers.size()) && track(c.track, c.samples, joints);
            }) ||
            !std::ranges::all_of(g.layers, [&](const Figure::Layer& l) {
                return geometries_[meshes_[l.mesh].geometry].skinBlob != kNone && fits(l.held) &&
                       std::ranges::all_of(l.covers, [&](std::uint16_t c) { return c < g.layers.size(); }) &&
                       std::ranges::all_of(l.moves, [&](const Figure::Move& m) {
                           return m.clip < g.clips.size() && fits(m.joints) && track(m.track, m.samples, m.joints.size());
                       });
            }) ||
            (!g.parts.empty() && meshes_[g.layers.front().mesh].submeshes.size() != g.parts.size())) {
            return false;
        }
    }
    const auto mesh = [&](std::uint32_t id, bool may) { return id < meshes_.size() || (may && id == kNone); };
    for (const Thing& t : things_) {
        for (const Variant& v : t.variants) {
            if (!mesh(v.mesh, false) || !mesh(v.farMesh, true) || v.picture > Picture::State || !(v.size > 0) ||
                std::ranges::any_of(v.poses, [&](const Pose& p) { return p.node >= meshes_[v.mesh].nodes.size(); })) {
                return false;
            }
        }
    }
    return std::ranges::all_of(placements_, [&](const Placement& p) { return mesh(p.mesh, false) && mesh(p.farMesh, true); });
}

bool AssetPack::read(std::uint32_t blob, std::vector<std::uint8_t>& out)
{
    if (blob >= blobs_.size()) {
        return false;
    }
    const Blob& b = blobs_[blob];
    if (b.codec == Blob::Codec::Memory) {
        out = memory_[static_cast<std::size_t>(b.offset)];
        return true;
    }
    if (b.codec == Blob::Codec::Png) {
        const auto png = first_->png(static_cast<std::uint32_t>(b.offset));
        SDL_Surface* loaded = SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true);
        SDL_Surface* s = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(loaded);
        const bool ok = s && static_cast<std::uint64_t>(s->w) * static_cast<std::uint64_t>(s->h) * 4 == b.raw;
        if (ok) {
            out.resize(b.raw);
            const std::size_t row = static_cast<std::size_t>(s->w) * 4;
            for (int y = 0; y < s->h; ++y) {
                std::memcpy(out.data() + static_cast<std::size_t>(y) * row,
                            static_cast<const std::uint8_t*>(s->pixels) + static_cast<std::ptrdiff_t>(y) * s->pitch, row);
            }
        }
        SDL_DestroySurface(s);
        return ok;
    }
    const std::scoped_lock lock(reading_);
    std::vector<std::uint8_t>& in = b.codec == Blob::Codec::Zstd ? packed_ : out;
    in.resize(b.stored);
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(b.offset));
    file_.read(reinterpret_cast<char*>(in.data()), b.stored);
    if (file_.gcount() != static_cast<std::streamsize>(b.stored)) {
        return false;
    }
    if (b.codec == Blob::Codec::Raw) {
        return true;
    }
    out.resize(b.raw);
    return ZSTD_decompress(out.data(), out.size(), in.data(), in.size()) == b.raw;
}

const AssetPack::Thing* AssetPack::find(std::string_view name) const
{
    const auto it = byName_.find(name);
    return it != byName_.end() ? &things_[it->second] : nullptr;
}

int AssetPack::figure(std::string_view thing) const
{
    const auto it = std::ranges::find(figures_, thing, &Figure::name);
    return it != figures_.end() ? static_cast<int>(it - figures_.begin()) : -1;
}

int AssetPack::Figure::clip(std::string_view named) const
{
    const auto it = std::ranges::find(clips, named, &Clip::name);
    return it != clips.end() ? static_cast<int>(it - clips.begin()) : -1;
}

const AssetPack::Flame* AssetPack::flame(std::string_view thing) const
{
    const auto it = flames_.find(std::string(thing));
    return it != flames_.end() ? &it->second : nullptr;
}

float AssetPack::wallHalf(std::string_view set) const
{
    const auto it = walls_.find(std::string(set));
    return it != walls_.end() ? it->second : 0;
}

bool AssetPack::fromFirst(std::unique_ptr<ModelPack> pack)
{
    built_ = pack->built();
    const auto memory = [&](std::vector<std::uint8_t> bytes) {
        blobs_.push_back({memory_.size(), 0, static_cast<std::uint32_t>(bytes.size()), Blob::Codec::Memory});
        memory_.push_back(std::move(bytes));
        return static_cast<std::uint32_t>(blobs_.size() - 1);
    };
    for (std::uint32_t i = 0; i < pack->textures(); ++i) {
        // (A PNG's size is in its first chunk; one that isn't a PNG stays a clear texel.)
        const auto png = pack->png(i);
        const auto big = [&](std::size_t at) {
            return std::uint32_t{png[at]} << 24 | std::uint32_t{png[at + 1]} << 16 | std::uint32_t{png[at + 2]} << 8 | png[at + 3];
        };
        Texture t;
        t.format = Format::Rgba8;
        t.levels = 1;
        t.nearest = !pack->linear(i);
        if (png.size() > 24 && std::memcmp(png.data() + 1, "PNG", 3) == 0 && big(16) > 0 && big(20) > 0 && big(16) <= kMostSide &&
            big(20) <= kMostSide) {
            t.width = big(16);
            t.height = big(20);
            blobs_.push_back({i, 0, t.width * t.height * 4, Blob::Codec::Png});
            t.groups.push_back({static_cast<std::uint32_t>(blobs_.size() - 1), 1, t.width * t.height * 4});
        } else {
            t.width = t.height = 1;
            t.groups.push_back({memory(std::vector<std::uint8_t>(4)), 1, 4});
        }
        textures_.push_back(std::move(t));
    }
    std::unordered_map<const ModelPack::Mesh*, std::uint32_t> numbers;
    for (const ModelPack::Mesh& from : pack->meshes()) {
        Geometry g;
        g.indexBytes = 4;
        Mesh m;
        std::copy(std::begin(from.lo), std::end(from.lo), m.lo);
        std::copy(std::begin(from.hi), std::end(from.hi), m.hi);
        m.nodes.emplace_back();
        std::vector<std::uint8_t> vertices, indices;
        for (const ModelPack::Part& p : from.parts) {
            Submesh s;
            s.texture = p.texture;
            s.flags = CutOut | TwoSided;
            s.first = g.indices;
            s.count = static_cast<std::uint32_t>(p.indices.size());
            s.vertex = g.vertices;
            m.submeshes.push_back(s);
            for (const ModelPack::Vertex& v : p.vertices) {
                Vertex out{v.x, v.y, v.z, {}, v.u, v.v};
                const float n[3] = {v.nx, v.ny, v.nz};
                for (std::size_t k = 0; k < 3; ++k) {
                    out.normal[k] = static_cast<std::int8_t>(std::lround(std::clamp(n[k], -1.0f, 1.0f) * 127));
                }
                const auto* b = reinterpret_cast<const std::uint8_t*>(&out);
                vertices.insert(vertices.end(), b, b + sizeof(out));
            }
            const auto* b = reinterpret_cast<const std::uint8_t*>(p.indices.data());
            indices.insert(indices.end(), b, b + p.indices.size() * 4);
            g.vertices += static_cast<std::uint32_t>(p.vertices.size());
            g.indices += s.count;
        }
        g.bytes = static_cast<std::uint32_t>(vertices.size() + indices.size());
        g.vertexBlob = memory(std::move(vertices));
        g.indexBlob = memory(std::move(indices));
        m.geometry = static_cast<std::uint32_t>(geometries_.size());
        m.firstSubmesh = submeshes_;
        submeshes_ += static_cast<std::uint32_t>(m.submeshes.size());
        numbers[&from] = static_cast<std::uint32_t>(meshes_.size());
        geometries_.push_back(g);
        meshes_.push_back(std::move(m));
    }
    for (const auto& [name, e] : pack->entries()) {
        Thing t;
        t.name = name;
        Variant v;
        v.mesh = numbers.at(e.mesh);
        v.yaw = e.yaw;
        v.up = e.mountZ;
        for (const ModelPack::Fire& f : e.mesh->fires) {
            v.fires.push_back({f.x, f.y, f.z, f.width, f.height, 0});
        }
        t.flags = FiresIfLit;
        t.variants.push_back(std::move(v));
        things_.push_back(std::move(t));
    }
    for (std::uint32_t i = 0; i < things_.size(); ++i) {
        byName_.emplace(things_[i].name, i);
    }
    for (const ModelPack::Placement& p : pack->placements()) {
        Placement out;
        out.mesh = numbers.at(p.mesh);
        out.x = p.x;
        out.y = p.y;
        out.yaw = p.yaw;
        for (const auto& piece : p.pieces) {
            out.pieces.push_back({piece.name, piece.x, piece.y});
        }
        placements_.push_back(std::move(out));
    }
    first_ = std::move(pack);
    return check();
}

} // namespace noxsdl
