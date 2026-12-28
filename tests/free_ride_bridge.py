"""Run three independent Lua 5.1 missions against the compiled loopback adapter. No game or game assets."""
import io
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "out/test-python"))
from lupa.lua51 import LuaRuntime

MOCK = """
local idle=function() end
enums = {ControlStyle={FREE=1}}
registerForMachineMessages=idle
base={ScriptMachine={getScriptGuid=idle}}
DelayBuffer={Insert=function(self, fn, args) pending=function() fn(args[1]) end end}
CommandBuffer={Insert=function(self, who, steps) for _,fn in ipairs(steps) do fn(who) end end}
Math={newVector=function() return {set=function(self,x,y,z) self.x,self.y,self.z=x,y,z end} end}
function actor()
  return {
    Activate=function(self) self.active=true end,
    Deactivate=function(self) self.active=false end,
    GetPos=function(self) return self.pos end,
    SetPos=function(self,p) self.pos=p end,
    GetDir=function(self) return self.dir or {x=0,y=1,z=0} end,
    SetDir=function(self,p) self.dir=p end,
    GetOwner=function(self) return self.car end,
    SetControlStyle=idle
  }
end
me=actor()
entities={Joe=actor(), Henry=actor(), Hunter=actor(), Escaper=actor()}
game={
  game={GetActivePlayer=function() return me end,SoundFadeIn=idle},
  entitywrapper={GetEntityByName=function(_,name) return entities[name] end},
  datastore={SetString=idle,GetNumber=function() return part end},
  gfx={SetWeatherTemplate=function(_,name) weather=name end},
  sds={ActivateStreamMapLine=idle,GetSyncObjectForLoadSDS=idle},
  traffic={OpenSeason=idle,SetPolice=idle}, speech={LoadStage=idle},
  radio={SetContent=idle}, police={SetDensity=idle}, hud={FaderFadeIn=idle}
}
"""


def runtime_chunk(slot):
    """Widen size_t and numbers for desktop Lua 5.1. Preserve the project's emitted instructions."""
    raw = io.BytesIO((ROOT / f"out/bay-fixture-{slot}.luac").read_bytes())
    assert raw.read(12) == b"\x1bLua\x51\0\1\4\4\4\4\0"
    header = LuaRuntime(encoding=None).eval(b"string.dump(function() end)")[:12]
    assert header == b"\x1bLua\x51\0\1\4\10\4\10\0"
    out = bytearray(header)

    def copy(n):
        block = raw.read(n)
        assert len(block) == n
        out.extend(block)
        return int.from_bytes(block, "little") if n <= 4 else None

    def string():
        size = int.from_bytes(raw.read(4), "little")
        out.extend(size.to_bytes(8, "little"))
        copy(size)

    def proto():
        string()
        copy(12)  # line range, upvalue count, parameters, varargs, stack size
        copy(4 * copy(4))
        for _ in range(copy(4)):
            tag = copy(1)
            if tag == 1:
                copy(1)
            elif tag == 3:
                out.extend(struct.pack("<d", struct.unpack("<f", raw.read(4))[0]))
            elif tag == 4:
                string()
            else:
                assert tag == 0
        for _ in range(copy(4)):
            proto()
        copy(4 * copy(4))
        for _ in range(copy(4)):
            string()
            copy(8)
        for _ in range(copy(4)):
            string()

    proto()
    assert not raw.read()
    return bytes(out)


def mission(slot, *, io_enabled=True):
    lua = LuaRuntime()
    lua.globals().part = 2 if slot == 0 else 1
    lua.execute(MOCK)
    if not io_enabled:
        lua.execute("io=nil")
    lua.execute(runtime_chunk(slot))
    lua.execute("onGameInit({scriptId=1}); local first=pending; pending=nil; first()")
    lua.execute(f"me.pos={{x={100 + slot},y=900,z=-21}}")
    return lua


def main():
    os.chdir(ROOT)
    with subprocess.Popen([str(ROOT / "out/bay_sync_test.exe"), "--bridge"], cwd=ROOT,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as host:
        assert host.stdout.readline().strip() == "READY"
        solo = mission(0, io_enabled=False)
        assert solo.eval("pending==nil and weather=='DTFreeRideDayRain'")
        worlds = [mission(i) for i in range(3)]

        def advance(count, skip=-1):
            for _ in range(count):
                for i, world in enumerate(worlds):
                    if i != skip:
                        world.execute("pending()")
                host.stdin.write("step\n")
                host.stdin.flush()
                assert host.stdout.readline().strip() == "OK"

        advance(12)
        assert worlds[1].eval("weather=='DTFreeRideDayRain'")
        assert worlds[0].eval("entities.Joe.active and entities.Joe.pos.x==101 and entities.Henry.pos.x==102")
        assert worlds[2].eval("entities.Joe.pos.x==100 and entities.Henry.pos.x==101")
        worlds[1].execute("""
        me.car=actor()
        me.car.GetActualPlayerSeatIndex=function() return 1 end
        me.car.pos={x=103,y=900,z=-21}
        me.car.dir={x=1,y=0,z=0}
        """)
        advance(12)
        assert worlds[0].eval("not entities.Joe.active and entities.Hunter.active and entities.Hunter.pos.x==103")
        assert worlds[2].eval("entities.Escaper.active and entities.Escaper.dir.x==1")
        worlds[1].execute("me.car=0; me.pos.x=104")
        advance(12)
        assert worlds[0].eval("entities.Joe.active and entities.Joe.pos.x==104 and not entities.Hunter.active")
        advance(65, skip=1)
        assert worlds[0].eval("not entities.Joe.active and entities.Henry.active")
        advance(10)
        assert worlds[0].eval("entities.Joe.active and entities.Joe.pos.x==104")
        host.stdin.write("stop\n")
        host.stdin.flush()
        assert host.wait(timeout=5) == 0
    print("PASS three Lua missions over UDP, cars, direction, weather, timeout, return and solo fallback")


if __name__ == "__main__":
    main()
