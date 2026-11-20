# Isolated Scene3D service (ABI 1)

Include `sdk/services/Scene3D.h` for C or `sdk/cpp/Scene3D.h` for the optional C++ facade. Query `render.scene3d`, version 1, through the unchanged `CdServiceHostApi`. `CdFrame` remains premultiplied RGBA CPU pixels; `render.output` remains a Direct2D contract. Neither is a 3D context. An old host returns `UNSUPPORTED`; plugins can show a version message or declare the required service in their descriptor. Keep unrelated 2D rendering available.

The plugin owns one scene. All API calls belong to its UI owner thread. Strings are borrowed only for `configure` and copied immediately. `configure(NULL)` unloads. The C++ facade unloads on destruction. Service tables accept the 40-byte v1 prefix; inspect `struct_size` before using the appended `current_pass` and `invalidate` functions. Snapshot/capability outputs accept a prefix of at least eight bytes, write no more than its declared capacity, and return the actual written size.

## Configuration and drawing

Use a local `.glb` / `.gltf` path, relative to the plugin directory or absolute. `builtin:orbit`, `builtin:skin`, and `builtin:morph` are self-authored demonstrations. Canonical asset reads, validation, decoding, shader compilation and GPU rendering occur in a supervised process. External resources must remain inside the model's canonical directory; network resources, directory traversal and symlink escapes are rejected. No Desktop database is opened by a scene worker.

Set `struct_size`, option flags, a 30/60 FPS limit, local logical `bounds`, finite camera values, speed, metallic, roughness and color. Coordinates are right-handed, Y-up, meter based; assets are normalized to fit the scene. Orbit yaw/pitch are radians, distance is 1.3–20, pitch ±1.45, speed 0–4, metallic 0–1, roughness .04–1. `CdColor` is straight sRGB; the renderer converts it to linear PBR factors. Color/metallic/roughness overrides apply to built-in demonstration geometry. External assets keep their materials. `PAUSED` freezes animation; `ANIMATE` off renders on changes only. A null/empty animation name selects the first clip; an unknown name fails with an actionable status.

Render UI according to `current_pass`: background=1, foreground=2, ordinary CPU fallback=0. The host retains both UI textures and composites background → shared GPU model → foreground. Call `invalidate` only for changed UI layers. Normal model animation does not rerasterize both UI layers. Keep drawing side effects out of render callbacks. The bounds must preserve the component's real grid padding (at least six logical pixels at each outer edge, including the host's own padding).

The output uses 4×MSAA color/depth, a real hardware D3D11 renderer, PBR metallic/roughness, image-based lighting, a directional depth shadow with PCF, and transparent encoded premultiplied BGRA. Hardware/format/MSAA failures are explicit; the runtime does not silently replace 3D with a software or flat-image renderer. Live2D and Scene3D cannot own the same instance simultaneously (`BUSY`).

## Input, status and persistence

Opt in to `ui.interaction`, and synchronously claim left-press capture before forwarding input; asynchronous picking cannot reclaim a desktop drag. Coordinates are local logical content coordinates. Forward release/cancel even outside the model bounds. Move messages are coalesced for 16 ms; press/release/cancel stay ordered. Drag orbits, wheel zooms, double click resets the configured camera. Picking intersects actual triangles, skin transforms and morph positions; it tests geometry, not texture-alpha cutouts. `selected_node` and world-space `hit_position` are asynchronous. `input_sequence` counts input represented by an adopted output frame, scoped with `epoch`.

Snapshot states are empty/loading/ready/failed. Read `message` for import, GPU, budget and timeout failures. `animations` is a valid UTF-8 JSON array of bounded display labels; `animation_count` is the full inventory count. Select `clip:0`, `clip:1`, etc. to address clips with empty or duplicate names; display labels come from model metadata. The official animation dropdown publishes these choices through `ui.settings_choices`. Explicit reconfiguration retries a failed worker. A new host device creates a fresh pool/epoch; stale pool messages cannot publish a frame. Settings and opaque instance state remain in the host process's storage. Persist camera values from snapshots rather than opening a worker database. The official ORBIT component demonstrates settings and state restoration.

## Supported assets and limits

| Feature | V1 |
| --- | --- |
| glTF 2.0 / GLB | Indexed/non-indexed triangles, finite TRS/matrices, hierarchy |
| Materials | Metallic/roughness, base/normal/AO/emissive maps, OPAQUE/MASK/BLEND, unlit, texture transform |
| Textures | PNG/JPEG, actual visible physical size decode, sRGB/linear roles |
| Animation | STEP/LINEAR/CUBICSPLINE TRS, quaternion normalization, skinning, GPU morph position/normal/tangent |
| Limits | 250,000 triangles, 2,048 nodes, 128 joints/skin, eight morph targets, 64 clips |
| Asset input | 64 MiB aggregate original files, 256 files; self-contained working snapshot ≤96 MiB |
| Textures | Source edge ≤4096; decoded visible texture payload ≤128 MiB |
| Rendering | Output edge ≤2048. Each session reserves 192 or 256 MiB including its host pool. Concurrent sessions share the adapter's current DXGI budget with 64 MiB of headroom. |
| Process | 1 GiB worker private-memory job limit, one process per job, bounded IPC and load/render deadlines |
| Cache | ≤16 MiB shader payload/file, directory ≤128 MiB and 128 files; atomic writes, nonblocking writer lock, integrity envelope |
| Rejected | Sparse accessors, non-triangle primitives, unknown required extensions, compressed geometry/texture formats requiring unavailable decoders |

Mesh/texture/morph payloads and render targets are charged before GPU allocation, with a bounded engine allowance. `gpu_bytes` is resource-descriptor accounting, not driver VRAM telemetry. `private_bytes` is sampled process private memory. CPU submission and GPU timestamps are separately named and collected only with bounded opt-in diagnostics. They are not GPU utilization.

Hidden scenes pause immediately and release their worker/pool after four seconds. Static ready scenes have no render/health polling timer. Shared NT surfaces use a three-slot producer pool, retained host surface, keyed mutex `AcquireSync(…,0)` and latest-only bounded adoption. No ordinary display pixel readback occurs. The common bridge is also used by Live2D. No DWM injection, desktop-input hook or compositor-private interface is involved.

## Worker recovery

Unexpected worker exit, disconnection, loading/render-progress deadlines and GPU
handoff deadlines trigger at most three automatic replacement attempts, after
1, 3 and 10 seconds. Model validation/import errors, malformed protocol and
admission/budget errors remain failed without automatic retries. A replacement
never overlaps a supervisor that has not finished retiring. Existing job,
memory, worker-count and GPU reservation limits remain in force.

Recovery keeps the latest synchronized camera and world checkpoint, including
entity poses and velocities, and creates a new output epoch and shared pool.
Unsynchronized interaction and the exact animation frame are not replayed.
Effect plugins resend their current audio/settings when the new epoch is ready.
Sixty seconds of healthy visible uptime grants a fresh retry budget on the next
failure; this does not add a resident timer to static scenes.

Hiding pauses recovery and releases the worker/pool after four seconds; showing
resumes pending backoff, but does not bypass an exhausted retry budget. Stop,
unload, destruction and explicit reconfiguration cancel old recovery callbacks.
Repeated plugin configuration notifications that only change visibility do not
reset a terminal failure or its retry budget. The lifecycle adapter requests an
explicit retry only when the renderer configuration actually changes.
Desktop exposes a localized **Retry** context action for terminal failures.
`Session::retry()` explicitly starts a fresh bounded recovery cycle and preserves
the checkpoint. Public plugin service ABI and model rendering are unchanged.
Bounded diagnostic snapshots include `restartAttempts`, `restartPending`,
`restartDelayMs` and `retryAvailable`; these do not enable periodic logging.

The `recovery` runtime test uses owned fault workers for crash/hang/retry tests
and verifies an independent scene continues responding. It never provokes a GPU
driver reset, touches DWM, or kills a worker belonging to the running Desktop.

## Standalone SDK preview

Minimal SDK tools keep the service optional. Build `build-sdk.ps1 -FullPreview` with the existing Qt and Cubism roots and the pinned `diligent-core[scene]:x64-windows-static-release` overlay dependency to enable both model previews. `CD_SDK_PREVIEW_SCENE3D=ON` can enable just the 3D preview in a source build. Keep the packaged `cyber_scene3d_host.exe` beside the preview executable and deploy Qt Core/Gui/Network. The SDK preview explicitly reads GPU output for CPU preview/export; its staging readback uses `DO_NOT_WAIT`. This is separate from Desktop's zero-readback display path.

V1 scenes have independent depth. Shared depth across desktop components, cross-component 3D physics, custom untrusted shader code and D3D12/Vulkan backends are outside V1.

The optional [shared-world extension](SCENE3D_WORLD.md) now provides explicit
multi-entity containers and optional Jolt Physics3D within those containers.
It preserves this service's ABI, camera/input and output composition contract.
