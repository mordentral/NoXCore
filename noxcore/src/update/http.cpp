// A plain HTTP(S) GET for the updater (update/http.hpp).
#include "noxcore/update/http.hpp"

#include "noxcore/update/update.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

namespace nox::update::http {

namespace {

using Clock = std::chrono::steady_clock;

bool cancelled(const Options& o)
{
    return o.cancel && o.cancel->load();
}

} // namespace

#ifdef _WIN32

namespace {

std::wstring wide(const std::string& s)
{
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

struct Handle {
    HINTERNET h = nullptr;
    ~Handle()
    {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};

std::string lastError(const char* what)
{
    return std::string(what) + " failed (error " + std::to_string(GetLastError()) + ")";
}

/// The request's handle closed from a thread of its own once the get is cancelled or past its
/// whole time: a WinHTTP call waiting on it then returns at once (WinHTTP's own timeouts can run
/// past theirs).
class Watchdog {
public:
    Watchdog(std::atomic<HINTERNET>& request, const Options& o) : request_(request)
    {
        if (!o.cancel && o.totalTimeoutMs <= 0) {
            return;
        }
        const auto until = Clock::now() + std::chrono::milliseconds(o.totalTimeoutMs > 0 ? o.totalTimeoutMs : 0);
        thread_ = std::thread([this, until, o] {
            std::unique_lock lock(mutex_);
            while (!done_) {
                if (cancelled(o) || (o.totalTimeoutMs > 0 && Clock::now() >= until)) {
                    fired_ = true;
                    if (HINTERNET h = request_.exchange(nullptr)) {
                        WinHttpCloseHandle(h);
                    }
                    return;
                }
                wake_.wait_for(lock, std::chrono::milliseconds(50));
            }
        });
    }
    ~Watchdog()
    {
        {
            std::lock_guard lock(mutex_);
            done_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }
    bool fired() const { return fired_.load(); }

private:
    std::atomic<HINTERNET>& request_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool done_ = false;
    std::atomic<bool> fired_{false};
    std::thread thread_;
};

} // namespace

bool available()
{
    return true;
}

Result get(const std::string& url, const Options& o, const Sink& sink)
{
    Result r;
    if (!urlAllowed(url)) {
        r.error = "not an address the updater asks";
        return r;
    }
    const std::wstring wurl = wide(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    wchar_t host[256]{}, path[2048]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    wchar_t extra[2048]{};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) {
        r.error = lastError("reading the address");
        return r;
    }
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    Handle session{WinHttpOpen(L"NoXCore", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) {
        r.error = lastError("WinHttpOpen");
        return r;
    }
    WinHttpSetTimeouts(session.h, o.connectTimeoutMs, o.connectTimeoutMs, o.stallTimeoutMs, o.stallTimeoutMs);
    Handle connection{WinHttpConnect(session.h, host, parts.nPort, 0)};
    if (!connection.h) {
        r.error = lastError("connecting");
        return r;
    }
    const std::wstring object = std::wstring(path) + extra;
    std::atomic<HINTERNET> requestHandle{WinHttpOpenRequest(connection.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_REFRESH | (secure ? WINHTTP_FLAG_SECURE : 0))};
    struct Closer { // (the request's handle: the watchdog may have closed it first)
        std::atomic<HINTERNET>& h;
        ~Closer()
        {
            if (HINTERNET x = h.exchange(nullptr)) {
                WinHttpCloseHandle(x);
            }
        }
    } closer{requestHandle};
    if (!requestHandle.load()) {
        r.error = lastError("the request");
        return r;
    }
    const Watchdog watchdog(requestHandle, o);
    const auto failed = [&](const char* what) { return watchdog.fired() ? std::string(cancelled(o) ? "cancelled" : "timed out") : lastError(what); };
    if (secure) {
        // (a redirect never leaves https)
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        WinHttpSetOption(requestHandle.load(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
    }
    if (!WinHttpSendRequest(requestHandle.load(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(requestHandle.load(), nullptr)) {
        r.error = failed("asking the site");
        return r;
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(requestHandle.load(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                        WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);
    if (status != 200) {
        r.error = "the site answered " + std::to_string(status);
        return r;
    }
    wchar_t lengthText[32]{};
    DWORD lengthSize = sizeof lengthText;
    if (WinHttpQueryHeaders(requestHandle.load(), WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize,
                            WINHTTP_NO_HEADER_INDEX)) {
        r.total = std::wcstoull(lengthText, nullptr, 10);
    }
    if (o.maxBytes && r.total > o.maxBytes) {
        r.error = "the answer is too long";
        return r;
    }
    const auto start = Clock::now();
    std::vector<std::uint8_t> buf(64 * 1024);
    std::uint64_t got = 0;
    for (;;) {
        if (cancelled(o)) {
            r.error = "cancelled";
            return r;
        }
        if (o.totalTimeoutMs && Clock::now() - start > std::chrono::milliseconds(o.totalTimeoutMs)) {
            r.error = "timed out";
            return r;
        }
        DWORD read = 0;
        if (!WinHttpReadData(requestHandle.load(), buf.data(), static_cast<DWORD>(buf.size()), &read)) {
            r.error = failed("reading the answer");
            return r;
        }
        if (read == 0) {
            break;
        }
        got += read;
        if (o.maxBytes && got > o.maxBytes) {
            r.error = "the answer is too long";
            return r;
        }
        if (!sink(std::span(buf.data(), read), r.total)) {
            r.error = "stopped";
            return r;
        }
    }
    if (r.total && got != r.total) {
        r.error = "the answer was cut short";
        return r;
    }
    r.ok = true;
    return r;
}

#else

namespace {

// libcurl's few calls, by its stable C interface (curl.h's numbers, never changed since 7.x).
using CurlInit = void* (*)();
using CurlSetopt = int (*)(void*, int, ...);
using CurlPerform = int (*)(void*);
using CurlGetinfo = int (*)(void*, int, ...);
using CurlCleanup = void (*)(void*);
using CurlGlobalInit = int (*)(long);
using CurlStrerror = const char* (*)(int);

constexpr int kOptWriteData = 10001, kOptUrl = 10002, kOptUserAgent = 10018, kOptWriteFunction = 20011, kOptFollow = 52,
              kOptMaxRedirs = 68, kOptNoSignal = 99, kOptConnectTimeoutMs = 156, kOptTimeoutMs = 155, kOptLowSpeedLimit = 19,
              kOptLowSpeedTime = 20, kOptProtocols = 181, kOptRedirProtocols = 182, kOptNoProgress = 43, kOptXferInfoFunction = 20219,
              kOptXferInfoData = 10057;
constexpr long kProtoHttp = 1, kProtoHttps = 2;
constexpr int kInfoResponseCode = 0x200002, kInfoContentLength = 0x60000F;

struct Curl {
    void* lib = nullptr;
    CurlInit init = nullptr;
    CurlSetopt setopt = nullptr;
    CurlPerform perform = nullptr;
    CurlGetinfo getinfo = nullptr;
    CurlCleanup cleanup = nullptr;
    CurlStrerror strerror = nullptr;
};

const Curl* curl()
{
    static Curl c;
    static std::once_flag once;
    std::call_once(once, [] {
        for (const char* name : {"libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4"}) {
            c.lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (c.lib) {
                break;
            }
        }
        if (!c.lib) {
            return;
        }
        const auto sym = [](const char* n) { return dlsym(c.lib, n); };
        const auto globalInit = reinterpret_cast<CurlGlobalInit>(sym("curl_global_init"));
        c.init = reinterpret_cast<CurlInit>(sym("curl_easy_init"));
        c.setopt = reinterpret_cast<CurlSetopt>(sym("curl_easy_setopt"));
        c.perform = reinterpret_cast<CurlPerform>(sym("curl_easy_perform"));
        c.getinfo = reinterpret_cast<CurlGetinfo>(sym("curl_easy_getinfo"));
        c.cleanup = reinterpret_cast<CurlCleanup>(sym("curl_easy_cleanup"));
        c.strerror = reinterpret_cast<CurlStrerror>(sym("curl_easy_strerror"));
        if (!globalInit || !c.init || !c.setopt || !c.perform || !c.getinfo || !c.cleanup || !c.strerror || globalInit(3) != 0) {
            c.init = nullptr;
        }
    });
    return c.init ? &c : nullptr;
}

struct Transfer {
    const Curl* curl;
    void* easy;
    const Options* options;
    const Sink* sink;
    Result* result;
    std::uint64_t got = 0;
    bool known = false;
    bool stopped = false;
};

std::size_t onData(char* data, std::size_t size, std::size_t n, void* user)
{
    auto* t = static_cast<Transfer*>(user);
    const std::size_t bytes = size * n;
    if (!t->known) {
        t->known = true;
        long long length = -1;
        if (t->curl->getinfo(t->easy, kInfoContentLength, &length) == 0 && length > 0) {
            t->result->total = static_cast<std::uint64_t>(length);
        }
        long code = 0;
        t->curl->getinfo(t->easy, kInfoResponseCode, &code);
        if (code != 200) {
            return 0;
        }
    }
    t->got += bytes;
    if (cancelled(*t->options) || (t->options->maxBytes && t->got > t->options->maxBytes) ||
        !(*t->sink)(std::span(reinterpret_cast<const std::uint8_t*>(data), bytes), t->result->total)) {
        t->stopped = true;
        return 0;
    }
    return bytes;
}

/// libcurl's progress call: a cancel ends the transfer even while no data comes.
int onProgress(void* user, long long, long long, long long, long long)
{
    return cancelled(*static_cast<Transfer*>(user)->options) ? 1 : 0;
}

} // namespace

bool available()
{
    return curl() != nullptr;
}

Result get(const std::string& url, const Options& o, const Sink& sink)
{
    Result r;
    if (!urlAllowed(url)) {
        r.error = "not an address the updater asks";
        return r;
    }
    const Curl* c = curl();
    if (!c) {
        r.error = "no libcurl on this system";
        return r;
    }
    void* easy = c->init();
    if (!easy) {
        r.error = "curl_easy_init failed";
        return r;
    }
    Transfer t{c, easy, &o, &sink, &r};
    const bool secure = url.rfind("https://", 0) == 0 || url.rfind("HTTPS://", 0) == 0;
    c->setopt(easy, kOptUrl, url.c_str());
    c->setopt(easy, kOptUserAgent, "NoXCore");
    c->setopt(easy, kOptWriteFunction, &onData);
    c->setopt(easy, kOptWriteData, static_cast<void*>(&t));
    c->setopt(easy, kOptNoSignal, 1L);
    c->setopt(easy, kOptNoProgress, 0L);
    c->setopt(easy, kOptXferInfoFunction, &onProgress);
    c->setopt(easy, kOptXferInfoData, static_cast<void*>(&t));
    c->setopt(easy, kOptFollow, 1L);
    c->setopt(easy, kOptMaxRedirs, 5L);
    c->setopt(easy, kOptProtocols, secure ? kProtoHttps : kProtoHttp | kProtoHttps);
    c->setopt(easy, kOptRedirProtocols, secure ? kProtoHttps : kProtoHttp | kProtoHttps);
    c->setopt(easy, kOptConnectTimeoutMs, static_cast<long>(o.connectTimeoutMs));
    c->setopt(easy, kOptTimeoutMs, static_cast<long>(o.totalTimeoutMs));
    c->setopt(easy, kOptLowSpeedLimit, 1L);
    c->setopt(easy, kOptLowSpeedTime, static_cast<long>(std::max(1, o.stallTimeoutMs / 1000)));
    const int code = c->perform(easy);
    long status = 0;
    c->getinfo(easy, kInfoResponseCode, &status);
    r.status = static_cast<int>(status);
    c->cleanup(easy);
    if (code != 0) {
        r.error = cancelled(o) ? "cancelled"
                  : t.stopped    ? "stopped"
                  : status != 0 && status != 200 ? "the site answered " + std::to_string(status)
                                                 : std::string(c->strerror(code));
        return r;
    }
    if (status != 200) {
        r.error = "the site answered " + std::to_string(status);
        return r;
    }
    if (r.total && t.got != r.total) {
        r.error = "the answer was cut short";
        return r;
    }
    r.ok = true;
    return r;
}

#endif

} // namespace nox::update::http
