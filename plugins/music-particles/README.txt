CyberDesktop music particles — default light, dark and color themes — 1.0.0

Beat marbles: 4×2 cells, 88 colliding round bodies, six lower paddles and three
evenly spaced four-blade windmills. Each windmill follows its own paired frequency
bands, with adjacent rotors turning in opposite directions. Four curled paper
blades have curved edges, shaded folds and a round hub. Each cubic silhouette
is approximated by eight convex triangles for real rotating Box2D collisions;
all three windmills retain four leaves. Paths and gradient brushes are cached.
Upward-sweeping contacts provide bounded extra lift
and briefly brighten the rotor; contacts have a cooldown and silence adds no
impulses. Rotors gradually brake to rest with silence. The same Box2D world handles
all paddles, blades and ball collisions. No per-frame geometry or texture rebuild.
Vortex particles: 2×2 cells, 64 colliding rigid bodies inside a circular enclosure.
Each vortex particle is permanently bound to one of 64 logarithmic frequency
centers in 20Hz..16kHz, interpolated from the host's existing 63 spectrum bands.
The Hz identities remain fixed across motion and sample-rate changes;
frequencies outside the current source range remain silent. Each band has its
own onset impulse and weak orbital guidance. Particle radii are 3.1..4.3px,
so visible sizes and physical masses differ. Low drag, 0.88 restitution and
opposing band-driven directions allow free flight, momentum transfer and wall
rebounds; there is no strong spring pulling bodies back to individual tracks.
The shared bass beat drives only the center pulse. Held tones do not manufacture
extra onsets. Speed is bounded, and quiet input applies extra drag until sleep.
Impact highlights and at most eight short contact markers come only from actual
Box2D hit events. Borrowed event spans are consumed and cleared every fixed step,
retaining their bounded vector capacity. Particle material keys use three finite
impact states; particle sprites remain one batch with no per-frame atlas rebuild.
FFT-only callbacks with sample rate 0 use the host's standard 20Hz..16kHz map;
a supplied sample rate still adjusts the available ceiling. Fresh spectrum
input starts envelope updates even for isolated frequencies below 30Hz.
New audio also requests a future background tick when motion is already idle;
an idle command itself carries zero elapsed time from the host.
Particle material cache keys remain independent of the audio envelopes.
Every outer edge retains 6 logical pixels. Contents preserve their proportions
and remain centered across the supported desktop cell sizes and display DPI.

Audio uses Desktop's existing audio.spectrum service. Attack/beat recognition
reuses Beat Machine's AudioMotion, and the band envelopes reuse Spectrum.
No independent device capture or FFT pipeline is started.

Both models use the existing CyberCanvas Physics2D/Box2D adapter at 120 Hz,
four substeps, fixed body/shape budgets, at most 100ms catchup and the
host.background bounded lane. The UI only sends envelopes
and consumes pointer-free snapshots, never steps models or blocks on a worker.
Published snapshots invalidate only their own widget. Silent input permits
natural settling; completed model motion and audio envelopes stop updates.
Hidden/reduced-motion instances unsubscribe and suspend; canceled tasks retain
their plugin module until owner-lane disposal finishes.

Particle materials use the shared DPI-aware primitive sprite cache and batching.
Appearance uses the shared WidgetAppearance roles and host default-theme palettes:
Complete stock presets are resolved to this family's softer colors: sky blue on
light paper, pale blue on slate blue, warm apricot for colored marbles and mint/sky
for colored vortex particles. The same resolution handles existing stock settings
and newly added instances; explicit custom color combinations remain editable.
Tonal ball shading only adds lighter tints, never dark ink or background colors.
accent selects ball/trail color, secondary selects enclosure/paddle color, and
foreground selects center/impact/paddle-highlight color. Ball shading can be
disabled for an exact single color. Background solid/gradient fill, gradient end
and angle, corner radius, background visibility and shadow are also editable.
Changes refresh only rendering and invalidate the finite sprite palette once;
they never restart audio, timers or the physics model. Actual native light, dark
and color previews are supplied for both sizes.
Physics duration diagnostics are disabled in normal use; explicit tests measure
CPU simulation and offscreen rendering, not GPU utilization or GPU duration.
Third-party notices: licenses/.
