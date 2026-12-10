import SwiftUI
import UniformTypeIdentifiers

struct ContentView: View {
    @ObservedObject var state: AppState

    var body: some View {
        NavigationSplitView {
            SidebarView(state: state)
                .navigationSplitViewColumnWidth(min: 240, ideal: 265, max: 320)
        } detail: {
            VStack(spacing: 0) {
                if let err = state.lastError {
                    HStack {
                        Image(systemName: "exclamationmark.triangle.fill")
                            .foregroundStyle(.yellow)
                        Text(err)
                            .font(.callout)
                            .lineLimit(2)
                        Spacer()
                        Button("Dismiss") { state.lastError = nil }
                            .buttonStyle(.borderless)
                    }
                    .padding(.horizontal, 14)
                    .padding(.vertical, 8)
                    .background(Color.red.opacity(0.14))
                }

                Group {
                    switch state.selectedTab {
                    case .library:
                        LibraryView(state: state)
                    case .transfer:
                        TransferView(state: state)
                    case .backup:
                        BackupView(state: state)
                    case .codecs:
                        CodecMatrixView(state: state)
                    }
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)

                Divider()
                HStack(spacing: 10) {
                    if state.isBusy {
                        ProgressView()
                            .controlSize(.small)
                    }
                    Text(state.statusMessage)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Spacer()
                    if let lib = state.library, lib.sidecarCount > 0 {
                        Button("Clean \(lib.sidecarCount) ._* sidecars") {
                            Task { await state.cleanSidecars() }
                        }
                        .controlSize(.small)
                    }
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 6)
                .background(.bar)
            }
        }
        .task {
            await state.refreshDevices()
        }
    }
}

struct SidebarView: View {
    @ObservedObject var state: AppState

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            List(SidebarTab.allCases, selection: $state.selectedTab) { tab in
                Label(tab.rawValue, systemImage: tab.systemImage)
                    .tag(tab)
            }
            .listStyle(.sidebar)

            Divider()
                .padding(.horizontal, 12)

            VStack(alignment: .leading, spacing: 8) {
                HStack {
                    Image(systemName: state.selectedDevice != nil ? "music.note.house.fill" : "eject.circle")
                        .foregroundStyle(state.selectedDevice != nil ? .green : .secondary)
                    Text(state.customOmgaudioURL != nil ? "Offline Folder" : (state.selectedDevice?.volumeName ?? "No Walkman"))
                        .font(.headline)
                        .lineLimit(1)
                    Spacer()
                    Button {
                        Task { await state.refreshDevices() }
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .buttonStyle(.borderless)
                    .help("Scan for connected Walkman")
                }

                if let dev = state.selectedDevice, state.customOmgaudioURL == nil {
                    ProgressView(value: dev.usedFraction)
                        .tint(dev.usedFraction > 0.9 ? .orange : .accentColor)
                    HStack {
                        Text("\(Formatters.bytes(dev.freeBytes)) free")
                        Spacer()
                        Text(Formatters.bytes(dev.totalBytes))
                    }
                    .font(.caption2)
                    .foregroundStyle(.secondary)

                    HStack(spacing: 6) {
                        StatusPill(label: "ATRAC", ok: dev.hasEkb1D && dev.hasSrcidlst)
                        StatusPill(label: "MP3", ok: dev.hasMp3UnitKey)
                    }

                    Button {
                        Task { await state.ejectWalkman() }
                    } label: {
                        Label("Safe Eject", systemImage: "eject.fill")
                            .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.borderedProminent)
                    .controlSize(.small)
                    .disabled(state.isBusy)
                } else if let custom = state.customOmgaudioURL {
                    Text(custom.path)
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .lineLimit(2)
                    Button("Close Offline Folder") {
                        state.clearCustomFolder()
                    }
                    .controlSize(.small)
                } else {
                    Text("Connect NW-E407 via USB or inspect an offline backup.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Button("Open Offline OMGAUDIO...") {
                        state.openCustomFolder()
                    }
                    .controlSize(.small)
                }
            }
            .padding(12)
            .background(.quaternary.opacity(0.45), in: RoundedRectangle(cornerRadius: 10))
            .padding(.horizontal, 10)
            .padding(.bottom, 12)
        }
    }
}

struct StatusPill: View {
    let label: String
    let ok: Bool

    var body: some View {
        HStack(spacing: 4) {
            Circle()
                .fill(ok ? Color.green : Color.secondary)
                .frame(width: 6, height: 6)
            Text(label)
                .font(.caption2.weight(.medium))
        }
        .padding(.horizontal, 7)
        .padding(.vertical, 3)
        .background((ok ? Color.green : Color.secondary).opacity(0.14), in: Capsule())
    }
}

struct LibraryView: View {
    @ObservedObject var state: AppState

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                TextField("Search title, artist, album, codec, or slot...", text: $state.searchText)
                    .textFieldStyle(.roundedBorder)
                Button {
                    state.pickAudioFiles()
                } label: {
                    Label("Add Music", systemImage: "plus")
                }
                .buttonStyle(.borderedProminent)

                Button(role: .destructive) {
                    state.confirmDelete = true
                } label: {
                    Label("Delete (\(state.selectedSlots.count))", systemImage: "trash")
                }
                .disabled(state.selectedSlots.isEmpty || state.isBusy)
            }
            .padding(12)

            if let lib = state.library {
                Table(state.filteredTracks, selection: $state.selectedSlots) {
                    TableColumn("#") { t in
                        Text("\(t.slot)")
                            .monospacedDigit()
                            .foregroundStyle(.secondary)
                    }
                    .width(min: 36, ideal: 44, max: 56)

                    TableColumn("Title") { t in
                        HStack(spacing: 6) {
                            if !t.fileExists {
                                Image(systemName: "exclamationmark.circle.fill")
                                    .foregroundStyle(.red)
                                    .help("OMA file missing on device")
                            }
                            Text(t.title.isEmpty ? t.filename : t.title)
                                .lineLimit(1)
                        }
                    }
                    .width(min: 180, ideal: 260)

                    TableColumn("Artist") { t in
                        Text(t.artist).lineLimit(1)
                    }
                    .width(min: 120, ideal: 170)

                    TableColumn("Album") { t in
                        Text(t.album).lineLimit(1)
                    }
                    .width(min: 120, ideal: 170)

                    TableColumn("Format") { t in
                        Text(t.codecBadge)
                            .font(.caption.monospacedDigit())
                            .padding(.horizontal, 6)
                            .padding(.vertical, 2)
                            .background(Color.accentColor.opacity(0.14), in: Capsule())
                    }
                    .width(min: 110, ideal: 130)

                    TableColumn("Time") { t in
                        Text(Formatters.duration(UInt64(t.durationMs)))
                            .monospacedDigit()
                            .foregroundStyle(.secondary)
                    }
                    .width(min: 52, ideal: 62)

                    TableColumn("Size") { t in
                        Text(Formatters.bytes(t.fileBytes))
                            .monospacedDigit()
                            .foregroundStyle(.secondary)
                    }
                    .width(min: 64, ideal: 76)
                }
                .overlay(alignment: .bottomTrailing) {
                    Text("\(state.filteredTracks.count) of \(lib.activeTracks) tracks • \(Formatters.duration(lib.totalDurationMs)) total")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .padding(8)
                        .background(.ultraThinMaterial, in: Capsule())
                        .padding(10)
                }
            } else {
                ContentUnavailableView(
                    "No Walkman Library Loaded",
                    systemImage: "music.note",
                    description: Text("Connect your Sony NW-E407 over USB or open an offline OMGAUDIO backup.")
                )
            }
        }
        .confirmationDialog(
            "Delete \(state.selectedSlots.count) selected track(s)?",
            isPresented: $state.confirmDelete,
            titleVisibility: .visible
        ) {
            Button("Delete from Walkman", role: .destructive) {
                Task { await state.deleteSelectedTracks() }
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("The selected tracks will be removed from OMGAUDIO while preserving all other tracks.")
        }
    }
}

struct TransferView: View {
    @ObservedObject var state: AppState

    var body: some View {
        VStack(spacing: 12) {
            HStack(spacing: 12) {
                Picker("Target Codec", selection: $state.targetCodec) {
                    ForEach(TargetCodecOption.allCases) { opt in
                        Text(opt.label).tag(opt)
                    }
                }
                .frame(maxWidth: 320)

                Picker("Headroom", selection: $state.gainDb) {
                    Text("-4 dB (Recommended for ATRAC)").tag(-4.0)
                    Text("-2 dB").tag(-2.0)
                    Text("0 dB (Original Level)").tag(0.0)
                }
                .frame(maxWidth: 230)

                Spacer()

                Button {
                    state.pickAudioFiles()
                } label: {
                    Label("Add Files...", systemImage: "plus.circle")
                }

                Button("Clear") {
                    state.queue.removeAll()
                }
                .disabled(state.queue.isEmpty || state.isBusy)

                Button {
                    Task { await state.transferQueue() }
                } label: {
                    Label("Transfer to Walkman", systemImage: "arrow.right.circle.fill")
                }
                .buttonStyle(.borderedProminent)
                .disabled(state.queue.isEmpty || state.activeOmgaudioPath == nil || state.isBusy)
            }
            .padding([.horizontal, .top], 14)

            if state.queue.isEmpty {
                VStack(spacing: 10) {
                    Image(systemName: "arrow.down.doc")
                        .font(.system(size: 38))
                        .foregroundStyle(state.isDropTargeted ? Color.accentColor : Color.secondary)
                    Text("Drop FLAC, WAV, MP3, M4A, AIFF, OGG, Opus, or OMA files here")
                        .font(.headline)
                    Text("Appends directly to your existing library without clearing tracks or using SonicStage.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Button("Choose Audio Files...") {
                        state.pickAudioFiles()
                    }
                    .padding(.top, 4)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(
                    RoundedRectangle(cornerRadius: 12)
                        .strokeBorder(
                            state.isDropTargeted ? Color.accentColor : Color.secondary.opacity(0.35),
                            style: StrokeStyle(lineWidth: 2, dash: [8, 6])
                        )
                )
                .padding(.horizontal, 14)
            } else {
                List {
                    ForEach($state.queue) { $item in
                        VStack(alignment: .leading, spacing: 6) {
                            HStack {
                                Text(item.sourceURL.lastPathComponent)
                                    .font(.caption.bold())
                                    .foregroundStyle(.secondary)
                                Spacer()
                                Text("\(item.sourceCodec) • \(Formatters.duration(UInt64(item.durationMs)))")
                                    .font(.caption.monospacedDigit())
                                    .foregroundStyle(.secondary)
                                Text(item.status)
                                    .font(.caption.weight(.semibold))
                                    .padding(.horizontal, 8)
                                    .padding(.vertical, 2)
                                    .background(Color.accentColor.opacity(0.14), in: Capsule())
                            }
                            HStack(spacing: 8) {
                                TextField("Title", text: $item.title)
                                TextField("Artist", text: $item.artist)
                                TextField("Album", text: $item.album)
                                TextField("Genre", text: $item.genre)
                                    .frame(maxWidth: 120)
                            }
                            .textFieldStyle(.roundedBorder)
                        }
                        .padding(.vertical, 4)
                    }
                    .onDelete { offsets in
                        state.queue.remove(atOffsets: offsets)
                    }
                }
                .listStyle(.inset)
            }

            if !state.activityLog.isEmpty {
                VStack(alignment: .leading, spacing: 4) {
                    Text("Activity Log")
                        .font(.caption.bold())
                        .foregroundStyle(.secondary)
                    ScrollView {
                        LazyVStack(alignment: .leading, spacing: 2) {
                            ForEach(state.activityLog, id: \.self) { line in
                                Text(line)
                                    .font(.caption.monospaced())
                                    .textSelection(.enabled)
                            }
                        }
                        .frame(maxWidth: .infinity, alignment: .leading)
                    }
                    .frame(height: 110)
                    .padding(8)
                    .background(.quaternary.opacity(0.4), in: RoundedRectangle(cornerRadius: 8))
                }
                .padding([.horizontal, .bottom], 14)
            }
        }
        .onDrop(of: [.fileURL], isTargeted: $state.isDropTargeted) { providers in
            Task {
                var urls: [URL] = []
                for p in providers {
                    if let url = await loadFileURL(from: p) {
                        urls.append(url)
                    }
                }
                await state.addFilesToQueue(urls)
            }
            return true
        }
    }

    private func loadFileURL(from provider: NSItemProvider) async -> URL? {
        await withCheckedContinuation { cont in
            provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                if let data = item as? Data, let url = URL(dataRepresentation: data, relativeTo: nil) {
                    cont.resume(returning: url)
                } else if let url = item as? URL {
                    cont.resume(returning: url)
                } else {
                    cont.resume(returning: nil)
                }
            }
        }
    }
}

struct BackupView: View {
    @ObservedObject var state: AppState

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                GroupBox("Full Verified Backup") {
                    VStack(alignment: .leading, spacing: 8) {
                        Text("Creates a new timestamped copy of OMGAUDIO and NWWM with a SHA-256 manifest, skipping macOS ._* AppleDouble sidecars.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                        Button {
                            state.runBackup()
                        } label: {
                            Label("Back Up Walkman Now...", systemImage: "externaldrive.badge.plus")
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(state.selectedDevice == nil || state.isBusy)
                    }
                    .padding(8)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }

                GroupBox("Verify Live Library Against Backup") {
                    VStack(alignment: .leading, spacing: 8) {
                        Text("Byte-compares every file in a saved backup against the currently active OMGAUDIO directory.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                        Button {
                            state.verifyAgainstBackup()
                        } label: {
                            Label("Compare Against Saved Backup...", systemImage: "checkmark.shield")
                        }
                        .disabled(state.activeOmgaudioPath == nil || state.isBusy)

                        if let r = state.lastVerifyReport {
                            Divider()
                            HStack(spacing: 18) {
                                Label("\(r.matchedExact) exact", systemImage: "checkmark.circle.fill").foregroundStyle(.green)
                                Label("\(r.modifiedFiles.count) modified", systemImage: "pencil.circle").foregroundStyle(.orange)
                                Label("\(r.missingFromLive.count) missing", systemImage: "xmark.circle").foregroundStyle(r.missingFromLive.isEmpty ? Color.secondary : Color.red)
                                Label("\(r.extraOnLive.count) added", systemImage: "plus.circle").foregroundStyle(.blue)
                            }
                            .font(.callout.monospacedDigit())
                        }
                    }
                    .padding(8)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            .padding(16)
        }
    }
}

struct CodecMatrixView: View {
    @ObservedObject var state: AppState

    private let rows: [(String, String, String, String)] = [
        ("ATRAC3plus", "64 kbps", "Verified on NW-E407", "Native OpenMG (encID=0x0001)"),
        ("ATRAC3plus", "256 kbps", "Verified on NW-E407", "Native OpenMG (encID=0x0001)"),
        ("ATRAC3plus", "352 kbps", "Verified on NW-E407", "Unofficial 2048B frame (OpenMG)"),
        ("ATRAC3plus", "48 kbps", "Disabled in atracdenc", "Encoder bit-budget floor"),
        ("ATRAC3", "66 kbps (LP4)", "Verified on NW-E407", "Native OpenMG (encID=0x0001)"),
        ("ATRAC3", "132 kbps (LP2)", "Verified on NW-E407", "Native OpenMG (encID=0x0001)"),
        ("ATRAC3", "105 kbps", "Not in atracdenc OMA", "Firmware accepts 304B frames"),
        ("MP3 (CBR 44.1k)", "32–320 kbps", "Verified on NW-E407", "encID=0xFFFE + rolling timestamp"),
        ("MP3 (VBR V0)", "~245 kbps avg", "Verified on NW-E407", "encID=0xFFFE VBR flag (0x90)"),
    ]

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                GroupBox("Native Toolchain") {
                    VStack(alignment: .leading, spacing: 6) {
                        LabeledContent("Core Engine", value: WalkmanBridge.locateCLI()?.path ?? "Missing")
                        LabeledContent("ATRAC Encoder", value: state.atracdencPath ?? "Not found")
                        LabeledContent("FFmpeg Decoder/MP3", value: state.ffmpegPath ?? "Fallback to macOS afconvert")
                    }
                    .font(.callout)
                    .padding(8)
                    .frame(maxWidth: .infinity, alignment: .leading)
                }

                GroupBox("NW-E407 Codec & Bitrate Matrix") {
                    VStack(spacing: 6) {
                        ForEach(Array(rows.enumerated()), id: \.offset) { _, row in
                            HStack {
                                Text(row.0).fontWeight(.medium).frame(width: 120, alignment: .leading)
                                Text(row.1).monospacedDigit().frame(width: 110, alignment: .leading)
                                Text(row.2)
                                    .foregroundStyle(row.2.contains("Verified") ? .green : .secondary)
                                    .frame(width: 195, alignment: .leading)
                                Text(row.3).foregroundStyle(.secondary)
                                Spacer()
                            }
                            .font(.callout)
                            Divider()
                        }
                    }
                    .padding(8)
                }
            }
            .padding(16)
        }
    }
}
