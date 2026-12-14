# Key housing concepts (alternatives to the v0.2 draft)

2026-12-14. Roshan asked for a few other Key designs that work with the same board. These are
**concept-level** models for comparing looks, size and materials. Nothing here is decided.

Every concept is built around the same parts:

- the final Key board draft in `hardware/key_pcb_final/` (26.6 x 57 mm, rounded top corners), unchanged;
- the same inner stack as the v0.2 housing ([key_housing_draft.md](key_housing_draft.md)): 4-pin OLED module in front,
  AAA cell behind, three side buttons on the right, USB-C on the left, IR on the bottom edge;
- the same rule for the antenna: only plastic around the top 8 mm of the board.

So a concept can be swapped in without touching the board. The four PCB edge notches were made for the titanium
screw ears of A; B, C and D would use them as locating keys.

![concept sheet](../mechanical/key_housing/preview/concepts/concepts_sheet.png)

Top row: front. Bottom row: back (D: guard swung open).

## Comparison

Housing mass is printed parts only (no board, no AAA cell, which add about 18 g).

| | A Rails + glass (current v0.2) | B Slab | C Sleeve | D Swivel guard |
|---|---|---|---|---|
| Idea | Ti side rails, full-height glass, Ti loop | One nylon body + back door, small window, lanyard hole | One-piece metal tube, nylon plug below and nylon cap above | Nylon body, Ti U-guard swings over the glass like a swivel USB stick |
| Size W x L x T (mm) | 32.6 x 66.3 (74.8 with loop) x 23.3 | 32.6 x 67.8 x 23.3 | 32.6 x 67.8 x 23.9 | 32.6 x 82.3 x 27.3 closed |
| Housing mass | about 32 g | about 14 g | about 41 g in Ti (about 29 g in aluminium) | about 49 g |
| Metal | 15 g Ti, SLM | none | 31 g Ti, SLM, or CNC / wire-cut from bar | 32 g Ti, SLM or bent 1.5 mm sheet |
| Metal to antenna | 8.0 mm below, loop 4.5 mm above the board | no metal | 8.0 mm below, none above | Guard closed: covers the antenna. Guard open: hinge boss 3 mm above the board top |
| Glass | Full-height, 26 x 60 mm, exposed | 23 x 31 mm, recessed | 21 x 28.5 mm, set into the tube | 23 x 31 mm, covered when closed |
| Battery change | Back door | Back door | One screw, slide the insides out of the tube | Back door (guard open) |
| Printed part count | 11 | 8 | 9 | 10 |

## What each one is good and bad at

**A Rails + glass.** Closest to Roshan's render. Best looking front. Most parts, the big glass is the most
exposed, and the Ti frame needs four hand-tapped M2 threads.

**B Slab.** Cheapest and lightest, and the only one with no RF question at all, because there is no metal.
MJF nylon is also the same process as the fit prototype, so the PETG fit print is nearly the final part.
It looks like a tool, not like jewellery. A nylon lanyard hole is strong enough but wears faster than metal.

**C Sleeve.** The metal part is a plain tube with a constant cross-section, so it does not have to be SLM:
it can be CNC milled or wire-cut from titanium or aluminium bar, which gives a much better surface than SLM
and is easy to anodise in aluminium. The tube wraps the whole Vault side of the board in metal and stops
8 mm below the antenna, and there is no metal loop near the antenna. Weak points: the board, OLED and battery
contacts all sit on a nylon carrier that slides in from the top, so the fit of that carrier inside the tube
decides everything (SLM is +/-0.3 mm, so in SLM the inside needs a post-machined or generous fit), and the
battery change is slower.

**D Swivel guard.** The only one that protects the glass, the buttons and the IR windows in a pocket, and the
guard is the keyring handle. It is the biggest (4 mm thicker, 8 mm longer with the keyring lug). With the guard
closed, titanium covers both faces of the antenna, so Bluetooth typing only works with the guard swung open.
That can be read as a feature (closed = radio blocked), but it is not a security guarantee and must not be
described as one; the real guarantee stays the 0 V Comms rail. With the guard open the hinge boss is the nearest
metal, 3 mm above the board top and about 8 mm from the antenna, so D needs the same range test as A's loop (#16).

## Not modelled yet

Screws, latches, battery contacts, the carrier ribs, the hall-sensor magnet path and the LED light holes are
only in A. The checks run for B, C and D are: no overlap between any housing part and the board, OLED module,
OLED glass, MDBT50Q, USB-C shell, switches, IR parts or AAA cell (all 0), and the swing clearance of the D guard
(bridge 1.5 mm outside the body's bottom corners). `check_jlc3dp_dfm.py` was not run (the skill folder is not
reachable from the cloud); wall thicknesses were set by hand to the JLC3DP minimums (Ti 1.8 / 1.5 mm, nylon 1.5 mm).

## Files

- `mechanical/key_housing/concepts/concepts.py` builds B, C, D into `mechanical/key_housing/out/concepts/` (STL + STEP + `report.json`).
- `concepts/build_concepts.mjs` makes `out/key_housing_concepts.html`, a viewer with a concept switch, explode and (for D) a swing slider.
- `concepts/shoot_concepts.cjs` and `concepts/sheet.py` make the pictures in `mechanical/key_housing/preview/concepts/`.

## B2: slab with a flat back (2026-12-14)

Roshan asked to see B with the back built out so the battery side is flat too.

![B2 sheet](../mechanical/key_housing/preview/concepts/b2_flat_back_sheet.png)

- **Size does not grow:** 32.6 x 67.8 x 23.3 mm, the same as B. The rounded back was already as deep as the AAA
  cell needs in the middle; B2 only fills in the two shoulders either side of the cell, so it lies flat on both faces.
- **Weight:** body 12.0 g + door 2.8 g = 14.8 g of shell, against 13.3 g for the rounded B (about 1.5 g more).
  B2 also models the board carrier (7 g), which B does not have yet, so B2 totals about 23 g.
- **Battery door** is now a shallow flat lid (3 mm deep, seam where the back edge rounding ends) with a thumb grip,
  instead of a deep domed shell.
- **Board carrier** (new, grey in the exploded views): floor behind the board's parts, AAA bay with the two contact
  walls, and a hollow box in each new corner. Each box has a free pocket of about 6.3 x 44.5 x 9.5 mm.
  Nothing needs that space; it could take the Dock alignment magnets, a steel lanyard pin or just stay empty.
- Still not modelled: screws, door latch, battery contacts, LED light holes.
- Checks: 0 overlaps between B2 parts, and 0 with the board, OLED module, glass, MDBT50Q, USB-C, switches,
  IR parts and AAA cell.

## B3: flat back with two AAA cells (2026-12-14)

Roshan asked whether the flat back leaves room for a second cell. It does, with **no change to the outside**
(still 32.6 x 67.8 x 23.3 mm): instead of one cell in the middle with an empty pocket either side, two cells sit
side by side at 12.5 mm pitch, with a 1.5 mm rib between them and 2.85 mm of carrier outside each. The second cell
adds about 11.5 g (alkaline); the carrier grows by about 1 g.

![B3 sheet](../mechanical/key_housing/preview/concepts/b3_two_aaa_sheet.png)

The board outline does not change. What the second cell does electrically is a separate choice, **not decided**:

| Option | Board change | Good | Bad |
|---|---|---|---|
| Spare only (second bay not wired) | none | Always a fresh cell on hand, zero electrical risk | No extra run time until swapped by hand |
| Parallel (both on `AAA_VIN`) | none (still 0.9-1.5 V into `TPS61099`, same `PA6` thresholds) | About double run time, half the current per cell | A fresh cell next to a flat one, or one cell put in backwards, drives current through the other cell (leak / heat risk). The reverse-cell protection today is only the mechanical `+` rib, so each bay needs its own rib, and parallel primary cells really want a per-cell blocking part that works at 0.9 V, which is a board change after all |
| Series (1.8-3.2 V) | firmware + value changes | Boost runs more efficiently | Fresh alkaline pair is 3.2 V, right under the 3.28 V output, and 1.8 V lithium primaries would exceed it, so the `TPS61099` behaviour above its output must be checked; `PA6` thresholds (1.05 V flash-write limit) change; a weak cell gets reverse-charged; the contacts need a bridge and opposite cell directions |

All three touch **security invariant 6** ("1x AAA"), which would need rewording by Roshan. The budget in
[hardware_architecture.md](hardware_architecture.md) §2.3 already gives more than 12 months of daily carry on one
800 mAh cell, so the second cell is a convenience, not a need. Claude's suggestion: build the two-bay carrier and
wire the second bay as a spare; it costs nothing on the board and can become parallel later if bring-up shows the
single cell sagging under the OLED + radio load.
