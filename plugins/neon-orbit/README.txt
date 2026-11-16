Neon Orbit 4x2 / 霓虹星环 — 0.2.0

Native procedural musical scene, 320x200 logical canvas, four outer margins
at least 6px. Ring mesh, orbit dots, centrally emitted, rotating and growing triangle particles, spectral
star dust and live rippled reflection are drawn from geometry each frame.
The design concept bitmap is not used at runtime.

Uses the existing shared 63-band FFT service at 30Hz and AudioMotion onset
detector. Preserved host logarithmic bands, fast attack/slow release, individual star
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
