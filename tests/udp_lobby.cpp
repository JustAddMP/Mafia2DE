#include "dll/coop.h"
#include "net/dedicated.h"
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <thread>
using namespace mc;
using namespace mc::net;

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "failed at line %d\n", __LINE__); return 1; } } while (0)
int main() {
    _putenv_s("MAFIA2COOP_PORT", "0");
    _putenv_s("MAFIA2COOP_LOOPBACK", "1");
    _putenv_s("MAFIA2COOP_JOIN", "");
    _putenv_s("MAFIA2COOP_HOST", "");
    Coop::Init();
    CHECK(Coop::GetInfo().phase == Coop::Phase::Idle);
    Coop::SetPassword("local-test");
    Coop::Host();
    const auto info = Coop::GetInfo();
    CHECK(info.phase == Coop::Phase::Hosting && info.port > 0);
    UdpTransport socket;
    auto cfg = NativeConfig("Guest");
    cfg.password = "local-test";
    Session guest(socket, cfg);
    Lobby lobby;
    lobby.Attach(guest);
    auto until = [&](auto ready) {
        for (int i=0; i<1500 && !ready(); ++i) {
            Coop::Tick(0.001f);
            guest.Poll();
            guest.Flush();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return ready();
    };
    CHECK(guest.Join("127.0.0.1:" + std::to_string(info.port)));
    CHECK(until([&] { return guest.IsActive() && Coop::GetInfo().players.size() == 2; }));
    CHECK(!Coop::GetInfo().allReady);
    lobby.SetReady(true);
    CHECK(until([&] { return Coop::GetInfo().allReady; }));
    CHECK(Coop::Kick(guest.LocalId(), false));
    CHECK(until([&] { return guest.State() == SessionState::Disconnected; }));
    Coop::Leave();
    CHECK(Coop::GetInfo().phase == Coop::Phase::Idle);
    std::puts("PASS private startup, authenticated guest, ready, kick and return to solo");
}
