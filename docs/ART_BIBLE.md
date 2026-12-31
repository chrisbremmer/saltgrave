# Saltgrave art bible

**Status: proposed. Not yet approved by the project owner.** The owner's
instruction is that the game should feel like a AAA release on the N64, with
no sacrifices. This document turns that into things that can be checked.

## The bar

A first-party-quality N64 game from the late years of the console. Concretely:

1. **Surfaces are smooth, not blocky.** Textures are bilinear filtered and
   polygon edges are anti-aliased, as on every well-made N64 game. Visible
   texel squares or stair-stepped edges are a defect.
2. **Every frame has a clear light and dark shape.** Pools of warm firelight
   against cold, readable shadow. Nothing the player needs is in pure black,
   and nothing is evenly lit.
3. **Characters read at a glance.** The hero is about 40 pixels tall. A
   character must be identifiable by silhouette and by two or three colour
   areas, and its facing must be obvious.
4. **Motion has weight.** Attacks have anticipation, a fast strike and a
   recovery. Hits answer with a flash, a pause, a sound and a reaction.
5. **Rooms look built and used.** Architecture has structure (bases, capitals,
   arches, steps), and each room has one thing the eye goes to first.
6. **Effects are shaped, not flat.** Telegraphs, fire, water and magic have
   gradients, soft edges and movement. A single flat-coloured disc is a defect.
7. **The interface is designed.** Frames, icons and type share one style and
   are readable from across a room on a television.

## Palette

- Stone: warm ochre to umber under torchlight, slate blue in shadow.
- The hero owns red and ember orange. No enemy or prop uses saturated red.
- Enemies own cold and sickly colours: grey-green flesh, violet shell, teal robes.
- Danger on the floor is red-orange; the boss's magic is teal.
- Loot rarity: white, blue, yellow, orange.

## Rules

**Textures.** 32x32 or 64x32, 16 colours each, drawn as shapes and not as
noise. Seams must tile. Each surface type has two or three variants so large
areas do not repeat visibly.

**Lighting.** Level light is baked into vertex colours from torches and
braziers, with ambient dark blue. Each room's centre must be lit by something
in the room, not only by the hero's glow. Characters take a warm key and a
cold rim.

**Characters.** Budgets: hero up to 950 triangles, common enemies 400 to 650,
boss up to 900. Smooth shaded, with material detail from small tiling
textures and vertex colour, not from polygon count.

**Effects.** Telegraphs show their shape, fill over the wind-up and never hide
the characters standing in them. Hit flashes last two or three frames and tint
rather than whiten the whole model.

**Interface.** 24 pixel side and 16 pixel top and bottom safe area. Body text
at least 10 pixels tall. Nothing overlaps.

## Budgets

| Item | Budget |
| --- | --- |
| Triangles per frame | 4,500 typical, 6,500 peak |
| Frame rate | 30, with no sustained drop in any room |
| Heap in use | Under 2 MB, so the game fits a 4 MB console |
| ROM size | Under 16 MB |

These are targets set from emulator runs. Hardware will decide whether they hold.

## The target scene

One scene is taken to the bar first and approved before the rest follows:
the Ossuary Hall with the Ashwarden fighting two Brine Husks and a Salt
Spitter. Frames `03-room2-corner`, `04-room2-middle` and the gameplay frames
in that room from `scripts/shots.sh` are the reference pictures.

## Known gaps against the bar

Kept current by whoever runs an art review. See the latest review notes in
`docs/ART_REVIEW.md`.
