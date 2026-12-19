# Native POSIX development (L5)

The platform direction is Linux x86-64 first (Steam Deck), with a portable
POSIX runtime and Vulkan as the shared accelerated NV2A backend. BSD and macOS
must not depend on Linux-specific APIs outside a small platform adapter.
Nintendo Switch continues on the separate Horizon path; the intended hardware
GPU prototype there is NVK/Vulkan, before any deko3d work.

L1 links the existing static-recompiler runtime to a POSIX launcher, installs
the Linux x86-64 signal context adapter for trapped MMIO, enables OHCI and APU
trapping, and pipes software-rendered guest framebuffers and mixed audio through
SDL2. SDL2 is used for window/event/audio handling, not as an NV2A GPU
implementation. The software path is intentionally a diagnostic reference,
not the performance renderer. The Windows D3D11 backend remains unchanged in
purpose. Vulkan hardware rendering, FMV/WMA codec support, complete controller
validation and actual gameplay are not yet established.

## Native build (developer machine or Steam Deck build environment)

Required: C compiler, CMake 3.20+, pkg-config, Python 3 with Capstone 5.0.9,
SDL2, libepoxy and OpenSSL development headers. For Ubuntu/Debian:

```sh
sudo apt-get install build-essential cmake ninja-build pkg-config python3-venv libssl-dev libsdl2-dev libepoxy-dev
python3 -m venv .venv
. .venv/bin/activate
pip install capstone==5.0.9
bash build-linux.sh /absolute/path/to/extracted
bash play-linux.sh /absolute/path/to/extracted
```

Use a development environment or container on Steam Deck rather than modifying
the read-only SteamOS system partition. The extracted directory must contain
the supported USA retail default.xbe and the original disc files. The pipeline
checks the same SHA-256 as the Windows installer. Original assets and generated
retail translation are not committed or uploaded by public CI. The executable
is a native ELF, not a Windows executable run by Proton. Public CI uses only
the repository's synthetic XBE and explicitly labels its artifact synthetic;
it cannot play the retail game.

Options: `--headless` (no window), `--init-only` (stop before executing guest
code), `--save-dir DIR` (default: XDG data directory under phantomdust).
Logs from play-linux.sh are in `$XDG_STATE_HOME/phantomdust` or
`~/.local/state/phantomdust`. F11 toggles fullscreen. Initial window defaults
to 1280x800, with the guest reference image at 640x480 and aspect preserved.
No performance/stock clock claim until the Vulkan path and hardware tests.

## Portability boundary

Shared kernel, NV2A command decoder, audio mixing and USB logic remain C.
Win32-shaped compatibility functions are implemented using POSIX services;
they do not load a Windows library. A Linux x86-64 ucontext/signal adapter is
needed for the current recompiler's raw MMIO loads/stores. Other POSIX hosts
need their own context accessor or explicit MMIO calls from generated code;
do not silently pretend those ports work. The fault bridge handles synchronous
memory faults and single-step traps, not SEH. Device callbacks run in the
fault context during bring-up, a known constraint that explicit lowering of
MMIO accesses should eventually remove.

The shared Vulkan backend should consume NV2A state, guest-memory surfaces,
vertex/combiner programs, draw batches and flips, preserving the software
path as a differential reference. Keep platform surface creation separate
from device/queue/resource code and avoid relying on proprietary Windows
graphics APIs, Steam-specific code or Switch-specific features in this core.

L2 adds case-correct resolution for recognized Xbox filesystem mounts (on
case-sensitive hosts) and a separate surface-independent Vulkan device core.
The Vulkan probe initializes the instance, chooses a graphics queue, clears
an offscreen image, copies to staging memory and verifies its pixels after a
fence. CI uses Mesa's software Vulkan driver; on Deck the same probe selects
the available Vulkan device. This is not yet connected to NV2A draws or
presentation. Build the probe with:

```sh
cmake -S xboxrecomp/src/nv2a/vulkan -B vk-build
cmake --build vk-build
./vk-build/nv2a_vk_probe
```

L3 packages a developer bundle containing only generic runtime libraries,
a native launcher object, and the pinned Capstone wheel. On x86-64 Linux
with GCC and the SDL2, epoxy and OpenSSL 3 runtime libraries installed,
extract it and use `bash build-linux-bundle.sh /path/to/bundle /path/to/extracted`
from the matching source commit. That performs local translation and linking
without needing CMake or root access. This is a Linux-specific build helper,
not a runtime dependency or a substitute for the portable CMake build.

L4 enables the guest function-entry ring during bring-up and prints host RIP,
the executable main address, fault VA, guest registers and recent indirect
calls with async-signal-safe output on unhandled MMIO/access violations.
Disable function-entry tracing for performance work with RECOMP_FN_WATCH=0.

L5 implements sparse virtual Xbox partition files in the save directory, the
retail partition table at sector 4 and volume-directory queries; title/user
data are routed into that directory rather than the extracted disc. Desktop
POSIX enables lazy host-event shadows for guest-built KEVENT headers by
default (override RECOMP_TITLE_KEVENTS=0 for investigations). This resolves a
native fault in the first graphics interrupt during retail startup.

The retail XBE-only headless test reached NV2A DMA processing and attempted
to read disc content (system/dbfont.ddx, system/spec77.ddx, sound/DSP_Menu.bin,
sound/common.bin, setup/soundparam.dat). Those files were absent from the test
input, and a subsequent guest-memory fault remains to be investigated with a
complete extracted disc. The retail game has not booted to its menu yet.
Use a complete extracted copy for the first hardware diagnostic, and collect
latest.out/latest.err from play-linux.sh after the run. No proprietary XBE,
translated code or asset files belong in the public CI artifacts.
