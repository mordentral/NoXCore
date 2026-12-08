// Font, GlyphAtlas and GameFonts (text.hpp): glyphs found along a Font's chain of faces and
// rasterised by stb_truetype on first use into each face's atlas pages, the measuring, wrapping
// and drawing of UTF-8 text with them, and the faces loaded once and handed to the Fonts.
#include "text.hpp"

#include "noxcore/io/file.hpp"

#include <stb_truetype.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>

// The built-in fonts, compiled into the exe as byte arrays: Noto Sans SemiBold and Caudex Bold.
extern const unsigned char kEmbeddedFont[];
extern const std::size_t kEmbeddedFontSize;
extern const unsigned char kCaudexFont[];
extern const std::size_t kCaudexFontSize;

namespace noxsdl {

namespace {

constexpr int kPageSize = 1024;
constexpr int kPadding = 1; ///< between glyphs, so linear sampling never bleeds

} // namespace

// ---------------------------------------------------------------------------------- GlyphAtlas

GlyphAtlas::~GlyphAtlas()
{
    for (SDL_Texture* page : pages_) {
        SDL_DestroyTexture(page);
    }
}

// A glyph at a scale, rasterised into the atlas the first time and kept: its page and place (no
// page when it has no pixels or doesn't fit one).
const GlyphAtlas::Raster& GlyphAtlas::get(const Typeface& face, int index, float scale)
{
    const std::uint64_t key = (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(scale)) << 32) |
                              static_cast<std::uint32_t>(index);
    if (const auto it = rasters_.find(key); it != rasters_.end()) {
        return it->second;
    }
    const std::uint64_t began = SDL_GetPerformanceCounter();
    Raster r;
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    // Its bitmap's box from the pen on the baseline (y0 negative: above it).
    stbtt_GetGlyphBitmapBox(&face.info(), index, scale, scale, &x0, &y0, &x1, &y1);
    const int w = x1 - x0;
    const int h = y1 - y0;
    // Into the atlas: white pixels whose alpha is the glyph's coverage, so a colour mod tints them.
    if (w > 0 && h > 0 && w + kPadding <= kPageSize && h + kPadding <= kPageSize) {
        // Next shelf, or next page, when this one is full.
        if (shelfX_ + w + kPadding > kPageSize) {
            shelfX_ = 0;
            shelfY_ += shelfHeight_;
            shelfHeight_ = 0;
        }
        if (pages_.empty() || shelfY_ + h + kPadding > kPageSize) {
            upload(); // (the full page's last glyphs)
            SDL_Texture* page = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kPageSize,
                                                  kPageSize);
            if (page) {
                SDL_SetTextureBlendMode(page, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(page, SDL_SCALEMODE_NEAREST); // drawn 1:1 on whole pixels
                pages_.push_back(page);
                shadow_.assign(static_cast<std::size_t>(kPageSize) * kPageSize, 0);
                dirty_ = {0, 0, kPageSize, kPageSize}; // cleared with its first glyphs
            }
            shelfX_ = 0;
            shelfY_ = 0;
            shelfHeight_ = 0;
        }
        if (!pages_.empty()) {
            // (noxcpp) Into the page's copy; it goes to the page with the other new glyphs (upload).
            stbtt_MakeGlyphBitmap(&face.info(), shadow_.data() + static_cast<std::size_t>(shelfY_) * kPageSize + shelfX_, w,
                                  h, kPageSize, scale, scale, index);
            const SDL_Rect dest{shelfX_, shelfY_, w, h};
            if (dirty_.w <= 0) {
                dirty_ = dest;
            } else {
                SDL_GetRectUnion(&dirty_, &dest, &dirty_);
            }
            r.page = pages_.back();
            r.source = {static_cast<float>(shelfX_), static_cast<float>(shelfY_), static_cast<float>(w),
                        static_cast<float>(h)};
            r.offsetX = static_cast<float>(x0);
            r.offsetY = static_cast<float>(y0);
            shelfX_ += w + kPadding;
            shelfHeight_ = std::max(shelfHeight_, h + kPadding);
        }
    }
    const double ms = static_cast<double>(SDL_GetPerformanceCounter() - began) * 1000.0 /
                      static_cast<double>(SDL_GetPerformanceFrequency());
    milliseconds_ += ms;
    slowest_ = std::max(slowest_, ms);
    return rasters_.emplace(key, r).first->second;
}

// (noxcpp) The newest page's new glyphs to the page at once: an upload costs about the same for a
// glyph as for a band of them, so a page of new text (a book in Chinese) costs one, not hundreds.
void GlyphAtlas::upload()
{
    if (dirty_.w <= 0 || dirty_.h <= 0 || pages_.empty()) {
        dirty_ = {};
        return;
    }
    const std::uint64_t began = SDL_GetPerformanceCounter();
    static std::vector<std::uint8_t> rgba; // (the drawing thread's; its room kept)
    rgba.resize(static_cast<std::size_t>(dirty_.w) * dirty_.h * 4);
    std::uint8_t* out = rgba.data();
    for (int y = 0; y < dirty_.h; ++y) {
        const std::uint8_t* in = shadow_.data() + static_cast<std::size_t>(dirty_.y + y) * kPageSize + dirty_.x;
        // White pixels whose alpha is the glyph's coverage, so a colour mod tints them.
        for (int x = 0; x < dirty_.w; ++x) {
            *out++ = 0xFF;
            *out++ = 0xFF;
            *out++ = 0xFF;
            *out++ = in[x];
        }
    }
    SDL_UpdateTexture(pages_.back(), &dirty_, rgba.data(), dirty_.w * 4);
    dirty_ = {};
    ++uploads_;
    const double ms = static_cast<double>(SDL_GetPerformanceCounter() - began) * 1000.0 /
                      static_cast<double>(SDL_GetPerformanceFrequency());
    milliseconds_ += ms;
    slowest_ = std::max(slowest_, ms);
}

// ---------------------------------------------------------------------------------------- Font

void Font::setFaces(std::vector<Link> chain, bool onGameCell)
{
    chain_ = std::move(chain);
    faces_.clear();
    for (const Link& l : chain_) {
        faces_.push_back(l.face);
    }
    onGameCell_ = onGameCell && !chain_.empty();
    renderer_ = chain_.empty() ? nullptr : chain_.front().atlas->renderer();
    sizes_.clear(); // (the glyphs found and the sizes' metrics were the old faces')
    ++facesSet_;
}

const std::string& Font::name() const
{
    static const std::string none;
    return chain_.empty() ? none : chain_.front().face->name();
}

// A pixel size's metrics, worked out the first time it's asked for. On the game's cell the
// baseline is the face's own (the cell's baseline row) and a line is the rows and a pixel.
Font::Face& Font::face(int pixelSize)
{
    pixelSize = std::max(pixelSize, 1);
    auto [it, added] = sizes_.try_emplace(pixelSize);
    Face& f = it->second;
    if (added && !faces_.empty()) {
        const Typeface& main = *faces_.front();
        const auto px = static_cast<float>(pixelSize);
        f.scale = main.scaleForEm(px);
        if (onGameCell_) {
            // (less a hair: 7/9 of 9 pixels is 7, not 8, whatever the float's last bit)
            f.ascent = std::ceil(static_cast<float>(main.ascent()) * f.scale - 0.01f);
            f.lineHeight = std::ceil(px * (cell_.rows + 1) / cell_.rows - 0.01f);
        } else {
            f.ascent = std::ceil(static_cast<float>(main.ascent()) * f.scale);
            f.lineHeight = std::ceil(static_cast<float>(main.ascent() - main.descent()) * f.scale);
        }
        f.scales.push_back(f.scale);
        // (noxcpp) A game pixel at this size, as gameFontSize sizes it (the Han faces' sizes).
        const float gamePixel = onGameCell_ ? px / cell_.rows : px * main.capPerEm() / cell_.capHeight;
        for (std::size_t i = 1; i < faces_.size(); ++i) {
            const Link& l = chain_[i];
            float scale = l.unitsPerPixel > 0 ? gamePixel / l.unitsPerPixel : fallbackScale(main, f.scale, *faces_[i]);
            if (l.unitsPerPixel <= 0 && l.extraPixels != 0) {
                scale += l.extraPixels * gamePixel * faces_[i]->scaleForEm(1.0f);
            }
            f.scales.push_back(scale);
        }
    }
    return f;
}

// A codepoint's glyph at face `f`, from the first face of the chain that has it, kept.
const Font::Glyph& Font::glyph(Face& f, char32_t codepoint)
{
    if (const auto it = f.glyphs.find(codepoint); it != f.glyphs.end()) {
        return it->second;
    }
    Glyph g;
    // Control characters (some strings start with one) take no room and draw nothing, as in the
    // game's fonts; the font's "missing" box would show otherwise.
    if (codepoint >= 0x20 && !chain_.empty()) {
        const ChainGlyph at = findInChain(faces_, codepoint);
        const Link& l = chain_[at.face];
        const float scale = f.scales[at.face];
        g.advance = static_cast<float>(l.face->advanceUnits(at.index)) * scale;
        const GlyphAtlas::Raster& r = l.atlas->get(*l.face, at.index, scale);
        g.atlas = r.page ? l.atlas : nullptr;
        g.page = r.page;
        g.source = r.source;
        g.offsetX = r.offsetX;
        g.offsetY = r.offsetY;
    }
    return f.glyphs.emplace(codepoint, g).first->second;
}

float Font::measure(std::string_view utf8, int pixelSize)
{
    Face& f = face(pixelSize);
    float width = 0;
    for (std::size_t pos = 0; pos < utf8.size();) {
        width += glyph(f, nextCodepoint(utf8, pos)).advance;
    }
    return width;
}

float Font::advance(char32_t codepoint, int pixelSize)
{
    return glyph(face(pixelSize), codepoint).advance;
}

GlyphAdvance Font::advances(int pixelSize)
{
    Face& f = face(pixelSize);
    return [this, &f](char32_t c) { return glyph(f, c).advance; };
}

std::vector<std::string> Font::wrap(std::string_view utf8, int pixelSize, float maxWidth)
{
    // drawStringWrap's breaks (text_wrap.hpp), at this size's widths.
    return wrapLines(utf8, maxWidth, advances(pixelSize));
}

float Font::ascent(int pixelSize)
{
    return face(pixelSize).ascent;
}

float Font::lineHeight(int pixelSize)
{
    return face(pixelSize).lineHeight;
}

std::pair<float, float> Font::inkSpan(std::string_view utf8, int pixelSize)
{
    Face& f = face(pixelSize);
    float top = 0;
    float bottom = 0;
    bool any = false;
    for (std::size_t pos = 0; pos < utf8.size();) {
        const Glyph& g = glyph(f, nextCodepoint(utf8, pos));
        if (!g.page || g.source.h <= 0) {
            continue;
        }
        // (drawRun puts a glyph's bitmap the ascent below the line's top, plus its offset)
        const float t = f.ascent + g.offsetY;
        top = any ? std::min(top, t) : t;
        bottom = any ? std::max(bottom, t + g.source.h) : t + g.source.h;
        any = true;
    }
    return {top, bottom};
}

float Font::linePerEm()
{
    return onGameCell_ ? (cell_.rows + 1) / cell_.rows : lineHeight(100) / 100.0f;
}

int Font::lineSize(float gamePixels, float scale, int least)
{
    return std::max(least, static_cast<int>(std::lround(gamePixels * scale / linePerEm())));
}

// Glyphs placed from the pen on the baseline, on whole pixels so the 1:1 atlas stays sharp.
void Font::drawRun(std::string_view utf8, float x, float y, Face& f, SDL_Color color)
{
    const float baseline = std::round(y) + f.ascent;
    float pen = std::round(x);
    for (std::size_t pos = 0; pos < utf8.size();) {
        const Glyph& g = glyph(f, nextCodepoint(utf8, pos));
        if (g.page) {
            if (g.atlas->pending()) {
                // (noxcpp) New glyphs: the rest of the run's are made too, then each atlas's new
                // ones go to its page in one upload before any is drawn.
                for (std::size_t rest = pos; rest < utf8.size();) {
                    glyph(f, nextCodepoint(utf8, rest));
                }
                for (const Link& l : chain_) {
                    l.atlas->upload();
                }
            }
            SDL_SetTextureColorMod(g.page, color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(g.page, color.a);
            const SDL_FRect dest{std::round(pen) + g.offsetX, baseline + g.offsetY, g.source.w, g.source.h};
            SDL_RenderTexture(renderer_, g.page, &g.source, &dest);
        }
        pen += g.advance;
    }
}

void Font::draw(std::string_view utf8, float x, float y, int pixelSize, SDL_Color color)
{
    drawRun(utf8, x, y, face(pixelSize), color);
}

int Font::gameFontSize(float scale)
{
    // On the game's cell the capitals are the cell's (its em is the rows); else the face's 'H'.
    const float capPerEm = onGameCell_ ? cell_.capHeight / cell_.rows : faces_.empty() ? 0.7f : faces_.front()->capPerEm();
    return std::max(6, static_cast<int>(std::lround(cell_.capHeight * scale / capPerEm)));
}

float Font::measureGameText(std::string_view utf8, float scale)
{
    return measure(utf8, gameFontSize(scale)) / scale;
}

void Font::drawGameText(std::string_view utf8, float gx, float gy, float scale, SDL_Color color)
{
    const int size = gameFontSize(scale);
    // The baseline on a whole pixel, the cell's baseline row below the given top.
    const float baseline = std::round((gy + cell_.baseline) * scale);
    drawRun(utf8, gx * scale, baseline - face(size).ascent, face(size), color);
}

// ----------------------------------------------------------------------------------- GameFonts

GameFonts::GameFonts(SDL_Renderer* renderer, const std::filesystem::path& gameDir, std::filesystem::path fontDir)
    : renderer_(renderer), fontDir_(std::move(fontDir))
{
    // The plain face: the game folder's default.ttf / default.otf, the usual names for a TrueType
    // font swapped in for default.fnt, else Caudex Bold.
    for (const char* file : {"default.ttf", "default.otf"}) {
        const auto path = gameDir / file;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            continue;
        }
        try {
            plain_ = make(nox::readFileBytes(path), nox::pathUtf8(path));
            SDL_Log("font: %s in place of Caudex Bold", nox::pathUtf8(path).c_str());
            break;
        } catch (const std::exception& ex) {
            SDL_Log("%s: %s (using Caudex Bold)", nox::pathUtf8(path).c_str(), ex.what());
        }
    }
    if (!plain_.face) {
        plain_ = make(std::vector<std::uint8_t>(kCaudexFont, kCaudexFont + kCaudexFontSize), "Caudex Bold (built in)");
    }
    noto_ = make(std::vector<std::uint8_t>(kEmbeddedFont, kEmbeddedFont + kEmbeddedFontSize), "Noto Sans SemiBold (built in)");
    // Hangul, after every other face (so nothing else they draw changes): Noto Sans KR's syllables,
    // jamo and CJK punctuation, from the fonts folder.
    if (const auto path = fontDir_ / kHangulFontFile; std::filesystem::is_regular_file(path)) {
        try {
            hangul_ = make(nox::readFileBytes(path), kHangulFontFile);
        } catch (const std::exception& ex) {
            SDL_Log("%s: %s (no Hangul)", nox::pathUtf8(path).c_str(), ex.what());
        }
    }
    // (noxcpp) Han: Noto Sans SC's general standard characters and CJK punctuation.
    if (const auto path = fontDir_ / kHanFontFile; std::filesystem::is_regular_file(path)) {
        try {
            han_ = make(nox::readFileBytes(path), kHanFontFile);
        } catch (const std::exception& ex) {
            SDL_Log("%s: %s (no Han)", nox::pathUtf8(path).c_str(), ex.what());
        }
    }
    // Which Nox-style files there are, looked for once (read when first chosen).
    std::string missing;
    for (std::size_t i = 0; i < kNoxFaces; ++i) {
        const char* file = noxFontFile(static_cast<FontFace>(i));
        std::error_code ec;
        files_[i] = std::filesystem::is_regular_file(fontDir_ / file, ec);
        if (!files_[i]) {
            missing += missing.empty() ? file : std::string(", ") + file;
        }
    }
    if (!missing.empty()) {
        SDL_Log("fonts: no %s in %s (Original Style Fonts draws in Caudex Bold where its file is missing)", missing.c_str(),
                nox::pathUtf8(fontDir_).c_str());
    }
}

GameFonts::~GameFonts() = default;

GameFonts::Loaded GameFonts::make(std::vector<std::uint8_t> data, std::string name)
{
    Loaded l;
    l.face = std::make_unique<Typeface>(std::move(data), std::move(name));
    l.atlas = std::make_unique<GlyphAtlas>(renderer_);
    return l;
}

bool GameFonts::loadNox(FontFace face)
{
    const auto i = static_cast<std::size_t>(face);
    if (nox_[i].face) {
        return true;
    }
    if (!files_[i]) {
        return false;
    }
    const auto path = fontDir_ / noxFontFile(face);
    try {
        nox_[i] = make(nox::readFileBytes(path), nox::pathUtf8(path.filename()));
        return true;
    } catch (const std::exception& ex) {
        SDL_Log("%s: %s (not used)", nox::pathUtf8(path).c_str(), ex.what());
        files_[i] = false; // (not tried again)
        return false;
    }
}

const GameFonts::Loaded* GameFonts::hanPixel(FontRole role)
{
    const std::size_t i = role == FontRole::Large ? 1 : 0;
    if (!hanPixelTried_[i]) {
        hanPixelTried_[i] = true;
        const auto path = fontDir_ / kHanPixelFontFiles[i];
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            try {
                hanPixel_[i] = make(nox::readFileBytes(path), kHanPixelFontFiles[i]);
            } catch (const std::exception& ex) {
                SDL_Log("%s: %s (not used)", nox::pathUtf8(path).c_str(), ex.what());
            }
        }
    }
    return hanPixel_[i].face ? &hanPixel_[i] : nullptr;
}

void GameFonts::applyRole(Font& font, FontRole role, bool originalStyle, bool hdImages, Han han)
{
    FontFace face = chooseFace(role, originalStyle, hdImages, files_);
    while (isNoxFace(face) && !loadNox(face)) {
        face = chooseFace(role, originalStyle, hdImages, files_); // (it's marked missing now)
    }
    const std::size_t r = role == FontRole::Large ? 1 : 0;
    han.sizeBump = std::clamp(han.sizeBump, 0, kHanSizeBumpMost);
    if (chosen_[r] == static_cast<int>(face) && chosenHan_[r] == han) {
        return;
    }
    chosen_[r] = static_cast<int>(face);
    chosenHan_[r] = han;
    std::vector<Font::Link> chain;
    if (isNoxFace(face)) {
        chain.push_back(nox_[static_cast<std::size_t>(face)].link());
    }
    chain.push_back(plain_.link());
    chain.push_back(noto_.link());
    // (noxcpp) The Han faces: the pixel one beside the Nox-style pixel letters, then Noto Sans SC.
    // The pixel faces come in 10 and 12 pixels: a size bump of 2 or more takes the 12 for
    // default.fnt's text too.
    std::vector<Font::Link> hanFaces;
    if (face == FontFace::NoxDefault || face == FontFace::NoxLarge) {
        if (const Loaded* pixel = hanPixel(han.sizeBump >= 2 ? FontRole::Large : role)) {
            Font::Link l = pixel->link();
            l.unitsPerPixel = kHanPixelUnits;
            hanFaces.push_back(l);
        }
    }
    if (han_.face) {
        Font::Link l = han_.link();
        l.extraPixels = static_cast<float>(han.sizeBump);
        hanFaces.push_back(l);
    }
    if (han.first) {
        chain.insert(chain.end(), hanFaces.begin(), hanFaces.end());
    }
    if (hangul_.face) {
        chain.push_back(hangul_.link());
    }
    if (!han.first) {
        chain.insert(chain.end(), hanFaces.begin(), hanFaces.end());
    }
    font.setFaces(std::move(chain), isNoxFace(face));
    SDL_Log("font: %s for %s's text", font.name().c_str(), role == FontRole::Large ? "large.fnt" : "default.fnt");
}

std::vector<std::pair<std::string, GlyphAtlas::Stats>> GameFonts::atlasStats() const
{
    std::vector<std::pair<std::string, GlyphAtlas::Stats>> out;
    const auto add = [&out](const Loaded& l) {
        if (l.face && l.atlas) {
            out.emplace_back(l.face->name(), l.atlas->stats());
        }
    };
    for (const Loaded& l : nox_) {
        add(l);
    }
    add(plain_);
    add(noto_);
    add(hangul_);
    add(han_);
    for (const Loaded& l : hanPixel_) {
        add(l);
    }
    return out;
}

void GameFonts::apply(Font& standard, Font& large, bool originalStyle, bool hdImages, Han han)
{
    applyRole(standard, FontRole::Default, originalStyle, hdImages, han);
    applyRole(large, FontRole::Large, originalStyle, hdImages, han);
}

} // namespace noxsdl
