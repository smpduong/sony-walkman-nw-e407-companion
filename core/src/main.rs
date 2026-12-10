mod catalog;
mod crypto;
mod device;
mod json;
mod oma;
mod transcode;

use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process;
use std::time::{SystemTime, UNIX_EPOCH};

use catalog::{
    append_tracks, backup_volume, count_and_clean_sidecars, delete_tracks, inspect_library,
    verify_against_backup, AppendInput,
};
use device::{discover_walkman_devices, resolve_mp3_unit_key, safe_eject};
use oma::{resign_oma_share_p_sid, verify_oma_firmware_rules, TrackMeta};
use transcode::{encode_to_target, find_atracdenc, find_ffmpeg, probe_audio, TargetCodec};

fn make_temp_dir(tag: &str) -> Result<PathBuf, String> {
    let ts = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    let p = env::temp_dir().join(format!("walkman-companion-{tag}-{}-{ts}", process::id()));
    fs::create_dir_all(&p).map_err(|e| format!("mkdir tmp: {e}"))?;
    Ok(p)
}

fn cmd_devices() {
    let devs = discover_walkman_devices();
    let atracdenc = find_atracdenc().map(|p| p.display().to_string());
    let ffmpeg = find_ffmpeg().map(|p| p.display().to_string());
    println!("{{");
    println!("  \"atracdenc\": {},", json::opt_str(atracdenc.as_deref()));
    println!("  \"ffmpeg\": {},", json::opt_str(ffmpeg.as_deref()));
    println!("  \"devices\": [");
    for (i, d) in devs.iter().enumerate() {
        let comma = if i + 1 < devs.len() { "," } else { "" };
        println!(
            "    {{\"volumeName\": {}, \"mountPath\": {}, \"omgaudioPath\": {}, \"freeBytes\": {}, \"totalBytes\": {}, \"hasEkb1D\": {}, \"hasSrcidlst\": {}, \"hasMp3UnitKey\": {}}}{}",
            json::escape(&d.volume_name),
            json::escape(&d.mount_path.display().to_string()),
            json::escape(&d.omgaudio_path.display().to_string()),
            d.free_bytes,
            d.total_bytes,
            d.has_ekb_1d,
            d.has_srcidlst,
            d.has_mp3_unit_key,
            comma
        );
    }
    println!("  ]");
    println!("}}");
}

fn cmd_inspect(omgaudio: &Path) -> Result<(), String> {
    let lib = inspect_library(omgaudio)?;
    println!("{{");
    println!("  \"omgaudioPath\": {},", json::escape(&lib.omgaudio_path.display().to_string()));
    println!("  \"activeTracks\": {},", lib.active_tracks);
    println!("  \"physicalCapacity\": {},", lib.physical_capacity);
    println!("  \"totalDurationMs\": {},", lib.total_duration_ms);
    println!("  \"totalAudioBytes\": {},", lib.total_audio_bytes);
    println!("  \"hasEkb1D\": {},", lib.has_ekb_1d);
    println!("  \"hasSrcidlst\": {},", lib.has_srcidlst);
    println!("  \"sidecarCount\": {},", lib.sidecar_count);
    println!("  \"tracks\": [");
    for (i, t) in lib.tracks.iter().enumerate() {
        let comma = if i + 1 < lib.tracks.len() { "," } else { "" };
        println!(
            "    {{\"slot\": {}, \"filename\": {}, \"fileExists\": {}, \"fileBytes\": {}, \"encId\": {}, \"codecName\": {}, \"bitrateKbps\": {}, \"durationMs\": {}, \"title\": {}, \"artist\": {}, \"album\": {}, \"genre\": {}, \"groupId\": {}}}{}",
            t.slot,
            json::escape(&t.filename),
            t.file_exists,
            t.file_bytes,
            t.enc_id,
            json::escape(&t.codec_name),
            t.bitrate_kbps,
            t.duration_ms,
            json::escape(&t.title),
            json::escape(&t.artist),
            json::escape(&t.album),
            json::escape(&t.genre),
            t.group_id,
            comma
        );
    }
    println!("  ]");
    println!("}}");
    Ok(())
}

fn cmd_probe(input: &Path) -> Result<(), String> {
    let p = probe_audio(input)?;
    println!(
        "{{\"path\": {}, \"durationMs\": {}, \"sourceCodec\": {}, \"sampleRate\": {}, \"channels\": {}, \"title\": {}, \"artist\": {}, \"album\": {}, \"genre\": {}}}",
        json::escape(&p.path.display().to_string()),
        p.duration_ms,
        json::escape(&p.source_codec),
        p.sample_rate,
        p.channels,
        json::escape(&p.meta.title),
        json::escape(&p.meta.artist),
        json::escape(&p.meta.album),
        json::escape(&p.meta.genre),
    );
    Ok(())
}

fn cmd_transfer(args: &[String]) -> Result<(), String> {
    if args.is_empty() {
        return Err("Usage: transfer <omgaudio> --codec <plus64|plus256|lp4|lp2|mp3-128..320> [--gain-db -4.0] [--title ...] [--artist ...] [--album ...] [--genre ...] <file1> [...]".into());
    }
    let omgaudio = PathBuf::from(&args[0]);
    let mut codec = TargetCodec::Atrac3Plus64;
    let mut gain_db: f64 = -4.0;
    let mut title_override: Option<String> = None;
    let mut artist_override: Option<String> = None;
    let mut album_override: Option<String> = None;
    let mut genre_override: Option<String> = None;
    let mut files: Vec<PathBuf> = Vec::new();

    let mut i = 1usize;
    while i < args.len() {
        match args[i].as_str() {
            "--codec" => {
                i += 1;
                codec = TargetCodec::parse(args.get(i).ok_or("--codec needs value")?)?;
            }
            "--gain-db" => {
                i += 1;
                gain_db = args.get(i).ok_or("--gain-db needs value")?.parse::<f64>().map_err(|e| format!("bad gain-db: {e}"))?;
            }
            "--title" => {
                i += 1;
                title_override = Some(args.get(i).ok_or("--title needs value")?.clone());
            }
            "--artist" => {
                i += 1;
                artist_override = Some(args.get(i).ok_or("--artist needs value")?.clone());
            }
            "--album" => {
                i += 1;
                album_override = Some(args.get(i).ok_or("--album needs value")?.clone());
            }
            "--genre" => {
                i += 1;
                genre_override = Some(args.get(i).ok_or("--genre needs value")?.clone());
            }
            other => files.push(PathBuf::from(other)),
        }
        i += 1;
    }
    if files.is_empty() {
        return Err("No audio files specified for transfer".into());
    }

    let unit_key_4b = if codec.is_mp3() {
        let vol_root = omgaudio.parent().unwrap_or(&omgaudio);
        Some(resolve_mp3_unit_key(vol_root).ok_or("MP3 transfer requires DvID.dat on device or saved unit key in UnitKeyStore")?)
    } else {
        None
    };

    let tmp = make_temp_dir("xfer")?;
    let mut append_inputs = Vec::with_capacity(files.len());
    for (idx, file) in files.iter().enumerate() {
        let probed = probe_audio(file)?;
        let meta = TrackMeta {
            title: title_override.clone().unwrap_or(probed.meta.title),
            artist: artist_override.clone().unwrap_or(probed.meta.artist),
            album: album_override.clone().unwrap_or(probed.meta.album),
            genre: genre_override.clone().unwrap_or(probed.meta.genre),
        };
        let is_plain_oma = file
            .extension()
            .map(|e| e.eq_ignore_ascii_case("oma"))
            .unwrap_or(false)
            && !codec.is_mp3();
        let encoded_path = if is_plain_oma {
            file.clone()
        } else {
            encode_to_target(file, codec, gain_db, &tmp, &format!("trk{idx}"))?
        };
        if codec.is_mp3() {
            append_inputs.push(AppendInput::Mp3File {
                path: encoded_path,
                meta,
                unit_key_4b: unit_key_4b.unwrap(),
                allow_vbr: codec.is_mp3_vbr(),
            });
        } else {
            append_inputs.push(AppendInput::AtracOma {
                path: encoded_path,
                meta,
            });
        }
    }

    let res = append_tracks(&omgaudio, &append_inputs);
    let _ = fs::remove_dir_all(&tmp);
    let appended = res?;

    println!("{{");
    println!("  \"ok\": true,");
    println!("  \"appended\": [");
    for (idx, a) in appended.iter().enumerate() {
        let comma = if idx + 1 < appended.len() { "," } else { "" };
        println!(
            "    {{\"slot\": {}, \"filename\": {}, \"codecName\": {}, \"bitrateKbps\": {}, \"durationMs\": {}, \"fileBytes\": {}, \"title\": {}}}{}",
            a.slot,
            json::escape(&a.filename),
            json::escape(&a.codec_name),
            a.bitrate_kbps,
            a.duration_ms,
            a.file_bytes,
            json::escape(&a.title),
            comma
        );
    }
    println!("  ]");
    println!("}}");
    Ok(())
}

fn run(args: &[String]) -> Result<(), String> {
    match args[1].as_str() {
        "devices" => {
            cmd_devices();
            Ok(())
        }
        "inspect" => {
            if args.len() < 3 { Err("Usage: inspect <omgaudio>".into()) } else { cmd_inspect(Path::new(&args[2])) }
        }
        "probe" => {
            if args.len() < 3 { Err("Usage: probe <audio_file>".into()) } else { cmd_probe(Path::new(&args[2])) }
        }
        "transfer" => cmd_transfer(&args[2..]),
        "delete" => {
            if args.len() < 4 {
                Err("Usage: delete <omgaudio> <slot1> [<slot2> ...]".into())
            } else {
                let mut slots = Vec::new();
                for s in &args[3..] {
                    slots.push(s.parse::<u16>().map_err(|e| format!("bad slot '{s}': {e}"))?);
                }
                let deleted = delete_tracks(Path::new(&args[2]), &slots)?;
                println!("{{\"ok\": true, \"deletedFiles\": {deleted}}}");
                Ok(())
            }
        }
        "backup" => {
            if args.len() < 4 {
                Err("Usage: backup <volume_root> <dest_dir>".into())
            } else {
                let r = backup_volume(Path::new(&args[2]), Path::new(&args[3]))?;
                println!(
                    "{{\"ok\": true, \"filesCopied\": {}, \"totalBytes\": {}, \"manifestPath\": {}}}",
                    r.files_copied,
                    r.total_bytes,
                    json::escape(&r.manifest_path.display().to_string())
                );
                Ok(())
            }
        }
        "verify-backup" => {
            if args.len() < 4 {
                Err("Usage: verify-backup <live_omgaudio> <backup_omgaudio>".into())
            } else {
                let r = verify_against_backup(Path::new(&args[2]), Path::new(&args[3]))?;
                let fmt_arr = |v: &[String]| {
                    let parts: Vec<String> = v.iter().map(|s| json::escape(s)).collect();
                    format!("[{}]", parts.join(", "))
                };
                println!(
                    "{{\"ok\": true, \"matchedExact\": {}, \"modifiedFiles\": {}, \"missingFromLive\": {}, \"extraOnLive\": {}}}",
                    r.matched_exact,
                    fmt_arr(&r.modified_files),
                    fmt_arr(&r.missing_from_live),
                    fmt_arr(&r.extra_on_live)
                );
                Ok(())
            }
        }
        "clean-sidecars" => {
            if args.len() < 3 {
                Err("Usage: clean-sidecars <omgaudio>".into())
            } else {
                let removed = count_and_clean_sidecars(Path::new(&args[2]), true)?;
                println!("{{\"ok\": true, \"removed\": {removed}}}");
                Ok(())
            }
        }
        "verify-oma" => {
            if args.len() < 4 {
                Err("Usage: verify-oma <oma_file> <SRCIDLST.DAT>".into())
            } else {
                verify_oma_firmware_rules(Path::new(&args[2]), Path::new(&args[3]))?;
                println!("{{\"ok\": true}}");
                Ok(())
            }
        }
        "resign-sid" => {
            if args.len() < 4 {
                Err("Usage: resign-sid <SRCIDLST.DAT> <oma1> [...]".into())
            } else {
                let src = Path::new(&args[2]);
                let mut count = 0usize;
                for p in &args[3..] {
                    resign_oma_share_p_sid(Path::new(p), src)?;
                    count += 1;
                }
                println!("{{\"ok\": true, \"resigned\": {count}}}");
                Ok(())
            }
        }
        "eject" => {
            if args.len() < 3 {
                Err("Usage: eject <volume_root>".into())
            } else {
                let msg = safe_eject(Path::new(&args[2]))?;
                println!("{{\"ok\": true, \"message\": {}}}", json::escape(&msg));
                Ok(())
            }
        }
        "selftest" => {
            crypto::fips_self_test()?;
            if args.len() >= 3 {
                let bak = Path::new(&args[2]);
                verify_oma_firmware_rules(&bak.join("10F00/10000005.OMA"), &bak.join("SRCIDLST.DAT"))?;
                let lib = inspect_library(bak)?;
                println!(
                    "{{\"ok\": true, \"fips\": true, \"backupTracks\": {}, \"capacity\": {}}}",
                    lib.active_tracks, lib.physical_capacity
                );
            } else {
                println!("{{\"ok\": true, \"fips\": true}}");
            }
            Ok(())
        }
        other => Err(format!("Unknown subcommand '{other}'")),
    }
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() < 2 {
        eprintln!("Walkman Companion 2.0 CLI (native Rust)");
        eprintln!("Subcommands: devices | inspect | probe | transfer | delete | backup | verify-backup | clean-sidecars | verify-oma | resign-sid | eject | selftest");
        process::exit(2);
    }
    if let Err(e) = run(&args) {
        eprintln!("{{\"ok\": false, \"error\": {}}}", json::escape(&e));
        process::exit(1);
    }
}
