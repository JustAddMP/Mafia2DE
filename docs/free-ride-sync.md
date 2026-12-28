# Free Ride sync in 0.5.0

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

## Dedicated server

Build on Windows using the instructions below. Copy the resulting
`out\Mafia2Server.exe` to a Windows machine. The server uses Core UDP
and runs without the launcher, the game or any game archives.

```powershell
.\out\Mafia2Server.exe --port 27961 --part 2
```

The default listener accepts only loopback connections. Use the additional
`--lan` flag to bind other interfaces and advertise on UDP 27962. This can
expose the listener beyond your local subnet. Use a trusted network, restrict
UDP access with the firewall and set the `MAFIA2COOP_SERVER_PASSWORD`
environment variable before starting if you want to require a password.
Connect from the F8 lobby by address and enter FREE RIDE manually. The
standalone room is always in game, so there is no player host to press Start.

The READY line gives the bound port, network scope and preset. Port zero asks
Windows to choose an available port. Press Ctrl+C to stop. Supervisors can
supply `--stdin` with a pipe and write a byte or close the pipe to stop.

The server retains the preset while clients come and go. Presets 1 to 6
are summer day, summer rain, summer night, winter day, winter snow and
winter night. They set the weather template after mission load. The local
mission still determines which season's city assets are streamed.
By default the room resets on restart.

Core reserves network ID 0 for the server in a four-member room. IDs 1 to 3
map to actor slots 0 to 2. The server has no character or car. Embedded rooms
use up to three members and map their network IDs directly to actor slots.

### Optional weather and parking profiles

```powershell
.\out\Mafia2Server.exe --persist downtown --part 2
.\out\Mafia2Server.exe --persist downtown
```

Run the second command after stopping the first server. Omitting `--part`
restores the saved weather. Passing it overrides the saved preset. Run the
server in a writable directory you control. A profile name uses up to 32
letters, digits, underscores or hyphens and cannot start with a hyphen.

The server stores `Mafia2Server-downtown.bay` in its working directory.
Only one process can open a given profile. Unknown formats, invalid values
and incomplete records prevent startup. Back up the file and choose a new
profile name if the old file is damaged. The server checks for changes once
per second and replaces the file atomically. A clean shutdown parks active
drivers. An abrupt stop can lose the last changes.

When a driver exits, disconnects or stops sending updates, the server keeps
the last position, facing and engine condition for that actor slot. The next
car driven in that slot replaces it. These are visual stand-ins. Each client
has two named cars and can display records for the other two slots. Slot
reuse is independent of identity. Parked cars have no shared locks, model
identity or inventory and cannot be claimed as shared vehicles. This file
contains no player identities, passwords, mission saves or active seats.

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
in-game verification. Use matching 0.5.0 builds because the wire fields changed.

## Equipment and world state

On foot, the script reads the selected inventory number. The host accepts
only known built-in selections. A remote stand-in selects the item only if
it already owns it. Unsupported or unavailable choices fall back to holstering.
The adapter never grants weapons or ammunition. It does not replicate firing,
hits, player health, deaths or combat AI.

A driver may report engine damage from 0 to 100. A passenger cannot write it.
The remote script applies changes to the named car and skips damage updates
while the local player occupies it. This visual state depends on client reports.
Optional profiles keep the final engine condition for the parked stand-in.

Guests follow the host's or server's weather preset. Traffic, police, time
progression, mission triggers and character appearance stay local.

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
The test repeats with three clients on an independent password-protected
server process. Assertions cover proxy selection, stealth, seating, passenger
tracking, weather, weapon selection, unavailable items, engine damage, missing
file I/O, stale player removal and recovery. The test restarts the real server
and verifies the weather and parked cars through newly compiled Lua missions.
It also checks locked profiles, invalid names and corrupted snapshots.
No game launch is needed.

## Live verification still required

Check whether mission Lua permits io.open on the cache, pcall and the recurring
DelayBuffer callback. Verify GetPos and GetDir expose vector components as
x, y and z. Inspect GetOwner and GetActualPlayerSeatIndex on foot, while
driving and as a passenger. Verify activation, deactivation and movement of
both named actor and car pairs under game physics. Check that changing weather
after loading takes effect and that leaving or reloading a mission removes
old stand-ins. Verify that InventoryGetSelected returns numeric IDs and that
the remote NPC inventory and car damage bindings work as expected.
These engine behaviors cannot be established by the mocks.
