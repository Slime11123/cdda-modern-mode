# Cataclysm Survival Guide assets

The guide reads PNGs from the game's `gfx/survival_guide` directory. The number in a filename is the zero-based `order` from `data/core/help.json`.

- `2-3d-first-person.png` and `2-3d-overhead.png` show the terrain from the two 3D cameras. The dedicated camera chapters reuse these examples. A chapter can also provide `<order>-2d-classic.png` or `<order>-2d-modern.png`.
- `2.png` is the shared 2D example for Viewing. For each chapter, the guide tries the selected mode's capture and then the shared `<order>.png`. The article works when both images are absent.
- `shelter.png`, `navigation.png`, `supplies.png` and `workshop.png` are original pixel illustrations generated with OpenAI ImageGen. A chapter can use `<order>-illustration.png` in place of its themed illustration.

The gameplay examples are crops of the project's own game captures using the bundled UltimateCataclysm graphics. The crops exclude the player and HUD. See [asset attribution](ATTRIBUTION.md).
