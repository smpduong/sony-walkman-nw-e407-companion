import Foundation
import SwiftUI
import AppKit

@MainActor
final class AppState: ObservableObject {
    @Published var selectedTab: SidebarTab = .library
    @Published var devices: [WalkmanDevice] = []
    @Published var selectedDevice: WalkmanDevice?
    @Published var customOmgaudioURL: URL?
    @Published var library: LibraryResponse?
    @Published var atracdencPath: String?
    @Published var ffmpegPath: String?

    @Published var searchText: String = ""
    @Published var selectedSlots: Set<Int> = []
    @Published var confirmDelete: Bool = false
    @Published var isDropTargeted: Bool = false

    @Published var queue: [QueuedTrack] = []
    @Published var targetCodec: TargetCodecOption = .plus64
    @Published var gainDb: Double = -4.0

    @Published var isBusy: Bool = false
    @Published var statusMessage: String = "Ready"
    @Published var lastError: String?
    @Published var activityLog: [String] = []
    @Published var lastVerifyReport: VerifyBackupResponse?

    var activeOmgaudioPath: String? {
        if let custom = customOmgaudioURL {
            return custom.path
        }
        return selectedDevice?.omgaudioPath
    }

    var filteredTracks: [TrackItem] {
        guard let tracks = library?.tracks else { return [] }
        let q = searchText.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if q.isEmpty { return tracks }
        return tracks.filter {
            $0.title.lowercased().contains(q)
                || $0.artist.lowercased().contains(q)
                || $0.album.lowercased().contains(q)
                || $0.genre.lowercased().contains(q)
                || $0.codecBadge.lowercased().contains(q)
                || "\($0.slot)".contains(q)
        }
    }

    func log(_ message: String) {
        let df = DateFormatter()
        df.dateFormat = "HH:mm:ss"
        activityLog.insert("[\(df.string(from: Date()))] \(message)", at: 0)
        if activityLog.count > 200 {
            activityLog.removeLast(activityLog.count - 200)
        }
    }

    func refreshDevices() async {
        isBusy = true
        lastError = nil
        statusMessage = "Scanning for Sony Walkman..."
        defer { isBusy = false }
        do {
            let resp = try await WalkmanBridge.runJSON(["devices"], as: DevicesResponse.self)
            atracdencPath = resp.atracdenc
            ffmpegPath = resp.ffmpeg
            devices = resp.devices
            if let cur = selectedDevice, let match = resp.devices.first(where: { $0.mountPath == cur.mountPath }) {
                selectedDevice = match
            } else {
                selectedDevice = resp.devices.first
            }
            if activeOmgaudioPath != nil {
                await loadLibrary()
            } else {
                library = nil
                statusMessage = "No Walkman mounted — plug in NW-E407 or open a backup folder"
            }
        } catch {
            lastError = error.localizedDescription
            statusMessage = "Device scan failed"
            log("ERROR: \(error.localizedDescription)")
        }
    }

    func openCustomFolder() {
        let panel = NSOpenPanel()
        panel.title = "Select OMGAUDIO Folder"
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url {
            let omg = url.lastPathComponent.uppercased() == "OMGAUDIO" ? url : url.appendingPathComponent("OMGAUDIO")
            customOmgaudioURL = omg
            Task { await loadLibrary() }
        }
    }

    func clearCustomFolder() {
        customOmgaudioURL = nil
        Task { await refreshDevices() }
    }

    func loadLibrary() async {
        guard let omg = activeOmgaudioPath else { return }
        isBusy = true
        lastError = nil
        statusMessage = "Reading OMGAUDIO catalog..."
        defer { isBusy = false }
        do {
            let lib = try await WalkmanBridge.runJSON(["inspect", omg], as: LibraryResponse.self)
            library = lib
            selectedSlots = selectedSlots.intersection(Set(lib.tracks.map(\.slot)))
            statusMessage = "\(lib.activeTracks) tracks (\(Formatters.bytes(lib.totalAudioBytes)))"
            log("Loaded \(lib.activeTracks) tracks from \(omg)")
        } catch {
            lastError = error.localizedDescription
            statusMessage = "Failed to inspect OMGAUDIO"
            log("ERROR inspect: \(error.localizedDescription)")
        }
    }

    func addFilesToQueue(_ urls: [URL]) async {
        let supported = Set(["flac", "wav", "aiff", "aif", "mp3", "m4a", "aac", "alac", "ogg", "opus", "oma"])
        for url in urls {
            let ext = url.pathExtension.lowercased()
            guard supported.contains(ext) else { continue }
            do {
                let probed = try await WalkmanBridge.runJSON(["probe", url.path], as: ProbedAudio.self)
                queue.append(
                    QueuedTrack(
                        sourceURL: url,
                        sourceCodec: probed.sourceCodec.uppercased(),
                        durationMs: probed.durationMs,
                        title: probed.title,
                        artist: probed.artist,
                        album: probed.album,
                        genre: probed.genre
                    )
                )
            } catch {
                queue.append(
                    QueuedTrack(
                        sourceURL: url,
                        sourceCodec: ext.uppercased(),
                        durationMs: 0,
                        title: url.deletingPathExtension().lastPathComponent,
                        artist: "Unknown Artist",
                        album: "Unknown Album",
                        genre: "Other"
                    )
                )
            }
        }
        if !queue.isEmpty {
            selectedTab = .transfer
        }
    }

    func pickAudioFiles() {
        let panel = NSOpenPanel()
        panel.title = "Choose Audio Files to Transfer"
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = true
        if panel.runModal() == .OK {
            Task { await addFilesToQueue(panel.urls) }
        }
    }

    func transferQueue() async {
        guard let omg = activeOmgaudioPath else {
            lastError = "No Walkman or OMGAUDIO folder selected."
            return
        }
        guard !queue.isEmpty else { return }
        isBusy = true
        lastError = nil
        defer { isBusy = false }

        var succeeded = 0
        for idx in queue.indices {
            queue[idx].status = "Encoding & Writing..."
            let item = queue[idx]
            statusMessage = "Transferring \(idx + 1)/\(queue.count): \(item.title)"
            log("Starting \(targetCodec.label): \(item.title)")
            let args: [String] = [
                "transfer", omg,
                "--codec", targetCodec.rawValue,
                "--gain-db", String(format: "%.1f", gainDb),
                "--title", item.title,
                "--artist", item.artist,
                "--album", item.album,
                "--genre", item.genre,
                item.sourceURL.path,
            ]
            do {
                let resp = try await WalkmanBridge.runJSON(args, as: TransferResponse.self)
                if let first = resp.appended.first {
                    queue[idx].status = "Done (Slot \(first.slot))"
                    log("Appended slot \(first.slot) (\(first.filename), \(first.codecName) \(first.bitrateKbps)k, \(Formatters.bytes(first.fileBytes))) — firmware check PASS")
                    succeeded += 1
                }
            } catch {
                queue[idx].status = "Failed"
                lastError = "\(item.title): \(error.localizedDescription)"
                log("ERROR transferring \(item.title): \(error.localizedDescription)")
                break
            }
        }
        statusMessage = "Transferred \(succeeded)/\(queue.count) track(s)"
        await loadLibrary()
    }

    func deleteSelectedTracks() async {
        guard let omg = activeOmgaudioPath, !selectedSlots.isEmpty else { return }
        isBusy = true
        lastError = nil
        statusMessage = "Removing \(selectedSlots.count) track(s)..."
        defer { isBusy = false }
        let slots = selectedSlots.sorted().map(String.init)
        do {
            let resp = try await WalkmanBridge.runJSON(["delete", omg] + slots, as: DeleteResponse.self)
            log("Deleted \(resp.deletedFiles) track file(s) from slots \(slots.joined(separator: ", "))")
            selectedSlots.removeAll()
            await loadLibrary()
        } catch {
            lastError = error.localizedDescription
            log("ERROR delete: \(error.localizedDescription)")
        }
    }

    func cleanSidecars() async {
        guard let omg = activeOmgaudioPath else { return }
        isBusy = true
        lastError = nil
        defer { isBusy = false }
        do {
            let resp = try await WalkmanBridge.runJSON(["clean-sidecars", omg], as: CleanSidecarsResponse.self)
            log("Cleaned \(resp.removed) macOS ._* AppleDouble sidecar(s)")
            statusMessage = "Removed \(resp.removed) ._* sidecar(s)"
            await loadLibrary()
        } catch {
            lastError = error.localizedDescription
        }
    }

    func runBackup() {
        guard let dev = selectedDevice else {
            lastError = "Connect a Walkman volume to create a full backup."
            return
        }
        let panel = NSOpenPanel()
        panel.title = "Choose Parent Folder for New Backup"
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.canCreateDirectories = true
        if panel.runModal() == .OK, let parent = panel.url {
            let df = DateFormatter()
            df.dateFormat = "yyyy-MM-dd_HHmmss"
            let dest = parent.appendingPathComponent("NW-E407-backup-\(df.string(from: Date()))")
            Task {
                isBusy = true
                lastError = nil
                statusMessage = "Backing up OMGAUDIO + NWWM with SHA-256 manifest..."
                defer { isBusy = false }
                do {
                    let resp = try await WalkmanBridge.runJSON(["backup", dev.mountPath, dest.path], as: BackupResponse.self)
                    log("Backup complete: \(resp.filesCopied) files (\(Formatters.bytes(resp.totalBytes))) -> \(dest.path)")
                    statusMessage = "Backup complete (\(resp.filesCopied) files)"
                } catch {
                    lastError = error.localizedDescription
                    log("ERROR backup: \(error.localizedDescription)")
                }
            }
        }
    }

    func verifyAgainstBackup() {
        guard let omg = activeOmgaudioPath else {
            lastError = "No active OMGAUDIO library selected."
            return
        }
        let panel = NSOpenPanel()
        panel.title = "Select Backup Folder (Containing OMGAUDIO)"
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        if panel.runModal() == .OK, let url = panel.url {
            let bakOmg = url.lastPathComponent.uppercased() == "OMGAUDIO" ? url : url.appendingPathComponent("OMGAUDIO")
            Task {
                isBusy = true
                lastError = nil
                statusMessage = "Comparing live OMGAUDIO against backup..."
                defer { isBusy = false }
                do {
                    let resp = try await WalkmanBridge.runJSON(["verify-backup", omg, bakOmg.path], as: VerifyBackupResponse.self)
                    lastVerifyReport = resp
                    log("Verify vs backup: \(resp.matchedExact) exact, \(resp.modifiedFiles.count) modified, \(resp.missingFromLive.count) missing, \(resp.extraOnLive.count) added")
                    statusMessage = "Verify complete: \(resp.matchedExact) exact match(es)"
                } catch {
                    lastError = error.localizedDescription
                    log("ERROR verify-backup: \(error.localizedDescription)")
                }
            }
        }
    }

    func ejectWalkman() async {
        guard let dev = selectedDevice else { return }
        isBusy = true
        lastError = nil
        statusMessage = "Cleaning sidecars & ejecting \(dev.volumeName)..."
        defer { isBusy = false }
        do {
            let resp = try await WalkmanBridge.runJSON(["eject", dev.mountPath], as: EjectResponse.self)
            log("Ejected \(dev.volumeName): \(resp.message)")
            selectedDevice = nil
            devices = []
            library = nil
            statusMessage = "Safely ejected — you can unplug your NW-E407"
        } catch {
            lastError = error.localizedDescription
            log("ERROR eject: \(error.localizedDescription)")
        }
    }
}
