//! macOS Walkman volume discovery, disk space inspection, unit MP3 key lookup
//! (never printed/exported), and safe ejection via diskutil.

use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Clone, Debug)]
pub struct WalkmanDevice {
    pub volume_name: String,
    pub mount_path: PathBuf,
    pub omgaudio_path: PathBuf,
    pub free_bytes: u64,
    pub total_bytes: u64,
    pub has_ekb_1d: bool,
    pub has_srcidlst: bool,
    pub has_mp3_unit_key: bool,
}

fn volume_space(path: &Path) -> (u64, u64) {
    // Use POSIX df -k to avoid unsafe libc FFI while staying 0-dependency
    let out = Command::new("/bin/df").args(["-k"]).arg(path).output();
    if let Ok(o) = out {
        if o.status.success() {
            let txt = String::from_utf8_lossy(&o.stdout);
            if let Some(line) = txt.lines().nth(1) {
                let cols: Vec<&str> = line.split_whitespace().collect();
                if cols.len() >= 4 {
                    let total_k = cols[1].parse::<u64>().unwrap_or(0);
                    let avail_k = cols[3].parse::<u64>().unwrap_or(0);
                    return (avail_k * 1024, total_k * 1024);
                }
            }
        }
    }
    (0, 0)
}

/// Resolve the 4-byte MP3 XOR unit key from either `<volume>/MP3FM/DvID.dat`
/// or the private user keystore `~/Library/Application Support/WalkmanWorkbench/UnitKeyStore/unit-key.bin`.
/// Never logs or prints key bytes.
pub fn resolve_mp3_unit_key(volume_root: &Path) -> Option<[u8; 4]> {
    // 1. Check standard Sony MP3FM/DvID.dat on volume (bytes 0x0A..0x0E)
    for rel in ["MP3FM/DvID.dat", "DvID.dat"] {
        let p = volume_root.join(rel);
        if let Ok(data) = fs::read(&p) {
            if data.len() >= 14 {
                return Some(data[10..14].try_into().unwrap());
            }
        }
    }
    // 2. Check private macOS unit key store (4-byte or 16-byte DvID)
    if let Ok(home) = env::var("HOME") {
        let p = Path::new(&home)
            .join("Library/Application Support/WalkmanWorkbench/UnitKeyStore/unit-key.bin");
        if let Ok(data) = fs::read(&p) {
            if data.len() == 4 {
                return Some(data[0..4].try_into().unwrap());
            } else if data.len() >= 14 {
                return Some(data[10..14].try_into().unwrap());
            }
        }
    }
    None
}

pub fn discover_walkman_devices() -> Vec<WalkmanDevice> {
    let mut found = Vec::new();
    let vols = Path::new("/Volumes");
    let entries = match fs::read_dir(vols) {
        Ok(e) => e,
        Err(_) => return found,
    };
    for entry in entries.flatten() {
        let mount = entry.path();
        if !mount.is_dir() {
            continue;
        }
        let omgaudio = mount.join("OMGAUDIO");
        if omgaudio.join("04CNTINF.DAT").is_file() && omgaudio.join("01TREE01.DAT").is_file() {
            let (free_bytes, total_bytes) = volume_space(&mount);
            found.push(WalkmanDevice {
                volume_name: entry.file_name().to_string_lossy().into_owned(),
                has_ekb_1d: omgaudio.join("0001001D.DAT").is_file(),
                has_srcidlst: omgaudio.join("SRCIDLST.DAT").is_file(),
                has_mp3_unit_key: resolve_mp3_unit_key(&mount).is_some(),
                mount_path: mount,
                omgaudio_path: omgaudio,
                free_bytes,
                total_bytes,
            });
        }
    }
    found
}

pub fn safe_eject(volume_root: &Path) -> Result<String, String> {
    let omgaudio = volume_root.join("OMGAUDIO");
    if omgaudio.is_dir() {
        let _ = crate::catalog::count_and_clean_sidecars(&omgaudio, true);
    }
    let out = Command::new("/usr/sbin/diskutil")
        .arg("eject")
        .arg(volume_root)
        .output()
        .map_err(|e| format!("spawn diskutil: {e}"))?;
    if !out.status.success() {
        return Err(format!(
            "diskutil eject failed: {} {}",
            String::from_utf8_lossy(&out.stdout),
            String::from_utf8_lossy(&out.stderr)
        ));
    }
    Ok(String::from_utf8_lossy(&out.stdout).trim().to_string())
}
