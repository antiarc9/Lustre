# Lustre: natural hair (Hair card)

The F1 page (Lustre / Settings) has a **Hair** section with one card, "Natural hair". It changes the material of the player's hair shapes
(every shape with the hair-tint material; eyebrows only with **Also eyebrows**). Nothing in the hair files changes.

## Controls

- **On**: the card's values go into the hair materials every frame (an SMP or RaceMenu refresh may write the hair mod's values back). Off puts the hair mod's own values back.
- **Shine strength (x)**: times the hair's own specular scale (1.00 = as the hair mod made it).
- **Shine tightness (x)**: times the hair's own specular power. Higher = a smaller, sharper highlight; lower = a soft sheen.
- **Shine in hair colour**: 0 = the hair's own shine colour (mostly white), 1 = the shine in the hair colour. Real hair has a white and a coloured highlight; about 0.5 removes the plastic white look.
- **Light wrap (soft)**: light wraps round the strands (soft lighting, the subsurface roll-off). Only when the hair has a rim/soft texture (slot 2).
- **Edge light (rim)**: a bright rim on the hair edges (rim lighting; low rim power = wide rim). Only with a slot 2 texture.
- **Back light**: light through the hair when the sun is behind the head (back lighting). Only when the hair has a back-light texture (slot 7).

The card lists the hair shapes it found. The log writes one line per hair shape when it is first found: its own values, flags and texture paths.

## Keys (Lustre.ini or Lustre_menu.ini)

`HairOn`, `HairShine`, `HairTight`, `HairColor`, `HairWrap`, `HairRim`, `HairBack`, `HairBrows`.

## Limits

- The highlight stays the engine's round highlight; a band of light along the strands (anisotropic) needs the shine map work (planned spike).
- Light wrap, edge light and back light need the textures above; hair without them shows a note instead of the slider.
