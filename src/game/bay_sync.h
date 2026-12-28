#pragma once
#include "net/server_world.h"
#include <optional>
#include <string>

namespace mc::game::bay {

// Free Ride has two named people and two cars available for displaying the other players.
constexpr int kSlots = 3;
constexpr int kDedicatedCapacity = kSlots + 1;  // Core also reserves player zero for the server.
// Embedded sessions have at most three members. Only the dedicated host advertises four.
inline bool DedicatedRoom(const net::Session& session) {
    return session.Config().maxPlayers == kDedicatedCapacity;
}
inline net::PlayerId ActorSlot(const net::Session& session, net::PlayerId id) {
    if (!DedicatedRoom(session)) return id;
    return id == net::kHostPlayer ? net::kNoPlayer : static_cast<net::PlayerId>(id - 1);
}
constexpr uint16_t kInput = 0x0110, kFrame = 0x0111;
constexpr double kTimeout = 2.5;

struct Sample {
    uint8_t part = 1;  // native Free Ride part, 1..6
    uint8_t seat = 0;  // 0 on foot, 1..4 native seat, 5 car with no seat reading
    uint8_t vehicle = 0;  // driver ID + 1 in snapshots. Zero requests a private proxy for this sender.
    uint8_t stealth = 0;
    uint8_t weapon = 0;  // selected built-in inventory ID, zero means holstered
    uint8_t motor = 101;  // driver-reported damage percent, 101 if unavailable
    std::array<float, 3> pos{}, dir{0, 1, 0};
};

// Parking survives the driver. Only position, direction and engine condition are serialized.
using Parking = std::array<std::optional<Sample>, kSlots>;
void WriteParking(net::ByteWriter& w, const Parking& parking);
bool ReadParking(net::ByteReader& r, Parking& parking);

struct Scene {
    Parking parked{};
    uint8_t part = 0;  // no host in the world yet
    std::array<std::optional<Sample>, kSlots> actors{};
};

bool Valid(const Sample& s);
void WriteInput(net::ByteWriter& w, uint32_t seq, const Sample& s);

class Sync {
    net::authority::BasicWorld<kSlots> world_;
    Scene scene_;
    std::array<double, kSlots> last_{}, credit_{};
    uint32_t inputSeq_ = 0, frameSeq_ = 0;
    double clock_ = 0, sendAt_ = 0, received_ = -1;
    bool dirty_ = false;
    uint8_t serverPart_ = 0;
    bool parking_ = false;
    bool Input(net::PlayerId id, net::ByteReader& r);
    void RefreshPassengers(net::PlayerId driver);
    void Frame(net::ByteReader& r, bool dedicated);
public:
    void Attach(net::Session& session, uint8_t serverPart = 0, const Parking* parking = nullptr);
    void Drop(net::PlayerId id);
    void Tick(net::Session& session, double now, const std::optional<Sample>& local);
    const Scene& View() const { return scene_; }
    void SetClock(double now) { clock_ = now; }  // call before Poll on the session thread
};

// One command outstanding. The native side publishes a complete numeric snapshot atomically.
// The mission echoes its command token, so incomplete writes, repeats and old sessions cannot advance the world.
class Mailbox {
    std::string base_;
    net::PlayerId local_ = 0;
    unsigned token_ = 0;
    double pollAt_ = 0;
    bool pending_ = false;
public:
    void Configure(std::string path) { base_ = std::move(path); }
    const std::string& Path() const { return base_; }
    void Reset();
    std::optional<Sample> Read(double now);
    bool Publish(net::PlayerId local, const Scene& scene);
    static std::optional<Sample> Decode(const std::string& line, unsigned token, net::PlayerId local = 0);
    static std::string Encode(unsigned token, net::PlayerId local, const Scene& scene);
};
Mailbox& Channel();

}  // namespace mc::game::bay
