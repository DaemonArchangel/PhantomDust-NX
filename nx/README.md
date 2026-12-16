# PhantomDust-NX · M1

Target platform is the original Switch under Horizon, at stock clocks. The
rendering goal is 1280×720 with a 33.33 ms frame budget and the original
30 Hz simulation. M1 measures loading and tests synthetic translated functions. It never executes game code.

## Hardware check

Download PhantomDust-NX-M1 from the Switch image probe workflow. Put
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
The Windows D3D11, XAudio2, XInput and threading backends are outside M1.
The PC installer and code generation pipeline are unchanged.

## M1 conformance

M0 hardware baseline for USA retail was 17 sections, 4128896 image bytes,
entry 0x00145b19 and 12022 us mapping time on one run. This is a startup
measurement, unrelated to frame time.

M1 regenerates five functions from xboxrecomp/tools/conformance/test.xbe
in host CI and compares them with synthetic.inc. To reproduce, install
capstone==5.0.6 and run `cd nx && python3 lift.py > synthetic.inc`.
The generated shift masks the count to five bits. Compile with -fwrapv for
32-bit signed multiply wraparound. These accommodations apply only here.

Guest result 0 means the RAM checks and 40 calls passed. -1 indicates a
split word failure and -2 an unaligned alias failure. Positive codes are
1 + 5 * vector index + function index (both zero based in guest.c).
The probe saves and restores both ends of RAM. This single-threaded subset
does not provide a general ABI, MMIO, or retail code execution.
