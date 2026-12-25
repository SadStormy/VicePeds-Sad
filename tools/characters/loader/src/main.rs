//! Loads the .character files of mods\Custom Characters into GTA VI. CustomCharacters.dll runs it before the game starts:
//!   CustomCharacters load --mods <VODKA's mods folder> [--game <game folder>]
//!   CustomCharacters check --game <game folder> <file.character> ...
//! It writes two files, mods\rpf\common.rpf and mods\rpf\data\ttdb\ui\platform.ttpf: the game's own (or another mod's)
//! with the characters added. Nothing happens when nothing changed since the last time. Another mod's file at one of
//! those places is kept in loader\base and built on, and goes back when the folder is empty. Whatever goes wrong, the
//! game starts as it would without characters.
mod character;
mod psin;
mod store;

use anyhow::{bail, ensure, Context, Result};
use character::Character;
use serde_json::{json, Value};
use std::fmt::Write as _;
use std::path::{Path, PathBuf};
use vicerpf_core::exe::Exe;
use vicerpf_core::hash::{joaat, name64};
use vicerpf_core::rpf::Archive;
use vicerpf_core::write::{self, Change};

const VERSION: &str = "1.7.0";
pub const LIKE: &str = "cs_lance_the_dancer"; // whose place in the lists a new person's is a copy of, and whose outfit
pub const LIKE_WOMAN: &str = "cs_alicia"; // a woman's: one of the 906 on ambient_femalebody, Lucia's skeleton
const LIKE_OUTFIT: u32 = 0x56E2_1FF9;
pub const PIECE: &str = "player_story000_01_pantswork_mr1_000_regular_mw_long_full";
pub const PIECE_WOMAN: &str = "player_story000_00_pantsjeans_fr1_001_slim_hw_long_full"; // Lucia's (install.CARRIERS)
const COLOUR: u64 = 0x120d_713e_5b4b_c26b;
const NORMAL: u64 = 0xf912_ffb0_fec5_ccd3;
const SHINE: u64 = 0x535e_13f2_8ae8_35fe;
const MOST: usize = 500; // the game has room for 3,500 people and 2,714 of its own
const COMMON: &str = "common.rpf";
const STORE: &str = "data/ttdb/ui/platform.ttpf";
const FILES: [&str; 2] = [COMMON, STORE];
const ERROR_ATTEMPTS: u32 = 10;

struct Place { mods: PathBuf, folder: PathBuf, loader: PathBuf, game: PathBuf }
impl Place {
    fn out(&self, rel: &str) -> PathBuf { self.mods.join("rpf").join(rel) }
    fn base(&self, rel: &str) -> PathBuf { self.loader.join("base").join(rel) }
    fn state(&self) -> Value { std::fs::read(self.loader.join("state.json")).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(Value::Null) }
    /// The file to build on: another mod's, else the game's.
    fn under(&self, rel: &str) -> PathBuf { let b = self.base(rel); if b.is_file() { b } else { self.game.join(rel) } }
}

/// A file's size and time, which tell it from another one.
fn mark(p: &Path) -> Value {
    let Ok(m) = std::fs::metadata(p) else { return Value::Null };
    let t = m.modified().ok().and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).map_or(0, |d| d.as_nanos() as u64);
    json!([m.len(), t])
}

/// The game folder: from the game's command line, the importer's note (loader\game.txt), a VODKA launcher's settings next
/// to the mods folder (a launcher kept in a folder of its own) or the installed launcher's.
fn find_game(line: &str, mods: Option<&Path>) -> Option<PathBuf> {
    let is = |p: &Path| p.join("game_scarlett_master.exe").is_file() && p.join(COMMON).is_file();
    let (mut args, mut cur, mut quoted) = (Vec::new(), String::new(), false);
    for c in line.chars().chain([' ']) {
        match c {
            '"' => quoted = !quoted,
            ' ' | '\t' if !quoted => args.push(std::mem::take(&mut cur)),
            _ => cur.push(c),
        }
    }
    for a in &args {
        let a = a.split_once('=').filter(|(k, _)| k.starts_with("--")).map_or(a.as_str(), |x| x.1);
        let p = Path::new(a);
        if a.len() > 3 { if let Some(g) = p.ancestors().take(3).find(|p| p.is_absolute() && is(p)) { return Some(g.into()) } }
    }
    if let Some(mods) = mods {
        if let Ok(t) = std::fs::read_to_string(mods.join("Custom Characters").join("loader").join("game.txt")) {
            let p = PathBuf::from(t.trim().trim_matches('"'));
            if is(&p) { return Some(p) }
        }
    }
    // where VODKA's launcher starts the game from
    let from = |conf: &Path| -> Option<PathBuf> {
        let v = serde_json::from_slice::<Value>(&std::fs::read(conf).ok()?).ok()?;
        let p = PathBuf::from(v["paths"]["gameDir"].as_str().or_else(|| v["gameDir"].as_str())?);
        is(&p).then_some(p)
    };
    for dir in mods.into_iter().flat_map(|m| m.ancestors().take(4)) {
        for name in ["launcher-config.json", "app.skuza.vodka/launcher-config.json", "config/launcher-config.json"] {
            if let Some(p) = from(&dir.join(name)) { return Some(p) }
        }
    }
    from(&Path::new(&std::env::var_os("APPDATA")?).join("app.skuza.vodka/launcher-config.json"))
}

/// Opens an archive in memory: the library keeps a file it opens by name mapped, and Windows doesn't replace such a file.
fn open(exe: &Exe, p: &Path) -> Result<Archive> {
    let b = std::fs::read(p).with_context(|| format!("reading {}", p.display()))?;
    let n = b.len() as u64;
    Archive::open_source(exe, std::sync::Arc::new(character::Memory(b)), p, 0, n, p.file_name().unwrap_or_default().to_string_lossy().into_owned())
}
fn has(exe: &Exe, a: &Archive, name: &str) -> bool { find(exe, a, name).is_ok() }
fn find<'a>(exe: &Exe, a: &'a Archive, name: &str) -> Result<&'a vicerpf_core::rpf::Entry> {
    let (h, ty, _) = write::naming(exe, name);
    a.entries.iter().find(|e| e.name == h && e.ty == ty).with_context(|| format!("{} has no {name}", a.label))
}
fn cat(exe: &Exe, a: &Archive, name: &str) -> Result<Vec<u8>> { a.read(exe, find(exe, a, name)?) }

/// Whether the file at mods\rpf\REL is one of ours, whatever its time says.
fn is_ours(exe: &Exe, at: &Place, rel: &str, state: &Value, names: &[u64]) -> bool {
    let p = at.out(rel);
    if state["ours"][rel].is_array() && state["ours"][rel] == mark(&p) { return true }
    if rel == COMMON { return open(exe, &p).is_ok_and(|a| has(exe, &a, "data/csw/csw_kitped.zmt")) }
    let known: Vec<u64> = state["images"].as_array().into_iter().flatten().filter_map(Value::as_u64).chain(names.iter().copied()).collect();
    std::fs::read(&p).ok().and_then(|b| store::names(&b).ok()).is_some_and(|v| v.iter().any(|x| known.contains(x)))
}

fn rename(from: &Path, to: &Path) -> Result<()> {
    if let Some(d) = to.parent() { std::fs::create_dir_all(d)? }
    let mut left = ERROR_ATTEMPTS; // a virus scanner may hold a file that was just written
    loop {
        match std::fs::rename(from, to) {
            Ok(()) => return Ok(()),
            Err(_) if left > 0 => { left -= 1; std::thread::sleep(std::time::Duration::from_millis(100)) }
            Err(e) => return Err(e).with_context(|| format!("putting {} in place (is the game open?)", to.display())),
        }
    }
}
fn remove(p: &Path) -> Result<()> {
    if p.is_file() { std::fs::remove_file(p).with_context(|| format!("removing {} (is the game open?)", p.display()))? }
    Ok(())
}

/// Adds ITEMS [(file, type)] to a list of files the game loads, after the one named AFTER.
fn insert(text: &mut String, after: &str, items: &[(String, &str)]) -> Result<()> {
    let nl = if text.contains("\r\n") { "\r\n" } else { "\n" };
    let key = format!("<filename>{after}</filename>");
    ensure!(text.matches(&key).count() == 1, "{after} isn't where it's expected in the game's lists");
    let from = text.find(&key).unwrap();
    let end = from + text[from..].find("</Item>").context("the game's lists aren't as expected")? + "</Item>".len();
    let mut add = String::new();
    for (f, ty) in items {
        write!(add, "{nl}    <Item>{nl}      <filename>{f}</filename>{nl}").unwrap();
        if !ty.is_empty() { write!(add, "      <fileType>{ty}</fileType>{nl}").unwrap() }
        write!(add, "      <flags>Persistent</flags>{nl}    </Item>").unwrap();
    }
    text.insert_str(end, &add);
    Ok(())
}

/// Builds the two files for LIST below TO.
fn build(exe: &Exe, at: &Place, list: &[Character], to: &Path) -> Result<()> {
    // the game's lists of people and outfits as they are now (the importer's Jason changes the archive they are in)
    let game = Archive::open(exe, &at.game.join("packs.rpf"))?;
    let modded = at.out("packs.rpf");
    let now = Archive::open(exe, &if modded.is_file() { modded } else { at.game.join("packs.rpf") })?;
    let mut outfits = cat(exe, &now, "packs/base/data/kitped_definitions.zmt")?;
    let people = cat(exe, &now, "packs/base/data/metapeds.zmt")?;
    for c in list { psin::add_outfits(&mut outfits, &c.ped(), LIKE, LIKE_OUTFIT, c.outfit_id())? }
    psin::finish(&mut outfits)?;
    let people = psin::new_people(&people, &list.iter().map(|c| (c.ped(), c.body_name(), c.like_person())).collect::<Vec<_>>())?;
    let mut piece_list: Vec<(String, &str)> = Vec::new();
    for c in list {
        piece_list.push((c.piece(), c.like_piece()));
        if c.fphead.is_some() {
            piece_list.push((c.fphead_piece(), c.like_piece()));
        }
    }
    let pieces = psin::pieces(&cat(exe, &game, "packs/base/models/metapeds_player.zmt")?, &piece_list)?;
    let images = psin::images_with_shine(
        &cat(exe, &game, "packs/base/models/metaped_textures_g.zmt")?,
        COLOUR,
        NORMAL,
        SHINE,
        &list.iter().map(|c| (c.colour_name(), c.normal_name(), c.shine.as_ref().map(|_| c.shine_name()), c.mean)).collect::<Vec<_>>(),
    )?;

    let under = open(exe, &at.under(COMMON))?;
    let text = |name: &str| -> Result<String> { Ok(String::from_utf8(cat(exe, &under, name)?)?) };
    let (core, files) = ("changesets/ccs_core_metaped.meta", "changesets/ccs_core_metaped_nonrpf.meta");
    let (mut core_text, mut files_text) = (text(core)?, text(files)?);
    let ours = |c: &Character, what: &str| format!("data/csw/csw_{}_{what}.rpf", c.id);
    let rpf = |c: &Character, what: &str| (format!("common:/{}", ours(c, what)), "");
    let mut archives: Vec<_> = list.iter().map(|c| rpf(c, "outfit")).collect();
    for c in list {
        archives.push(rpf(c, "model"));
        if c.fphead.is_some() {
            archives.push(rpf(c, "fphead"));
        }
        archives.push(rpf(c, "body"));
    }
    insert(&mut core_text, "platform:/packs/base/data/character_kits_streamed.rpf", &archives)?;
    let (was, is) = ("<filename>$(target)/packs/base/data/kitped_definitions</filename>", "<filename>common:/data/csw/csw_kitped</filename>");
    ensure!(files_text.matches(was).count() == 1, "another mod already replaces the game's outfit list");
    files_text = files_text.replace(was, is);
    insert(&mut files_text, "$(target)/packs/base/data/metapeds", &[("common:/data/csw/csw_metapeds".into(), "PED_METADATA_FILE")])?;
    insert(&mut files_text, "$(target)/packs/base/models/metapeds_player",
        &[("common:/data/csw/csw_models".into(), "METAPED_ASSETS"), ("common:/data/csw/csw_images".into(), "METAPED_ASSETS")])?;

    let mut new: Vec<(String, Vec<u8>)> = vec![(core.into(), core_text.into_bytes()), (files.into(), files_text.into_bytes()),
        ("data/csw/csw_kitped.zmt".into(), outfits), ("data/csw/csw_metapeds.zmt".into(), people),
        ("data/csw/csw_models.zmt".into(), pieces), ("data/csw/csw_images.zmt".into(), images)];
    for c in list {
        for (what, d) in [("outfit", &c.outfit), ("model", &c.model), ("body", &c.body)] {
            new.push((ours(c, what), d.clone()));
        }
        if let Some(fph) = &c.fphead {
            new.push((ours(c, "fphead"), fph.clone()));
        }
    }
    let changes = new.iter().map(|(name, d)| {
        let (h, ty, hash32) = write::naming(exe, name);
        Change { virt: None, name: h, hash32, ty, bytes: d.clone(), raw: ty == Some(0) }
    }).collect();
    let out = to.join(COMMON);
    std::fs::create_dir_all(to.join(STORE).parent().unwrap())?;
    let mut f = std::io::BufWriter::new(std::fs::File::create(&out)?);
    write::rebuild(exe, &under, changes, &mut f)?;
    f.into_inner().map_err(|e| e.into_error())?.sync_all()?;
    let back = open(exe, &out)?;
    for (name, d) in &new { ensure!(cat(exe, &back, name)? == *d, "{name} reads back differently") }
    ensure!(back.entries.len() == under.entries.len() + new.len() - 2, "files are missing from what was written");

    let mut adds: Vec<(u64, &store::Image)> = Vec::new();
    for c in list {
        adds.push((name64(&c.colour_name()), &c.colour));
        adds.push((name64(&c.normal_name()), &c.normal));
        if let Some(shine) = &c.shine {
            adds.push((name64(&c.shine_name()), shine));
        }
    }
    let store = store::grow(&std::fs::read(at.under(STORE))?, &adds)?;
    std::fs::write(to.join(STORE), &store)?;
    let back = store::names(&std::fs::read(to.join(STORE))?)?;
    ensure!(adds.iter().all(|(k, _)| back.contains(k)), "images are missing from what was written");
    Ok(())
}

fn read_all(exe: &Exe, files: &[PathBuf], bad: &mut Vec<(String, String)>) -> Vec<Character> {
    let mut list: Vec<Character> = Vec::new();
    for p in files {
        let file = p.file_name().unwrap().to_string_lossy().into_owned();
        // a damaged file may trip a check deep in the archive code: that skips the file, no more
        let got = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| character::read(exe, p))).unwrap_or_else(|_| bail_read());
        match got {
            Ok(c) => {
                let same = list.iter().find(|o| o.id == c.id || joaat(&o.ped()) == joaat(&c.ped()) || o.body_name() == c.body_name());
                if let Some(o) = same { bad.push((file, format!("it's the same character as {}", o.file))) }
                else if list.len() == MOST { bad.push((file, format!("there is room for {MOST} characters"))) }
                else { list.push(c) }
            }
            Err(e) => bad.push((file, format!("{e:#}"))),
        }
    }
    list
}
fn bail_read() -> Result<Character> { bail!("it is damaged") }

fn summarize_materials(obj: &serde_json::Map<String, Value>) -> Value {
    // Support both pre-summarized objects (with hasCel/hasSss/presets) and raw per-material preset maps.
    let raw_presets = obj.get("presets").and_then(Value::as_object).unwrap_or(obj);
    let mut alpha_mode = obj.get("alphaMode").and_then(Value::as_str).unwrap_or("OPAQUE").to_string();
    let mut min_opacity = obj.get("minOpacity").and_then(Value::as_f64).unwrap_or(1.0);
    let explicit_whole = obj.get("wholeBodyOpacity").and_then(Value::as_f64);
    let mut alpha_cutoff = obj.get("alphaCutoff").and_then(Value::as_f64).unwrap_or(0.5);
    let mut sss_strength = obj.get("sssStrength").and_then(Value::as_f64).unwrap_or(0.0);
    let mut sss_radius = obj.get("sssRadius").and_then(Value::as_f64).unwrap_or(0.5);
    let mut sss_tint = obj.get("sssTint").cloned().unwrap_or_else(|| json!([1.0, 0.36, 0.22]));
    let mut emissive_scale = obj.get("emissiveScale").and_then(Value::as_f64).unwrap_or(0.0);
    let mut emissive_color = obj.get("emissiveColor").cloned().unwrap_or_else(|| json!([1.0, 1.0, 1.0]));
    let mut has_cel = obj.get("hasCel").and_then(Value::as_bool).unwrap_or(false);
    let mut has_hybrid = obj.get("shadingModel").and_then(Value::as_str).is_some_and(|s| s.eq_ignore_ascii_case("hybrid"));
    let mut has_pbr_non_cel = false;
    let mut cel_prio: i32 = if has_cel { 0 } else { -1 };
    let mut cel_bands = obj.get("celBands").and_then(Value::as_f64).unwrap_or(3.0);
    let mut cel_smooth = obj.get("celSmoothness").and_then(Value::as_f64).unwrap_or(0.08);
    let mut cel_rim = obj.get("celRim").and_then(Value::as_f64).unwrap_or(0.0);
    let mut cel_outline = obj.get("celOutline").and_then(Value::as_f64).unwrap_or(0.0);
    let mut cel_shadow = obj.get("celShadowTint").cloned().unwrap_or_else(|| json!([0.80, 0.76, 0.92]));
    let mut cel_rim_color = obj.get("celRimColor").cloned().unwrap_or_else(|| json!([1.0, 0.96, 0.92]));
    let mut cel_outline_color = obj.get("celOutlineColor").cloned().unwrap_or_else(|| json!([0.06, 0.05, 0.08]));
    let mut pbr_specular = obj.get("pbrSpecular").and_then(Value::as_f64).unwrap_or(0.20);
    let mut ao_strength = obj.get("aoStrength").and_then(Value::as_f64).unwrap_or(1.0);
    let mut clearcoat = obj.get("clearcoat").and_then(Value::as_f64).unwrap_or(0.0);
    let mut blend_count = 0usize;
    let mut blend_sum = 0.0f64;
    let mut total_mats = 0usize;

    for v in raw_presets.values().filter_map(Value::as_object) {
        total_mats += 1;
        if let Some(am) = v.get("alphaMode").and_then(Value::as_str) {
            if am.eq_ignore_ascii_case("BLEND") {
                alpha_mode = "BLEND".into();
                let op = v.get("opacity").and_then(Value::as_f64).unwrap_or(0.5);
                min_opacity = min_opacity.min(op);
                blend_count += 1;
                blend_sum += op;
            } else if am.eq_ignore_ascii_case("MASK") && alpha_mode == "OPAQUE" {
                alpha_mode = "MASK".into();
                alpha_cutoff = v.get("alphaCutoff").and_then(Value::as_f64).unwrap_or(0.5);
            }
        }
        let s = v.get("subsurface").and_then(Value::as_f64).unwrap_or(0.0);
        if s > sss_strength {
            sss_strength = s;
            sss_radius = v.get("sssRadius").and_then(Value::as_f64).unwrap_or(0.5);
            if let Some(t) = v.get("sssTint") { sss_tint = t.clone(); }
        }
        let e = v.get("emissive").and_then(Value::as_f64).unwrap_or(0.0);
        if e > emissive_scale {
            emissive_scale = e;
            if let Some(c) = v.get("emissiveColor") { emissive_color = c.clone(); }
        }
        if let Some(sp) = v.get("specular").and_then(Value::as_f64) {
            pbr_specular = pbr_specular.max(sp);
        }
        if let Some(cc) = v.get("clearcoat").and_then(Value::as_f64) {
            clearcoat = clearcoat.max(cc);
        }
        if let Some(ao) = v.get("aoStrength").and_then(Value::as_f64) {
            ao_strength = ao_strength.min(ao.clamp(0.0, 1.0));
        }
        let sm = v.get("shadingModel").and_then(Value::as_str).unwrap_or("");
        if sm.eq_ignore_ascii_case("hybrid") {
            has_hybrid = true;
        }
        let mat_cel = v.get("celEnabled").and_then(Value::as_bool).unwrap_or(false)
            || sm.eq_ignore_ascii_case("cel")
            || sm.eq_ignore_ascii_case("hybrid");
        if mat_cel {
            has_cel = true;
            let prio = match v.get("preset").and_then(Value::as_str).unwrap_or("") {
                "cel_skin" => 3,
                "cel_toon" => 2,
                "cel_hair" => 1,
                _ => 0,
            };
            if prio > cel_prio {
                cel_prio = prio;
                cel_bands = v.get("celBands").and_then(Value::as_f64).unwrap_or(cel_bands);
                cel_smooth = v.get("celSmoothness").and_then(Value::as_f64).unwrap_or(cel_smooth);
                if let Some(sh) = v.get("celShadowTint") { cel_shadow = sh.clone(); }
                if let Some(rc) = v.get("celRimColor") { cel_rim_color = rc.clone(); }
                if let Some(oc) = v.get("celOutlineColor") { cel_outline_color = oc.clone(); }
            }
            cel_rim = cel_rim.max(v.get("celRim").and_then(Value::as_f64).unwrap_or(0.45));
            cel_outline = cel_outline.max(v.get("celOutline").and_then(Value::as_f64).unwrap_or(0.45));
        } else {
            has_pbr_non_cel = true;
        }
    }

    let shading_model = if has_hybrid || (has_cel && has_pbr_non_cel && clearcoat > 0.25) {
        "hybrid"
    } else if has_cel {
        "cel"
    } else {
        "pbr"
    };

    let whole_body_opacity = explicit_whole.unwrap_or_else(|| {
        if total_mats > 0 && blend_count == total_mats { blend_sum / blend_count as f64 } else { 1.0 }
    });

    json!({
        "shadingModel": shading_model,
        "pbrSpecular": pbr_specular,
        "aoStrength": ao_strength,
        "clearcoat": clearcoat,
        "hasAlpha": alpha_mode != "OPAQUE",
        "alphaMode": alpha_mode,
        "minOpacity": min_opacity,
        "wholeBodyOpacity": whole_body_opacity,
        "alphaCutoff": alpha_cutoff,
        "hasSss": sss_strength > 0.02,
        "sssStrength": sss_strength,
        "sssRadius": sss_radius,
        "sssTint": sss_tint,
        "hasEmissive": emissive_scale > 0.05,
        "emissiveScale": emissive_scale,
        "emissiveColor": emissive_color,
        "hasCel": has_cel,
        "celBands": cel_bands,
        "celSmoothness": cel_smooth,
        "celRim": cel_rim,
        "celOutline": cel_outline,
        "celShadowTint": cel_shadow,
        "celRimColor": cel_rim_color,
        "celOutlineColor": cel_outline_color,
        "presets": Value::Object(raw_presets.clone()),
    })
}

/// What the menu reads: a line per character (key, height, name, file), and one per file left out ("!", file, why).
/// Also writes loader\physics.json, loader\facial.json, loader\materials.json, loader\firstperson.json,
/// loader\rig.json, loader\ik.json, and extracts optional per-character material maps into loader\materials\
/// for VicePeds.asi, ViceCel.asi & ViceMaterials.dll.
fn write_list(at: &Place, list: &[Character], bad: &[(String, String)], fault: &str) -> Result<()> {
    let clean = |s: &str| s.replace(['\t', '\r', '\n'], " ");
    let mut s = String::new();
    let (mut phys, mut face, mut mats, mut fp, mut rigs, mut iks) = (
        serde_json::Map::new(),
        serde_json::Map::new(),
        serde_json::Map::new(),
        serde_json::Map::new(),
        serde_json::Map::new(),
        serde_json::Map::new(),
    );
    let mats_dir = at.loader.join("materials");
    for c in list {
        let key = format!("{:016x}", name64(&c.ped()));
        writeln!(s, "{key}\t{:.2}\t{}\t{}\t{}\t{}\t{}", c.height, clean(&c.name), clean(&c.file), if c.female { "female" } else { "male" }, c.ped(), if c.source { "source" } else { "" })?;
        let has_phys = c.physics.as_array().is_some_and(|a| !a.is_empty())
            || c.physics.as_object().is_some_and(|o| !o.is_empty());
        if has_phys {
            phys.insert(key.clone(), c.physics.clone());
        }
        if c.rig.is_object() && !c.rig.as_object().unwrap().is_empty() {
            rigs.insert(key.clone(), c.rig.clone());
        }
        if c.facial.is_object() && !c.facial.as_object().unwrap().is_empty() {
            face.insert(key.clone(), c.facial.clone());
        }
        let mut mask_rel: Option<String> = None;
        let mut emis_rel: Option<String> = None;
        if let Some(bytes) = &c.matmask {
            if std::fs::create_dir_all(&mats_dir).is_ok() && std::fs::write(mats_dir.join(format!("{key}_mask.png")), bytes).is_ok() {
                mask_rel = Some(format!("Custom Characters\\loader\\materials\\{key}_mask.png"));
            }
        }
        if let Some(bytes) = &c.emissive {
            if std::fs::create_dir_all(&mats_dir).is_ok() && std::fs::write(mats_dir.join(format!("{key}_emissive.png")), bytes).is_ok() {
                emis_rel = Some(format!("Custom Characters\\loader\\materials\\{key}_emissive.png"));
            }
        }
        if let Some(obj) = c.materials.as_object() {
            let mut summary = summarize_materials(obj);
            if let Some(so) = summary.as_object_mut() {
                if let Some(p) = mask_rel { so.insert("maskPath".into(), Value::String(p)); }
                if let Some(p) = emis_rel { so.insert("emissivePath".into(), Value::String(p)); }
            }
            mats.insert(key.clone(), summary);
        }
        if let Some(obj) = c.first_person.as_object() {
            let mut rec = obj.clone();
            if c.ik.is_object() {
                rec.insert("ik".into(), c.ik.clone());
            }
            fp.insert(key.clone(), Value::Object(rec));
        }
        if c.ik.is_object() && !c.ik.as_object().unwrap().is_empty() {
            iks.insert(key, c.ik.clone());
        }
    }
    for (f, why) in bad { writeln!(s, "!\t{}\t{}", clean(f), clean(why))? }
    if !fault.is_empty() { writeln!(s, "!\t\t{}", clean(fault))? }
    std::fs::write(at.loader.join("list.txt"), s)?;
    let _ = std::fs::write(at.loader.join("physics.json"), serde_json::to_vec_pretty(&Value::Object(phys))?);
    let _ = std::fs::write(at.loader.join("facial.json"), serde_json::to_vec_pretty(&Value::Object(face))?);
    let _ = std::fs::write(at.loader.join("materials.json"), serde_json::to_vec_pretty(&Value::Object(mats))?);
    let _ = std::fs::write(at.loader.join("firstperson.json"), serde_json::to_vec_pretty(&Value::Object(fp))?);
    let _ = std::fs::write(at.loader.join("rig.json"), serde_json::to_vec_pretty(&Value::Object(rigs))?);
    let _ = std::fs::write(at.loader.join("ik.json"), serde_json::to_vec_pretty(&Value::Object(iks))?);
    Ok(())
}

/// Takes our files out again, as far as the record knows them, and puts another mod's back.
fn withdraw(at: &Place) -> Result<()> {
    let state = at.state();
    for rel in FILES {
        if state["ours"][rel].is_array() && state["ours"][rel] == mark(&at.out(rel)) { remove(&at.out(rel))? }
        if at.base(rel).is_file() && !at.out(rel).exists() { rename(&at.base(rel), &at.out(rel))? }
    }
    Ok(())
}

fn load(at: &Place, log: &mut String) -> Result<()> {
    let started = std::time::Instant::now();
    let mut files: Vec<PathBuf> = std::fs::read_dir(&at.folder)?.flatten().map(|e| e.path())
        .filter(|p| p.is_file() && p.extension().is_some_and(|x| x.eq_ignore_ascii_case("character"))).collect();
    files.sort_by_key(|p| p.file_name().unwrap_or_default().to_string_lossy().to_lowercase());
    let off = at.loader.join("off.txt").is_file();
    if off { files.clear() }
    let mine: Vec<Value> = files.iter().map(|p| json!([p.file_name().unwrap_or_default().to_string_lossy(), mark(p)])).collect();
    let theirs = ["common.rpf", "packs.rpf", STORE, "game_scarlett_master.exe"].map(|f| mark(&at.game.join(f)));
    let now = json!([VERSION, mine, theirs, mark(&at.out("packs.rpf"))]);
    let record = at.loader.join("state.json");
    let state = at.state();
    let places = || FILES.map(|f| (f, mark(&at.out(f)))).into_iter().collect::<std::collections::BTreeMap<_, _>>();
    let runtime_jsons_present = ["list.txt", "physics.json", "facial.json", "materials.json", "firstperson.json", "rig.json", "ik.json"]
        .iter()
        .all(|f| at.loader.join(f).is_file());
    if state["for"] == now && state["places"] == json!(places()) && runtime_jsons_present {
        writeln!(log, "nothing changed since the last start (characters: {})", state["count"])?;
        return Ok(());
    }
    if files.is_empty() && state.is_null() {
        write_list(at, &[], &[], "")?;
        writeln!(log, "no characters")?;
        return Ok(());
    }
    let exe = Exe::load(&at.game.join("game_scarlett_master.exe"))?;
    let mut bad = Vec::new();
    let mut list = read_all(&exe, &files, &mut bad);
    let mut names: Vec<u64> = Vec::new();
    for c in &list {
        names.push(name64(&c.colour_name()));
        names.push(name64(&c.normal_name()));
        if c.shine.is_some() {
            names.push(name64(&c.shine_name()));
        }
    }

    // another mod's files: kept, and built on
    for rel in FILES {
        if at.out(rel).is_file() && !is_ours(&exe, at, rel, &state, &names) && !list.is_empty() {
            writeln!(log, "{rel} is another mod's: kept in loader\\base and built on")?;
            rename(&at.out(rel), &at.base(rel))?;
        }
    }
    let temp = at.loader.join("new");
    let _ = std::fs::remove_dir_all(&temp);
    let mut fault = String::new();
    if !list.is_empty() {
        std::fs::create_dir_all(&temp)?;
        let done = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| build(&exe, at, &list, &temp))).unwrap_or_else(|_| bail!("the game's files aren't as expected"));
        if let Err(e) = done {
            fault = format!("No character was loaded: {e:#}");
            writeln!(log, "{fault}")?;
            list.clear();
        }
    }
    // the lists first: without them the rest is never looked at, so a stop half way leaves a game that starts
    for rel in FILES { if is_ours(&exe, at, rel, &state, &names) { remove(&at.out(rel))? } }
    let mut ours = serde_json::Map::new();
    if list.is_empty() {
        for rel in FILES { if at.base(rel).is_file() && !at.out(rel).exists() { rename(&at.base(rel), &at.out(rel))? } }
    } else {
        for rel in [STORE, COMMON] {
            rename(&temp.join(rel), &at.out(rel))?;
            ours.insert(rel.into(), mark(&at.out(rel)));
        }
    }
    let _ = std::fs::remove_dir_all(&temp);
    write_list(at, &list, &bad, &fault)?;
    for c in &list { writeln!(log, "loaded {} ({}, {:.2} m) from {}", c.name, c.ped(), c.height, c.file)? }
    for (f, why) in &bad { writeln!(log, "left out {f}: {why}")? }
    // after a fault it is tried again at the next start
    let s = json!({ "for": if fault.is_empty() { now } else { Value::Null }, "places": places(), "ours": ours, "count": list.len(),
        "images": if list.is_empty() { state["images"].clone() } else { json!(names) } });
    std::fs::write(&record, serde_json::to_vec_pretty(&s)?)?;
    writeln!(log, "{}{} character{}, {:.1} s", if off { "switched off: " } else { "" }, list.len(), if list.len() == 1 { "" } else { "s" }, started.elapsed().as_secs_f32())?;
    Ok(())
}

fn run() -> Result<()> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let opt = |k: &str| args.iter().position(|a| a == k).and_then(|i| args.get(i + 1)).cloned();
    let line = std::env::var("CUSTOMCHARACTERS_LINE").unwrap_or_default();
    let mods_opt = opt("--mods").map(PathBuf::from);
    let Some(game) = opt("--game").map(PathBuf::from).or_else(|| find_game(&line, mods_opt.as_deref())) else {
        let why = "the game folder wasn't found: open the VicePeds importer, set the game folder in its Settings and save a character again \
                   (it writes Custom Characters\\loader\\game.txt), or put the game folder's path in that file yourself";
        if let (Some("load"), Some(mods)) = (args.first().map(String::as_str), &mods_opt) {
            let loader = mods.join("Custom Characters").join("loader");
            if std::fs::create_dir_all(&loader).is_ok() {  // so that the F3 menu and log.txt say why nothing is loaded
                let _ = std::fs::write(loader.join("log.txt"), format!("CustomCharacters {VERSION}\r\nstopped: {why}\r\n"));
                let _ = std::fs::write(loader.join("list.txt"), format!("!\t\tLoading stopped: {why}\n"));
            }
        }
        bail!("{why}");
    };
    match args.first().map(String::as_str) {
        Some("check") => {
            let exe = Exe::load(&game.join("game_scarlett_master.exe"))?;
            let files: Vec<PathBuf> = args.iter().skip(1).filter(|a| a.to_lowercase().ends_with(".character")).map(PathBuf::from).collect();
            let mut bad = Vec::new();
            for c in read_all(&exe, &files, &mut bad) { println!("{}: {} ({}, {:.2} m), key {:016x}", c.file, c.name, c.ped(), c.height, name64(&c.ped())) }
            for (f, why) in &bad { println!("{f}: {why}") }
            ensure!(bad.is_empty() && !files.is_empty(), "{} of {} files can't be loaded", bad.len(), files.len());
            Ok(())
        }
        Some("load") => {
            let mods = PathBuf::from(opt("--mods").context("--mods is missing")?);
            let folder = mods.join("Custom Characters");
            let at = Place { loader: folder.join("loader"), mods, folder, game };
            std::fs::create_dir_all(&at.loader)?;
            // one at a time: the file is held open for this program alone
            let mut o = std::fs::OpenOptions::new();
            o.create(true).write(true).truncate(false);
            #[cfg(windows)]
            std::os::windows::fs::OpenOptionsExt::share_mode(&mut o, 0);
            let _lock = o.open(at.loader.join("lock")).context("another start of the game is still loading characters")?;
            let mut log = format!("CustomCharacters {VERSION}, game at {}\r\n", at.game.display());
            if !at.mods.join("ViceCel.asi").is_file() {
                let _ = writeln!(log, "WARNING: Required Cel Shading Core mod (ViceCel.asi) is missing from {}", at.mods.display());
            }
            if !at.mods.join("ViceMaterials.dll").is_file() || !at.mods.join("ViceMaterials.asi").is_file() {
                let _ = writeln!(log, "NOTE: ViceMaterials.dll / ViceMaterials.asi not found in {} (VicePeds will use its built-in .character reader)", at.mods.display());
            }
            let r = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| load(&at, &mut log))).unwrap_or_else(|_| bail!("it stopped without a reason"));
            if let Err(e) = &r {
                let _ = writeln!(log, "stopped: {e:#}");
                if let Err(e) = withdraw(&at) { let _ = writeln!(log, "and the files of the last time are still there: {e:#}"); }
                let _ = write_list(&at, &[], &[], &format!("Loading stopped: {e:#}"));
            }
            print!("{log}");
            std::fs::write(at.loader.join("log.txt"), log)?;
            r
        }
        _ => bail!("usage: CustomCharacters load --mods <folder> [--game <folder>] | check [--game <folder>] <file.character> ..."),
    }
}

fn main() {
    std::panic::set_hook(Box::new(|_| {})); // reported as the file's or the run's fault instead
    if let Err(e) = run() {
        eprintln!("{e:#}");
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn summarize_materials_captures_alpha_sss_emissive_cel() {
        let raw = json!({
            "Skin": { "preset": "cel_skin", "shadingModel": "hybrid", "specular": 0.62, "clearcoat": 0.35, "aoStrength": 0.85, "subsurface": 0.65, "sssRadius": 0.55, "sssTint": [1.0, 0.36, 0.22], "celEnabled": true, "celBands": 3.0, "celRim": 0.55, "celOutline": 0.45, "celRimColor": [0.95, 0.88, 1.0], "celOutlineColor": [0.12, 0.08, 0.16] },
            "Hair": { "preset": "cel_hair", "alphaMode": "MASK", "alphaCutoff": 0.45, "celEnabled": true, "celBands": 3.0 },
            "Visor": { "preset": "emissive", "emissive": 2.4, "emissiveColor": [0.1, 0.9, 1.0] }
        });
        let s = summarize_materials(raw.as_object().unwrap());
        assert_eq!(s["shadingModel"], "hybrid");
        assert!((s["pbrSpecular"].as_f64().unwrap() - 0.62).abs() < 1e-6);
        assert!((s["clearcoat"].as_f64().unwrap() - 0.35).abs() < 1e-6);
        assert!((s["aoStrength"].as_f64().unwrap() - 0.85).abs() < 1e-6);
        assert_eq!(s["hasAlpha"], true);
        assert_eq!(s["alphaMode"], "MASK");
        assert_eq!(s["hasSss"], true);
        assert!((s["sssStrength"].as_f64().unwrap() - 0.65).abs() < 1e-6);
        assert_eq!(s["hasEmissive"], true);
        assert!((s["emissiveScale"].as_f64().unwrap() - 2.4).abs() < 1e-6);
        assert_eq!(s["hasCel"], true);
        assert!((s["celRim"].as_f64().unwrap() - 0.55).abs() < 1e-6);
        assert_eq!(s["celRimColor"], json!([0.95, 0.88, 1.0]));
        assert_eq!(s["celOutlineColor"], json!([0.12, 0.08, 0.16]));
    }
}
