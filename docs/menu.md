# Lustre: the F1 menu page

Lustre adds the page **Lustre / Settings** to SKSE Menu Framework. Press F1 to open the menu.
The page needs `SKSEMenuFramework.dll`. Without it, Lustre works from the INI only, and the log says so.

## What the page shows

**Top line:** **Enable Lustre (all effects)** (every effect on or off, the same as Shift+F4), **Save**, **Reload**, **Reset to Lustre.ini** (removes the saved menu file), **Only paints in use** (on by default: hides paints and tints with alpha 0).

**Paints** (face, body, hands, feet overlays) and **Makeup tints** (RaceMenu Makeup baked into the face skin): one folding card per paint. The card title shows the slot, the texture name and the effects that are on, for example `Face 1 - RedLipstick [Glitter, Gloss]`. Open a card to change it:
- one line of ticks: **Glitter**, **Gloss**, **Metallic**, **Shimmer** (any mix);
- then only the sliders of the ticked effects:
  - Glitter: **Brightness**, **Holographic** (a colour per flake; works only if the skin shader reads colour from the shine map);
  - Gloss: **Gloss strength**, **Gloss tightness** (high = small sharp wet highlight);
  - Metallic: **Metal strength**, **Metal tightness** (a foil shine in the paint colour);
  - **Edge softness** (Gloss and Metallic fade in from the paint edge; 0 = even);
  - Shimmer: **Shimmer strength** (a fine, dense, soft pearl sparkle);
  - Colour (Glitter or Metallic): **Own colour** with a colour picker, else the paint colour.

**Folded sections** (click to open):
- **Glitter look (all paints):** amount, flake size, brightness, flash angle, flash sharpness, random twinkle and its speed, glints from the sun and lamps.
- **Glitter colour (all paints):** use the paint colour, default colour, colour strength, saturation.
- **Advanced:** glitter highlight tightness, glow between flashes, tint layer film, updates per second.

Changes show at once. They are lost at game exit unless you press Save.

One paint has one highlight tightness and one shine colour: with several effects on one paint, Gloss wins the tightness and Metallic wins the colour.

## Glitter on tint masks

The game paints tint masks (blush, cheeks, lips, eyeliner) into one face skin texture, so no separate shape exists. For a ticked tint, Lustre makes its own layer:
- It takes a free `Face [Ovl#]` slot (one that draws nothing) and reads the tint mask file (any DDS format, BC7 included).
- The layer's colour is a thin film in the tint colour, with the mask as its opacity: **Tint layer film** (default 0.30). The flakes need some opacity to show, because the game scales the shine by it.
- The flake shine is raised by 1 / (film x tint alpha), up to 20 times, so thin films still sparkle.
- The film makes the tint slightly stronger. Lower **Tint layer film** if the colour changes too much.
- The tint colour and alpha are read when the layer starts. After a change in RaceMenu, clear and set the tick again.

## Files

- `Lustre.ini` is the base file of the mod. The menu does not change it.
- `Lustre_menu.ini` holds the saved menu values. MO2 puts it in Overwrite. Its values win over `Lustre.ini`.
- Keys for one overlay (slot key = face, body, hands or feet + the number): `On.face1=1` (0 = off), `Color.face1=255,120,200`, `Bright.face1=1.5`, `GlossOn.face1=1`, `Gloss.face1=0.6`, `GlossPower.face1=80`, `GlossSoft.face1=0.5`, `Holo.face1=1`, `MetalOn.face1=1`, `Metal.face1=0.5`, `MetalPower.face1=30`, `ShimmerOn.face1=1`, `Shimmer.face1=0.5`. `ShowUsedOnly=1` keeps the menu filter. Tint keys use `tint` + the index in the player tint list, for example `On.tint3=1`. `TintFilm=0.3` sets the film. These keys also work in `Lustre.ini`.

## How it works

- The page runs on the menu framework's thread. It edits its own copy of the settings and hands each change to the game's main thread. The main thread applies the change at the start of the next frame.
- The main thread lists the overlays once a second and gives the list to the page.
- A change of amount or flake size makes new flakes for the running overlays. A change of sharpness makes a new flash curve.
- The ImGui functions come from the framework DLL by name (`igCheckbox`, `igSliderFloat` and others; cimgui signatures). `AddSectionItem("Lustre/Settings", page)` adds the page.
