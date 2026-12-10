import Foundation

struct WalkmanBridge {
    enum BridgeError: LocalizedError {
        case cliNotFound
        case executionFailed(String)

        var errorDescription: String? {
            switch self {
            case .cliNotFound:
                return "Bundled walkman-cli engine not found."
            case .executionFailed(let msg):
                return msg
            }
        }
    }

    static func locateCLI() -> URL? {
        if let res = Bundle.main.resourceURL {
            let bundled = res.appendingPathComponent("bin/walkman-cli")
            if FileManager.default.isExecutableFile(atPath: bundled.path) {
                return bundled
            }
        }
        if let exe = Bundle.main.executableURL {
            let sibling = exe.deletingLastPathComponent().appendingPathComponent("walkman-cli")
            if FileManager.default.isExecutableFile(atPath: sibling.path) {
                return sibling
            }
        }
        let cwd = FileManager.default.currentDirectoryPath
        let devPaths = [
            "\(cwd)/core/target/release/walkman-cli",
            "\(cwd)/WalkmanCompanion/core/target/release/walkman-cli",
        ]
        for p in devPaths {
            if FileManager.default.isExecutableFile(atPath: p) {
                return URL(fileURLWithPath: p)
            }
        }
        return nil
    }

    static func runJSON<T: Decodable>(_ args: [String], as type: T.Type) async throws -> T {
        guard let cli = locateCLI() else {
            throw BridgeError.cliNotFound
        }
        let data = try await Task.detached(priority: .userInitiated) {
            let proc = Process()
            proc.executableURL = cli
            proc.arguments = args
            let stdout = Pipe()
            let stderr = Pipe()
            proc.standardOutput = stdout
            proc.standardError = stderr
            try proc.run()
            let outData = stdout.fileHandleForReading.readDataToEndOfFile()
            let errData = stderr.fileHandleForReading.readDataToEndOfFile()
            proc.waitUntilExit()
            if proc.terminationStatus != 0 {
                if let errObj = try? JSONDecoder().decode(CLIErrorResponse.self, from: errData) {
                    throw BridgeError.executionFailed(errObj.error)
                }
                let rawErr = String(data: errData, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                throw BridgeError.executionFailed(rawErr.isEmpty ? "CLI exited with status \(proc.terminationStatus)" : rawErr)
            }
            return outData
        }.value

        return try JSONDecoder().decode(T.self, from: data)
    }
}
