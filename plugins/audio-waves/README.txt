Audio Waves 0.4.0 — real-time procedural 3D music visualization

Layouts range from 4x2 to 12x4 cells, including 10x4. Larger layouts increase both
particle count and point diameter. The luminous body uses the full tile; outer rings and
bloom may extend across the framing edge, as requested for this visualizer.
Tunnel (default), spectral halo and particle vortex share a bounded 64-row
spectrum history and the existing 2D bass/onset detector. Live 63-band FFT,
real sample rate, transient expansion, frequency corrugations, history travel,
soft particle highlights and independent camera pan/elevation/dolly.
No music decays to a quiet outline. Source loss does not create fake beats.
Ordinary left drag moves the desktop tile; Shift+left rotates the view.
Wheel zooms, double click resets. Pause/hide cancels audio subscriptions.
Colors, gain, density, point size, glow, deformation, travel speed, FPS,
themes and camera controls are provided in settings.

Vertex-ID instancing generates real three-dimensional particles and filaments
on the GPU. No normal-frame pixel readback or per-frame vertex-buffer upload.
Constant uploads are bounded and reported by opt-in diagnostics. This is not
volumetric simulation and the concept image is not loaded at runtime.
The isolated Scene3D worker owns GPU resources and respects existing budgets.
SDK and nlohmann_json MIT notices are included; backend notices ship with host.

0.2 reference-driven visual rebuild:
Continuous 64 emitted wavefronts, fine filament curves and rotating small shards;
non-clipping spectrum compression retains contrast at high levels. Beat crest
retention prevents history sampling from losing the strongest transient.
A floating-point HDR radiance target, two half-resolution bloom passes and
one final premultiplied tone-mapping pass separate sharp highlights and blue glow.
Orbital camera changes angle, elevation and distance. Disc-aware framing avoids
unnecessary spherical padding. DPI-specific point sizing preserves detail in the
new 8x4 layout; line width and exposure have settings.
Normal frames still use no CPU readback and no per-frame vertex upload.
History/draw constants upload 17712 bytes per frame; render targets cost
8*w*h + 16*floor(w/2)*floor(h/2) bytes in addition to common Scene3D output.
Reference-film audio is used only in explicit local verification, never shipped.

0.3 framing and footprints:
13 layouts, including 6x3 and 8x4. Actual spectral hulls drive a smooth centred
camera fit, with screen-space room for points/bloom. The default fill control is
96 percent. Side-view filming prioritizes filling the tile; full orbit remains
selectable. Portrait layouts recompose the tunnel using camera roll, and temporal
layer spacing follows the footprint aspect instead of stretching particle shapes.
The bounded CPU hull cache rebuilds only affected history rows; no new timers.

0.3.1 framing and retention:
Portrait tunnels follow the tall axis; side-view ring spacing adapts smoothly
to the projected footprint instead of reserving large blank bands. Close framing
permits a little edge overscan without stretching ring shapes. The same 64 rows
now retain five seconds by default, configurable from two to twelve seconds at
normal propagation speed, with fading reserved for the final 18 percent.

0.4 camera visits:
The tunnel camera alternates between orbiting the emitting head and framing the
whole wave from outside. At normal speed it makes one brief interior pass per
86-second tour. Turning off flythrough keeps both exterior shots. Visits alternate
direction; tunnel, halo and vortex have separate internal routes. Near-plane clipping keeps line segments finite
as they pass through the camera, without extra particle buffers or readback.
