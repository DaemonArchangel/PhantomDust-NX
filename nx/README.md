# PhantomDust-NX · M0

Target platform is the original Switch under Horizon, at stock clocks. The
rendering goal is 1280×720 with a 33.33 ms frame budget and the original
30 Hz simulation. M0 measures only loading. It never executes game code.

## Hardware check

Download PhantomDust-NX-M0 from the Switch image probe workflow. Put
PhantomDust-NX.nro and your own extracted USA retail default.xbe together
in `sdmc:/switch/PhantomDust-NX/`. Launch the NRO via hbmenu in full
application mode. Press + after the result. Each launch replaces probe.log
in that directory. Only the log is needed for diagnostics. Keep the ELF on
the host for symbolication.

The probe checks the same SHA-256 as install.ps1, decodes the retail entry,
checks the section table, copies headers and sections into zeroed 64 MiB RAM,
and compares the entry to pd-game-v2/src/main.c. Mapping time includes RAM
clearing and excludes hashing and SD reads.

## Build and integration

Run `make -C nx test` with native GCC on Linux for the synthetic conformance
fixture. Run `make -C nx` in devkitpro/devkita64 with libnx and switch-tools
for the NRO and ELF in nx/build. CI requires no retail inputs.

The buffer represents physical RAM only. The Windows runtime uses mirrored
virtual mappings. Before linking translated functions, verify 26-bit wrapping,
unaligned access and kernel address handling against xbox_memory_layout.c.
The Windows D3D11, XAudio2, XInput and threading backends are outside M0.
The PC installer and code generation pipeline are unchanged.
