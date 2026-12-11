//! Pure-Rust FIPS-46 DES, 2-key 3DES (EDE2), DES-CBC, DES-CBC-MAC,
//! public LGPL FFmpeg omadec.c LEAF_TABLE EKB 0001001D unwrap,
//! NW-E407 MP3 encID=0xFFFE XOR key derivation, and pure-Rust SHA-256.

#[cfg(not(windows))]
use std::fs::File;
#[cfg(not(windows))]
use std::io::Read;

// ============================================================================
// DES / 3DES-EDE2 / DES-CBC / DES-CBC-MAC (FIPS 46-3)
// ============================================================================

const IP: [u8; 64] = [
    58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4,
    62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
    57,49,41,33,25,17,9,1,  59,51,43,35,27,19,11,3,
    61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7,
];
const FP: [u8; 64] = [
    40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31,
    38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
    36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27,
    34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25,
];
const E_TABLE: [u8; 48] = [
    32,1,2,3,4,5,     4,5,6,7,8,9,
    8,9,10,11,12,13,  12,13,14,15,16,17,
    16,17,18,19,20,21, 20,21,22,23,24,25,
    24,25,26,27,28,29, 28,29,30,31,32,1,
];
const P_TABLE: [u8; 32] = [
    16,7,20,21,29,12,28,17, 1,15,23,26,5,18,31,10,
    2,8,24,14,32,27,3,9,    19,13,30,6,22,11,4,25,
];
const PC1: [u8; 56] = [
    57,49,41,33,25,17,9,  1,58,50,42,34,26,18,
    10,2,59,51,43,35,27,  19,11,3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22,
    14,6,61,53,45,37,29,  21,13,5,28,20,12,4,
];
const PC2: [u8; 48] = [
    14,17,11,24,1,5,  3,28,15,6,21,10,
    23,19,12,4,26,8,  16,7,27,20,13,2,
    41,52,31,37,47,55, 30,40,51,45,33,48,
    44,49,39,56,34,53, 46,42,50,36,29,32,
];
const SHIFTS: [u32; 16] = [1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1];
const SBOX: [[u8; 64]; 8] = [
    [14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7, 0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,
     4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0, 15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13],
    [15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10, 3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,
     0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15, 13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9],
    [10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8, 13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,
     13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7, 1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12],
    [7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15, 13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,
     10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4, 3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14],
    [2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9, 14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,
     4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14, 11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3],
    [12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11, 10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,
     9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6, 4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13],
    [4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1, 13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,
     1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2, 6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12],
    [13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7, 1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,
     7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8, 2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11],
];

fn permute(val: u64, table: &[u8], in_bits: usize) -> u64 {
    let mut out = 0u64;
    for &pos in table {
        out <<= 1;
        out |= (val >> (in_bits - pos as usize)) & 1;
    }
    out
}

#[derive(Clone, Copy)]
pub struct DesKey {
    subkeys: [u64; 16],
}

impl DesKey {
    pub fn new(key: &[u8; 8]) -> Self {
        let k = u64::from_be_bytes(*key);
        let k56 = permute(k, &PC1, 64);
        let mut c = ((k56 >> 28) & 0x0FFF_FFFF) as u32;
        let mut d = (k56 & 0x0FFF_FFFF) as u32;
        let mut subkeys = [0u64; 16];
        for i in 0..16 {
            let s = SHIFTS[i];
            c = ((c << s) | (c >> (28 - s))) & 0x0FFF_FFFF;
            d = ((d << s) | (d >> (28 - s))) & 0x0FFF_FFFF;
            let cd = ((c as u64) << 28) | (d as u64);
            subkeys[i] = permute(cd, &PC2, 56);
        }
        Self { subkeys }
    }

    pub fn crypt_block(&self, block: [u8; 8], decrypt: bool) -> [u8; 8] {
        let x = permute(u64::from_be_bytes(block), &IP, 64);
        let mut l = (x >> 32) as u32;
        let mut r = x as u32;
        for round in 0..16 {
            let sk = if decrypt { self.subkeys[15 - round] } else { self.subkeys[round] };
            let er = permute(r as u64, &E_TABLE, 32) ^ sk;
            let mut s_out = 0u32;
            for box_idx in 0..8 {
                let six = ((er >> (42 - box_idx * 6)) & 0x3F) as usize;
                let row = ((six & 0x20) >> 4) | (six & 1);
                let col = (six >> 1) & 0x0F;
                s_out = (s_out << 4) | (SBOX[box_idx][row * 16 + col] as u32);
            }
            let f = permute(s_out as u64, &P_TABLE, 32) as u32;
            let next_l = r;
            let next_r = l ^ f;
            l = next_l;
            r = next_r;
        }
        let rl = ((r as u64) << 32) | (l as u64);
        permute(rl, &FP, 64).to_be_bytes()
    }
}

pub fn des3_ede2_ecb(key16: &[u8; 16], data: &[u8], decrypt: bool) -> Vec<u8> {
    assert!(data.len() % 8 == 0);
    let k1 = DesKey::new(key16[0..8].try_into().unwrap());
    let k2 = DesKey::new(key16[8..16].try_into().unwrap());
    let mut out = Vec::with_capacity(data.len());
    for chunk in data.chunks_exact(8) {
        let b: [u8; 8] = chunk.try_into().unwrap();
        let res = if decrypt {
            let t1 = k1.crypt_block(b, true);
            let t2 = k2.crypt_block(t1, false);
            k1.crypt_block(t2, true)
        } else {
            let t1 = k1.crypt_block(b, false);
            let t2 = k2.crypt_block(t1, true);
            k1.crypt_block(t2, false)
        };
        out.extend_from_slice(&res);
    }
    out
}

pub fn des_cbc_encrypt(key8: &[u8; 8], iv: [u8; 8], data: &[u8]) -> Vec<u8> {
    assert!(data.len() % 8 == 0);
    let k = DesKey::new(key8);
    let mut out = Vec::with_capacity(data.len());
    let mut prev = iv;
    for chunk in data.chunks_exact(8) {
        let mut x = [0u8; 8];
        for i in 0..8 {
            x[i] = chunk[i] ^ prev[i];
        }
        let ct = k.crypt_block(x, false);
        out.extend_from_slice(&ct);
        prev = ct;
    }
    out
}

pub fn des_cbc_mac(key8: &[u8; 8], data: &[u8]) -> [u8; 8] {
    assert!(data.len() % 8 == 0 && !data.is_empty());
    let k = DesKey::new(key8);
    let mut prev = [0u8; 8];
    for chunk in data.chunks_exact(8) {
        let mut x = [0u8; 8];
        for i in 0..8 {
            x[i] = chunk[i] ^ prev[i];
        }
        prev = k.crypt_block(x, false);
    }
    prev
}

#[cfg(not(windows))]
pub fn random_bytes(len: usize) -> Vec<u8> {
    let mut f = File::open("/dev/urandom").expect("open /dev/urandom");
    let mut buf = vec![0u8; len];
    f.read_exact(&mut buf).expect("read /dev/urandom");
    buf
}

#[cfg(windows)]
pub fn random_bytes(len: usize) -> Vec<u8> {
    // advapi32!SystemFunction036 (RtlGenRandom) is available on Windows XP SP3 through Windows 11.
    #[link(name = "advapi32")]
    extern "system" {
        fn SystemFunction036(random_buffer: *mut u8, random_buffer_length: u32) -> u8;
    }
    let mut buf = vec![0u8; len];
    let ok = unsafe { SystemFunction036(buf.as_mut_ptr(), buf.len() as u32) };
    assert_ne!(ok, 0, "RtlGenRandom (SystemFunction036) failed");
    buf
}

// ============================================================================
// Public LGPL FFmpeg omadec.c LEAF_TABLE + EKB 0001001D root key derivation
// ============================================================================

const LEAF_TABLE: [u64; 6] = [
    0xd79e8283acea4620, 0x7a9762f445afd0d8,
    0x354d60a60b8c79f1, 0x584e1cde00b07aee,
    0x1573cd93da7df623, 0x47f98d79620dd535,
];

pub fn derive_ekb_root_key_0001001d(ekb: &[u8]) -> Result<[u8; 16], String> {
    if ekb.len() != 220 || &ekb[0..4] != b"EKB " {
        return Err(format!("Unexpected EKB 0001001D size/magic: {}", ekb.len()));
    }
    let pos = 32usize;
    let rid = u32::from_be_bytes(ekb[pos..pos + 4].try_into().unwrap());
    if rid != 0x0001_001D {
        return Err(format!("Unexpected EKB RID: 0x{rid:08x}"));
    }
    let taglen = u32::from_be_bytes(ekb[pos + 32..pos + 36].try_into().unwrap()) as usize;
    let entry_off = pos + 44 + taglen + 2 * 16;
    if entry_off + 16 > ekb.len() {
        return Err("EKB entry out of bounds".into());
    }
    let mut n_val = [0u8; 16];
    n_val[0..8].copy_from_slice(&LEAF_TABLE[2].to_le_bytes());
    n_val[8..16].copy_from_slice(&LEAF_TABLE[3].to_le_bytes());
    let r = des3_ede2_ecb(&n_val, &ekb[entry_off..entry_off + 16], true);
    Ok(r.try_into().unwrap())
}

// ============================================================================
// NW-E407 MP3 encID=0xFFFE 4-byte XOR transform (firmware 0x224390)
// ============================================================================

pub fn derive_mp3_xor_key(slot: u16, unit_key_4b: [u8; 4]) -> [u8; 4] {
    let base = (slot as u32)
        .wrapping_mul(0x5296_E435)
        .wrapping_add(0x0000_2465);
    let dv = u32::from_be_bytes(unit_key_4b);
    (base ^ dv).to_be_bytes()
}

pub fn xor_mp3_payload(payload: &[u8], key4: [u8; 4]) -> Vec<u8> {
    let mut out = Vec::with_capacity(payload.len());
    for (i, &b) in payload.iter().enumerate() {
        out.push(b ^ key4[i & 3]);
    }
    out
}

// ============================================================================
// Pure-Rust SHA-256 (FIPS 180-4) for verified backups & manifests
// ============================================================================

const SHA256_K: [u32; 64] = [
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
];

pub fn sha256_bytes(data: &[u8]) -> [u8; 32] {
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];
    let bit_len = (data.len() as u64) * 8;
    let mut msg = data.to_vec();
    msg.push(0x80);
    while (msg.len() % 64) != 56 {
        msg.push(0);
    }
    msg.extend_from_slice(&bit_len.to_be_bytes());
    for block in msg.chunks_exact(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes(block[i * 4..i * 4 + 4].try_into().unwrap());
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = h;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let t1 = hh.wrapping_add(s1).wrapping_add(ch).wrapping_add(SHA256_K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = s0.wrapping_add(maj);
            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(t1);
            d = c;
            c = b;
            b = a;
            a = t1.wrapping_add(t2);
        }
        h[0] = h[0].wrapping_add(a);
        h[1] = h[1].wrapping_add(b);
        h[2] = h[2].wrapping_add(c);
        h[3] = h[3].wrapping_add(d);
        h[4] = h[4].wrapping_add(e);
        h[5] = h[5].wrapping_add(f);
        h[6] = h[6].wrapping_add(g);
        h[7] = h[7].wrapping_add(hh);
    }
    let mut out = [0u8; 32];
    for (i, v) in h.iter().enumerate() {
        out[i * 4..i * 4 + 4].copy_from_slice(&v.to_be_bytes());
    }
    out
}

pub fn hex_encode(bytes: &[u8]) -> String {
    let mut s = String::with_capacity(bytes.len() * 2);
    for &b in bytes {
        use std::fmt::Write;
        let _ = write!(&mut s, "{b:02x}");
    }
    s
}

pub fn fips_self_test() -> Result<(), String> {
    let k = DesKey::new(&[0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1]);
    let ct = k.crypt_block([0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF], false);
    if ct != [0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05] {
        return Err("DES FIPS encrypt failed".into());
    }
    if k.crypt_block(ct, true) != [0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF] {
        return Err("DES FIPS decrypt failed".into());
    }
    let sh = hex_encode(&sha256_bytes(b"abc"));
    if sh != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" {
        return Err("SHA-256 NIST test vector failed".into());
    }
    Ok(())
}
