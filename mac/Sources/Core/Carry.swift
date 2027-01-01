import CryptoKit
import Foundation

/// Big things on their way. The session only says what should come. The bytes take connections of
/// their own, so a text never waits behind a film.

/// How far something big is.
public struct Carried: Equatable, Sendable {
    public internal(set) var done: Int, total: Int
    public internal(set) var perSecond = 0.0
    /// The other device is away right now.
    public internal(set) var waits = false
    /// From here to there.
    public let isLeaving: Bool
    public var part: Double { total == 0 ? 0 : Double(done) / Double(total) }
    /// In seconds, as soon as there is an idea of it.
    public var left: Double? {
        perSecond > 0 && !waits ? Double(total - done) / perSecond : nil
    }
}

/// How it ended.
public enum Ended: Equatable, Sendable {
    case here([URL])
    case sent
    case stopped
    /// It was moved or changed on the other device, or that one started again.
    case gone
    case noRoom
    /// Downloads cannot be written.
    case failed
}

/// The speed of the last few seconds.
private struct Meter {
    private var seen: [(at: ContinuousClock.Instant, done: Int)] = []
    private(set) var moved = ContinuousClock.now
    mutating func read(_ done: Int) -> Double {
        let now = ContinuousClock.now
        if seen.last?.done != done { moved = now }
        seen.append((now, done))
        while seen.count > 2, seen[0].at < now - .seconds(3) { seen.removeFirst() }
        let time = seen[0].at.duration(to: now) / .seconds(1)
        return time < 0.5 ? 0 : max(0, Double(done - seen[0].done)) / time
    }
}

/// Reading and writing blocks, so each has a thread of its own.
private func work(
    _ run: @escaping @Sendable () throws -> Void, then: @escaping @Sendable (Error?) -> Void
) {
    let thread = Thread {
        do {
            try run()
            then(nil)
        } catch { then(error) }
    }
    thread.qualityOfService = .userInitiated
    thread.start()
}

/// Something we get.
@MainActor final class Getting {
    enum Event {
        case files(Data, port: UInt16)
        case lane(Lane)
        case full
        case broken(Error?)
        case end(UInt8)
    }
    let from: Data, folder: URL
    var task: Task<Void, Never>?
    var sink: Sink?
    var progress: Carried
    fileprivate var meter = Meter()
    /// Of this try: where it was asked, and that the pieces can come.
    weak var session: Link.Session?
    var ready = false
    var ticket = Data(), tell: AsyncStream<Event>.Continuation?
    init(from: Data, folder: URL, total: Int) {
        (self.from, self.folder) = (from, folder)
        progress = Carried(done: 0, total: total, waits: true, isLeaving: false)
    }
}

/// Something another device gets from us.
@MainActor final class Giving {
    let clip: Data, to: Data, seal: Seal
    var source: Source?
    var progress: Carried
    var lanes: [Lane] = []
    fileprivate var meter = Meter()
    init(clip: Data, to: Data, seal: Seal, total: Int) {
        (self.clip, self.to, self.seal) = (clip, to, seal)
        progress = Carried(done: 0, total: total, isLeaving: true)
    }
    /// No more pieces. The other side hangs up when it hears why: a line that breaks before that
    /// looks like bad Wi-Fi, and it would ask again.
    func stop() {
        source?.stop()
        Task { [lanes] in
            try? await Task.sleep(for: .seconds(3))
            lanes.forEach { $0.stop() }
        }
    }
}

extension Link {
    /// Of the one that is furthest behind, when several devices get it at once.
    public func progress(of clip: Data) -> Carried? {
        getting[clip]?.progress
            ?? giving.values.filter { $0.clip == clip }.map(\.progress).min { $0.part < $1.part }
    }
    public var isCarrying: Bool { !getting.isEmpty || !giving.isEmpty }
    /// Can it still be asked for?
    public func canGet(_ clip: Data) -> Bool { offered[clip] != nil }

    public func get(_ clip: Clip, into folder: URL) {
        guard case .big(let big) = clip.body, let from = offered[clip.id], getting[clip.id] == nil
        else { return }
        let g = Getting(from: from, folder: folder, total: big.size)
        getting[clip.id] = g
        watch()
        g.task = Task {
            let how = await fetch(clip.id, g)
            guard getting[clip.id] === g else { return }
            getting[clip.id] = nil
            if case .gone = how { offered[clip.id] = nil }
            ended(clip.id, how)
        }
    }

    /// On either side.
    public func stop(_ clip: Data) {
        end(clip, .stopped)
        for (ticket, g) in giving where g.clip == clip {
            sessions[g.to]?.post(.end, ticket + [1])
            letGo(ticket)
            ended(clip, .stopped)
        }
    }
    /// It is not one of yours any more: nothing goes there, and nothing comes from it.
    func forgetBig(_ device: Data) {
        offered = offered.filter { $0.value != device }
        for (clip, g) in getting where g.from == device { end(clip, .gone) }
        for (ticket, g) in giving where g.to == device {
            letGo(ticket)
            ended(g.clip, .stopped)
        }
    }
    private func end(_ clip: Data, _ how: Ended) {
        guard let g = getting.removeValue(forKey: clip) else { return }
        g.task?.cancel()
        if !g.ticket.isEmpty { sessions[g.from]?.post(.end, g.ticket + [1]) }
        g.tell?.finish()
        ended(clip, how)
    }

    // MARK: getting

    /// Goes on until all of it is here, over lost connections and restarts of the Wi-Fi.
    private func fetch(_ clip: Data, _ g: Getting) async -> Ended {
        let folder = g.folder
        var tries = 0
        var starts = 0
        while !Task.isCancelled {
            guard let s = sessions[g.from], s.takesBig, !s.pipe.slow else {
                g.progress.waits = true
                if !devices.contains(where: { $0.id == g.from }) { return .gone }
                try? await Task.sleep(for: .milliseconds(300))
                continue
            }
            let before = g.sink?.received ?? 0
            let key = randomBytes(32)
            let seal = Seal(key: SymmetricKey(data: key))
            let (events, tell) = AsyncStream.makeStream(of: Getting.Event.self)
            (g.ticket, g.tell) = (randomBytes(16), tell)
            let ticket = g.ticket
            var lanes: [Lane] = []
            defer { lanes.forEach { $0.stop() } }
            func fill(_ lane: Lane) {
                guard let sink = g.sink else { return }
                work {
                    try lane.fill(sink, seal)
                } then: {
                    tell.yield($0.map { .broken($0) } ?? .full)
                }
            }
            s.post(
                .get,
                clip + ticket + key + UInt32(g.sink?.firstMissing ?? 0).bytes
                    + doorPort(s).bytes)
            (g.session, g.ready, g.progress.waits) = (s, false, false)

            next: for await event in events {
                switch event {
                case .files where g.ready: continue  // once is enough
                case .files(let list, let port):
                    guard !list.isEmpty else { return .gone }
                    let old = g.sink
                    g.sink = nil
                    // only now: looking in Downloads makes macOS ask for it
                    let isFirst = !hasTidied
                    hasTidied = true
                    let made = await Task.detached { () -> Result<Sink, Error> in
                        Result {
                            let tree = try Tree(wire: list)
                            if let old, old.tree == tree { return old }
                            try FileManager.default.createDirectory(
                                at: folder, withIntermediateDirectories: true)
                            if isFirst { Sink.tidy(folder) }
                            let free = try folder.resourceValues(forKeys: [
                                .volumeAvailableCapacityForImportantUsageKey
                            ]).volumeAvailableCapacityForImportantUsage
                            if let free, free < tree.size { throw Tree.Trouble.disk(ENOSPC) }
                            return try Sink(tree, in: folder)
                        }
                    }.value
                    switch made {
                    case .failure(let error): return end(error, s, ticket)
                    case .success(let sink):
                        if old != nil, old !== sink {
                            // it changed there while it came. One that never stops changing ends.
                            starts += 1
                            if starts > 2 { return end(nil, s, ticket) }
                            g.sink = sink
                            break next  // the pieces that come now are not the first ones
                        }
                        g.sink = sink
                        g.progress.total = sink.tree.size
                    }
                    if g.sink!.isFull {
                        tell.yield(.full)
                        continue
                    }
                    (g.ready, g.meter) = (true, Meter())
                    lanes.forEach(fill)
                    if s.weCalled {
                        open(s, port, ticket) { tell.yield($0.map { .lane($0) } ?? .broken(nil)) }
                    }
                case .lane(let lane):
                    guard lanes.count < 16 else { continue }
                    lanes.append(lane)
                    if g.ready { fill(lane) }
                case .full:
                    let sink = g.sink!
                    g.progress.done = sink.received
                    let urls = await Task.detached { Result { try sink.finish() } }.value
                    guard case .success(let urls) = urls else { return end(nil, s, ticket) }
                    sessions[g.from]?.post(.end, ticket + [0])
                    return .here(urls)
                case .broken(let error):
                    if case Tree.Trouble.disk? = error { return end(error, s, ticket) }
                    break next
                case .end(let why): return why == 1 ? .stopped : .gone
                }
            }
            if Task.isCancelled { break }
            tries = (g.sink?.received ?? 0) > before ? 0 : tries + 1
            try? await Task.sleep(for: .seconds([0.2, 1, 2, 4, 8][min(tries, 4)]))
        }
        return .stopped
    }
    private func end(_ error: Error?, _ s: Session, _ ticket: Data) -> Ended {
        s.post(.end, ticket + [1])
        if case Tree.Trouble.disk(let n)? = error, n == ENOSPC { return .noRoom }
        return .failed
    }

    /// The side that got through with the session makes the connections too: between the two can be
    /// a firewall that lets only one of them call.
    private func open(
        _ s: Session, _ port: UInt16, _ ticket: Data,
        _ ready: @escaping @MainActor (Lane?) -> Void
    ) {
        let host = s.pipe.host
        for _ in 0..<Lane.many {
            Thread.detachNewThread {
                let lane = try? Lane(host, port, ticket)
                Task { @MainActor in ready(lane) }
            }
        }
    }
    /// For the other side, when it makes the connections. 0: it does not.
    private func doorPort(_ s: Session) -> UInt16 {
        guard !s.weCalled else { return 0 }
        door = door ?? (try? Door { [weak self] in self?.came($0, $1) })
        return door?.port ?? 0
    }

    /// Somebody called with a ticket: for what we get, or for what we give.
    private func came(_ lane: Lane, _ ticket: Data) {
        if let g = getting.values.first(where: { $0.ticket == ticket }) {
            g.tell?.yield(.lane(lane))
        } else if let g = giving[ticket], g.lanes.count < 16 {
            give(lane, g)
        }
    }

    // MARK: giving

    func asked(_ body: Data, by id: Data, _ s: Session) throws {
        var r = Reader(body)
        let clip = try r.take(16)
        let ticket = try r.take(16)
        let seal = Seal(key: SymmetricKey(data: try r.take(32)))
        let from = Int(try r.number(4))
        let port = UInt16(try r.number(2))
        for (old, g) in giving where g.clip == clip && g.to == id { letGo(old) }
        guard let big = mine[clip] else { return s.post(.files, ticket + UInt16(0).bytes) }
        let g = Giving(clip: clip, to: id, seal: seal, total: big.size)
        giving[ticket] = g
        watch()
        Task {
            let tree = await Task.detached { try? Tree(big.urls) }.value
            guard giving[ticket] === g else { return }
            guard let tree, !tree.entries.isEmpty else {
                letGo(ticket)
                return s.post(.files, ticket + UInt16(0).bytes)
            }
            let list = await Task.detached { tree.wire }.value
            guard list.count < maxClip else {
                letGo(ticket)
                return s.post(.files, ticket + UInt16(0).bytes)
            }
            g.source = Source(tree, from: from)
            g.progress.total = tree.size
            s.post(.files, ticket + doorPort(s).bytes + list)
            if s.weCalled {
                open(s, port, ticket) { lane in
                    if let lane, self.giving[ticket] === g { self.give(lane, g) }
                }
            }
        }
    }
    private func give(_ lane: Lane, _ g: Giving) {
        guard let source = g.source else { return }
        let seal = g.seal
        g.lanes.append(lane)
        work {
            try lane.empty(source, seal)
        } then: {
            if $0 != nil { lane.stop() }
        }
    }
    func letGo(_ ticket: Data) { giving.removeValue(forKey: ticket)?.stop() }

    /// FILES and END, by ticket.
    func heardAbout(_ kind: Kind, _ body: Data) throws {
        var r = Reader(body)
        let ticket = try r.take(16)
        let port = kind == .files ? UInt16(try r.number(2)) : 0
        if let g = getting.values.first(where: { $0.ticket == ticket }) {
            g.tell?.yield(kind == .files ? .files(r.rest, port: port) : .end(r.rest.first ?? 1))
        } else if kind == .end, let g = giving[ticket] {
            letGo(ticket)
            ended(g.clip, r.rest.first == 0 ? .sent : .stopped)
        }
    }

    // MARK: how far

    /// Ten times a second while something is on its way, and never otherwise.
    private func watch() {
        guard watcher == nil else { return }
        watcher = Task {
            while isCarrying {
                for g in getting.values {
                    g.progress.done = g.sink?.received ?? 0
                    g.progress.perSecond = g.meter.read(g.progress.done)
                    // nothing came for a while: the line is dead, even if nobody said so. And what
                    // was asked in a session that is over gets no answer
                    let isLost =
                        g.ready
                        ? g.meter.moved < .now - .seconds(8) : sessions[g.from] !== g.session
                    if isLost { g.tell?.yield(.broken(nil)) }
                }
                for (ticket, g) in giving {
                    guard let source = g.source else { continue }
                    g.progress.done = source.sent
                    g.progress.perSecond = g.meter.read(g.progress.done)
                    if g.meter.moved < .now - .seconds(20) { letGo(ticket) }
                }
                moved()
                try? await Task.sleep(for: .milliseconds(100))
            }
            (watcher, door) = (nil, nil)
            moved()
        }
    }
}
