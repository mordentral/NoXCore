// The updater's work on disk (update/install.hpp).
#include "noxcore/util/text.hpp"
#include "noxcore/update/install.hpp"

#include "noxcore/crypto/sha256.hpp"
#include "noxcore/io/file.hpp"

#include <miniz.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace nox::update {

namespace fs = std::filesystem;

namespace {

bool cancelled(const std::atomic<bool>* cancel)
{
    return cancel && cancel->load();
}

fs::path pathOf(std::string_view rel)
{
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(rel.data()), rel.size()));
}

bool endsWithNoCase(const fs::path& p, std::string_view ext)
{
    return util::lowered(pathUtf8(p.filename())).ends_with(ext);
}

// ------------------------------------------------------------------------------------ zip (miniz)

/// A zip read through miniz from the file, a piece at a time.
class Zip {
public:
    explicit Zip(const fs::path& path) : in_(path, std::ios::binary)
    {
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (!in_ || ec) {
            return;
        }
        zip_.m_pRead = &Zip::read;
        zip_.m_pIO_opaque = this;
        open_ = mz_zip_reader_init(&zip_, size, 0) != 0;
    }
    ~Zip()
    {
        if (open_) {
            mz_zip_reader_end(&zip_);
        }
    }
    Zip(const Zip&) = delete;
    Zip& operator=(const Zip&) = delete;

    bool open() const { return open_; }
    std::string error() { return mz_zip_get_error_string(mz_zip_get_last_error(&zip_)); }
    /// Each file entry's name ('/' between folders) by index.
    std::map<std::string, mz_uint> files()
    {
        std::map<std::string, mz_uint> out;
        const mz_uint n = mz_zip_reader_get_num_files(&zip_);
        for (mz_uint i = 0; i < n; ++i) {
            if (mz_zip_reader_is_file_a_directory(&zip_, i)) {
                continue;
            }
            char name[1024];
            if (mz_zip_reader_get_filename(&zip_, i, name, sizeof name) == 0) {
                continue;
            }
            std::string s = name;
            std::ranges::replace(s, '\\', '/');
            out.emplace(std::move(s), i);
        }
        return out;
    }
    std::uint64_t sizeOf(mz_uint index)
    {
        mz_zip_archive_file_stat st{};
        return mz_zip_reader_file_stat(&zip_, index, &st) ? st.m_uncomp_size : 0;
    }
    /// Entry `index` to `out` (its CRC checked by miniz at the end).
    bool extract(mz_uint index, std::ostream& out, const std::atomic<bool>* cancel, Progress* progress)
    {
        Sink sink{&out, cancel, progress};
        return mz_zip_reader_extract_to_callback(&zip_, index, &Zip::write, &sink, 0) != 0 && out.good();
    }
    /// A small entry whole.
    std::optional<std::string> text(mz_uint index, std::size_t most)
    {
        if (sizeOf(index) > most) {
            return std::nullopt;
        }
        std::ostringstream s;
        if (!extract(index, s, nullptr, nullptr)) {
            return std::nullopt;
        }
        return s.str();
    }

private:
    struct Sink {
        std::ostream* out;
        const std::atomic<bool>* cancel;
        Progress* progress;
    };
    static size_t read(void* opaque, mz_uint64 offset, void* buf, size_t n)
    {
        auto* self = static_cast<Zip*>(opaque);
        self->in_.clear();
        self->in_.seekg(static_cast<std::streamoff>(offset));
        self->in_.read(static_cast<char*>(buf), static_cast<std::streamsize>(n));
        return static_cast<size_t>(self->in_.gcount());
    }
    static size_t write(void* opaque, mz_uint64, const void* buf, size_t n)
    {
        auto* s = static_cast<Sink*>(opaque);
        if (cancelled(s->cancel)) {
            return 0;
        }
        s->out->write(static_cast<const char*>(buf), static_cast<std::streamsize>(n));
        if (s->progress) {
            s->progress->done += n;
        }
        return s->out->good() ? n : 0;
    }

    std::ifstream in_;
    mz_zip_archive zip_{};
    bool open_ = false;
};

// ------------------------------------------------------------------------------- tar.gz (miniz)

/// A gzip file's data, inflated as it's read.
class Gunzip {
public:
    explicit Gunzip(const fs::path& path) : in_(path, std::ios::binary), inBuf_(64 * 1024), dict_(TINFL_LZ_DICT_SIZE)
    {
        tinfl_init(&inflator_);
        // The header (RFC 1952): its magic, deflate, then the optional fields its flags name.
        unsigned char h[10];
        if (!in_.read(reinterpret_cast<char*>(h), 10) || h[0] != 0x1F || h[1] != 0x8B || h[2] != 8) {
            return;
        }
        const unsigned flags = h[3];
        if (flags & 4) {
            unsigned char x[2];
            in_.read(reinterpret_cast<char*>(x), 2);
            in_.ignore(x[0] | (x[1] << 8));
        }
        for (const unsigned bit : {8u, 16u}) {
            if (flags & bit) {
                char c = 1;
                while (in_.get(c) && c != 0) {
                }
            }
        }
        if (flags & 2) {
            in_.ignore(2);
        }
        ok_ = static_cast<bool>(in_);
    }
    bool ok() const { return ok_; }
    /// Up to `n` bytes to `out`; fewer only at the data's end (or an error: ok() false).
    std::size_t read(std::uint8_t* out, std::size_t n)
    {
        std::size_t got = 0;
        while (got < n && ok_) {
            if (outAvail_ > 0) {
                const std::size_t take = std::min(n - got, outAvail_);
                std::memcpy(out + got, dict_.data() + outAt_, take);
                outAt_ += take;
                outAvail_ -= take;
                got += take;
                continue;
            }
            if (done_) {
                break;
            }
            if (inAvail_ == 0 && !inEnd_) {
                in_.read(reinterpret_cast<char*>(inBuf_.data()), static_cast<std::streamsize>(inBuf_.size()));
                inAvail_ = static_cast<std::size_t>(in_.gcount());
                inAt_ = 0;
                inEnd_ = inAvail_ == 0 || !in_;
            }
            std::size_t inBytes = inAvail_;
            std::size_t outBytes = dict_.size() - dictAt_;
            const tinfl_status st = tinfl_decompress(&inflator_, inBuf_.data() + inAt_, &inBytes, dict_.data(), dict_.data() + dictAt_,
                                                     &outBytes, inEnd_ ? 0 : TINFL_FLAG_HAS_MORE_INPUT);
            inAt_ += inBytes;
            inAvail_ -= inBytes;
            outAt_ = dictAt_;
            outAvail_ = outBytes;
            dictAt_ = (dictAt_ + outBytes) & (dict_.size() - 1);
            if (st == TINFL_STATUS_DONE) {
                done_ = true;
            } else if (st < 0 || (st == TINFL_STATUS_NEEDS_MORE_INPUT && inEnd_ && inAvail_ == 0 && outBytes == 0)) {
                ok_ = false;
            }
        }
        return got;
    }

private:
    std::ifstream in_;
    tinfl_decompressor inflator_{};
    std::vector<std::uint8_t> inBuf_;
    std::size_t inAt_ = 0, inAvail_ = 0;
    bool inEnd_ = false;
    std::vector<std::uint8_t> dict_;
    std::size_t dictAt_ = 0, outAt_ = 0, outAvail_ = 0;
    bool ok_ = false;
    bool done_ = false;
};

/// A tar's entries, one after another.
class Tar {
public:
    explicit Tar(const fs::path& path) : gz_(path) {}
    bool ok() const { return gz_.ok() && ok_; }
    struct Entry {
        std::string name;
        std::uint64_t size = 0;
        unsigned mode = 0644;
        bool file = false;
    };
    /// The next entry (none at the end, or on an error: ok() false); its data must be read or
    /// skipped (data / skip) before the next.
    std::optional<Entry> next()
    {
        std::string longName;
        for (;;) {
            skipRest();
            std::uint8_t h[512];
            if (!readAll(h, 512)) {
                return std::nullopt;
            }
            if (std::all_of(h, h + 512, [](std::uint8_t b) { return b == 0; })) {
                return std::nullopt; // (the end's zero blocks)
            }
            Entry e;
            e.size = octal(h + 124, 12);
            e.mode = static_cast<unsigned>(octal(h + 100, 8)) & 0777u;
            const char type = static_cast<char>(h[156]);
            left_ = e.size;
            pad_ = (512 - e.size % 512) % 512;
            if (type == 'L' || type == 'x') {
                // GNU's long name, or a pax header's records ("<len> path=<name>\n"): the next entry's name.
                if (e.size > 64 * 1024) {
                    ok_ = false;
                    return std::nullopt;
                }
                std::string data(static_cast<std::size_t>(e.size), '\0');
                if (!readData(reinterpret_cast<std::uint8_t*>(data.data()), data.size())) {
                    return std::nullopt;
                }
                if (type == 'L') {
                    longName = data.c_str();
                } else if (const auto at = data.find(" path="); at != std::string::npos) {
                    longName = data.substr(at + 6, data.find('\n', at) - (at + 6));
                }
                continue;
            }
            if (!longName.empty()) {
                e.name = std::move(longName);
            } else {
                e.name = field(h, 100);
                if (std::memcmp(h + 257, "ustar", 5) == 0 && h[345] != 0) {
                    e.name = field(h + 345, 155) + "/" + e.name;
                }
            }
            if (e.name.starts_with("./")) {
                e.name.erase(0, 2);
            }
            e.file = type == '0' || type == '\0' || type == '7';
            return e;
        }
    }
    /// The entry's data to `out`, a piece at a time.
    bool data(std::ostream& out, const std::atomic<bool>* cancel, Progress* progress)
    {
        std::vector<std::uint8_t> buf(64 * 1024);
        while (left_ > 0) {
            if (cancelled(cancel)) {
                return false;
            }
            const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left_, buf.size()));
            if (!readData(buf.data(), n)) {
                return false;
            }
            out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(n));
            if (progress) {
                progress->done += n;
            }
        }
        return out.good();
    }

private:
    static std::uint64_t octal(const std::uint8_t* p, std::size_t n)
    {
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n && p[i]; ++i) {
            if (p[i] >= '0' && p[i] <= '7') {
                v = v * 8 + (p[i] - '0');
            }
        }
        return v;
    }
    static std::string field(const std::uint8_t* p, std::size_t n)
    {
        return std::string(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), n));
    }
    bool readAll(std::uint8_t* out, std::size_t n)
    {
        if (gz_.read(out, n) != n) {
            ok_ = ok_ && gz_.ok(); // (the data's clean end: no error)
            return false;
        }
        return true;
    }
    bool readData(std::uint8_t* out, std::size_t n)
    {
        if (!readAll(out, n)) {
            return false;
        }
        left_ -= n;
        return true;
    }
    void skipRest()
    {
        std::uint8_t buf[4096];
        std::uint64_t skip = left_ + pad_;
        while (skip > 0 && ok()) {
            const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(skip, sizeof buf));
            if (!readAll(buf, n)) {
                break;
            }
            skip -= n;
        }
        left_ = 0;
        pad_ = 0;
    }

    Gunzip gz_;
    std::uint64_t left_ = 0;
    std::uint64_t pad_ = 0;
    bool ok_ = true;
};

bool isTarGz(const fs::path& p)
{
    return endsWithNoCase(p, ".tar.gz") || endsWithNoCase(p, ".tgz");
}

/// Where the file list is in an archive's names: the top, or one folder down.
std::optional<std::string> rootOf(const std::string& name)
{
    if (name == kFileList) {
        return std::string();
    }
    const auto slash = name.find('/');
    if (slash != std::string::npos && slash > 0 && name.substr(slash + 1) == kFileList) {
        return name.substr(0, slash + 1);
    }
    return std::nullopt;
}

std::unique_ptr<std::ofstream> create(const fs::path& path)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    auto out = std::make_unique<std::ofstream>(path, std::ios::binary | std::ios::trunc);
    return *out ? std::move(out) : nullptr;
}

} // namespace

std::optional<std::array<std::uint8_t, 32>> fileSha256(const fs::path& path, const std::atomic<bool>* cancel, Progress* progress)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    crypto::Sha256 sha;
    std::vector<std::uint8_t> buf(256 * 1024);
    while (in) {
        if (cancelled(cancel)) {
            return std::nullopt;
        }
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const auto n = static_cast<std::size_t>(in.gcount());
        sha.update(std::span(buf.data(), n));
        if (progress) {
            progress->done += n;
        }
    }
    return sha.finish();
}

bool download(const Release& release, const fs::path& to, const http::Options& options, Progress* progress, std::string& why)
{
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::path part = to;
    part += ".part";
    fs::remove(to, ec);
    bool done = false;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        if (!out) {
            why = "can't write " + pathUtf8(part);
            return false;
        }
        if (progress) {
            progress->done = 0;
            progress->total = release.size;
        }
        http::Options o = options;
        o.maxBytes = release.size;
        const http::Result r = http::get(release.url, o, [&](std::span<const std::uint8_t> data, std::uint64_t) {
            out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            if (progress) {
                progress->done += data.size();
            }
            return out.good();
        });
        out.close();
        if (!r.ok) {
            why = r.error;
        } else if (!out) {
            why = "can't write " + pathUtf8(part);
        } else {
            done = true;
        }
    }
    if (done && fs::file_size(part, ec) != release.size) {
        why = "the download isn't the size the site gives";
        done = false;
    }
    if (done) {
        const auto sha = fileSha256(part, options.cancel);
        if (!sha || *sha != release.sha256) {
            why = sha ? "the download's SHA-256 isn't the one the site gives" : "the download couldn't be read back";
            done = false;
        }
    }
    if (done) {
        fs::rename(part, to, ec);
        if (ec) {
            why = "can't rename " + pathUtf8(part);
            done = false;
        }
    }
    if (!done) {
        fs::remove(part, ec);
    }
    return done;
}

std::optional<PackageArchive> openPackage(const fs::path& archive, std::string& why)
{
    PackageArchive pkg;
    pkg.path = archive;
    std::optional<std::string> list;
    if (isTarGz(archive)) {
        Tar tar(archive);
        while (const auto e = tar.next()) {
            const auto root = e->file ? rootOf(e->name) : std::nullopt;
            if (!root) {
                continue;
            }
            if (e->size > 1024 * 1024) {
                break;
            }
            std::ostringstream s;
            if (!tar.data(s, nullptr, nullptr)) {
                break;
            }
            pkg.root = *root;
            list = s.str();
            break;
        }
        if (!tar.ok() && !list) {
            why = "the archive doesn't read";
            return std::nullopt;
        }
    } else {
        Zip zip(archive);
        if (!zip.open()) {
            why = "the archive doesn't read: " + zip.error();
            return std::nullopt;
        }
        for (const auto& [name, index] : zip.files()) {
            if (const auto root = rootOf(name); root && (!list || root->size() < pkg.root.size())) {
                list = zip.text(index, 1024 * 1024);
                pkg.root = *root;
            }
        }
    }
    if (!list) {
        why = std::string("the archive has no ") + kFileList;
        return std::nullopt;
    }
    auto files = parseFileList(*list);
    if (!files) {
        why = std::string("the archive's ") + kFileList + " names a path outside the package";
        return std::nullopt;
    }
    pkg.files = std::move(*files);
    return pkg;
}

bool extractPackage(const PackageArchive& archive, const std::vector<std::string>& files, const fs::path& staging,
                    const std::atomic<bool>* cancel, Progress* progress, std::string& why)
{
    std::error_code ec;
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    std::set<std::string> wanted(files.begin(), files.end());
    std::set<std::string> found;
    if (progress) {
        progress->done = 0;
    }
    const auto put = [&](const std::string& rel, const auto& writeTo) {
        const auto out = create(staging / pathOf(rel));
        if (!out || !writeTo(*out)) {
            why = cancelled(cancel) ? "cancelled" : "can't extract " + rel;
            return false;
        }
        out->close();
        if (!*out) {
            why = "can't write " + rel;
            return false;
        }
        found.insert(rel);
        return true;
    };
    if (isTarGz(archive.path)) {
        Tar tar(archive.path);
        while (const auto e = tar.next()) {
            if (!e->file || !e->name.starts_with(archive.root)) {
                continue;
            }
            const std::string rel = e->name.substr(archive.root.size());
            if (!wanted.contains(rel) || found.contains(rel)) {
                continue;
            }
            if (!put(rel, [&](std::ostream& out) { return tar.data(out, cancel, progress); })) {
                return false;
            }
#ifndef _WIN32
            fs::permissions(staging / pathOf(rel), static_cast<fs::perms>(e->mode), ec); // (the programs' x bits)
#endif
        }
        if (!tar.ok()) {
            why = "the archive doesn't read to its end";
            return false;
        }
    } else {
        Zip zip(archive.path);
        if (!zip.open()) {
            why = "the archive doesn't read: " + zip.error();
            return false;
        }
        for (const auto& [name, index] : zip.files()) {
            if (!name.starts_with(archive.root)) {
                continue;
            }
            const std::string rel = name.substr(archive.root.size());
            if (!wanted.contains(rel) || found.contains(rel)) {
                continue;
            }
            const mz_uint i = index;
            if (!put(rel, [&](std::ostream& out) { return zip.extract(i, out, cancel, progress); })) {
                return false;
            }
        }
    }
    for (const std::string& f : files) {
        if (!found.contains(f)) {
            why = "the archive lacks " + f;
            return false;
        }
    }
    return true;
}

bool extractEntry(const fs::path& zipPath, std::string_view name, const fs::path& to, const std::atomic<bool>* cancel, Progress* progress,
                  std::string& why)
{
    Zip zip(zipPath);
    if (!zip.open()) {
        why = "the archive doesn't read: " + zip.error();
        return false;
    }
    const auto files = zip.files();
    const auto it = std::ranges::find_if(files, [&](const auto& f) { return f.first == name || f.first.ends_with("/" + std::string(name)); });
    if (it == files.end()) {
        why = "the archive has no " + std::string(name);
        return false;
    }
    if (progress) {
        progress->done = 0;
        progress->total = zip.sizeOf(it->second);
    }
    std::error_code ec;
    {
        const auto out = create(to);
        if (!out || !zip.extract(it->second, *out, cancel, progress)) {
            why = cancelled(cancel) ? "cancelled" : "can't extract " + std::string(name) + ": " + zip.error();
        } else {
            out->close();
            if (*out) {
                return true;
            }
            why = "can't write " + pathUtf8(to);
        }
    }
    fs::remove(to, ec);
    return false;
}

bool swapIn(const fs::path& staging, const std::vector<std::string>& files, const fs::path& installDir, const fs::path& oldDir,
            std::string& why)
{
    struct Done {
        fs::path target, staged, old;
        bool hadOld;
    };
    std::vector<Done> done;
    const auto undo = [&] {
        for (auto it = done.rbegin(); it != done.rend(); ++it) {
            std::error_code ec;
            fs::rename(it->target, it->staged, ec);
            if (ec) {
                fs::remove(it->target, ec);
            }
            if (it->hadOld) {
                fs::rename(it->old, it->target, ec);
            }
        }
    };
    for (const std::string& f : files) {
        Done d{installDir / pathOf(f), staging / pathOf(f), oldDir / pathOf(f), false};
        std::error_code ec;
        fs::create_directories(d.target.parent_path(), ec);
        fs::create_directories(d.old.parent_path(), ec);
        d.hadOld = fs::exists(d.target, ec);
        if (d.hadOld) {
            fs::remove(d.old, ec);
            fs::rename(d.target, d.old, ec);
            if (ec) {
                why = "can't move " + f + " aside: " + ec.message();
                undo();
                return false;
            }
        }
        fs::rename(d.staged, d.target, ec);
        if (ec) {
            why = "can't put " + f + " in place: " + ec.message();
            if (d.hadOld) {
                std::error_code back;
                fs::rename(d.old, d.target, back);
            }
            undo();
            return false;
        }
        done.push_back(std::move(d));
    }
    return true;
}

bool cleanWorkFolder(const fs::path& installDir)
{
    const fs::path work = installDir / kWorkFolder;
    std::error_code ec;
    if (!fs::exists(work, ec)) {
        return true;
    }
    fs::remove_all(work, ec);
    return !fs::exists(work, ec);
}

fs::path stagedPack(const fs::path& pack)
{
    fs::path p = pack;
    p += ".new";
    return p;
}

bool applyStagedPack(const fs::path& pack)
{
    const fs::path staged = stagedPack(pack);
    fs::path ok = staged;
    ok += ".ok";
    fs::path old = pack;
    old += ".old";
    std::error_code ec;
    if (!fs::is_regular_file(staged, ec) && fs::is_regular_file(ok, ec) && fs::is_regular_file(pack, ec)) {
        // The last start ended between putting the new pack in place and tidying up: the mark (which
        // would hold back every later offer) and the old pack (its size again) go now.
        fs::remove(ok, ec);
        fs::remove(old, ec);
        return false;
    }
    if (!fs::is_regular_file(staged, ec) || !fs::is_regular_file(ok, ec)) {
        return false;
    }
    fs::remove(old, ec);
    const bool had = fs::exists(pack, ec);
    if (had) {
        fs::rename(pack, old, ec);
        if (ec) {
            return false; // (held open: the next start tries again)
        }
    }
    fs::rename(staged, pack, ec);
    if (ec) {
        if (had) {
            std::error_code back;
            fs::rename(old, pack, back);
        }
        return false;
    }
    fs::remove(ok, ec);
    fs::remove(old, ec);
    return true;
}

std::uint64_t cleanPackDownload(const fs::path& pack)
{
    const auto beside = [](fs::path p, const char* ending) {
        p += ending;
        return p;
    };
    const fs::path staged = stagedPack(pack);
    std::vector<fs::path> files{beside(pack, ".zip"), beside(pack, ".zip.part"), beside(staged, ".part")};
    std::error_code ec;
    if (!fs::exists(beside(staged, ".ok"), ec)) {
        files.push_back(staged);
    }
    std::uint64_t bytes = 0;
    for (const fs::path& f : files) {
        if (!fs::is_regular_file(f, ec)) {
            continue;
        }
        const std::uintmax_t size = fs::file_size(f, ec);
        if (const bool sized = !ec; fs::remove(f, ec) && sized) {
            bytes += size;
        }
    }
    return bytes;
}

std::optional<Version> packVersion(const fs::path& pack)
{
    std::error_code ec;
    const auto written = fs::last_write_time(pack, ec);
    if (ec) {
        return std::nullopt;
    }
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(written - fs::file_time_type::clock::now() +
                                                                                        std::chrono::system_clock::now());
    const std::time_t t = std::chrono::system_clock::to_time_t(sys);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    // (any of that day's builds: a release of the same date isn't newer)
    return Version{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, 1000};
}

void dateAsReleased(const fs::path& pack, const Version& release)
{
    const std::optional<Version> now = packVersion(pack);
    if (!now || !release.valid() || !(release > *now)) {
        return;
    }
    std::tm noon{};
    noon.tm_year = release.year - 1900;
    noon.tm_mon = release.month - 1;
    noon.tm_mday = release.day;
    noon.tm_hour = 12;
    noon.tm_isdst = -1;
    const std::time_t t = std::mktime(&noon);
    if (t == -1) {
        return;
    }
    std::error_code ec;
    fs::last_write_time(pack, fs::file_time_type::clock::now() + std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::system_clock::from_time_t(t) - std::chrono::system_clock::now()), ec);
}

} // namespace nox::update
