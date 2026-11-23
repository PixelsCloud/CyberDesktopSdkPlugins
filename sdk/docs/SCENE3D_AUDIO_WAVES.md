# Procedural three-dimensional audio waves

The optional `CD_SCENE3D_WORLD_AUDIO_WAVES` flag exposes `builtin:audio-waves`.
Configure it through Scene3D, then send world commands with `type: audio-waves`
and exactly 63 finite `bands` in [0,1]. An ordinary model/fountain session rejects
these commands. The existing 2048-byte bound and owner-thread delivery apply.
No ABI structure layout changes.

Optional parameters: `sample_rate` [8000,384000], `gain` [.25,5],
`density` [.5,1.5], `point_size` [.5,2.5], `glow` [0,2], `amplitude` [.25,2],
`propagation` [.5,2], `camera_speed` [.25,2], `pixel_scale` [.5,4],
`line_width` [.3,2], `exposure` [.5,3], `fill` [.65,1]; booleans `light`, `beat_sync`,
`camera_motion`; RGB arrays `color`, `accent`; `style` tunnel/halo/vortex. The independent `builtin:space-creature` scene accepts `space-creature` commands without a style selector and animates three chains of luminous membranes above a rippling reflection. Frequency history modulates membrane size and radiance independently of the exterior camera.
`camera_path` is side/orbit; side is the default, prioritizing occupancy over end-on views.
The official component includes settings and 13 layouts, including 6x3 and 8x4 with six logical
pixels on each outer edge. Counts are columns x rows; cells are not square.

The worker reuses shared AudioMotion bass/transient detection. Smooth exponential
spectrum compression preserves differences in loud input instead of flattening
peaks at a hard clamp. Sixty-four frequency-history rows advance at 25 *
propagation Hz. Every row remains visible as it moves through history, preventing
alternate-row popping. Onset crests are retained until the next history sample.
Vertex/instance IDs generate spatial wavefronts, fine filaments, sparse particles,
rotating outline shards and a small emission core, using the real view matrix.

Default 8192 point instances, maximum 12288, plus bounded lines/shards. No per-frame
vertex-buffer upload or normal-display CPU pixel readback. History and eight draw
constants upload 17712 bytes/frame. A full-resolution RGBA16F radiance target and
two half-resolution RGBA16F blur targets produce actual HDR bloom. One tone-map
pass converts radiance to valid premultiplied BGRA8 in the common 4x MSAA output.
Analytic smooth falloffs antialias the internal geometry. Texture bytes are
8*w*h + 16*floor(w/2)*floor(h/2), charged before allocation along with the shared
Scene3D output. This is generative audio geometry, not volumetric fluid simulation.

Spectrum arrival reuses the scheduled render frame. Pausing/hiding unsubscribes
audio and uses normal worker suspension/reclamation. Source loss decays envelopes
and clears history. With a fixed camera and no remaining musical activity, frame
scheduling stops. Repeated unchanged silence does not send new world commands;
new audio wakes the effect. Automatic camera motion intentionally keeps frames
active and supports full orbit, elevation and dolly independently of history speed.
DPI is sent explicitly so a larger layout improves detail rather than enlarging points.

Ordinary left drag remains available to the desktop tile. Shift+left captures
rotation until release/cancel/pause; wheel zooms and double click resets. Manual
camera control holds automation four seconds, then resumes over 1.5 seconds.
Framing projects a bounded, cached hull of the retained spectrum, including FFT
knots, point displacement and glow padding. Its inward motion and centring are
smoothed; outward safety is immediate. Historical crests retain visible relative
beat motion. The normal UI exposes fill as 65..100 percent, default 96.
Portrait tunnel layouts recompose via camera roll; temporal layer spacing follows
the available aspect ratio. Particle and ring cross-sections retain their proportions.

Scoped verification: `cd_scene3d_tests audio-waves OUTPUT`,
`cd_scene3d_tests audio-waves-benchmark OUTPUT`, the official plugin's native
interaction executable and `cd-sdk test`. Benchmark GPU timestamps measure
worker commands, separately from CPU submission; neither is GPU utilization.
Source tracing is opt-in through `CD_AUDIO_WAVES_TRACE=1`, at most twelve samples
at one per second using incoming service callbacks rather than a polling timer.

`cd_scene3d_tests audio-waves-reference OUTPUT SPECTRUM.json` explicitly replays
bounded external 63-band data for visual comparison and can produce a short
local motion preview. The normal component never loads reference media, spectra,
or images. The benchmark accepts `large` as a fourth argument for 960x600 output;
the default is 480x300. These two sizes are a scoped check, not a full GPU matrix.
