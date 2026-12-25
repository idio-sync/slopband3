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
    return {ok: false, error: "Can't reach the game. Are you still on its Wi-Fi?"};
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
  if (!reply.ok) toast(reply.error || "That didn't work");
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

// drawn for these pages, 24 by 24; "hole" shows what's behind
const ICONS = {
  guitar: '<path d="M20.2 1.2l2.6 2.6-1.7 2.6-1 .2-6.6 6.6-2.4-2.4 6.6-6.6.2-1z"/><path d="M12.6 8.2c-1.5-.6-3.2-.2-4 .9-.7 1-.5 2.1-1.6 2.7-1.3.7-3 .7-4.3 2.1-2.2 2.3-1.7 5.3.4 7.1 2.2 1.9 5 2 7-.1 1.3-1.4 1.2-2.9 2-4.2.6-1 1.8-.8 2.7-1.6 1.1-1 1.5-2.5.8-3.9l-1.8 1.5-2.6-2.6z"/><circle class="hole" cx="9.7" cy="14.3" r="1.7"/><path class="hole" d="M5.4 16.2l1-1 2.4 2.4-1 1z"/>',
  bass: '<path d="M1.2 3.4L3.4 1.2l3.2 1.6.3 1.9 7.3 7.3-1.9 1.9L5 6.6l-1.9-.3z"/><path d="M6.2 1l1.5.2-.3 2-1.4-.3zM1 6.2l1.9-.2.3 1.4-2 .3z"/><path d="M9.6 10.4c-1.3 1.3-1.3 3 0 4 1 .8.6 1.9.7 3.2.2 2.7 2.3 5.2 5.7 5 4-.2 6.8-3.2 6.7-6.7-.1-3-2.2-5-4.8-5.2-1.3-.1-2.3.2-3.3-.8-1.2-1.2-2.6-1.2-3.9-.1l3.1 3.4-1.6 1.5z"/><path class="hole" d="M13.2 15.7l2.5-2.5 1.2 1.2-2.5 2.5zM16.4 18.9l2.5-2.5 1 1-2.5 2.5z"/>',
  drums: '<path d="M1 3.2l7.5-1.7.4 1.5L1.4 4.8zM22.6 4.8L15.1 3l.4-1.5L23 3.2z"/><path d="M4 4h1.5v6H4zM18.5 4H20v6h-1.5z"/><circle cx="12" cy="14.5" r="8.5"/><circle class="hole" cx="12" cy="14.5" r="6.3"/><circle cx="12" cy="14.5" r="4.9"/><circle class="hole" cx="12" cy="14.5" r="1.7"/>',
  keys: '<rect x="1.5" y="4" width="21" height="16" rx="1.5"/><path class="hole" d="M6.6 5.5h2.8v8.3H8.6V18.5H7.4V13.8H6.6zM14.6 5.5h2.8v8.3H16.6V18.5H15.4V13.8H14.6zM11.4 5.5h1.2v13H11.4z"/>',
  vocals: '<rect x="13.4" y="1.2" width="8" height="10.6" rx="4"/><path d="M12.6 9.6l4.6 3.4-10 9.4a1.9 1.9 0 0 1-2.8-2.4z"/><path class="hole" d="M12.2 8.8l1.2-1.2 7 5-1 1.4z"/>',
};
function icon(part) {
  const i = el("span", "ico " + (part.startsWith("harm") ? "vocals" : part));
  i.setAttribute("aria-hidden", "true");
  i.innerHTML = '<svg viewBox="0 0 24 24">' + (ICONS[part] || ICONS.vocals) + "</svg>";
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
const sortKey = (title) => title.replace(/^(the|a|an) /i, "");

// the search box, the filters and the songs, in `root`; `pick` gets the one pressed
function songSearch(root, pick) {
  const search = el("input", "grow");
  search.type = "search";
  search.placeholder = "Search songs or artists";
  search.setAttribute("aria-label", "Search songs or artists");
  search.autocomplete = "off";
  const part = el("select");
  part.setAttribute("aria-label", "With a part for");
  part.append(new Option("Any part", ""));
  const hardest = el("select");
  hardest.setAttribute("aria-label", "Difficulty at most");
  hardest.append(new Option("Any difficulty", ""));
  TIERS.forEach((name, i) => { if (i < 6) hardest.append(new Option("Up to " + name.toLowerCase(), i)); });
  const sort = el("select");
  sort.setAttribute("aria-label", "Order");
  sort.append(new Option("By title", "title"), new Option("By artist", "artist"), new Option("Newest first", "year"));
  const count = el("div", "muted");
  count.setAttribute("role", "status");
  const list = el("ul");
  const more = button("Show more", "plain", () => { limit += 100; draw(); });
  let limit = 60;

  const row = el("div", "row"), row2 = el("div", "row"), row3 = el("div", "row found");
  row.append(search);
  row2.append(part, hardest);
  row3.append(count, sort);
  root.replaceChildren(row, row2, row3, list, more);

  function draw() {
    const words = plain(search.value).split(" ").filter(Boolean);
    const cap = hardest.value === "" ? 6 : Number(hardest.value);
    const at = PARTS.indexOf(part.value);
    hardest.disabled = at < 0;
    const found = songs.filter((s) => words.every((w) => s.find.includes(w)) &&
                                      (at < 0 || (s.tiers[at] >= 0 && s.tiers[at] <= cap)));
    if (sort.value === "artist") found.sort((a, b) => sortKey(a.artist).localeCompare(sortKey(b.artist)));
    if (sort.value === "year") found.sort((a, b) => b.year - a.year);
    const queued = new Set(state ? state.queue.map((e) => e.song) : []);
    const played = new Set(state ? state.history.map((e) => e.song) : []);
    count.textContent = !songs.length ? "The game is still reading its songs" :
        found.length + (found.length === 1 ? " song" : " songs");
    list.replaceChildren(...found.slice(0, limit).map((s) => {
      const li = el("li");
      const b = button("", "song pick", () => pick(s));
      const i = info(s.title, s.artist);
      i.append(meters(s.tiers));
      b.append(art(s.id), i, el("div", "end", queued.has(s.id) ? "In the queue" : played.has(s.id) ? "Played" : time(s.length * 1000)));
      li.append(b);
      return li;
    }));
    more.hidden = found.length <= limit;
  }
  function parts() {
    const had = part.value;
    const there = state ? state.rules.parts.filter((p) => !p.startsWith("harm")) : [];
    part.replaceChildren(new Option("Any part", ""), ...there.map((p) => new Option("With " + p, p)));
    part.value = there.includes(had) ? had : "";
  }
  let drawn = "";
  search.oninput = () => { limit = 60; draw(); };
  for (const s of [part, hardest, sort]) s.onchange = () => { limit = 60; draw(); };
  return {
    // when the songs, the rules or the queue have changed
    update() {
      const now = JSON.stringify([songsVersion, state.rules.parts, state.queue.map((e) => e.song), state.history.map((e) => e.song)]);
      if (now === drawn) return;
      drawn = now;
      parts();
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
