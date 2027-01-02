# Review notes

Findings from the three reviewer agents, newest review first. Each finding is
marked with what was done about it.

## Review 8 (2027-01-02, the triangle overrun at depth: a draw-site audit, a verifier and the hardware reviewer)

Not an art review. A self-played run at depth 2 had passed the 6,500-triangle
peak budget (7,093, 95 frames). Three read-only agents looked at why: one
audited every draw site without being told a theory, one tried to refute the
findings and the change made, and the hardware reviewer read what the overrun
means on a console. Numbers are from ares; nothing ran on hardware. The
measurements are in `docs/STATUS.md`.

### Draw-site audit

| Finding | Status |
| --- | --- |
| Enemy bodies dominate a heavy frame; the level is at most about 1,000 triangles. The largest wave is 7 bodies at depth 0, 10 at depth 2, 11 from depth 3 (6 husks, 4 spitters, a brute: 5,104 triangles with shadows). Waves cannot overlap, and corpses are gone before the next wave | Confirmed by measurement and by the verifier |
| Props are submitted up to 2.5 m outside the view with no frustum test (estimated up to 700 triangles a frame, most in the Ossuary and the Chancel) | Fixed: every mesh carries a radius, and props are tested against the view |
| Torch brackets, flames and halos the same (up to about 410) | Fixed the same way |
| A living spitter submits its hidden split shell (16 each); the Prior's staff is submitted twice once it leaves his hand (70) | Fixed: a rig part scaled below 0.05 is not submitted |
| The exit's closing ring is submitted fully clear (48) | Fixed |
| Whole 2x2-tile level chunks are submitted when their box touches the view (150 to 260 a frame outside it) | Not changed: smaller chunks cost more blocks and draw calls |
| The exit, hazards and effect meshes have no view test | Not changed: they are near the hero when they matter |
| Spawning and sinking enemies are submitted whole while partly under the floor; each spawning enemy gets two floor rings (96) | Not changed: not checked in pictures, and the rings may be meant |
| The counter itself is right: no double submission, nothing drawn uncounted | Confirmed by the verifier |

### Verifier

| Claim or defect | Verdict and status |
| --- | --- |
| The overrun is caused by enemy bodies, not a rendering fault | Partly: bodies are about 89% of the excess in over-budget frames, but the off-screen props and torches were part of it (the view test alone removed 29 to 36% of the over-budget frames). Wording in `docs/STATUS.md` follows this |
| Waves stop growing at depth 3; 11 bodies, 5,104 triangles; the boss room reaches 10 bodies (4,564) if no thrall is killed | Holds |
| The view test cannot hide anything that was visible (sphere sizes against every transform, the frustum current in every state) | Holds by reading; the Tiny3D source was read from its repository, not the pinned copy. Stills and motion strips are unchanged frame for frame |
| Skipping rig parts below 0.05 changes nothing visible | Holds |
| A build without `DEPTH` behaves as before | Holds |
| `profile_for_depth()` reproduces the simulator's character | Holds for depths 0 to 30 (output identical). Above the cap the simulator used to play an impossible depth; it now plays and prints depth 30 |
| `./build.sh DEPTH=3` without `AUTOPLAY` or `BENCH` built a playable ROM that skipped its title | Fixed: the Makefile refuses it |
| The per-category counts add up to the total | Holds. Hazards and wakes count as scenery; warnings of off-screen enemies count as enemies |

### Hardware reviewer

Verdict: 30 frames per second in the depth-3 fights on a console is
**uncertain**. Scaling the one published Tiny3D timing (2,326 triangles, about
10.5 ms of RSP time without strips) puts 7,500 triangles at roughly 22 to 34
ms for the 3D alone, a guess with a wide range. The RSP is the likely limit,
then RDP fill, then the CPU.

| # | Finding or option | Status |
| --- | --- | --- |
| T1 | Every triangle is its own `t3d_tri_draw`; strips would save an estimated 2 to 5 ms of RSP time at the peak with the same picture | Open. Ranked first, after a measurement shows the RSP is the limit |
| T2 | Lighter husk and spitter rigs chosen when a large wave spawns (about 1,200 to 1,650 triangles at the peak, no change to play) | Open: the user's decision |
| T3 | Fewer bodies alive at once at depth, with toughness, elites or staggered arrivals instead (about 450 a body) | Open: the user's decision; a rules change |
| T4 | An A/B switch that drops the second point light on characters, to learn the cost of a light | Open |
| T5 | Raising the budget before a measurement | Not done. 6,500 stays; the overrun is a known issue |
| T6 | Lighter bone pile and statue (100 to 250 at the peak; the bone pile is 378 vertices) | Open |
| T7 | Trimming the hero's 920 triangles | Last resort |
| T8 | Budget vertices loaded as well as triangles, judged over a fight and not a whole run, with an allowance per body | Open |
| T9 | The benchmark did not show its depth, and `docs/MISTER.md` measured only depth 0 | Fixed: the pages and summary carry the depth, and run 6 is `BENCH=1 DEPTH=3` |
| T10 | The benchmark cannot tie late frames to heavy frames; a stress switch drawing every enemy twice would give the cost per body | Open |

## Review 7 (2027-01-01, frame sets `pass18` and `motion6`: two art critics and a code reviewer)

All three judged the merge of art pass 6 (seven writers: hero, lesser enemies,
the Prior, effects, level and light, HUD, capture harness) before it was
committed. There was no hardware review this round. The integrator then made
the fixes marked below and captured `pass19` and `motion7`; no critic has seen
those two sets, so "changed" means the integrator compared the pictures.

Scores. Stills: quiet rooms 75% (was 73), combat 65% (was 61), menus 81%
(unchanged). Motion: about 60% (was 55); of 34 strips, 7 good, 15 acceptable,
12 weak, none broken. Both verdicts are still "partly". The stills critic's
largest remaining gap is character shape from the game camera.

### Art critic, stills

| # | Finding | Status |
| --- | --- | --- |
| S1 | The hero's cape is a stiff rectangular board with a flat flame blot; it stands up or out like a placard and hides his outline. Worse than `pass16` as a silhouette (13, 14, 16, 19, 30, 34, 42, 44, 47) | Open |
| S2 | The Prior has no readable form off the front view: the mitre is a blank grey card, the eyes and stole vanish (43 to 48) | Open |
| S3 | Spitter aim lines are too loud: thick beams with a white core that read as lasers (27, 34) | Changed: width about two thirds, dimmer until locked (`pass19` 27, 34). Not re-judged |
| S4 | The charge lane is the right colour and one shape but near the limit: bright rails, and the red hero is lost on the fill (32, 36) | Changed: fill and rails lowered (`pass19` 32, 36). Not re-judged |
| S5 | The cleave fill is an orange-brown smear that does not match its sector (39) | Open. Only its strength was lowered |
| S6 | The faded HUD reads as mud: numbers survive, bars and icons do not, and faded skill tiles vanish (13, 28, 32, 44, 46). The doubled marks in 13 are a damage number under the faded plate | Open |
| S7 | Lowered wall tops are the brightest large shape; in 28 a light wall stands over a black floor (16, 28, 38) | Changed: caps about a third darker (`pass19` 16). The reliquary floor is open |
| S8 | The XP label is a few pixels tall and the lavender bar is a colour used nowhere else | Open |
| S9 | Room 1's centre inlay lost its ornament: four blank grey slabs under a white spot (01, 02, 13) | Open |
| S10 | The brute's cream face is a near-white egg with no planes (27, 35 to 37) | Open |
| S11 | Flat unshaded kerb pieces at pool corners look like loose paper wedges (07, 08, 30, 35) | Removed (also K4). The pool is a plain rectangle again |

Keep: the single red charge lane with chevrons; the Prior's front view; the
quieter floor joints in rooms 1 to 4; pale husks with dark wraps; the warm
Ossuary and its bone niches; upright column stumps; the drawn skill icons and
framed boss bar; the vitals plate's position; the menus, the seal floor and the
teal brazier room.

### Art critic, motion

| # | Finding | Status |
| --- | --- | --- |
| N1 | The Prior's fold at the waist reads as a hinged lid: the hem stays an upright cone while shoulders and mitre lie flat on it (`boss-summon` 5 to 8, `boss-volley`, `boss-slam-contact` 7 to 12). Worse than the stiff but whole figure | Open |
| N2 | Warnings flood the frame with saturated red and a hard bright rim; the red hero nearly disappears on the fill | Changed: fills and rims lowered, full strength only in the last ticks (`motion7`). Not re-judged |
| N3 | The husk's lunge reads as crawling or bowing, and on the death screen a husk lies across the fallen hero (`husk-strike-contact` 7 to 12, `hero-die`) | Partly: living enemies now straighten up a moment after he falls (`motion7` `hero-die`). The lunge pose is open |
| N4 | The hero's hurt reel reads as a dive into the attacker (`hero-hurt` 1 to 4) | Open |
| N5 | Strikes stop dead on the contact pose for six ticks or more; the second cut lost its follow-through | Open |
| N6 | The brute's head is a flat pale disc that reads as a separate mask, and he snaps from head-down to upright in one tick | Open |
| N7 | The HUD still hides key moments from new places: the boss bar over the kneeling Prior, skill icons over the brute, the plate over crozier and mitre in the volley | Open |
| N8 | The lance leaves from the wrong place and is a hard flat diamond: the glow gathers on the raised hand, then a wedge appears low on the sword side | Open |
| N9 | The spitter flips to another pose for one tick before it fires, and the muzzle burst floats clear of the mouth | Open |

Keep: the charge clear of the vitals plate; the Prior's colour areas and his
rise; the camera holding his whole height; the slam wind-up; arcs and rings on
the contact tick; Cinder Sweep; the spitter's aim, swelling sac and muzzle
burst; the enemy spawn; the casting glow on the raised hand; the brute falling
away with dust; the dodge ending in guard.

It could not judge: wading (`enemy-wade` is mostly a husk being hit under two
warnings); the brute's and spitter's hit reactions, which have no strip of
their own; the moment of impact in `brute-charge-contact`. Whether held
contact poses feel like hit pause or a stall, whether warnings leave time to
dodge and whether the boss camera disorients all need a person with a
controller.

### Code reviewer

No crash or rules violation in the game. `src/game` and the tests are
unchanged and nothing in the new presentation code writes to the world. It
built and ran nothing.

| # | Finding | Status |
| --- | --- | --- |
| K1 | Medium, capture builds only. A contact strip dropped on its landing tick freed its ring while frames queued from it were still to be written, and could replace a good strip with a partial one | Fixed: the landing frame is judged before anything is queued |
| K2 | The charge lane ends at the brute's travel distance, but the rules hit within its reach of where it stops | Fixed: the lane runs the hit radius further, or to a wall |
| K3 | Landing dust is centred on the rules position while the corpse can be drawn aside | Fixed: `scene_enemy_at()` |
| K4 | Paving slabs are laid over pool corners the rules still treat as water, so a figure wades through a solid-looking slab | Removed with S11 |
| K5 | Damage numbers assume the health bar sits 10 px over the crown; the HUD now hangs it lower on a husk, so the number floats detached | Open |

It could not verify: the level's vertex allocation at its worst seed with the
added geometry; whether the per-pass draw and material pools ever drop a draw
now that husks and spitters have more parts; whether the RSP timer's interrupt
handler runs after the SDK's own; 4 MB headroom in the motion capture build;
whether culling pops a corpse drawn aside at the screen edge.

## Review 6 (2026-12-31, frame sets `pass16` and `motion5`: two art critics, hardware reviewer, code reviewer)

All four judged commit `3831eef` (art pass 5). The Status column was filled in
when art pass 6 was merged. Art rows carry the verdict of the two critics of
Review 7, who judged the merged pass in `pass18` and `motion6`. Hardware and
code rows are the Review 7 code reviewer's reading of the merged tree. Nothing
here was checked on hardware.

Both art critics were asked whether more rounds of this kind will close the
gap. Both said no:

- Stills: polish of this kind adds a few points a round and stalls around the
  high 60s in combat. The rest needs authored character textures (face, armour,
  robe), a silhouette rework of the brute and the Prior, more key poses, and a
  light design pass per room. The camera and the lighting model can stay.
- Motion: pose and timing work can reach about 70%. Past that needs curves
  with overshoot per move and a few more rig parts (husk forearms, a two-part
  robe so the Prior can kneel). The rules' hit pauses are enough as they are.

Art pass 6 is cut to include that structural work, not only the ranked fixes.

### Art critic, stills

Verdict: **partly** meets the art bible. Quiet rooms 73% (unchanged), combat
61% (was 57), menus 81% (was 80). The vitals plate, the unblocked view and the
lighter brute and husks are real gains. Quiet rooms did not move: the arena,
seal, kerb and reliquary gains were cancelled by column stumps that read as
floor hatches. It could not see the rim light in any still.

Against the integrator's statuses for Review 5: A5 and A8 accepted as fixed;
A2 not accepted as fixed (skill icons still cover a wader, the boss bar clips
the crozier); the Prior not accepted as solved (dark on dark with no face on
the slate floor).

| # | Finding | Status |
| --- | --- | --- |
| A1 | Fighters sit on a floor of similar value and more busyness: near-black joints across most of the screen (17, 19, 22, 36, 44, 46 to 48). Its pick for the largest single gain in combat | Partly (critic, `pass18`). Joints and scratches are calmer in rooms 1 to 4 (17, 19, 22). The reliquary floor is near black (28), the boss's outer floor is still a dark grid (41 to 48), and the tile fields now repeat (07, 19, 33) |
| A2 | Danger marks are the hero's orange, and the charge lane reads as two separate beams (36, 39). The previous critic asked for orange edges; the art bible says danger is red-orange, so the bible wins | Fixed (critic): one red lane with chevrons, red aim lines and cleave edge. The critic then found them too loud; see Review 7, S3 to S5 |
| A3 | The Prior is a dark teal cone with no face or front; his head leaves the screen on arrival (39, 43, 46 to 48). The gold stole is too little to register | Partly (critic). The front view is a large gain (39, 40: mitre, eyes, mantle, stole, head on screen). From the side or back he has no face or front (43, 45 to 48) |
| A4 | Combat text overlaps text, bars and faces (28, 37, 40, 42, 50); a stray health bar floats under the depth label (17) | Partly (critic). The stray bar is gone and 28 and 40 are cleaner. Numbers still print on the vitals plate (33, 44) and on the hero (40, 43, 50) |
| A5 | Column stumps read as floor hatches and lowered camera-side walls as blank boxes (07, 16, 29 to 33, 37, 38) | Partly (critic). Stumps stand up (07, 37) but have flat untextured tops (18, 30); lowered walls are capped but still blank boxes (16, 28, 38) |
| A6 | Slash arcs, flames and pickup glints are hard flat shapes that hide figures (15, 18, 33, 37, 47, 50) | Partly (critic). Glints are softer (15, 33). The flat orange wedges are unchanged (37, 47, 50) and the slash is a hard beige crescent (32, 34) |
| A7 | Quiet rooms have no lit focal point, the Ossuary target scene included (01, 02, 04, 06, 08) | Partly (critic). The Ossuary corner is better (03). Room 1 lights a blank grey inlay (01, 02), 04 an empty one, the chest in 06 is dim, 08 is unchanged |
| A8 | Waders and water are muddy, and floor rings mean too many things (32, 36) | Partly (critic). Waders read mostly by the red lane behind them (36); the water is the same slab, and floor rings still mean many things |
| A9 | The boss bar lost its frame and the skill buttons look unfinished beside the vitals plate (36, 39 to 48) | Fixed (critic): framed boss bar, drawn skill icons. Left over: the name prints over the fill, and in phase two the left diamond is eaten by the fill edge |
| A10 | The spitter's corpse is a flat blob and the brute an unreadable lump from behind (22, 23, 26, 32) | Partly (critic). The spitter's corpse keeps its shell, spikes and eyes but looks like a live spitter (23, 26). The brute from behind is still a spiked lump with a white knob (22, 27, 36) |

Regressions it named: warnings went from red to thin orange; column stumps
cost the rooms their vertical structure; the boss bar lost its frame; the
pickup log collides with the hero's damage number; the reliquary floor reads
muddy olive.

### Art critic, motion

Verdict: about 55% of the bar (was about 50). The hero's combo, Cinder Sweep,
the volley and the boss's rise read as animation; husk reactions, the boss
slam, the hero's hurt and death are visibly better. Enemy attacks and deaths
still read mostly as posed dolls, and key moments are hidden by the HUD plate,
the hero, Cinder Sweep or the screen edge. Of 33 strips: 5 good, 12
acceptable, 15 weak, 1 broken (the brute's charge, hidden by the vitals plate).

Against the integrator's statuses for Review 5: M2, M5 and M7 accepted as
fixed; M6 not fixed (claimed partly); M8 not verified (claimed partly); M10
only partly (claimed fixed: the sword windmills on leaving the dodge).

| # | Finding | Status |
| --- | --- | --- |
| M1 | The vitals plate hides an enemy's whole charge (brute-charge 1 to 7) | Fixed (critic, `motion6`): the charge can be followed. The strip now shows a charge on open floor, and the plate also fades when a body is under it |
| M2 | The husk's wind-up reads as waving and its strike has no snap | Partly (critic). The waving is gone and the strike has a drop on the hit tick; there is no readable rear-back, and the held lunge reads as a bow |
| M3 | Deaths: the brute falls into the hero, the spitter's corpse is a dark blob, nothing lands with dust | Partly (critic). The brute falls away from the hero and dust lands. The spitter's corpse is an intact ball: not fixed |
| M4 | Boss strikes: weak wind-up silhouette, then a frozen contact pose; the slam's crozier lies level | Partly (critic). The slam wind-up is much better and the crozier no longer lies level. The cleave wind-up is still an arm out with a level stick, and both contacts are one frozen bend |
| M5 | The Prior's rise, slam lift and death leave the screen | Fixed (critic): mitre and crozier stay on screen through the rise, the slam lift and the death |
| M6 | The hero's slash arc appears two ticks before the blade arrives | Fixed (critic): the arc starts on the contact tick. Cut 1's arc is now very faint |
| M7 | The finisher's blade is invisible at contact | Partly (critic). The blade can be found at contact, but blade, arc and victim do not agree and it does not read as a finisher |
| M8 | Brute and spitter hit reactions, and the spitter's shot, cannot be seen | Partly (critic). The spitter's shot shows (sac swell, muzzle burst). The brute's hit reaction is still a flash with no change of pose; the spitter's has no clear strip |
| M9 | The sword windmills on leaving the dodge, and the dash has little streak | Partly (critic). The sword returns to guard with one quick flip; the streak is two hairlines |
| M10 | Damage and heal numbers cover the Prior's face and poses | Partly (critic). The Prior's face is mostly clear. Numbers still sit on the hero's torso and on the mitre (`boss-die` 6 and 7) |

It also asked for capture fixes before the next review: the brute's charge on
open floor clear of the HUD, the brute's swipe and the enemy spawn without
Cinder Sweep over them, the spitter's death and shot with the hero 3 m away.

### Hardware reviewer

Verdict: 30 fps on a console is slightly more likely than at `083d089`, still
uncertain; boss phase two is the doubtful case. H2 to H6, H8 to H10 of Review
5 confirmed done in the code. It had no shell and read the tree, not a diff.

| # | Finding | Status |
| --- | --- | --- |
| H1 | The benchmark can report "30 fps holds" for a run below 30: late is counted at 41.7 ms, work holds no RSP time, and the worst window is ranked by work. Count late above about 34.5 ms, show the worst period per place, rank by period | Fixed in code (code reviewer): late above 34.5 ms, worst period per place, ranked by period. Not run on hardware |
| H2 | The held page is drawn on every measured frame (an opaque quarter of the screen and six strings) and is part of every figure | Fixed in code: one short line unless L is held; the summary warns if a page was drawn |
| H3 | `cpu`, `rdr` and `work` do not separate CPU from RSP, so the reading rules in `docs/MISTER.md` mislead; compare runs by period | Fixed as an upper bound: an RSP figure per place, and `docs/MISTER.md` reads by period. Unproven on hardware |
| H4 | Every level chunk is lit per vertex by every dynamic light (up to four point lights in boss phase two): its estimate is about 7 ms of RSP time, not measured | Not done. Every light is still set for the whole level pass |
| H5 | The vitals plate is about 53 rectangles; bake the static part into one sprite | Fixed. The plate is one sprite; median rectangles per play frame fell from 78.5 to 24 (ares count) |
| H6 | The summon warning's wave disc is the largest blended item in the worst frame | Fixed. The summon warning is a ring and three spots |
| H7 | The boss phase flash is a full-screen blend for about six frames | Fixed. Three frames |
| H8 | Cinder Sweep draws two near-identical large rings on top of each other | Partly. The leading ring lasts 5 ticks but still overlaps the fire ring for about 4 |
| H9 | The inventory and end screens blend the whole screen over the 3D scene (a sluggish menu at worst) | Not done. No writer was given it |
| H10 | Fourteen bolt floor trails during a volley; eight is enough | Fixed. Eight trails |

Triangle headroom by its count: about 660 under the 6,500 peak. About 200
more on the hero is safe; none on husks or spitters, which multiply.

### Code reviewer

No rule changes and no crash found. One medium defect and ten low ones.

| # | Finding | Status |
| --- | --- | --- |
| C1 | Medium. The hero's eased facing is never wrapped: after about one and a half turns in one direction he spins a full circle | Fixed by reasoning (wrapped with `remainderf`). Not seen in a capture |
| C2 | The lance's hand glow sits about 0.7 m from the hand in the new wind-up pose | Fixed in code. The motion critic then found the lance itself leaves from the wrong place; see Review 7, N8 |
| C3 | Flames and foam rings stay behind when an enemy is drawn aside from the dead hero | Fixed by the integrator: `enemy_drawn_at()` places the body, its shadow, flames and wake |
| C4 | Hit and slam squashes are timed in rule ticks, which stop on the death screen: a squashed boss stays squashed | Fixed by code reading: the ages keep counting when the run is over. Not captured |
| C5 | The charge lane is too narrow by the file's own convention (the hero's centre inside the outline is hit): the hit spans 2.8 m for a normal brute, the lane 1.9 m. The integrator's note in `CLAUDE.md` was wrong | Fixed. 2 x (enemy radius + player radius + 0.15) |
| C6 | The charge lane ends 1 m past the hero (7 m at most) but the charge runs about 8.8 m or to a wall | Fixed. The lane runs the simulated charge to a wall, plus the hit radius past its end (added by the integrator after Review 7, K2) |
| C7 | `lane_len` is not reset between runs or when a slot is reused | Fixed. Cleared whenever the enemy is not winding up |
| C8 | The death and victory prompts appear at frame 61 to 63 but input is locked until frame 90 | Fixed. One constant in `ui.h` |
| C9 | The dust burst at the hero's death is never drawn: particles are only drawn in play | Fixed. The death dust is drawn as meshes, and particles are drawn on the end screens |
| C10 | "Saving" can print over a top-right banner | Fixed in code (`hud_notice_y()`). No capture showed a top-right banner |
| C11 | Motion capture keeps a cancelled strip's buffer (about 300 KB each, capture builds only) | Fixed. Doing so introduced a use of freed memory, found and fixed in Review 7, K1 |

## Review 5 (2026-12-31, frame sets `pass13` and `motion4`: two art critics, hardware reviewer, code reviewer)

All four judged commit `083d089` (art pass 4). The Status column is the
integrator's reading of art pass 5 in frame sets `pass16` and `motion5`. No
reviewer has judged pass 5: "fixed" here means the integrator saw it in the
pictures, not that a critic agreed.

### Art critic, stills

Verdict: **partly** meets the art bible. By its eye, not by measurement: quiet
rooms about 73% of the way to a first-party late-era N64 game (was 70), combat
about 57% (was 50 to 55), menus about 80% (was 75). Type, the boss room's focal
point, flames, bolts and aim lines clearly improved. Combat is held back by dim
actors on floors of the same value, overlays and props covering the fight,
broad translucent warning washes and a few unreadable poses.

Against review 4's ten findings: flames and bolts fixed; the other nine partly.
It did not accept the integrator's claims that the boss arena and the pale boss
were fixed (39 still shows a washed-out Prior under the hero's swing arc; the
outer arena floor is now near black).

| # | Finding | Status |
| --- | --- | --- |
| A1 | Enemies and the boss sink into the floor by value: blue brute on blue floor and water (35, 37), dark husks on a dark pool (36), teal Prior on a teal seal with no dark face area (41 to 48). Its pick for the largest single gain in combat | Partly. Brute, husk and Prior recoloured (paler hide, gold stole and dark mantle on the Prior), a cool rim light, one darker shadow. The brute and the Prior now stand off floor and seal (pass16 37, 41 to 48); husks wading in the dark pool still merge (36) |
| A2 | The bottom-left HUD still sits on the fight, and its faded state is unreadable (22, 36, 41 to 43, 47, 48); the top-left corner is empty | Fixed. Vitals sit on one plate at the top left; the boss name and bar are a thin strip at the bottom left. The skill icons are still bottom right and can cover a wader (36) |
| A3 | Loot labels, prompts and banners are stacked over the actors (boss death, brute death, 34) | Partly. Loot labels wait until no enemy is within 6 m, prompts are one line, the pickup log moved to the top right. A damage number on the hero can still land on a pickup line (50) |
| A4 | Lanes and the cleave warning are broad translucent washes (32, 36, 39) | Partly. The cleave is a thin rim with a gradient fill. The charge lane has thin edge lines and a faint fill, but it is 1.9 m wide, not the 0.9 m asked for, because that is what the rules hit |
| A5 | Foreground pillars and pedestals hide whole fights (brute death and charge strips, 18) | Fixed by the integrator's eye. Columns are low stumps and plinths, bowls and the sarcophagus are lower; no fight in the tour or strips is hidden behind one |
| A6 | Several poses and corpses do not read: hero balls up in the dodge, stiff husk corpse off the floor (50), arms-up husk hit reaction, flat disc spitter corpse (23, 26), crozier apart from the body | Partly. The dodge is a low dash, corpses lie on the floor, the husk reels back when hit, the crozier sits in the Prior's hand. The spitter's corpse is still a flat shape (23) |
| A7 | The pool reads as a glossy floor panel with a neon border and a black gap (08, 31 to 36) | Partly. Stone kerb with a side face, a dark inner band, broken foam and a second streak layer. The pool is still a straight-edged rectangle (08) |
| A8 | The boss arena falls to near black away from the inlay, and the seal's ring is jagged (09, 10, 39 to 48) | Fixed by the integrator's eye. The outer floor falls to slate, not black, with teal pools at the braziers; the seal is drawn supersampled (09, 10, 41 to 48) |
| A9 | Skull walls repeat as a perfect grid (03, 22, 29); the reliquary's diamond ring is still strong (05, 06, 25 to 28) | Partly. A second wall texture puts a skull niche on every third panel (22, 29); the reliquary ring is muted (05, 06) but still a regular pattern |
| A10 | HUD and number styling looks unfinished: disabled skill icons vanish, bare unlabelled numbers and bars, numbers fade to black, pickup lines fade to mush, title hero half hidden | Partly. Disabled skill icons stay visible, numbers no longer fade to black, pickup lines lift and vanish, the title hero is clear of the menu (11). Damage numbers are still bare |

Regressions it found: removing the HUD labels left bare numbers and anonymous
bars; the 60% fade makes health unreadable when it matters; the arena's outer
floor is close to black; the lowered gate reads as a low fence (25); the water
kerb added a black gap and a stair-stepped cyan line; the volley's bolt fan
buries the Prior at launch.

Keep: warm torchlight against cool shadow and distinct rooms; the thinned floor
motif; the drowned-sun seal and amber inlay; the hero's silhouette; the purple
spitter; the narrow aim line with a bright core (the standard for all
warnings); the Sweep ring and flames; round bolts; spawn rings; the small
typeface, display faces, banners, story page, end screens, inventory layout,
compact boss bar and title wordmark.

### Art critic, motion

The first review of the game in motion. Verdict: **posed dolls with some good
beats**, about 50% of the bar. The hero's combo, Cinder Sweep, the volley and
the boss's rise read as animation. Enemy hit reactions, boss and brute strikes
and most deaths do not.

It also corrected the brief: the strips are not consecutive frames. The capture
samples every second to eighth tick depending on the move, so snaps, short
overshoots and exact effect-to-contact offsets cannot be judged from them. And
three strips do not show their move at all (husk strike, spitter shot, brute
swipe), so those moves are unjudged.

Per move: good: hero sweep, boss rise, boss volley. Acceptable: hero cut 1 and
3, dodge, enemy spawn, spitter death. Weak: hero cut 2, lance, hurt and death;
husk death; brute swipe, charge and death; boss slam, summon and death. Broken
(nothing readable): husk strike, spitter shot, boss cleave.

| # | Finding | Status |
| --- | --- | --- |
| M1 | Boss and brute strikes have no visible contact: no weapon arc, the silhouette barely changes, the slam has no body drop or impact | Partly. Enemy strikes draw a weapon arc; the Prior's slam drops his body with a teal wave and grit (boss-slam-contact). The brute's swipe is hidden under Cinder Sweep in its strip, so it is not confirmed |
| M2 | The hero's blade is not in the target on the contact frame of cuts 1 and 2 | Fixed. The blade is in the husk on the contact frame (hero-cut1-contact frame 7) |
| M3 | Enemy hit reactions are nearly invisible apart from the flash | Partly. Husks arch back over nine ticks (hero-cut1-contact 7 to 9); brute and Prior reactions stay small |
| M4 | The finisher lands with no impact and the blade disappears into the enemy | Partly. The finisher lands with a ground ring, grit and a bright flare (hero-cut3-contact 7 to 10); the blade itself is still hidden by the flare |
| M5 | The hero's damage reaction reads as a red freeze | Fixed. A 12-tick reel with a two-frame tint and a screen-edge flash (hero-hurt) |
| M6 | Pillars, labels and the HUD cover the action (same as A2, A3, A5) | Partly, as A2, A3 and A5 |
| M7 | The hero's death is hidden by an enemy standing in him and cut short by the FALLEN screen | Fixed. Enemies standing in the fallen hero are drawn aside, and the FALLEN panel waits 50 frames (hero-die shows the whole fall) |
| M8 | The brute's charge has no weight: static wind-up, no dust, skid or impact | Partly. Scrape and charge dust, a stop burst and a squash on stopping (brute-charge-contact); the wind-up pose is still short |
| M9 | The boss's death is a lean and a sink, not a staged collapse | Partly. Flash, ring, kneel, fall forward, dust, then under (boss-die); the last two samples leave the frame |
| M10 | The dodge turns 180 degrees in one sample with almost no trail; the lance wind-up is one static pose | Fixed. The drawn turn eases at 60 degrees a tick and the dodge is a dash with dust; the lance has a raised wind-up with a hand glow (hero-dodge, hero-lance-contact) |

Keep: the held contact pose of cuts 1 and 2; the overhead-to-crouch change in
cut 3; slash arcs; the whole Cinder Sweep; the boss's rise ("the best sequence
in the set"); the volley release; the spitter's flip; floor telegraphs; spawn
rings.

### Hardware reviewer

Verdict: 30 fps on hardware is **slightly more likely** than at the last
review, still uncertain overall, and a locked 30 in the boss's second phase
remains unlikely until measured. It had no shell, so it reviewed the current
tree against the recorded claims rather than a diff. It confirmed the floor
draw order, the light cache and the frustum cull are correct.

Against review 4's ten: telegraph layers, level build, rig culling, volley
cost, chunk culling and the light cap switch done; floors without Z compare,
counters and full-screen blends partly; overlay block reuse not done, which it
calls the right decision.

| # | Change | Status |
| --- | --- | --- |
| H1 | The MiSTer A/B runs cannot give a clear answer yet: the 30 fps cap hides anything under budget, self-play is seeded differently each boot, and the overlay shows single frames. Add a benchmark build (no cap, fixed seed, one tick per frame) and a held 5-second summary | Done, not yet used on hardware. `./build.sh BENCH=1` and four A/B variants, a held 5-second page, and the protocol in `docs/MISTER.md` |
| H2 | The RDP counter fields will be misread: "clock" is only the sample period and "pipe" includes idle time; only buffer-busy over period is a load figure. Relabel, drop samples over 250 ms, keep out of the profiler's way | Done. Fields renamed (`period_ms`, `rdp_span_ms`, `rdp_load_pct`), samples over 250 ms dropped, counters compiled out of profiler builds |
| H3 | Every hit on the hero adds a full-screen blend to the heaviest frames; use the 7 px edge vignette instead | Done. Four 7 px edge rectangles replace the full-screen blend |
| H4 | Brazier halos are large permanent blended discs in the boss room (radius 1.7 m each) | Done. Radius 1.7 m to 1.1 m |
| H5 | Warning fills blend large areas that are nearly invisible (the summon and slam discs' centres) | Done. The discs' inner areas are no longer drawn |
| H6 | Cinder Sweep stacks four ground-size layers plus flames; drop the ground glow and shrink the flare | Done. Ground glow removed, flare 2.2 to 1.5 |
| H7 | Keep 6,500 triangles as the peak budget; nine thralls from three ignored summons could pass it | Budget held: peak 5,699 and no frame over 6,500 in the fixed run. The thrall cap is a rules change and was not made |
| H8 | Level build walks every chunk once per material, including materials the chunk does not use | Done, with no measurable gain in ares: 586 to 636 ms in this capture against 580 to 598 before |
| H9 | Every HUD rectangle resets the render mode; remember the mode between consecutive rectangles | Done. `gfx_rect`, text and sprites share a mode cache |
| H10 | Chunks are not really drawn nearest first (row order, not distance) | Done. Chunks are sorted by distance along the view before drawing |

It also wrote the measuring protocol for the MiSTer (five ROM runs, four fixed
spots, what each build switch isolates); it goes into `docs/MISTER.md` with the
benchmark build.

### Code reviewer

No crash, memory error, rule change or wrong floor draw order in the merge of
five parallel patches. Two low-severity defects:

| # | Defect | Status |
| --- | --- | --- |
| C1 | `draw_enemy` culls rigs with a 1 m margin, narrower than the view near the top of the screen: a wide figure (the Prior with his crozier, an elite brute) can vanish while partly on screen, with its telegraph still drawn | Fixed. The cull tests the figure's box against the view |
| C2 | Merged damage numbers accumulate in an `int16_t` and can wrap on a very long unbroken chain against a deep-run boss | Fixed. The merged value is 32-bit |

## Review 4 (2026-12-31, frame set `pass9`, art critic, hardware reviewer and a code reviewer)

All three judged commit `016d680` (art pass 3). The Status column says what art
pass 4 (frame sets `pass13` and `motion4`) did about each finding, as claimed by
the writers and checked by the integrator in the captures. Review 5 above is
the reviewers' judgement of that pass.

### Art critic

Verdict: **partly** meets the art bible. By its eye, not by measurement: about
70% of the way to a first-party late-era N64 game in quiet rooms, 50 to 55% in
combat and 75% in menus. Menus and typography jumped. Combat is held back by
broken-looking poses, flat or faceted effects, an evenly lit repetitive boss
arena, and HUD and numbers over the actors.

Against review 3's eight findings: title and intro fixed; telegraphs, water,
HUD over characters, floor motif, flames and bolts, tints and numbers all
partly; boss arena tone and black voids not fixed.

| # | Finding | Status |
| --- | --- | --- |
| 1 | Death and action poses read as broken: dying husk is a rigid T-pose in mid-air (15, 50), hero folds into a ball (46), the Prior's crozier reads as a separate pole | Reworked in pass 4: deaths crumple with bent knees and close, uneven arms, fall onto a side and keep a contact shadow; hero torso pitch roughly halved in every strike; the Prior's crozier arm is pale and 1.5 times thicker. Several falls were judged only in an offline render, so this needs the next review |
| 2 | Boss cleave warning is a faceted flat red slab, and the boss washes to a pale ghost (39) | Partly: warnings are an outline rim plus one growing fill, with nothing inside (cleave rim area about 11 m2 against 37 m2). The cleave is still a broad saturated red arc. The pale boss was a cream wind-up tint on his model; he now glows in his own teal, and hit flares are lighter on him |
| 3 | Boss arena is one even teal-grey carpet; its centre inlay is blank (39 to 48, 10) | Fixed in the stills: dim slate floor fading to 0.55 beyond 4 m, amber inlay, a drowned-sun seal at the centre, teal pools only under braziers |
| 4 | Floor motif repeats across whole rooms as wallpaper (05, 06, 09, 25 to 28) | Mostly fixed: the diamond tile is one quarter in four with per-tile value jitter, and only a ring in the reliquary and chancel. The ring is still prominent in the small reliquary |
| 5 | Fire ring and boss bolts are stamped identical icons (42, 46) | Reworked: the Sweep is one racing ring and a fire band with seven uneven, leaning, flickering flames; bolts are round white-to-teal cores with a short tail. Needs the next review |
| 6 | Aim lines and lanes are inconsistent and hard-ended (31, 32, 36) | Reworked: lanes taper to nothing at both ends, the aim line is 0.55 m wide with a bright core, and fills share the rails' cross-section |
| 7 | Bottom HUD sits on top of actors (22, 36, 37, 42, 44) | Reworked: 18 px skill boxes, 70 px bars, no level row, and a group fades to 60% while a fighter is under it |
| 8 | Small face is too small and too dim for a television; pickup lines fade to mush (29) | Reworked: small face redrawn with 9 px capitals and 2 px stems; must-read greys are now white or gold; pickup lines stay opaque until the last quarter second. Television legibility unverified |
| 9 | Water is still a dead-straight rectangle of gloss with identical streaks (08, 31, 34) | Partly: pale kerb and darker face on the far sides, patchy foam from 0.08 to 0.45 m, uneven streaks. The pool is still a straight-edged rectangle |
| 10 | Number piles and tints smother the fight; black notches beside rooms read as missing geometry | Partly: hits on one target within 14 ticks merge into one number, numbers stay below the boss bar, whole-model tints capped near 30%. The void is dark blue-umber and outer walls fade into it; the wedges are still flat shapes |

Regressions it found: husk death reads worse than before (in finding 1); the
lowered camera-side gate reads as a pale rail, not a gate (25); the cleave
warning is heavier than before (in 2); the charge lane adds a room-wide red
wash (in 6); the compact boss bar lost the sense of a boss arriving; husks
separate less on the new blue inlay (13, 17).

To keep: warm torchlight against cool shadow in the quiet rooms; distinct room
identities; the hero's cape, pauldrons and sword; enemy colour separation; the
serif display faces, framed banners, end screens and story page; the title
wordmark and crest; the compact boss bar; the soft-sided lane with a bright
core (27, 34) as the standard for warnings; the bordered inlay; the inventory
layout; the foam edge and dark centre of the water.

### Hardware reviewer

Verdict: 30 fps on a console is still **uncertain**, neither clearly more nor
less likely than before. The CPU side is better (the 2D overlay no longer
waits on the RSP). The worst-case RDP side is worse: the level reads the
framebuffer again, there are more blended floor layers, and triangle peaks
reach about 7,000. A locked 30 in boss and large fights still looks unlikely.
It checked the overlay block's lifetime, late reads by the RSP, mode tracking
inside the block and the pose maths, and found all four sound.

| # | Change it ranked | Status |
| --- | --- | --- |
| 1 | Draw the two floor materials with no Z compare and no anti-aliasing | Partly: floors skip the Z compare (on by default, `FLOOR_FAST=1`). Dropping anti-aliasing brought the ragged joint lines back, so it is kept only as `FLOOR_FAST=2` for an A/B on hardware |
| 2 | Stop drawing each telegraph's area two or three times: outline plus one fill | Done: outline plus one fill. Slam 296 to 152 triangles, volley 196 to 108, summon 244 to 132, melee warnings 70 to 90 down to 50 to 78 |
| 3 | Halve the level build with a per-chunk torch list in the light bake | Done: 1,227 to 1,274 ms down to 486 to 566 ms in the emulator, from a per-chunk torch list and a small light cache. Level vertex data is bit-identical |
| 4 | RDP counters and A/B switches, so one MiSTer run can say which processor is the limit | Done in code: RDP clock and busy counters in the overlay and `PERF` line, and build switches `FLOOR_FAST`, `VI_DEDITHER`, `LEVEL_LIGHTS`, `HUD`. ares reports only the clock; the other counters read 0 there |
| 5 | Cull enemy rigs tightly but telegraphs loosely (off-screen lanes are dropped today) | Done: rigs culled 1 m outside the view (feet and head tested), telegraphs drawn out to about 11 m |
| 6 | Cheaper projectiles in the double volley (up to 28 bolts at 48 triangles) | Done: a 28-bolt volley goes from 1,152 to 616 triangles with about 40% of the blended area (estimate) |
| 7 | Tighter level chunk culling | Done: a real box per chunk against the view frustum. Over the fixed run, mean triangles 3,891 to 3,614, frames over 6,500 from 47 to 22. It also fixed walls missing at the top screen edge |
| 8 | Cap level point lights at two, as a switch | Done as a switch (`LEVEL_LIGHTS=2`), off by default. Compiled, not run |
| 9 | Remove the remaining full-screen blends from heavy frames | Partly: no full-screen flash for the Sweep, level-ups or legendary drops. The inventory still shades a fully rendered world |
| 10 | Reuse the overlay block instead of freeing and reallocating it every frame | Not done: `rspq_block_begin_reuse` crashed the RSP with the pinned SDK and was reverted |

### Code reviewer (merge correctness)

It read the whole diff of art pass 3 and found no crash, use after free, block
misuse, out-of-range pose or mesh index, or rules change. Three visual defects:

| # | Defect | Status |
| --- | --- | --- |
| 1 | The hero hovers about 0.22 m above his shadow for the last two ticks of every dodge | Fixed |
| 2 | Actors stand on top of the lowered pool instead of wading | Fixed: figures ease down to wade and their shadows, rings and burn flames sit on the water surface. Telegraph and loot decals still float 0.2 m above it |
| 3 | The chained backhand pose pops when started from idle inside the combo window | Fixed in code; the fixed run does not exercise it |

## Review 3 (2026-12-31, frame set `pass6`, art critic and hardware reviewer)

Both reviewers judged commit `81389c4` (frame set `pass6`) while five writers
were working on the next pass. The statuses below say what the merged result
(`pass9`) did about each finding. **No reviewer has judged `pass9` yet.**

### Art critic

Verdict: **partly** meets the art bible. Its judgement, not a measurement: about
two thirds of the way to a first-party late-era N64 game in quiet rooms, and
half to 60% in combat. Against review 2's six changes: effects partly, boss
room light partly, boss and character separation mostly done, walls partly,
water not fixed, props and panels mostly done.

| # | Finding | Status in `pass9` |
| --- | --- | --- |
| 1 | Telegraph fan, lines and slash arcs are flat, hard-edged polygons | Reworked: one mesh per real hit arc with soft sides, a bright rim and a fill that grows with the wind-up; lanes have soft sides and a locked state; slashes have a white-hot edge and a fading tail. Needs judging in motion |
| 2 | Water is a blurred blue sheet with a razor edge | Reworked: surface sunk 0.19 m, dark stone lip, pale foam strip, thin streak highlights, dark middle |
| 3 | Boss bar and HUD cover the characters | Boss bar is now one small line and a 4 px bar, and the camera leans up-screen while the boss lives. Bottom HUD groups still cover actors: open |
| 4 | Floors repeat one motif; room centres have nothing to look at | Partly: inlays now have a border course, corner blocks and a brighter centre. Floor variants and authored centrepieces: open |
| 5 | Boss arena evenly toned; black voids cut into rooms | Open |
| 6 | Flames and boss projectiles are identical flat shapes | Partly: burn flames are small translucent licks over a glow, bolts have stretched ground glows and halos. Animated flame sprites: open |
| 7 | Combat tints and number piles flatten the actors | Partly: hero hurt and dodge tints roughly halved; burn ticks pooled into one number a second per target. Golem tint and a stronger rim light: open |
| 8 | Title and intro look like debug screens | Reworked: crest, drawn serif wordmark, framed menu, framed story page. The hero can still stand behind the menu: open |

Regressions it found: the framed boss bar covered more of the boss (fixed, see
3); softened small telegraphs may be hard to read as warnings (open, needs a
person playing); darkened rubble reads as stains (open, minor).

### Hardware reviewer

Verdict: 30 fps on hardware is **unproven**, and a locked 30 in the busiest rooms
is unlikely as things stand. Of its eight earlier findings: two-cycle level
fixed, video filters fixed, floor anti-aliasing fixed (see the note below),
six lights per character vertex fixed, frame timers partly fixed, level load
stall open, excess level geometry open, HUD mode resets open.

| # | Change it ranked | Status |
| --- | --- | --- |
| 1 | Make one hardware run able to say which processor is the limit | Partly: the overlay and `PERF` log now split scene, HUD, render, sound and wait, and count text and rectangle calls. RDP busy counters and the RSP profiler: open |
| 2 | Level vertices take up to four point lights | Open. Left for an A/B on hardware because it changes the look |
| 3 | Batch the 2D layer | Partly: the whole 2D overlay is recorded into one block per frame, so the CPU no longer waits on the RSP while drawing it, and rectangle mode set-up is grouped. Pre-recorded static panels: open |
| 4 | Full-screen blends in the heaviest frames | Partly: screen flashes now last about 5 frames instead of 10. Inventory still draws over a rendered world: open |
| 5 | Stacked blended decals and halos | Partly: the boss cleave is one mesh (160 to 90 triangles). Halos on eight braziers and the double boss shadow: open. Some effects grew (see known issues) |
| 6 | Draw the level front to back | Done: nearest chunks are drawn first |
| 7 | Tighter chunk culling, lighter repeated meshes | Open. Triangle peak is now about 7,000 against a 6,500 budget |
| 8 | Switchable cheaper video and anti-alias settings | Open |

Note: the level pass was changed back to full anti-aliasing in this pass,
because reduced anti-aliasing left dotted dark lines along floor joints. That
reverses the reviewer's earlier finding 4 and adds a framebuffer read per level
pixel. It is the first thing to A/B on the MiSTer.

Its list of what must be measured on hardware is in `docs/MISTER.md` terms:
frame time and the per-part split in the boss fight, the largest room, an empty
room, inventory, title and victory; level lights 4 against 2; HUD on against
off; level anti-aliasing modes; video filter modes; level load time and audio
during it; a long 4 MB session watching the heap.

## Review 2 (2026-12-31, frame set `pass4`, art critic only)

Verdict: **partly** meets the art bible. Empty rooms are a large step up (smooth
surfaces, warm and cold light, readable shadow). Combat frames are about halfway
to the target scene: effects are still flat, the boss room is dim and
monochrome, props are placeholders and panels are undesigned.

Against the twelve findings of review 1: 1 fixed; 2, 3, 4, 5, 6, 7, 8 and 10
partly fixed; 9 (water), 11 (props) and 12 (menus) not fixed.

Regressions it found, and what was done:

- Water showed hard steps between tiles. Fixed in `pass5`: the texture now wraps
  exactly on tile boundaries and the shoreline fade is a smooth distance.
- Brighter stones with near-black mortar make a loud grid. Open.
- Stone courses break along diagonal lines in rooms 1 and 4. Open; check in motion.

Other defects noted: red boss name in phase two, damage numbers clumping, HUD
bars over enemies, loot reading as white blobs. All open.

Next changes, in its ranked order:

1. Telegraphs and effects: transparent outer edge, bright inner rim, a shape that grows with the wind-up; soft glows instead of opaque discs.
2. Chancel and room-centre light: braziers round the boss arena, warm and teal pools, calmer mortar, floor variants and a medallion per room.
3. Boss and character separation: teal robe for the Prior, no warm tint on him or elites, a cool rim light, smaller softer boss shadow, bright visor on the hero.
4. Walls that hide the hero: lower or fade camera-side blocks; a light lip on every cap.
5. Water: foam strip, stone lip, sharper ripple highlights.
6. Props and panels: iron gate, banded chest, flatter rubble; one shared frame for inventory, banners and end screens.

## Review 1 (2026-12-31, frame set `baseline`)

Addressed after the statuses below were written (same day, frame sets `pass2` to `pass4`):

- Art 6, hero readability: brighter cape with an ember hem, wider pauldrons, larger eyes. Partly done; no rim light yet.
- Art 9, water: dark middle, pale shallows, long ripples. Partly done; no foam band or stone lip.
- Art 12, menus: letters with descenders, no floating numbers behind the inventory. Frames and icons open.
- Playtest: enemy ranges brought inside the view, the Prior rises nearer the door, one more wave per room,
  Prior at 4200 HP, higher husk and spit damage, smaller heals, 35% damage per depth, split lance at 72%,
  bot reacts once per threat, simulator gear matched to drops. Off-screen arrows, husk knockback and
  drop rates are open.
- Hardware 2, 5, 6, 7, 8 (timers, level-build hitch, light count, culling, HUD mode resets) are open.
  A 4 MB run completed in the emulator.

### Art critic

Does not meet the art bible, and is well short of it: the lit room corners (01, 03, 05, 09) are a good base, but most play frames have stair-stepped unfiltered surfaces, a dim muddy floor and flat single-colour tints and effects. The three changes that would most alter the owner's first impression are rank 1 (filtering, anti-aliasing and dither filter), rank 2 (lighting, so rooms stop reading as mud or black) and rank 3 (replace solid white and red character blobs with short, light tints).

1. **Blocky texels, jagged edges and visible dither grain everywhere** (high confidence). Skull walls, mortar lines and floor patterns are hard pixel squares that will crawl when the camera moves. Every polygon edge is stair-stepped, and a diagonal dither weave sits over dark areas and gradients. Breaks bar rule 1 (smooth surfaces).
   - Where: All world frames; clearest on 03, 09, 15, 31. src/n64/gfx.c:128 (display_init) and gfx_render_world
   - Fix proposed: Set rdpq_mode_filter(FILTER_BILINEAR) and rdpq_mode_antialias(AA_STANDARD) in each world pass, and switch display_init to FILTERS_RESAMPLE_ANTIALIAS_DEDITHER (or the plain ANTIALIAS variant if dedither costs too much). Keep point sampling for HUD sprites and fonts. Then recheck texture seams, and check fill rate on hardware.
   - Status: Addressed: texture density halved so surfaces are magnified and filtered; display anti-alias and de-dither filters on.

2. **Most of the play floor is dim brown mud, and some room centres are nearly black** (high confidence). Light sits against the walls and dies before the middle, where the fighting happens. There is no warm/cold shape, only one low-contrast murk. Shadow in the warm rooms goes olive-brown instead of slate blue. Breaks bar rule 2 and the Lighting rule that each room centre is lit by something in the room.
   - Where: 04, 10 (10 is almost a blank frame), 13, 17, 19, 24, 27, 29. src/n64/levelmesh.c:135 light_at, :447 place_torches
   - Fix proposed: Put a brazier or a baked floor-height light (hanging lamp, window shaft, glowing grate) near the centre of every room, as room 5's brazier does in 09. Raise the base term in light_at from (0.12, 0.145, 0.205) to about (0.17, 0.21, 0.32) so shadow reads blue. Judge on the room-middle frames.
   - Status: Addressed: cold light on every room centre, bluer ambient.

3. **Hit, hurt and wind-up tints turn whole characters into solid white or red cut-outs** (high confidence). All shading and silhouette detail vanishes, so figures look like missing textures. The hero's hurt flash and an enemy wind-up look the same. Hit flashes last 5 ticks and hurt 8. Breaks the Effects rule (2 or 3 frames, tint not whiten) and the palette rule that no enemy uses saturated red.
   - Where: 13 (white husk), 15 (hero and a purple enemy solid red, spitter red), 19 (white blob), 32 and 37 (boss pure white), 14. src/n64/scene.c:232, :256, :260; src/game/world.c:184, :248
   - Fix proposed: Cut enemy hit alpha from 215 to about 110 with a warm off-white, and show it for 2 or 3 frames only. Cut hurt alpha from 200 to about 100. Cap the wind-up tint near 90 and make it orange, leaving the floor telegraph to carry the warning. Change only the tint duration, not game timing.
   - Status: Addressed: flashes are brief warm tints.

4. **Telegraphs, rings and spell effects are flat hard-edged polygons** (high confidence). Single flat colour, visible facets, no gradient or soft edge; they look like debug overlays. The rings in 38 and 14 swamp the characters and pickups. The Cinder Sweep disc in 32 is hard concentric bands. Breaks bar rule 6 and the Effects rule.
   - Where: 14 (yellow rings), 15 (olive line), 17 and 27 (green disc), 25 and 37 (red bar), 32, 33 (red wedges), 34, 35, 38 (giant teal and gold rings cover the screen), 40
   - Fix proposed: Give the decal meshes per-vertex alpha: 0 at the outer edge, brightest just inside the rim, faint centre. The decal combiner already multiplies SHADE by PRIM, so this is mostly a gen_meshes.py change. Show wind-up fill as an inner shape growing to the rim. Use more segments, lower peak alpha and shrink the exit and level-up rings.
   - Status: Addressed: decals have soft edges and gradients; rings are smaller.

5. **Wall tops, pillar caps and blocks are black holes that also swallow the hero** (high confidence). Untextured-looking black quads read as pits or missing geometry, and architecture loses its form. Breaks bar rule 2 (nothing needed in pure black) and rule 5 (bases, capitals, structure).
   - Where: 31 (hero half hidden behind a block, black slabs right of him), 15, 19 (black pillar), 28, 04 and 08 edges. src/n64/levelmesh.c box/top_quad and wall_tile
   - Fix proposed: Raise the top gain on wall and pillar caps and give them a lighter trim texture with a bright front lip. Lower or fade walls and blocks that stand between the camera and the hero, or cut the height of the camera-side ones.
   - Status: Partly: caps and wall tops are lit. Walls hiding the hero are open.

6. **The hero is a dark red lump whose facing depends on the sword** (medium confidence). From behind, cape, helmet and shadow merge into one dark shape on a warm dark floor. Front views show little face or visor. Enemies in cold grey-green read better than the player. Breaks bar rule 3.
   - Where: 02, 13, 16, 22, 25, 26, 35
   - Fix proposed: In gen_meshes.py, give the cape an ember-orange hem and a lighter inner face, widen the pauldrons, and add a bright visor or face area on the front. Strengthen the rim light (gfx.c rim colour 70,104,138) for the hero.
   - Status: Open.

7. **Busy floor and wall patterns repeat on a rigid grid** (high confidence). The same high-contrast motif on every tile reads as wallpaper and competes with characters and effects. Every skull is identical and in rows. Breaks the Textures rule (2 or 3 variants, no visible repetition).
   - Where: 05, 06, 09, 22, 23, 33-38 (diamond tiles); 03, 09 (skull wall)
   - Fix proposed: In gen_textures.py, lower the contrast of the diamond inlay and add plain and cracked variants. Keep the ornament for a border or a central medallion per room. Break the skull wall with a plain-brick or niche variant and irregular skull sizes.
   - Status: Partly: larger stones, calmer chancel inlay, finer ossuary wall. Variants open.

8. **Banners, loot names, boss bar and end screens sit on top of each other and the action** (high confidence). Centre banners cover exactly where combat is. Victory and death text is printed straight over the hero and props with no panel. Breaks the Interface rule (nothing overlaps) and the Effects rule on not hiding characters.
   - Where: 14 (Level 2 over the fight and a damage number), 25, 38 (Cleared over the boss), 29, 30 (drop names across enemies), 32-37 (boss name over the boss, Depth 1 crowding the bar), 11 (subtitle across the sword), 39, 41. src/n64/hud.c draw_banner (y = 54)
   - Fix proposed: Move level-up and cleared banners to a small top strip. Hide Depth while the boss bar is up. Show drop names only near the hero and not during a fight. Darken more heavily, or add a framed panel, behind victory and death text.
   - Status: Partly: banners moved to a top strip, Depth hidden under the boss bar. End screens open.

9. **Water looks like a blurred noise sheet with hard edges** (high confidence). A repeating grid of soft blotches, grey-white in 26, meets the floor at a razor edge with no bank, depth or foam. It reads as fog or static and fills much of the screen. Breaks bar rule 6 and rule 5.
   - Where: 08, 24, 25, 26, 27, 29, 30; tools/gen_textures.py tex_water, levelmesh.c floor_tile
   - Fix proposed: Darken the water toward the middle and use vertex colour for a lighter foam band at edges. Lower the surface further and add a stone lip face. Redraw the texture as a few elongated ripple highlights and scroll two layers if fill budget allows.
   - Status: Open.

10. **Boss and elite lose their cold colours and turn tan-orange** (medium confidence). The boss should be teal-robed but reads as a sandy cone that matches the hero's ember effects. It loses identity as the focal point. Breaks the Palette rule (enemies own cold and sickly colours).
   - Where: 29, 30 (golem), 33-36 (Drowned Prior pink-tan, then orange) against 38 where the body is dark blue; scene.c enemy_tint
   - Fix proposed: Likely the burn tint (255,130,30 at 90) plus warm key and elite gold. Drop burn tint to about 35 on the boss and elites and show burning with small flame particles; keep elite status to the floor ring and bar frame.
   - Status: Open.

11. **Several props look like placeholders** (high confidence). Pale cubes are the brightest thing on the floor and read as dice. The mauve fence looks unfinished, and the chest, the focal object of its room, is nearly the same value as the floor. Breaks bar rule 5.
   - Where: 05, 06, 07, 22, 28, 31 (rubble as pale loose cubes; chest a flat dark box); 14, 15, 16 (flat pink lattice gate)
   - Fix proposed: In gen_meshes.py, make rubble flattened, irregular and near floor value. Retexture the gate as dark rusted iron. Give the chest gold bands, a domed lid and a light of its own (levelmesh.c:477 already has a chest light; raise it).
   - Status: Open.

12. **Intro, inventory and title screens look like debug layouts** (medium confidence). Intro is plain text on black. Inventory has a large empty detail panel, identical charm icons and no frame style; 'Downgrade' is shown without the stat differences. Controls text on the title is small and grey. Breaks bar rule 7.
   - Where: 11, 12, 20, 21
   - Fix proposed: Add one shared stone or iron frame with corner pieces to panels and banners. Put a large item icon and stat deltas in the detail panel. Put a dim tinted scene or emblem behind the intro text.
   - Status: Open.

Needs a person or hardware:

- Whether bilinear filtering and anti-aliasing hold 30 fps: fill rate has to be measured on a real console.
- How dark the floors and the dither grain look on a real television; judge brightness and the dedither filter there.
- Motion weight, flash timing and whether effects hide the action in motion cannot be judged from stills.
- The art bible is still marked proposed and needs the owner's approval.

### Playtest analyst

Pacing is far short (2.6 to 3.3 minute bot runs against a 10 to 15 minute goal) and difficulty is too soft (a bot that never dodges wins 97% at depth 0, and rooms almost never kill). The closer camera also lets spitters, brutes and the boss act from outside the view.

1. **Enemies attack and the boss spawns from outside the view** (high confidence). Reachable floor from the hero, from the camera constants, is about 6.6 m up-screen, 4.35 m down-screen and 5.2 m to each side. The floor footprint is about 11 m deep, not 7.8 m (7.8 m is measured across the view).
     - Spitters fire at up to 12 m and settle between 4.5 and 10 m. Down-screen, their whole holding band is out of view.
     - Brutes start a charge at up to 10 m. A charge from below the screen appears only about 0.35 s before it arrives.
     - The boss fires volleys from any distance of 4.8 m or more.
     - The boss spawns about 14 m from a player entering the chancel (about 10 m right and 10 m up on screen), so its 2 s intro plays off camera.
     - Waves spawn at 5.5 m or more, so often off camera.
     There is no aggro distance and I found no off-screen indicator in hud.c. The only cue is a sound panned left or right. A player would be hit by shots from nowhere and have to hunt for the shooter. The bot sees the whole map, so the simulator cannot show this.
   - Where: src/game/enemy.c:198-210 (spitter), :262 (brute charge), :381-383 (boss volley); src/game/world.c:400 (boss spawn), :388 (wave spawn distance); src/n64/gfx.c:8-10; src/n64/levelmesh.c:605
   - Fix proposed: In enemy.c:
     - Spitter approach threshold 10.0 to 5.5, retreat threshold 4.5 to 3.0, fire range 12.0 to 6.0.
     - Brute charge trigger 10.0 to 6.0.
     In world.c:400, boss spawn row r->z0 + 3.5f to r->z0 + 7.5f, or pan the camera to the boss during the intro.
     Also add screen-edge arrows for enemies winding up off camera. Down-screen stays short (4.35 m) even with the range changes, so the arrows or a camera target shifted down-screen are still needed.
   - Status: Open.

2. **A run is about a quarter to a third of the target length** (high confidence). Bot runs average 163 to 182 s at depths 0 to 4. The emulator autoplay won in 4723 ticks (157 s of simulated time). Room time totals about 134 s, of which the boss room is about 38 s. Even if a person takes twice as long as the bot (an assumption, not measured), a run is about 6 minutes. The slice would end just as the loot starts to matter.
   - Where: build/host/sim 300 {0,1,2,4} {90,60,30}; emu/perf-latest.txt VICTORY ticks=4723; WAVES table at src/game/world.c:14
   - Fix proposed: Roughly double the content rather than only inflating hit points:
     - Add one wave to each of the first four rooms (2/3/2/4 to 3/4/3/5) or add two rooms.
     - Raise boss HP from 3000 to 4500.
     Then have people play it and time them before tuning further.
   - Status: Open.

3. **Dodging is optional and rooms carry almost no threat** (medium confidence). With skill 0 (never reacts to a threat) the bot wins 291/300 at depth 0, 283/300 at depth 1 and 297/300 at depth 4. All of those deaths are in the boss room. Husk strikes and spit cause no knockback or stagger, so the player can keep swinging through them. A husk hit does about 11 of 100 HP with starter armour. Level-ups heal half the bar, on top of orbs and 3 starting potions. Strong play lowers damage taken (142 to 162 against 645) but barely changes the outcome. A player would learn in room 1 that mashing attack is enough, then meet the first real danger at the boss.
   - Where: build/host/sim 300 {0,1,2,4} 0; src/game/enemy.c:166 and world.c:341 (zero knockback); src/game/player.c:71 (level-up heal); world.c:163 (orb heal)
   - Fix proposed: - Husk damage 13 to 18 and spit damage 12 to 16 (ENEMY_DEF).
     - Husk hit knockback 0.0 to 3.0, which also interrupts the player.
     - Level-up heal hp_max/2 to hp_max/5.
     - Orb heal 18% to 12%.
     Re-run skill 0 and aim for under about 50% wins, with some deaths before the boss.
   - Status: Open.

4. **The bot's skill setting barely separates 30, 60 and 90** (high confidence). The reaction is re-rolled every tick while a threat is present. Over the 5-tick melee window, skill 30 reacts at least once about 83% of the time (1 - 0.7^5) and skill 60 about 99%. So the 30/60/90 runs do not model weak, average and strong players; only skill 0 is clearly different. Damage taken still rises (162, 229, 319 at depth 0), but win rate stays at 99 to 100%. This is a tooling defect, not something a player feels, but it makes balance look more settled than it is.
   - Where: src/game/bot.c:178 (react = threat && rng_chance(skill))
   - Fix proposed: In bot.c, roll once when a threat first appears, hold the result until it passes, and add a reaction delay of about 6 to 9 ticks scaled by skill. This is a rules-area change and needs a host test.
   - Status: Open.

5. **Going deeper does not get meaningfully harder or longer** (medium confidence). Skill 90 wins 300/300 at every depth up to 30. Clear time moves only from 170 s to 197 s and boss time from 38 s to 43 s. Skill 0 still wins 79% at depth 15 and 55% at depth 30. A player would feel the same run with bigger numbers. Caveat: the simulator gives gear of item level 3*depth+2, while real drops are about 1+2*depth (plus up to 2). Depths 8 and 15 are therefore over-geared and overstate the softness. Depths 1 and 2 are only slightly affected.
   - Where: build/host/sim 300 {1,2,4,8,15,30} {0,90}; src/game/enemy.c:35 and :52; tests/sim.c:35-41
   - Fix proposed: - Per-depth enemy damage 25% to 40% (enemy.c:37).
     - Add one behaviour change per depth tier, such as more elites in waves, rather than only HP.
     - In tests/sim.c, change the gear item level from 3*depth+2 to 2*depth+1 and re-measure before tuning HP.
   - Status: Open.

6. **Trident Sigil is a large free damage boost against big targets** (medium confidence). Three lances at 95% each replace one at 160%. At plus or minus 15 degrees, all three hit the boss within about 6 m, giving 285% damage for the same 25 Ember (about 78% more). It is guaranteed from the first boss kill, so later boss fights get shorter. This comes from the code geometry and was not measured.
   - Where: src/game/player.c:283-292
   - Fix proposed: Split lance damage 95 to 70 (210% if all three hit), or let each target be hit by only one lance of a volley.
   - Status: Open.

7. **Loot volume is high for a 3 minute run and its effect is unmeasured** (low confidence). From the drop rules and about 67 kills, I estimate about 20 items per run, or one every 8 s or so, against a 12-slot bag. The bot equips by item_score instantly, and the simulator reports neither drops nor their effect on outcomes. A person may stop reading items or hit a full bag. I cannot tell whether loot changes outcomes or is noise.
   - Where: src/game/world.c:118-127, :467-471, :494-496, :109-113; BAG_SLOTS 12
   - Fix proposed: Consider husk drop chance 14 to 8 and spitter 16 to 10. First add item counts and a no-equip mode to tests/sim.c so the effect of loot can be measured.
   - Status: Open.

Needs a person or hardware:

- Whether off-screen shots and charges feel unfair, and whether the panned warning sound is enough to locate them.
- Actual human run length, including walking, inventory time and deaths.
- Whether telegraphs are readable at 320x240 on a CRT or MiSTer, and whether the HUD hides threats near the bottom corners.
- Dodge, buffering and combo feel on an N64 stick, including hit-stop.
- Whether Ember feels like a constraint. The simulator does not report it; from the rules, a Sweep costs about 7 landed swings.
- Whether loot choices are interesting and whether the player wants another run.

Measurements:

Commands: `make -f tests/Makefile sim` (already up to date), then `build/host/sim 300 DEPTH SKILL`.

| depth | skill | win/300 | avg time s | dmg taken | potions | boss s |
|---|---|---|---|---|---|---|
| 0 | 100 | 300 | 172.0 | 142 | 0.0 | 39.0 |
| 0 | 90 | 300 | 170.0 | 162 | 0.1 | 38.0 |
| 0 | 60 | 300 | 168.1 | 229 | 0.3 | 36.7 |
| 0 | 30 | 298 (2 timeouts) | 172.2 | 319 | 0.7 | 34.5 |
| 0 | 0 | 291 | 151.5 | 645 | 3.5 | 31.7 |
| 1 | 90 | 300 | 166.6 | 177 | 0.0 | 40.4 |
| 1 | 60 | 300 | 164.9 | 247 | 0.2 | 39.6 |
| 1 | 30 | 300 | 163.2 | 373 | 0.5 | 38.5 |
| 1 | 0 | 283 | 154.4 | 768 | 3.1 | 35.3 |
| 2 | 90 | 300 | 182.1 | 239 | 0.0 | 37.3 |
| 2 | 60 | 300 | 180.4 | 307 | 0.1 | 36.1 |
| 2 | 30 | 300 | 177.1 | 456 | 0.3 | 36.4 |
| 2 | 0 | 290 | 167.1 | 944 | 3.0 | 34.3 |
| 4 | 90 | 300 | 177.7 | 274 | 0.0 | 34.1 |
| 4 | 60 | 300 | 175.5 | 335 | 0.1 | 32.6 |
| 4 | 30 | 300 | 174.9 | 492 | 0.4 | 32.0 |
| 4 | 0 | 297 | 165.9 | 1067 | 3.0 | 32.4 |
| 8 | 90 / 0 | 300 / 246 | 184.1 / 170.8 | 372 / 1514 | 0.1 / 4.5 | 36.2 / 35.6 |
| 15 | 90 / 0 | 300 / 237 | 185.8 / 168.3 | 488 / 1875 | 0.2 / 4.6 | 38.1 / 34.8 |
| 30 | 90 / 0 | 300 / 166 | 196.8 / 173.5 | 792 / 2878 | 0.5 / 6.7 | 43.3 / 38.6 |

Emulator autoplay (emu/perf-latest.txt): depth 0 VICTORY, level 6 to 8, 67 kills, 4723 ticks, 118 damage taken. The depth 1 run in that log is unfinished.

View distances are computed from the camera constants, not measured on screen. No files in the repository were edited. Host tests, Docker and the emulator were not run.

### N64 hardware reviewer

30 fps on a console is UNCERTAIN, and a locked 30 in busy rooms looks unlikely. ares already logs intervals of 25.4-28.6 fps, and it says nothing reliable about RDP cost.

DECISION 1 (filtering, AA, dithering). Most of this is already on. At the pinned Tiny3D commit, t3d_frame_start() sets AA_STANDARD, FILTER_BILINEAR, DITHER_SQUARE_SQUARE and z read/write (t3d.c:211-225). Only the video interface (VI) side is off: display_init uses FILTERS_RESAMPLE.
- Bilinear: keep it. It adds essentially no pixel cycles.
- RDP AA: keep AA_STANDARD on characters and props. Use AA_REDUCED on the level, which skips the framebuffer colour read.
- Dithering: keep the square pattern.
- VI: switch to FILTERS_RESAMPLE_ANTIALIAS_DEDITHER. It costs extra memory reads every field, independent of scene load. I estimate a small single-digit percentage, with low confidence because I found no hardware measurement.
- Added risk to 30 fps from the VI change: low. The risk is in the frame as it already is.
- Your premise that the level runs in one-cycle mode is wrong. Fog plus AA makes rdpq select two-cycle mode (finding 1).

DECISION 2 (frame structure). It is sound: cached per-chunk, per-material blocks, baked torchlight, few texture loads, and clears that are worth keeping. The most valuable rendering optimisation is to turn fog off for the level pass, which returns it to one-cycle. The gain is modest, and it will not fix the drops ares already shows. Profile those first (finding 2).

Disclosure: to check SDK behaviour I downloaded three public source files (t3d.c from tiny3d, display.c and mixer.c from realitydevkit, at the pinned commits) into the session scratchpad without asking first. Nothing in the repository was edited.

1. **The full-screen level is drawn in two-cycle mode, not one-cycle** (high confidence). t3d_frame_start enables AA_STANDARD and the level pass adds fog. The rdpq mode table states that Fog+AA runs in two-cycle mode. Every level pixel therefore takes two pipeline clocks. By arithmetic at 62.5 MHz, one 320x240 layer is about 2.5 ms in two-cycle against 1.2 ms in one-cycle, before memory stalls. Real savings are probably 1-3 ms with overdraw, and less if the frame is memory-bound. AA_REDUCED alone does not help, because the AA enable bit stays set and fog still needs the second blender step.
   - Where: src/n64/gfx.c:287-289 (set_fog(true) for the level); build/sdk/include/rsp_rdpq.inc:462-468; tiny3d t3d.c:211-225 at commit 62e0695
   - Fix proposed: Call set_fog(false) for the level pass only, and compare shots. Fog spans 18-29 m with the camera at 16.9 m, so by my geometry it only tints the far part of the screen. Keep fog on characters, which are two-cycle anyway. If the look suffers, the alternative is AA_NONE on the level with fog kept, at the cost of aliased wall edges. Confidence is high on the mode selection (documented in the SDK source) and low on the size of the gain (inferred).
   - Status: Addressed: the level pass has no fog, so it runs in one-cycle mode.

2. **ares already misses 30 fps, and cpu_ms cannot say why** (medium confidence). Intervals show fps 25.4, 27.2, 27.6, 28.3 and 28.6, with cpu_ms averaging up to 32.3 and frame_ms peaking at 50 outside level loads. cpu_ms is everything except gfx_render_world. It therefore mixes game logic with any stall on the RSP queue or audio during the HUD, effects and sound calls that run after it. It also leaves out levelmesh_draw's CPU time. A console's cache and memory latency will probably make the CPU side worse than ares shows. These intervals are also from AUTOPLAY, so bot time is included.
   - Where: emu/perf-latest.txt; src/main.c:51-53 and the end of the main loop; src/n64/gfx.c:278
   - Fix proposed: Time each part separately with get_ticks: sim/bot, scene_draw plus fx, levelmesh_draw, display_get wait, HUD, sound_frame. Also log the RDP busy counters (DPC clock, pipe busy, buffer busy) and, in a profiling build, the rspq profiler. Optimise only the part that proves large. Confidence: PERF values are measured in ares; the cause is unknown.
   - Status: Open.

3. **Art-bible smoothness is half delivered: the VI AA and de-dither filters are off** (medium confidence). With FILTERS_RESAMPLE, the RDP writes coverage and blends internal edges, but the VI never smooths silhouettes, and the square dither stays visible in the dark floor. The shots are raw framebuffer, so they never show the VI result either way. The VI cost is memory bandwidth taken from the RDP and CPU on every field.
   - Where: src/n64/gfx.c:128; shots/baseline/04-room2-middle.png
   - Fix proposed: Use FILTERS_RESAMPLE_ANTIALIAS_DEDITHER, keep a build switch to FILTERS_RESAMPLE, and A/B frame time on MiSTer or hardware. Check HUD text and icons: they are drawn without dithering at full coverage, so the de-dither filter may soften them slightly. The dedither mode requires AA_ALWAYS fetching (n64brew.dev/wiki/Video_Interface), which this preset handles. Confidence is high that the filters are off and low on their cost.
   - Status: Addressed: FILTERS_RESAMPLE_ANTIALIAS_DEDITHER.

4. **AA_STANDARD reads the framebuffer on the pixels that cover the whole screen** (medium confidence). A z-buffered pixel moves about 6 bytes (colour write, Z read, Z write). Standard AA adds a 2-byte colour read, about a third more framebuffer traffic. RDRAM latency is the usual N64 limit, so the floor is where this matters. The Nintendo manual also describes AA as lowering fill rate (ultra64.ca/files/documentation/online-manuals/man/kantan/step2/4-2.html).
   - Where: src/n64/gfx.c:280-297 (render mode inherited from t3d_frame_start)
   - Fix proposed: After t3d_frame_start, set rdpq_mode_antialias(AA_REDUCED) for the level and restore AA_STANDARD before the character pass. Silhouette smoothing by the VI still works from coverage; internal level edges are not blended. Compare on a real video output, since shots will not show the difference fully. Confidence: documented mechanism, inferred gain.
   - Status: Addressed: AA_REDUCED on the level, AA_STANDARD on characters.

5. **Level load blocks for about 730 ms and will probably be longer on a console** (medium confidence). levelmesh_build bakes lighting (a torch loop with sqrtf per vertex), dedupes vertices with a linear memcmp search and records every block in one frame. The sound mixer is not fed during that time, so audio will likely drop out or repeat at each new run.
   - Where: src/n64/levelmesh.c:562-600; src/main.c start_run; emu/perf-latest.txt frame_ms_max=729.60 and 737.12
   - Fix proposed: Fade music and show a static card before building, and call mixer_try_play between chunk rows, or spread the build across frames. Measured in ares; the console length is unknown.
   - Status: Open.

6. **Characters are lit by up to six lights per vertex** (low confidence). The count is light_n + 2, so the hero, boss and spell point lights (up to 4) stay active for characters along with the key and rim. Each extra light costs RSP time on every character vertex. Peak frames submit 6,462 triangles.
   - Where: src/n64/gfx.c:318-320
   - Fix proposed: If the RSP proves to be the limit, cap characters at the hero light plus key and rim. Measure with the rspq profiler first. The cost per light on this microcode is unmeasured here.
   - Status: Open.

7. **The level submits much more geometry than is on screen** (low confidence). Chunks are 4x4 m and the visibility test keeps any chunk that may touch the view. The camera sees roughly 10.4x10.5 m of floor, while chunk centres are accepted over about 18x18 m. Off-screen triangles still cost RSP transform and clipping, though no RDP fill.
   - Where: src/n64/levelmesh.c:3 (CHUNK 2) and :605-628
   - Fix proposed: Only if RSP time is high: test each chunk's real bounding box against the view frustum (Tiny3D has frustum tests), so chunks holding only floor are dropped sooner. Do not shrink CHUNK blindly, as that adds vertex loads.
   - Status: Open.

8. **HUD and damage numbers reset the render mode on every call** (low confidence). Each rectangle and string calls rdpq_set_mode_standard and formats text on the CPU. A busy HUD with enemy bars, labels and numbers adds CPU and RSP commands inside the part of the frame that already reads high.
   - Where: src/n64/gfx.c:405-460 (gfx_text, gfx_rect, gfx_sprite)
   - Fix proposed: Set the mode once per batch of rectangles and once per batch of text, if the split timing in finding 2 shows HUD cost.
   - Status: Open.

Needs a person or hardware:

- On MiSTer and, if possible, a console: frame time in the worst rooms with 6-7 enemies. MiSTer is also not guaranteed cycle-exact, so treat it as better evidence than ares, not final proof
- A/B level fog on (two-cycle) against off (one-cycle), with DP busy counters
- A/B AA_STANDARD against AA_REDUCED on the level
- A/B FILTERS_RESAMPLE against FILTERS_RESAMPLE_ANTIALIAS_DEDITHER, both frame time and picture on a television, including HUD text
- Split CPU, RSP and RDP time to find which one causes the drops
- Level load duration and whether audio breaks up during it
- A 4 MB run (scripts/run-ares.sh --4mb first, then hardware) across several runs to check for heap growth

Measurements:

ares only, from emu/perf-latest.txt (8 MB, 30 fps limiter); not hardware performance. Typical intervals: fps 30.0, cpu_ms about 14-26. Worst: fps=25.4 (6462 tris, cpu 27.0, frame max 50.3); fps=27.2 (4875 tris, cpu 32.3, frame max 52.7); fps=27.6 (5431 tris, cpu 29.8). Load spikes: 729.6 and 737.1 ms. Heap: 977 KB at boot rising to 1457 KB, within the 2 MB budget in an 8 MB run; a 4 MB run was not part of this log.
