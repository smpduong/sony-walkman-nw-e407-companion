//! Cross-platform Walkman volume discovery, disk space inspection, unit MP3 key lookup
//! (never printed/exported), and safe ejection (macOS diskutil + Windows Win32 IOCTL/Shell).
//!
//! Uses only standard USB Mass Storage (Windows built-in USBSTOR.SYS / macOS IOUSBMassStorage) —
//! requires ZERO Sony drivers and never touches system boot drivers.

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

#[cfg(not(windows))]
fn volume_space(path: &Path) -> (u64, u64) {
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

#[cfg(windows)]
mod win32 {
    use std::ffi::OsStr;
    use std::os::windows::ffi::OsStrExt;
    use std::path::Path;

    #[link(name = "kernel32")]
    extern "system" {
        pub fn GetLogicalDrives() -> u32;
        pub fn GetDiskFreeSpaceExW(
            lp_directory_name: *const u16,
            lp_free_bytes_available: *mut u64,
            lp_total_number_of_bytes: *mut u64,
            lp_total_number_of_free_bytes: *mut u64,
        ) -> i32;
        pub fn GetVolumeInformationW(
            lp_root_path_name: *const u16,
            lp_volume_name_buffer: *mut u16,
            n_volume_name_size: u32,
            lp_volume_serial_number: *mut u32,
            lp_maximum_component_length: *mut u32,
            lp_file_system_flags: *mut u32,
            lp_file_system_name_buffer: *mut u16,
            n_file_system_name_size: u32,
        ) -> i32;
        pub fn CreateFileW(
            lp_file_name: *const u16,
            dw_desired_access: u32,
            dw_share_mode: u32,
            lp_security_attributes: *mut core::ffi::c_void,
            dw_creation_disposition: u32,
            dw_flags_and_attributes: u32,
            h_template_file: *mut core::ffi::c_void,
        ) -> isize;
        pub fn DeviceIoControl(
            h_device: isize,
            dw_io_control_code: u32,
            lp_in_buffer: *mut core::ffi::c_void,
            n_in_buffer_size: u32,
            lp_out_buffer: *mut core::ffi::c_void,
            n_out_buffer_size: u32,
            lp_bytes_returned: *mut u32,
            lp_overlapped: *mut core::ffi::c_void,
        ) -> i32;
        pub fn CloseHandle(h_object: isize) -> i32;
    }

    pub fn to_wide_nul(s: &OsStr) -> Vec<u16> {
        s.encode_wide().chain(std::iter::once(0)).collect()
    }

    pub fn disk_space(path: &Path) -> (u64, u64) {
        let w = to_wide_nul(path.as_os_str());
        let mut avail: u64 = 0;
        let mut total: u64 = 0;
        let mut free: u64 = 0;
        let ok = unsafe { GetDiskFreeSpaceExW(w.as_ptr(), &mut avail, &mut total, &mut free) };
        if ok != 0 {
            (avail, total)
        } else {
            (0, 0)
        }
    }

    pub fn volume_label(root: &Path) -> String {
        let w = to_wide_nul(root.as_os_str());
        let mut buf = [0u16; 261];
        let ok = unsafe {
            GetVolumeInformationW(
                w.as_ptr(),
                buf.as_mut_ptr(),
                buf.len() as u32,
                core::ptr::null_mut(),
                core::ptr::null_mut(),
                core::ptr::null_mut(),
                core::ptr::null_mut(),
                0,
            )
        };
        if ok != 0 {
            let len = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
            let s = String::from_utf16_lossy(&buf[..len]);
            if !s.is_empty() {
                return s;
            }
        }
        root.display().to_string()
    }

    pub fn eject_drive_letter(letter: char) -> Result<String, String> {
        const GENERIC_READ: u32 = 0x8000_0000;
        const GENERIC_WRITE: u32 = 0x4000_0000;
        const FILE_SHARE_READ: u32 = 0x0000_0001;
        const FILE_SHARE_WRITE: u32 = 0x0000_0002;
        const OPEN_EXISTING: u32 = 3;
        const INVALID_HANDLE_VALUE: isize = -1;
        const FSCTL_LOCK_VOLUME: u32 = 0x0009_0018;
        const FSCTL_DISMOUNT_VOLUME: u32 = 0x0009_0020;
        const IOCTL_STORAGE_EJECT_MEDIA: u32 = 0x002D_4808;

        let dev_path = format!(r"\\.\{letter}:");
        let w = to_wide_nul(OsStr::new(&dev_path));
        let h = unsafe {
            CreateFileW(
                w.as_ptr(),
                GENERIC_READ | GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                core::ptr::null_mut(),
                OPEN_EXISTING,
                0,
                core::ptr::null_mut(),
            )
        };
        if h == INVALID_HANDLE_VALUE {
            return Err(format!("Could not open volume {letter}: for eject"));
        }
        let mut bytes_ret: u32 = 0;
        let locked = unsafe {
            DeviceIoControl(
                h,
                FSCTL_LOCK_VOLUME,
                core::ptr::null_mut(),
                0,
                core::ptr::null_mut(),
                0,
                &mut bytes_ret,
                core::ptr::null_mut(),
            )
        };
        let dismounted = unsafe {
            DeviceIoControl(
                h,
                FSCTL_DISMOUNT_VOLUME,
                core::ptr::null_mut(),
                0,
                core::ptr::null_mut(),
                0,
                &mut bytes_ret,
                core::ptr::null_mut(),
            )
        };
        let ejected = unsafe {
            DeviceIoControl(
                h,
                IOCTL_STORAGE_EJECT_MEDIA,
                core::ptr::null_mut(),
                0,
                core::ptr::null_mut(),
                0,
                &mut bytes_ret,
                core::ptr::null_mut(),
            )
        };
        unsafe { CloseHandle(h) };
        if ejected != 0 || (locked != 0 && dismounted != 0) {
            Ok(format!("Drive {letter}: dismounted and ejected"))
        } else {
            Err(format!("Drive {letter}: busy — close open Explorer windows and retry"))
        }
    }
}

/// Resolve the 4-byte MP3 XOR unit key from either `<volume>/MP3FM/DvID.dat`
/// or the private user keystore. Never logs or prints key bytes.
pub fn resolve_mp3_unit_key(volume_root: &Path) -> Option<[u8; 4]> {
    for rel in ["MP3FM/DvID.dat", "DvID.dat"] {
        let p = volume_root.join(rel);
        if let Ok(data) = fs::read(&p) {
            if data.len() >= 14 {
                return Some(data[10..14].try_into().unwrap());
            }
        }
    }

    let mut key_candidates: Vec<PathBuf> = Vec::new();
    if let Ok(env_p) = env::var("WALKMAN_UNIT_KEY") {
        key_candidates.push(PathBuf::from(env_p));
    }
    #[cfg(windows)]
    {
        for var in ["APPDATA", "LOCALAPPDATA"] {
            if let Ok(base) = env::var(var) {
                key_candidates.push(Path::new(&base).join("WalkmanCompanion").join("unit-key.bin"));
                key_candidates.push(Path::new(&base).join("WalkmanWorkbench").join("UnitKeyStore").join("unit-key.bin"));
            }
        }
        if let Ok(profile) = env::var("USERPROFILE") {
            key_candidates.push(Path::new(&profile).join(".walkman-companion").join("unit-key.bin"));
        }
    }
    #[cfg(not(windows))]
    {
        if let Ok(home) = env::var("HOME") {
            key_candidates.push(
                Path::new(&home)
                    .join("Library/Application Support/WalkmanWorkbench/UnitKeyStore/unit-key.bin"),
            );
            key_candidates.push(
                Path::new(&home)
                    .join("Library/Application Support/WalkmanCompanion/unit-key.bin"),
            );
        }
    }

    for p in key_candidates {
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

#[cfg(not(windows))]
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

#[cfg(windows)]
pub fn discover_walkman_devices() -> Vec<WalkmanDevice> {
    let mut found = Vec::new();
    let mask = unsafe { win32::GetLogicalDrives() };
    // Skip A:, B:, C: (bit 0, 1, 2); scan D:..Z:
    for bit in 3u32..26u32 {
        if (mask & (1u32 << bit)) == 0 {
            continue;
        }
        let letter = (b'A' + bit as u8) as char;
        let mount = PathBuf::from(format!(r"{letter}:\"));
        let omgaudio = mount.join("OMGAUDIO");
        if omgaudio.join("04CNTINF.DAT").is_file() && omgaudio.join("01TREE01.DAT").is_file() {
            let (free_bytes, total_bytes) = win32::disk_space(&mount);
            let label = win32::volume_label(&mount);
            let display = if label.eq_ignore_ascii_case(&format!(r"{letter}:\")) {
                format!("Walkman ({letter}:)")
            } else {
                format!("{label} ({letter}:)")
            };
            found.push(WalkmanDevice {
                volume_name: display,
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

#[cfg(not(windows))]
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

#[cfg(windows)]
pub fn safe_eject(volume_root: &Path) -> Result<String, String> {
    let omgaudio = volume_root.join("OMGAUDIO");
    if omgaudio.is_dir() {
        let _ = crate::catalog::count_and_clean_sidecars(&omgaudio, true);
    }
    let s = volume_root.to_string_lossy();
    let letter = s
        .chars()
        .next()
        .filter(|c| c.is_ascii_alphabetic())
        .map(|c| c.to_ascii_uppercase())
        .ok_or_else(|| format!("Invalid Windows drive path: {}", volume_root.display()))?;
    match win32::eject_drive_letter(letter) {
        Ok(msg) => Ok(msg),
        Err(first_err) => {
            // Fallback to Windows Shell Eject verb
            let ps_script = format!(
                "(New-Object -comObject Shell.Application).Namespace(17).ParseName('{letter}:').InvokeVerb('Eject')"
            );
            let mut cmd = Command::new("powershell.exe");
            cmd.args(["-NoProfile", "-WindowStyle", "Hidden", "-Command", &ps_script]);
            #[cfg(windows)]
            {
                use std::os::windows::process::CommandExt;
                cmd.creation_flags(0x0800_0000);
            }
            if let Ok(out) = cmd.output() {
                if out.status.success() {
                    return Ok(format!("Requested Windows Shell eject for {letter}:"));
                }
            }
            Err(first_err)
        }
    }
}
