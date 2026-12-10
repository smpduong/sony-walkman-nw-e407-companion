//! OpenMG ATRAC3 / ATRAC3plus (encID=0x0001) & MP3 (encID=0xFFFE) OMA packaging,
//! firmware-exact verification, and in-place 24-byte SHARE_P_SID re-binding.

use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::Path;

use crate::crypto::{
    derive_ekb_root_key_0001001d, derive_mp3_xor_key, des3_ede2_ecb, des_cbc_encrypt, des_cbc_mac,
    random_bytes, xor_mp3_payload, DesKey,
};

#[derive(Clone, Debug)]
pub struct TrackMeta {
    pub title: String,
    pub artist: String,
    pub album: String,
    pub genre: String,
}

#[allow(dead_code)]
#[derive(Clone, Debug)]
pub struct AtracStream {
    pub codec_props: [u8; 4],
    pub frame_bytes: usize,
    pub samples_per_frame: usize,
    pub frame_count: usize,
    pub duration_ms: u32,
    pub raw_frames: Vec<u8>,
}

#[allow(dead_code)]
#[derive(Clone, Debug)]
pub struct Mp3Stream {
    pub codec_props: [u8; 4],
    pub bitrate_kbps: u32,
    pub frame_count: usize,
    pub duration_ms: u32,
    pub raw_frames: Vec<u8>,
}

pub struct PackedOma {
    pub oma_bytes: Vec<u8>,
    pub enc_id: u32,
    pub codec_props: [u8; 4],
    pub cid32: [u8; 32],
    pub duration_ms: u32,
}

pub fn describe_codec(codec_props: [u8; 4]) -> (&'static str, u32) {
    match codec_props {
        [0x00, 0x02, 0x20, 0x18] => ("ATRAC3 LP4", 66),
        [0x00, 0x00, 0x20, 0x26] => ("ATRAC3", 105),
        [0x00, 0x00, 0x20, 0x30] => ("ATRAC3 LP2", 132),
        [0x01, 0x00, 0x28, 0x22] => ("ATRAC3plus", 48),
        [0x01, 0x00, 0x28, 0x2e] => ("ATRAC3plus", 64),
        [0x01, 0x00, 0x28, 0xb9] => ("ATRAC3plus", 256),
        [0x01, 0x00, 0x28, 0xff] => ("ATRAC3plus", 352),
        [0x03, 0x80, b, 0x10] | [0x03, 0x90, b, 0x10] => {
            let is_vbr = codec_props[1] == 0x90;
            let br = match b & 0x0f {
                0x1 => 32,
                0x2 => 40,
                0x3 => 48,
                0x4 => 56,
                0x5 => 64,
                0x6 => 80,
                0x7 => 96,
                0x8 => 112,
                0x9 => 128,
                0xa => 160,
                0xb => 192,
                0xc => 224,
                0xd => 256,
                0xe => 320,
                _ => 0,
            };
            (if is_vbr { "MP3 VBR" } else { "MP3" }, br)
        }
        [0x00, ..] => ("ATRAC3", 0),
        [0x01, ..] => ("ATRAC3plus", 0),
        [0x03, ..] => ("MP3", 0),
        _ => ("Unknown", 0),
    }
}

pub fn parse_unprotected_atrac_oma(path: &Path) -> Result<AtracStream, String> {
    let data = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;
    let mut ea3_off = 0usize;
    if data.len() >= 10 && (&data[0..3] == b"ea3" || &data[0..3] == b"ID3") {
        let tag_sz = (((data[6] & 0x7f) as usize) << 21)
            | (((data[7] & 0x7f) as usize) << 14)
            | (((data[8] & 0x7f) as usize) << 7)
            | ((data[9] & 0x7f) as usize);
        ea3_off = 10 + tag_sz;
    }
    if ea3_off + 96 > data.len() || &data[ea3_off..ea3_off + 3] != b"EA3" {
        return Err(format!("Missing EA3 header at 0x{ea3_off:x} in {}", path.display()));
    }
    let hdr_sz = u16::from_be_bytes([data[ea3_off + 4], data[ea3_off + 5]]) as usize;
    if hdr_sz != 96 {
        return Err(format!("Unexpected EA3 header size {hdr_sz}"));
    }
    let enc_id = u16::from_be_bytes([data[ea3_off + 6], data[ea3_off + 7]]);
    if enc_id != 0xFFFF && enc_id != 0x0000 {
        return Err(format!("Input OMA is not unprotected (enc_id=0x{enc_id:04x})"));
    }
    let codec_props: [u8; 4] = data[ea3_off + 0x20..ea3_off + 0x24].try_into().unwrap();
    let (frame_bytes, samples_per_frame) = match codec_props {
        [0x00, 0x02, 0x20, 0x18] => (192usize, 1024usize), // ATRAC3 LP4 66 kbps
        [0x00, 0x00, 0x20, 0x26] => (304usize, 1024usize), // ATRAC3 105 kbps
        [0x00, 0x00, 0x20, 0x30] => (384usize, 1024usize), // ATRAC3 LP2 132 kbps
        [0x01, 0x00, 0x28, 0x22] => (280usize, 2048usize), // ATRAC3plus 48 kbps
        [0x01, 0x00, 0x28, 0x2e] => (376usize, 2048usize), // ATRAC3plus 64 kbps
        [0x01, 0x00, 0x28, 0xb9] => (1488usize, 2048usize), // ATRAC3plus 256 kbps
        [0x01, 0x00, 0x28, 0xff] => (2048usize, 2048usize), // ATRAC3plus 352 kbps (unofficial)
        other => return Err(format!("Unsupported ATRAC codec_props: {:02x?}", other)),
    };
    let raw_frames = data[ea3_off + 96..].to_vec();
    if raw_frames.is_empty() || raw_frames.len() % frame_bytes != 0 {
        return Err(format!(
            "Raw ATRAC payload len {} not a positive multiple of frame_bytes {}",
            raw_frames.len(),
            frame_bytes
        ));
    }
    if frame_bytes % 8 != 0 {
        return Err("frame_bytes must be a multiple of 8 for DES-CBC".into());
    }
    let frame_count = raw_frames.len() / frame_bytes;
    let duration_ms = (((frame_count as u128) * (samples_per_frame as u128) * 1000) / 44100) as u32;
    Ok(AtracStream {
        codec_props,
        frame_bytes,
        samples_per_frame,
        frame_count,
        duration_ms,
        raw_frames,
    })
}

pub fn parse_mp3_44100(path: &Path, allow_vbr: bool) -> Result<Mp3Stream, String> {
    let data = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;
    let mut start = 0usize;
    if data.len() >= 10 && &data[0..3] == b"ID3" {
        let tag_sz = (((data[6] & 0x7f) as usize) << 21)
            | (((data[7] & 0x7f) as usize) << 14)
            | (((data[8] & 0x7f) as usize) << 7)
            | ((data[9] & 0x7f) as usize);
        start = 10 + tag_sz;
    }
    let mut end = data.len();
    if end >= start + 128 && &data[end - 128..end - 125] == b"TAG" {
        end -= 128;
    }
    const BITRATES: [u32; 16] = [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0];
    let mut pos = start;
    let mut frames = 0usize;
    let mut expected_br: Option<u32> = None;
    let mut expected_idx: u8 = 0;
    let mut is_vbr = false;
    let mut total_br: u64 = 0;
    while pos + 4 <= end {
        let hdr = u32::from_be_bytes(data[pos..pos + 4].try_into().unwrap());
        if ((hdr >> 21) & 0x7FF) != 0x7FF {
            return Err(format!("MP3 sync lost at offset 0x{pos:x}"));
        }
        let ver = (hdr >> 19) & 0x3;
        let layer = (hdr >> 17) & 0x3;
        if ver != 3 || layer != 1 {
            return Err("MP3 must be MPEG-1 Layer III".into());
        }
        let br_idx = ((hdr >> 12) & 0xF) as usize;
        let sr_idx = (hdr >> 10) & 0x3;
        if sr_idx != 0 {
            return Err("MP3 must be 44.1 kHz".into());
        }
        let br = BITRATES[br_idx];
        if br == 0 {
            return Err("Invalid MP3 bitrate index".into());
        }
        if let Some(eb) = expected_br {
            if br != eb {
                if !allow_vbr {
                    return Err("MP3 must be constant bitrate (CBR) when CBR mode is selected".into());
                }
                is_vbr = true;
            }
        } else {
            expected_br = Some(br);
            expected_idx = br_idx as u8;
        }
        total_br += br as u64;
        let padding = ((hdr >> 9) & 0x1) as usize;
        let frame_len = (144 * (br as usize) * 1000) / 44100 + padding;
        if pos + frame_len > end {
            return Err("Truncated MP3 frame".into());
        }
        pos += frame_len;
        frames += 1;
    }
    if frames == 0 || pos != end {
        return Err("Empty or incomplete MP3 stream".into());
    }
    let (mode_byte, br, idx_byte) = if is_vbr || allow_vbr {
        let avg = (total_br / (frames as u64)) as u32;
        // Map average bitrate to nearest MPEG-1 L3 bitrate index
        let mut best_i = 9usize;
        let mut best_diff = u32::MAX;
        for (i, &b) in BITRATES.iter().enumerate() {
            if b > 0 {
                let diff = b.abs_diff(avg);
                if diff < best_diff {
                    best_diff = diff;
                    best_i = i;
                }
            }
        }
        (0x90u8, avg, best_i as u8)
    } else {
        (0x80u8, expected_br.unwrap(), expected_idx)
    };
    let codec_props = [0x03, mode_byte, 0xd0 | idx_byte, 0x10];
    let duration_ms = (((frames as u128) * 1152 * 1000) / 44100) as u32;
    Ok(Mp3Stream {
        codec_props,
        bitrate_kbps: br,
        frame_count: frames,
        duration_ms,
        raw_frames: data[start..end].to_vec(),
    })
}

fn encode_utf16be_text_frame(frame_id: &[u8; 4], text: &str) -> Vec<u8> {
    let mut payload = Vec::new();
    payload.push(0x02);
    for u in text.encode_utf16() {
        payload.extend_from_slice(&u.to_be_bytes());
    }
    let mut frame = Vec::with_capacity(10 + payload.len());
    frame.extend_from_slice(frame_id);
    frame.extend_from_slice(&(payload.len() as u32).to_be_bytes());
    frame.extend_from_slice(&[0u8, 0u8]);
    frame.extend_from_slice(&payload);
    frame
}

fn encode_geob_omg_lsi(lsi_428: &[u8; 428]) -> Vec<u8> {
    let mut payload = Vec::new();
    payload.push(0x02);
    payload.extend_from_slice(b"binary\0");
    payload.extend_from_slice(&[0x00, 0x00]);
    for u in "OMG_LSI".encode_utf16() {
        payload.extend_from_slice(&u.to_be_bytes());
    }
    payload.extend_from_slice(&[0x00, 0x00]);
    payload.extend_from_slice(lsi_428);

    let mut frame = Vec::with_capacity(10 + payload.len());
    frame.extend_from_slice(b"GEOB");
    frame.extend_from_slice(&(payload.len() as u32).to_be_bytes());
    frame.extend_from_slice(&[0u8, 0u8]);
    frame.extend_from_slice(&payload);
    frame
}

pub fn build_openmg_atrac_oma(
    stream: AtracStream,
    meta: &TrackMeta,
    ekb_1d: &[u8],
    share_p_sid: &[u8; 16],
) -> Result<PackedOma, String> {
    let r_val = derive_ekb_root_key_0001001d(ekb_1d)?;
    let m_val: [u8; 8] = random_bytes(8).try_into().unwrap();
    let k_seed: [u8; 8] = random_bytes(8).try_into().unwrap();
    let iv_0: [u8; 8] = random_bytes(8).try_into().unwrap();

    let mut cid32 = [0u8; 32];
    cid32[4..8].copy_from_slice(&[0x01, 0x0f, 0x50, 0x00]);
    cid32[8..24].copy_from_slice(&random_bytes(16));

    let mut lsi = [0u8; 428];
    lsi[0..10].copy_from_slice(&[0x00, 0x01, 0x00, 0x40, 0x00, 0xdc, 0x00, 0x70, 0x00, 0x08]);

    let b1 = &mut lsi[16..80];
    b1[0..12].copy_from_slice(b"KEYRING     ");
    b1[12..16].copy_from_slice(&[0x00, 0x10, 0x00, 0x03]);
    b1[16..24].copy_from_slice(&[0x00, 0x28, 0x00, 0x01, 0x00, 0x03, 0x00, 0x00]);
    b1[28..32].copy_from_slice(&0x0001_001Du32.to_be_bytes());
    let wrapped_m = des3_ede2_ecb(&r_val, &m_val, false);
    b1[32..40].copy_from_slice(&wrapped_m);
    b1[40..48].copy_from_slice(&k_seed);

    lsi[80..300].copy_from_slice(ekb_1d);

    let b3 = &mut lsi[300..412];
    b3[0..12].copy_from_slice(b"!CID        ");
    b3[12..16].copy_from_slice(&[0x00, 0x10, 0x00, 0x02]);
    b3[16..48].copy_from_slice(&cid32);
    b3[48..60].copy_from_slice(b"SHARE_P_SID ");
    b3[60..64].copy_from_slice(&[0x00, 0x10, 0x00, 0x01]);
    b3[64..80].copy_from_slice(share_p_sid);
    b3[80..92].copy_from_slice(b"!REFID      ");
    b3[92..96].copy_from_slice(&[0x00, 0x10, 0x00, 0x01]);
    b3[96..112].copy_from_slice(&[
        0x01, 0x01, 0x00, 0x00, 0x03, 0x01, 0x02, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    ]);

    let s_val = DesKey::new(&m_val).crypt_block([0u8; 8], false);
    let mac = des_cbc_mac(&s_val, &lsi[300..412]);
    lsi[412..420].copy_from_slice(&mac);

    let mut frames = Vec::new();
    frames.extend_from_slice(&encode_geob_omg_lsi(&lsi));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TIT2", &meta.title));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TPE1", &meta.artist));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TALB", &meta.album));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TCON", &meta.genre));
    if frames.len() > 3062 {
        return Err(format!("ID3 frames too large ({} > 3062)", frames.len()));
    }
    let mut ea3_tag = vec![0u8; 3072];
    ea3_tag[0..10].copy_from_slice(&[0x65, 0x61, 0x33, 0x03, 0x00, 0x00, 0x00, 0x00, 0x17, 0x76]);
    ea3_tag[10..10 + frames.len()].copy_from_slice(&frames);

    let mut ea3_hdr = [0u8; 96];
    ea3_hdr[0..8].copy_from_slice(&[0x45, 0x41, 0x33, 0x01, 0x00, 0x60, 0x00, 0x01]);
    ea3_hdr[0x0c..0x20].copy_from_slice(&cid32[4..24]);
    ea3_hdr[0x20..0x24].copy_from_slice(&stream.codec_props);
    ea3_hdr[0x58..0x60].copy_from_slice(&iv_0);

    let e_key = DesKey::new(&m_val).crypt_block(k_seed, false);
    let enc_payload = des_cbc_encrypt(&e_key, iv_0, &stream.raw_frames);

    let mut oma_bytes = Vec::with_capacity(3072 + 96 + enc_payload.len());
    oma_bytes.extend_from_slice(&ea3_tag);
    oma_bytes.extend_from_slice(&ea3_hdr);
    oma_bytes.extend_from_slice(&enc_payload);

    Ok(PackedOma {
        oma_bytes,
        enc_id: 1,
        codec_props: stream.codec_props,
        cid32,
        duration_ms: stream.duration_ms,
    })
}

pub fn build_mp3_oma(
    stream: Mp3Stream,
    meta: &TrackMeta,
    slot: u16,
    unit_key_4b: [u8; 4],
) -> Result<PackedOma, String> {
    let mut cid32 = [0u8; 32];
    cid32[4..8].copy_from_slice(&[0x01, 0x0f, 0x50, 0x00]);
    cid32[8..24].copy_from_slice(&random_bytes(16));

    let mut frames = Vec::new();
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TIT2", &meta.title));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TPE1", &meta.artist));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TALB", &meta.album));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TCON", &meta.genre));
    frames.extend_from_slice(&encode_utf16be_text_frame(b"TLEN", &stream.duration_ms.to_string()));
    if frames.len() > 3062 {
        return Err(format!("ID3 frames too large ({} > 3062)", frames.len()));
    }
    let mut ea3_tag = vec![0u8; 3072];
    ea3_tag[0..10].copy_from_slice(&[0x65, 0x61, 0x33, 0x03, 0x00, 0x00, 0x00, 0x00, 0x17, 0x76]);
    ea3_tag[10..10 + frames.len()].copy_from_slice(&frames);

    let mut ea3_hdr = [0u8; 96];
    ea3_hdr[0..8].copy_from_slice(&[0x45, 0x41, 0x33, 0x01, 0x00, 0x60, 0xFF, 0xFE]);
    ea3_hdr[0x0c..0x20].copy_from_slice(&cid32[4..24]);
    ea3_hdr[0x20..0x24].copy_from_slice(&stream.codec_props);
    ea3_hdr[0x24..0x28].copy_from_slice(&stream.duration_ms.to_be_bytes());
    ea3_hdr[0x28..0x2c].copy_from_slice(&(stream.frame_count as u32).to_be_bytes());

    let key4 = derive_mp3_xor_key(slot, unit_key_4b);
    let enc_payload = xor_mp3_payload(&stream.raw_frames, key4);

    let mut oma_bytes = Vec::with_capacity(3072 + 96 + enc_payload.len());
    oma_bytes.extend_from_slice(&ea3_tag);
    oma_bytes.extend_from_slice(&ea3_hdr);
    oma_bytes.extend_from_slice(&enc_payload);

    Ok(PackedOma {
        oma_bytes,
        enc_id: 0x0000_FFFE,
        codec_props: stream.codec_props,
        cid32,
        duration_ms: stream.duration_ms,
    })
}

pub fn locate_omg_lsi_offset(data: &[u8]) -> Result<usize, String> {
    if data.len() < 512 || &data[0..3] != b"ea3" {
        return Err("Missing ea3 tag".into());
    }
    let tag_sz = (((data[6] & 0x7f) as usize) << 21)
        | (((data[7] & 0x7f) as usize) << 14)
        | (((data[8] & 0x7f) as usize) << 7)
        | ((data[9] & 0x7f) as usize);
    let scan_end = (10 + tag_sz).min(data.len());
    let mut pos = 10usize;
    while pos + 10 <= scan_end {
        let fid = &data[pos..pos + 4];
        if fid == [0, 0, 0, 0] {
            break;
        }
        let fsz = u32::from_be_bytes(data[pos + 4..pos + 8].try_into().unwrap()) as usize;
        if pos + 10 + fsz > scan_end {
            break;
        }
        let body = &data[pos + 10..pos + 10 + fsz];
        if fid == b"GEOB" {
            let mime_end = body[1..].iter().position(|&b| b == 0).ok_or("GEOB mime NUL missing")? + 1;
            let rest = &body[mime_end + 1..];
            let mut j = 0;
            while j + 1 < rest.len() && !(rest[j] == 0 && rest[j + 1] == 0) { j += 2; }
            let dstart = j + 2;
            let mut k = dstart;
            while k + 1 < rest.len() && !(rest[k] == 0 && rest[k + 1] == 0) { k += 2; }
            let desc_u16: Vec<u16> = rest[dstart..k]
                .chunks_exact(2)
                .map(|c| u16::from_be_bytes([c[0], c[1]]))
                .collect();
            if String::from_utf16_lossy(&desc_u16) == "OMG_LSI" {
                let lsi_off = pos + 10 + mime_end + 1 + k + 2;
                if lsi_off + 420 > scan_end {
                    return Err("OMG_LSI truncated inside ea3 tag".into());
                }
                return Ok(lsi_off);
            }
        }
        pos += 10 + fsz;
    }
    Err("Missing GEOB OMG_LSI".into())
}

pub fn verify_oma_firmware_rules(oma_path: &Path, srcidlst_path: &Path) -> Result<(), String> {
    let mut f = File::open(oma_path).map_err(|e| format!("open {}: {e}", oma_path.display()))?;
    let meta_len = f.metadata().map_err(|e| format!("stat {}: {e}", oma_path.display()))?.len() as usize;
    if meta_len < 106 {
        return Err("File too short for ea3+EA3 header".into());
    }
    let mut id3_hdr = [0u8; 10];
    f.read_exact(&mut id3_hdr).map_err(|e| format!("read id3 hdr {}: {e}", oma_path.display()))?;
    if &id3_hdr[0..3] != b"ea3" {
        return Err("Missing ea3 tag".into());
    }
    let tag_sz = (((id3_hdr[6] & 0x7f) as usize) << 21)
        | (((id3_hdr[7] & 0x7f) as usize) << 14)
        | (((id3_hdr[8] & 0x7f) as usize) << 7)
        | ((id3_hdr[9] & 0x7f) as usize);
    let ea3_off = 10 + tag_sz;
    if ea3_off + 96 > meta_len {
        return Err("ea3_off+96 exceeds file length".into());
    }
    let mut ea3 = [0u8; 96];
    f.seek(SeekFrom::Start(ea3_off as u64)).map_err(|e| format!("seek ea3: {e}"))?;
    f.read_exact(&mut ea3).map_err(|e| format!("read EA3: {e}"))?;
    if &ea3[0..3] != b"EA3" || ea3[3] != 1 || u16::from_be_bytes([ea3[4], ea3[5]]) != 96 {
        return Err("EA3 header malformed".into());
    }
    let enc_id = u16::from_be_bytes([ea3[6], ea3[7]]);
    if enc_id == 0xFFFE {
        // MP3 XOR mode
        if ea3[0x20] != 0x03 {
            return Err("encID=0xFFFE expected MP3 codec byte 0x03".into());
        }
        return Ok(());
    }
    if enc_id != 0x0001 {
        return Err(format!("Unsupported encID 0x{enc_id:04x} (firmware 0x2235b8 MG ERROR)"));
    }

    let tag_prefix_len = ea3_off.min(4096);
    let mut data = vec![0u8; tag_prefix_len];
    f.seek(SeekFrom::Start(0)).map_err(|e| format!("seek 0: {e}"))?;
    f.read_exact(&mut data).map_err(|e| format!("read tag prefix: {e}"))?;

    let lsi_off = locate_omg_lsi_offset(&data)?;
    let lsi = &data[lsi_off..lsi_off + 420];
    let l1 = u16::from_be_bytes([lsi[2], lsi[3]]) as usize;
    let l2 = u16::from_be_bytes([lsi[4], lsi[5]]) as usize;
    let l3 = u16::from_be_bytes([lsi[6], lsi[7]]) as usize;
    let l4 = u16::from_be_bytes([lsi[8], lsi[9]]) as usize;
    if (l1, l2, l3, l4) != (64, 220, 112, 8) {
        return Err(format!("Unexpected OMG_LSI block lens ({l1},{l2},{l3},{l4})"));
    }
    let b1 = &lsi[16..80];
    let b2 = &lsi[80..300];
    let b3 = &lsi[300..412];
    let b4 = &lsi[412..420];

    let r_val = derive_ekb_root_key_0001001d(b2)?;
    let m_val: [u8; 8] = des3_ede2_ecb(&r_val, &b1[32..40], true).try_into().unwrap();
    let s_val = DesKey::new(&m_val).crypt_block([0u8; 8], false);
    if des_cbc_mac(&s_val, b3) != b4 {
        return Err("OMG_LSI Block-4 DES-CBC-MAC mismatch (0x300313 MG ERROR)".into());
    }
    let sid = &b3[64..80];
    if sid.iter().any(|&b| b != 0) {
        let src = fs::read(srcidlst_path).map_err(|e| format!("read SRCIDLST: {e}"))?;
        let cnt = u16::from_be_bytes([src[4], src[5]]) as usize;
        let found = (0..cnt).any(|i| &src[16 + i * 32..32 + i * 32] == sid);
        if !found {
            return Err("SHARE_P_SID not present in SRCIDLST.DAT (0x300213 CANNOT PLAY)".into());
        }
    }
    if b3[96] != 1 || (b3[101] != 1 && b3[101] != 2) {
        return Err("Invalid !REFID policy bytes".into());
    }
    if &ea3[0x0c..0x20] != &b3[20..40] {
        return Err("EA3 CID != OMG_LSI !CID".into());
    }
    Ok(())
}

pub fn resign_oma_share_p_sid(oma_path: &Path, srcidlst_path: &Path) -> Result<(), String> {
    let src = fs::read(srcidlst_path).map_err(|e| format!("read {}: {e}", srcidlst_path.display()))?;
    if src.len() < 48 {
        return Err("SRCIDLST.DAT too short".into());
    }
    let ver = u16::from_be_bytes([src[0], src[1]]);
    let cnt = u16::from_be_bytes([src[4], src[5]]);
    if ver != 1 || cnt < 1 {
        return Err(format!("Unexpected SRCIDLST ver={ver} cnt={cnt}"));
    }
    let new_sid: [u8; 16] = src[16..32].try_into().unwrap();

    let mut f = OpenOptions::new()
        .read(true)
        .write(true)
        .open(oma_path)
        .map_err(|e| format!("open rw {}: {e}", oma_path.display()))?;
    let mut hdr = vec![0u8; 2048];
    f.read_exact(&mut hdr).map_err(|e| format!("read hdr {}: {e}", oma_path.display()))?;

    let lsi_off = locate_omg_lsi_offset(&hdr)?;
    let lsi = &hdr[lsi_off..lsi_off + 420];
    let l1 = u16::from_be_bytes([lsi[2], lsi[3]]) as usize;
    let l2 = u16::from_be_bytes([lsi[4], lsi[5]]) as usize;
    let l3 = u16::from_be_bytes([lsi[6], lsi[7]]) as usize;
    let l4 = u16::from_be_bytes([lsi[8], lsi[9]]) as usize;
    if (l1, l2, l3, l4) != (64, 220, 112, 8) {
        return Err(format!("Unexpected OMG_LSI lens ({l1},{l2},{l3},{l4})"));
    }
    if &lsi[300 + 48..300 + 60] != b"SHARE_P_SID " {
        return Err("Unexpected Block 3 SHARE_P_SID tag offset".into());
    }
    let r_val = derive_ekb_root_key_0001001d(&lsi[80..300])?;
    let m_val: [u8; 8] = des3_ede2_ecb(&r_val, &lsi[16 + 32..16 + 40], true).try_into().unwrap();
    let s_val = DesKey::new(&m_val).crypt_block([0u8; 8], false);
    if des_cbc_mac(&s_val, &lsi[300..412]) != lsi[412..420] {
        return Err("Existing Block-4 MAC did not verify".into());
    }

    let mut updated_hdr = hdr.clone();
    let sid_off = lsi_off + 300 + 64;
    let mac_off = lsi_off + 412;
    updated_hdr[sid_off..sid_off + 16].copy_from_slice(&new_sid);
    let new_mac = des_cbc_mac(&s_val, &updated_hdr[lsi_off + 300..lsi_off + 412]);
    updated_hdr[mac_off..mac_off + 8].copy_from_slice(&new_mac);

    f.seek(SeekFrom::Start(sid_off as u64)).map_err(|e| format!("seek sid: {e}"))?;
    f.write_all(&new_sid).map_err(|e| format!("write sid: {e}"))?;
    f.seek(SeekFrom::Start(mac_off as u64)).map_err(|e| format!("seek mac: {e}"))?;
    f.write_all(&new_mac).map_err(|e| format!("write mac: {e}"))?;
    f.sync_data().map_err(|e| format!("sync: {e}"))?;
    drop(f);

    verify_oma_firmware_rules(oma_path, srcidlst_path)
}
