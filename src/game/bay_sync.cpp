#include "game/bay_sync.h"
#include "net/lobby.h"
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <windows.h>

namespace mc::game::bay {
using namespace net;

// Stock numeric selections observed in mission scripts. Never accept arbitrary inventory IDs.
static bool KnownWeapon(unsigned id) {
    switch (id) {
    case 0: case 1: case 4: case 5: case 6: case 18: case 19: case 20:
    case 21: case 22: case 23: case 25: case 32: case 38: case 56: return true;
    default: return false;
    }
}

bool Valid(const Sample& s) {
    if (!KnownWeapon(s.weapon) || (s.seat && s.weapon)) return false;
    if (s.motor > 101 || (s.seat != 1 && s.motor != 101)) return false;
    if (s.part < 1 || s.part > 6 || s.seat > 5) return false;
    if (s.vehicle > kSlots || (!s.seat && s.vehicle) || s.stealth > 1 || (s.seat && s.stealth)) return false;
    for (auto v : s.pos) if (!(std::abs(v) <= 10000)) return false;
    double len = 0;
    for (auto v : s.dir) len += v * v;
    return len > 0.25 && len < 2.25;
}

static void WriteSample(ByteWriter& w, const Sample& s) {
    w.U8(s.part);
    w.U8(s.seat);
    w.U8(s.vehicle);
    w.U8(s.stealth);
    w.U8(s.weapon);
    w.U8(s.motor);
    for (auto v : s.pos) w.F32(v);
    for (auto v : s.dir) w.F32(v);
}

static bool ReadSample(ByteReader& r, Sample& s) {
    s.part = r.U8();
    s.seat = r.U8();
    s.vehicle = r.U8();
    s.stealth = r.U8();
    s.weapon = r.U8();
    s.motor = r.U8();
    for (auto& v : s.pos) v = r.F32();
    for (auto& v : s.dir) v = r.F32();
    return r.Ok() && Valid(s);
}

void WriteParking(ByteWriter& w, const Parking& parking) {
    for (const auto& car : parking) {
        w.Bool(car.has_value());
        if (!car) continue;
        w.U8(car->motor);
        for (auto v : car->pos) w.F32(v);
        for (auto v : car->dir) w.F32(v);
    }
}

bool ReadParking(ByteReader& r, Parking& parking) {
    Parking draft{};
    for (auto& slot : draft) {
        const auto present = r.U8();
        if (!present) continue;
        if (present != 1) return false;
        auto& car = slot.emplace();
        car.seat = 1;
        car.motor = r.U8();
        for (auto& v : car.pos) v = r.F32();
        for (auto& v : car.dir) v = r.F32();
        if (!Valid(car)) return false;
    }
    if (!r.Ok()) return false;
    parking = draft;
    return true;
}

void WriteInput(ByteWriter& w, uint32_t seq, const Sample& s) {
    w.U32(seq);
    WriteSample(w, s);
}

bool Sync::Input(PlayerId id, ByteReader& r) {
    const auto seq = r.U32();
    Sample next;
    if (id >= kSlots || !ReadSample(r, next) || !r.AtEnd()) return false;
    const auto distance = [](const auto& a, const auto& b) {
        return std::hypot(double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]);
    };
    const auto& old = scene_.actors[id];
    const bool riding = next.seat >= 2 && next.seat <= 4;
    if (riding) {
        if (!next.vehicle || next.vehicle == id + 1) return false;
        const auto& driver = scene_.actors[next.vehicle - 1];
        if (!driver || driver->seat != 1 || clock_ - last_[next.vehicle - 1] > kTimeout) return false;
        // Only a nearby existing actor can board. A passenger never steers the vehicle.
        if (!old || (old->vehicle != next.vehicle && distance(old->pos, driver->pos) > 6)) return false;
        next.pos = driver->pos;
        next.dir = driver->dir;
    } else if (next.seat) {
        if (next.vehicle) return false;  // no takeover of another driver's proxy
        next.vehicle = id + 1;
    }
    const double elapsed = std::clamp(clock_ - last_[id], 0.0, 0.5);
    const double budget = credit_[id] + elapsed * (next.seat || (old && old->seat) ? 120 : 24);
    const double step = old ? distance(old->pos, next.pos) : 0;
    if (!riding && step > budget) return false;

    auto draft = world_;
    draft.Connect(id);
    // The scene tracks every driver update. Core's last passenger sample can lag the current car.
    const auto* prev = draft.Find(id);
    const double carried = prev->positioned && old ? distance(prev->position, old->pos) : 0;
    if (!draft.Move(id, seq, next.pos, static_cast<float>(budget + carried + (riding ? 6 : 0)))) return false;
    if (next.seat) {
        if (!draft.Claim(id, next.vehicle, next.seat)) return false;
    } else draft.Release(id);
    credit_[id] = old ? std::clamp(budget - step, 0.0, 12.0) : 12.0;
    last_[id] = clock_;
    world_ = draft;
    if (parking_) {
        if (next.seat == 1 || next.seat == 5) scene_.parked[id].reset();
        else if (old && old->seat == 1) scene_.parked[id] = old;
    }
    scene_.actors[id] = next;
    RefreshPassengers(id);
    if (!serverPart_ && id == kHostPlayer) scene_.part = next.part;
    dirty_ = true;
    return true;
}

void Sync::RefreshPassengers(PlayerId driver) {
    const auto& car = scene_.actors[driver];
    for (PlayerId id = 0; id < kSlots; ++id) {
        auto& actor = scene_.actors[id];
        if (id == driver || !actor || actor->vehicle != driver + 1) continue;
        if (car && car->seat == 1) {
            actor->pos = car->pos;
            actor->dir = car->dir;
        } else {
            actor->vehicle = actor->seat = 0;
            world_.Release(id);
        }
    }
}

void Sync::Frame(ByteReader& r, bool dedicated) {
    const auto seq = r.U32();
    if (received_ >= 0 && static_cast<int32_t>(seq - frameSeq_) <= 0) return;
    Scene next;
    next.part = r.U8();
    if (next.part > 6) return;
    for (auto& actor : next.actors) {
        const uint8_t present = r.U8();
        if (present > 1 || (present && !ReadSample(r, actor.emplace()))) return;
    }
    if (dedicated && !ReadParking(r, next.parked)) return;
    if (!r.Ok() || !r.AtEnd()) return;
    if (dedicated ? !next.part : next.part != (next.actors[0] ? next.actors[0]->part : 0)) return;
    bool taken[kSlots][6]{};
    for (PlayerId id = 0; id < kSlots; ++id) {
        const auto& actor = next.actors[id];
        if (!actor || !actor->seat) continue;
        if (!actor->vehicle) return;
        const PlayerId owner = actor->vehicle - 1;
        if (taken[owner][actor->seat]) return;
        taken[owner][actor->seat] = true;
        if (actor->seat == 1 || actor->seat == 5) {
            if (owner != id || next.parked[id]) return;
        } else {
            const auto& car = next.actors[owner];
            if (!car || car->seat != 1 || actor->pos != car->pos || actor->dir != car->dir) return;
        }
    }
    scene_ = next;
    frameSeq_ = seq;
    received_ = clock_;
}

void Sync::Drop(PlayerId id) {
    if (id >= kSlots) return;
    if (parking_ && scene_.actors[id] && scene_.actors[id]->seat == 1)
        scene_.parked[id] = scene_.actors[id];
    scene_.actors[id].reset();
    RefreshPassengers(id);
    if (!serverPart_ && id == kHostPlayer) scene_.part = 0;
    world_.Disconnect(id);
    dirty_ = true;
}

void Sync::Attach(Session& session, uint8_t serverPart, const Parking* parking) {
    *this = {};
    if (serverPart >= 1 && serverPart <= 6 && DedicatedRoom(session)) {
        serverPart_ = scene_.part = serverPart;
        if (parking) {
            parking_ = true;
            scene_.parked = *parking;
        }
    }
    session.authorizeApp = [this](uint16_t id, PlayerId from, PlayerId to, auto bytes, Reliability rel) {
        if (from >= (serverPart_ ? kDedicatedCapacity : kSlots)) return false;
        if (id == kInput) return (!serverPart_ || from != kHostPlayer) && to == kHostPlayer &&
                                 bytes.size() == 34 && rel == Reliability::Unreliable;
        if (id == kFrame) return from == kHostPlayer && to == kAllPlayers && rel == Reliability::Unreliable;
        if (rel != Reliability::Reliable) return false;
        if (from == kHostPlayer) return (id == Lobby::kMsgState || id == Lobby::kMsgStart) && to == kAllPlayers;
        return id == Lobby::kMsgReady && to == kHostPlayer;
    };
    session.On(kInput, [this, &session](PlayerId from, ByteReader& r) {
        if (session.IsHost() && session.FindPlayer(from)) Input(ActorSlot(session, from), r);
    });
    session.On(kFrame, [this, &session](PlayerId from, ByteReader& r) {
        if (!session.IsHost() && from == kHostPlayer) Frame(r, DedicatedRoom(session));
    });
    session.onPlayerLeft = session.onPlayerDropped = [this, &session](const PlayerInfo& p, const std::string&) {
        Drop(ActorSlot(session, p.id));
    };
}

void Sync::Tick(Session& session, double now, const std::optional<Sample>& local) {
    clock_ = now;
    if (!session.IsActive()) {
        scene_ = {};
        received_ = -1;
        return;
    }
    if (serverPart_) scene_.part = serverPart_;
    if (local && Valid(*local)) {
        ByteWriter w;
        WriteInput(w, ++inputSeq_, *local);
        session.SendToHost(kInput, w.Span(), Reliability::Unreliable);
    }
    if (!session.IsHost()) {
        if (received_ >= 0 && now - received_ > kTimeout) scene_ = {};
        return;
    }
    for (PlayerId id = 0; id < kSlots; ++id)
        if (scene_.actors[id] && now - last_[id] > kTimeout) Drop(id);
    if (!dirty_ && now < sendAt_) return;
    ByteWriter w;
    w.U32(++frameSeq_);
    w.U8(scene_.part);
    for (const auto& actor : scene_.actors) {
        w.U8(actor ? 1 : 0);
        if (actor) WriteSample(w, *actor);
    }
    if (serverPart_) WriteParking(w, scene_.parked);
    session.Broadcast(kFrame, w.Span(), Reliability::Unreliable);
    dirty_ = false;
    sendAt_ = now + 0.25;
}

Mailbox& Channel() {
    static Mailbox channel;
    return channel;
}

std::optional<Sample> Mailbox::Decode(const std::string& line, unsigned token, PlayerId local) {
    std::istringstream in(line);
    in.imbue(std::locale::classic());
    unsigned echo, part, seat, proxy, stealth;
    Sample s;
    if (!(in >> echo >> part >> seat) || echo != token || part > 6 || seat > 5) return {};
    s.part = static_cast<uint8_t>(part);
    s.seat = static_cast<uint8_t>(seat);
    for (auto& v : s.pos) if (!(in >> v)) return {};
    for (auto& v : s.dir) if (!(in >> v)) return {};
    if (!(in >> proxy >> stealth) || proxy > 2 || stealth > 1 || local >= kSlots) return {};
    // Hunter and Escaper are the first and second other players in ascending ID order.
    if (proxy) s.vehicle = static_cast<uint8_t>(proxy + (proxy > local));
    s.stealth = static_cast<uint8_t>(stealth);
    unsigned weapon, motor;
    if (!(in >> weapon >> motor) || motor > 101) return {};
    // Unsupported local equipment should never interrupt movement.
    s.weapon = KnownWeapon(weapon) ? static_cast<uint8_t>(weapon) : 0;
    s.motor = static_cast<uint8_t>(motor);
    std::string marker;
    if (!(in >> marker) || marker != "OK" || (in >> marker) || !Valid(s)) return {};
    return s;
}

std::string Mailbox::Encode(unsigned token, PlayerId local, const Scene& scene) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(8) << token << ' ' << unsigned(scene.part);
    for (PlayerId i = 0; i < kSlots; ++i) {
        if (i == local) continue;
        const auto& actor = scene.actors[i];
        if (local >= kSlots || !actor || !Valid(*actor)) {
            out << " 0 0 0 0 0 1 0 0 0 0 0 0 101";
        } else {
            const auto car = actor->vehicle;
            const unsigned proxy = car == local + 1 ? 3 : car - (car > local + 1);
            out << (actor->seat ? (car == i + 1 ? " 2" : " 3") : " 1");
            for (auto v : actor->pos) out << ' ' << v;
            for (auto v : actor->dir) out << ' ' << v;
            out << ' ' << unsigned(actor->seat) << ' ' << proxy << ' ' << unsigned(actor->stealth);
            // An occupied proxy may follow the driver only after the host grants this exact local seat.
            const auto& self = scene.actors[local];
            const bool aboard = self && actor->seat == 1 && self->vehicle == i + 1 &&
                                self->seat >= 2 && self->seat <= 4;
            out << ' ' << (aboard ? unsigned(self->seat) : 0u) << ' ' << unsigned(actor->weapon) << ' ' << unsigned(actor->motor);
        }
        const auto& parked = scene.parked[i];
        if (parked && Valid(*parked)) {
            out << " 1";
            for (auto v : parked->pos) out << ' ' << v;
            for (auto v : parked->dir) out << ' ' << v;
            out << ' ' << unsigned(parked->motor);
        } else out << " 0";
    }
    return out.str() + "\n";
}

void Mailbox::Reset() {
    pending_ = false;
    pollAt_ = 0;
    if (base_.empty()) return;
    DeleteFileA((base_ + ".out").c_str());
    DeleteFileA((base_ + ".in").c_str());
}

std::optional<Sample> Mailbox::Read(double now) {
    if (!pending_ || now < pollAt_) return {};
    pollAt_ = now + 0.01;
    std::ifstream in(base_ + ".out", std::ios::binary);
    if (!in) return {};
    char bytes[256];
    in.read(bytes, sizeof bytes);
    const auto n = in.gcount();
    if (n < 1 || n >= static_cast<std::streamsize>(sizeof bytes) || bytes[n - 1] != '\n') return {};
    const auto sample = Decode(std::string(bytes, static_cast<size_t>(n)), token_, local_);
    if (sample) pending_ = false;
    return sample;
}

bool Mailbox::Publish(PlayerId local, const Scene& scene) {
    if (pending_ || base_.empty() || local >= kSlots) return false;
    const std::string path = base_ + ".tmp";
    const unsigned next = token_ % 1000000 + 1;  // exactly representable by the game's 32-bit Lua numbers
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << Encode(next, local, scene);
    file.close();
    if (!file || !MoveFileExA(path.c_str(), (base_ + ".in").c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
    local_ = local;
    token_ = next;
    pending_ = true;
    return true;
}

}  // namespace mc::game::bay
