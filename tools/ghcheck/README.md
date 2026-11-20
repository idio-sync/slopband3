# ghcheck: offline deformation check for the converted Guitar Hero characters

Plays Rock Band 3's own animation clips on each converted character milo (the glTFMilo
output in `gh2-work`/`gh3-work`'s drop-ins) the way the game poses and skins it, and reports
where the mesh deforms badly. No game launch. Nothing of the game, glTFMilo or the GH discs
is in this folder; it reads them from `Desktop\rb-imports`.

```
python -I tools/ghcheck/verify.py --png <out.png>       # reader/rig checks, stick figures
python -I tools/ghcheck/check.py [prefab|suffix ...]    # all 42 by default, ~1 min each
python -I tools/ghcheck/check.py x --milo <file.milo_xbox> --gender female --out <dir>
python -I tools/ghcheck/check.py --static-only           # redo only the static checks
python -I tools/ghcheck/report.py                       # report.md + contact_sheet.png
python -I tools/ghcheck/rb3clip.py <clipset.milo_xbox> [--clip NAME --dump]
```

Output (default `C:\Users\Virtual\Desktop\rb-imports\ghcheck`): `<prefab>/result.json`,
`<prefab>/worstpose_N.png` (face, hands, shoulders in the worst poses; plain | flagged red),
`<prefab>/region_N_<part>.png` (the top four regions and the worst face, hands and shoulders
region, each in its worst pose from two sides, and at the bind and the game's rest), `<prefab>/poses/*.json` (below), `report.md`, `contact_sheet.png`.

## Files

| file | does |
|---|---|
| `rb3clip.py` | CharClip / CharBonesSamples reader and sampler; the channel → bone-local rules |
| `rig.py` | RB3's skeleton posed as the game does: gender deform, clip, viseme Base, twist servos |
| `character.py` | a converted milo as arrays; the game's linear blend skinning |
| `poses.py` | which clips and frames are played |
| `metrics.py` | per-triangle stretch/compress/area/flip, per-vertex drift; flags and severity |
| `static.py` | static checks on the milo and the converter's glb/report; joint misfit |
| `render.py` | numpy software renderer for the close-ups |
| `posefile.py` | pose files |
| `check.py`, `report.py` | the run and the ranked report |
| `verify.py` | the reader's and rig's checks against the game's own data |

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
4. `CharFaceServo` every frame: identity + weighted relative visemes, rotated by the viseme
   set's `Base` clip (`viseme_<gender>.milo_xbox`). So the face joints sit at Base's offsets,
   not skeleton.milo's (a female's 1-1.8 in off; the male Base matches within 0.6 in).
5. `CharUpperTwist` (main.milo `upperTwist_L/R.ik`): upperTwist1/2 get 1/3, 2/3 of the upper
   arm's twist about its own axis (they hang off the clavicle, not the upper arm).
   `CharForeTwist` (`foreTwist_L/R.ik`, offset/bias read from main.milo): foreTwist1 is put
   on the forearm's frame with 1/3 of the hand's twist, foreTwist2 2/3, placed along the
   forearm (they hang off the upper arm, so without this servo they don't bend at the elbow).

Not simulated: IK (`BandIKEffector`: hands onto mic/neck, feet), `CharLookAt` on collars,
deltoids and eyes (the check turns the eyes +-25° yaw / +-15° pitch instead), `CharEyes`' lid
tracking, `CharBlendBone` (shoulderTwist1-5), `CharNeckTwist` (no converted character
weights any of those bones), hair physics, clip blending and transitions, `CharIKScale`, the
deform's other builds and heights.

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
itself (CharLipSync, per song) isn't read; its visemes are what it blends.

## Measures

Per triangle against the bind shape: edge ratios (flag > 1.8 or < 0.35), area ratio (> 3),
flip (posed normal against the bind normal carried by the triangle's own skin rotation), and
per corner the drift between the blended position and the dominant bone's alone (> 2 in).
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
pose              {kind: rest|body|hand|face|eye, clip: "<set>/<file>/<clip>", frame,
                   visemes: [[name, frame, weight]], eye_turn: [yaw, pitch] | null,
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
1 stretch, 2 compress, 4 area, 8 flip, 16 drift. The `joints` are what the game would have
after the deform, clip, face servo and twist servos (no IK or look-at).
