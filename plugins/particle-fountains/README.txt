CyberDesktop multi-nozzle musical fountains — 1.11.4

Cluster, Weave and Chase are available at 4×2 and 8×2; Radiant is available at 4×2:
- Cluster / 花簇喷泉: six rotating petals around a tall central flower core.
  Combines Column and Fan; default 7,200 particles.
- Weave / 交织喷泉: eight sources combine two layers of inward crossing arches and outward wings.
  Combines Arches and Duet; default 7,200 particles.
- Chase / 逐浪喷泉 4×2: nine nozzles; retained instead of the seven-nozzle Wave.
  Default 7,200 particles.
- Chase / 逐浪喷泉 8×2: seventeen nozzles, default 7,200 particles.
- Cluster / 花簇喷泉 8×2: fourteen nozzles form two phase-offset flower crowns.
- Weave / 交织喷泉 8×2: sixteen side nozzles form layered crossing bridges with outward wings.
  The two wide Cluster/Weave compositions default to 7,200 particles each.

All fountains default to base count 4,800, density 1.5x, radius 1px and speed 1x.
The effective default count is 7,200 particles for every composition.
Base count times the configurable 1–3 density multiplier determines the actual
pool. Base-count limits are doubled to 9,600 (4,800 for the 4×2 Chase), allowing
28,800 actual particles (14,400 for the 4×2 Chase). Defaults are shared by all layouts.
Radius (0.35–2.4px), motion speed (0.5–3), music gain and appearance remain
configurable. Light/dark/color previews and transparent backgrounds are included.
Every outer edge retains at least six logical px, including moving drops.

Physics uses bounded independent Box2D partitions and Boost.Unordered body lookup
(Boost Software License 1.0, included). Partitions adapt to shared world capacity;
particle count, fixed steps, collisions, motion and appearance remain unchanged.

Eight randomized movement families continuously vary direction, pressure and
spread. Per-instance runtime entropy diversifies instances. Phrase lengths vary
among 8, 12 and 16 beats; the three latest cues cannot repeat. Quintic three-beat
transitions blend two running trajectories. Random choreography can be disabled
independently. Flower cues blend rotation rates and opening pressure rather
than crossfading opposing petal positions; the flower silhouette remains intact.
Reduced motion/hide suspends physics, subscriptions and timers.

Every particle retains its own stable frequency and interpolated 63-band FFT
value. Raw positive spectral flux drives fast accents separately from sustained
amplitude. Base emission never stops. Music adds speed, density, tint and bounded
impulses. Airborne particles are never group-rotated to fake nozzle movements.
Floor restitution is 0.38; drops remain for one real second after first landing,
opaque for 0.75s and fading during the last 0.25s, independent of motion speed.

CPU Box2D runs at 60Hz/two substeps on the existing background lane. Particle
bodies do not collide with each other. Pools reuse bodies and shapes. Inactive
slots are disabled in Box2D until reused rather than remaining invisible floor
contacts. No per-frame bodies or textures are created.

The physics adapter's default interpolation behavior remains enabled for other
clients. Fountains explicitly skip history they never read, and batch-read only
linear positions/velocities of live bodies into retained buffers. No angular
state is copied per particle. A scoped parity benchmark compares paths, landing
ages and opacity with the non-optimized mode; no visual effects are removed.

Canvas::particles submits one DPI-aware GPU sprite batch per fountain, with no
CPU full-frame readback in production. Radius, density, musical response and the
physical step frequency are retained. Body/sprite storage uses actual counts;
pointer-free snapshots stay below the SDK's 1 MiB cap. UI and model particle arrays
allocate for the actual count. Four host snapshot slots retain the per-kind maximum
capacity within the unchanged process-wide 64 MiB budget. No particle is truncated.

Statistics remain opt-in and bounded. Model/submission timings are CPU wall time,
not GPU utilization. CD_FOUNTAIN_AUDIO_TRACE=1 captures twelve 1Hz samples;
value 2 captures at most 360 column-frame samples for explicit audio diagnostics.
No PCM is recorded. Third-party notices are in licenses/.

FFT callbacks deliver each spectrum immediately. The envelope timer adds only
new bass beats or a source-state transition, instead of resending the same FFT
on every timer tick. GPU packet generation hoists invariant color work and skips
invisible slots before packing; visible dots keep their stable IDs and colors.
The Desktop background executor permits up to eight lazy owner lanes on CPUs
with at least 16 logical processors, four on CPUs with at least 12, and two
on smaller systems. Threads start only when a lane receives a task. Explicit
1/2/4/8-lane overrides remain supported. This prevents two heavy particle
worlds sharing one busy lane while other CPU cores are available.

Dynamic colored lights are enabled by default. Nozzles span a cached rainbow
palette that cycles smoothly over sixteen beats and flashes on individual FFT
onsets. Disable Changing colored lights to retain the chosen monochrome color.
The color/intensity table is rebuilt only when appearance changes, never once
per particle. Physics stays at 60Hz; background snapshots are now published at
60Hz as well, with the host's configurable 30/60fps presentation policy.

Radiant / 放射喷泉 4×2 adds nine narrow streams from one shared central outlet.
Its ordered radial fan breathes and sways without becoming a distributed array.
Default 7,200 particles; the same optional colored lights and independent FFT
response, continuous emission and one-second bouncy landing apply.

Independent drops are partitioned into Box2D worlds of about 900 bodies.
All partitions run serially on the same owning background lane, with identical
static floor/wall shapes and material parameters. Both collision masks forbid
particle-to-particle contacts. Small worlds reduce Box2D 3.1's rejected dynamic
broad-phase pairs; neither particle density nor collision response is removed.
A paired trajectory/bounce/lifetime test compares the original single world.
CYBERDESKTOP_PHYSICS_PHASE_TRACE=1 explicitly prints one CPU phase average per
world after 300 steps, then stops sampling; default execution does not sample.

Presentation runs independently at the host's selected 30/60fps. Compact signed
1/256px position deltas preserve the previous/current solved Box2D states within
the bounded snapshot limit. GPU packing interpolates those actual states;
it never extrapolates or simulates replacement collisions. The presentation
subscription stops on hide/reduced motion; FFT/envelope delivery remains 30Hz.

Wide Cluster and Weave add a tall, filled central water curtain from x=320.
Four internal emission lanes continuously sample the width between the outer
trajectories. All retain the same concentrated vertical pressure, filling the
interior up to a high crown instead of tracing two edges or scattering low.
A narrow pressure range and high base music pressure keep it above the side jets.
All particles stay in the same Box2D/GPU pipeline. Crossing side streams double
at both sizes; phase-offset layers and total particle budgets are retained.
Orbit 4×2 and 8×2 are retired from the catalog, build and published packages.

Chase / 逐浪喷泉 12×2 extends the stage to 960×200 with twenty-five actual
nozzles and 7,200 default particles. Jet spacing, radius and vertical range
stay consistent; traveling phases use the full width instead of scaling an
8×2 image. It uses the same musical response, random cues and GPU batch.

Lighting pattern selects Per-stream colors (the existing default) or
Whole-fountain color. Whole mode uses one shared cycling hue across every jet,
while retaining individual spectral brightness and landing opacity. Switching
lighting patterns changes only the palette strategy and never rebuilds physics.

Radiant choreography retains its larger, faster whole-fan sweep and wider
pressure/opening range independently of the filled central main fountains.

Fixed particle pools bind an owner-thread BodyBatch once. Native body IDs are
validated at binding; body creation/destruction invalidates the batch, while
world retirement expires its weak lifetime token. Box2D move events update the
position cache after every original fixed step. Teleports update it immediately,
including disabled pooled particles. Frequency forces use preallocated batches.
Solver steps, particle counts, music delivery and rendering cadence are unchanged.
The --body-batch test compares against uncached access with identical input and
checks every particle position, landing age and opacity on every frame.

Snapshot storage follows the actual configured particle count, not its maximum.
Changing density retires the old background task and waits for its final readers
before allocating the replacement pool. It uses ordinary presentation callbacks
with a bounded replacement deadline; it adds no thread, wait or resident timer.
The last displayed frame remains available until the replacement publishes.
The worker starts with the full requested configuration, including small pools.
Reducing the count also releases the formerly larger UI particle copy.

World interpolation history is allocated only when CPU interpolation is enabled;
GPU presentation interpolation and particle motion deltas remain unchanged.
Between physics steps, unchanged particle poses are reused while immediate
music accents are updated. The --publication mode compares every frame field
and every particle field against full publication, including zero/small time
increments, audio onsets, source-rate changes, suspension and configuration.
