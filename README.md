# Lustre

SKSE plugin for Skyrim SE: real-time glitter, gloss, metallic and shimmer on RaceMenu paints and makeup, plus natural hair shine. In-game F1 menu.

Lustre is an SKSE plugin for Skyrim SE 1.5.97 that gives RaceMenu face and body paints, SlaveTats and makeup tints a real finish. Each paint can get glitter flakes that flash with the sun, lamps and the camera, an even gloss that fades in from the paint edge, a metallic foil shine, or a fine shimmer. A separate card gives hair a softer, more natural shine. Everything is set live in the SKSE Menu Framework (F1) and saved to an INI. No ESP, no texture edits: the plugin writes its own shine maps into the existing overlay materials at run time.

## Features

- Glitter flakes: tiny mirrors that flash by sun, lamp and camera angle, with an optional random twinkle and holographic colours
- Gloss: a wet shine with its own strength and tightness, faded in from the paint edge
- Metallic: a foil shine in the paint's own colour
- Shimmer: a fine, soft pearl sparkle
- Makeup tints: blush, lips and other RaceMenu Makeup baked into the skin get their own glitter layer
- Natural hair: shine strength, tightness and colour, light wrap, edge light and back light
- F1 menu: one card per paint, "only paints in use" filter, live preview, save to INI
- Built on CommonLibSSE-NG; DDS decoding with DirectXTex (BC7 included)

## Files

- `plugin/`: the SKSE plugin (CMake + vcpkg, `scripts\build_plugin.cmd`), `plugin/tools/dds_test.cpp` = offline check of the DDS mask reader
- `mods/Lustre/`: the MO2 mod as shipped (`SKSE\Plugins\Lustre.dll`, `Lustre.ini`, placeholder textures in `Textures\Lustre`)
- `docs/`: `design.md` (how it works, version notes), `menu.md` (the F1 page), `hair.md` (the Hair card)

Named Glitter up to 0.9.x. Lustre still reads `Glitter.ini` and `Glitter_menu.ini` when its own files are missing.
