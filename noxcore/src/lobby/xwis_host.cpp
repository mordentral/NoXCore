// Posting a hosted game to XWIS: the login, the game channel and its topic; see xwis_host.hpp.
#include "noxcore/lobby/xwis_host.hpp"

#include "noxcore/lobby/wol_chat.hpp"
#include "noxcore/net/udp_socket.hpp" // (net::Endpoint)

#include "irc.hpp"

#include <cctype>
#include <exception>
#include <utility>

namespace nox::lobby {

namespace {

// How long a failed connection waits before trying again.
constexpr std::uint32_t kRetryMs = 30000;

// (irc.hpp)
constexpr auto word = detail::ircWord;
constexpr auto sameName = detail::ircSameName;

} // namespace

std::string xwisGameTopic(std::span<const std::uint8_t> record)
{
    // WOLAPI's prefix for GAME.EXE's channel: in a game, 1 to 32 users, three bytes
    // of extra info (the version 0x1039A, low byte first).
    std::string topic = "G1P3";
    topic += static_cast<char>(0x9A);
    topic += static_cast<char>(0x03);
    topic += static_cast<char>(0x01);
    for (const std::uint8_t b : packSevenBit(record)) {
        if (b == 0) {
            break; // (a C string: a last group of nothing but zeros ends it)
        }
        topic += static_cast<char>(b);
    }
    return topic;
}

XwisHostSession::XwisHostSession(std::string nick, std::string apgarPassword, std::uint32_t place)
    : nick_(std::move(nick))
    , channel_("#" + nick_ + "'s_game")
    , place_(place)
    , outgoing_(detail::xwisLoginLines(nick_, apgarPassword))
{
}

void XwisHostSession::setRecord(std::span<const std::uint8_t> record)
{
    topic_ = xwisGameTopic(record);
    sendTopic();
}

// Only once in the channel, and only when the topic differs from the last one sent.
void XwisHostSession::sendTopic()
{
    if (state_ == State::Hosting && !topic_.empty() && topic_ != topicSent_) {
        outgoing_.push_back("TOPIC " + channel_ + " :" + topic_);
        topicSent_ = topic_;
    }
}

void XwisHostSession::quit()
{
    if (state_ == State::Hosting || state_ == State::Joining) {
        outgoing_.push_back("PART " + channel_);
    }
    outgoing_.push_back("QUIT");
    state_ = State::Failed;
    error_ = "left";
}

std::vector<std::string> XwisHostSession::takeOutgoing()
{
    return std::exchange(outgoing_, {});
}

// Splits the bytes into lines (CR LF or LF); a partial last line waits for more.
void XwisHostSession::receive(std::span<const std::uint8_t> bytes)
{
    detail::splitLines(partial_, bytes, [this](std::string_view l) { line(l); });
}

// One server line: LoggingIn -> (376) Joining -> (our JOIN echoed) Hosting; an error reply
// before Hosting fails the session.
void XwisHostSession::line(std::string_view text)
{
    if (state_ == State::Failed || text.empty()) {
        return;
    }
    std::string_view rest = text;
    const detail::IrcHead head = detail::ircHead(rest);
    const std::string_view from = head.prefix.substr(0, head.prefix.find('!'));
    const std::string_view command = head.command;
    if (command == "PING") {
        outgoing_.push_back("PONG " + std::string(rest));
    } else if (command == "ERROR") {
        state_ = State::Failed;
        error_ = std::string(text);
    } else if (command == "372" && state_ == State::LoggingIn && text.find("Invalid Password") != std::string_view::npos) {
        state_ = State::Failed;
        error_ = std::string(text);
    } else if (command == "376" && state_ == State::LoggingIn) {
        // Logged in: the game's channel.
        state_ = State::Joining;
        outgoing_.push_back(detail::createGameLine(channel_, place_));
    } else if ((command == "JOIN" || command == "JOINGAME") && state_ == State::Joining && sameName(from, nick_)) {
        // Our own join echoed back: in the channel, so the record goes up as its topic.
        state_ = State::Hosting;
        sendTopic();
    } else if (command.size() == 3 && (command[0] == '4' || command[0] == '5') && state_ != State::Hosting &&
               !detail::isStockLoginExtraReply(text)) {
        // An error reply while logging in or making the channel (a nick in use, the channel
        // taken); one to the login's verchk or SETOPT is passed over.
        state_ = State::Failed;
        error_ = std::string(text);
    }
}

XwisHost::XwisHost(std::string nick, std::string apgarPassword, std::uint32_t nowMs, std::uint32_t place, XwisRoute route)
    : nick_(std::move(nick))
    , password_(std::move(apgarPassword))
    , place_(place)
    , route_(std::move(route))
{
    connect(nowMs);
}

XwisHost::XwisHost(std::shared_ptr<WolChat> login, std::string nick, std::string apgarPassword, std::uint32_t nowMs,
                   std::uint32_t place, XwisRoute route)
    : nick_(std::move(nick))
    , password_(std::move(apgarPassword))
    , place_(place)
    , route_(std::move(route))
    , login_(std::move(login))
    , polledAt_(nowMs)
{
    if (!login_) {
        connect(nowMs);
    }
}

bool XwisHost::inOwnChannel() const
{
    return login_ && login_->state() == WolChat::State::Ready && !login_->loggingOff() &&
           sameName(login_->session().channel(), nick_ + "'s_game");
}

bool XwisHost::hosting() const
{
    return login_ ? inOwnChannel() : session_ && session_->state() == XwisHostSession::State::Hosting;
}

// On the menus' login: the channel asked for (again 30 s after a refusal), then the record as its
// topic whenever it changed. That login lost, or never answering, a login of our own from then on.
void XwisHost::pollLogin(std::uint32_t nowMs)
{
    login_->poll(nowMs);
    const auto state = login_->state();
    if (state == WolChat::State::Failed || state == WolChat::State::Closed) {
        log_.push_back("XWIS: the login ended" + (login_->error().empty() ? std::string() : " (" + login_->error() + ")") +
                       "; the game logs in by itself");
        login_.reset();
        connect(nowMs);
        return;
    }
    if (state != WolChat::State::Ready || login_->loggingOff()) {
        return;
    }
    WolChatSession& s = login_->session();
    if (inOwnChannel()) {
        if (const std::string topic = xwisGameTopic(record_); !record_.empty() && topic != topicSent_ && s.requestGameTopic(topic)) {
            topicSent_ = topic;
        }
    } else if (s.joining() && askedAt_) {
        if (nowMs - *askedAt_ > kXwisChatTimeoutMs) {
            login_->logOff(nowMs); // (then a login of our own, once it has closed)
        }
    } else if (!askedAt_ || nowMs - *askedAt_ > kRetryMs) {
        s.giveUpJoin(); // (a lobby's or another game's, asked for before this one)
        if (s.requestGameCreate(place_)) {
            askedAt_ = nowMs;
            topicSent_.clear();
        }
    }
    login_->poll(nowMs); // (what was asked for sent now)
}

std::vector<std::string> XwisHost::takeLog()
{
    keepLog();
    return std::exchange(log_, {});
}

// The connection's route lines, kept (the last few: a host nobody reads keeps retrying).
void XwisHost::keepLog()
{
    if (!socket_) {
        return;
    }
    for (auto& line : socket_->takeLog()) {
        log_.push_back(std::move(line));
    }
    if (log_.size() > 16) {
        log_.erase(log_.begin(), log_.end() - 16);
    }
}

XwisHost::~XwisHost()
{
    stop();
}

// Starts over: a new socket and session (the record re-posted once in the channel); retries in 30 s.
void XwisHost::connect(std::uint32_t nowMs)
{
    keepLog();
    socket_.reset();
    session_.reset();
    send_.clear();
    retryAt_ = nowMs + kRetryMs;
    loginStartedAt_ = nowMs;
    socket_.emplace(nick_, password_, nowMs, route_);
    if (socket_->state() == net::TcpSocket::State::Failed) {
        error_ = socket_->error();
        return;
    }
    session_.emplace(nick_, password_, place_);
    if (!record_.empty()) {
        session_->setRecord(record_);
    }
}

void XwisHost::setRecord(std::span<const std::uint8_t> record)
{
    record_.assign(record.begin(), record.end());
    if (session_) {
        session_->setRecord(record_);
    }
}

void XwisHost::flush()
{
    const bool open = socket_ && socket_->state() == net::TcpSocket::State::Connected;
    detail::sendLines(session_->takeOutgoing(), send_, open ? &*socket_ : nullptr);
}

// A broken connection or failed session waits for retryAt_ and reconnects; otherwise sends and
// receives lines.
void XwisHost::poll(std::uint32_t nowMs)
{
    if (stopped_) {
        return;
    }
    polledAt_ = nowMs;
    if (login_) {
        pollLogin(nowMs);
        return;
    }
    if (socket_ && session_) {
        if (socket_->poll(nowMs)) {
            retryAt_ = nowMs + kRetryMs; // (counted from the chat server's connection)
            loginStartedAt_ = nowMs;
        }
        if (socket_->asking()) {
            return;
        }
        if (socket_->state() == net::TcpSocket::State::Failed && error_ != socket_->error()) {
            error_ = socket_->error();
        }
        const auto s = session_->state();
        const auto open = socket_->state();
        if ((s == XwisHostSession::State::LoggingIn || s == XwisHostSession::State::Joining) &&
            (open == net::TcpSocket::State::Connecting || open == net::TcpSocket::State::Connected) &&
            nowMs - loginStartedAt_ > kXwisChatTimeoutMs) {
            // Not in its channel in time (the connection or the login stalled): dropped, and
            // tried again in 30 s.
            keepLog();
            socket_.reset();
            session_.reset();
            send_.clear();
            error_ = "timed out";
            retryAt_ = nowMs + kRetryMs;
            return;
        }
    }
    const bool broken = !socket_ || !session_ || socket_->state() == net::TcpSocket::State::Failed ||
                        socket_->state() == net::TcpSocket::State::Closed || session_->state() == XwisHostSession::State::Failed;
    if (broken) {
        if (session_ && session_->state() == XwisHostSession::State::Failed && error_ != session_->error()) {
            error_ = session_->error();
        }
        // Signed difference, so the clock wrapping doesn't matter.
        if (static_cast<std::int32_t>(nowMs - retryAt_) >= 0) {
            connect(nowMs);
        }
        return;
    }
    if (socket_->state() == net::TcpSocket::State::Connecting) {
        return;
    }
    flush();
    std::uint8_t buffer[4096];
    while (const auto got = socket_->receive(buffer)) {
        session_->receive(std::span(buffer, *got));
    }
    flush();
    if (session_->state() == XwisHostSession::State::Failed) {
        retryAt_ = nowMs + kRetryMs;
    }
}

void XwisHost::stop()
{
    if (stopped_) {
        return;
    }
    stopped_ = true;
    if (login_) {
        // The channel left; the login goes on.
        if (inOwnChannel() && login_->session().requestChannelLeave()) {
            login_->poll(polledAt_);
        }
        login_.reset();
        return;
    }
    if (socket_ && session_ && socket_->state() == net::TcpSocket::State::Connected) {
        session_->quit();
        flush();
    }
    socket_.reset();
    session_.reset();
}

} // namespace nox::lobby
