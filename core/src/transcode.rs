//! Audio probing & transcoding pipeline (FLAC/WAV/AIFF/M4A/ALAC/MP3/OGG/Opus/OMA ->
//! NW-E407 ATRAC3plus 64/256, ATRAC3 LP4 66 / LP2 132, or MP3 32..320 CBR).

use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;

use crate::oma::TrackMeta;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TargetCodec {
    Atrac3Plus64,
    Atrac3Plus256,
    Atrac3Plus352,
    Atrac3Lp4,
    Atrac3Lp2,
    Mp3Cbr(u32),
    Mp3Vbr(u8),
}

impl TargetCodec {
    pub fn parse(s: &str) -> Result<Self, String> {
        match s.to_ascii_lowercase().as_str() {
            "plus64" | "atrac3plus-64" | "atrac3p64" => Ok(Self::Atrac3Plus64),
            "plus256" | "atrac3plus-256" | "atrac3p256" => Ok(Self::Atrac3Plus256),
            "plus352" | "atrac3plus-352" | "atrac3p352" => Ok(Self::Atrac3Plus352),
            "lp4" | "atrac3-lp4" | "atrac3-66" => Ok(Self::Atrac3Lp4),
            "lp2" | "atrac3-lp2" | "atrac3-132" => Ok(Self::Atrac3Lp2),
            "mp3-32" => Ok(Self::Mp3Cbr(32)),
            "mp3-64" => Ok(Self::Mp3Cbr(64)),
            "mp3-96" => Ok(Self::Mp3Cbr(96)),
            "mp3-128" => Ok(Self::Mp3Cbr(128)),
            "mp3-192" => Ok(Self::Mp3Cbr(192)),
            "mp3-256" => Ok(Self::Mp3Cbr(256)),
            "mp3-320" => Ok(Self::Mp3Cbr(320)),
            "mp3-vbr" | "mp3-v0" => Ok(Self::Mp3Vbr(0)),
            "mp3-v2" => Ok(Self::Mp3Vbr(2)),
            other => Err(format!("Unsupported target codec '{other}'. Use plus64, plus256, plus352, lp4, lp2, mp3-vbr, or mp3-32..320")),
        }
    }

    pub fn is_mp3(&self) -> bool {
        matches!(self, Self::Mp3Cbr(_) | Self::Mp3Vbr(_))
    }

    pub fn is_mp3_vbr(&self) -> bool {
        matches!(self, Self::Mp3Vbr(_))
    }
}

fn apply_hidden_window(_cmd: &mut Command) {
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        _cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
}

pub fn find_binary(name: &str, extra_candidates: &[PathBuf]) -> Option<PathBuf> {
    let bin_name = if cfg!(windows) && !name.ends_with(".exe") {
        format!("{name}.exe")
    } else {
        name.to_string()
    };
    if let Ok(exe) = env::current_exe() {
        if let Some(dir) = exe.parent() {
            for rel in [
                bin_name.as_str(),
                &format!("../Resources/bin/{bin_name}"),
                &format!("../bin/{bin_name}"),
                &format!("bin/{bin_name}"),
            ] {
                let p = dir.join(rel);
                if p.is_file() {
                    return Some(p);
                }
            }
        }
    }
    for c in extra_candidates {
        if c.is_file() {
            return Some(c.clone());
        }
    }
    if let Ok(path_var) = env::var("PATH") {
        for dir in env::split_paths(&path_var) {
            let p = dir.join(&bin_name);
            if p.is_file() {
                return Some(p);
            }
        }
    }
    #[cfg(not(windows))]
    {
        for dir in ["/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"] {
            let p = Path::new(dir).join(&bin_name);
            if p.is_file() {
                return Some(p);
            }
        }
    }
    None
}

pub fn find_atracdenc() -> Option<PathBuf> {
    let mut extras = Vec::new();
    if let Ok(env_p) = env::var("WALKMAN_ATRACDENC") {
        extras.push(PathBuf::from(env_p));
    }
    if let Ok(cwd) = env::current_dir() {
        extras.push(cwd.join("WalkmanCompanion/bin/atracdenc"));
        extras.push(cwd.join("output/companion-v0.91.1-2026-10-24/App/Walkman Companion 0.91.1.app/Contents/Resources/WalkmanWorkbenchRuntime/bin/atracdenc"));
    }
    find_binary("atracdenc", &extras)
}

pub fn find_ffmpeg() -> Option<PathBuf> {
    let mut extras = Vec::new();
    if let Ok(env_p) = env::var("WALKMAN_FFMPEG") {
        extras.push(PathBuf::from(env_p));
    }
    find_binary("ffmpeg", &extras)
}

pub fn find_ffprobe() -> Option<PathBuf> {
    find_binary("ffprobe", &[])
}

#[derive(Clone, Debug)]
pub struct ProbedAudio {
    pub path: PathBuf,
    pub duration_ms: u32,
    pub source_codec: String,
    pub sample_rate: u32,
    pub channels: u32,
    pub meta: TrackMeta,
}

pub fn probe_audio(input: &Path) -> Result<ProbedAudio, String> {
    let stem = input
        .file_stem()
        .map(|s| s.to_string_lossy().into_owned())
        .unwrap_or_else(|| "Untitled".to_string());
    let mut meta = TrackMeta {
        title: stem,
        artist: "Unknown Artist".to_string(),
        album: "Unknown Album".to_string(),
        genre: "Other".to_string(),
    };
    let mut duration_ms = 0u32;
    let mut source_codec = input
        .extension()
        .map(|e| e.to_string_lossy().to_ascii_uppercase())
        .unwrap_or_else(|| "AUDIO".to_string());
    let mut sample_rate = 44100u32;
    let mut channels = 2u32;

    if let Some(ffprobe) = find_ffprobe() {
        let mut cmd = Command::new(ffprobe);
        apply_hidden_window(&mut cmd);
        let out = cmd
            .args([
                "-v", "error",
                "-show_entries", "format=duration:stream=codec_name,sample_rate,channels:format_tags=title,artist,album,genre,TITLE,ARTIST,ALBUM,GENRE",
                "-of", "default=noprint_wrappers=1",
            ])
            .arg(input)
            .output();
        if let Ok(o) = out {
            if o.status.success() {
                let text = String::from_utf8_lossy(&o.stdout);
                for line in text.lines() {
                    if let Some((k, v)) = line.split_once('=') {
                        let val = v.trim();
                        if val.is_empty() {
                            continue;
                        }
                        match k.to_ascii_lowercase().as_str() {
                            "duration" => {
                                if let Ok(sec) = val.parse::<f64>() {
                                    if sec.is_finite() && sec > 0.0 {
                                        duration_ms = (sec * 1000.0).round() as u32;
                                    }
                                }
                            }
                            "codec_name" => source_codec = val.to_string(),
                            "sample_rate" => {
                                if let Ok(sr) = val.parse::<u32>() {
                                    sample_rate = sr;
                                }
                            }
                            "channels" => {
                                if let Ok(ch) = val.parse::<u32>() {
                                    channels = ch;
                                }
                            }
                            "tag:title" => meta.title = val.to_string(),
                            "tag:artist" => meta.artist = val.to_string(),
                            "tag:album" => meta.album = val.to_string(),
                            "tag:genre" => meta.genre = val.to_string(),
                            _ => {}
                        }
                    }
                }
            }
        }
    }
    Ok(ProbedAudio {
        path: input.to_path_buf(),
        duration_ms,
        source_codec,
        sample_rate,
        channels,
        meta,
    })
}

pub fn decode_to_wav_44100_stereo(input: &Path, wav_out: &Path, gain_db: f64) -> Result<(), String> {
    if let Some(ffmpeg) = find_ffmpeg() {
        let mut cmd = Command::new(ffmpeg);
        apply_hidden_window(&mut cmd);
        cmd.args(["-v", "error", "-y", "-i"]).arg(input).args(["-vn"]);
        if gain_db.abs() > 0.01 {
            cmd.args(["-af", &format!("volume={gain_db:.2}dB")]);
        }
        cmd.args(["-ar", "44100", "-ac", "2", "-c:a", "pcm_s16le"]).arg(wav_out);
        let st = cmd.output().map_err(|e| format!("spawn ffmpeg: {e}"))?;
        if !st.status.success() {
            return Err(format!("ffmpeg decode failed: {}", String::from_utf8_lossy(&st.stderr)));
        }
        return Ok(());
    }
    #[cfg(target_os = "macos")]
    {
        let st = Command::new("/usr/bin/afconvert")
            .args(["-f", "WAVE", "-d", "LEI16@44100", "-c", "2"])
            .arg(input)
            .arg(wav_out)
            .output()
            .map_err(|e| format!("spawn afconvert: {e}"))?;
        if !st.status.success() {
            return Err(format!("afconvert failed: {}", String::from_utf8_lossy(&st.stderr)));
        }
        return Ok(());
    }
    #[cfg(not(target_os = "macos"))]
    {
        // Direct WAV passthrough when input is already a .wav and ffmpeg is absent
        if input
            .extension()
            .map(|e| e.eq_ignore_ascii_case("wav"))
            .unwrap_or(false)
        {
            std::fs::copy(input, wav_out).map_err(|e| format!("copy wav: {e}"))?;
            return Ok(());
        }
        Err("ffmpeg.exe not found. Place ffmpeg.exe next to walkman-cli.exe or on PATH to decode non-WAV formats.".into())
    }
}

pub fn encode_to_target(
    input: &Path,
    codec: TargetCodec,
    gain_db: f64,
    work_dir: &Path,
    stem_id: &str,
) -> Result<PathBuf, String> {
    match codec {
        TargetCodec::Mp3Cbr(kbps) => {
            let ffmpeg = find_ffmpeg().ok_or("MP3 encoding requires ffmpeg (install via Homebrew or use ATRAC)")?;
            let out_mp3 = work_dir.join(format!("{stem_id}.mp3"));
            let mut cmd = Command::new(ffmpeg);
            apply_hidden_window(&mut cmd);
            cmd.args(["-v", "error", "-y", "-i"]).arg(input).args(["-vn"]);
            if gain_db.abs() > 0.01 {
                cmd.args(["-af", &format!("volume={gain_db:.2}dB")]);
            }
            cmd.args([
                "-ar", "44100", "-ac", "2",
                "-c:a", "libmp3lame",
                "-b:a", &format!("{kbps}k"),
                "-minrate", &format!("{kbps}k"),
                "-maxrate", &format!("{kbps}k"),
                "-bufsize", &format!("{}k", kbps * 2),
                "-write_xing", "0",
                "-id3v2_version", "0",
                "-write_id3v1", "0",
            ])
            .arg(&out_mp3);
            let st = cmd.output().map_err(|e| format!("spawn ffmpeg mp3: {e}"))?;
            if !st.status.success() {
                return Err(format!("ffmpeg MP3 encode failed: {}", String::from_utf8_lossy(&st.stderr)));
            }
            Ok(out_mp3)
        }
        TargetCodec::Mp3Vbr(q) => {
            let ffmpeg = find_ffmpeg().ok_or("MP3 VBR encoding requires ffmpeg")?;
            let out_mp3 = work_dir.join(format!("{stem_id}.mp3"));
            let mut cmd = Command::new(ffmpeg);
            apply_hidden_window(&mut cmd);
            cmd.args(["-v", "error", "-y", "-i"]).arg(input).args(["-vn"]);
            if gain_db.abs() > 0.01 {
                cmd.args(["-af", &format!("volume={gain_db:.2}dB")]);
            }
            cmd.args([
                "-ar", "44100", "-ac", "2",
                "-c:a", "libmp3lame",
                "-q:a", &format!("{q}"),
                "-write_xing", "0",
                "-id3v2_version", "0",
                "-write_id3v1", "0",
            ])
            .arg(&out_mp3);
            let st = cmd.output().map_err(|e| format!("spawn ffmpeg mp3 vbr: {e}"))?;
            if !st.status.success() {
                return Err(format!("ffmpeg MP3 VBR encode failed: {}", String::from_utf8_lossy(&st.stderr)));
            }
            Ok(out_mp3)
        }
        _ => {
            let atracdenc = find_atracdenc().ok_or("Could not locate bundled atracdenc binary")?;
            let wav_path = work_dir.join(format!("{stem_id}.wav"));
            let oma_path = work_dir.join(format!("{stem_id}.oma"));
            decode_to_wav_44100_stereo(input, &wav_path, gain_db)?;
            let mut cmd = Command::new(atracdenc);
            apply_hidden_window(&mut cmd);
            match codec {
                TargetCodec::Atrac3Plus64 => {
                    cmd.args(["-e", "atrac3plus", "--bitrate=64"]);
                }
                TargetCodec::Atrac3Plus256 => {
                    cmd.args(["-e", "atrac3plus", "--bitrate=256"]);
                }
                TargetCodec::Atrac3Plus352 => {
                    cmd.args(["-e", "atrac3plus"]);
                }
                TargetCodec::Atrac3Lp4 => {
                    cmd.args(["-e", "atrac3_lp4"]);
                }
                TargetCodec::Atrac3Lp2 => {
                    cmd.args(["-e", "atrac3"]);
                }
                TargetCodec::Mp3Cbr(_) | TargetCodec::Mp3Vbr(_) => unreachable!(),
            }
            cmd.arg("-i").arg(&wav_path).arg("-o").arg(&oma_path);
            let st = cmd.output().map_err(|e| format!("spawn atracdenc: {e}"))?;
            let _ = std::fs::remove_file(&wav_path);
            if !st.status.success() {
                return Err(format!(
                    "atracdenc failed: {} {}",
                    String::from_utf8_lossy(&st.stdout),
                    String::from_utf8_lossy(&st.stderr)
                ));
            }
            Ok(oma_path)
        }
    }
}
