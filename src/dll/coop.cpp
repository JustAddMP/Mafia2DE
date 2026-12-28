#include "dll/coop.h"

#include "core/log.h"
#include "game/bay_sync.h"
#include <chrono>

#include <windows.h>

#include <deque>
#include <memory>
#include <cstdlib>
#include <utility>
#include "net/dedicated.h"
#include "net/discovery.h"

namespace mc {
namespace {

constexpr char kNotYet[] = "Use JOIN BY IP for Free Ride. Steam invitations are unavailable.";

struct State {
    std::deque<Coop::Notice> notices;
    std::string name;         // CO-OP SETTINGS > NAME (memory only)
    std::string lastAddress;  // JOIN BY IP prefill
    std::string password, joinPassword;
    std::unique_ptr<net::UdpTransport> socket;
    game::bay::Sync sync;
    uint32_t starts = 0;
    bool sampling = false;
    std::unique_ptr<net::Session> session;
    std::unique_ptr<net::Discovery> browser;
    net::Lobby lobby;
    bool prompt = false;
    uint16_t port = 27961;
    int lobbyMode = 0;
};

State& S() {
    static State* s = new State;
    return *s;
}

void NotAvailable(const char* what) {
    MC_LOG_INFO("coop: %s pressed: not available yet (menu-only build)", what);
    if (S().notices.size() >= 4) S().notices.pop_front();
    S().notices.push_back({"CO-OP", kNotYet, false});
}

std::string WindowsUser() {
    wchar_t buf[128] = {};
    DWORD n = 128;
    if (!GetUserNameW(buf, &n)) return "Player";
    char out[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof(out), nullptr, nullptr);
    return out[0] ? out : "Player";
}

}  // namespace

namespace {
void Stop() {
    auto& s = S();
    game::bay::Channel().Reset();
    s.sampling = false;
    s.browser.reset();
    s.lobby.Detach();
    if (s.session) s.session->Leave();
    s.session.reset();
    s.socket.reset();
    s.prompt = false;
}

void Begin(bool host, bool solo = false) {
    auto& s = S();
    Stop();
    net::UdpOptions opt;
    opt.defaultPort = GetGameInfo().defaultPort;
    opt.loopbackOnly = solo || std::getenv("MAFIA2COOP_LOOPBACK") != nullptr;
    s.socket = std::make_unique<net::UdpTransport>(opt);
    auto cfg = net::NativeConfig(Coop::EffectiveName());
    cfg.password = host ? s.password : s.joinPassword;
    cfg.privateHost = solo;
    cfg.maxPlayers = game::bay::kSlots;
    s.session = std::make_unique<net::Session>(*s.socket, cfg);
    s.sync.Attach(*s.session);
    s.lobby.Attach(*s.session);
    s.lobby.onStart = [](int mode) {
        if (mode != 0) return;
        auto& state = S();
        ++state.starts;
        state.notices.push_back({"FREE RIDE", "Select FREE RIDE on the game's main menu. Keep this session connected.", false});
    };
    if (!(host ? s.session->Host(solo ? 0 : s.port) : s.session->Join(s.lastAddress))) {
        s.notices.push_back({"CO-OP", s.session->LastError(), true});
        Stop();
        return;
    }
    if (host && !solo) {
        s.browser = std::make_unique<net::Discovery>();
        s.browser->Open(!opt.loopbackOnly, s.socket->BoundPort(), "mafia2-de", "Mafia II Lobby",
                        GetGameInfo().modVersion, cfg.maxPlayers, "Lobby");
    }
}
}

void Coop::Init() {
    auto& s = S();
    if (auto value = std::getenv("MAFIA2COOP_PORT")) {
        char* end = nullptr;
        long port = std::strtol(value, &end, 10);
        if (*value && !*end && port >= 0 && port <= 65535) s.port = static_cast<uint16_t>(port);
    }
    if (auto name = std::getenv("MAFIA2COOP_NAME")) s.name = name;
    if (auto pw = std::getenv("MAFIA2COOP_PASSWORD")) s.password = s.joinPassword = pw;
    if (auto address = std::getenv("MAFIA2COOP_JOIN")) JoinAddress(address);
    else if (std::getenv("MAFIA2COOP_HOST")) Host();
    else Begin(true, true);
}
void Coop::Tick(float) {
    auto& s = S();
    if (!s.session) return;
    using namespace std::chrono;
    const double now = duration<double>(steady_clock::now().time_since_epoch()).count();
    s.sync.SetClock(now);
    s.session->Poll();
    if (s.session->State() == net::SessionState::Disconnected) {
        if (s.session->NeedsPassword()) {
            if (!s.prompt) s.prompt = true;
            s.lobby.Detach();
            s.session.reset();
            s.socket.reset();
        } else {
            s.notices.push_back({"CO-OP", s.session->LastError(), true});
            Leave();
        }
        return;
    }
    auto& channel = game::bay::Channel();
    const auto sample = channel.Read(now);
    if (sample && !s.sampling) {
        s.sampling = true;
        MC_LOG_INFO("freeride: first local script sample received, preset %u", unsigned(sample->part));
    }
    s.sync.Tick(*s.session, now, sample);
    if (s.session->IsActive()) channel.Publish(game::bay::ActorSlot(*s.session, s.session->LocalId()), s.sync.View());
    if (s.session->IsHost()) s.lobby.SetInGame(s.sync.View().part != 0, 0);
    s.lobby.Tick();
    s.session->Flush();
    if (s.browser) s.browser->Poll(static_cast<int>(s.session->Players().size()));
}
void Coop::Host() { Begin(true); }
void Coop::JoinAddress(const std::string& address) {
    if (S().lastAddress != address && !S().lastAddress.empty()) S().joinPassword.clear();
    S().lastAddress = address;
    Begin(false);
}
void Coop::Leave() { Begin(true, true); }
bool Coop::InviteFriends() {
    NotAvailable("INVITE FRIENDS");
    return false;
}
bool Coop::OpenSteamFriends() {
    NotAvailable("STEAM FRIENDS LIST");
    return false;
}

Coop::FriendList Coop::GetFriends() { return {}; }
void Coop::RefreshFriends() { MC_LOG_INFO("coop: JOIN FRIEND refresh (nothing to scan in this build)"); }
bool Coop::JoinFriend(uint64_t) {
    NotAvailable("JOIN FRIEND");
    return false;
}
void Coop::SetPassword(const std::string& password) {
    S().password = password;
    if (S().session && S().session->IsHost()) S().session->SetPassword(password);
}
bool Coop::PopPasswordPrompt() { return std::exchange(S().prompt, false); }
void Coop::RetryWithPassword(const std::string& pw) { S().joinPassword = pw; Begin(false); }
bool Coop::Kick(uint8_t id, bool ban) {
    return S().session && (ban ? S().session->KickAndBan(id) : S().session->Kick(id));
}
void Coop::SetReady(bool ready) { S().lobby.SetReady(ready); }
void Coop::SetLobbyMode(int mode) { S().lobbyMode = mode; }
bool Coop::StartGame(bool force) {
    return S().session && S().lobby.Start(0, force);
}
bool Coop::JoinRunningGame() {
    auto& s = S();
    if (!s.session || !s.lobby.InGame()) return false;
    s.notices.push_back({"FREE RIDE", "Select FREE RIDE on the game's main menu to enter the shared world.", false});
    return true;
}
bool Coop::PopOpenLobby() { return false; }

std::string Coop::Name() { return S().name; }
std::string Coop::EffectiveName() { return S().name.empty() ? WindowsUser() : S().name; }
void Coop::SetName(const std::string& name) {
    S().name = name;
    MC_LOG_INFO("coop: name set to '%s' (memory only)", name.c_str());
}

Coop::Info Coop::GetInfo() {
    Info i;
    i.lastAddress = S().lastAddress;
    i.passwordSet = !S().password.empty();
    i.lobbyMode = S().lobbyMode;
    i.starts = S().starts;
    auto& s = S();
    if (!s.session || s.session->IsPrivate()) return i;
    auto& session = *s.session;
    i.phase = session.IsHost() ? Phase::Hosting : session.IsActive() ? Phase::Connected : Phase::Joining;
    i.port = s.socket->BoundPort();
    i.target = session.IsHost() ? "" : s.lastAddress;
    i.hostInGame = s.lobby.InGame();
    i.hostGameMode = i.hostInGame ? 0 : -1;
    i.allReady = s.lobby.AllReady();
    i.ready = s.lobby.Ready(session.LocalId());
    i.reconnecting = session.IsReconnecting();
    for (const auto& player : session.Players()) {
        const auto slot = game::bay::ActorSlot(session, player.id);
        if (slot >= game::bay::kSlots) continue;
        PlayerRow row;
        row.id = player.id;
        row.name = player.name;
        row.host = player.id == net::kHostPlayer;
        row.you = player.id == session.LocalId();
        row.ready = s.lobby.Ready(player.id);
        {
            const auto& actor = s.sync.View().actors[slot];
            row.character = !actor ? "WAITING" : actor->seat == 1 ? "DRIVER" : actor->seat == 5 ? "VEHICLE" :
                            actor->seat ? "PASSENGER" : actor->stealth ? "STEALTH" : "ON FOOT";
        }
        row.pingMs = static_cast<int>(player.rttMs);
        i.players.push_back(row);
    }
    return i;
}

bool Coop::PopNotice(Notice* out) {
    if (S().notices.empty()) return false;
    *out = S().notices.front();
    S().notices.pop_front();
    return true;
}

}  // namespace mc
