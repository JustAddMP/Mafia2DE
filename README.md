# Mafia II: Definitive Edition — Co-op

**0.1.0 development preview.** Press F8 for the UDP lobby and settings. Host a session
or join by IPv4 address, optionally followed by a port. Default UDP port 27961.
The launcher supports --host, --join ADDRESS, --port PORT and --name NAME.
Private sessions bind to loopback. Explicit hosts advertise a lobby on local
networks over UDP 27962. Use a trusted network.

The shared Core handles matching builds, passwords, connection state, ready
status and kicks. Live gameplay has not been tested on this build. Empire Bay
Free Ride is single-player. Shared player avatars, vehicles, missions and
Steam invites are still under development.

Build with submodules initialized and run build.cmd test on Windows.

Developers: [README-dev.md](README-dev.md) (build, launch, test), [docs/PLAN.md](docs/PLAN.md),
[docs/re-notes.md](docs/re-notes.md).

Follow progress on [justaddmp.com](https://justaddmp.com).
