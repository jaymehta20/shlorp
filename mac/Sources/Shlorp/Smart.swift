import AppKit
import Core
import Vision

/// The one thing a copy is good for, besides pasting it. Only offered, and only when it is clear.
enum Offer: Equatable, Sendable {
    case open(String, URL)
    case event(String, DateInterval)
    /// A secret goes nowhere by itself, and neither do files.
    case send
    /// Something big that is still only on the other device, or on its way.
    case get, stop
    case show([URL])

    var name: String {
        switch self {
        case .open(let name, _): name
        case .event: "Calendar"
        case .send: "Send"
        case .get: "Get"
        case .stop: "Stop"
        case .show: "Show"
        }
    }

    /// Runs away from the main thread: the first look for an address takes a moment.
    static func find(in clip: Clip) -> Offer? {
        let isOurs = clip.from == nil && (clip.look == .file || clip.source != nil)
        if clip.look == .secret || isOurs { return .send }
        if let link = clip.opens, let url = URL(string: link) {
            return .open(url.scheme == "mailto" ? "Mail" : "Open", url)
        }
        if let number = clip.calls, let url = URL(string: "tel:" + number) {
            return .open("Call", url)
        }
        guard clip.look == .text, case .text(let body) = clip.body, body.utf8.count <= 200 else {
            return nil
        }
        let text = body.trimmingCharacters(in: .whitespacesAndNewlines)
        let whole = NSRange(text.startIndex..., in: text)
        guard let all = detector?.matches(in: text, range: whole), all.count == 1,
            let match = all.first, let range = Range(match.range, in: text)
        else { return nil }
        let found = text[range]
        switch match.resultType {
        case .address where match.range == whole:
            var maps = URLComponents(string: "maps://")!
            maps.queryItems = [URLQueryItem(name: "q", value: text)]
            return maps.url.map { .open("Maps", $0) }
        case .date:  // a day and a time that is still to come: a time alone could be anything
            let time = /\b[0-9]{1,2}(:[0-9]{2}( ?[ap]m)?| ?[ap]m)\b/.ignoresCase()
            let day = found.replacing(time, with: "").replacing("at", with: "")
            guard let date = match.date, date > .now, found.contains(time),
                day.contains(where: { $0.isLetter || $0.isNumber })
            else { return nil }
            let length = match.duration > 0 ? match.duration : 3600
            return .event(text, DateInterval(start: date, duration: length))
        default: return nil
        }
    }
    private static let detector = try? NSDataDetector(
        types: NSTextCheckingResult.CheckingType([.address, .date]).rawValue)

    @MainActor func open() {
        switch self {
        case .open(_, let url): NSWorkspace.shared.open(url)
        case .event(let title, let time):  // Calendar shows it and asks before it adds anything
            let day = { (d: Date) in
                d.formatted(.iso8601.dateSeparator(.omitted).timeSeparator(.omitted))
            }
            let safe = title.replacing(/[\\;,]/) { "\\" + $0.output }.replacing(/\s+/, with: " ")
            let file = FileManager.default.temporaryDirectory.appending(path: "Shlorp.ics")
            let lines = [
                "BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//Shlorp//EN", "BEGIN:VEVENT",
                "UID:\(UUID())", "DTSTAMP:\(day(.now))", "DTSTART:\(day(time.start))",
                "DTEND:\(day(time.end))", "SUMMARY:\(safe)", "END:VEVENT", "END:VCALENDAR", "",
            ]
            guard (try? Data(lines.joined(separator: "\r\n").utf8).write(to: file)) != nil
            else { return }
            NSWorkspace.shared.open(file)
            Task {
                try? await Task.sleep(for: .seconds(30))
                try? FileManager.default.removeItem(at: file)
            }
        case .show(let urls): NSWorkspace.shared.activateFileViewerSelecting(urls)
        case .send, .get, .stop: break
        }
    }
}

/// Reads the words in pictures. That takes a few hundred MB for a moment, so the app starts itself
/// once more to do it: when that is done, all of the memory is back.
enum Reader {
    static let argument = "--read"

    /// The words of every picture, as they come. Stops when nobody wants them any more.
    static func words(in pictures: [(id: Data, picture: Data)]) -> AsyncStream<(Data, String)> {
        AsyncStream { found in
            let child = Process()
            let (ask, answer) = (Pipe(), Pipe())
            child.executableURL = Bundle.main.executableURL
            child.arguments = [argument]
            (child.standardInput, child.standardOutput) = (ask, answer)
            child.standardError = FileHandle.nullDevice
            // when it is gone, writing to it is an error and not the end of this app
            _ = fcntl(ask.fileHandleForWriting.fileDescriptor, F_SETNOSIGPIPE, 1)
            guard (try? child.run()) != nil else { return found.finish() }
            found.onTermination = { _ in child.terminate() }
            Thread.detachNewThread {
                for (id, picture) in pictures {
                    do {
                        try send(picture, to: ask.fileHandleForWriting)
                        let words = try next(from: answer.fileHandleForReading)
                        found.yield((id, String(decoding: words ?? Data(), as: UTF8.self)))
                    } catch { break }
                }
                found.finish()
            }
        }
    }

    /// The other process: a picture comes in, its words go out, until there are no more.
    static func run() -> Never {
        while let picture = try? next(from: .standardInput) {
            autoreleasepool {
                let look = VNRecognizeTextRequest()
                look.automaticallyDetectsLanguage = true
                try? VNImageRequestHandler(data: picture).perform([look])
                let lines = look.results?.compactMap { $0.topCandidates(1).first?.string } ?? []
                try? send(Data(lines.joined(separator: "\n").utf8), to: .standardOutput)
            }
        }
        exit(0)
    }

    // both ways: how long it is, and then that
    private static func send(_ data: Data, to pipe: FileHandle) throws {
        try pipe.write(contentsOf: withUnsafeBytes(of: data.count) { Data($0) })
        try pipe.write(contentsOf: data)
    }
    private static func next(from pipe: FileHandle) throws -> Data? {
        guard let head = try pipe.read(upToCount: 8), head.count == 8 else { return nil }
        let size = head.withUnsafeBytes { $0.loadUnaligned(as: Int.self) }
        return size == 0 ? Data() : try pipe.read(upToCount: size)
    }
}
