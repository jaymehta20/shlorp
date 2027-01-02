import AppKit
import Core
import CryptoKit
import UniformTypeIdentifiers

/// Watches what is copied and puts received copies there. macOS has no notification for this, so it
/// looks at a counter: all the time while ⌘ is down, otherwise four times a second, less often when
/// nobody touches the Mac, and not at all while the screen is off.
@MainActor final class Clipboard {
    /// With files, also where they are.
    var copied: (Clip.Body, Big?) -> Void = { _, _ in }
    /// Something too big to send is on the clipboard: its name. nil: not any more.
    var tooBig: (String?) -> Void = { _ in }
    /// Somebody is at the Mac. Called many times a second.
    var used: () -> Void = {}
    /// ⌘ is down, and a copy may be next.
    var soon: () -> Void = {}
    private var closelyUntil = ContinuousClock.now
    private let board: NSPasteboard
    private var count: Int, seen = 0
    private var timer: Timer?
    private var promise: AsPNG?
    /// To paste a file it has to be somewhere under its own name. macOS empties this folder too.
    private let folder = FileManager.default.temporaryDirectory.appending(
        path: Saved.folder.lastPathComponent + "-files")
    private var files: [Data: [URL]] = [:]
    private var counting: Task<Void, Never>?
    /// Ours, and still on the clipboard.
    private var last: Data?
    /// On everything we put there, with the id of the copy.
    private static let mark = NSPasteboard.PasteboardType("app.shlorp.copy")
    /// Apple's Universal Clipboard puts a copy of another Mac over ours, and two minutes later brings
    /// back what was there, as if somebody had just copied it.
    private var mayBeBack = false, isBack = false
    private var lastCopied: SHA256Digest?

    init(_ board: NSPasteboard) { (self.board, count) = (board, board.changeCount) }

    /// Only "always allow" is good enough: anything less makes macOS ask again at every single
    /// copy.
    var allowed: Bool {
        guard #available(macOS 15.4, *), board.name == .general else { return true }
        return board.accessBehavior == .alwaysAllow
    }

    /// The app only shows up in System Settings after it has asked once.
    func askOnce() {
        if #available(macOS 15.4, *), board.accessBehavior == .default {
            _ = board.string(forType: .string)
        }
    }

    func start() {
        let center = NSWorkspace.shared.notificationCenter
        center.addObserver(
            forName: NSWorkspace.screensDidSleepNotification, object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { self?.timer?.invalidate() } }
        center.addObserver(
            forName: NSWorkspace.screensDidWakeNotification, object: nil, queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                // nobody copies on a dark screen
                if self.board.changeCount != self.count { self.mayBeBack = true }
                self.tick()
            }
        }
        // macOS shows any app that ⌘, ⇧ and such are pressed, but no other key
        NSEvent.addGlobalMonitorForEvents(matching: .flagsChanged) { [weak self] event in
            guard event.modifierFlags.contains(.command) else { return }
            MainActor.assumeIsolated { self?.lookClosely() }
        }
        // a copy from a menu comes right after the button goes up
        NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseUp, .rightMouseUp]) {
            [weak self] _ in MainActor.assumeIsolated { self?.lookClosely(for: .milliseconds(300)) }
        }
        tick()
    }

    func lookClosely() {
        soon()  // not for the mouse: a click would wake the phone all day
        lookClosely(for: .seconds(1.5))
    }
    private func lookClosely(for time: Duration) {
        closelyUntil = max(closelyUntil, .now + time)
        tick()
    }

    private func tick() {
        // an app may still be adding the mark of a password: read what has not changed for a moment
        let fresh = board.changeCount != count && board.changeCount != seen
        seen = board.changeCount
        if !fresh { look() }
        timer?.invalidate()
        // a hand reaches the mouse or the keys well before it copies, so a second is soon enough to
        // speed up again (tests copy without hands)
        let away =
            board.name == .general
            && CGEventSource.secondsSinceLastEventType(
                .combinedSessionState, eventType: CGEventType(rawValue: ~0)!) > 60
        if !away { used() }
        let closely = .now < closelyUntil
        let (wait, tolerance) =
            fresh ? (0.05, 0.01) : closely ? (0.01, 0) : away ? (1, 0.5) : (0.25, 0.1)
        let t = Timer(timeInterval: wait, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        t.tolerance = tolerance
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    func look() {
        guard board.changeCount != count else { return }
        isBack = mayBeBack || board.changeCount < count
        count = board.changeCount
        tooBig(nil)
        guard allowed, let types = board.types else {
            last = nil
            return
        }
        mayBeBack = types.contains(.init("com.apple.is-remote-clipboard"))
        if mayBeBack { return }
        last = isBack ? board.data(forType: Self.mark) : nil
        guard last == nil else { return }
        // password managers mark what nobody else should keep
        let secret = [
            "org.nspasteboard.ConcealedType", "org.nspasteboard.TransientType",
            "org.nspasteboard.AutoGeneratedType",
        ]
        guard !types.contains(where: { secret.contains($0.rawValue) }) else { return }

        if types.contains(.fileURL) {
            lookAtFiles()
        } else if let text = board.string(forType: .string), !text.isEmpty {
            guard text.utf8.count <= maxClip else { return tooBig("Text") }
            if isNew(Data(text.utf8)) { copied(.text(text), nil) }
        } else if let data = board.data(forType: .png) ?? board.data(forType: .init("public.jpeg"))
        {
            if isNew(data) { got(data) }
        } else if let tiff = board.data(forType: .tiff), isNew(tiff) {
            Task {
                guard
                    let png = await Task.detached(operation: {
                        NSBitmapImageRep(data: tiff)?.representation(using: .png, properties: [:])
                    }).value
                else { return }
                got(png)
            }
        }
    }

    /// Copying the same thing twice is fine, and sends it twice.
    private func isNew(_ what: Data) -> Bool {
        let before = lastCopied
        lastCopied = SHA256.hash(data: what)
        return !isBack || lastCopied != before
    }

    /// Up to 64 MB is kept in the history. What is bigger, and a folder, only as long as it is there.
    private func lookAtFiles() {
        let all =
            board.readObjects(
                forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [NSURL]
        let urls = (all ?? []).compactMap(\.filePathURL)
        guard let first = urls.first else { return }
        var size = 0
        var isBig = urls.count > maxFiles
        for url in urls.prefix(maxFiles) {
            guard
                let v = try? url.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey])
            else { return }
            if v.isRegularFile != true { isBig = true }
            size += v.fileSize ?? 0
            if urls.count > 1 { size += url.lastPathComponent.utf8.count + 5 }
        }
        guard isNew(Data(urls.map(\.absoluteString).joined().utf8)) else { return }
        if isBig || size > maxClip { return offer(urls) }
        if urls.count > 1 {
            Task {
                let files = await Task.detached {
                    urls.compactMap { url in
                        (try? Data(contentsOf: url)).map {
                            Clip.File(name: url.lastPathComponent, data: $0)
                        }
                    }
                }.value
                guard files.count == urls.count, files.contains(where: { !$0.data.isEmpty })
                else { return }
                copied(.files(files), place(urls, files.reduce(0) { $0 + $1.data.count }))
            }
            return
        }
        let type = try? first.resourceValues(forKeys: [.contentTypeKey]).contentType
        let isPicture = [.png, .jpeg, .heic, .webP].contains { type?.conforms(to: $0) == true }
        Task {
            if let data = await Task.detached(operation: { try? Data(contentsOf: first) }).value {
                got(
                    data, as: isPicture ? Clip.Body.image : { .file(first.lastPathComponent, $0) },
                    at: place(urls, data.count))
            }
        }
    }
    private func place(_ urls: [URL], _ size: Int) -> Big {
        Big(name: urls[0].lastPathComponent, size: size, count: urls.count, urls: urls)
    }

    private func offer(_ urls: [URL]) {
        // looking through all of a home folder would make macOS ask about photos, contacts and more
        let home = NSHomeDirectory() + "/"
        guard
            !urls.contains(where: {
                home.hasPrefix($0.path == "/" ? "/" : $0.path + "/") || $0.path == home + "Library"
            })
        else { return }
        counting?.cancel()
        let count = count
        counting = Task {
            let look = Task.detached(priority: .utility) { Big(urls) }
            let big = await withTaskCancellationHandler {
                await look.value
            } onCancel: {
                look.cancel()
            }
            guard self.count == count else { return }  // something else was copied meanwhile
            if let big {
                copied(.big(big), nil)
            } else {
                tooBig(urls.count > 1 ? "\(urls.count) files" : urls[0].lastPathComponent)
            }
        }
    }

    private func got(
        _ data: Data, as body: (Data) -> Clip.Body = Clip.Body.image, at place: Big? = nil
    ) {
        guard !data.isEmpty else { return }
        data.count <= maxClip ? copied(body(data), place) : tooBig("Photo")
    }

    /// Only files that can still be pasted keep their place.
    func tidy(keeping ids: Set<Data>) {
        let pasted = count == board.changeCount ? last : nil
        for id in files.keys where !ids.contains(id) && id != pasted {
            try? FileManager.default.removeItem(at: folder.appending(path: id.hex))
            files[id] = nil
        }
    }
    private func place(_ clip: Clip, _ all: [Clip.File]) throws -> [URL] {
        if let there = files[clip.id],
            there.allSatisfy({ FileManager.default.fileExists(atPath: $0.path) })
        {
            return there
        }
        let own = folder.appending(path: clip.id.hex)
        try FileManager.default.createDirectory(at: own, withIntermediateDirectories: true)
        files[clip.id] = try all.map {
            var file = own.appending(path: $0.name)
            try $0.data.write(to: file)
            if clip.from != nil {  // the same care as with a download, when somebody opens an app
                var v = URLResourceValues()
                v.quarantineProperties = [
                    kLSQuarantineTypeKey as String: kLSQuarantineTypeOtherDownload as String
                ]
                try? file.setResourceValues(v)
            }
            return file
        }
        return files[clip.id]!
    }

    func put(_ clip: Clip) {
        var placed: [URL] = []
        if !clip.files.isEmpty {
            // no room on the disk: leave what is on the clipboard
            guard let there = try? place(clip, clip.files) else { return }
            placed = there
        } else if case .big(let big) = clip.body {
            guard !big.urls.isEmpty,
                big.urls.allSatisfy({ FileManager.default.fileExists(atPath: $0.path) })
            else { return }
            placed = big.urls
        }
        // What came from another device stays off Apple's Universal Clipboard. It would offer a copy
        // back to the Mac it was made on, and pasting there would wait for this one to send it.
        board.prepareForNewContents(with: clip.from == nil ? [] : .currentHostOnly)
        last = clip.id
        tooBig(nil)
        switch clip.body {
        case .text(let text):
            board.setString(text, forType: .string)
            if clip.look == .secret {  // other clipboard apps should not keep it either
                board.setString("", forType: .init("org.nspasteboard.ConcealedType"))
            }
        case .file, .files, .big: board.writeObjects(placed as [NSURL])
        case .image(let data):
            let item = NSPasteboardItem()
            let source = CGImageSourceCreateWithData(data as CFData, nil)
            let type = (source.flatMap(CGImageSourceGetType) as String?) ?? UTType.png.identifier
            item.setData(data, forType: .init(type))
            // some apps only take PNG: made when one of them asks
            if type != UTType.png.identifier {
                promise = AsPNG(data)
                item.setDataProvider(promise!, forTypes: [.png])
            }
            board.writeObjects([item])
        }
        board.setData(clip.id, forType: Self.mark)
        lastCopied = nil
        count = board.changeCount
    }
}

private final class AsPNG: NSObject, NSPasteboardItemDataProvider {
    let data: Data
    init(_ data: Data) { self.data = data }
    func pasteboard(
        _ pasteboard: NSPasteboard?, item: NSPasteboardItem,
        provideDataForType type: NSPasteboard.PasteboardType
    ) {
        if let png = NSBitmapImageRep(data: data)?.representation(using: .png, properties: [:]) {
            item.setData(png, forType: type)
        }
    }
}
