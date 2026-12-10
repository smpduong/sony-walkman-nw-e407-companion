import SwiftUI

@main
struct WalkmanCompanionApp: App {
    @StateObject private var state = AppState()

    var body: some Scene {
        WindowGroup("Walkman Companion") {
            ContentView(state: state)
                .frame(minWidth: 880, minHeight: 560)
        }
        .defaultSize(width: 1080, height: 680)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("Add Audio Files...") {
                    state.pickAudioFiles()
                }
                .keyboardShortcut("o", modifiers: [.command])

                Button("Open Offline OMGAUDIO...") {
                    state.openCustomFolder()
                }
                .keyboardShortcut("o", modifiers: [.command, .shift])

                Divider()

                Button("Refresh Walkman") {
                    Task { await state.refreshDevices() }
                }
                .keyboardShortcut("r", modifiers: [.command])

                Button("Safe Eject Walkman") {
                    Task { await state.ejectWalkman() }
                }
                .keyboardShortcut("e", modifiers: [.command])
                .disabled(state.selectedDevice == nil || state.isBusy)
            }
        }
    }
}
