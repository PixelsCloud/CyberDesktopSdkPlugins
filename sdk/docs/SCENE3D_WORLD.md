# Shared 3D containers and optional Physics3D

`render.scene3d.world` version 1 extends an instance's optional `render.scene3d`
service. C ABI 1, existing struct prefixes, package format and ordinary 2D/Live2D
plugins are unchanged. Discover both services before use; declare the world
service in `required_services` when the plugin cannot operate without it.

The container imports independent GLB/glTF resources into one render scene. It
owns one camera, depth buffer, PBR/IBL lighting, directional shadow map and global
back-to-front transparency sort. Stable entity IDs identify picks and commands.
Ordinary desktop tiles retain independent cameras and two-dimensional tile order;
this service does not merge them into a global desktop depth buffer. A failed
entity import fails its container, while other containers remain separate worker
processes. UI text/background/foreground stay in the existing composition passes.

## Configuration

Include `sdk/services/Scene3DWorld.h` or `sdk/cpp/Scene3DWorld.h`. Configure with
ordinary `CdScene3DOptions` and a copied UTF-8 JSON document (at most 32 KiB):

```json
{
  "version": 1,
  "gravity": [0, -9.81, 0],
  "entities": [
    {
      "id": "ball",
      "asset": "builtin:sphere",
      "position": [0, 1, 0],
      "rotation": [0, 0, 0, 1],
      "scale": [0.5, 0.5, 0.5],
      "material": {"color": [0.1, 0.4, 0.9, 1], "metallic": 0.2, "roughness": 0.3},
      "body": {"shape": "sphere", "size": [0.5, 0.5, 0.5], "motion": "dynamic", "mass": 1}
    }
  ]
}
```

At most 32 unique IDs (1–64 characters), 64 constraints, 250,000 triangles,
2,048 nodes, 64 MiB input/geometry and 128 MiB bounded decoded images. Existing
per-worker/process/GPU and aggregate budgets still apply to the whole container.
The importer validates all sources before GPU upload, bounds the merged buffer,
remaps resource/node/skin/animation indices and preserves original materials.
No path IO, decode or simulation runs on the host UI thread. Configuration parsing
on the UI thread is bounded by the JSON byte/count limits. Relative entity assets
resolve against the plugin directory; `.cdscene` files resolve against their own
directory. The worker performs canonical path validation. Nested containers are
rejected. Instead of inline `entities`, configure `{"version":1,"source":"scene.cdscene"}`
to load a document in the worker; optional `state.entities` restores its checkpoint.
The host only validates the bounded path/string, and the worker validates the
referenced document, entity identities and contained asset paths. `.cdscene` files can also be selected through the ordinary model picker.

Coordinates are right handed, Y up; transforms use metres and XYZW unit
quaternions. Root placement is fit for display as one group without changing
simulation units. `scale` affects the render asset; `body.size` is the explicit
full collision dimensions in metres, not a second scale multiplier. `parent`
references another ID and must be acyclic. Bodies must be world-root entities.
`visible: false` hides geometry and picking, `castsShadow: false` disables its
shadow. Both default true. Material factors are glTF **linear** values; UI color
pickers must convert sRGB. Transparent factors use the common premultiplied output.

The selected clip from each imported resource is combined into one shared
timeline. Shorter clips hold their final value until the longest clip loops.
`animation` in an entity selects its source clip index (default first). An entity
root pose composes with its imported node animation. Static scenes schedule no
continuous frames; animated scenes use the existing requested 30/60 FPS cadence.

## Physics3D

The optional worker-only adapter uses pinned **Jolt Physics 5.5.0**, MIT, SSE2
baseline, static `/MT`; plugins and the C ABI do not link Jolt. Check the
`CD_SCENE3D_WORLD_PHYSICS` capability before submitting bodies. Build with
`CD_SCENE3D_PHYSICS=ON` and the SDK `joltphysics` overlay. The rendering-only
configuration remains supported with this option off (`build-sdk.ps1 -FullPreview -WithoutPhysics3D`).

Explicit box and uniform sphere collision proxies support static, dynamic and
kinematic motion. Bodies expose mass, friction, restitution, linear/angular
damping, initial velocity/angularVelocity and gravityFactor. CCD uses Jolt's
linear cast mode. The fixed step is 1/60 s, with at most four steps per frame;
elapsed time is clamped to 250 ms and excess steps are counted, never caught up
without a bound. Render transforms interpolate positions and normalized shortest
quaternion paths between solver steps. The solver has 32 body, 1,024 pair,
2,048 contact and 64 constraint bounds, a 2 MiB temporary arena and a single-thread
job adapter. Body/constraint/allocator lifetimes belong to that worker world.

`constraints` entries accept `type: "hinge"` or `"distance"`, `bodyA` and optional
`bodyB` (omitted means world). Hinge `anchor`/`axis` are world-space, with optional
`minAngle`/`maxAngle` radians. Distance constraints use world `anchor`/`anchorB`
and `minDistance`/`maxDistance` metres. The runtime does not silently create
triangle-mesh collisions, soft bodies or a Box2D approximation.

Natural Jolt sleep stops worker render/simulation timers after all bodies and
animations become idle. An impulse/velocity/pose command wakes the relevant body.
Pause and hidden state stop time; hidden retirement checkpoints the scene before
releasing its worker and textures. No simulation of accumulated hidden time.

## Commands, checkpoints and lifecycle

Commands are copied JSON, at most 2,048 bytes:

```json
{"type":"impulse","id":"ball","value":[0,2,0.5]}
```

`velocity` uses `value` plus optional `angular`; dynamic and kinematic bodies
accept it. Only dynamic bodies accept `impulse`. `pose` requires `id`, `position`
and `rotation`, plus optional `scale` for nonphysical entities. Physical collision
size is immutable until reconfiguration. `reset` restores the original manifest
poses and initial velocities, including after checkpoint recovery. Commands are
sequenced with pointer input. Invalid synchronous arguments return an error;
worker-side rejection appears as `commandError`/`rejectedSequence` in snapshots
without destroying a healthy scene. Hidden/unready hosts return busy.

Snapshot size-query includes its trailing NUL. `cdsdk::Scene3DWorld::snapshot`
performs the bounded copy into a caller-owned string. Snapshots contain entity
poses, velocities, selectedEntity, inputSequence and physics steps/contacts/dropped
steps. Metadata is cached at up to 10 Hz or when activity changes. Put its
`entities` array into configuration `state.entities` to restore; keep the original
manifest as the reset baseline. A missing state preserves a running world when
only cadence/camera/material options are reapplied. ORBIT persists this checkpoint
with settings and camera. Double-click resets camera and world.

All facade calls use the owner UI thread and borrow no backend objects. A null
configure unloads; the C++ facade also unloads on destruction. GPU transport,
retained-frame deadlines and recovery are shared with Scene3D. World configuration
is one atomic scene replacement, not incremental cross-tile ownership.

## Examples and acceptance

`cdsdk::scene3DWorldPreset("shared")` and `("physics")` return self-authored
process-lifetime documents without IO. Their source `.cdscene` documents are
installed in `share/cyberdesktop-sdk/scenes`. The installed `examples/shared-world`
builds without Qt/Jolt/private source. ORBIT offers model/shared/physics modes,
colors, pause, shadows, IBL and existing camera/layout settings, with four-side
6 logical-pixel margins.

Repository tests cover actual depth, order-independent shared transparency,
cross-object shadows, closest stable-ID picking, collisions, floor contact,
natural sleep/wake, constraints, restoration, ABI, preview and native composition.
Reports identify measured GPU timings separately from CPU submission. Hardware
vendor, true mixed-DPI/multiscreen and adapter-removal qualification require the
corresponding hardware; worker fault simulation is not a driver-removal test.
