import AppKit
import Core
import Security

/// Fetches a new version quietly, checks it, and swaps the app when you click Restart or quit.
@MainActor final class Updater {
    static let list = URL(string: "https://getshlorp.vercel.app/latest.txt")!
    enum Answer {
        case ready(String)
        /// There is a new one, and this place cannot be written to.
        case stuck(String)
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
        // what was undone is not tried again by itself
        let than = max(build, waiting?.build ?? 0, self.asked ? 0 : Kept.bad)
        guard let new = Update.newer(in: list, for: "mac", than: than, key: key) else {
            checked = .now
            return .newest
        }
        let home = Bundle.main.bundleURL.deletingLastPathComponent()
        guard FileManager.default.isWritableFile(atPath: home.path) else {
            checked = .now
            return .stuck(new.version)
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

    /// Two renames, so a crash or a full disk never leaves half an app. The old one is kept first, and
    /// without that there is no update.
    func swap() -> Bool {
        guard let new = waiting?.app else { return false }
        waiting = nil
        defer { forget(new) }
        do {
            try Kept.keep()
            _ = try FileManager.default.replaceItemAt(Bundle.main.bundleURL, withItemAt: new)
            return true
        } catch {
            if !Kept.isOnTrial { Kept.drop() }
            NSLog("Shlorp could not update: \(error)")
            return false
        }
    }

    /// Opens the app again, after `swap`, and puts the old one back if that does not go well.
    func relaunch() -> Bool {
        guard Kept.watch("leaving") else { return false }
        NSApp.terminate(nil)
        return true
    }
}

/// The app from before an update, until the new one has run well once. Hidden and without ".app" at
/// the end, so it is not in Launchpad, Spotlight or "Open With".
enum Kept {
    private static let app = Bundle.main.bundleURL
    private static let copy = app.deletingLastPathComponent()
        .appending(path: ".\(app.lastPathComponent).kept")
    /// The build that did not work.
    private static let note = Saved.folder.appending(path: "bad-update")
    private static let mine =
        Int(Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "") ?? 0
    static var bad: Int { (try? String(contentsOf: note, encoding: .utf8)).flatMap(Int.init) ?? 0 }
    private static var build: Int? {
        let info = NSDictionary(contentsOf: copy.appending(path: "Contents/Info.plist"))
        return (info?["CFBundleVersion"] as? String).flatMap(Int.init)
    }
    /// This app is new, and the one before it is still there.
    static var isOnTrial: Bool { build.map { $0 < mine } ?? false }

    /// A clone on APFS: no time and no room. It is renamed when all of it is there.
    static func keep() throws {
        if isOnTrial { return }  // the one that is kept is the last that is known to work
        drop()
        let half = copy.appendingPathExtension("new")
        try FileManager.default.copyItem(at: app, to: half)
        try FileManager.default.moveItem(at: half, to: copy)
    }
    /// Renamed first, so that it is never there half.
    static func drop() {
        let fm = FileManager.default
        let gone = copy.appendingPathExtension("gone")
        try? fm.removeItem(at: gone)
        try? fm.moveItem(at: copy, to: gone)
        try? fm.removeItem(at: gone)
        try? fm.removeItem(at: copy.appendingPathExtension("new"))
    }
    /// It ran well, or somebody quit it the normal way.
    /// Not when a newer one has taken its place meanwhile: that one has yet to show it.
    static func confirm() {
        let info = NSDictionary(contentsOf: app.appending(path: "Contents/Info.plist"))
        if isOnTrial, (info?["CFBundleVersion"] as? String).flatMap(Int.init) == mine { drop() }
    }

    /// Every start. A new app that was not opened by the watcher gets one now: it was put in place
    /// when the old one quit, or the Mac restarted in the middle.
    static func check() {
        if !isOnTrial { return drop() }
        if !CommandLine.arguments.contains("--updated") { _ = watch("running") }
    }

    /// A shell that outlives this app and ends when it is decided. "leaving": this app quits now, and
    /// the shell opens the new one. "running": this is the new one.
    static func watch(_ mode: String) -> Bool {
        var how = [app.path]  // what `open` is asked to start
        #if DEBUG
            how +=
                ProcessInfo.processInfo.environment["SHLORP_OPEN"]?.split(separator: "|").map(
                    String.init) ?? []
        #endif
        // only an app that is signed like this one, and unchanged, is ever put back
        var code: SecStaticCode?
        var need: SecRequirement?
        var text: CFString?
        SecStaticCodeCreateWithPath(app as CFURL, [], &code)
        if let code { SecCodeCopyDesignatedRequirement(code, [], &need) }
        if let need { SecRequirementCopyString(need, [], &text) }
        var ours = text as String? ?? ""
        // a build without a certificate is known only by its own sum, which the old one cannot have
        if ours.hasPrefix("cdhash") {
            ours = "identifier \"\(Bundle.main.bundleIdentifier ?? "")\""
        }
        let info = NSDictionary(contentsOf: app.appending(path: "Contents/Info.plist"))
        let script = """
            pid=$1 app=$2 kept=$3 ours=$4 build=$5 note=$6
            shift 6
            if [ "$0" = leaving ]; then
              while kill -0 $pid 2>/dev/null; do sleep 0.05; done
              open -W "$@" --args --updated &
              pid=$!
            fi
            while [ -e "$kept/Contents/Info.plist" ] && kill -0 $pid 2>/dev/null; do sleep 0.5; done
            [ "$0" != leaving ] || kill $pid 2>/dev/null
            [ -e "$kept/Contents/Info.plist" ] || exit 0
            # somebody else has put another app there meanwhile
            [ ! -e "$app" ] || [ "$(plutil -extract CFBundleVersion raw "$app/Contents/Info.plist")" = "$build" ] || exit 0
            codesign --verify --strict -R="$ours" "$kept" || exit 1
            "$kept/Contents/MacOS/Shlorp" --restore "$app" "$note" "$build" && exec open "$@" --args --undone
            """
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/bin/sh")
        p.arguments =
            [
                "-c", script, mode, "\(getpid())", app.path, copy.path, ours,
                info?["CFBundleVersion"] as? String ?? "", note.path,
            ] + how
        return (try? p.run()) != nil
    }

    /// Runs in the kept app: puts itself back where it was.
    static func restore(_ words: [String]) -> Bool {
        guard words.count == 3 else { return false }
        let to = URL(fileURLWithPath: words[0])
        // before the swap, so that it is not tried again even if the Mac stops in between
        try? Data(words[2].utf8).write(to: URL(fileURLWithPath: words[1]), options: .atomic)
        do {
            if FileManager.default.fileExists(atPath: to.path) {
                _ = try FileManager.default.replaceItemAt(to, withItemAt: Bundle.main.bundleURL)
            } else {
                try FileManager.default.moveItem(at: Bundle.main.bundleURL, to: to)
            }
            return true
        } catch {
            NSLog("Shlorp could not go back: \(error)")
            return false
        }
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
            info["CFBundleVersion"] as? String == "\(build)", starts(app)
        else { throw CocoaError(.fileReadCorruptFile) }
        return app
    } catch {
        try? fm.removeItem(at: dir)
        throw error
    }
}

/// Does macOS load it at all? One that cannot even start would have nobody to undo it.
private func starts(_ app: URL) -> Bool {
    let p = Process()
    p.executableURL = app.appending(path: "Contents/MacOS/Shlorp")
    p.arguments = ["--try"]
    guard (try? p.run()) != nil else { return false }
    p.waitUntilExit()
    return p.terminationStatus == 0
}
