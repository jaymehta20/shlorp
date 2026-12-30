import AppKit
import Core

/// Fetches a new version quietly, checks it, and swaps the app when you click Restart or quit.
@MainActor final class Updater {
    static let list = URL(string: "https://getshlorp.vercel.app/latest.txt")!
    var ready: (String) -> Void = { _ in }
    private(set) var waiting: URL?
    private var checked: ContinuousClock.Instant?, busy = false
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

    /// Called often, asks the site at most every six hours.
    func check() {
        guard !busy, waiting == nil,
            checked.map({ $0.duration(to: .now) > .seconds(6 * 3600) }) ?? true
        else { return }
        (busy, checked) = (true, .now)
        Task {
            defer { busy = false }
            guard let list = await get(from),
                let new = Update.newer(in: list, for: "mac", than: build, key: key)
            else { return }
            var url = new.url
            #if DEBUG
                if from != Self.list {
                    url = from.deletingLastPathComponent().appending(path: url.lastPathComponent)
                }
            #endif
            guard let zip = await get(url), new.matches(zip) else { return }
            let build = new.build
            waiting = await Task.detached(priority: .utility) { try? unpack(zip, build: build) }
                .value
            if waiting != nil { ready(new.version) }
        }
    }

    private func get(_ url: URL) async -> Data? {
        let session = URLSession(configuration: .ephemeral)  // no cookies, no cache
        defer { session.finishTasksAndInvalidate() }
        guard let (data, answer) = try? await session.data(from: url),
            (answer as? HTTPURLResponse)?.statusCode == 200
        else { return nil }
        return data
    }

    /// Two renames, so a crash or a full disk never leaves half an app.
    func swap() -> Bool {
        guard let new = waiting else { return false }
        waiting = nil
        defer { try? FileManager.default.removeItem(at: new.deletingLastPathComponent()) }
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
