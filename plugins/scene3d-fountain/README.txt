澜 / LAN — 3D musical fountain prototype 0.4.0

4×4 cells. Three central jets, eight crossing arches and sixteen perimeter jets.
Retained three-dimensional launch trajectories, GPU-instanced water tubes and
droplets, analytic water-surface impacts/splashes, planar jet reflections,
refracted procedural basin floor, animated ripples, metallic rim and nozzle lights.
63-band Desktop FFT, 30/60 FPS, pause, light/dark/color, monochrome tint, density,
droplet radius, gain and camera settings. No music keeps the base choreography.
Ordinary left drag moves the desktop tile. Shift + left drag rotates the scene;
wheel zooms and double click resets the camera. The optional direct-drag mode
explicitly reserves left drag for the scene. Release/cancel/pause frees capture.

Rendering stays in the existing isolated Scene3D worker with bounded buffers,
6,144 particle slots, 1,080 stream-segment slots and no normal-frame readback.
CPU launch/history generation and retained-buffer uploads are bounded per frame.
The prototype uses analytic ballistic water rather than a fluid-volume solver.
Four-edge 6 logical px safety belongs to the whole widget, not each internal cell.
The generated .design concept is local reference and is not a runtime texture.
SDK and nlohmann_json MIT notices are included. Backend notices are distributed
with cyber_scene3d_host. No new third-party dependency is introduced.

0.2 choreography and filming:
- Reuses the existing 2D Choreographer / PhraseClock through one pure C++ library.
- Auto/random, fan, arches, wave, sweep, duet, chase, blossom, weave and orbit.
- Beat sync, choreography rate, direction, spread, jet height/thickness, nozzle size.
- Central/arch/perimeter colors, uniform color override, animated colored lights.
- Orbit (default), cinematic pan/elevation/dolly and fixed camera modes.
- Camera speed is independent of water speed. Manual adjustment holds the camera
  four seconds, then smoothly resumes automatic filming. Fixed mode stays fixed.
- Existing airborne water retains launch trajectories when a nozzle turns.

0.3 rhythm and camera movement:
- Uses the shared 2D logarithmic bass/mid/treble mapping and transient detector.
- Fast pressure attack, beat accents on new water, density and existing underwater lights.
- Sustained tones do not repeatedly trigger beats; missing audio decays to base choreography.
- Automatic filming slowly changes distance and elevation as well as orbiting the scene.
- Camera motion remains independent of water speed, with existing manual hold/resume.

0.4 directional choreography:
Three-dimensional fan opening, inward/outward arches, waves, broad sweeps,
answering pairs, chasing, blossom opening, braids and orbit targets. Automatic
formations reuse the 2D choreographer's phrase choices and timing, with smooth
formation transitions and more responsive nozzle steering. Music and phrase
pressure combine without turning all groups into constant vertical columns.
Airborne water keeps its birth trajectories; all landing targets stay in the basin.
