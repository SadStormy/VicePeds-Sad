// Materials for formats that keep them outside the model: OBJ's .mtl files, and textures found by their names when a
// file doesn't say which it uses, or names a folder of somebody else's computer.
import * as THREE from "three";
import { TGALoader } from "three/addons/loaders/TGALoader.js";
import { TIFFLoader } from "three/addons/loaders/TIFFLoader.js";

// Text in UTF-8, or in Windows' older encoding when it isn't valid UTF-8.
export function decodeText(bytes) {
  try {
    return new TextDecoder("utf-8", { fatal: true }).decode(bytes);
  } catch {
    return new TextDecoder("windows-1252").decode(bytes);
  }
}

// ---------- .mtl files ----------
const NUM = "[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:e[-+]?\\d+)?";
const OPTIONS = [
  new RegExp(`^-([ost])((?:\\s+${NUM}(?=\\s)){1,3})\\s+`, "i"),
  new RegExp(`^-(mm)((?:\\s+${NUM}(?=\\s)){1,2})\\s+`, "i"),
  new RegExp(`^-(bm|boost|texres)(\\s+${NUM}(?=\\s))\\s+`, "i"),
  /^-(blendu|blendv|cc|clamp|imfchan|type|colorspace)(\s+\S+)\s+/i,
];
// "-s 2 2 2 -bm 0.5 my skin.png": { file: "my skin.png", s: [2, 2, 2] }
function mapLine(text) {
  const out = { file: "" };
  let rest = text.trim();
  for (let m; (m = OPTIONS.map((o) => rest.match(o)).find(Boolean)); rest = rest.slice(m[0].length))
    out[m[1].toLowerCase()] = m[2].trim().split(/\s+/).map((v) => (isNaN(v) ? v : +v));
  out.file = rest.trim().replace(/^"(.*)"$/, "$1");
  return out;
}

const MAPS = {
  map_kd: "colour", map_bump: "bump", bump: "bump", map_kn: "normal", norm: "normal", map_normal: "normal",
  map_ke: "glow", map_pr: "rough", map_pm: "metal", map_d: "alpha",
};
// Name -> { colour: [r, g, b], opacity, maps: { colour, bump, normal, … : { file, s, o } } }
export function parseMtl(text) {
  const all = new Map();
  let now = null;
  for (const raw of text.replace(/\\\r?\n/g, " ").split(/\r\n|\n|\r/)) {
    const m = raw.trim().match(/^(\S+)\s+(.+)$/);
    if (!m || m[1][0] === "#") continue;
    const key = m[1].toLowerCase(), value = m[2].trim();
    if (key === "newmtl") {
      all.set(value, (now = { maps: {} }));
      continue;
    }
    if (!now) continue;
    if (MAPS[key]) {
      const map = mapLine(value);
      if (map.file) now.maps[MAPS[key]] = map;
    } else if (key === "kd") {
      const c = value.split(/\s+/).slice(0, 3).map(Number);
      if (c.length && c.every((v) => v >= 0)) now.colour = c.length === 3 ? c : [c[0], c[0], c[0]];
    } else if (key === "d" || key === "tr") {
      const v = parseFloat(value.replace(/^-halo\s+/i, ""));
      // Tr means "see-through" in some programs and the opposite in others, so d counts when both are there.
      if (v >= 0 && v <= 1 && (key === "d" || now.opacity === undefined)) now.opacity = key === "d" ? v : 1 - v;
    }
  }
  return all;
}

// ---------- finding textures ----------
const PICTURE = /\.(png|jpe?g|tga|bmp|webp|gif|tiff?)$/i;
export const isPicture = (name) => PICTURE.test(name);
const tail = (path) => String(path).replace(/\\/g, "/").toLowerCase().split("/").filter((p) => p && p !== "." && p !== "..");
const stem = (name) => name.replace(/\.[^.]+$/, "");
const plain = (name) => name.toLowerCase().replace(/[^\p{L}\p{N}]/gu, "");

// FILES: [{ name, path, url }], path being where it is from the model's folder. What a material calls REF: the file of
// that name, with the most of REF's folders in common, or one that was saved as another kind of picture.
export function findFile(files, ref) {
  let want = tail(ref);
  if (!want.length) return null;
  const pick = (same) => {
    let best = null, most = -1e9;
    for (const f of files) {
      const have = tail(f.path);
      if (!same(have[have.length - 1])) continue;
      let k = 0;
      while (k < want.length - 1 && k < have.length - 1 && want[want.length - 2 - k] === have[have.length - 2 - k]) k++;
      const score = k * 100 - have.length;
      if (score > most) [best, most] = [f, score];
    }
    return best;
  };
  const last = want[want.length - 1];
  const found = pick((n) => n === last);
  if (found) return found;
  try {
    const decoded = decodeURIComponent(last);
    if (decoded !== last) {
      want = [...want.slice(0, -1), decoded];
      const f = pick((n) => n === decoded);
      if (f) return f;
    }
  } catch {}
  return PICTURE.test(last) || /\.(dds|psd|exr|hdr)$/i.test(last) ? pick((n) => PICTURE.test(n) && stem(n) === stem(want[want.length - 1])) : null;
}

// What a picture is of, by its name: { role: "colour" | "normal" | "other" | "", about: the name without that word }
const ROLES = [
  ["normal", /^(normals?|nrml?|norm|nor|nm|ddn|n|normalmap|normal(gl|dx|opengl|directx))$/],
  ["other", /^(rough(ness)?|metal(lic|ness|ness)?|metallicroughness|spec(ular)?|gloss(iness)?|ao|occlusion|ambientocclusion|height|disp(lacement)?|bump|opacity|alpha|emis(sion|sive|sv)|mask|orm|arm|rma|mra|cavity|curvature|thickness|sss|preview|thumb(nail)?|screenshot|render)$/],
  ["colour", /^(basecolou?r|albedo|diffuse|diff|dif|colou?r|col|d|c|bc|base|alb|texture|tex)$/],
];
export function pictureRole(name) {
  const words = stem(name.split(/[\\/]/).pop()).replace(/([a-z])([A-Z])/g, "$1 $2").toLowerCase()
    .replace(/(base|ambient)[ _.-]+(colou?r|occlusion)/g, "$1$2").split(/[^\p{L}\p{N}]+/u).filter(Boolean);
  for (const [role, test] of ROLES) {
    const left = words.filter((w) => !test.test(w));
    if (left.length < words.length) return { role, about: left.filter((w) => !/^(\d+k|\d|map)$/.test(w)).join("") };
  }
  return { role: "", about: words.join("") };
}

// The pictures of FILES that lie with the model, not just somewhere below its folder.
export function nearPictures(files, modelName) {
  const model = plain(modelName);
  return files.filter((f) => PICTURE.test(f.name)).filter((f) => {
    const folders = tail(f.path).slice(0, -1);
    return folders.length === 0 || (folders.length <= 2 && folders.some((d) => /tex|map|image|material|diffuse/.test(d) || plain(d) === model || plain(d).startsWith(model + "tex")));
  });
}

// Textures for the materials in NAMES, which have none, from how the files beside the model are called:
// Map name -> { colour, normal } of files. Careful: a wrong picture is worse than none.
export function guessTextures(files, names, modelName, only) {
  const model = plain(modelName);
  const near = nearPictures(files, modelName).map((f) => ({ f, ...pictureRole(f.name) }));
  const best = (role, test) => {
    const hits = near.filter((p) => (p.role === role || (role === "colour" && p.role === "")) && test(p.about));
    hits.sort((a, b) => (b.role === role) - (a.role === role) || a.about.length - b.about.length || a.f.path.length - b.f.path.length);
    return hits[0]?.f || null;
  };
  const out = new Map();
  for (const name of names) {
    const { about } = pictureRole(name + ".x");
    const keys = [...new Set([plain(name), about])].filter((k) => k.length > 1);
    const tests = [
      (a) => keys.includes(a) || (a && keys.includes(plain(a))),
      (a) => a.length >= 4 && keys.some((k) => k.length >= 4 && (a.endsWith(k) || a.startsWith(k) || k.endsWith(a) || k.startsWith(a))),
    ];
    if (only && names.length === 1) {
      tests.push((a) => !!model && a === model);
      // One material and one picture that says it's a colour: they belong together.
      const colours = near.filter((p) => p.role === "colour");
      if (colours.length === 1) tests.push((a) => a === colours[0].about);
    }
    for (const test of tests) {
      const colour = best("colour", test);
      if (!colour) continue;
      const normals = near.filter((p) => p.role === "normal");
      const of = pictureRole(colour.name).about;
      const normal = normals.find((p) => p.about === of) || null;
      out.set(name, { colour, normal: normal && normal.f });
      break;
    }
  }
  return out;
}

// ---------- pictures the user gives ----------
const FILLER = /^(m|mi|mat|material|mt|t|tx|sm|sk|mesh|geo|geometry|lp|low|hp|high|poly|obj|object|group|default|lambert|blinn|phong|standard|shader|sg|map|k|png|jpg|jpeg|tga|bmp|tiff?|webp)$/;
// "T_LeftHand02_D.png" -> ["l", "hand", "2"]
function wordsOf(name) {
  const { about } = pictureRole(name + ".x");
  if (!about) return [];
  return name.replace(/([a-z])([A-Z])/g, "$1 $2").toLowerCase().replace(/(\d+)/g, " $1 ").split(/[^\p{L}\p{N}]+/u).filter(Boolean)
    .map((w) => (/^(left|lt|lft)$/.test(w) ? "l" : /^(right|rt|rgt)$/.test(w) ? "r" : /^\d+$/.test(w) ? String(+w) : w))
    .filter((w) => !FILLER.test(w) && !ROLES.some(([, test]) => test.test(w)));
}
const isNumber = (w) => /^\d+$/.test(w);
// How alike two lists of words are, 0 to 100.
function alike(a, b) {
  if (!a.length || !b.length) return 0;
  if (a.join(" ") === b.join(" ")) return 100;
  const long = (l) => l.filter((w) => !isNumber(w)).reduce((s, w) => s + w.length, 0);
  const same = (x, y) => x === y || (Math.min(x.length, y.length) >= 4 && !isNumber(x) && (x.startsWith(y) || y.startsWith(x) || x.endsWith(y) || y.endsWith(x)));
  let shared = 0;
  for (const x of a) if (!isNumber(x) && x.length > 1 && b.some((y) => same(x, y))) shared += x.length;
  if (shared < 3) return 0;
  let score = Math.min(90, (150 * shared) / Math.max(1, long(a) + long(b)));
  // Each has a word the other lacks: outfit_top and outfit_bottom share a word, not a picture.
  const odd = (l, m) => l.some((x) => !isNumber(x) && x.length > 1 && !m.some((y) => same(x, y)));
  if (odd(a, b) && odd(b, a)) score -= 30;
  const [na, nb] = [a, b].map((l) => l.filter(isNumber));
  if (na.length && nb.length) score += na.some((n) => nb.includes(n)) ? 5 : -30;
  for (const [x, y] of [["l", "r"], ["r", "l"]]) if (a.includes(x) && !a.includes(y) && b.includes(y) && !b.includes(x)) score -= 50;
  return score;
}

// Classify extra PBR map roles without changing pictureRole's existing "colour"|"normal"|"other"|"" contract.
const EXTRA_PBR = [
  ["orm", /^(orm|arm|rma|mra|metallicroughness|metalrough|roughmetal|comp)$/],
  ["roughness", /^(rough(ness)?|gloss(iness)?|smooth(ness)?)$/],
  ["metallic", /^(metal(lic|ness)?|spec(ular)?)$/],
  ["emissive", /^(emis(sion|sive|sv)|glow|selfillum|illum)$/],
  ["alpha", /^(opacity|alpha|transp(arency)?|mask|cutout)$/],
];
function extraPbrRole(name) {
  const words = stem(name.split(/[\\/]/).pop()).replace(/([a-z])([A-Z])/g, "$1 $2").toLowerCase().split(/[^\p{L}\p{N}]+/u).filter(Boolean);
  if (words.some((w) => /^metal(lic|ness)?$/.test(w)) && words.some((w) => /^rough(ness)?$/.test(w))) return "orm";
  for (const [r, re] of EXTRA_PBR) if (words.some((w) => re.test(w))) return r;
  return "";
}

// Which picture belongs to which part of the model. PARTS: [{ id, names, bare }], NAMES being everything the part is
// known by, BARE when it has no picture yet. SURE: only what the names say; otherwise what is left over is paired up
// when there's just one way. Returns { parts: Map id -> { colour, normal, roughness?, metallic?, orm?, alpha?, emissive? }, left }.
export function matchPictures(files, parts, sure) {
  const all = files.filter((f) => PICTURE.test(f.name)).map((f) => {
    const pr = pictureRole(f.name);
    const pbr = pr.role === "other" ? extraPbrRole(f.name) : "";
    return { f, role: pr.role, pbr, words: wordsOf(stem(f.name)) };
  });
  const known = parts.map((p) => ({ p, names: p.names.filter(Boolean).map((n) => wordsOf(stem(String(n)))) }));
  // Words that everything has in common ("hero" in hero_body, hero_head) say nothing.
  const strip = (lists) => {
    const common = lists.length > 1 ? lists[0].filter((w) => lists.every((l) => l.includes(w))) : [];
    return (l) => ((less) => (less.length ? less : l))(l.filter((w) => !common.includes(w)));
  };
  const lessF = strip(all.map((x) => x.words).filter((l) => l.length)), lessP = strip(known.map((k) => k.names.flat()).filter((l) => l.length));
  const score = (k, x) => Math.max(0, ...k.names.map((n, i) => (alike(n, x.words) === 100 ? 100 : alike(lessP(n), lessF(x.words))) * (i ? 0.97 : 1)));
  const colours = all.filter((x) => x.role === "colour" || x.role === ""), normals = all.filter((x) => x.role === "normal");
  const byPbr = {
    roughness: all.filter((x) => x.pbr === "roughness"),
    metallic: all.filter((x) => x.pbr === "metallic"),
    orm: all.filter((x) => x.pbr === "orm"),
    alpha: all.filter((x) => x.pbr === "alpha"),
    emissive: all.filter((x) => x.pbr === "emissive"),
  };
  const pick = (k, list) => {
    const ranked = list.map((x) => ({ x, s: score(k, x) + (x.role ? 1 : 0) })).filter((r) => r.s > 35).sort((a, b) => b.s - a.s);
    if (!ranked.length) return null;
    const [a, b] = ranked;
    return b && a.s - b.s < 0.5 && a.x.words.join() !== b.x.words.join() ? null : a.x; // two that fit as well: not ours to choose
  };
  const out = new Map(), used = new Set();
  for (const k of known) {
    const colour = pick(k, colours);
    const mate = (list) => (colour && list.find((n) => n.words.join() === colour.words.join())) || pick(k, list);
    const normal = mate(normals);
    const extras = {};
    for (const key of ["roughness", "metallic", "orm", "alpha", "emissive"]) {
      const hit = mate(byPbr[key]);
      if (hit) extras[key] = hit.f;
    }
    if (!colour && !normal && !Object.keys(extras).length) continue;
    out.set(k.p.id, { colour: colour?.f || null, normal: normal?.f || null, ...extras });
    if (colour) used.add(colour.f);
  }
  let left = colours.filter((x) => !used.has(x.f));
  if (!sure && left.length === 1) {
    const open = parts.filter((p) => !out.get(p.id)?.colour && (p.bare || parts.length === 1));
    // The last picture for the last part, or one picture for a model that has none at all.
    if (open.length === 1 || (!out.size && open.length === parts.filter((p) => p.bare).length && open.length)) {
      for (const p of open) {
        const cur = out.get(p.id) || {};
        out.set(p.id, { ...cur, colour: left[0].f, normal: cur.normal || (normals.length === 1 ? normals[0].f : null) });
      }
      left = [];
    }
  }
  return { parts: out, left: left.map((x) => x.f) };
}

// A file as a texture, or null when it can't be read.
export async function loadPicture(file, colour, manager) {
  if (!PICTURE.test(file.name)) return null;
  const loader = /\.tga$/i.test(file.name) ? new TGALoader(manager) : /\.tiff?$/i.test(file.name) ? new TIFFLoader(manager) : new THREE.TextureLoader(manager);
  const t = await loader.loadAsync(file.url).catch(() => null);
  if (!t?.image?.width) return null;
  t.name = file.name;
  t.wrapS = t.wrapT = THREE.RepeatWrapping;
  t.colorSpace = colour ? THREE.SRGBColorSpace : THREE.NoColorSpace;
  t.needsUpdate = true;
  return t;
}

// ---------- making them ----------
// Is it a surface image, or a colour or height image? MTL files use "bump" for either.
export function isNormalMap(texture) {
  const image = texture.image;
  let data = image.data;
  if (!data) {
    const c = document.createElement("canvas");
    c.width = c.height = 32;
    const g = c.getContext("2d");
    g.drawImage(image, 0, 0, 32, 32);
    data = g.getImageData(0, 0, 32, 32).data;
  }
  // Each colour of a surface image is a direction: its three parts make a length of 1, pointing
  // outwards and, taken together, to no side. Light greys and skin can have that length too, but lean to one.
  let good = 0, n = 0, sx = 0, sy = 0, sz = 0;
  const step = Math.max(1, Math.floor(data.length / 4 / 2000)) * 4;
  for (let i = 0; i < data.length; i += step) {
    const [x, y, z] = [data[i], data[i + 1], data[i + 2]].map((v) => v / 127.5 - 1);
    n++, (sx += x), (sy += y), (sz += z);
    if (z > 0.2 && Math.abs(Math.hypot(x, y, z) - 1) < 0.15) good++;
  }
  return good / n > 0.8 && sz / n > 0.6 && Math.abs(sx / n) < 0.3 && Math.abs(sy / n) < 0.3;
}

// LOAD(file) -> a texture, or null when it can't be read. Returns Map name -> material.
export async function makeMaterials(names, mtl, files, load, missing) {
  const out = new Map();
  const texture = async (map, colour) => {
    if (!map) return null;
    const file = findFile(files, map.file);
    const t = file && (await load(file, colour));
    if (!t) return missing.add(tail(map.file).pop() || map.file), null;
    if (map.s || map.o) {
      const moved = t.clone();
      if (map.s) moved.repeat.set(map.s[0] || 1, (map.s.length > 1 ? map.s[1] : map.s[0]) || 1);
      if (map.o) moved.offset.set(map.o[0] || 0, map.o[1] || 0);
      return moved;
    }
    return t;
  };
  for (const name of names) {
    const d = mtl.get(name) || [...mtl].find(([n]) => n.toLowerCase() === name.toLowerCase())?.[1] || { maps: {} };
    const m = new THREE.MeshStandardMaterial({ name, roughness: 0.8, metalness: 0 });
    m.map = await texture(d.maps.colour, true);
    if (d.colour) {
      // Beside a picture, programs write a grey that means nothing (even black): only a real tint counts.
      const tint = Math.max(...d.colour) - Math.min(...d.colour) > 0.05;
      if (!m.map || tint) m.color.setRGB(...d.colour.map((v) => Math.min(1, v)), THREE.SRGBColorSpace);
    }
    m.normalMap = await texture(d.maps.normal, false);
    if (!m.normalMap && d.maps.bump) {
      const bump = await texture(d.maps.bump, false);
      if (bump) m[isNormalMap(bump) ? "normalMap" : "bumpMap"] = bump;
    }
    if (d.maps.rough) {
      m.roughnessMap = await texture(d.maps.rough, false);
      if (m.roughnessMap) m.roughness = 1;
    }
    if (d.maps.metal) {
      m.metalnessMap = await texture(d.maps.metal, false);
      if (m.metalnessMap) m.metalness = 1;
    }
    if (d.maps.glow) {
      m.emissiveMap = await texture(d.maps.glow, true);
      if (m.emissiveMap) m.emissive.setRGB(1, 1, 1);
    }
    if (d.maps.alpha) {
      m.alphaMap = await texture(d.maps.alpha, false);
      if (m.alphaMap) m.alphaTest = 0.5;
    }
    // Fully see-through is how some programs write "solid".
    if (d.opacity > 0.001 && d.opacity < 0.99) (m.transparent = true), (m.opacity = d.opacity);
    out.set(name, m);
  }
  return out;
}
