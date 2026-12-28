// Production transport, server policy, player samples, two stock proxy slots and local script mailbox.
#include "game/bay_sync.h"
#include "game/freeride.h"
#include <iostream>
#include "net/dedicated.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#include <windows.h>

using namespace mc;
using namespace game::bay;
using namespace net;
#define CHECK(x) do { if (!(x)) { std::printf("failed line %d: %s\n", __LINE__, #x); return 1; } } while (false)

int main(int argc, char** argv) {
    const auto sample = Mailbox::Decode("42 5 1 10 20 30 0 1 0 0 0 0 101 OK", 42);
    CHECK(sample && sample->seat == 1 && sample->part == 5);
    CHECK(!Mailbox::Decode("41 5 1 10 20 30 0 1 0 0 0 0 101 OK", 42));
    CHECK(!Mailbox::Decode("42 5 1 10 20 30 0 1 0", 42));
    CHECK(!Mailbox::Decode("42 5 1 10 20 30 0 1 0 0 0 0 101 OK extra", 42));
    CHECK(!Mailbox::Decode("42 5 1 nan 20 30 0 1 0 0 0 0 101 OK", 42));
    CHECK(!Mailbox::Decode("42 5 7 10 20 30 0 1 0 0 0 0 101 OK", 42));
    CHECK(!Mailbox::Decode("42 1 1 0 0 0 0 1 0 3 0 0 101 OK", 42));
    CHECK(!Mailbox::Decode("42 1 0 0 0 0 0 1 0 1 0 0 101 OK", 42));
    CHECK(!Mailbox::Decode("42 1 0 0 0 0 0 1 0 0 2 0 101 OK", 42));
    const auto passenger = Mailbox::Decode("42 1 2 0 0 0 0 1 0 2 0 0 101 OK", 42, 1);
    CHECK(passenger && passenger->vehicle == 3);
    auto held = Mailbox::Decode("42 1 0 0 0 0 0 1 0 0 0 4 101 OK", 42);
    CHECK(held && held->weapon == 4);
    held->weapon = 255;
    CHECK(!Valid(*held));
    auto unknown = Mailbox::Decode("42 1 0 0 0 0 0 1 0 0 0 255 101 OK", 42);
    CHECK(unknown && !unknown->weapon);
    CHECK(!Mailbox::Decode("42 1 1 0 0 0 0 1 0 0 0 0 102 OK", 42));
    CHECK(!Mailbox::Decode("42 1 2 0 0 0 0 1 0 2 0 0 90 OK", 42));
    Mailbox box;
    auto base = std::string("out/bridge-test-") + std::to_string(GetCurrentProcessId());
    box.Configure(base);
    box.Reset();
    CHECK(box.Publish(0, {}));
    CHECK(!box.Publish(0, {}));
    { std::ofstream out(base + ".out"); out << "1 5 1 10 20 30 0 1 0 0 0 0 101 OK"; }
    CHECK(!box.Read(0));
    { std::ofstream out(base + ".out", std::ios::app); out << '\n'; }
    CHECK(box.Read(0.1) && !box.Read(0.2));
    box.Reset();

    UdpOptions opt;
    opt.loopbackOnly = true;
    UdpTransport a(opt), b(opt), c(opt);
    auto cfg = NativeConfig("Test");
    cfg.maxPlayers = kSlots;
    const bool remote = argc == 3 && std::string(argv[1]) == "--bridge";
    if (remote) cfg.password = "server-fixture";
    Session host(a, cfg), one(b, cfg), two(c, cfg);
    Sync server, client, newcomer;
    server.Attach(host);
    client.Attach(one);
    newcomer.Attach(two);
    if (!remote) CHECK(host.Host(0));
    const std::string address = remote ? argv[2] : "127.0.0.1:" + std::to_string(a.BoundPort());
    double now = 1;
    auto until = [&](auto done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (!done() && std::chrono::steady_clock::now() < end) {
            server.SetClock(now);
            client.SetClock(now);
            newcomer.SetClock(now);
            host.Poll(); one.Poll(); two.Poll();
            server.Tick(host, now, {}); client.Tick(one, now, {}); newcomer.Tick(two, now, {});
            host.Flush(); one.Flush(); two.Flush();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            now += 0.002;
        }
        return done();
    };
    if (remote || (argc == 2 && std::string(argv[1]) == "--bridge")) {
        if (remote) CHECK(host.Join(address) && until([&] { return host.IsActive(); }));
        CHECK(one.Join(address) && until([&] { return one.IsActive(); }));
        CHECK(two.Join(address) && until([&] { return two.IsActive(); }));
        Mailbox files[3];
        Sync* adapters[] = {&server, &client, &newcomer};
        Session* peers[] = {&host, &one, &two};
        for (PlayerId id = 0; id < 3; ++id) {
            CHECK(DedicatedRoom(*peers[id]) == remote);
            CHECK(ActorSlot(*peers[id], peers[id]->LocalId()) == id);
            const auto path = "out/bay-fixture-" + std::to_string(id);
            std::vector<uint8_t> chunk;
            CHECK(game::freeride::BuildChunk(13417, chunk, nullptr, path));
            std::ofstream out(path + ".luac", std::ios::binary);
            CHECK(out.write(reinterpret_cast<const char*>(chunk.data()), chunk.size()));
            files[id].Configure(path);
            files[id].Reset();
            CHECK(files[id].Publish(id, {}));
        }
        std::cout << "READY" << std::endl;
        std::string line;
        while (std::getline(std::cin, line) && line == "step") {
            now += 0.05;
            for (PlayerId id = 0; id < 3; ++id) {
                auto& peer = *peers[id];
                auto& adapter = *adapters[id];
                adapter.SetClock(now);
                peer.Poll();
                adapter.Tick(peer, now, files[id].Read(now));
                peer.Flush();
                files[id].Publish(ActorSlot(peer, peer.LocalId()), adapter.View());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            std::cout << "OK" << std::endl;
        }
        for (auto& file : files) file.Reset();
        return 0;
    }
    server.Tick(host, now, sample);
    CHECK(server.View().part == 5 && server.View().actors[0]->seat == 1);
    CHECK(one.Join(address) && until([&] { return one.IsActive(); }));
    Sample foot;
    foot.pos = {11, 22, 33};
    client.Tick(one, now, foot);
    CHECK(until([&] { return client.View().actors[1] && client.View().part == 5; }));
    CHECK(client.View().actors[1]->pos == foot.pos && client.View().actors[0]->seat == 1);
    CHECK(two.Join(address) && until([&] { return two.IsActive() && newcomer.View().actors[1]; }));
    CHECK(Mailbox::Encode(7, 2, newcomer.View()) == "7 5 2 10 20 30 0 1 0 1 1 0 0 0 101 0 1 11 22 33 0 1 0 0 0 0 0 0 101 0\n");
    ByteWriter forged;
    WriteInput(forged, 1, *sample);
    CHECK(one.Broadcast(kFrame, forged.Span(), Reliability::Unreliable));
    CHECK(one.SendToHost(kInput, forged.Span(), Reliability::Unreliable));  // stale sequence
    foot.pos[0] = 4000;
    client.Tick(one, now, foot);
    newcomer.Tick(two, now, sample);
    CHECK(until([&] { return client.View().actors[2].has_value(); }));
    CHECK(server.View().actors[1]->pos[0] == 11 && server.View().part == 5);
    auto ride = *sample;
    ride.seat = 2;
    ride.vehicle = 1;
    ride.pos[0] = 9000;  // a rider cannot supply a transform
    client.Tick(one, now, ride);
    CHECK(until([&] { return newcomer.View().actors[1]->seat == 2; }));
    CHECK(server.View().actors[1]->pos == sample->pos);
    newcomer.Tick(two, now, ride);  // same seat
    foot.pos[0] = 11;
    foot.stealth = 1;
    server.Tick(host, now, sample);
    CHECK(until([&] { return server.View().actors[2]->seat == 1 && client.View().actors[1]->seat == 2; }));
    auto car = *sample;
    car.pos[0] += 4;
    server.Tick(host, now, car);
    CHECK(until([&] { return newcomer.View().actors[1]->pos == car.pos; }));
    CHECK(server.View().actors[2]->vehicle == 3);
    ride.seat = 3;
    newcomer.Tick(two, now, ride);
    CHECK(until([&] { return client.View().actors[2]->seat == 3; }));
    ride.seat = 1;
    newcomer.Tick(two, now, ride);  // cannot take over a driver's car
    client.Tick(one, now, foot);
    CHECK(until([&] { return newcomer.View().actors[1]->stealth == 1; }));
    CHECK(server.View().actors[2]->seat == 3);
    ride.seat = 2;
    newcomer.Tick(two, now, ride);  // vacated seat can be claimed
    CHECK(until([&] { return client.View().actors[2]->seat == 2; }));
    server.Tick(host, now, foot);  // driver left the vehicle
    CHECK(until([&] { return !client.View().actors[2]->vehicle; }));
    CHECK(!server.View().actors[2]->seat);
    server.Tick(host, now, sample);
    CHECK(until([&] { return client.View().actors[0]->seat == 1; }));
    client.Tick(one, now, sample);
    CHECK(until([&] { return newcomer.View().actors[1]->seat == 1; }));
    ride.vehicle = 2;
    newcomer.Tick(two, now, ride);
    CHECK(until([&] { return client.View().actors[2]->vehicle == 2; }));
    CHECK(host.Kick(1));
    CHECK(until([&] { return !newcomer.View().actors[1] && !newcomer.View().actors[2]->vehicle; }));
    CHECK(host.Kick(2));
    CHECK(until([&] { return !server.View().actors[2]; }));
    now += kTimeout + 1;
    server.Tick(host, now, {});
    CHECK(!server.View().actors[0] && !server.View().actors[1] && !server.View().part);
    std::puts("PASS Free Ride mailbox, host and two guests, avatar and car frames, preset, late join and stale input");
}
