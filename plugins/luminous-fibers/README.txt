流萤纤维 / Luminous fibers — 1.2.0

4×2 cells, 252 independently curved fibers, four per stable logarithmic audio
band. Uses Desktop's existing audio.spectrum 63-band subscription at 30Hz;
FFT-only sampleRate=0 callbacks are supported. No separate capture or FFT.
A seeded shuffle distributes all 63 frequency bands randomly across the field,
with four permanently assigned strands per band. Each strand has its own base
speed, onset response and curve. Relative positive spectral flux drives short
75ms growth bursts while sustained tones creep forward; a shared volume never
pumps the whole field. Frequency assignments do not shuffle during playback.
Tips only travel upward along
permanent multi-cubic routes with continuous fine bends; they never oscillate or retract with falling volume.
A strand fades at the top before it starts another growth cycle at its root.
Short transients light their own tips and cannot be erased before a tick.

Curves use eight joined native cubics per strand, retained once and progressively
revealed without stretching. Six reusable reveal brushes avoid per-strand clips.
A small DPI-sized atlas provides luminous tips in one shared sprite batch.
Thicker fixed-width antialiased strokes preserve saturated continuous lines
and a soft glow;
no per-frame path construction or main-frame CPU upload. The full shape and
tip halo reserve at least six logical pixels at every outer edge. Actual
4×2 previews use 320×200 output; the drawing is uniformly scaled.

Default night palette matches the approved design. Light/dark/color presets,
editable background/main/warm/highlight colors, glow, colored fibers, gain,
release and reduced motion share the same model and renderer.

Silent/stale input smoothly slows growth to a stop at its current position;
there is no shrink-back animation or endless idle timer. Fresh audio resumes
growth. Hidden/reduced-motion instances unsubscribe and stop updates; RAII
callbacks are canceled before their owner dies. Only this component redraws.
Opt-in bounded timing tests measure CPU model/submission, not GPU utilization.

Third-party notices: licenses/.
