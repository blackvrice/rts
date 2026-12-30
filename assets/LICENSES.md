# Third-Party Asset Sources

Every third-party asset shipped with or loaded by the game is listed here. Add a row
whenever a new asset pack, sound, music track, or font is added. The license terms
must be confirmed from the original source before a public release (roadmap
`M9-E1-03`).

| Asset | Path in repo | Author / source | License status |
|---|---|---|---|
| Tiny Swords (Free Pack) — units, buildings, terrain, resources, UI elements, particle FX | `Tiny Swords (Free Pack)/Tiny Swords (Free Pack)/` | Pixel Frog — https://pixelfrog-assets.itch.io/tiny-swords | Not verified yet. The pack ships no license file; check the store page terms before release. |
| Orc axe warrior (still, idle, move, attack) | `art/orc_warrior/` | Generated on 2026-12-26 with PixelLab (Pixen and PixMiniMax, free trial plan), then edited. Prompts: `docs/16-ART-TEST-ORC-WARRIOR.md` chapter 3 | PixelLab terms allow commercial use and leave ownership with the user; outputs may not train other models. Not checked whether the free trial differs. Loaded by the game in place of the warrior. |
| Mana vein, human and orc mines | `art/mana/` | Drawn on 2026-12-28 by `scripts/draw_mana_art.py`, written for this project | Own work; nothing borrowed |
| Pegasus knight (still, wing beat, spear throw) | `art/pegasus/` | Generated on 2026-12-27 with PixelLab (Pixen and PixMiniMax, free trial plan), then edited. Prompts: `docs/18-ART-TEST-PEGASUS.md` chapters 2, 4 and 5. The flying spear (`pegasus_spear.png`) was drawn by hand | Same PixelLab terms as the orc axe warrior |
| Ground, water, shore and gold piles | `art/terrain/` | Generated on 2026-12-29 with PixelLab (Pixen, texture and top-down tileset tools, Tier 1 plan), then converted by `scripts/terrain_sheets.py`. Prompts: `docs/22-ART-ROSTER.md` chapter 11 | Same PixelLab terms as the orc axe warrior |
| Units and buildings of the dwarves, fae, monsters, humans, undead and demons | `art/dwarf_*/`, `art/fae_*/`, `art/monster_*/`, `art/human_*/`, `art/undead_*/`, `art/demon_*/` | Generated in December 2026 with PixelLab (Pixen and PixMiniMax), then converted by `scripts/unit_sheets.py` and `scripts/building_sheets.py`. The shots in `art/*_shots/` are drawn by `unit_sheets.py`. Prompts: `docs/22-ART-ROSTER.md` chapters 3 to 10 and 12 to 15 | Same PixelLab terms as the orc axe warrior |
| HUD panels, buttons, cursors and icons | `art/ui/` | Generated on 2026-12-30 with PixelLab (Pixen, Tier 1 plan), then converted by `scripts/ui_sheets.py`, which also draws the buttons. Prompts: `docs/22-ART-ROSTER.md` chapter 16 | Same PixelLab terms as the orc axe warrior |
| Effects and remains | `art/effects/` | Generated on 2026-12-30 with PixelLab (effect tool; the bones with Pixen, Tier 1 plan), then converted by `scripts/effect_sheets.py`. Recipes: `docs/22-ART-ROSTER.md` chapter 17 | Same PixelLab terms as the orc axe warrior |
| Gameplay sound cues | (none, synthesized at runtime by `SfmlAudioManager`) | Generated in code | Project code, no third-party license |

Notes:

- The original `Tiny Swords (Free Pack).zip` archive and its macOS `__MACOSX`
  metadata were removed from git on 2026-11-04. The extracted folder above is the
  tracked source of truth.
- `assets/audio/` is currently empty apart from its README. Record each `.wav` or
  `.ogg` file you add there in this table.
