# Scene3D V1 runtime

Production code now includes the public `render.scene3d` C ABI, isolated hardware worker, common GPU bridge, glTF importer/PBR renderer, official ORBIT component, and standalone SDK preview adapter. Desktop integration remains in the private core; all runtime, SDK and official plugin sources remain in this public repository. See `sdk/docs/SCENE3D.md` for the frozen contract and supported assets.

## Modules

- `Session`: owner-thread facade, bounded protocol/queues, worker admission and DXGI headroom, pause/idle recovery and latest-frame adoption. No model file parsing or image decoding on the UI thread.
- `Engine` / `Device`: Diligent D3D11 hardware FL11_0, actual host adapter LUID, 4×MSAA, PBR/IBL, directional depth shadows and premultiplied transparent BGRA.
- `Assets`: canonical root-confined bounded input snapshots and visible-size PNG/JPEG decoding. The upstream importer sees only the validated self-contained snapshot.
- `Animation`: upstream TRS/hierarchy/skinning, plus bounded cubic/weight interpolation and GPU morph deformation. Accessor descriptors isolate mutable primitive data; instance morph weights stay independent.
- `PipelineCache`: upstream persistent shader cache, bounded integrity envelope and atomic/nonblocking writes. Supported cache adapters supply missing v2.5.6 MSAA/shadow options without editing upstream sources.
- `runtime/render-bridge`: shared three-slot NT texture producer/consumer pools, packet framing and supervised owned processes, also used by Live2D. Acquisition always uses zero timeout. Late frames cannot replace newer retained output.
- `probe/`: independent M0 depth/occlusion/shadow/alpha/two-device qualification fixture. It is excluded from ordinary builds and is not the production plugin.

## Locked dependencies and license boundary

| Component | Lock | Role |
| --- | --- | --- |
| DiligentCore | v2.5.6, b036337d68be2353c9950a85929acf796b9a6d50 | D3D11/archiver/graphics tools |
| DiligentTools | 809313db98843b6fbff2f67299282672979a8532 | Mature glTF/texture loading |
| DiligentFX | cb380ac52100672b5762f595acfb6609e0ecc248 | PBR/IBL/shadow shaders |
| xxHash | 0.8.3 | Engine hashing |
| DirectXMath | Windows SDK | Camera/matrix/triangle intersection |
| tinygltf, stb, nlohmann-json, PNG/JPEG/TIFF/LZMA/zlib | Pinned Tools source / vcpkg dependencies | Mature asset support |

The overlay stores SHA-512 source hashes and builds only the selected D3D11 scene modules, statically with MSVC `/MT`. Other backends, sample UI and unrelated FX modules are disabled. `licenses/` retains required notices. Built-in model geometry, studio environment and animation fixtures are self-authored. No upstream user models are bundled.

## Core workspace commands

Reuse the existing `build/relwithdebinfo` directory; do not create alternate build trees to bypass a lease. Scripts serialize builds and limit affinity/parallel jobs to ten.

```powershell
./scripts/prepare-scene3d.ps1 -Jobs 10 -Refresh
./scripts/test-scene3d-runtime.ps1 -Jobs 10 -Benchmark
./scripts/test-scene3d-runtime.ps1 -Jobs 10 -Lifecycle -EnduranceSeconds 7200
./scripts/test-scene3d.ps1 -Jobs 10 # independent M0 fixture
```

Tests use fixed `Testing/plugin-3d` outputs outside `build/dist`. Fault cases affect owned workers only; the device-loss case injects a boundary error, never a driver reset. Actual TDR, DWM failure and desktop input fault simulation are prohibited. The 500-cycle and two-hour workloads have separate entry points; do not confuse a short functional pass with the long qualification result.

The endurance workload renders four independent 512-pixel scenes at 30 FPS with PBR/IBL/shadows. It writes atomic `endurance-progress.json` and a ten-second `endurance-samples.jsonl` trend for its own host and workers: OS CPU time, private bytes, working set, handle count, descriptor GPU accounting and host-only DXGI budget/usage. After a 30-second warmup, each process must remain within max(16 MiB, 5%) private-memory growth and eight additional handles, retain its worker PID, and average at least 27 FPS. Camera input is exercised every ten minutes.

Instrumentation remains bounded: at most 8,192 actual host-adoption timing samples, eight per ten-second window; worker CPU/GPU timing windows are initial bounded samples. The long trend is streamed to disk instead of accumulating in measured process memory. GPU timestamps do not describe utilization or two hours of continuous GPU timing, and the host DXGI counter does not include each worker's driver allocations.

Ordinary Desktop display performs no pixel readback. Test captures and standalone SDK CPU preview/export explicitly read GPU output with bounded nonblocking maps. GPU timestamps, CPU submission, descriptor accounting and process private bytes are distinct measurements; none is labelled GPU utilization or actual driver VRAM. Multi-vendor, real adapter-removal and physical multi-monitor qualification require their own hardware evidence.
