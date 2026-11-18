Neon Orbit 4x2 / 霓虹星环 — 0.3.0

Native procedural musical scene, 320x200 logical canvas, four outer margins
at least 6px. A circular core with 96 outward spectrum bars, tip lights, centrally emitted, rotating and growing triangle particles, spectral
star dust and live rippled reflection are drawn from geometry each frame.
The design concept bitmap is not used at runtime.

Uses the existing shared 63-band FFT service at 30Hz and AudioMotion onset
detector. Uses shared exponentially smoothed logarithmic bands, individual star
bands and separate bass impulses. Silent playback retains ambient movement.
Hide/pause/reduced motion stop the timer and audio watches and release surfaces.

GPU-only Canvas output has no CPU pixel readback in Desktop. Retained compatible
surfaces and native Direct2D Gaussian blur compose the glow. CPU SDK previews
use layered strokes. Reflection samples the actual current scene with animated
horizontal ripple displacement and depth fading; no fluid/rigid-body simulation.
Geometry is bounded to 640 segments, stars to 552, reflection to 62 strips.
Cadence 30/60, gain, motion speed, tint, glow, triangles, stars, water, background,
pause and reduced motion are configurable. GPU submission timings are CPU wall
times, not GPU timestamp or utilization measurements.

0.2 follows the opening effect of BV1HLe8zWEWS: smaller mostly circular
outline, local two-sided spectral peaks, center-out particle lifecycles, two
GPU glow radii and a brighter widening reflection of the complete lit scene.
Triangular particles use a fixed 64-slot pool; runtime limit defaults to 36.
No per-frame particle body allocation or collisions.

0.3 replaces the deformed outer contour with evenly spaced radial spectrum bars.
Each bar follows its local frequency directly from the shared spectrum; silence
returns the bars to short ticks. The core remains circular, and the live reflected
scene includes the bars, tip lights, triangle particles and both glow radii.

Bar length has a gradual gain curve so stronger bands can stand above a dense
mix. Maximum length is 26.8 logical scene units. Silent bands remain short
ticks. The same geometry drives the tip lights and the reflection,
with no additional bars, particles, offscreen surfaces or animation callbacks.

Runtime FFT snapshots use sample rate/channels = 0 because they already contain
normalized logarithmic bands, not PCM. The model accepts this host metadata;
regression, CPU preview and GPU rendering checks use the same zero-rate format.

The radial display traverses each frequency once, preserving asymmetric peaks.
A short eased return arc blends the high/low endpoints without a hard seam;
the spectrum is not duplicated or mirrored onto the opposite half.
