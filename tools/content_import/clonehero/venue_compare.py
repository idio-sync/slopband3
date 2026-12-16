"""Compare generated venues with the disc songs' (developer tool).

usage: python tools/content_import/clonehero/venue_compare.py <songs folder> [--json FILE]

Converts each Clone Hero / YARG song under the folder (a subfolder holding song.ini and
notes.mid or notes.chart; the songs are only read) through the importer's own chart path
(`prepare_chart`, so with the generated venue), turns each VENUE track into the keys the game
makes of it (`venue_keys`, after config/gen/midi_parsers.dtb), measures those with
venue_measure.py's code, and prints the measurements beside venue_stats.json's, with the
design's thresholds:

- per tempo band, the median shot length and each shot group's share within 25% of the disc's
  (front and all count together);
- each lighting preset family's share of a section type's beats within 10 points;
- strobe, blackout and harsh post-proc (photo_negative, photocopy) rates at or below the disc's.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "content_import.clonehero"

from . import find_chart, prepare_chart  # noqa: E402
from . import ini as ini_mod  # noqa: E402
from . import midi as M  # noqa: E402
from . import venue_gen as G  # noqa: E402
from . import venue_names as V  # noqa: E402
from .venue_measure import FPS, Song, Stats  # noqa: E402

SPOT_PROPS = {37: "spot_bass", 38: "spot_drums", 39: "spot_guitar", 40: "spot_vocal"}
POST_PROCS = frozenset(V.POSTPROC_NOTES.values()) | {
    "bloom.pp", "bright.pp", "clean_trails.pp", "desat_blue.pp", "desat_posterize_trails.pp",
    "film_b+w.pp", "film_contrast.pp", "film_contrast_blue.pp", "film_contrast_green.pp",
    "film_contrast_red.pp", "flicker_trails.pp", "horror_movie_special.pp", "posterize.pp",
    "ProFilm_psychedelic_blue_red.pp", "shitty_tv.pp", "space_woosh.pp", "video.pp"}


def venue_keys(data: bytes) -> dict[str, list[tuple[float, str]]]:
    """A converted song's VENUE (and EVENTS crowd texts) as BandDirector keys {property:
    [(frame, value)]}, the way midi_parsers.dtb's parsers make them for a version-30 song
    (Rock Band 3 Deluxe's *_rbn3 parsers; see venue_gen's docstring). Shots are keyed as
    shot_bg: the lineup with no keys, which is all the generator writes for."""
    md = M.parse(data)
    tpq = md.tpq
    tempo = M.TempoMap.from_track(tpq, md.tracks[0])

    def frame(beat: float) -> float:
        return tempo.ms(beat * tpq) / 1000.0 * FPS

    out: dict[str, list[tuple[float, str]]] = {}

    def key(prop: str, beat: float, value: str) -> None:
        out.setdefault(prop, []).append((frame(beat), value))

    venue = md.track("VENUE")
    if venue is not None:
        for tick, x in venue.texts():
            t = tick / tpq
            p = x.strip().strip("[]").strip()
            if "coop_" in p or "directed_" in p:      # world_camera_parser_rbn3
                key("shot_bg", t, p)
            elif p in POST_PROCS:                     # world_postproc_parser_rbn3
                key("postproc", t, p)
            elif p in ("next", "prev", "first"):      # world_lighting_pst_keyframes_rbn3
                key("lightpreset_keyframe", t, p)
            elif p.startswith("lighting"):            # world_lighting_parser_rbn3
                preset = p[len("lighting"):].strip().strip("()").split()
                if preset:
                    key("lightpreset", max(5.0, t), preset[0])
            elif p in ("bonusfx", "bonusfx_optional"):
                key("world_event", t, "bonusfx")
            if "FogOn" in x:
                key("stagekit_fog", t, "on")
            elif "FogOff" in x:
                key("stagekit_fog", t, "off")
        for n in venue.notes:
            if n.pitch in SPOT_PROPS:
                key(SPOT_PROPS[n.pitch], n.start / tpq, "on")
                key(SPOT_PROPS[n.pitch], n.end / tpq, "off")
        for k in out:
            out[k].sort(key=lambda kv: kv[0])
    events = md.track("EVENTS")
    if events is not None:
        for t, x in events.texts():
            v = x.strip().strip("[]").strip()
            if v in V.CROWD_EVENTS:
                key("crowd", t / tpq, v)
    return out


def measure_folder(root: Path, log=print) -> tuple[dict, list[dict]]:
    stats = Stats()
    songs = []
    for d in sorted(p for p in root.iterdir() if p.is_dir()):
        names = [p.name for p in d.iterdir() if p.is_file()]
        chart = find_chart(names)
        ini = next((n for n in names if n.lower() == "song.ini"), None)
        if chart is None or ini is None:
            continue
        try:
            meta = ini_mod.read_song_ini((d / ini).read_bytes())
            prepared = prepare_chart(chart, (d / chart).read_bytes(), meta)
        except ValueError as exc:
            log(f"skip {d.name}: {exc}")
            continue
        song = Song(prepared.midi)
        stats.add(song, venue_keys(prepared.midi))
        songs.append({"folder": d.name, "shortname": prepared.shortname,
                      "bpm": round(prepared.average_bpm), "notes": [n for n in prepared.notes
                                                                   if n.startswith(("VENUE", "moods", "crowd"))]})
    return stats.table(), songs


# --- the side-by-side report -------------------------------------------------------------

GROUPS = ("b", "d", "g", "v", "duo", "all+front", "directed")


def _groups(shares: dict) -> dict:
    out = {g: shares.get(g, 0.0) for g in ("b", "d", "g", "v", "duo", "directed")}
    out["all+front"] = shares.get("all", 0.0) + shares.get("front", 0.0)
    return out


def _families(shares: dict) -> dict:
    out: dict[str, float] = {}
    for p, v in shares.items():
        fam = G.PRESET_FAMILY.get(p, "other")
        out[fam] = out.get(fam, 0.0) + v
    return out


def compare(gen: dict, disc: dict) -> tuple[list[str], list[str]]:
    lines: list[str] = []
    fails: list[str] = []

    def ok(cond: bool, what: str) -> str:
        if not cond:
            fails.append(what)
        return "ok" if cond else "FAIL"

    lines.append(f"songs: generated {gen['songs']} ({gen['minutes']} min), disc {disc['songs']} ({disc['minutes']} min)")
    lines.append("")
    lines.append("Shot length (beats, median) by tempo band  [within 25%]")
    lines.append(f"  {'band':6} {'gen':>6} {'n':>5} {'disc':>6} {'n':>5}  ratio")
    for band in ("slow", "mid", "fast", "vfast"):
        g = gen["camera"]["shot_beats_by_tempo"].get(band, {"n": 0})
        d = disc["camera"]["shot_beats_by_tempo"][band]
        if not g.get("n"):
            lines.append(f"  {band:6} {'-':>6} {0:5} {d['median']:6.2f} {d['n']:5}  (no songs)")
            continue
        r = g["median"] / d["median"]
        lines.append(f"  {band:6} {g['median']:6.2f} {g['n']:5} {d['median']:6.2f} {d['n']:5}  {r:5.2f} "
                     f"{ok(abs(r - 1) <= 0.25, f'shot length {band}')}")
    lines.append("")
    lines.append("Shot group shares by tempo band (gen / disc)  [within 25% of the disc share]")
    lines.append("  " + f"{'band':6} " + " ".join(f"{g:>15}" for g in GROUPS))
    for band in ("slow", "mid", "fast", "vfast"):
        gs = gen["camera"]["group_share_by_tempo"].get(band)
        if not gs:
            continue
        g = _groups(gs)
        d = _groups(disc["camera"]["group_share_by_tempo"][band])
        cells = []
        for k in GROUPS:
            good = d[k] > 0 and abs(g[k] / d[k] - 1) <= 0.25
            cells.append(f"{g[k]:.3f}/{d[k]:.3f}{'' if good else '!'}".rjust(15))
            ok(good, f"group {k} {band}")
        lines.append(f"  {band:6} " + " ".join(cells))
    lines.append("  ('!' fails the threshold)")
    n_shots = {b: v.get("n", 0) for b, v in gen["camera"]["shot_beats_by_tempo"].items()}
    lines.append(f"  coop shots measured per band: {n_shots}")
    silent = gen["camera"]["single_part_shot_on_silent_part"].get("inactive", 0.0)
    lines.append(f"  single-part shots on a silent part: gen {silent:.4f}, disc "
                 f"{disc['camera']['single_part_shot_on_silent_part'].get('inactive', 0):.4f}  "
                 f"{ok(silent == 0, 'silent focus')}")
    lines.append(f"  directed per minute: gen {gen['camera']['directed']['per_minute']}, disc "
                 f"{disc['camera']['directed']['per_minute']}")
    lines.append("")
    lines.append("Lighting preset family share of section beats (gen / disc)  [within 10 points]")
    fams = list(G.PRESET_FAMILIES)
    lines.append("  " + f"{'section':10} {'n':>4} " + " ".join(f"{f[:12]:>13}" for f in fams))
    for kind in V.SECTION_TYPES:
        gs = gen["lighting"]["preset_beat_share_by_section"].get(kind)
        ds = disc["lighting"]["preset_beat_share_by_section"].get(kind)
        if not gs or not ds:
            continue
        g, d = _families(gs), _families(ds)
        n = gen["sections"].get(kind, {}).get("count", 0)
        cells = []
        for f in fams:
            good = abs(g.get(f, 0) - d.get(f, 0)) <= 0.10
            ok(good, f"preset family {f} in {kind} (n={n})")
            cells.append(f"{g.get(f, 0):.2f}/{d.get(f, 0):.2f}{'' if good else '!'}".rjust(13))
        lines.append(f"  {kind:10} {n:4} " + " ".join(cells))
    lines.append("")
    lines.append("Strobe, blackout and harsh effects per minute  [at or below the disc]")
    gsb, dsb = gen["lighting"]["strobe_and_blackout"], disc["lighting"]["strobe_and_blackout"]
    for p in V.STROBE_PRESETS + V.BLACKOUT_PRESETS:
        g, d = gsb.get(p, {}).get("per_minute", 0.0), dsb[p]["per_minute"]
        bad = [k for k in gsb.get(p, {}).get("by_section", {}) if k not in dsb[p]["by_section"]]
        lines.append(f"  {p:16} gen {g:6.3f}  disc {d:6.3f}  {ok(g <= d and not bad, f'{p} rate')}"
                     + (f"  in sections disc never used: {bad}" if bad else ""))
    for p in V.HARSH_POSTPROCS:
        g, d = gen["postproc"]["harsh"][p]["per_minute"], disc["postproc"]["harsh"][p]["per_minute"]
        lines.append(f"  {p:16} gen {g:6.3f}  disc {d:6.3f}  {ok(g <= d, f'{p} rate')}")
    lines.append("")
    lines.append("Other measurements (gen / disc, not thresholds)")
    gl, dl = gen["lighting"], disc["lighting"]
    lines.append(f"  lighting changes per minute: {gl['changes_per_minute']} / {dl['changes_per_minute']}")
    gy, dy = gl["section_start_has_change"], dl["section_start_has_change"]
    lines.append(f"  section starts with a preset change: {gy.get('yes', 0) / max(1, sum(gy.values())):.2f} / "
                 f"{dy.get('yes', 0) / max(1, sum(dy.values())):.2f}")
    lines.append(f"  first preset beat (median): {gl['first_change_beat'].get('median')} / {dl['first_change_beat']['median']}"
                 f"  min {gl['first_change_beat'].get('min')}")
    gp, dp = gen["postproc"], disc["postproc"]
    lines.append(f"  post-proc changes per minute (song median): {gp['changes_per_minute'].get('median')} / "
                 f"{dp['changes_per_minute']['median']}; cut share {gp['cut_share']} / {dp['cut_share']}")
    for kind in ("verse", "chorus"):
        lines.append(f"  ProFilm_a share of {kind} beats: "
                     f"{gp['beat_share_by_section'].get(kind, {}).get('ProFilm_a.pp', 0):.2f} / "
                     f"{dp['beat_share_by_section'].get(kind, {}).get('ProFilm_a.pp', 0):.2f}")
    lines.append(f"  bonusfx per minute: {gen['bonusfx']['per_minute']} / {disc['bonusfx']['per_minute']}; songs with "
                 f"{gen['bonusfx']['songs_with']}/{gen['songs']} / {disc['bonusfx']['songs_with']}/{disc['songs']}")
    lines.append(f"  fog per minute: {gen['fog']['per_minute']} / {disc['fog']['per_minute']}; songs with "
                 f"{gen['fog']['songs_with']}/{gen['songs']} / {disc['fog']['songs_with']}/{disc['songs']}")
    for part in ("bass", "drums", "guitar", "vocals"):
        g = gen["spotlights"].get(part, {}).get("per_minute", 0.0)
        lines.append(f"  {part} spotlights per minute: {g} / {disc['spotlights'][part]['per_minute']}")
    for part in ("bass", "drums", "guitar", "vocals"):
        g = gen["performers"]["per_song"].get(part, {}).get("median")
        lines.append(f"  {part} performer events per song (median): {g} / "
                     f"{disc['performers']['per_song'][part]['median']}")
    return lines, fails


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("folder", type=Path, help="a folder of Clone Hero / YARG song folders (only read)")
    ap.add_argument("--stats", type=Path, default=G.STATS_PATH, help="the disc table (venue_stats.json)")
    ap.add_argument("--json", type=Path, help="write the generated venues' table here too")
    args = ap.parse_args(argv)
    disc = json.loads(args.stats.read_text(encoding="utf-8"))
    gen, songs = measure_folder(args.folder, log=lambda s: print(s, file=sys.stderr))
    if args.json:
        args.json.write_text(json.dumps({"table": gen, "songs": songs}, indent=1), encoding="utf-8")
    lines, fails = compare(gen, disc)
    print("\n".join(lines))
    print()
    print(f"{len(fails)} threshold(s) not met" + (": " + "; ".join(fails) if fails else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
