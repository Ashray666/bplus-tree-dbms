// The page: what the visitor asks the engine, and where the scroll is. The disk itself is in world.js.
import { startEngine } from "./engine.js";

const $ = (id) => document.getElementById(id), make = (tag, text, cls) => { const e = document.createElement(tag); if (text != null) e.textContent = text; if (cls) e.className = cls; return e; };
const clamp = (v, a = 0, b = 1) => Math.min(b, Math.max(a, v)), calm = matchMedia("(prefers-reduced-motion: reduce)"), touch = matchMedia("(pointer: coarse)"), number = (n) => n.toLocaleString("en-US"), MEMORY = 64;
const [bytes, names] = await Promise.all([fetch("engine.wasm").then((r) => r.arrayBuffer()), fetch("characters.txt").then((r) => r.text())]);
const db = await startEngine(bytes, names); let world = null, tree = db.layout(), hot = []; $("total").textContent = number(db.entries);
const leaves = () => tree.children.flatMap((b) => b.children), count = (n, what) => `${number(n)} ${what}${n === 1 ? "" : "s"}`;

/* ---------- Asking for a character ---------- */
let asked = { char: "₹", pages: [] };
const PARTS = ["the root", "a branch", "the leaf"];
function ask(text, quiet, typing) {
  const char = [...new Intl.Segmenter().segment(text)].at(-1)?.segment; if (!char) return; const code = char.codePointAt(0), first = String.fromCodePoint(code), r = db.find(code); hot = r.hot;
  asked = { char: first, code, pages: r.pages.map(([id]) => id), name: r.result }; if (!typing) $("glyph").value = char; $("name").textContent = r.result ? sentence(r.result) : `There’s no record ${number(code)}`;
  const disk = r.pages.map(([, d], i) => (d ? PARTS[i] : null)).filter(Boolean), kept = r.pages.map(([, d], i) => (d ? null : PARTS[i])).filter(Boolean), join = (l) => (l.length > 1 ? `${l.slice(0, -1).join(", ")} and ${l.at(-1)}` : l[0]);
  $("cost").textContent = !kept.length ? "Three pages, all read from the disk." : !disk.length ? "Three pages, all still in memory." : `Three pages. ${join(kept)[0].toUpperCase()}${join(kept).slice(1)} ${kept.length > 1 ? "were" : "was"} in memory, and ${join(disk)} came from the disk.`;
  tellTheWay(); if (!world) return; world.setHot(hot, MEMORY); if (!quiet) world.visit(asked.pages, first);
}
const sentence = (name) => name[0] + name.slice(1).toLowerCase().replace(/\b(greek|latin|cyrillic|devanagari|arabic|hebrew|indian|armenian|georgian|thai|roman|euro|bengali|tamil)\b/g, (w) => w[0].toUpperCase() + w.slice(1));
// Android's keyboards are composing all the time, even for one letter, so there it's looked up without waiting for the end
$("glyph").addEventListener("input", (e) => { if ((!e.isComposing || touch.matches) && $("glyph").value.trim()) ask($("glyph").value.trim(), false, e.isComposing); }); $("glyph").addEventListener("focus", () => $("glyph").select()); $("glyph").addEventListener("blur", () => { $("glyph").value = asked.char; });
$("ask").addEventListener("submit", (e) => { e.preventDefault(); ask($("glyph").value.trim() || asked.char); putAway("glyph"); });
document.querySelector(".picks").addEventListener("click", (e) => { const b = e.target.closest("button"); if (b) ask(b.textContent); });

/** On a phone the keyboard covers the disk, so it closes when it has done its work */
function putAway(id) { if (touch.matches) $(id).blur(); }

/* ---------- The way down, in numbers ---------- */
function tellTheWay() {
  const branch = tree.children.find((b) => b.id === asked.pages[1]), leaf = branch?.children.find((l) => l.id === asked.pages[2]); if (!leaf) return; const n = number(asked.code), [a, b, c] = $("steps").children;
  const fill = (li, title, text) => li.replaceChildren(make("b", title), text), i = tree.children.indexOf(branch), above = tree.keys[i], below = tree.keys[i - 1];
  fill(a, `Page ${tree.id}, the root`, `${asked.char} is number ${n}. That’s ${below == null ? `less than ${number(above)}` : above == null ? `at least ${number(below)}` : `between ${number(below)} and ${number(above)}`}, so it says page ${branch.id}.`);
  const at = branch.children.indexOf(leaf); fill(b, `Page ${branch.id}, a branch`, `It knows ${branch.children.length} pages, and where each one begins. Number ${n} has to be in the ${ordinal(at + 1)}, which is page ${leaf.id}.`);
  fill(c, `Page ${leaf.id}, a leaf`, asked.name ? `It holds ${count(leaf.count, "record")}, in order. One of them is number ${n}, ${sentence(asked.name)}.` : `It holds ${count(leaf.count, "record")}, in order. Number ${n} isn’t one of them.`);
}
const ordinal = (n) => `${n}${n % 100 > 10 && n % 100 < 14 ? "th" : ["th", "st", "nd", "rd"][n % 10] ?? "th"}`;

/* ---------- A page that fills up. These are real records, in the part of Unicode that belongs to nobody ---------- */
const OWN = 0xe000, MOST = 26; let added = 0, splitting = 0; const pagesAtFirst = Math.max(...leaves().map((l) => l.id)) + 1;
function fillPage(want) {
  while (added < want) { db.save(OWN + 1 + added, "A record of your own"); added++; } while (added > want) { added--; db.drop(OWN + 1 + added); }
  tree = db.layout(); const r = db.find(OWN + 1); hot = r.hot; const all = leaves(), here = all.findIndex((l) => l.id === r.pages.at(-1)[0]);
  // The page that was split, and the one that it was split into
  const shown = all.slice(Math.max(0, here - 1), here + 2).filter((l) => l.id === all[here].id || (added && l.fill < 98)); splitting = all[here].id;
  $("fills").replaceChildren(...shown.map((l) => { const li = make("li"), bar = make("i"); li.append(make("span", `Page ${l.id}${l.id >= pagesAtFirst ? ", new" : ""}`), bar); bar.style.setProperty("--f", `${l.fill}%`); return li; }));
  world?.setTree(tree); world?.setHot(hot, MEMORY);
}

/* ---------- Lots of people asking at once ---------- */
let reads = 0, fromMemory = 0, last = 0; const popular = [[32, 60], [97, 40], [2309, 90], [8352, 60], [128512, 80], [1040, 64], [12353, 90], [945, 30], [1575, 60], [9728, 200]];
let wrote = 0;
function crowd(times, now = performance.now()) {
  let r, sample; for (let i = 0; i < times; i++) { const [from, many] = popular[Math.floor(Math.random() ** 2 * popular.length)], anywhere = Math.random() < 0.3; const all = leaves(), code = from + Math.floor(Math.random() * many); if (!/[\p{M}\p{C}\p{Z}]/u.test(String.fromCodePoint(code))) sample = String.fromCodePoint(code); r = db.find(anywhere ? all[Math.floor(Math.random() * all.length)].first ?? 65 : code); reads += r.pages.length; fromMemory += r.pages.filter(([, disk]) => !disk).length; }
  hot = r.hot; world?.setHot(hot, MEMORY); if (now - wrote > 300) { wrote = now; if (sample) world?.write(sample); } $("hits").textContent = `${number(Math.round(reads / 3))} look-ups so far. ${Math.round((fromMemory / reads) * 100)}% of the pages they needed were already in memory.`;
}

/* ---------- The plug ---------- */
let pulls = 0, words = "", out = false; const wait = (ms) => new Promise((r) => setTimeout(r, ms)), say = (...parts) => $("story").replaceChildren(...parts);
$("note").addEventListener("submit", (e) => { e.preventDefault(); const text = $("words").value.trim(); if (!text || out) return; const r = db.save(OWN, text); words = text; tree = db.layout(); world?.setTree(tree); world?.setLog(r.log); hot = r.hot; world?.setHot(hot, MEMORY); world?.visit(db.find(OWN).pages.map(([id]) => id), "✎"); say("Saved. Now pull the plug."); putAway("words"); });
$("pull").addEventListener("click", async () => {
  if (out) return; out = true; $("pull").disabled = true; $("pull").lastElementChild.textContent = "The power is out"; world?.dim(); document.body.classList.add("dark"); say();
  const start = 0xe200 + pulls * 160, r = db.pullThePlug(start, 40 + Math.floor(Math.random() * 260), Math.floor(Math.random() * 2 ** 31)); pulls++; const t = r.result; world?.setPower(false, !t?.unfinishedKept); const kept = words && db.find(OWN).result; world?.setLog(r.log); await wait(calm.matches ? 900 : 2900);
  world?.setPower(true); tree = db.layout(); world?.setTree(tree); world?.setHot(r.hot, MEMORY); document.body.classList.remove("dark"); await wait(400);
  if (!t?.good) say("Something is missing. That’s a bug, and I’d like to hear about it.");
  else say(make("b", kept ? `“${kept}” is still here` : `All ${number(t.confirmed)} finished records are still here`), `It was saving its ${ordinal(t.confirmed + 1)} record when the power went. ${t.unfinishedKept ? "That one had just made it into the log, so it’s there too" : "That one was never finished, so it never happened"}.${kept ? ` The ${number(t.confirmed)} before it are there.` : ""} Memory is empty, so the steel is bare.`);
  $("pull").disabled = false; $("pull").lastElementChild.textContent = "Pull the plug"; out = false; world?.roam(0.05); setTimeout(() => world?.setLog(0), 2600);
});

$("copy").onclick = async () => { try { await navigator.clipboard.writeText($("cmds").textContent); $("copy").textContent = "Copied"; } catch { getSelection().selectAllChildren($("cmds")); $("copy").textContent = touch.matches ? "Selected, now copy it" : "Selected, press Ctrl+C"; } setTimeout(() => { $("copy").textContent = "Copy commands"; }, 2000); };

/* ---------- Where the scroll is in the story ---------- */
let stops = [], story = null;
function measure() {
  const vh = innerHeight, top = (id) => $(id).getBoundingClientRect().top + scrollY, end = (id) => top(id) + $(id).offsetHeight - vh, C = ["way", "split", "memory", "plug"]; stops = [[0, 0], [Math.max(1, top("way") - vh * 0.75), 0]];
  C.forEach((id, i) => stops.push([top(id) - vh * 0.05, i + 1], [end(id) + vh * 0.1, i + 1])); stops.push([top("proof") - vh * 0.05, 5], [Math.max(top("proof"), top("get") - vh * 0.85), 5], [top("get") - vh * 0.05, 6]);
  // On a phone the words need more of the screen, so the disk goes below them, or beside them
  const upright = innerWidth / innerHeight < 0.9, flat = !upright && innerHeight <= 500, below = (box, words) => Math.max(...[...box.querySelectorAll(words)].map((e) => e.getBoundingClientRect().bottom)) - box.getBoundingClientRect().top + 14, stage = (id) => $(id).firstElementChild;
  world?.makeRoom(upright || flat ? [below($("open"), ".text,#cost"), below(stage("way"), "#steps"), below(stage("split"), "#fills"), flat ? 0 : below(stage("memory"), ".ends"), below(stage("plug"), ".text,#pull,#story"), 0, 0] : null, flat ? [0, 0, 0, 0.24, 0, 0, 0.1] : null);
}
function where() { const y = scrollY; let i = 0; while (i < stops.length - 2 && y > stops[i + 1][0]) i++; const [a, s] = stops[i], [b, t] = stops[i + 1]; return s + (t - s) * clamp((y - a) / Math.max(1, b - a)); }
const along = (id, from = 0.04, to = 0.96) => { const e = $(id), r = -e.getBoundingClientRect().top / Math.max(1, e.offsetHeight - innerHeight); return clamp((r - from) / (to - from)); };

/** The words of a chapter wait until the disk is out of their way */
const chapters = [...document.querySelectorAll(".long")]; function reveal() { for (const c of chapters) c.firstElementChild.style.opacity = clamp(1.25 - c.getBoundingClientRect().top / (innerHeight * 0.24)); }

/** What the disk should be doing in each chapter */
let act = "", step = -1;
function direct(now) {
  const s = Math.round(story), name = out ? "out" : ["open", "way", "split", "memory", "plug", "proof", "get"][s], changed = name !== act;
  if (changed) { if (act === "split" && s !== 2) fillPage(0); act = name; step = -1; if (name === "open") { if (now > 1500) world?.visit(asked.pages, asked.char); } else if (name === "memory" || name === "plug" || name === "proof" || name === "get") world?.roam(name === "memory" ? 0.09 : 0.05); }
  if (name === "way") { const to = Math.min(2, Math.floor(along("way") * 3)); if (to !== step) { step = to; [...$("steps").children].forEach((li, i) => li.classList.toggle("now", i === to)); world?.write(asked.char); world?.stand(asked.pages, to); } }
  if (name === "split") { const a = along("split", 0.12, 0.9), to = a <= 0 ? 0 : a < 0.35 ? 1 : 1 + Math.round(((a - 0.35) / 0.65) * (MOST - 1)); if (to !== step) { step = to; if (to !== added || changed) fillPage(to); world?.write(added ? `+${added}` : ""); world?.stand([tree.id, tree.children.find((b) => b.children.some((l) => l.id === splitting)).id, splitting], 2, true); } }
  if ((name === "memory" || name === "proof" || name === "get") && now - last > 90) { last = now; crowd(calm.matches || name !== "memory" ? 1 : 3); }
}

fillPage(0); ask("₹", true); $("hits").textContent = "Look-ups are about to start."; measure(); addEventListener("resize", measure); const sizes = new ResizeObserver(measure); for (const e of [document.body, $("cost"), $("steps"), $("fills"), $("story")]) sizes.observe(e); document.fonts?.ready.then(measure);

try {
  const canvas = $("disk"), test = document.createElement("canvas").getContext("webgl2"); if (!test) throw new Error("no WebGL"); test.getExtension("WEBGL_lose_context")?.loseContext();
  const { createWorld } = await import("./world.js"); world = await createWorld(canvas); world.setTree(tree); world.setHot(hot, MEMORY); await document.fonts?.load("500 100px Archivo").catch(() => {});
  let quality = 1, before = 0, since = 0, slow = 0.016, way = 0; const fit = () => { world.resize(innerWidth, Math.max(innerHeight, canvas.clientHeight), quality); measure(); }; fit(); addEventListener("resize", fit);
  addEventListener("pointermove", (e) => world.point((e.clientX / innerWidth) * 2 - 1, 1 - (e.clientY / innerHeight) * 2), { passive: true }); story = where(); world.visit(asked.pages, asked.char, 1.5);
  const frame = (t) => {
    const dt = Math.min(0.05, (t - before) / 1000 || 0.016); before = t; const to = where(); story = calm.matches ? to : story + (to - story) * (1 - Math.exp(-dt * 6)); if (Math.abs(to - story) < 0.0005) story = to; const w = along("way"); way = calm.matches ? w : way + (w - way) * (1 - Math.exp(-dt * 6));
    direct(t); reveal(); world.update(dt, story, way); world.render();
    // Slower computers get a smaller picture instead of a stutter
    since += dt; if (since > 1.2) slow = slow * 0.95 + dt * 0.05; if (since > 2 && slow > 0.024 && quality > 0.55) { quality -= 0.15; since = 0.6; slow = 0.016; fit(); }
    requestAnimationFrame(frame);
  };
  requestAnimationFrame(frame);
} catch (error) { console.warn(error.message); document.documentElement.classList.add("flat"); for (const li of $("steps").children) li.classList.add("now"); setInterval(() => crowd(3), 1000); }
