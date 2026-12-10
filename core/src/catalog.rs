//! Preserving OMGAUDIO catalog reader, incremental appender, safe track deleter,
//! sidecar cleaner, and SHA-256 backup/verify engine for Sony NW-E407.

use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};

use crate::crypto::{hex_encode, sha256_bytes};
use crate::oma::{
    build_mp3_oma, build_openmg_atrac_oma, describe_codec, parse_mp3_44100,
    parse_unprotected_atrac_oma, verify_oma_firmware_rules, TrackMeta,
};

#[derive(Clone, Debug)]
pub struct TrackEntry {
    pub slot: u16,
    pub filename: String,
    pub file_exists: bool,
    pub file_bytes: u64,
    pub enc_id: u32,
    pub codec_name: String,
    pub bitrate_kbps: u32,
    pub duration_ms: u32,
    pub title: String,
    pub artist: String,
    pub album: String,
    pub genre: String,
    pub group_id: u16,
}

#[derive(Clone, Debug)]
pub struct LibrarySummary {
    pub omgaudio_path: PathBuf,
    pub active_tracks: usize,
    pub physical_capacity: usize,
    pub total_duration_ms: u64,
    pub total_audio_bytes: u64,
    pub has_ekb_1d: bool,
    pub has_srcidlst: bool,
    pub sidecar_count: usize,
    pub tracks: Vec<TrackEntry>,
}

pub enum AppendInput {
    AtracOma { path: PathBuf, meta: TrackMeta },
    Mp3File { path: PathBuf, meta: TrackMeta, unit_key_4b: [u8; 4], allow_vbr: bool },
}

#[derive(Clone, Debug)]
pub struct AppendedTrack {
    pub slot: u16,
    pub filename: String,
    pub codec_name: String,
    pub bitrate_kbps: u32,
    pub duration_ms: u32,
    pub file_bytes: u64,
    pub title: String,
}

fn find_class_offsets(buf: &[u8]) -> Result<Vec<([u8; 4], usize, usize)>, String> {
    if buf.len() < 16 {
        return Err("Catalog table shorter than 16-byte header".into());
    }
    let ncls = buf[8] as usize;
    if 16 + ncls * 16 > buf.len() {
        return Err(format!("Catalog header declares {ncls} classes beyond EOF"));
    }
    let mut out = Vec::with_capacity(ncls);
    for i in 0..ncls {
        let off = 16 + i * 16;
        let tag: [u8; 4] = buf[off..off + 4].try_into().unwrap();
        let coff = u32::from_be_bytes(buf[off + 4..off + 8].try_into().unwrap()) as usize;
        let clen = u32::from_be_bytes(buf[off + 8..off + 12].try_into().unwrap()) as usize;
        out.push((tag, coff, clen));
    }
    Ok(out)
}

fn read_tag_cell(cell: &[u8]) -> String {
    if cell.len() < 6 {
        return String::new();
    }
    let enc = cell[5];
    let payload = &cell[6..];
    if enc == 0x02 {
        let mut units = Vec::new();
        for pair in payload.chunks_exact(2) {
            let u = u16::from_be_bytes([pair[0], pair[1]]);
            if u == 0 {
                break;
            }
            units.push(u);
        }
        String::from_utf16_lossy(&units)
    } else {
        let end = payload.iter().position(|&b| b == 0).unwrap_or(payload.len());
        String::from_utf8_lossy(&payload[..end]).into_owned()
    }
}

fn write_tag_cell(dst: &mut [u8], tag_id: &[u8; 4], text: &str) {
    assert_eq!(dst.len(), 0x80);
    dst.fill(0);
    dst[0..4].copy_from_slice(tag_id);
    dst[4..6].copy_from_slice(&[0x00, 0x02]);
    let mut pos = 6usize;
    for u in text.encode_utf16() {
        if pos + 2 > 0x80 {
            break;
        }
        dst[pos..pos + 2].copy_from_slice(&u.to_be_bytes());
        pos += 2;
    }
}

pub fn read_srcidlst_entry0(omgaudio: &Path) -> Result<[u8; 16], String> {
    let p = omgaudio.join("SRCIDLST.DAT");
    let data = fs::read(&p).map_err(|e| format!("read {}: {e}", p.display()))?;
    if data.len() < 48 {
        return Err("SRCIDLST.DAT too short".into());
    }
    let ver = u16::from_be_bytes([data[0], data[1]]);
    let cnt = u16::from_be_bytes([data[4], data[5]]);
    if ver != 1 || cnt < 1 {
        return Err(format!("Unexpected SRCIDLST ver={ver} cnt={cnt}"));
    }
    Ok(data[16..32].try_into().unwrap())
}

pub fn count_and_clean_sidecars(dir: &Path, delete: bool) -> Result<usize, String> {
    let mut count = 0usize;
    let mut stack = vec![dir.to_path_buf()];
    while let Some(cur) = stack.pop() {
        let entries = match fs::read_dir(&cur) {
            Ok(e) => e,
            Err(_) => continue,
        };
        for entry in entries.flatten() {
            let path = entry.path();
            let name = entry.file_name();
            let name_s = name.to_string_lossy();
            if name_s.starts_with("._") {
                count += 1;
                if delete {
                    let _ = fs::remove_file(&path);
                }
            } else if path.is_dir() {
                stack.push(path);
            }
        }
    }
    Ok(count)
}

pub fn inspect_library(omgaudio: &Path) -> Result<LibrarySummary, String> {
    let t1 = fs::read(omgaudio.join("01TREE01.DAT"))
        .map_err(|e| format!("read 01TREE01.DAT: {e}"))?;
    let cntinf = fs::read(omgaudio.join("04CNTINF.DAT"))
        .map_err(|e| format!("read 04CNTINF.DAT: {e}"))?;
    let c1 = find_class_offsets(&t1)?;
    if c1.len() < 2 {
        return Err("01TREE01.DAT missing GPLB/TPLB classes".into());
    }
    let (g1_off, _) = (c1[0].1, c1[0].2);
    let (p1_off, _) = (c1[1].1, c1[1].2);
    let g1_cnt = u16::from_be_bytes([t1[g1_off + 4], t1[g1_off + 5]]) as usize;
    let p1_phys = u16::from_be_bytes([t1[p1_off + 4], t1[p1_off + 5]]) as usize;
    let p1_active = u32::from_be_bytes(t1[p1_off + 8..p1_off + 12].try_into().unwrap()) as usize;

    // Map TPLB 1-based position -> group_id
    let mut group_starts: Vec<(usize, u16)> = Vec::new();
    for i in 0..g1_cnt {
        let eo = g1_off + 16 + i * 8;
        if eo + 8 > t1.len() {
            break;
        }
        let gid = u16::from_be_bytes([t1[eo], t1[eo + 1]]);
        let start_pos = u16::from_be_bytes([t1[eo + 4], t1[eo + 5]]) as usize;
        if start_pos > 0 {
            group_starts.push((start_pos, gid));
        }
    }
    group_starts.sort_by_key(|&(pos, _)| pos);

    let cntinf_rows = u16::from_be_bytes([cntinf[36], cntinf[37]]) as usize;
    let oma_dir = omgaudio.join("10F00");
    let mut tracks = Vec::with_capacity(p1_active);
    let mut total_duration_ms: u64 = 0;
    let mut total_audio_bytes: u64 = 0;

    for idx in 0..p1_active {
        let pos_1based = idx + 1;
        let off = p1_off + 16 + idx * 2;
        if off + 2 > t1.len() {
            break;
        }
        let slot = u16::from_be_bytes([t1[off], t1[off + 1]]);
        if slot == 0 {
            continue;
        }
        let mut group_id = 0u16;
        for &(gs, gid) in &group_starts {
            if gs <= pos_1based {
                group_id = gid;
            } else {
                break;
            }
        }
        let filename = format!("1{slot:07X}.OMA");
        let oma_path = oma_dir.join(&filename);
        let (file_exists, file_bytes) = match fs::metadata(&oma_path) {
            Ok(m) => (true, m.len()),
            Err(_) => (false, 0),
        };
        total_audio_bytes += file_bytes;

        let (enc_id, codec_name, bitrate_kbps, duration_ms, title, artist, album, genre) =
            if (slot as usize) <= cntinf_rows {
                let row_off = 48 + (slot as usize - 1) * 0x290;
                if row_off + 0x290 <= cntinf.len() {
                    let row = &cntinf[row_off..row_off + 0x290];
                    let enc = u32::from_be_bytes(row[0..4].try_into().unwrap());
                    let props: [u8; 4] = row[4..8].try_into().unwrap();
                    let (cname, br) = describe_codec(props);
                    let dur = u32::from_be_bytes(row[8..12].try_into().unwrap());
                    let title = read_tag_cell(&row[0x10..0x90]);
                    let artist = read_tag_cell(&row[0x90..0x110]);
                    let album = read_tag_cell(&row[0x110..0x190]);
                    let genre = read_tag_cell(&row[0x190..0x210]);
                    (enc, cname.to_string(), br, dur, title, artist, album, genre)
                } else {
                    (0, "Unknown".into(), 0, 0, String::new(), String::new(), String::new(), String::new())
                }
            } else {
                (0, "Unknown".into(), 0, 0, String::new(), String::new(), String::new(), String::new())
            };

        total_duration_ms += duration_ms as u64;
        tracks.push(TrackEntry {
            slot,
            filename,
            file_exists,
            file_bytes,
            enc_id,
            codec_name,
            bitrate_kbps,
            duration_ms,
            title,
            artist,
            album,
            genre,
            group_id,
        });
    }

    let sidecar_count = count_and_clean_sidecars(omgaudio, false)?;

    Ok(LibrarySummary {
        omgaudio_path: omgaudio.to_path_buf(),
        active_tracks: tracks.len(),
        physical_capacity: p1_phys,
        total_duration_ms,
        total_audio_bytes,
        has_ekb_1d: omgaudio.join("0001001D.DAT").exists(),
        has_srcidlst: omgaudio.join("SRCIDLST.DAT").exists(),
        sidecar_count,
        tracks,
    })
}

fn ensure_table_row_capacity(table: &mut Vec<u8>, needed_rows: usize, row_width: usize) {
    let cur_rows = u16::from_be_bytes([table[36], table[37]]) as usize;
    if needed_rows <= cur_rows {
        return;
    }
    let add_rows = needed_rows - cur_rows;
    let new_rows = needed_rows as u16;
    let new_sec_len = (16 + needed_rows * row_width) as u32;
    table.resize(48 + needed_rows * row_width, 0);
    // Class 0 descriptor length at offset 16+8 = 24
    table[24..28].copy_from_slice(&new_sec_len.to_be_bytes());
    // Section header count at offset 36..38
    table[36..38].copy_from_slice(&new_rows.to_be_bytes());
    let _ = add_rows;
}

pub fn append_tracks(
    omgaudio: &Path,
    inputs: &[AppendInput],
) -> Result<Vec<AppendedTrack>, String> {
    if inputs.is_empty() {
        return Err("No inputs supplied".into());
    }
    let needs_atrac = inputs.iter().any(|x| matches!(x, AppendInput::AtracOma { .. }));
    let ekb_1d = if needs_atrac {
        fs::read(omgaudio.join("0001001D.DAT"))
            .map_err(|e| format!("read 0001001D.DAT: {e}"))?
    } else {
        Vec::new()
    };
    let share_p_sid = if needs_atrac {
        read_srcidlst_entry0(omgaudio)?
    } else {
        [0u8; 16]
    };

    let mut t1 = fs::read(omgaudio.join("01TREE01.DAT"))
        .map_err(|e| format!("read 01TREE01.DAT: {e}"))?;
    let c1 = find_class_offsets(&t1)?;
    let (g1_off, _) = (c1[0].1, c1[0].2);
    let (p1_off, p1_len) = (c1[1].1, c1[1].2);
    let g1_cnt = u16::from_be_bytes([t1[g1_off + 4], t1[g1_off + 5]]) as usize;
    let p1_phys = u16::from_be_bytes([t1[p1_off + 4], t1[p1_off + 5]]) as usize;
    let p1_active = u32::from_be_bytes(t1[p1_off + 8..p1_off + 12].try_into().unwrap()) as usize;

    // Determine active slots & find next free slot > max(active)
    let mut used_slots = BTreeSet::new();
    let mut max_slot = 0u16;
    for i in 0..p1_active {
        let s = u16::from_be_bytes([t1[p1_off + 16 + i * 2], t1[p1_off + 16 + i * 2 + 1]]);
        if s > 0 {
            used_slots.insert(s);
            if s > max_slot {
                max_slot = s;
            }
        }
    }
    let oma_dir = omgaudio.join("10F00");
    if !oma_dir.exists() {
        fs::create_dir_all(&oma_dir).map_err(|e| format!("mkdir 10F00: {e}"))?;
    }

    // Allocate slots safely (never colliding with existing active slots or files in 10F00)
    let n_add = inputs.len();
    let mut allocated_slots: Vec<u16> = Vec::with_capacity(n_add);
    let mut candidate = max_slot + 1;
    while allocated_slots.len() < n_add {
        let fname = format!("1{candidate:07X}.OMA");
        if !used_slots.contains(&candidate) && !oma_dir.join(&fname).exists() {
            allocated_slots.push(candidate);
        }
        candidate = candidate.checked_add(1).ok_or("Slot ID overflow")?;
    }
    let max_needed_slot = *allocated_slots.last().unwrap() as usize;
    let new_p1_active = p1_active + n_add;

    // Grow 01TREE01 TPLB if needed
    if new_p1_active > p1_phys {
        let needed_bytes = ((new_p1_active * 2 + 0xFF) / 0x100) * 0x100;
        let new_tlen = 0x10 + needed_bytes;
        if new_tlen > p1_len {
            t1.resize(p1_off + new_tlen, 0);
            t1[32 + 8..32 + 12].copy_from_slice(&(new_tlen as u32).to_be_bytes());
        }
        let new_phys = (needed_bytes / 2) as u16;
        t1[p1_off + 4..p1_off + 6].copy_from_slice(&new_phys.to_be_bytes());
    }

    // Load & grow 04CNTINF and 05CIDLST if needed
    let mut cntinf = fs::read(omgaudio.join("04CNTINF.DAT"))
        .map_err(|e| format!("read 04CNTINF.DAT: {e}"))?;
    let mut cidlst = fs::read(omgaudio.join("05CIDLST.DAT"))
        .map_err(|e| format!("read 05CIDLST.DAT: {e}"))?;
    ensure_table_row_capacity(&mut cntinf, max_needed_slot, 0x290);
    ensure_table_row_capacity(&mut cidlst, max_needed_slot, 0x30);
    let cid_footer8: [u8; 8] = if cidlst.len() >= 96 {
        cidlst[48 + 40..48 + 48].try_into().unwrap()
    } else {
        [0u8; 8]
    };

    let mut results = Vec::with_capacity(n_add);
    let mut total_added_ms: u32 = 0;
    let first_tplb_pos_1based = (p1_active + 1) as u16;
    let mut first_meta: Option<TrackMeta> = None;

    for (idx, inp) in inputs.iter().enumerate() {
        let slot = allocated_slots[idx];
        let (packed, meta) = match inp {
            AppendInput::AtracOma { path, meta } => {
                let stream = parse_unprotected_atrac_oma(path)?;
                let p = build_openmg_atrac_oma(stream, meta, &ekb_1d, &share_p_sid)?;
                (p, meta.clone())
            }
            AppendInput::Mp3File { path, meta, unit_key_4b, allow_vbr } => {
                let stream = parse_mp3_44100(path, *allow_vbr)?;
                let p = build_mp3_oma(stream, meta, slot, *unit_key_4b)?;
                (p, meta.clone())
            }
        };
        if first_meta.is_none() {
            first_meta = Some(meta.clone());
        }

        let filename = format!("1{slot:07X}.OMA");
        let out_path = oma_dir.join(&filename);
        fs::write(&out_path, &packed.oma_bytes)
            .map_err(|e| format!("write {}: {e}", out_path.display()))?;
        verify_oma_firmware_rules(&out_path, &omgaudio.join("SRCIDLST.DAT"))?;

        // Update 04CNTINF row `slot`
        let row_off = 48 + (slot as usize - 1) * 0x290;
        let row = &mut cntinf[row_off..row_off + 0x290];
        row.fill(0);
        row[0..4].copy_from_slice(&packed.enc_id.to_be_bytes());
        row[4..8].copy_from_slice(&packed.codec_props);
        row[8..12].copy_from_slice(&packed.duration_ms.to_be_bytes());
        row[12..16].copy_from_slice(&[0x00, 0x05, 0x00, 0x80]);
        write_tag_cell(&mut row[0x10..0x90], b"TIT2", &meta.title);
        write_tag_cell(&mut row[0x90..0x110], b"TPE1", &meta.artist);
        write_tag_cell(&mut row[0x110..0x190], b"TALB", &meta.album);
        write_tag_cell(&mut row[0x190..0x210], b"TCON", &meta.genre);
        write_tag_cell(&mut row[0x210..0x290], b"TSOP", "");

        // Update 05CIDLST row `slot`
        let cid_off = 48 + (slot as usize - 1) * 0x30;
        let cid_row = &mut cidlst[cid_off..cid_off + 0x30];
        cid_row.fill(0);
        cid_row[0..32].copy_from_slice(&packed.cid32);
        cid_row[32..40].copy_from_slice(&[0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00]);
        cid_row[40..48].copy_from_slice(&cid_footer8);

        // Append slot to 01TREE01 TPLB at active position p1_active + idx
        let tplb_pos = p1_off + 16 + (p1_active + idx) * 2;
        t1[tplb_pos..tplb_pos + 2].copy_from_slice(&slot.to_be_bytes());

        total_added_ms = total_added_ms
            .checked_add(packed.duration_ms)
            .ok_or("duration overflow")?;
        let (cname, br) = describe_codec(packed.codec_props);
        results.push(AppendedTrack {
            slot,
            filename,
            codec_name: cname.to_string(),
            bitrate_kbps: br,
            duration_ms: packed.duration_ms,
            file_bytes: packed.oma_bytes.len() as u64,
            title: meta.title,
        });
    }

    let first_meta = first_meta.unwrap();

    // Update 01TREE01 GPLB + 03GINF01
    let mut max_g1_id = 0u16;
    for i in 0..g1_cnt {
        let gid = u16::from_be_bytes([t1[g1_off + 16 + i * 8], t1[g1_off + 16 + i * 8 + 1]]);
        if gid > max_g1_id {
            max_g1_id = gid;
        }
    }
    let new_g1_id = max_g1_id + 1;
    let new_g1_cnt = (g1_cnt + 1) as u16;
    let g1_entry_off = g1_off + 16 + g1_cnt * 8;
    t1[g1_entry_off..g1_entry_off + 2].copy_from_slice(&new_g1_id.to_be_bytes());
    t1[g1_entry_off + 2..g1_entry_off + 4].copy_from_slice(&0x0100u16.to_be_bytes());
    t1[g1_entry_off + 4..g1_entry_off + 6].copy_from_slice(&first_tplb_pos_1based.to_be_bytes());
    t1[g1_entry_off + 6..g1_entry_off + 8].copy_from_slice(&0u16.to_be_bytes());
    t1[g1_off + 4..g1_off + 6].copy_from_slice(&new_g1_cnt.to_be_bytes());
    t1[g1_off + 8..g1_off + 12].copy_from_slice(&(new_g1_cnt as u32).to_be_bytes());
    t1[p1_off + 8..p1_off + 12].copy_from_slice(&(new_p1_active as u32).to_be_bytes());

    let mut ginf1 = fs::read(omgaudio.join("03GINF01.DAT"))
        .map_err(|e| format!("read 03GINF01.DAT: {e}"))?;
    ensure_table_row_capacity(&mut ginf1, new_g1_id as usize, 0x310);
    let r1_off = 48 + (new_g1_id as usize - 1) * 0x310;
    let r1 = &mut ginf1[r1_off..r1_off + 0x310];
    r1.fill(0);
    r1[8..12].copy_from_slice(&total_added_ms.to_be_bytes());
    r1[12..16].copy_from_slice(&[0x00, 0x06, 0x00, 0x80]);
    write_tag_cell(&mut r1[0x10..0x90], b"TIT2", &first_meta.album);
    write_tag_cell(&mut r1[0x90..0x110], b"TPE1", &first_meta.artist);
    write_tag_cell(&mut r1[0x110..0x190], b"TCON", &first_meta.genre);
    write_tag_cell(&mut r1[0x190..0x210], b"TSOP", "");
    write_tag_cell(&mut r1[0x210..0x290], b"PICP", "");
    write_tag_cell(&mut r1[0x290..0x310], b"PIC0", "");

    // Update browse views 02 (Artist), 03 (Album), 04 (Genre)
    let views: [(&str, &str, &str); 3] = [
        ("01TREE02.DAT", "03GINF02.DAT", &first_meta.artist),
        ("01TREE03.DAT", "03GINF03.DAT", &first_meta.album),
        ("01TREE04.DAT", "03GINF04.DAT", &first_meta.genre),
    ];
    let mut updated_views = Vec::new();
    for (tree_name, ginf_name, label) in views {
        let mut tb = fs::read(omgaudio.join(tree_name))
            .map_err(|e| format!("read {tree_name}: {e}"))?;
        let mut gb = fs::read(omgaudio.join(ginf_name))
            .map_err(|e| format!("read {ginf_name}: {e}"))?;
        let cls = find_class_offsets(&tb)?;
        let (goff, _) = (cls[0].1, cls[0].2);
        let (toff, tlen) = (cls[1].1, cls[1].2);
        let gcnt = u16::from_be_bytes([tb[goff + 4], tb[goff + 5]]) as usize;
        let tcnt = u16::from_be_bytes([tb[toff + 4], tb[toff + 5]]) as usize;

        let mut max_gid = 0u16;
        for i in 0..gcnt {
            let gid = u16::from_be_bytes([tb[goff + 16 + i * 8], tb[goff + 16 + i * 8 + 1]]);
            if gid > max_gid {
                max_gid = gid;
            }
        }
        let new_gid = max_gid + 1;
        ensure_table_row_capacity(&mut gb, new_gid as usize, 0x90);

        let first_tplb_pos = (tcnt + 1) as u16;
        let ge_off = goff + 16 + gcnt * 8;
        tb[ge_off..ge_off + 2].copy_from_slice(&new_gid.to_be_bytes());
        tb[ge_off + 2..ge_off + 4].copy_from_slice(&0x0100u16.to_be_bytes());
        tb[ge_off + 4..ge_off + 6].copy_from_slice(&first_tplb_pos.to_be_bytes());
        tb[ge_off + 6..ge_off + 8].copy_from_slice(&0u16.to_be_bytes());
        let new_gcnt = (gcnt + 1) as u16;
        tb[goff + 4..goff + 6].copy_from_slice(&new_gcnt.to_be_bytes());
        tb[goff + 8..goff + 12].copy_from_slice(&(new_gcnt as u32).to_be_bytes());

        let new_tcnt = tcnt + n_add;
        let needed_data_bytes = ((new_tcnt * 2 + 0xFF) / 0x100) * 0x100;
        let new_tlen = 0x10 + needed_data_bytes;
        if new_tlen > tlen {
            tb.resize(toff + new_tlen, 0);
            tb[32 + 8..32 + 12].copy_from_slice(&(new_tlen as u32).to_be_bytes());
        }
        for (i, &slot) in allocated_slots.iter().enumerate() {
            let pos = toff + 16 + (tcnt + i) * 2;
            tb[pos..pos + 2].copy_from_slice(&slot.to_be_bytes());
        }
        tb[toff + 4..toff + 6].copy_from_slice(&(new_tcnt as u16).to_be_bytes());
        tb[toff + 8..toff + 12].copy_from_slice(&(new_tcnt as u32).to_be_bytes());

        let r_off = 48 + (new_gid as usize - 1) * 0x90;
        let r = &mut gb[r_off..r_off + 0x90];
        r.fill(0);
        r[8..12].copy_from_slice(&total_added_ms.to_be_bytes());
        r[12..16].copy_from_slice(&[0x00, 0x01, 0x00, 0x80]);
        write_tag_cell(&mut r[0x10..0x90], b"TIT2", label);

        updated_views.push((tree_name, tb, ginf_name, gb));
    }

    // Update 02TREINF.DAT rows 1..4 total durations
    let mut treinf = fs::read(omgaudio.join("02TREINF.DAT"))
        .map_err(|e| format!("read 02TREINF.DAT: {e}"))?;
    for row_idx in 0..4usize {
        let off = 48 + row_idx * 0x90 + 8;
        if off + 4 <= treinf.len() {
            let old_ms = u32::from_be_bytes(treinf[off..off + 4].try_into().unwrap());
            let new_ms = old_ms.saturating_add(total_added_ms);
            treinf[off..off + 4].copy_from_slice(&new_ms.to_be_bytes());
        }
    }

    fs::write(omgaudio.join("04CNTINF.DAT"), &cntinf).map_err(|e| format!("write 04CNTINF: {e}"))?;
    fs::write(omgaudio.join("05CIDLST.DAT"), &cidlst).map_err(|e| format!("write 05CIDLST: {e}"))?;
    fs::write(omgaudio.join("01TREE01.DAT"), &t1).map_err(|e| format!("write 01TREE01: {e}"))?;
    fs::write(omgaudio.join("03GINF01.DAT"), &ginf1).map_err(|e| format!("write 03GINF01: {e}"))?;
    fs::write(omgaudio.join("02TREINF.DAT"), &treinf).map_err(|e| format!("write 02TREINF: {e}"))?;
    for (tn, tb, gn, gb) in updated_views {
        fs::write(omgaudio.join(tn), &tb).map_err(|e| format!("write {tn}: {e}"))?;
        fs::write(omgaudio.join(gn), &gb).map_err(|e| format!("write {gn}: {e}"))?;
    }

    let _ = count_and_clean_sidecars(omgaudio, true);
    Ok(results)
}

fn filter_tree_slots(tb: &mut Vec<u8>, remove_set: &BTreeSet<u16>, keep_phys_cap: bool) -> Result<(), String> {
    let cls = find_class_offsets(tb)?;
    let (goff, _) = (cls[0].1, cls[0].2);
    let (toff, _) = (cls[1].1, cls[1].2);
    let gcnt = u16::from_be_bytes([tb[goff + 4], tb[goff + 5]]) as usize;
    let tactive = u32::from_be_bytes(tb[toff + 8..toff + 12].try_into().unwrap()) as usize;

    // Parse groups: (gid, flags, start_1based, aux)
    let mut groups: Vec<(u16, u16, usize, u16)> = Vec::new();
    for i in 0..gcnt {
        let eo = goff + 16 + i * 8;
        let gid = u16::from_be_bytes([tb[eo], tb[eo + 1]]);
        let flg = u16::from_be_bytes([tb[eo + 2], tb[eo + 3]]);
        let st = u16::from_be_bytes([tb[eo + 4], tb[eo + 5]]) as usize;
        let aux = u16::from_be_bytes([tb[eo + 6], tb[eo + 7]]);
        groups.push((gid, flg, st, aux));
    }

    // Build filtered TPLB and track old 1-based pos -> new 1-based pos
    let mut new_slots: Vec<u16> = Vec::with_capacity(tactive);
    let mut old_to_new: Vec<Option<usize>> = vec![None; tactive + 1];
    for pos in 1..=tactive {
        let off = toff + 16 + (pos - 1) * 2;
        let slot = u16::from_be_bytes([tb[off], tb[off + 1]]);
        if !remove_set.contains(&slot) {
            new_slots.push(slot);
            old_to_new[pos] = Some(new_slots.len());
        }
    }

    // Recompute group start positions & drop groups that became empty
    let mut new_groups: Vec<(u16, u16, u16, u16)> = Vec::new();
    for idx in 0..groups.len() {
        let (gid, flg, st, aux) = groups[idx];
        let end = if idx + 1 < groups.len() {
            groups[idx + 1].2.saturating_sub(1)
        } else {
            tactive
        };
        if st == 0 || st > tactive {
            continue;
        }
        let end_clamped = end.min(tactive);
        let first_surviving = (st..=end_clamped).find_map(|p| old_to_new[p]);
        if let Some(new_st) = first_surviving {
            new_groups.push((gid, flg, new_st as u16, aux));
        }
    }

    // Write back GPLB
    for i in 0..gcnt {
        let eo = goff + 16 + i * 8;
        tb[eo..eo + 8].fill(0);
    }
    for (i, &(gid, flg, st, aux)) in new_groups.iter().enumerate() {
        let eo = goff + 16 + i * 8;
        tb[eo..eo + 2].copy_from_slice(&gid.to_be_bytes());
        tb[eo + 2..eo + 4].copy_from_slice(&flg.to_be_bytes());
        tb[eo + 4..eo + 6].copy_from_slice(&st.to_be_bytes());
        tb[eo + 6..eo + 8].copy_from_slice(&aux.to_be_bytes());
    }
    let ng = new_groups.len() as u16;
    tb[goff + 4..goff + 6].copy_from_slice(&ng.to_be_bytes());
    tb[goff + 8..goff + 12].copy_from_slice(&(ng as u32).to_be_bytes());

    // Write back TPLB active slots
    let new_active = new_slots.len();
    for i in 0..tactive {
        let off = toff + 16 + i * 2;
        if i < new_active {
            tb[off..off + 2].copy_from_slice(&new_slots[i].to_be_bytes());
        } else {
            tb[off..off + 2].copy_from_slice(&0u16.to_be_bytes());
        }
    }
    if !keep_phys_cap {
        tb[toff + 4..toff + 6].copy_from_slice(&(new_active as u16).to_be_bytes());
    }
    tb[toff + 8..toff + 12].copy_from_slice(&(new_active as u32).to_be_bytes());
    Ok(())
}

pub fn delete_tracks(omgaudio: &Path, slots: &[u16]) -> Result<usize, String> {
    if slots.is_empty() {
        return Ok(0);
    }
    let remove_set: BTreeSet<u16> = slots.iter().copied().collect();
    let cntinf = fs::read(omgaudio.join("04CNTINF.DAT"))
        .map_err(|e| format!("read 04CNTINF.DAT: {e}"))?;
    let cntinf_rows = u16::from_be_bytes([cntinf[36], cntinf[37]]) as usize;
    let mut removed_ms: u32 = 0;
    for &slot in &remove_set {
        if (slot as usize) >= 1 && (slot as usize) <= cntinf_rows {
            let off = 48 + (slot as usize - 1) * 0x290 + 8;
            removed_ms = removed_ms.saturating_add(u32::from_be_bytes(cntinf[off..off + 4].try_into().unwrap()));
        }
    }

    for (idx, tn) in ["01TREE01.DAT", "01TREE02.DAT", "01TREE03.DAT", "01TREE04.DAT"].iter().enumerate() {
        let p = omgaudio.join(tn);
        let mut tb = fs::read(&p).map_err(|e| format!("read {tn}: {e}"))?;
        filter_tree_slots(&mut tb, &remove_set, idx == 0)?;
        fs::write(&p, &tb).map_err(|e| format!("write {tn}: {e}"))?;
    }

    let treinf_p = omgaudio.join("02TREINF.DAT");
    let mut treinf = fs::read(&treinf_p).map_err(|e| format!("read 02TREINF.DAT: {e}"))?;
    for row_idx in 0..4usize {
        let off = 48 + row_idx * 0x90 + 8;
        if off + 4 <= treinf.len() {
            let old_ms = u32::from_be_bytes(treinf[off..off + 4].try_into().unwrap());
            treinf[off..off + 4].copy_from_slice(&old_ms.saturating_sub(removed_ms).to_be_bytes());
        }
    }
    fs::write(&treinf_p, &treinf).map_err(|e| format!("write 02TREINF.DAT: {e}"))?;

    let mut deleted_files = 0usize;
    for &slot in &remove_set {
        let oma_p = omgaudio.join("10F00").join(format!("1{slot:07X}.OMA"));
        if oma_p.exists() {
            fs::remove_file(&oma_p).map_err(|e| format!("remove {}: {e}", oma_p.display()))?;
            deleted_files += 1;
        }
    }
    let _ = count_and_clean_sidecars(omgaudio, true);
    Ok(deleted_files)
}

pub struct BackupResult {
    pub files_copied: usize,
    pub total_bytes: u64,
    pub manifest_path: PathBuf,
}

fn copy_tree_hashed(
    src_root: &Path,
    dst_root: &Path,
    rel_prefix: &str,
    manifest: &mut BTreeMap<String, (u64, String)>,
) -> Result<(usize, u64), String> {
    fs::create_dir_all(dst_root).map_err(|e| format!("mkdir {}: {e}", dst_root.display()))?;
    let mut count = 0usize;
    let mut bytes = 0u64;
    for entry in fs::read_dir(src_root).map_err(|e| format!("readdir {}: {e}", src_root.display()))? {
        let entry = entry.map_err(|e| format!("entry: {e}"))?;
        let name = entry.file_name();
        let name_s = name.to_string_lossy();
        if name_s.starts_with("._") || name_s == ".DS_Store" {
            continue;
        }
        let sp = entry.path();
        let dp = dst_root.join(&name);
        let rel = if rel_prefix.is_empty() {
            name_s.to_string()
        } else {
            format!("{rel_prefix}/{name_s}")
        };
        if sp.is_dir() {
            let (c, b) = copy_tree_hashed(&sp, &dp, &rel, manifest)?;
            count += c;
            bytes += b;
        } else if sp.is_file() {
            let data = fs::read(&sp).map_err(|e| format!("read {}: {e}", sp.display()))?;
            let hash = hex_encode(&sha256_bytes(&data));
            fs::write(&dp, &data).map_err(|e| format!("write {}: {e}", dp.display()))?;
            bytes += data.len() as u64;
            count += 1;
            manifest.insert(rel, (data.len() as u64, hash));
        }
    }
    Ok((count, bytes))
}

pub fn backup_volume(volume_root: &Path, dest_dir: &Path) -> Result<BackupResult, String> {
    let omgaudio = volume_root.join("OMGAUDIO");
    if !omgaudio.is_dir() {
        return Err(format!("No OMGAUDIO directory under {}", volume_root.display()));
    }
    if dest_dir.exists() && fs::read_dir(dest_dir).map(|mut d| d.next().is_some()).unwrap_or(false) {
        return Err(format!("Backup destination already exists and is non-empty: {}", dest_dir.display()));
    }
    let mut manifest = BTreeMap::new();
    let (mut files, mut bytes) = copy_tree_hashed(&omgaudio, &dest_dir.join("OMGAUDIO"), "OMGAUDIO", &mut manifest)?;
    let nwwm = volume_root.join("NWWM");
    if nwwm.is_dir() {
        let (c, b) = copy_tree_hashed(&nwwm, &dest_dir.join("NWWM"), "NWWM", &mut manifest)?;
        files += c;
        bytes += b;
    }

    let mut json = String::from("{\n  \"files\": {\n");
    for (i, (rel, (sz, h))) in manifest.iter().enumerate() {
        let comma = if i + 1 < manifest.len() { "," } else { "" };
        json.push_str(&format!(
            "    {}: {{\"bytes\": {}, \"sha256\": \"{}\"}}{}\n",
            crate::json::escape(rel),
            sz,
            h,
            comma
        ));
    }
    json.push_str("  }\n}\n");
    let manifest_path = dest_dir.join("manifest.sha256.json");
    fs::write(&manifest_path, json).map_err(|e| format!("write manifest: {e}"))?;
    Ok(BackupResult { files_copied: files, total_bytes: bytes, manifest_path })
}

pub struct VerifyBackupReport {
    pub matched_exact: usize,
    pub modified_files: Vec<String>,
    pub missing_from_live: Vec<String>,
    pub extra_on_live: Vec<String>,
}

fn collect_files(root: &Path, prefix: &str, out: &mut BTreeMap<String, PathBuf>) -> Result<(), String> {
    for entry in fs::read_dir(root).map_err(|e| format!("readdir {}: {e}", root.display()))? {
        let entry = entry.map_err(|e| format!("entry: {e}"))?;
        let name = entry.file_name();
        let name_s = name.to_string_lossy();
        if name_s.starts_with("._") || name_s == ".DS_Store" {
            continue;
        }
        let p = entry.path();
        let rel = if prefix.is_empty() { name_s.to_string() } else { format!("{prefix}/{name_s}") };
        if p.is_dir() {
            collect_files(&p, &rel, out)?;
        } else if p.is_file() {
            out.insert(rel, p);
        }
    }
    Ok(())
}

pub fn verify_against_backup(live_omgaudio: &Path, backup_omgaudio: &Path) -> Result<VerifyBackupReport, String> {
    let mut live_map = BTreeMap::new();
    let mut bak_map = BTreeMap::new();
    collect_files(live_omgaudio, "", &mut live_map)?;
    collect_files(backup_omgaudio, "", &mut bak_map)?;

    let mut matched_exact = 0usize;
    let mut modified_files = Vec::new();
    let mut missing_from_live = Vec::new();
    let mut extra_on_live = Vec::new();

    for (rel, bak_p) in &bak_map {
        match live_map.get(rel) {
            None => missing_from_live.push(rel.clone()),
            Some(live_p) => {
                let b1 = fs::read(bak_p).map_err(|e| format!("read {}: {e}", bak_p.display()))?;
                let b2 = fs::read(live_p).map_err(|e| format!("read {}: {e}", live_p.display()))?;
                if b1 == b2 {
                    matched_exact += 1;
                } else {
                    modified_files.push(rel.clone());
                }
            }
        }
    }
    for rel in live_map.keys() {
        if !bak_map.contains_key(rel) {
            extra_on_live.push(rel.clone());
        }
    }
    Ok(VerifyBackupReport {
        matched_exact,
        modified_files,
        missing_from_live,
        extra_on_live,
    })
}
