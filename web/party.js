// What the party queue's pages share: asking band3 (POST /party/api, whose
// calls are src/Party/party_api.h's), drawing songs and who plays them, and
// the songs' search. Text from people and songs only ever goes in as text.
"use strict";

const $ = (id) => document.getElementById(id);
const PARTS = ["guitar", "bass", "drums", "keys", "vocals", "harm2", "harm3"];
const PART_NAMES = {guitar: "Guitar", bass: "Bass", drums: "Drums", keys: "Keys", vocals: "Vocals",
                    harm2: "Harmony 2", harm3: "Harmony 3"};
const TIERS = ["Warmup", "Apprentice", "Solid", "Moderate", "Challenging", "Nightmare", "Impossible"];
const DIFFICULTIES = ["easy", "medium", "hard", "expert"];
const capital = (text) => text ? text[0].toUpperCase() + text.slice(1) : "";
const singing = (part) => part === "vocals" || part.startsWith("harm");

function el(tag, className, text) {
  const e = document.createElement(tag);
  if (className) e.className = className;
  if (text !== undefined) e.textContent = text;
  return e;
}
function button(text, className, onclick) {
  const b = el("button", className, text);
  b.type = "button";
  b.onclick = onclick;
  return b;
}

// this phone's, kept if the browser lets it
const memory = {};
const kept = {
  get(key) {
    try { return localStorage.getItem("band3.party." + key) || memory[key] || ""; } catch (e) { return memory[key] || ""; }
  },
  set(key, value) {
    memory[key] = value;
    try { localStorage.setItem("band3.party." + key, value); } catch (e) {}
  },
};

function time(ms) {
  const s = Math.max(0, Math.round(ms / 1000));
  return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
}

let toastTimer = 0;
function toast(text) {
  let t = $("toast");
  if (!t) {
    t = el("div");
    t.id = "toast";
    t.setAttribute("role", "status");
  }
  // over an open sheet, which is above everything else
  (document.querySelector("dialog[open]") || document.body).append(t);
  t.textContent = text;
  t.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { t.remove(); }, 4500);
}

// ---- band3

let state = null;
let onState = () => {};
let onOffline = () => {};
let misses = 0;
let asked = 0, shown = 0;  // an answer that comes late doesn't undo a newer one

async function ask(what, args) {
  const mine = ++asked;
  let reply;
  try {
    const response = await fetch("/party/api", {
      method: "POST", headers: {"Content-Type": "application/json"},
      body: JSON.stringify({...args, do: what, me: kept.get("me"), host: kept.get("host")}),
    });
    if (response.status === 404) throw new Error("off");
    reply = await response.json();
  } catch (e) {
    misses++;
    onOffline(misses, e.message === "off");
    return {ok: false, error: "Can't reach the game. Check that you're on the same Wi-Fi."};
  }
  if (misses) onOffline(0, false);
  misses = 0;
  if (mine > shown && reply.state) {
    shown = mine;
    state = reply.state;
    onState();
  }
  return reply;
}
// for a button: says why when it couldn't
async function act(what, args, done) {
  const reply = await ask(what, args);
  if (!reply.ok) toast(reply.error || "Something went wrong. Try again.");
  else if (done) toast(done);
  // what it did in the game shows a moment later
  if (reply.ok) setTimeout(() => ask("state"), 700);
  return reply.ok ? reply : null;
}
function follow() {
  const again = async () => {
    if (!document.hidden) await ask("state");
    setTimeout(again, 2000);
  };
  document.addEventListener("visibilitychange", () => { if (!document.hidden) ask("state"); });
  again();
}

// ---- sheets

function sheet(build) {
  const d = el("dialog");
  const close = () => d.close();
  d.onclose = () => d.remove();
  d.onclick = (e) => { if (e.target === d) close(); };
  build(d, close);
  document.body.append(d);
  d.showModal();
  return d;
}
function confirmSheet(title, text, yes, go, danger) {
  sheet((d, close) => {
    d.append(el("h2", "", title), el("p", "muted", text));
    const actions = el("div", "actions");
    actions.append(button(yes, danger ? "danger" : "", () => { close(); go(); }), button("Cancel", "plain", close));
    d.append(actions);
  });
}

// ---- instruments

// the game's own icons: [column, row] in a 4 by 4 sheet
const ICON_SHEET = "/game_asset/milo_texture?milo=ui/track/gen/track_shared.milo_xbox&name=rb3_icons.bmp";
const ICONS = {bass: [0, 0], guitar: [1, 0], drums: [2, 0], keys: [3, 0], vocals: [0, 2], harm2: [2, 2], harm3: [2, 2]};
function loadIcons() {
  const sheet = new Image();
  sheet.onload = () => document.documentElement.style.setProperty("--icons", 'url("' + ICON_SHEET + '")');
  // the game can be too busy to read it
  sheet.onerror = () => setTimeout(loadIcons, 3000);
  sheet.src = ICON_SHEET;
}
loadIcons();
function icon(part) {
  const i = el("span", "ico");
  i.setAttribute("aria-hidden", "true");
  const [column, row] = ICONS[part];
  i.style.backgroundPosition = column * 100 / 3 + "% " + row * 100 / 3 + "%";
  return i;
}

// ---- songs

function art(shortname) {
  const box = el("div", "art");
  const img = el("img");
  img.alt = "";
  img.loading = "lazy";
  img.onerror = () => img.remove();
  img.src = "/album_art?shortname=" + encodeURIComponent(shortname);
  box.append(img);
  return box;
}
function info(title, sub) {
  const i = el("div", "info");
  i.append(el("div", "title", title), el("div", "sub", sub));
  return i;
}
function meters(tiers) {
  const m = el("div", "meters");
  PARTS.forEach((part, i) => {
    if (part.startsWith("harm")) return;
    // one it hasn't got keeps its place, so the instruments line up down the list
    if (tiers[i] < 0) {
      const none = el("span", "meter none");
      none.append(icon(part));
      m.append(none);
      return;
    }
    const one = el("span", "meter");
    one.title = PART_NAMES[part] + ": " + TIERS[tiers[i]];
    one.setAttribute("role", "img");
    one.setAttribute("aria-label", one.title);
    const dots = el("span", tiers[i] === 6 ? "dots devil" : "dots");
    for (let n = 1; n <= 5; n++) dots.append(el("i", tiers[i] >= n ? "on" : ""));
    one.append(icon(part), dots);
    m.append(one);
  });
  return m;
}
// a taken or free part; `tag` "span" for one that can't be pressed
function chip(part, name, className, onclick, difficulty) {
  const c = el(onclick ? "button" : "span", "chip part " + (className || ""));
  if (onclick) {
    c.type = "button";
    c.onclick = onclick;
  }
  c.append(icon(part), el("span", "", PART_NAMES[part] + (difficulty ? " · " + difficulty : "")), el("b", "", name));
  return c;
}

// easy to expert; `pick` gets the one pressed
function difficultyPicker(now, pick) {
  const row = el("div", "levels");
  const all = DIFFICULTIES.map((d) => {
    const b = button(capital(d), "chip", () => {
      for (const o of all) o.setAttribute("aria-pressed", o === b);
      pick(d);
    });
    b.setAttribute("aria-pressed", d === now);
    return b;
  });
  row.append(...all);
  return row;
}

// how long until each song in the queue, in ms: what's left of this one, then
// each song and the minute between them
const BETWEEN = 60000;
function waits() {
  let at = 0;
  if (state.game.in_song) at = Math.max(0, state.game.length_ms - Math.max(0, state.game.position_ms)) + BETWEEN;
  return state.queue.map((e) => {
    const wait = at;
    if (e.aside) return wait;
    at += (e.length_ms || 210000) + BETWEEN;
    return wait;
  });
}
function about(ms) {
  const minutes = Math.round(ms / 60000);
  if (minutes < 1) return "any moment";
  if (minutes < 60) return "about " + minutes + " min";
  return "about " + Math.floor(minutes / 60) + " h" + (minutes % 60 ? " " + (minutes % 60) + " min" : "");
}

let songs = [];
let songsVersion = 0;
async function loadSongs() {
  if (!state || !state.catalog || state.catalog === songsVersion) return false;
  const version = state.catalog;
  try {
    const reply = await (await fetch("/party/songs?v=" + version)).json();
    songsVersion = reply.version;
    songs = reply.songs.map(([id, title, artist, genre, year, length, tiers]) => ({
      id, title, artist, genre, year, length, tiers, find: plain(title + " " + artist),
    }));
    songs.sort((a, b) => sortKey(a.title).localeCompare(sortKey(b.title)));
    return true;
  } catch (e) {
    return false;
  }
}
function plain(text) {
  return text.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase().replace(/['’.,!?()"-]/g, " ").replace(/\s+/g, " ");
}
// 1980 for 1984; 0 for a song without a year
const decadeOf = (song) => song.year > 1900 ? song.year - song.year % 10 : 0;
const sortKey = (title) => title.replace(/^(the|a|an) /i, "");

// the search box, the filters and the songs, in `root`; `pick` gets the one
// pressed, or a surprise and what finds another
function songSearch(root, pick) {
  const search = el("input", "grow");
  search.type = "search";
  search.placeholder = "Song or artist";
  search.setAttribute("aria-label", "Search songs or artists");
  search.autocomplete = "off";
  const part = el("select");
  part.setAttribute("aria-label", "Instrument");
  part.append(new Option("Any part", ""));
  const hardest = el("select");
  hardest.setAttribute("aria-label", "Maximum difficulty");
  hardest.append(new Option("Any difficulty", ""));
  TIERS.forEach((name, i) => { if (i < 6) hardest.append(new Option("Up to " + name.toLowerCase(), i)); });
  const genre = el("select");
  genre.setAttribute("aria-label", "Genre");
  const decade = el("select");
  decade.setAttribute("aria-label", "Decade");
  const surprise = button("Surprise me", "plain", () => {
    const all = found();
    // not one that's been asked for, while there are others
    const asked = new Set([...state.queue, ...state.history].map((e) => e.song));
    if (state.current) asked.add(state.current.song);
    const fresh = all.filter((s) => !asked.has(s.id) && s !== surprised);
    const from = fresh.length ? fresh : all;
    if (!from.length) return toast(songs.length ? "No songs match. Try fewer filters." : "The songs are still loading.");
    surprised = from[Math.floor(Math.random() * from.length)];
    pick(surprised, surprise.onclick);
  });
  let surprised = null;
  const sort = el("select");
  sort.setAttribute("aria-label", "Sort by");
  sort.append(new Option("By title", "title"), new Option("By artist", "artist"), new Option("Newest first", "year"));
  const count = el("div", "muted");
  count.setAttribute("role", "status");
  const list = el("ul");
  const more = button("Show more", "plain", () => { limit += 100; draw(); });
  let limit = 60;

  const row = el("div", "row"), row2 = el("div", "row"), row3 = el("div", "row found");
  const row4 = el("div", "row");
  row.append(search, surprise);
  row2.append(part, hardest);
  row4.append(genre, decade);
  row3.append(count, sort);
  root.replaceChildren(row, row2, row4, row3, list, more);

  function found() {
    const words = plain(search.value).split(" ").filter(Boolean);
    const cap = hardest.value === "" ? 6 : Number(hardest.value);
    const at = PARTS.indexOf(part.value);
    return songs.filter((s) => words.every((w) => s.find.includes(w)) &&
                               (at < 0 || (s.tiers[at] >= 0 && s.tiers[at] <= cap)) &&
                               (!genre.value || s.genre === genre.value) &&
                               (!decade.value || decadeOf(s) === Number(decade.value)));
  }
  function draw() {
    hardest.disabled = !part.value;
    const all = found();
    if (sort.value === "artist") all.sort((a, b) => sortKey(a.artist).localeCompare(sortKey(b.artist)));
    if (sort.value === "year") all.sort((a, b) => b.year - a.year);
    const queued = new Set(state ? state.queue.map((e) => e.song) : []);
    const played = new Set(state ? state.history.map((e) => e.song) : []);
    count.textContent = !songs.length ? "Loading songs…" :
        all.length + (all.length === 1 ? " song" : " songs");
    list.replaceChildren(...all.slice(0, limit).map((s) => {
      const li = el("li");
      const b = button("", "song pick", () => pick(s));
      const i = info(s.title, s.artist);
      i.append(meters(s.tiers));
      b.append(art(s.id), i, el("div", "end", queued.has(s.id) ? "In the queue" : played.has(s.id) ? "Played" : time(s.length * 1000)));
      li.append(b);
      return li;
    }));
    more.hidden = all.length <= limit;
  }
  function parts() {
    const had = part.value;
    const there = state ? state.rules.parts.filter((p) => !p.startsWith("harm")) : [];
    part.replaceChildren(new Option("Any part", ""), ...there.map((p) => new Option("With " + p, p)));
    part.value = there.includes(had) ? had : "";
  }
  // the genres and decades there are songs of, keeping the ones chosen
  function kinds() {
    const fill = (select, any, options) => {
      const had = select.value;
      select.replaceChildren(new Option(any, ""), ...options.map(([text, value]) => new Option(text, value)));
      select.value = options.some(([, value]) => String(value) === had) ? had : "";
    };
    fill(genre, "Any genre", [...new Set(songs.map((s) => s.genre).filter(Boolean))].sort((a, b) => a.localeCompare(b)).map((g) => [g, g]));
    fill(decade, "Any decade", [...new Set(songs.map(decadeOf).filter(Boolean))].sort((a, b) => b - a).map((d) => [d + "s", d]));
  }
  let kindsOf = -1;
  let drawn = "";
  search.oninput = () => { limit = 60; draw(); };
  for (const s of [part, hardest, genre, decade, sort]) s.onchange = () => { limit = 60; draw(); };
  return {
    // when the songs, the rules or the queue have changed
    update() {
      const now = JSON.stringify([songsVersion, state.rules.parts, state.queue.map((e) => e.song), state.history.map((e) => e.song)]);
      if (now === drawn) return;
      drawn = now;
      parts();
      if (kindsOf !== songsVersion) kinds();
      kindsOf = songsVersion;
      draw();
    },
    search,
  };
}

// chips to choose what someone plays on `tiers`' song: an instrument, a vocal
// part, or one of each. `chosen` is a Set it keeps up to date.
function partPicker(tiers, chosen, there, changed) {
  const chips = el("div", "chips"), all = [];
  PARTS.forEach((part, i) => {
    if (tiers[i] < 0 || !there.includes(part)) return;
    const c = chip(part, TIERS[tiers[i]], "", () => {
      if (chosen.has(part)) chosen.delete(part);
      else {
        for (const other of [...chosen]) if (singing(other) === singing(part)) chosen.delete(other);
        chosen.add(part);
      }
      for (const [p, e] of all) e.setAttribute("aria-pressed", chosen.has(p));
      if (changed) changed();
    });
    c.setAttribute("aria-pressed", chosen.has(part));
    all.push([part, c]);
    chips.append(c);
  });
  return chips;
}
