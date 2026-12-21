//! The game's list files (PSIN, .zmt): the few of them a new character has to be named in.
//! Worked out from the game's own files, and checked against them.
use anyhow::{ensure, Context, Result};
use std::collections::BTreeMap;
use vicerpf_core::hash::{joaat, name64};

pub fn r32(b: &[u8], o: usize) -> Result<u32> {
    Ok(u32::from_le_bytes(b.get(o..o.wrapping_add(4)).context("a list is cut short")?.try_into().unwrap()))
}
pub fn r64(b: &[u8], o: usize) -> Result<u64> {
    Ok(u64::from_le_bytes(b.get(o..o.wrapping_add(8)).context("a list is cut short")?.try_into().unwrap()))
}
fn be32(b: &[u8], o: usize) -> Result<u32> { Ok(r32(b, o)?.swap_bytes()) }
pub fn w32(b: &mut [u8], o: usize, v: u32) { b[o..o + 4].copy_from_slice(&v.to_le_bytes()) }
pub fn w64(b: &mut [u8], o: usize, v: u64) { b[o..o + 8].copy_from_slice(&v.to_le_bytes()) }

/// The last place `what` is at.
fn rfind(b: &[u8], what: &[u8]) -> Result<usize> {
    b.windows(what.len()).rposition(|w| w == what).with_context(|| format!("a list has no {} part", String::from_utf8_lossy(what)))
}

/// The checksum part: the file's length and its joaat over signed bytes, taken with both set to 0.
fn chks(b: &mut [u8]) -> Result<()> {
    let i = rfind(b, b"CHKS")?;
    ensure!(i + 16 <= b.len(), "a list is cut short");
    b[i + 8..i + 16].fill(0);
    let mut h = 0x3FAC_7125u32;
    for &c in b.iter() {
        h = h.wrapping_add(c as i8 as i32 as u32);
        h = h.wrapping_add(h << 10);
        h ^= h >> 6;
    }
    h = h.wrapping_add(h << 3);
    h ^= h >> 11;
    h = h.wrapping_add(h << 15);
    let n = b.len() as u32;
    b[i + 8..i + 12].copy_from_slice(&n.to_be_bytes());
    b[i + 12..i + 16].copy_from_slice(&h.to_be_bytes());
    Ok(())
}

#[derive(Clone, Copy)]
struct Block { ty: u32, at: usize, size: usize, size_at: usize }

/// The file's blocks (a reference names them from 1) and where the last one ends.
fn blocks(b: &[u8]) -> Result<(Vec<Block>, usize)> {
    ensure!(b.starts_with(b"PSIN"), "not a list of the kind expected");
    let (mut o, mut out) = (8, Vec::new());
    while b.get(o + 8..o + 16) == Some(&[0xAA; 8]) {
        out.push(Block { ty: r32(b, o)?, at: 0, size: r32(b, o + 4)? as usize, size_at: o + 4 });
        o += 16;
    }
    let mut at = o.next_multiple_of(16);
    for k in &mut out {
        k.at = at;
        at = (at + k.size).next_multiple_of(16);
    }
    ensure!(at <= b.len() && !out.is_empty(), "a list's blocks pass its end");
    Ok((out, at))
}
/// Where in the file a reference points: block in the low 20 bits, offset above.
fn place(bl: &[Block], r: u64) -> Result<usize> {
    let k = bl.get(((r & 0xFFFFF) as usize).wrapping_sub(1)).context("a list points to a block it doesn't have")?;
    let off = ((r >> 20) & ((1 << 36) - 1)) as usize;
    ensure!(off <= k.size, "a list points past a block's end");
    Ok(k.at + off)
}

// ---------- kitped_definitions: which outfits each person has ----------
const TAB: usize = 0x50;
const SLOTS: usize = 4096;

/// Gives NEW a copy of SRC's outfit list in which the outfit FROM is TO. The whole list is ours: the game holds one.
pub fn add_outfits(b: &mut Vec<u8>, new: &str, src: &str, from: u32, to: u32) -> Result<()> {
    ensure!(b.len() > TAB + SLOTS * 24, "the outfit list is cut short");
    let slot = |b: &[u8], key: u32| -> Result<Option<usize>> {
        let mut i = key as usize & (SLOTS - 1);
        for _ in 0..SLOTS {
            let (k, n) = (r32(b, TAB + i * 24)?, r32(b, TAB + i * 24 + 8)?);
            if k == key { return Ok(Some(TAB + i * 24)) }
            if k == 0 && n == 0 { return Ok(None) }
            i = (i + 1) & (SLOTS - 1);
        }
        Ok(None)
    };
    ensure!(slot(b, joaat(new))?.is_none(), "{new} is in the outfit list already");
    let at = slot(b, joaat(src))?.with_context(|| format!("{src} isn't in the outfit list"))?;
    let (n, r) = (r32(b, at + 8)?, r64(b, at + 16)?);
    let (bl, end) = blocks(b)?;
    let from_at = place(&bl, r)?;
    let mut data = b.get(from_at..from_at + 32 * n as usize).context("the outfit list is cut short")?.to_vec();
    let mine: Vec<usize> = (0..n as usize).filter(|j| r32(&data, 32 * j + 4).ok() == Some(from)).collect();
    ensure!(mine.len() == 1, "{src}'s outfits aren't the ones expected");
    w32(&mut data, 32 * mine[0] + 4, to);
    let last = *bl.last().unwrap();
    ensure!(last.at + last.size == end && be32(b, 4)? as usize == end && last.size + data.len() <= 0x100000, "the outfit list has no room");
    w32(b, last.size_at, (last.size + data.len()) as u32);
    b[4..8].copy_from_slice(&((end + data.len()) as u32).to_be_bytes());
    b.splice(end..end, data);
    let mut i = joaat(new) as usize & (SLOTS - 1);
    while r32(b, TAB + i * 24)? != 0 || r32(b, TAB + i * 24 + 8)? != 0 { i = (i + 1) & (SLOTS - 1) }
    let e = TAB + i * 24;
    w32(b, e, joaat(new));
    w32(b, e + 4, 0);
    w32(b, e + 8, n);
    w32(b, e + 12, n);
    w64(b, e + 16, bl.len() as u64 | (last.size as u64) << 20 | r >> 56 << 56);
    let root = bl.get(1).context("the outfit list has no root")?.at;
    let count = r32(b, root + 4)?;
    ensure!(r32(b, root)? as usize == SLOTS && (count as usize) < SLOTS * 9 / 10, "the outfit list is full");
    w32(b, root + 4, count + 1);
    Ok(())
}
pub fn finish(b: &mut [u8]) -> Result<()> { chks(b) }

// ---------- metapeds: who there is ----------
const REC: usize = 384;
const AT: usize = 0x40;

pub fn people(b: &[u8]) -> Result<BTreeMap<u32, usize>> {
    let n = r32(b, 0x38)? as usize & 0xFFFF;
    (0..n).map(|i| Ok((r32(b, AT + i * REC + 8)?, AT + i * REC))).collect()
}
/// A list with only NEW [(name, its body's name, whose record it is a copy of)] in it.
pub fn new_people(b: &[u8], new: &[(String, String, &str)]) -> Result<Vec<u8>> {
    let (have, end) = (people(b)?, be32(b, 4)? as usize);
    let mut out = b[..AT].to_vec();
    for (name, body, src) in new {
        let at = *have.get(&joaat(src)).with_context(|| format!("{src} isn't in the list of people"))?;
        let rec = b.get(at..at + REC).context("the list of people is cut short")?;
        ensure!(!have.contains_key(&joaat(name)), "the game has someone named {name}");
        let mut r = rec.to_vec();
        w64(&mut r, 0, name64(name));
        w32(&mut r, 8, joaat(name));
        w32(&mut r, 12, joaat(name));
        w64(&mut r, 16, name64(body));
        out.extend(r);
    }
    let n = new.len() as u16;
    let len = out.len() as u32;
    out[4..8].copy_from_slice(&len.to_be_bytes());
    w32(&mut out, 0x1C, len - AT as u32);
    out[0x38..0x3A].copy_from_slice(&n.to_le_bytes());
    out[0x3A..0x3C].copy_from_slice(&n.to_le_bytes());
    out.extend(b.get(end..).context("the list of people is cut short")?);
    chks(&mut out)?;
    Ok(out)
}

// ---------- parts lists: model pieces and images ----------
struct Parts<'a> { b: &'a [u8], bl: Vec<Block>, root: usize }
impl<'a> Parts<'a> {
    fn new(b: &'a [u8]) -> Result<Self> {
        let (bl, _) = blocks(b)?;
        let root = place(&bl, r64(b, rfind(b, b"0DRP")? + 16)?)?;
        Ok(Parts { b, bl, root })
    }
    /// The entry KEY of map T, whose entries are SIZE bytes.
    fn get(&self, t: usize, size: usize, key: u64) -> Result<Vec<u8>> {
        let (g, at) = (r32(self.b, self.root + 16 * t)? as usize, place(&self.bl, r64(self.b, self.root + 16 * t + 8)?)?);
        ensure!(g.is_power_of_two(), "a parts list has an unexpected layout");
        let step = 16 + 16 * size;
        let first = (key >> 7) as usize & (g - 1);
        for k in 0..g {  // a full group's entries go on in the next one
            let p = at + ((first + k) & (g - 1)) * step;
            let group = self.b.get(p..p + step).context("a parts list is cut short")?;
            for i in 0..16 {
                let e = &group[16 + i * size..16 + (i + 1) * size];
                if group[i] as u64 == key & 0x7F && r64(e, 0)? == key { return Ok(e.to_vec()) }
            }
            if group[..16].iter().any(|&x| x >= 0x80) { break }
        }
        anyhow::bail!("{key:016x} isn't in the game's parts list")
    }
}
/// The groups that hold ES: 2 of them, or as many more as keep every one at most half full.
fn groups(es: &BTreeMap<u64, Vec<u8>>, size: usize) -> Result<(u32, Vec<u8>)> {
    let mut g = 2usize;
    let here = |g: usize, j: usize| es.iter().filter(move |(k, _)| (**k >> 7) as usize & (g - 1) == j);
    while (0..g).any(|j| here(g, j).count() > 8) {
        g *= 2;
        ensure!(g <= 1 << 16, "too many parts");
    }
    let mut out = Vec::new();
    for j in 0..g {
        let (mut tags, mut slots) = (vec![0x80u8; 16], vec![0u8; 16 * size]);
        for (i, (k, e)) in here(g, j).enumerate() {
            tags[i] = (k & 0x7F) as u8;
            slots[i * size..(i + 1) * size].copy_from_slice(e);
        }
        out.extend(tags);
        out.extend(slots);
    }
    Ok((g as u32, out))
}
/// A file of the blocks BL, the five maps and SRC's schema.
fn assemble(src: &[u8], mut bl: Vec<(u32, Vec<u8>)>, maps: &[(usize, u32, u32, u64)]) -> Result<Vec<u8>> {
    let mut root = vec![0u8; 0x50];
    for &(i, g, c, r) in maps {
        w32(&mut root, 16 * i, g);
        w32(&mut root, 16 * i + 4, c);
        w64(&mut root, 16 * i + 8, r);
    }
    bl.push((0x1EDE_E47E, root));
    let mut out = b"PSIN\0\0\0\0".to_vec();
    for (t, d) in &bl {
        out.extend(t.to_le_bytes());
        out.extend((d.len() as u32).to_le_bytes());
        out.extend([0xAA; 8]);
    }
    let pad = |out: &mut Vec<u8>| out.resize(out.len().next_multiple_of(16), 0x70);
    for (_, d) in &bl {
        pad(&mut out);
        out.extend(d);
    }
    pad(&mut out);
    let len = out.len() as u32;
    out[4..8].copy_from_slice(&len.to_be_bytes());
    let mut tail = src.get(be32(src, 4)? as usize..).context("a parts list is cut short")?.to_vec();
    let i = rfind(&tail, b"0DRP")?;
    ensure!(i + 0x3E <= tail.len(), "a parts list is cut short");
    w64(&mut tail, i + 16, bl.len() as u64);
    tail[i + 0x3C..i + 0x3E].copy_from_slice(&(bl.len() as u16).to_le_bytes());
    out.extend(tail);
    chks(&mut out)?;
    Ok(out)
}
/// Model pieces NEW [(name, the game's piece it is a copy of)].
pub fn pieces(src: &[u8], new: &[(String, &str)]) -> Result<Vec<u8>> {
    let p = Parts::new(src)?;
    let mut types = [0, 0];
    let (mut es, mut items, mut words) = (BTreeMap::new(), Vec::new(), Vec::new());
    for (name, old) in new {
        let like = p.get(0, 0x40, name64(old))?;
        let (r, n) = (r64(&like, 16)?, u16::from_le_bytes(like[24..26].try_into().unwrap()) as usize);
        ensure!(r64(&like, 0x28)? == name64(&format!("{old}+lo")) && r64(&like, 0x30)? == name64(&format!("{old}+hi")), "the game's own piece isn't as expected");
        let at = place(&p.bl, r)?;
        let ty = p.bl[(r & 0xFFFFF) as usize - 1].ty;
        ensure!(types[0] == 0 || types[0] == ty, "the game's pieces aren't laid out alike");
        types[0] = ty;
        let mut e = like.clone();
        let mut own = src.get(at..at + 24 * n).context("a parts list is cut short")?.to_vec();
        for i in 0..n {
            let (c, r) = (r32(&own, 24 * i + 8)? as usize, r64(&own, 24 * i + 16)?);
            let a = place(&p.bl, r)?;
            let ty = p.bl[(r & 0xFFFFF) as usize - 1].ty;
            ensure!(types[1] == 0 || types[1] == ty, "the game's pieces aren't laid out alike");
            types[1] = ty;
            w64(&mut own, 24 * i + 16, 3 | (words.len() as u64) << 20);
            words.extend(src.get(a..a + 4 * c).context("a parts list is cut short")?);
        }
        w64(&mut e, 0, name64(name));
        w64(&mut e, 16, 2 | (items.len() as u64) << 20);
        items.extend(own);
        w64(&mut e, 0x20, name64(name));
        w64(&mut e, 0x28, name64(&format!("{name}+lo")));
        w64(&mut e, 0x30, name64(&format!("{name}+hi")));
        es.insert(name64(name), e);
    }
    ensure!(es.len() == new.len() && types[1] != 0, "two pieces share a name");
    let (g, t) = groups(&es, 0x40)?;
    assemble(src, vec![(0x101, t), (types[0], items), (types[1], words)], &[(0, g, new.len() as u32, 1)])
}
/// Images: NEW [(colour's name, normal's name, optional shine's name, average colour)], copies of COLOUR, NORMAL, and optional SHINE.
pub fn images_with_shine(
    src: &[u8],
    colour: u64,
    normal: u64,
    shine: u64,
    new: &[(String, String, Option<String>, [u8; 3])],
) -> Result<Vec<u8>> {
    let p = Parts::new(src)?;
    let (mut blob, mut maps) = (Vec::new(), Vec::new());
    for (m, old) in [(1usize, colour), (2, normal)] {
        let like = p.get(m, 0x60, old)?;
        ensure!([0x10, 0x30, 0x48].iter().all(|&o| r64(&like, o).ok() == Some(0)), "the game's own image isn't as expected");
        let mut es = BTreeMap::new();
        for (c, n, _, mean) in new {
            let key = name64(if m == 1 { c } else { n });
            let mut e = like.clone();
            w64(&mut e, 0, key);
            w64(&mut e, 0x20, key);
            if m == 1 { e[0x58..0x5C].copy_from_slice(&[mean[0], mean[1], mean[2], 0xFF]) }
            es.insert(key, e);
        }
        let (g, t) = groups(&es, 0x60)?;
        maps.push((m, g, es.len() as u32, 1 | (blob.len() as u64) << 20));
        blob.extend(t);
    }
    let shines: Vec<&str> = new.iter().filter_map(|(_, _, s, _)| s.as_deref()).collect();
    if !shines.is_empty() {
        // Locate whichever remaining map (0, 3, or 4) holds the game's shine descriptor.
        if let Some((m, like)) = [3usize, 4, 0].into_iter().find_map(|m| p.get(m, 0x60, shine).ok().map(|e| (m, e))) {
            if [0x10, 0x30, 0x48].iter().all(|&o| r64(&like, o).ok() == Some(0)) {
                let mut es = BTreeMap::new();
                for s in shines {
                    let key = name64(s);
                    let mut e = like.clone();
                    w64(&mut e, 0, key);
                    w64(&mut e, 0x20, key);
                    es.insert(key, e);
                }
                let (g, t) = groups(&es, 0x60)?;
                maps.push((m, g, es.len() as u32, 1 | (blob.len() as u64) << 20));
                blob.extend(t);
            }
        }
    }
    assemble(src, vec![(0x101, blob)], &maps)
}
