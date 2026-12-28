# Free Ride sync in 0.3.0

This preview has passed offline tests with simulated game objects. The game has
yet to run this adapter. Use matching builds on a trusted network.

## Session flow

1. Use F8 to host on UDP 27961 or join by IPv4 address. Explicit hosts advertise
   on LAN UDP 27962. The default private session is local to this computer.
2. Guests ready up. The host starts the lobby. Each player then selects FREE RIDE
   on the main menu while remaining connected. Loading is manual on each machine.
3. Look for ON FOOT, STEALTH, DRIVER, PASSENGER or VEHICLE in the lobby. WAITING means there is no current
   accepted sample for that player. Check mission loading, Lua permissions and
   the cache path before diagnosing a networking fault.

## What travels over the network

The mission requests a callback every 50 ms. Per-process cache files carry
bounded numeric records between Lua and the DLL. A token links each observation
to a command. Remote values never select paths, entity names or executable code.
If Lua lacks file I/O the mission can still start locally. A cache path that
cannot be embedded safely also leaves the script in local mode.

The host receives sequenced observations on 0x0110. Core supplies the sender
identity. The adapter checks field ranges, finite values, movement budget and
slot ownership. The host alone broadcasts complete snapshots on 0x0111. A new
guest can reconstruct the current scene from one frame. Silent actors expire
after 2.5 seconds. Rejected movement does not reposition the sender. The first
position and reported vehicle mode still depend on each client's game.

## Characters and seats

Each machine displays at most two peers, ordered by player ID. Joe and Henry
represent those peers on foot and in cars. The script mirrors stealth stance
when the entity exposes the corresponding methods. It requests NPC car entry
and exit only on seat transitions. The two character models are local visual
stand-ins. No verified API was found to mirror a player's clothing onto a
specific NPC or to play a generic walk or run cycle. Direct position updates
can look uneven.

Seat 1 controls one network car per driver. Other clients see that car as
Hunter or Escaper, depending on the driver's position in their peer list.
When the local player boards one of these cars, the script compares the
player's owner to the named proxy to identify the corresponding driver.
The host accepts seats 2 through 4 for an existing actor within six metres
of an active driver. First accepted claim wins. A seat change is atomic.
An unrecognized seat gets an unshared visual car. Passenger requests for
anonymous traffic cars cannot be matched to a driver and are rejected.

Only driver updates move a shared car. Accepted passengers inherit the
driver's transform. Each occupied proxy follows the remote driver only while
the local seat matches the host's acknowledgement. The host releases seats on
exit, disconnect and expiry. It never forces the local player into or out of
a vehicle. A denied seat can therefore still appear occupied locally.
For safety the script skips boarding NPCs into the local player's own car.
Other observers see the shared seats when the named NPC methods are available.
The adapter assumes seats 1 through 4 follow the conventions seen in mission
scripts. Actual capacity, collision, AI behavior and seat numbering still need
in-game verification. Use matching 0.3.0 builds because the wire fields changed.

## World state

Guests follow the host's
weather preset from the six local Free Ride choices. Other world state,
including traffic, police, time progression, mission triggers, damage, weapons
and character appearance, stays local.

## Offline checks

From the repository root on Windows with submodules initialized, run

```powershell
.\build.cmd test
python -m pip install --target out/test-python lupa==2.9
python -B tests/free_ride_bridge.py
```

The native suite covers malformed records, spoofed frames, late joining,
movement, conflicting seat claims, release, expiry and driver disconnects. With the installed archive available, the
Free Ride test also repacks and reads back the mod script in a test copy.
The Python check runs the project compiler's three 13,417-byte mission chunks
in separate Lua 5.1 runtimes, widening string lengths and floating-point
constants for desktop Lua while preserving instructions. Mock game objects
and a manual timer drive the real mailbox, lobby transport and UDP sessions.
Assertions cover proxy selection, stealth, seating, passenger tracking, weather,
missing file I/O, stale player removal and recovery. No game launch is needed.

## Live verification still required

Check whether mission Lua permits io.open on the cache, pcall and the recurring
DelayBuffer callback. Verify GetPos and GetDir expose vector components as
x, y and z. Inspect GetOwner and GetActualPlayerSeatIndex on foot, while
driving and as a passenger. Verify activation, deactivation and movement of
both named actor and car pairs under game physics. Check that changing weather
after loading takes effect and that leaving or reloading a mission removes
old stand-ins. These engine behaviors cannot be established by the mocks.
