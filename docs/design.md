# Lustre: design

Goal: RaceMenu paints and makeup (skee overlays and tint masks) with a real finish: glitter flakes that flash with light and view, gloss, metallic,
shimmer, and a more natural hair shine. Skyrim SE 1.5.97, SKSE, CommonLibSSE-NG 7.2.0. Standalone, no ESP.

## What the engine gives us

- A skee overlay is a copy of the skin shape (`Face [Ovl#]`, `Body [Ovl#]`, `Hands [Ovl#]`, `Feet [Ovl#]`) with its own material (FaceGen tint material).
- Per overlay the plugin can change the specular power, specular scale and specular colour.
- A texture slot can hold a texture object whose D3D11 texture the plugin owns and uploads each frame. The specular map (slot 7) is read per pixel.
- Overlays blend by their alpha, so any shine only shows where the paint is opaque. An overlay with alpha 0 draws nothing.

## Flakes (Glitter)

Real glitter is many tiny mirrors. Each flake points its own way and flashes when its mirror lies halfway between the eye and the light.

- Each target overlay's slot 7 (specular) gets a unique placeholder texture object (`Textures\Lustre\flake_N.dds`, loaded through the engine's
  texture cache). The plugin replaces that object's contents with its own 1024 x 1024 RGBA8 flake map. No texture set is reloaded: on stop the
  original texture object goes back in (a reload of paths the engine cannot resolve would leave null textures).
- A flake has a pixel position, a size, a peak level, a random mirror direction (uniform on the sphere), a phase and a speed.
- About 30 times a second the plugin takes the direction from the bone under the overlay (head, spine, hand, foot) to the camera, and the
  direction to the light (the sun outdoors; indoors the strongest active lamp near the head), both in the bone's space. The half vector of the two
  is compared with each flake's mirror: inside `AngleCone` the flake flashes. An optional random twinkle (`TimeTwinkle`, `Speed`) adds flashes in time.
- The map is uploaded at the end of each frame (`UpdateSubresource`). The engine's own highlight still decides where light falls on the paint.
- Colour: the material's specular colour = the paint tint (or a chosen colour), saturation lifted, mixed with white (`ColorMix`).
  Holographic: a colour per flake in the map with a white material colour (this needs the skin shader to read colour from the map).

## Gloss, metallic, shimmer

- Gloss: the spec map between the flakes holds a level = strength x 6 / the material specular scale, so it does not grow with the glitter brightness.
  Its own highlight tightness (specular power).
- Edge gradient: the paint's shape (its texture alpha, or the tint mask) is blurred twice (box blur, radius = Edge softness x 40 px);
  factor = smoothstep((blur / shape - 0.5) / 0.5). The gloss fades in from the paint edge.
- Metallic: a base level x 12 / scale with the material colour = the paint colour.
- Shimmer: a second flake list (12 % of the map, 1 px, soft sin^2 twinkle, wide cone).
- One overlay has one specular power and one specular colour: gloss wins the power, metallic wins the colour.

## Makeup tints

RaceMenu Makeup tints are painted into one face skin texture, so no separate shape exists. For a chosen tint the plugin takes a free
`Face [Ovl#]` slot and gives it:
- a diffuse film in the tint colour with the tint mask as alpha (`TintFilm`), so the flakes have some opacity to show in;
- the flake map; the shine is raised by 1 / (film x tint alpha), up to 20 times.

The tint list comes from the player's runtime data (tint masks and their live overlay copies). Mask files are read loose through the Data folder
or from BSA archives through the engine's resource stream, decoded with DirectXTex (any DDS format, BC7 included; an own decoder is the fallback),
resampled to 1024 x 1024 and scaled to a peak of 1.

## Hair

See `hair.md`: material values (specular scale, power, colour, soft/rim/back lighting) on the player's hair-tint shapes, set each frame and put back when off.

## Changes the engine undoes

- A clothes change or an overlay refresh reloads an overlay's material: the plugin sees its texture object gone, stops that target and starts it again.
- SMP rebuilds hair shapes: the hair values are written every frame.
- On game load everything is stopped and restored.

## Settings and menu

`Lustre.ini` (base) and `Lustre_menu.ini` (written by the F1 page, wins over the base file). See `menu.md`.
`Stats=1` writes a timing line every 10 s (frames, flake updates, uploads, cost).

## Keys

- Shift+F2: read the INI files again.
- Shift+F3: write the overlay list to `Documents\My Games\Skyrim Special Edition\SKSE\Lustre.log`.
- Shift+F4: enable or disable Lustre.

## Versions

- 0.1: flake map in the overlay's specular slot.
- 0.2: flashes by angle (camera); 0.3: flake colour; 0.4: the sun as the light.
- 0.5: F1 page (SKSE Menu Framework).
- 0.6: glitter on makeup tints.
- 0.7: gloss as its own effect, with the edge gradient.
- 0.8: lamp glints indoors, holographic flakes, metallic, shimmer; card layout of the F1 page.
- 0.9: hair card.
- 0.10: renamed from Glitter to Lustre (the old INI names are still read).
- 1.0.0: first release.
- 1.0.1: fix for a crash when an effect was switched off on some setups (UBE head paths): Lustre no longer reloads texture sets; it swaps only its own texture objects and puts the exact originals back. Faster: flakes outside the paint shape are dropped, and a layer is not redrawn while the view, light and settings stay the same and nothing twinkles in time. Each hair shape is logged once.
