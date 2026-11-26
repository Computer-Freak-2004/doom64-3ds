# Changelog

## v0.5 - first working port

- Renderer
  - New PICA200 renderer (citro3d) replaces the DS GPU code
  - 60 fps (30 Hz logic, interpolated frames)
  - Widescreen on the top screen
- Bottom screen
  - Permanent map (native 320x240)
  - Level statistics and FPS display
  - Map zoom on SELECT
- Sound
  - Music via TinySoundFont and the Doom 64 SoundFont
  - Sound effects via ndsp
- Save games
  - 6 slots (saved by replay)
  - Settings stored in `settings.cfg`
- Stability
  - Debug log (`log.txt`) and readable error screen
  - Fixes for sky scrolling, level 21, exit crash and save checksum
