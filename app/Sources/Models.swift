import Foundation

enum SidebarTab: String, CaseIterable, Identifiable {
    case library = "Library"
    case transfer = "Transfer"
    case backup = "Backup & Verify"
    case codecs = "Codecs & Device"

    var id: String { rawValue }

    var systemImage: String {
        switch self {
        case .library: return "music.note.list"
        case .transfer: return "square.and.arrow.down.on.square"
        case .backup: return "externaldrive.badge.checkmark"
        case .codecs: return "waveform.circle"
        }
    }
}

enum TargetCodecOption: String, CaseIterable, Identifiable {
    case plus64 = "plus64"
    case plus256 = "plus256"
    case plus352 = "plus352"
    case lp4 = "lp4"
    case lp2 = "lp2"
    case mp3_128 = "mp3-128"
    case mp3_192 = "mp3-192"
    case mp3_256 = "mp3-256"
    case mp3_320 = "mp3-320"
    case mp3_vbr = "mp3-vbr"

    var id: String { rawValue }

    var label: String {
        switch self {
        case .plus64: return "ATRAC3plus 64 kbps (Verified)"
        case .plus256: return "ATRAC3plus 256 kbps (Verified)"
        case .plus352: return "ATRAC3plus 352 kbps (Verified — Unofficial)"
        case .lp4: return "ATRAC3 LP4 66 kbps (Verified)"
        case .lp2: return "ATRAC3 LP2 132 kbps (Verified)"
        case .mp3_128: return "MP3 128 kbps CBR (Verified)"
        case .mp3_192: return "MP3 192 kbps CBR (Verified)"
        case .mp3_256: return "MP3 256 kbps CBR (Verified)"
        case .mp3_320: return "MP3 320 kbps CBR (Verified)"
        case .mp3_vbr: return "MP3 VBR V0 (Verified)"
        }
    }

    var isMp3: Bool {
        rawValue.hasPrefix("mp3-")
    }
}

struct DevicesResponse: Codable {
    let atracdenc: String?
    let ffmpeg: String?
    let devices: [WalkmanDevice]
}

struct WalkmanDevice: Codable, Identifiable, Equatable {
    let volumeName: String
    let mountPath: String
    let omgaudioPath: String
    let freeBytes: UInt64
    let totalBytes: UInt64
    let hasEkb1D: Bool
    let hasSrcidlst: Bool
    let hasMp3UnitKey: Bool

    var id: String { mountPath }

    var usedBytes: UInt64 {
        totalBytes >= freeBytes ? (totalBytes - freeBytes) : 0
    }

    var usedFraction: Double {
        totalBytes > 0 ? Double(usedBytes) / Double(totalBytes) : 0
    }
}

struct LibraryResponse: Codable {
    let omgaudioPath: String
    let activeTracks: Int
    let physicalCapacity: Int
    let totalDurationMs: UInt64
    let totalAudioBytes: UInt64
    let hasEkb1D: Bool
    let hasSrcidlst: Bool
    let sidecarCount: Int
    let tracks: [TrackItem]
}

struct TrackItem: Codable, Identifiable, Hashable {
    let slot: Int
    let filename: String
    let fileExists: Bool
    let fileBytes: UInt64
    let encId: Int
    let codecName: String
    let bitrateKbps: Int
    let durationMs: UInt32
    let title: String
    let artist: String
    let album: String
    let genre: String
    let groupId: Int

    var id: Int { slot }

    var codecBadge: String {
        bitrateKbps > 0 ? "\(codecName) \(bitrateKbps)k" : codecName
    }
}

struct ProbedAudio: Codable {
    let path: String
    let durationMs: UInt32
    let sourceCodec: String
    let sampleRate: UInt32
    let channels: UInt32
    let title: String
    let artist: String
    let album: String
    let genre: String
}

struct QueuedTrack: Identifiable {
    let id = UUID()
    let sourceURL: URL
    let sourceCodec: String
    let durationMs: UInt32
    var title: String
    var artist: String
    var album: String
    var genre: String
    var status: String = "Ready"
}

struct TransferResponse: Codable {
    let ok: Bool
    let appended: [AppendedItem]
}

struct AppendedItem: Codable {
    let slot: Int
    let filename: String
    let codecName: String
    let bitrateKbps: Int
    let durationMs: UInt32
    let fileBytes: UInt64
    let title: String
}

struct DeleteResponse: Codable {
    let ok: Bool
    let deletedFiles: Int
}

struct CleanSidecarsResponse: Codable {
    let ok: Bool
    let removed: Int
}

struct BackupResponse: Codable {
    let ok: Bool
    let filesCopied: Int
    let totalBytes: UInt64
    let manifestPath: String
}

struct VerifyBackupResponse: Codable {
    let ok: Bool
    let matchedExact: Int
    let modifiedFiles: [String]
    let missingFromLive: [String]
    let extraOnLive: [String]
}

struct EjectResponse: Codable {
    let ok: Bool
    let message: String
}

struct CLIErrorResponse: Codable {
    let ok: Bool
    let error: String
}

enum Formatters {
    static func duration(_ ms: UInt64) -> String {
        let totalSec = ms / 1000
        let hrs = totalSec / 3600
        let mins = (totalSec % 3600) / 60
        let secs = totalSec % 60
        if hrs > 0 {
            return String(format: "%d:%02d:%02d", hrs, mins, secs)
        }
        return String(format: "%d:%02d", mins, secs)
    }

    static func bytes(_ b: UInt64) -> String {
        ByteCountFormatter.string(fromByteCount: Int64(b), countStyle: .file)
    }
}
