//! A .character file: one new person for the game, made by the importer (tools/characters/make.py).
//!   "GTA6CHAR", u32 format, u32 length of the JSON, the JSON, then from the next multiple of 16 its parts:
//!   model (.rpf with the three model files), body (.rpf with the skeleton), outfit (.rpf with the .zkit), colour and
//!   normal (images, see store.rs), and from VicePeds 1.0.4 on source (the importer's .glb, which places.py builds into
//!   Jason's or Lucia's place). The JSON gives each part's place, length and SHA-256.
//! Every name in the game's files comes from the id, so two files with one id can't both be loaded.
use crate::store::Image;
use anyhow::{bail, ensure, Context, Result};
use sha2::{Digest, Sha256};
use std::path::Path;
use std::sync::Arc;
use vicerpf_core::exe::Exe;
use vicerpf_core::hash::{joaat, name64};
use vicerpf_core::rpf::{Archive, Source};

pub const FORMAT: u32 = 1; // a man's file
pub const FORMAT_WOMAN: u32 = 2; // a woman's: built on Lucia's skeleton, so loaders from before women refuse it
const LARGEST: u64 = 512 << 20;

pub struct Character {
    pub file: String,
    pub name: String,
    pub id: String,
    pub height: f64,
    pub female: bool,
    pub source: bool, // carries the importer's .glb
    pub mean: [u8; 3],
    pub model: Vec<u8>,
    pub fphead: Option<Vec<u8>>,
    pub body: Vec<u8>,
    pub outfit: Vec<u8>,
    pub colour: Image,
    pub normal: Image,
    pub shine: Option<Image>,
    pub matmask: Option<Vec<u8>>,
    pub emissive: Option<Vec<u8>>,
    pub physics: serde_json::Value,
    pub rig: serde_json::Value,
    pub facial: serde_json::Value,
    pub materials: serde_json::Value,
    pub first_person: serde_json::Value,
    pub ik: serde_json::Value,
}
impl Character {
    pub fn ped(&self) -> String { format!("csw_{}_10", self.id) }
    pub fn piece(&self) -> String { format!("csw_{}_piece", self.id) }
    pub fn fphead_piece(&self) -> String { format!("csw_{}_fphead", self.id) }
    pub fn colour_name(&self) -> String { format!("csw_{}_colour", self.id) }
    pub fn normal_name(&self) -> String { format!("csw_{}_normal", self.id) }
    pub fn shine_name(&self) -> String { format!("csw_{}_shine", self.id) }
    pub fn body_name(&self) -> String { body_name(&self.id, self.female) }
    /// The game's piece the model was built as, and whose place in the list of people a new one's is a copy of.
    pub fn like_piece(&self) -> &'static str { if self.female { crate::PIECE_WOMAN } else { crate::PIECE } }
    pub fn like_person(&self) -> &'static str { if self.female { crate::LIKE_WOMAN } else { crate::LIKE } }
    pub fn outfit_id(&self) -> u32 { joaat(&format!("{}_56E21FF9", self.ped())) }
}
/// The skeleton file holds its own name as text, so it has to be as long as the game's: 21 characters for a man's
/// (ambient_malebodyalien), 16 for a woman's (ambient_femalebb).
pub fn body_name(id: &str, female: bool) -> String {
    let start: String = format!("csw_{id}________").chars().take(if female { 7 } else { 12 }).collect();
    format!("{start}_{:08x}", joaat(id))
}

pub struct Memory(pub Vec<u8>);
impl Source for Memory {
    fn read_at(&self, off: u64, len: usize) -> Result<Vec<u8>> {
        let off = usize::try_from(off)?;
        Ok(self.0.get(off..off.checked_add(len).context("past the end")?).context("past the end")?.to_vec())
    }
}

/// A part that is an archive: it opens, every entry decodes, and it holds exactly WANT [(name, extension)].
fn archive(exe: &Exe, bytes: &[u8], want: &[(String, &str)]) -> Result<()> {
    let a = Archive::open_source(exe, Arc::new(Memory(bytes.to_vec())), Path::new(""), 0, bytes.len() as u64, "part".into())?;
    ensure!(a.entries.len() == want.len(), "it holds {} files, not {}", a.entries.len(), want.len());
    for (name, ext) in want {
        let e = a.entries.iter().find(|e| e.name == name64(name) && e.ty.and_then(|t| exe.ext(t)) == Some(*ext)).with_context(|| format!("{name}.{ext} is missing"))?;
        a.read(exe, e)?;
    }
    Ok(())
}

/// Parses the GTA6CHAR header and JSON metadata without opening game archives (also used in unit tests).
pub fn parse_header(b: &[u8]) -> Result<(u32, serde_json::Value, usize)> {
    let u = |o: usize| b.get(o..o + 4).map(|x| u32::from_le_bytes(x.try_into().unwrap()));
    ensure!(b.starts_with(b"GTA6CHAR"), "it isn't a character file");
    let format = u(8).context("it is cut short")?;
    if format != FORMAT && format != FORMAT_WOMAN {
        bail!("it was made for another version (format {format}): update VicePeds, or save it again with the importer")
    }
    let n = u(12).context("it is cut short")? as usize;
    let json: serde_json::Value = serde_json::from_slice(b.get(16..16usize.saturating_add(n)).context("it is cut short")?)
        .context("its description isn't readable")?;
    let start = (16 + n).next_multiple_of(16);
    Ok((format, json, start))
}

pub fn extract_part(b: &[u8], json: &serde_json::Value, start: usize, what: &str) -> Result<Vec<u8>> {
    let p = &json["parts"][what];
    let (at, len) = (
        p[0].as_u64().with_context(|| format!("it has no {what}"))?,
        p[1].as_u64().with_context(|| format!("it has no {what}"))?,
    );
    let at = start.checked_add(usize::try_from(at)?).context("it is damaged")?;
    let d = b.get(at..at.checked_add(usize::try_from(len)?).context("it is damaged")?).context("it is cut short")?;
    let sum: String = Sha256::digest(d).iter().map(|x| format!("{x:02x}")).collect();
    ensure!(p[2].as_str() == Some(&sum), "it is damaged (its {what})");
    Ok(d.to_vec())
}

pub fn read(exe: &Exe, path: &Path) -> Result<Character> {
    let file = path.file_name().unwrap_or_default().to_string_lossy().into_owned();
    ensure!(std::fs::metadata(path)?.len() <= LARGEST, "it is too large to be a character");
    let b = std::fs::read(path)?;
    let (format, json, start) = parse_header(&b)?;
    let id = json["id"].as_str().context("it has no id")?.to_string();
    ensure!((1..=32).contains(&id.len()) && id.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == b'_'), "its id isn't valid");
    let name: String = json["name"].as_str().unwrap_or(&id).chars().filter(|c| !c.is_control()).take(60).collect();
    let part = |what: &str| extract_part(&b, &json, start, what);
    let mut mean = [0u8; 3];
    for (i, m) in mean.iter_mut().enumerate() { *m = json["mean"][i].as_u64().unwrap_or(128).min(255) as u8 }
    let female = json["body"].as_str() == Some("female");
    ensure!(female == (format == FORMAT_WOMAN), "its description doesn't match its format");
    let height = json["height"].as_f64().filter(|h| (0.05..=100.0).contains(h)).unwrap_or(0.0);
    let source = json["parts"]["source"].is_array();
    let fphead = if json["parts"]["fphead"].is_array() {
        Some(part("fphead")?)
    } else {
        None
    };
    let shine = if json["parts"]["shine"].is_array() {
        Some(Image::parse(&part("shine")?)?)
    } else {
        None
    };
    let matmask = if json["parts"]["matmask"].is_array() {
        Some(part("matmask")?)
    } else {
        None
    };
    let emissive = if json["parts"]["emissive"].is_array() {
        Some(part("emissive")?)
    } else {
        None
    };
    let physics = json.get("physics").cloned().unwrap_or(serde_json::Value::Null);
    let rig = json.get("rig").cloned().unwrap_or(serde_json::Value::Null);
    let facial = json.get("facial").cloned().unwrap_or(serde_json::Value::Null);
    let materials = json.get("materials").cloned().unwrap_or(serde_json::Value::Null);
    let first_person = json.get("firstPerson").cloned().unwrap_or(serde_json::Value::Null);
    let ik = json.get("ik").cloned().unwrap_or(serde_json::Value::Null);
    let c = Character {
        file, name, height, female, source, mean,
        model: part("model")?, fphead, body: part("body")?, outfit: part("outfit")?,
        colour: Image::parse(&part("colour")?)?, normal: Image::parse(&part("normal")?)?,
        shine, matmask, emissive, physics, rig, facial, materials, first_person, ik, id,
    };
    let p = c.piece();
    archive(exe, &c.model, &[(p.clone(), "zdd"), (format!("{p}+hi"), "zdd"), (format!("{p}+lo"), "zdd")]).context("its model")?;
    if let Some(fph) = &c.fphead {
        let fh = c.fphead_piece();
        archive(exe, fph, &[(fh.clone(), "zdd"), (format!("{fh}+hi"), "zdd"), (format!("{fh}+lo"), "zdd")]).context("its first-person head model")?;
    }
    archive(exe, &c.body, &[(c.body_name(), "zft")]).context("its skeleton")?;
    archive(exe, &c.outfit, &[(c.ped(), "zkit")]).context("its outfit")?;
    Ok(c)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn make_img1() -> Vec<u8> {
        let mut out = Vec::new();
        out.extend_from_slice(b"IMG1");
        for w in [1u32, 2, 3, 4, 1, 1, 0] {
            out.extend_from_slice(&w.to_le_bytes());
        }
        // One chunk: page=0, offset=0, codec=0, padding=0
        for q in [0u64, 0, 0, 0] {
            out.extend_from_slice(&q.to_le_bytes());
        }
        out.extend_from_slice(&vec![0xABu8; 256]);
        out
    }

    fn build_char_blob(format: u32, mut meta: serde_json::Value, blobs: &[(&str, Vec<u8>)]) -> Vec<u8> {
        let mut data = Vec::new();
        let mut parts = serde_json::Map::new();
        for (k, d) in blobs {
            while data.len() % 16 != 0 { data.push(0); }
            let sum: String = Sha256::digest(d).iter().map(|x| format!("{x:02x}")).collect();
            parts.insert((*k).into(), json!([data.len(), d.len(), sum]));
            data.extend_from_slice(d);
        }
        meta["parts"] = serde_json::Value::Object(parts);
        let head_json = serde_json::to_vec(&meta).unwrap();
        let mut out = b"GTA6CHAR".to_vec();
        out.extend_from_slice(&format.to_le_bytes());
        out.extend_from_slice(&(head_json.len() as u32).to_le_bytes());
        out.extend_from_slice(&head_json);
        while out.len() % 16 != 0 { out.push(0); }
        out.extend_from_slice(&data);
        out
    }

    #[test]
    fn v1_character_without_optional_fields_parses() {
        let img = make_img1();
        let raw = build_char_blob(
            FORMAT,
            json!({"id": "hero", "name": "Hero", "body": "male", "height": 1.82, "mean": [120, 90, 80]}),
            &[("colour", img.clone()), ("normal", img)],
        );
        let (fmt, meta, start) = parse_header(&raw).unwrap();
        assert_eq!(fmt, FORMAT);
        assert!(meta["parts"]["shine"].is_null());
        assert!(meta["parts"]["fphead"].is_null());
        assert!(meta.get("physics").is_none());
        assert!(Image::parse(&extract_part(&raw, &meta, start, "colour").unwrap()).is_ok());
    }

    #[test]
    fn v2_character_with_shine_fphead_physics_facial_materials_parses() {
        let img = make_img1();
        let fake_fphead = vec![0x5Au8; 64];
        let raw = build_char_blob(
            FORMAT_WOMAN,
            json!({
                "id": "valkyrie",
                "name": "Valkyrie",
                "body": "female",
                "height": 1.72,
                "mean": [200, 180, 170],
                "physics": [{"bone": "Ponytail_Root", "stiffness": 18.0, "damping": 0.4}],
                "facial": {"hasFacial": true, "arkitCount": 52, "jaw": "FB_Jaw", "eyeL": "FB_L_Eyeball", "eyeR": "FB_R_Eyeball"},
                "materials": {"Armor": {"preset": "metal", "roughness": 0.25, "metalness": 0.95, "emissive": 0.0}},
                "firstPerson": {"enabled": true, "fpLayer": "eyewear", "eyeY": 1.61, "headTris": 2400, "bodyTris": 9200, "hasFpHead": true},
                "ik": {"handGripOffsetMm": [4, 0, -2], "handScale": 1.05, "footSoleOffsetCm": 0.5}
            }),
            &[("colour", img.clone()), ("normal", img.clone()), ("shine", img), ("fphead", fake_fphead.clone())],
        );
        let (fmt, meta, start) = parse_header(&raw).unwrap();
        assert_eq!(fmt, FORMAT_WOMAN);
        assert!(meta["parts"]["shine"].is_array());
        assert!(meta["parts"]["fphead"].is_array());
        assert_eq!(extract_part(&raw, &meta, start, "fphead").unwrap(), fake_fphead);
        assert_eq!(meta["physics"][0]["bone"], "Ponytail_Root");
        assert_eq!(meta["facial"]["jaw"], "FB_Jaw");
        assert_eq!(meta["facial"]["arkitCount"], 52);
        assert_eq!(meta["materials"]["Armor"]["preset"], "metal");
        assert_eq!(meta["firstPerson"]["enabled"], true);
        assert_eq!(meta["firstPerson"]["fpLayer"], "eyewear");
        assert_eq!(meta["ik"]["footSoleOffsetCm"], 0.5);
        let shine_img = Image::parse(&extract_part(&raw, &meta, start, "shine").unwrap()).unwrap();
        assert_eq!(shine_img.pages, 1);
        assert_eq!(body_name("valkyrie", true).len(), 16);
        assert_eq!(body_name("valkyrie", false).len(), 21);
    }

    #[test]
    fn v3_vicecloth_and_hybrid_pbr_cel_character_parses() {
        let img = make_img1();
        let raw = build_char_blob(
            FORMAT_WOMAN,
            json!({
                "id": "celestia",
                "name": "Celestia",
                "body": "female",
                "height": 1.68,
                "mean": [210, 195, 220],
                "physics": {
                    "version": 3,
                    "mode": "advanced",
                    "components": [
                        {
                            "id": "vc_skirt",
                            "name": "Skirt Mesh Cloth",
                            "simType": "mesh_cloth",
                            "proxyNodes": [
                                {"index": 0, "bone": "MH_L_Hip", "driverBone": "SKEL_Pelvis", "isFixed": false, "depth": 0.5}
                            ],
                            "distanceEdges": [[0, 1, 0.08]],
                            "tetherRoots": [[0, 1, 0.12]]
                        }
                    ],
                    "bones": [{"bone": "MH_L_Hip", "stiffness": 14.0, "damping": 0.25}],
                    "colliders": [{"type": "capsule", "bone": "SKEL_L_Thigh", "radius": 0.098, "radiusEnd": 0.072, "bound": "outside"}]
                },
                "materials": {
                    "shadingModel": "hybrid",
                    "pbrSpecular": 0.65,
                    "aoStrength": 0.9,
                    "clearcoat": 0.4,
                    "hasCel": true,
                    "celRimColor": [0.95, 0.88, 1.0],
                    "celOutlineColor": [0.08, 0.04, 0.12]
                }
            }),
            &[("colour", img.clone()), ("normal", img.clone()), ("shine", img)],
        );
        let (fmt, meta, _start) = parse_header(&raw).unwrap();
        assert_eq!(fmt, FORMAT_WOMAN);
        assert_eq!(meta["physics"]["version"], 3);
        assert_eq!(meta["physics"]["components"][0]["simType"], "mesh_cloth");
        assert_eq!(meta["physics"]["colliders"][0]["radiusEnd"], 0.072);
        assert_eq!(meta["materials"]["shadingModel"], "hybrid");
        assert_eq!(meta["materials"]["clearcoat"], 0.4);
    }
}
