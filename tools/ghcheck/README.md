# ghcheck: offline deformation check for the converted Guitar Hero characters

Plays Rock Band 3's own animation clips on each converted character milo (the glTFMilo
output in `gh2-work`/`gh3-work`'s drop-ins) the way the game poses and skins it, and reports
where the mesh deforms badly. No game launch. Nothing of the game, glTFMilo or the GH discs
is in this folder; it reads them from the folder named by the `RB_IMPORTS` environment variable
(`<rb-imports>` below; tools/rb_imports.py).

```
python -I tools/ghcheck/verify.py --png <out.png>       # reader/rig checks, stick figures
python -I tools/ghcheck/check.py [prefab|suffix ...]    # all 42 by default, ~1 min each
python -I tools/ghcheck/check.py x --milo <file.milo_xbox> --gender female --out <dir>
python -I tools/ghcheck/check.py --static-only           # redo only the static checks
python -I tools/ghcheck/check.py x --stale-heads          # also the head shapes a pooled character can keep
python -I tools/ghcheck/report.py                       # report.md + contact_sheet.png
python -I tools/ghcheck/rb3clip.py <clipset.milo_xbox> [--clip NAME --dump]
python -I tools/ghcheck/check.py --lengths sidecar|full|partial --out <dir>   # on the character's own bone lengths
python -I tools/ghcheck/ownlen.py measure|sheets|report  # own lengths: hands, feet, before/after sheets
python -I tools/ghcheck/ownlen.py floor [prefab ...] [--write]  # stand each sidecar's pelvis on the floor
python -I tools/ghcheck/ownlen.py pedals [prefab ...] [--write] # lower a seated drummer onto the kick pedal
```

`floor` skins the meshes with a foot joint over every third frame of the standing body clips
(guitar, keyboard, mic) on the drop-in's sidecar, with CharIKScale's pelvis height, and takes
the median lowest vertex; more than 1 in off the floor, `--write` sets the sidecar's
`bone_pelvis` z (the pelvis height scale is it over RB3's) to stand it on the floor, with a
comment line saying so. tools/gh2/dropin.py (and so tools/gh3/dropin.py) runs it on each
sidecar it writes. Of the 42 three move: Lou and Lou 2 (hooves 6.2 in under the stage, 7 in
in the venue captures) and GH2 Pandora (her boots reach 2.4 in under the bind's floor; -2.1
in); the rest are within 0.7 in. Drummers aren't affected: band3 keeps RB3's pelvis height
on drums. (Lou's hooves since 2026-11-23: his hoof turns about the pastern, see
tools/gh3/GH3_FORMAT_NOTES.md, "Lou's hooves"; he moves 1.7 in now.)

`pedals` (also run by the drop-ins on each sidecar): band3 keeps RB3's seat on drums, and in
game the kick foot stays where the drum clips' FK leg puts it (the hi-hat foot is IK'd onto its
pedal; measured through /execute, the constants and findings are in ownlen.py). Over RB3's seated
drum clip frames on the sidecar's lengths at RB3's seat it measures how far the kick pedal lies
out of the leg's reach (calibrated on GH3 Midori in game); a leg that can't reach it (only Midori
1/2) gets `drum_seat 0 <down>` from `--write`, down by how much higher its FK kick toe sits than
RB3's (at most 3 in, never up), which band3 moves the seated pelvis by.

`--lengths` poses each character on its own joint offsets (tools/gh2/lengths.py) in place of
the deform rest's local translations, as band3 does for a custom character that ships a
`<prefab>.lengths` sidecar (`src/Hooks/custom_characters.cpp`): `sidecar` reads the one
beside the milo, `full`/`partial` compute that joint set from the drop-in build's glb.
`ownlen.py measure` plays the body clips on RB3's and the own lengths, with CharIKScale's
pelvis height scale (`rig.Rig.ikscale`), and reports where the hands land against the IK
targets (RB3's FK hand, in the guitar's frame or the world) and how far the own arms fall
short of them, and the GH feet's sole height in the standing clips; `sheets` draws baseline /
full / partial per character, `report` writes `ownlen.md`. Which channels the clips set:
every body clip sets `bone_pelvis.pos`; no limb, spine, clavicle, neck or head joint gets a
position (only IK targets, instrument and mic bones, and one guitar dircut's face bones).

Output (default `<rb-imports>\ghcheck`): `<prefab>/result.json`,
`<prefab>/worstpose_N.png` (face, hands, shoulders in the worst poses; plain | flagged red),
`<prefab>/region_N_<part>.png` (the top four regions and the worst face, hands and shoulders
region, each in its worst pose from two sides, and at the bind and the game's rest), `<prefab>/poses/*.json` (below), `report.md`, `contact_sheet.png`.

## Files

| file | does |
|---|---|
| `rb3clip.py` | CharClip / CharBonesSamples reader and sampler; the channel → bone-local rules |
| `rig.py` | RB3's skeleton posed as the game does: gender deform, head shape, clip, viseme Base, CharEyes, twist servos |
| `character.py` | a converted milo as arrays; the game's linear blend skinning |
| `poses.py` | which clips and frames are played |
| `metrics.py` | per-triangle stretch/compress/area/flip, per-vertex drift, eyeballs poking through the skin; flags and severity |
| `static.py` | static checks on the milo and the converter's glb/report; joint misfit |
| `render.py` | numpy software renderer for the close-ups |
| `posefile.py` | pose files |
| `check.py`, `report.py` | the run and the ranked report |
| `verify.py` | the reader's and rig's checks against the game's own data |
| `blink.py` | the upper lids against the eyeballs in RB3's Blink viseme (0, 0.5, 1) and the look-at's pitch limits, on the drop-in's sidecar: the lid pivot's distance from the eyeball, how far the lid leaves the eyeball's surface (`slide`), the share of the eyeball the closed lid hides (`cover`, from front renders with the eyeballs flat magenta), the eyeball poke; front and cut-away close-ups per drop-in (`--dropin LABEL=DIR` for A/B); `--sweep` tries lid pivots further back as gh2gltf's `EYE_BACK` would bind them (tools/gh2/GLTFMILO_NOTES.md, "Blinks") |
| `legcloth.py` | coat tails, kilts, skirts and the crotch: guitar, seated drum and walk/kick clips at 30 steps/s with the milo's CharHairs simulated; leg-region edges past 3x (the in-game check's), the `--panel` meshes' vertices inside the legs, cloth jerk; pictures of the worst sample (`--mark stretch|inside`) |
| `clothsim.py` | the milo's CharHairs simulated as RB3 does (the decompilation's SimulateInternal) over body clips played back to back, with its collides: strand vertices inside the body against the rigid placement (venue_cloth's measure), coming round the front, swing, stretch, jerk; `--set` tries other physics, `--rate` the game's frame rate (band3 steps once per game frame) |

## How the game poses a character (what rig.py reproduces)

Worked out with the public RB3 decompilation (github.com/DarkRTA/rb3) as a reference; no
code copied.

1. `char/main/gen/skeleton.milo_xbox`: 492 Trans with rest locals (= the male deform's frame 0).
2. `BandCharacter::SetDeformation`: the gender's clip in `char/main/shared/gen/deform.milo_xbox`
   (`female`/`male`, 18 frames = 6 builds x 3 heights; bone lengths depend on height only)
   is posed over the skeleton. Default here frame 0 (the base build, mid height). A female's
   bone lengths differ a lot from skeleton.milo's (thigh 20.3 vs 15.0 in, clavicle→upper arm
   3.5 vs 6.2, forearm 10.9 vs 9.6, hand 9.4 vs 10.1, finger offsets, upper arm rest turned 25°).
3. Body clips set their channels (`<bone>.pos` local translation, `.quat` local rotation,
   `.rotx/.roty/.rotz` a rotation about one axis replacing the local rotation, `.scale`).
3b. `BandCharacter::DeformHead` → `BandHeadShaper`, once at load: the head shape. The
   gender's head clips (`char/main/shared/gen/head_<gender>_clips.milo_xbox`: `base` plus
   relative `eye`/`brow`/`mouth` frames weighted by the description's sliders, 0.5 = none)
   set `bone_X-eye-base` (the eye's and the upper lid's pivot), `-lid-blink`,
   `-eyelid-low-blink`, the brows' `-eyeshape`, `jaw_base` and the teeth. The male shape
   puts the eyes 0.49 in forward of skeleton.milo's, the female's 0.9 in lower. The game
   shapes only an outfit with a `head.mesh`; a headless prefab keeps whatever its pooled
   BandCharacter last had (the venue captures of 2026-11-20 show male GH characters under
   a female shape: eyes 0.9 in low, lids torn). band3 now gives a headless character with a
   `.lengths` sidecar (every converted one) its gender's neutral shape, and any other headless
   prefab the shape its meshes were bound at (`src/Hooks/custom_characters.cpp`), so the
   neutral shape is the rest here;
   `--stale-heads` adds poses under the other gender's shape and the skeleton's.
4. `CharFaceServo` every frame: identity + weighted relative visemes, rotated by the viseme
   set's `Base` clip (`viseme_<gender>.milo_xbox`). So the face joints sit at Base's offsets,
   not skeleton.milo's (a female's 1-1.8 in off; the male Base matches within 0.6 in).
5. `CharUpperTwist` (main.milo `upperTwist_L/R.ik`): upperTwist1/2 get 1/3, 2/3 of the upper
   arm's twist about its own axis (they hang off the clavicle, not the upper arm).
   `CharForeTwist` (`foreTwist_L/R.ik`, offset/bias read from main.milo): foreTwist1 is put
   on the forearm's frame with 1/3 of the hand's twist, foreTwist2 2/3, placed along the
   forearm (they hang off the upper arm, so without this servo they don't bend at the elbow).

6. `CharEyes` (main.milo `CharEyes.eyes`), after the face servo: each eye's `CharLookAt`
   (no roll: local Y on the target, Z from (-1, 0, 0)) within the eye shape's limits, then
   `CharEyes::LidTrackAndClampingUpdate` (0x823837A8; not in the decomp, read from the
   game's code): with f = (1 - blink) x the eye's local Y.x (its pitch component; up +),
   the upper lid `bone_X-lid` turns about its Z by -track x f (`ulid_track_up` when f >= 0,
   else `_down`), the lower lid `bone_X-eyelid-low` moves f x `llid_track_up/down` along its
   X; where the `-blink` children cross ((lower - eye) x (upper - eye) along the eye's X > 0)
   the lower lid moves to their midpoint and the upper lid turns down onto it; then the lower
   lid is put back at its distance from the eye. Track values and look limits are per eye
   shape, keyed in main.milo's `eyesdeform_<gender>.anim` (frame = the description's eye
   shape, 0: male up/down 0.6/0.6, lower 0.1/0.3, pitch ±10°, yaw ±25°; female 0.6/0.4,
   0.1/0.3, pitch -20..8°, yaw ±20°). Checked against the lids in the venue captures: within
   0.03-0.3 in (expressions and the previous head's sliders account for the rest).

7. `CharIKScale` (main.milo `pelvis_height.ikscale`, on in the venue): the clips' pelvis height
   times bone_pelvis's local z after the description's deform over its z at the deform's
   frame 0 (`CaptureBefore`/`CaptureAfter` in SetDeformation). Off by default in rig.pose
   (`ikscale=True`; ownlen.py uses it); it only lifts or lowers the whole body.

In the venue the hands are put on the instrument by the rigging dirs' `CharIKHand`s
(`char/main/rigging/gen/guitar_rh, drum, keyboard, vocal.milo`: fret/pegs/strum targets,
stick tips, keys, the mic; the drummer's feet onto the pedals), with arm lengths from
`CharIKHand::MeasureLengths` after the deform. `BandIKEffector` (main.milo) is the closet's
(`not_venue.weight`).

A milo's own joints (Trans objects RB3's skeleton doesn't have, e.g. the `bone_hair_*` strands
of `--hair physics`) are carried rigidly by their parents at their stored local: the hair as
if it didn't simulate, as the rigid build has it.

Not simulated: IK (`CharIKHand`, `BandIKEffector`), `CharLookAt` on collars and
deltoids, eye darts and jitter, `CharBlendBone` (shoulderTwist1-5), `CharNeckTwist` (no
converted character weights any of those bones), hair physics, clip blending and
transitions, `CharIKScale` unless asked, the deform's other builds and heights.

Skinning: per mesh bone slot `S = offset @ bone_world` (glTFMilo writes offset = mesh world
@ inverse(bind world)); `p' = sum_k w_k [p, 1] @ S[slot_k]`, normals with the 3x3 part.

## Clip format notes

Big-endian (Xbox). CharClip rev 19: Object fields, f32 fps, i32 flags, i32 play flags,
f32 range, sym relative, i32 old ver, u8 do-not-compress, transitions (i32 bytes, i32 n, n x
(sym, i32 k, k x 2 f32)), beat events (i32 n, n x (sym, f32)), CharBonesSamples full and one,
zeros (i32 n, n x (sym, f32)), beat track (i32 n, n x (f32 value, f32 frame)), sym sync anim.
CharBonesSamples ver 16: i32 ver, i32 n, n x (sym channel, f32 weight), 7 i32 type starts
(10 for ver < 16), i32 compression, i32 samples, frames (i32 n, n x f32 = the fractional sample
of each frame), then the samples. **Each sample is padded to 16 bytes** and an uncompressed
vector is **4 f32** (the 360's 16-byte Vector3); the decomp's per-value loader shows neither.
Compression 1: quats 4 s16/32767, angles s16/1638.4 rad; 2: also vectors 3 s16 x 1300/32767;
3, 4: quats 4 s8/127. The decomp's `Matrix3::RotateAboutZ` has its sine's sign flipped against
`GetZAngle`; the game's data (rest angles vs clip values, verify.py check 2) agrees with
GetZAngle: rows (c, s, 0), (-s, c, 0), (0, 0, 1).

Clips covered: body sets for guitar (bass uses them), drum, keyboard, mic per gender (16
each) and the dircut sets; hand rigging (`anim/rigging/<inst>`: fret/strum/stick shapes);
visemes, expressions, Blink, Squint, Wide_eyed from `viseme_<gender>`. The lip-sync track
itself (CharLipSync, per song) isn't read; its visemes are what it blends. Eye poses: the
look at each corner and edge of the look-at's limits and straight, open and blinking
(half blinks at the pitch limits); every other pose looks straight ahead.

## Measures

Per triangle against the bind shape: edge ratios (flag > 1.8 or < 0.35), area ratio (> 3),
flip (posed normal against the bind normal carried by the triangle's own skin rotation), and
per corner the drift between the blended position and the dominant bone's alone (> 2 in),
and on the eyeballs a poke: each eyeball vertex the face's skin covers at the bind (behind
the nearest skin vertex within 0.6 in, along its normal) flagged when the pose puts it more
than 0.04 in in front of that skin (an eyeball coming out through the lids stretches no
triangle). Eyeballs: vertices led by `bone_X-eye`, or GH2's `eye-L/R` meshes.
Severity grows with how far past those limits; drift counts a quarter (a part weighted
half to two distant bones, like Grim Ripper's wings, swings smoothly without tearing). Regions = flagged triangles grouped by mesh
and the bones their corners follow; each with its worst clip and frame. Static: degenerate
triangles, NaN/far UVs, short or inverted normals, weights over 1, bad bone slots, influences
over 5% on bones more than 10 in away and over twice (+4 in) as far as the vertex's main
bone, vertex colours (all white means glTFMilo's AO flag
dropped them, or there were none), material flags, the converter report's trimmed
influences and folded bones, and the joint misfit: each bound joint's offset from its parent
in the bind vs in the game's rest (parent frames), i.e. how far the game pulls it.

## Pose files

`<out>/<prefab>/poses/<prefab>__<clip>__f<frame>.json`, one per pose (the game rest, the
worst poses, each top region's worst pose). JSON object:

```
format            "ghcheck-pose-1"
character, milo   prefab name and the milo it was measured on
gender            the deform and viseme set used
pose              {kind: rest|body|hand|face|eye|stale, clip: "<set>/<file>/<clip>", frame,
                   visemes: [[name, frame, weight]], eye_look: [pitch, yaw] (degrees asked;
                   the look-at clamps them), head_shape: own|male|female|skeleton,
                   deform_frame}
space             "milo: inches, Z up, character facing +Y; row vectors ..."
joints            {joint name: 16 floats}  every RB3 skeleton joint's WORLD matrix
parents           {joint name: parent or null}
meshes            {mesh name: {bones: [bone per slot],
                               skin: [16 floats per slot],   S = offset @ joint world
                               mesh_world: 16 floats,
                               flagged_triangles: [face index],
                               flag_bits: {face index: bits}}}
```

Matrices are Milo's row-vector 4x4 written row-major: rows are the x, y, z axes and the
position, so `p_world = [x, y, z, 1] @ M`. Skin a vertex of a mesh with its four
(slot, weight) pairs: `p = sum w * ([p_mesh, 1] @ skin[slot])` (normals: the 3x3). Flag bits:
1 stretch, 2 compress, 4 area, 8 flip, 16 drift, 32 poke. The `joints` are what the game would
have after the deform, head shape, clip, face servo, CharEyes and twist servos (no IK).
