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

bool Valid(const Sample& s) {
    if (s.part < 1 || s.part > 6 || s.seat > 5) return false;
    for (auto v : s.pos) if (!(std::abs(v) <= 10000)) return false;
    double len = 0;
    for (auto v : s.dir) len += v * v;
    return len > 0.25 && len < 2.25;
}

static void WriteSample(ByteWriter& w, const Sample& s) {
    w.U8(s.part);
    w.U8(s.seat);
    for (auto v : s.pos) w.F32(v);
    for (auto v : s.dir) w.F32(v);
}

static bool ReadSample(ByteReader& r, Sample& s) {
    s.part = r.U8();
    s.seat = r.U8();
    for (auto& v : s.pos) v = r.F32();
    for (auto& v : s.dir) v = r.F32();
    return r.Ok() && Valid(s);
}

void WriteInput(ByteWriter& w, uint32_t seq, const Sample& s) {
    w.U32(seq);
    WriteSample(w, s);
}

bool Sync::Input(PlayerId id, ByteReader& r) {
    const auto seq = r.U32();
    Sample next;
    if (id >= kSlots || !ReadSample(r, next) || !r.AtEnd()) return false;
    auto draft = world_;
    draft.Connect(id);
    const auto* old = draft.Find(id);
    const bool first = !old->positioned;
    const double elapsed = std::clamp(clock_ - last_[id], 0.0, 0.5);
    const double budget = credit_[id] + elapsed * (next.seat || old->entity ? 120 : 24);
    double distance = 0;
    if (old->positioned) {
        const auto& p = old->position;
        distance = std::hypot(p[0] - next.pos[0], p[1] - next.pos[1], p[2] - next.pos[2]);
    }
    if (!draft.Move(id, seq, next.pos, static_cast<float>(budget))) return false;
    // Each player owns one proxy car. Never infer a shared traffic entity from a local pointer or GUID.
    if (next.seat) {
        if (!draft.Claim(id, uint64_t(id) + 1, next.seat)) return false;
    } else draft.Release(id);
    credit_[id] = !first ? std::clamp(budget - distance, 0.0, 12.0) : 12.0;
    last_[id] = clock_;
    world_ = draft;
    scene_.actors[id] = next;
    if (id == kHostPlayer) scene_.part = next.part;
    dirty_ = true;
    return true;
}

void Sync::Frame(ByteReader& r) {
    const auto seq = r.U32();
    if (received_ >= 0 && static_cast<int32_t>(seq - frameSeq_) <= 0) return;
    Scene next;
    next.part = r.U8();
    if (next.part > 6) return;
    for (auto& actor : next.actors) {
        const uint8_t present = r.U8();
        if (present > 1 || (present && !ReadSample(r, actor.emplace()))) return;
    }
    if (!r.Ok() || !r.AtEnd() || next.part != (next.actors[0] ? next.actors[0]->part : 0)) return;
    scene_ = next;
    frameSeq_ = seq;
    received_ = clock_;
}

void Sync::Drop(PlayerId id) {
    if (id >= kSlots) return;
    scene_.actors[id].reset();
    if (id == kHostPlayer) scene_.part = 0;
    world_.Disconnect(id);
    dirty_ = true;
}

void Sync::Attach(Session& session) {
    *this = {};
    session.authorizeApp = [](uint16_t id, PlayerId from, PlayerId to, auto bytes, Reliability rel) {
        if (from >= kSlots) return false;
        if (id == kInput) return to == kHostPlayer && bytes.size() == 30 && rel == Reliability::Unreliable;
        if (id == kFrame) return from == kHostPlayer && to == kAllPlayers && rel == Reliability::Unreliable;
        if (rel != Reliability::Reliable) return false;
        if (from == kHostPlayer) return (id == Lobby::kMsgState || id == Lobby::kMsgStart) && to == kAllPlayers;
        return id == Lobby::kMsgReady && to == kHostPlayer;
    };
    session.On(kInput, [this, &session](PlayerId from, ByteReader& r) {
        if (session.IsHost() && session.FindPlayer(from)) Input(from, r);
    });
    session.On(kFrame, [this, &session](PlayerId from, ByteReader& r) {
        if (!session.IsHost() && from == kHostPlayer) Frame(r);
    });
    session.onPlayerLeft = session.onPlayerDropped = [this](const PlayerInfo& p, const std::string&) { Drop(p.id); };
}

void Sync::Tick(Session& session, double now, const std::optional<Sample>& local) {
    clock_ = now;
    if (!session.IsActive()) {
        scene_ = {};
        received_ = -1;
        return;
    }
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
    session.Broadcast(kFrame, w.Span(), Reliability::Unreliable);
    dirty_ = false;
    sendAt_ = now + 0.25;
}

Mailbox& Channel() {
    static Mailbox channel;
    return channel;
}

std::optional<Sample> Mailbox::Decode(const std::string& line, unsigned token) {
    std::istringstream in(line);
    in.imbue(std::locale::classic());
    unsigned echo, part, seat;
    Sample s;
    if (!(in >> echo >> part >> seat) || echo != token || part > 6 || seat > 5) return {};
    s.part = static_cast<uint8_t>(part);
    s.seat = static_cast<uint8_t>(seat);
    for (auto& v : s.pos) if (!(in >> v)) return {};
    for (auto& v : s.dir) if (!(in >> v)) return {};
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
            out << " 0 0 0 0 0 1 0";
        } else {
            out << (actor->seat ? " 2" : " 1");
            for (auto v : actor->pos) out << ' ' << v;
            for (auto v : actor->dir) out << ' ' << v;
        }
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
    const auto sample = Decode(std::string(bytes, static_cast<size_t>(n)), token_);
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
    token_ = next;
    pending_ = true;
    return true;
}

}  // namespace mc::game::bay
