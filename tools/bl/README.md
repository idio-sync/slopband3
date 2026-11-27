# Brütal Legend character imports

These tools extract the Windows Steam models, retarget them to the Band3 skeleton, and build character drop-ins. They reuse the Milo conversion, skeleton, physics, and verification tools under `tools/gh2`, `tools/ghcheck`, and `tools/ghvenue`.

Run the commands below from the repository root with Python 3.10 or later, NumPy, and Pillow. Roster builds and the Lita/Eddie shading steps also use `embreex` to bake ambient occlusion. The cloth simulation uses SciPy. The builders expect `out/thirdparty/gltfmilo/release/MiloGLTFUtils.exe` and the RB3 extract used by the shared Guitar Hero tools. The default Steam pack directory is `C:/Program Files (x86)/Steam/steamapps/common/BrutalLegend/Win/Packs`.

Set `BAND3_BL_PACKS` to use another Steam pack directory. Set `BAND3_BL_WORK` to put generated files and verification logs somewhere other than `out/brutal-legend-probe`.

## Build

```powershell
# The 13-character roster (Eddie Riggs and Lita included), with the names file and Band3 drop-in
python -B tools/bl/build_roster.py --jobs 3

# Rebuild selected characters in an existing roster
python -B tools/bl/build_roster.py kage ozzy

# Portraits (band3 running with http_allow_scripts on the main menu; see portraits.py)
python -B tools/bl/portraits.py take <user data game dir> --http <port>
python -B tools/bl/portraits.py convert <user data game dir>
```

Under the work directory, the ready-to-use `game` tree is `roster/dropin`. The roster's source GLBs are in `roster/source_glb` and its Band3 GLBs are in `roster/build`.

`build_eddie.py` and the Lita scripts (`lita_probe.py`, `build_dropin.py`, `shade_lita.py`) are the first probes, kept for their history: Eddie and Lita now build in the roster, which gives them its layer masks, materials, hair physics and portraits. `build_roster.py` still imports helpers from `lita_probe.py` and `build_dropin.py`.

## Verify

```powershell
python -B tools/bl/check_roster.py
python -B tools/bl/check_roster.py --physics
```

`venue_roster_check.py` drives a local Band3 test session. Its `--launch` option copies the saved profile from `venue_roster` in the work directory and uses the built roster. `venue_closeups_bl.py` analyzes the resulting native captures with the shared venue tool. It defaults to `native_view_replay.exe` in the work directory and accepts `--replay` to point to another build. The `roster_neutral.py`, `roster_stage_metrics.py`, and `roster_contact.py` scripts produce preview and measurement outputs from the capture reports.

The `audit_*.py` scripts inspect the Steam resources. The two `trial_*.py` scripts preserve the Mangus shoulder and winged-character seam experiments. Their inputs include the previous runs' generated files.
