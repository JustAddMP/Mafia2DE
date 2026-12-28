#include "game/freeride.h"

#include "game/lua51_compile.h"
#include "game/script_res.h"

#include <algorithm>
#include <cstdio>

namespace mc::game::freeride {
namespace {

// Our free ride script. Entry points as in every mission script of the game: onGameInit(self) when the mission's
// script machine starts, onEvent(self, msg) for messages. The start runs as a CommandBuffer sequence (the game's
// script helper: each step may return a sync object the buffer waits for), like the game's FreerideScript.lua:
//   1 the part's season and day preset (the six presets of pc\sds\skies\freeride.sds; any other part: the
//     default), then the season's city (stream map line free_summer_load / free_winter_load of the "Free Raid" game)
//   2 the weather: that day preset
//   3 the player to our start position; the stream line free_joe_load (in the game's script it loads the city part
//     around its start, Little Italy, together with its test characters, which we never activate)
//   4 wait for the city part "italy" (pc\sds\city\italy.sds) to be loaded
//   5 city life: traffic season and speech stage (140 summer / 50 winter), the three radio stations' content, police
//     on (density 0.1, as the game's chapter scripts set it), then control to the player and fade in.
// Left out on purpose: SaveGame (the game's script saves into save slot 1 - a story save - before it starts), the
// test characters Joe and Henry (wingmen, suit changes), the Hunter / Escaper car chase, the garage filled with
// every car model, the relationship change towards the Clemente gang.
// Placeholders: @WEATHER@ (part -> season and day preset), @X@ @Y@ @Z@ (start position).
const char kTemplate[] = R"lua(-- JustAddMP Free Ride for Mafia II: Definitive Edition (replaces /missions/FreerideMain).
-- Free Ride without test scenarios or saves. Optional sync uses numeric records only.

function onGameInit(self)
  registerForMachineMessages(self)
  DelayBuffer:Insert(FreeRideStart, {self}, 100, 1, false)
  game.datastore:SetString("DerekStatus", "Opened")
  game.datastore:SetString("CharlieStatus", "Opened")
  game.datastore:SetString("BruskyStatus", "Opened")
  guid = base.ScriptMachine:getScriptGuid(self.scriptId)
end

function onEvent(self, msg)
  if msg:GetType() == enums.EventType.BASEMESSAGE then
    if msg:GetMessage() == 1 then
      FreeRideStart(self)
    end
  end
end

function FreeRideStart(self)
  if freeRideStarted == true then
    return
  end
  freeRideStarted = true
  id = CommandBuffer:Insert(self, {
    function(self)
      local part = game.datastore:GetNumber("missionPart")
      season = "summer"
@WEATHER@
      if season == "winter" then
        return game.sds:ActivateStreamMapLine("free_winter_load")
      end
      return game.sds:ActivateStreamMapLine("free_summer_load")
    end,
    function(self)
      game.gfx:SetWeatherTemplate(freeRideWeather)
    end,
    function(self)
      player = game.game:GetActivePlayer()
      startPos = Math:newVector()
      startPos:set(@X@, @Y@, @Z@)
      player:SetPos(startPos)
      return game.sds:ActivateStreamMapLine("free_joe_load")
    end,
    function(self)
      return game.sds:GetSyncObjectForLoadSDS("italy")
    end,
    function(self)
      if season == "winter" then
        game.traffic:OpenSeason(50)
        game.speech:LoadStage(50)
        game.radio:SetContent("Empire", "all", "Empire_02004")
        game.radio:SetContent("Classic", "all", "Classic_02004")
        game.radio:SetContent("Delta", "all", "Delta_02004")
      else
        game.traffic:OpenSeason(140)
        game.speech:LoadStage(140)
        game.radio:SetContent("Empire", "all", "Empire_07010")
        game.radio:SetContent("Classic", "all", "Classic_07010")
        game.radio:SetContent("Delta", "all", "Delta_07010")
      end
      game.police:SetDensity(0.1)
      game.traffic:SetPolice(true)
      player:SetControlStyle(enums.ControlStyle.FREE)
      game.game:SoundFadeIn(1000)
@SYNC@
      return game.hud:FaderFadeIn(1000)
    end,
  })
end
)lua";

// Restricted Lua 5.1 subset. No network text is executed, used as a path or used to select an entity.
const char kStartSync[] = R"lua(      if io then
        if io.open then
          if pcall then
            jamPart = game.datastore:GetNumber("missionPart")
            if jamPart < 1 then jamPart = 1 end
            if jamPart > 6 then jamPart = 1 end
            jamFirst = {}
            jamSecond = {}
            DelayBuffer:Insert(JamPoll, {self}, 50, 1, false)
          end
        end
      end)lua";

const char kSync[] = R"lua(
jamRoot = "@PATH@"

function JamVehicle(actor)
  if actor.GetOwner then
    local owner = actor:GetOwner()
    if owner then
      jamOwner = owner
      if owner.GetActualPlayerSeatIndex then
        local index = owner:GetActualPlayerSeatIndex()
        if index then
          if owner == game.entitywrapper:GetEntityByName("Hunter") then jamProxy = 1 end
          if owner == game.entitywrapper:GetEntityByName("Escaper") then jamProxy = 2 end
          jamSeat = 5
          if index > 0 then
            if index <= 4 then jamSeat = index end
          end
        end
      end
    end
  end
end

function JamStealth(actor)
  if actor.IsStealthMove then
    if actor:IsStealthMove() then jamStealth = 1 end
  end
end

function JamEquipment(actor)
  if jamSeat == 0 then
    if actor.InventoryGetSelected then
      local id = actor:InventoryGetSelected()
      if type(id) == "number" then
        if id > 0 then jamWeapon = id end
      end
    end
  elseif jamSeat == 1 then
    if actor.GetMotorDamage then
      local damage = actor:GetMotorDamage()
      if damage >= 0 then
        if damage <= 100 then jamMotor = damage end
      end
    end
  end
end

function JamLocal(token)
  local actor = game.game:GetActivePlayer()
  if actor == nil then return end
  jamWeapon = 0
  jamMotor = 101
  jamSeat = 0
  jamProxy = 0
  jamStealth = 0
  jamOwner = nil
  if pcall(JamVehicle, actor) then
    if jamSeat > 0 then actor = jamOwner end
  end
  if jamSeat == 0 then pcall(JamStealth, actor) end
  pcall(JamEquipment, actor)
  local p = actor:GetPos()
  local dx = 0
  local dy = 1
  local dz = 0
  if actor.GetDir then
    local d = actor:GetDir()
    if d then
      dx = d.x
      dy = d.y
      dz = d.z
    end
  end
  local line = string.format("%d %d %d %.6f %.6f %.6f %.6f %.6f %.6f %d %d %d %d OK\n", token, jamPart, jamSeat,
    p.x, p.y, p.z, dx, dy, dz, jamProxy, jamStealth, jamWeapon, jamMotor)
  local out = io.open(string.format("%s.out", jamRoot), "wb")
  if out then
    out:write(line)
    out:close()
  end
end

function JamCoords(file, state)
  state.x = file:read("*n")
  state.y = file:read("*n")
  state.z = file:read("*n")
  state.dx = file:read("*n")
  state.dy = file:read("*n")
  state.dz = file:read("*n")
end

function JamRead(file, state, person, vehicle)
  state.mode = file:read("*n")
  JamCoords(file, state)
  state.seat = file:read("*n")
  state.proxy = file:read("*n")
  state.stealth = file:read("*n")
  state.localSeat = file:read("*n")
  state.weapon = file:read("*n")
  state.motor = file:read("*n")
  state.park = nil
  if file:read("*n") == 1 then
    state.park = {}
    JamCoords(file, state.park)
    state.park.motor = file:read("*n")
  end
  state.actor = game.entitywrapper:GetEntityByName(person)
  state.car = game.entitywrapper:GetEntityByName(vehicle)
end

function JamRelease(state)
  state.target = nil
  if state.seat > 0 then
    if state.seat <= 4 then
      if state.proxy == 1 then state.target = jamFirst.car end
      if state.proxy == 2 then state.target = jamSecond.car end
    end
  end
  if state.ride then
    if state.ride == state.target then
      if state.lastSeat == state.seat then return end
    end
    local actor = state.actor
    if actor then
      if actor.GetInOutCar then pcall(actor.GetInOutCar, actor, state.ride, state.lastSeat, false, false) end
    end
    state.ride = nil
  end
end

function JamMove(state, entity)
  local p = Math:newVector()
  p:set(state.x, state.y, state.z)
  entity:SetPos(p)
  if entity.SetDir then
    local d = Math:newVector()
    d:set(state.dx, state.dy, state.dz)
    pcall(entity.SetDir, entity, d)
  end
end

function JamCar(state)
  local car = state.car
  if car == nil then return end
  if car == jamOwner then
    if state.driving then
      if state.localSeat > 1 then
        if state.localSeat == jamSeat then JamMove(state, car) end
      end
    end
    return
  end
  local target = state.park
  if state.mode == 2 then target = state end
  if target then
    JamMove(target, car)
    if state.driving == nil then
      car:Activate()
      state.driving = true
      state.lastMotor = nil
    end
    if state.lastMotor ~= target.motor then
      if target.motor <= 100 then
        if car.SetMotorDamage then pcall(car.SetMotorDamage, car, target.motor) end
      end
      state.lastMotor = target.motor
    end
  elseif state.driving then
    car:Deactivate()
    state.driving = nil
  end
end

function JamEquip(state, actor)
  if state.selected == state.weapon then return end
  state.selected = state.weapon
  if state.weapon > 0 then
    if actor.InventoryHaveWeapon then
      if actor:InventoryHaveWeapon(state.weapon) then
        actor:InventorySelect(state.weapon, false)
        return
      end
    end
  end
  if actor.InventoryHolster then actor:InventoryHolster(false) end
end

function JamActor(state)
  local actor = state.actor
  if actor == nil then return end
  if actor == game.game:GetActivePlayer() then return end
  if state.ride then return end
  if state.visible then pcall(JamEquip, state, actor) end
  if state.mode == 1 then
    JamMove(state, actor)
    if state.visible == nil then actor:Activate() end
    state.visible = true
    if state.pose ~= state.stealth then
      if actor.SetStealthMove then
        local crouch = false
        if state.stealth == 1 then crouch = true end
        pcall(actor.SetStealthMove, actor, crouch)
      end
      state.pose = state.stealth
    end
    return
  end
  if state.target then
    if state.target ~= jamOwner then
      if actor.GetInOutCar then
        if state.visible == nil then actor:Activate() end
        state.visible = true
        if pcall(actor.GetInOutCar, actor, state.target, state.seat, true, false) then
          state.ride = state.target
          state.lastSeat = state.seat
          return
        end
      end
    end
  end
  if state.visible then
    actor:Deactivate()
    state.visible = nil
    state.pose = nil
    state.selected = nil
  end
end

function JamPresent(file)
  local part = file:read("*n")
  if part ~= jamWeather then
@PRESETS@
    jamWeather = part
  end
  JamRead(file, jamFirst, "Joe", "Hunter")
  JamRead(file, jamSecond, "Henry", "Escaper")
  if jamSecond.motor == nil then return end
  pcall(JamRelease, jamFirst)
  pcall(JamRelease, jamSecond)
  pcall(JamCar, jamFirst)
  pcall(JamCar, jamSecond)
  pcall(JamActor, jamFirst)
  pcall(JamActor, jamSecond)
end

function JamPoll(self)
  DelayBuffer:Insert(JamPoll, {self}, 50, 1, false)
  local file = io.open(string.format("%s.in", jamRoot), "rb")
  if file then
    local token = file:read("*n")
    if token then
      if pcall(JamLocal, token) then
        if token ~= jamToken then
          jamToken = token
          pcall(JamPresent, file)
        end
      end
    end
    file:close()
  end
end
)lua";

const char kSourceName[] = "=JustAddMP FreeRide";

void Replace(std::string& s, const std::string& from, const std::string& to) {
    for (size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
}

std::string Num(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", double(v));
    return b;
}

size_t CountFunctions(const lua51::Proto& f) {
    size_t n = 1;
    for (const auto& c : f.p) n += CountFunctions(c);
    return n;
}

size_t CountCode(const lua51::Proto& f) {
    size_t n = f.code.size();
    for (const auto& c : f.p) n += CountCode(c);
    return n;
}

std::string Hex64(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llX", static_cast<unsigned long long>(v));
    return b;
}

}  // namespace

const std::vector<Preset>& Presets() {
    static const std::vector<Preset> k = {
        {1, "SUMMER DAY", "DTFreeRideDay", false},       {2, "SUMMER RAIN", "DTFreeRideDayRain", false},
        {3, "SUMMER NIGHT", "DTFreerideNight", false},   {4, "WINTER DAY", "DTFreeRideDayWinter", true},
        {5, "WINTER SNOW", "DTFreeRideDaySnow", true},   {6, "WINTER NIGHT", "DTFreeRideNightSnow", true}};
    return k;
}

const Preset* PresetOf(unsigned part) {
    for (const auto& p : Presets())
        if (p.part == part) return &p;
    return nullptr;
}

std::string Source(const std::string& mailbox) {
    std::string s = kTemplate;
    // part -> season and day preset; any other part (0, 7, ...) gets the default preset (a summer one)
    const Preset* fallback = PresetOf(kDefaultPart);
    std::string weather = std::string("      freeRideWeather = \"") + fallback->dayPreset + "\"\n";
    bool first = true;
    for (const auto& p : Presets()) {
        if (&p == fallback) continue;
        weather += std::string(first ? "      if" : "      elseif") + " part == " + std::to_string(p.part) + " then\n";
        if (p.winter) weather += "        season = \"winter\"\n";
        weather += std::string("        freeRideWeather = \"") + p.dayPreset + "\"\n";
        first = false;
    }
    weather += "      end";
    // Both startup and subsequent snapshots look up the same six templates. Emit their strings
    // once in the network chunk so long cache paths still fit the fixed-size mission resource.
    if (mailbox.empty()) Replace(s, "@WEATHER@", weather);
    Replace(s, "@SYNC@", mailbox.empty() ? "" : kStartSync);
    if (!mailbox.empty()) {
        std::string script = "function JamPreset(part)\n";
        for (const auto& p : Presets()) {
            if (&p == fallback) continue;
            script += "  if part == " + std::to_string(p.part) + " then return \"" + p.dayPreset + "\" end\n";
        }
        script += std::string("  return \"") + fallback->dayPreset + "\"\nend\n" + kSync;
        Replace(s, "@WEATHER@", "      freeRideWeather = JamPreset(part)\n"
                                "      if part >= 4 then if part <= 6 then season = \"winter\" end end");
        Replace(script, "@PRESETS@", "    if part > 0 then game.gfx:SetWeatherTemplate(JamPreset(part)) end\n");
        std::string escaped;
        for (unsigned char c : mailbox) {
            char code[8];
            std::snprintf(code, sizeof code, "\\%03u", static_cast<unsigned>(c));
            escaped += code;
        }
        Replace(script, "@PATH@", escaped);
        s += script;
    }
    Replace(s, "@X@", Num(kStart.x));
    Replace(s, "@Y@", Num(kStart.y));
    Replace(s, "@Z@", Num(kStart.z));
    return s;
}

bool Compile(lua51::Proto& out, std::string* error) { return lua51::Compile(Source(), out, error); }

bool BuildChunk(size_t size, std::vector<uint8_t>& out, std::string* error, const std::string& mailbox) {
    lua51::Proto main;
    if (!lua51::Compile(Source(mailbox), main, error)) return false;
    main.hasSource = false;
    main.source.clear();
    const size_t bare = lua51::Write(main).size();
    if (bare > size) {
        if (error) *error = "our script (" + std::to_string(bare) + " bytes) is bigger than the game's (" + std::to_string(size) + ")";
        return false;
    }
    if (bare < size) {  // a source string costs 4 + length + 1 bytes against 4 for none
        main.hasSource = true;
        main.source.assign(kSourceName, std::min(sizeof kSourceName - 1, size - bare - 1));
        main.source.resize(size - bare - 1, '\0');
    }
    out = lua51::Write(main);
    if (out.size() != size) {
        if (error) *error = "internal: padded chunk is " + std::to_string(out.size()) + " bytes, not " + std::to_string(size);
        return false;
    }
    return true;
}

Result PatchArchive(sds::Archive& a, const std::string& mailbox) {
    Result res;
    auto log = [&](const std::string& s) { res.log.push_back(s); };
    for (auto& r : a.resources) {
        if (r.typeName != "Script") continue;
        script_res::Resource sr;
        std::string err;
        if (!script_res::Read(r.data, sr, &err)) {
            log("FAILED: script resource: " + err);
            return res;
        }
        for (auto& s : sr.scripts) {
            if (s.name != kScriptName) continue;
            lua51::Proto original;
            if (!lua51::Read(s.data.data(), s.data.size(), original, &err)) {
                log("FAILED: the game's " + s.name + " is not a chunk we understand: " + err);
                return res;
            }
            std::vector<uint8_t> chunk;
            if (!BuildChunk(s.data.size(), chunk, &err, mailbox)) {
                log("FAILED: " + err);
                return res;
            }
            const uint64_t oldHash = s.dataHash, oldName = s.nameHash;
            const size_t oldSize = r.data.size();
            s.data = chunk;
            script_res::UpdateHashes(sr);
            if (s.nameHash != oldName) log("note: the stored name hash " + Hex64(oldName) + " is not FNV-1 64 of the name; kept");
            if (s.nameHash != oldName) s.nameHash = oldName;
            std::vector<uint8_t> data = script_res::Write(sr);
            if (data.size() != oldSize) {
                log("FAILED: internal: the script resource would change size (" + std::to_string(data.size()) + " vs " + std::to_string(oldSize) + ")");
                return res;
            }
            r.data = std::move(data);
            lua51::Proto ours;
            lua51::Read(chunk.data(), chunk.size(), ours, &err);
            res.listing = lua51::List(ours);
            log(s.name + ": our script (" + std::to_string(CountFunctions(ours)) + " functions, " +
                std::to_string(CountCode(ours)) + " instructions, padded to " + std::to_string(chunk.size()) +
                " bytes) replaces the game's (" + std::to_string(CountFunctions(original)) + " functions, " +
                std::to_string(CountCode(original)) + " instructions); data hash " + Hex64(oldHash) + " -> " + Hex64(s.dataHash) + "; resource " +
                std::to_string(oldSize) + " bytes and prefix word kept");
            res.ok = true;
            return res;
        }
    }
    log(std::string("FAILED: no Script resource with ") + kScriptName);
    return res;
}

}  // namespace mc::game::freeride
