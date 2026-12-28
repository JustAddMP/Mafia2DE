// Empire Bay Free Ride server. No game assets, graphical interface or launcher required.
#include "game/bay_sync.h"
#include "net/dedicated.h"
#include "server/storage.h"
#include "net/discovery.h"
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <thread>
#include <windows.h>

namespace {
std::atomic<bool> stopping{false};
BOOL WINAPI Stop(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stopping.store(true);
    return TRUE;
}
bool Number(std::string_view text, int& n, int min, int max) {
    const auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, n);
    return result.ec == std::errc{} && result.ptr == end && n >= min && n <= max;
}
}

int main(int argc, char** argv) {
    using namespace mc;
    using namespace std::chrono;
    int port = GetGameInfo().defaultPort;
    int part = 0;
    std::string profile;
    bool lan = false;
    bool pipe = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--lan") lan = true;
        else if (arg == "--stdin") pipe = true;
        else if (arg == "--persist" && i + 1 < argc && *argv[i + 1]) profile = argv[++i];
        else if (arg == "--port" && i + 1 < argc && Number(argv[++i], port, 0, 65535)) continue;
        else if (arg == "--part" && i + 1 < argc && Number(argv[++i], part, 1, 6)) continue;
        else {
            std::cerr << "Mafia2Server [--port 0..65535] [--part 1..6] [--lan] [--persist NAME] [--stdin]\n"
                         "Loopback only by default. Set MAFIA2COOP_SERVER_PASSWORD to require a password.\n";
            return arg == "--help" ? 0 : 2;
        }
    }
    if (pipe && GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE) {
        std::cerr << "--stdin requires a supervising process with a pipe\n";
        return 2;
    }
    auto config = net::NativeConfig("Empire Bay");
    config.maxPlayers = game::bay::kDedicatedCapacity;
    if (const char* password = std::getenv("MAFIA2COOP_SERVER_PASSWORD")) config.password = password;
    game::bay::Storage storage;
    game::bay::Parking parking{};
    if (!profile.empty() && !storage.Open(profile, part, parking)) {
        std::cerr << "Invalid, unreadable or busy parking profile\n";
        return 2;
    }
    if (!part) part = 1;
    game::bay::Sync sync;
    net::Dedicated server(config, lan);
    sync.Attach(server.session, static_cast<uint8_t>(part), profile.empty() ? nullptr : &parking);
    if (!server.Start(static_cast<uint16_t>(port), 0)) {
        std::cerr << "Unable to host Free Ride. " << server.session.LastError() << '\n';
        return 1;
    }
    if (!profile.empty() && !storage.Save(sync.View())) {
        std::cerr << "Failed to initialize the parking profile\n";
        server.Stop();
        return 1;
    }
    double nextSave = 0;
    SetConsoleCtrlHandler(Stop, TRUE);
    net::Discovery discovery;
    if (lan) discovery.Open(true, server.Port(), "mafia2-de", "Empire Bay", GetGameInfo().modVersion,
                            game::bay::kSlots, "Free Ride");
    std::cout << "READY " << server.Port() << " " << (lan ? "LAN" : "LOOPBACK") << " " << part << std::endl;
    while (!stopping.load()) {
        if (pipe) {
            DWORD count = 0;
            if (!PeekNamedPipe(GetStdHandle(STD_INPUT_HANDLE), nullptr, 0, nullptr, &count, nullptr) || count) break;
        }
        const double now = duration<double>(steady_clock::now().time_since_epoch()).count();
        sync.SetClock(now);
        server.Poll();
        sync.Tick(server.session, now, {});
        server.session.Flush();
        if (!profile.empty() && now >= nextSave) {
            nextSave = now + 1;
            if (!storage.Save(sync.View())) {
                std::cerr << "Failed to save the parking profile\n";
                server.Stop();
                return 1;
            }
        }
        if (lan) discovery.Poll(static_cast<int>(server.session.Players().size()) - 1);
        std::this_thread::sleep_for(milliseconds(2));
    }
    for (net::PlayerId i = 0; i < game::bay::kSlots; ++i) sync.Drop(i);
    server.Stop();
    if (!profile.empty() && !storage.Save(sync.View())) {
        std::cerr << "Failed to save the parking profile during shutdown\n";
        return 1;
    }
    return 0;
}
