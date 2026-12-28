# Mafia II: Definitive Edition — Co-op

**0.5.0 development preview.** Press F8 for the UDP lobby and settings. Host a session
or join by IPv4 address, optionally followed by a port. Default UDP port 27961.
The launcher supports --host, --join ADDRESS, --port PORT and --name NAME.
Private sessions bind to loopback. Explicit hosts advertise a lobby on local
networks over UDP 27962. Use a trusted network.

The shared Core handles matching builds, passwords, connection state, ready
status and kicks. The experimental Free Ride adapter supports a host and two
guests or three clients on a [dedicated server](docs/free-ride-sync.md#dedicated-server).
Each player must select FREE RIDE from the main menu while connected.
Mission loading is manual on every machine.

Run `out\Mafia2Server.exe` for a local server. Use `--lan` to accept
connections on other network interfaces. The server needs no game installation.
Add `--persist bay` to remember weather and last parked car positions, facing
and engine damage between sessions.

**Only tested offline.** Three simulated missions exchanged player and vehicle
positions, facing, stealth stance, driver and passenger seats, selected
weapons, engine damage and weather over UDP. The host arbitrates access to two named car stand-ins. Each client
displays two fixed character stand-ins. Live game scripting support remains
unverified. Shared missions, traffic, combat, custom outfits and Steam invites
remain outside this preview.
See [Free Ride sync](docs/free-ride-sync.md) for limits and verification.

Build with submodules initialized and run build.cmd test on Windows.

Developers: [README-dev.md](README-dev.md) (build, launch, test), [docs/PLAN.md](docs/PLAN.md),
[docs/re-notes.md](docs/re-notes.md).

Follow progress on [justaddmp.com](https://justaddmp.com).
