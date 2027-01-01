import AppKit
import Core

/// Fetches a new version quietly, checks it, and swaps the app when you click Restart or quit.
@MainActor final class Updater {
    static let list = URL(string: "https://getshlorp.vercel.app/latest.txt")!
    enum Answer {
        case ready(String)
        case newest, failed
    }
    /// What came of a look, and if someone had asked for it.
    var found: (Answer, _ asked: Bool) -> Void = { _, _ in }
    private(set) var waiting: (app: URL, build: Int)?
    private var checked: ContinuousClock.Instant?, busy = false, asked = false
    private let build =
        Int(Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "") ?? .max
    private var from = list, key = Update.key

    init() {
        #if DEBUG
            let env = ProcessInfo.processInfo.environment
            if let url = env["SHLORP_UPDATES"].flatMap(URL.init), let k = env["SHLORP_KEY"] {
                (from, key) = (url, k)
            }
        #endif
    }

    /// Called often, looks at most once an hour. When it could not get it, it tries again the next
    /// time.
    func check(asked: Bool = false) {
        self.asked = self.asked || asked
        guard !busy, asked || checked.map({ $0.duration(to: .now) > .seconds(3600) }) ?? true
        else { return }
        busy = true
        Task {
            let answer = await look()
            busy = false
            found(answer, self.asked)
            self.asked = false
        }
    }

    private func look() async -> Answer {
        guard let list = await get(from, most: 64 << 10) else { return .failed }
        // also while one waits, so a restart never gives you yesterday's
        let than = max(build, waiting?.build ?? 0)
        guard let new = Update.newer(in: list, for: "mac", than: than, key: key) else {
            checked = .now
            return .newest
        }
        var url = new.url
        #if DEBUG
            if from != Self.list {
                url = from.deletingLastPathComponent().appending(path: url.lastPathComponent)
            }
        #endif
        guard let zip = await get(url, most: new.size), new.matches(zip) else { return .failed }
        checked = .now
        let build = new.build
        guard
            let app = await Task.detached(
                priority: .utility, operation: { try? unpack(zip, build: build) }
            ).value
        else { return .failed }
        if let old = waiting?.app { forget(old) }
        waiting = (app, build)
        return .ready(new.version)
    }
    /// The folder it was unpacked in.
    private func forget(_ app: URL) {
        try? FileManager.default.removeItem(at: app.deletingLastPathComponent())
    }

    private func get(_ url: URL, most: Int) async -> Data? {
        let session = URLSession(configuration: .ephemeral)  // no cookies, no cache
        defer { session.finishTasksAndInvalidate() }
        guard let (file, answer) = try? await session.download(from: url) else { return nil }
        defer { try? FileManager.default.removeItem(at: file) }
        guard (answer as? HTTPURLResponse)?.statusCode == 200,
            let size = try? file.resourceValues(forKeys: [.fileSizeKey]).fileSize, size <= most
        else { return nil }
        return try? Data(contentsOf: file)
    }

    /// Two renames, so a crash or a full disk never leaves half an app.
    func swap() -> Bool {
        guard let new = waiting?.app else { return false }
        waiting = nil
        defer { forget(new) }
        do {
            _ = try FileManager.default.replaceItemAt(Bundle.main.bundleURL, withItemAt: new)
            return true
        } catch {
            NSLog("Shlorp could not update: \(error)")
            return false
        }
    }

    func restart() -> Bool {
        guard swap() else { return false }
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/bin/sh")  // waits until this one has really gone
        var how = [Bundle.main.bundlePath]
        #if DEBUG
            how +=
                ProcessInfo.processInfo.environment["SHLORP_OPEN"]?.split(separator: "|").map(
                    String.init) ?? []
        #endif
        p.arguments =
            [
                "-c",
                "while kill -0 $0 2>/dev/null; do sleep 0.05; done; exec open \"$@\" --args --updated",
                "\(getpid())",
            ] + how
        guard (try? p.run()) != nil else { return false }
        NSApp.terminate(nil)
        return true
    }
}

/// Next to the app, on the same disk, so putting it in place is only a rename.
private func unpack(_ zip: Data, build: Int) throws -> URL {
    let fm = FileManager.default
    let dir = try fm.url(
        for: .itemReplacementDirectory, in: .userDomainMask, appropriateFor: Bundle.main.bundleURL,
        create: true)
    do {
        let file = dir.appending(path: "new.zip")
        let app = dir.appending(path: "Shlorp.app")
        try zip.write(to: file)
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        p.arguments = ["-x", "-k", file.path, dir.path]
        try p.run()
        p.waitUntilExit()
        try fm.removeItem(at: file)
        guard p.terminationStatus == 0,
            let info = NSDictionary(contentsOf: app.appending(path: "Contents/Info.plist")),
            info["CFBundleIdentifier"] as? String == Bundle.main.bundleIdentifier,
            info["CFBundleVersion"] as? String == "\(build)"
        else { throw CocoaError(.fileReadCorruptFile) }
        return app
    } catch {
        try? fm.removeItem(at: dir)
        throw error
    }
}
