# PhantomDust-NX · M3

Target platform is the original Switch under Horizon, at stock clocks. The
rendering goal is 1280×720 with a 33.33 ms frame budget and the original
30 Hz simulation. M3 interprets a bounded subset of the user-supplied retail program.

## Hardware check

Download PhantomDust-NX-M3 from the Switch retail startup probe workflow. Put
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

M1 ran 40 cases. M2 adds 4096 deterministic input triples for 20520 calls. -1 indicates a
split word failure and -2 an unaligned alias failure. Positive codes are
1 + 5 * vector index + function index (both zero based in guest.c).
The probe saves and restores both ends of RAM. This single-threaded subset
does not provide a general ABI or MMIO.

## M2 retail startup

M1 passed 40/40 on Switch. M2 retains those vectors and adds randomized
cases seeded with the title ID. The retail path uses a separate diagnostic
x86 interpreter, limited to 2 million instructions per pass. The NRO contains
neither retail bytes nor generated retail code. Only default.xbe is required.
Both runs remap RAM. Virtual disk, partition, title files and handles live
only for the duration of one run. Only probe.log is written on the SD card.

| Virtual cache | Title routine at 0x000B1440 | Stop at 0x00255085 | Kernel calls |
| --- | ---: | ---: | ---: |
| Empty | 129796 | 458844 | 832 |
| Populated | 128425 | 457473 | 793 |

These are local host instruction counts. Checkpoint result 0 means the
thread, title routine and expected IoCreateDevice stop were observed at
the matching final count. 1 means preparation failed, 2 means the expected
path was missed and 3 means the count diverged. The last 16 instruction
addresses and call arguments are logged. No frame has been rendered.
The next integration boundary is XPP device creation, ordinal 65, driver
0x00254dd8, extension 0x170, type 0x3a. Model the object and dispatch
semantics before continuing through this call.

For a local repeat with your verified USA executable use
`make -C nx retail XBE=/absolute/path/to/default.xbe`. Public CI tests
the synthetic XBE only. The separate offline PC pipeline completed with
12602 translated functions, 46 unresolved stubs and 3 manual functions.
Its output is excluded from Git. The Switch diagnostic does not link it.

The interpreter is scoped to the validated revision. It models one thread,
deterministic time, a monotonic heap, partial x87/SSE and a small in-memory
filesystem. No asynchronous timer delivery, actual controller devices,
GPU, audio or persistent saves. Treat matching counts as a regression
check, not a measure of emulator accuracy or gameplay performance.

## M3 USB and graphics initialization

M2 hardware passed both paths on the original Switch with 20,520 synthetic
calls and exact host instruction counts. Its measured startup probe times
were 67,173 and 66,948 us (includes logging; unrelated to frame time).

M3 implements guest device objects, DMA/contiguous allocations, an OHCI model
with empty ports and no USB transfers, and a separate 16 MiB NV2A register
aperture. It records PCI and AV configuration in memory. It distinguishes
initializing an empty DMA ring at a known allocation base from advancing
PUT over real GPU commands. The latter stops execution before acknowledging
GET or rendering. The linear pushbuffer parser validates packet bounds and
counts methods by channel. It rejects jumps and malformed packets.

| Profile | Stop instructions (host) | Kernel calls | Distinct ordinals |
| --- | ---: | ---: | ---: |
| Empty | 544374 | 885 | 44 |
| Populated | 543264 | 847 | 42 |

Both paths stop at PC 0x00246408 with GET 0x01668000 and PUT 0x01668280,
640 bytes, 32 packets, 128 methods, 0 draw-begin methods and method hash
0x54e3a8b9. A result of zero checks those host counts and the packet
parse. The log includes GPU and OHCI access counts. There are also 17
synthetic hardware/packet assertions shared by the host and Switch.
The diagnostic models register storage and limited side effects, not a
complete USB controller, NV2A, kernel or graphics backend. No commands
are rendered, no real controller transfers run, no clock modifications.

To avoid hardware round trips, run both host retail profiles with
`make -C nx retail XBE=/absolute/path/to/default.xbe` before building
a test NRO. Use the known USA revision; the NRO checks its SHA-256.
The next GPU integration work is to implement object bindings, method
dispatch, texture/vertex state and synchronization against these captured
initialization packets. The interpreter remains a bounded diagnostic
while the native static recompilation path needs integration.
