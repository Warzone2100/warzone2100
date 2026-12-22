# Particle effects data

Used by the effects drawn on the GPU, set in Options → Graphics → Effects. Cosmetic only: nothing here affects the game simulation or multiplayer.

Every `*.json` file in this folder is loaded in name order and merged key by key: a later file replaces an earlier entry with the same name. A material, a profile or a kind of weather is one entry. The tables in `chipTerrain`, `chipObjects` and `chipBindings` (ex. `weapon`) are merged too, so a mod can add its own file with just the entries it changes. Keys starting with `_` are comments.

## Debris chips

Small pieces of ground, rock, metal or wood thrown out by weapon impacts and by destroyed droids, structures and features.
They tumble, bounce in shrinking hops, slide to rest, lie flat and sink away. The sections below are in `chips.json`.
Players turn on the impact chips with Options → Graphics → Debris, and the destruction chips by setting Destruction Effects to Remastered.

### `chipMaterials`

Each material is what a chip is made of.

- `color` (required): `[[r, g, b], [r, g, b]]`, 0-255 sRGB. Each chip picks a color between the two.
  Ground materials read best a little darker than the terrain they come from.
- `shape` (default `clod`): `clod` or `rock` (chunky), `flake` (flat and thin), `splinter` (long and thin).
- `glossy` (default false): a strong highlight, for metal and ice.
- `bounce` (default 1): multiplies the profile's `restitution`.
- `crumble` (default false): the chip breaks up when it first lands, for sand and snow.
- `paintShare` (default 0): the share of chips from a hit or destroyed droid in its player color.
- `scorchShare` (default 0): the share of chips burned dark by explosive rounds and destruction.
- `hotShare` (default 0): the share of chips from explosive rounds and destruction that glow hot and cool,
  from yellow through orange to a dull red over about a second. They glow past the bloom threshold under HDR lighting.

### `chipTerrain`

What ground hits throw. `default` names a material, and `arizona`, `urban` and `rockies` each map terrain types
(`TER_SAND`, `TER_SANDYBRUSH`, `TER_BAKEDEARTH`, `TER_GREENMUD`, `TER_REDBRUSH`, `TER_PINKROCK`, `TER_ROAD`,
`TER_CLIFFFACE`, `TER_RUBBLE`, `TER_SHEETICE`, `TER_SLUSH`) to materials. Hits on water throw nothing.

### `chipObjects`

What hits on (and the destruction of) objects throw. `droid` names a material. `structure` and `feature` map types,
as in the structure and feature stats (ex. `WALL`, `TREE`, `OIL DRUM`), to materials, with a `default`.
Cyborgs throw nothing.

### `chipProfiles`

How many chips, and how they fly. All fields are optional.

- `count` (default `[3, 6]`): chips per impact.
- `chance` (default 1): that an impact throws any chips at all.
- `size` (default `[6, 24]`): across, in world units (a tile is 128, and at the default zoom a unit is about 0.38 px).
- `sizeExponent` (default 1.5): sizes follow a power law between the bounds, so small chips are more common.
- `speed` (default `[220, 380]`): launch speed, units/s. Gravity is 800 units/s², as for classic debris.
- `cone` (default 45): half-angle of the spray, degrees.
- `skew` (default 0.6): how far a ground hit's spray leans along the shot. Low shots throw forward, steep ones a crown.
- `life` (default `[1.8, 3.0]`): seconds. Chips sink away over the last fifth.
- `spin` (default `[6, 19]`): tumbling, rad/s.
- `restitution` (default `[0.4, 0.5]`): the share of the bounce speed each hop keeps (at most 0.8).
- `retention` (default 0.55): the share of the sideways speed each contact keeps (0.05 to 0.95).
- `lift` (default 0) and `spread` (default 0): destruction chips start this high above the object and from a disc of
  this radius.

### `chipBindings`

- `subclass`: weapon subclasses (as in the weapon stats, ex. `CANNON`, `MACHINE GUN`) to profiles.
- `weapon`: weapon ids to profiles, overriding their subclass. `null` means no chips.
- `destroyed`: `droid`, `structure` and `feature` to the profiles their destruction uses.
  `structureSurface` is the profile of the rubble Remastered Destruction Effects adds where a structure's surface is
  not thrown as pieces: a chip from each of a few points on it, so `count` and `chance` are not used.
- `crumbled`: `droid` and `structure` to the profiles used when a piece thrown by Remastered Destruction Effects
  breaks on landing or crumbles away. Counts scale with the piece's size.

The script debugger's Graphics tab has a button to reload this folder.

## Weather

How rain and snow look when Weather is set to Enhanced, in `weather.json`. `rain` and `snow` take these fields, all optional:

- `count` (rain 10000, snow 7000): drops in a box as wide as classic weather's.
  Only those in or near the view are drawn, which is a small share of them.
  The effects quality draws a third of them at Low and two thirds at Medium.
- `fallSpeed` (rain 700, snow 90): units/s.
- `speedSpread` (rain 0.15, snow 0.2): drops fall up to this share slower or faster.
- `wind` (rain `[20, 20]`, snow `[0, 0]`): drift along map x and y, units/s,
  up to 4096 units over a drop's fall of 1100.
- `width` (rain 1.5, snow 5): world units. Drops are at least a pixel wide on screen, and fainter when widened.
- `streak` (rain 0.04, snow 0): seconds of motion a drop shows as a streak. 0 draws a round flake.
- `sway` (rain 0, snow 15): how far flakes drift from side to side, world units.
- `alpha` (rain 0.4, snow 0.8).
- `tint` (rain `[170, 200, 255]`, snow `[255, 255, 255]`): 0-255 sRGB, multiplies the lit color.
- `sunShare` (rain 0.5, snow 0.7): how much of the sun's light the drops catch, on top of the ambient light.
- `rampSeconds` (rain 6, snow 8): when it starts, drops join at the top over this long, and when it stops,
  they finish falling and none follow, over this long.
