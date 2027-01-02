import CryptoKit
import Foundation
import Network
import os

/// Who came and left, never what was copied.
private let log = Logger(subsystem: "app.shlorp", category: "link")

/// A device on this Wi-Fi that is not one of ours yet.
public struct Found: Identifiable, Equatable, Sendable {
    public let id: Data, name: String, kind: DeviceKind
    let endpoint: NWEndpoint
    public init(id: Data, name: String, kind: DeviceKind, endpoint: NWEndpoint) {
        (self.id, self.name, self.kind, self.endpoint) = (id, name, kind, endpoint)
    }
}

/// Finds your devices, pairs with new ones, stays connected to all of them, and makes sure every
/// copy arrives.
@MainActor public final class Link {
    public enum Pairing: Equatable {
        case off, looking
        case asking(String)
        case code(String, agreed: Bool)
    }

    public private(set) var circle: Circle
    public var devices: [Device] { circle.devices }
    public var found: [Found] {
        around.values.filter { f in !devices.contains { $0.id == f.id } }.sorted {
            $0.name < $1.name
        }
    }
    public private(set) var pairing = Pairing.off { didSet { changed() } }
    public private(set) var port: UInt16 = 0
    public var changed: () -> Void = {}
    public var save: (Circle) -> Void = { _ in }
    public var arrived: (Clip) -> Void = { _ in }
    /// Paired here, or introduced by another device of yours.
    public var joined: (Device) -> Void = { _ in }

    /// Something big is further on its way, or came to an end.
    public var moved: () -> Void = {}
    public var ended: (_ clip: Data, _ how: Ended) -> Void = { _, _ in }

    // Carry.swift, by the id of the copy, and `giving` by ticket
    var offered: [Data: Data] = [:], mine: [Data: Big] = [:]
    var getting: [Data: Getting] = [:], giving: [Data: Giving] = [:]
    var watcher: Task<Void, Never>?, hasTidied = false, door: Door?

    private let name: String, kind: DeviceKind, service: String?
    private var listener: NWListener?, browser: NWBrowser?
    private(set) var sessions: [Data: Session] = [:]
    private var waiting: [Data: [Clip]] = [:]
    private var callers: [Data: Task<Void, Never>] = [:]
    private var naps: [Data: Task<Void, Never>] = [:]
    private var calling: [Data: Wire] = [:], hurry: Set<Data> = []
    private var around: [Data: Found] = [:]
    private var strangers: [Wire] = []
    private var seen: [Data] = []
    private var agree: (() -> Void)?
    private var pairingPipe: Wire?, asking: (id: Data, task: Task<Void, Never>)?
    private var guesses = 0
    /// The last one we asked: a firewall there may be in the way.
    public private(set) var unanswered = false
    private var air: Air?
    private let network = NWPathMonitor()
    private var changes = 0

    public init(
        _ circle: Circle, name: String, kind: DeviceKind = .mac, service: String? = "_shlorp._tcp"
    ) {
        (self.circle, self.name, self.kind, self.service) = (circle, name.tidy, kind, service)
    }

    @MainActor final class Session {
        let pipe: Wire
        var channel: Channel
        var sending: Data?
        /// It waits for login codes, and sleeps too deeply for that unless it hears from us.
        var dozes = false
        /// Older versions hang up when they get a file.
        var takesFiles = false, takesSeveral = false, takesBig = false
        /// It has answered, so it has also said what it takes.
        var hasSaid = false
        /// And it did not call us.
        var weCalled = false
        /// Somebody looks at that phone.
        var isUsed = false
        var talksUntil = ContinuousClock.now, talks = false
        init(_ pipe: Wire, _ channel: Channel) { (self.pipe, self.channel) = (pipe, channel) }
        /// Set while something big is sealed in the background: what comes after it waits for it.
        private var last: Task<Void, Never>?
        private var behind = 0
        func post(_ kind: Kind, _ body: Data = Data()) {
            let seal = channel.sealLater(kind, body)
            if last == nil, body.count < 1 << 20 {
                guard let sealed = try? seal() else { return pipe.close() }
                return pipe.write(sealed)
            }
            behind += 1
            last = Task { [before = last] in
                await before?.value
                let sealed = await Task.detached(priority: .userInitiated) {
                    try? frame(seal())
                }.value
                if let sealed { pipe.push(sealed) } else { pipe.close() }
                behind -= 1
                if behind == 0 { last = nil }
            }
        }
        func next() async throws -> (Kind, Data) {
            try channel.open(try await pipe.read())
        }
    }

    // MARK: listening and looking around

    public func start() {
        listen()
        browse()
        for d in devices { keep(d.id) }
        network.pathUpdateHandler = { [weak self] _ in
            MainActor.assumeIsolated { self?.networkChanged() }
        }
        network.start(queue: .main)
    }

    /// The first report only says how it is now. Then it waits until the network holds still.
    private func networkChanged() {
        changes += 1
        let change = changes
        guard change > 1 else { return }
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(1))
            if let self, self.changes == change { self.check() }
        }
    }

    private func listen() {
        // the same port as last time, so the others find us again without searching
        let old = NWEndpoint.Port(rawValue: circle.port).flatMap {
            circle.port == 0 ? nil : try? NWListener(using: Wire.tcp, on: $0)
        }
        guard let l = try? old ?? NWListener(using: Wire.tcp) else { return again() }
        listener = l
        l.service = card
        l.newConnectionHandler = { [weak self] c in
            MainActor.assumeIsolated { self?.accept(Wire(c)) }
        }
        l.stateUpdateHandler = { [weak self, weak l] state in
            MainActor.assumeIsolated {
                guard let self, let l, l === self.listener else { return }
                switch state {
                case .ready:
                    self.port = l.port?.rawValue ?? 0
                    if self.circle.port != self.port {
                        self.circle.port = self.port
                        self.save(self.circle)
                    }
                case .failed:
                    l.cancel()
                    self.listener = nil
                    self.circle.port = 0
                    self.again()
                default: break
                }
            }
        }
        l.start(queue: .main)
    }
    /// What the others see on the network.
    private var card: NWListener.Service? {
        service.map {
            .init(
                name: name, type: $0,
                txtRecord: NWTXTRecord(["v": "2", "id": circle.me.id.hex, "k": "\(kind.rawValue)"]))
        }
    }
    private func again() {
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(1))
            if let self, self.listener == nil { self.listen() }
        }
    }

    func see(_ all: [Data: Found]) {
        let news = all.filter { around[$0.key] == nil }.keys
        around = all
        news.forEach(wake)
        changed()
    }

    private func browse() {
        guard let service else { return }
        let b = NWBrowser(
            for: .bonjourWithTXTRecord(type: service, domain: nil), using: NWParameters())
        browser = b
        b.browseResultsChangedHandler = { [weak self] results, _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                var all: [Data: Found] = [:]
                for r in results {
                    guard case .service(let name, _, _, _) = r.endpoint,
                        case .bonjour(let txt) = r.metadata, txt["v"] == "2",
                        let id = txt["id"].flatMap(Data.init(hex:)), id.count == 16,
                        id != self.circle.me.id,
                        let kind = txt["k"].flatMap(UInt8.init).flatMap(DeviceKind.init)
                    else { continue }
                    all[id] = Found(id: id, name: name.tidy, kind: kind, endpoint: r.endpoint)
                }
                self.see(all)
            }
        }
        b.stateUpdateHandler = { [weak self, weak b] state in
            guard case .failed = state else { return }
            b?.cancel()
            Task { @MainActor in
                try? await Task.sleep(for: .seconds(5))
                self?.browse()
            }
        }
        b.start(queue: .main)
    }

    /// Text over Bluetooth for a phone that is near, but not on the same Wi-Fi. macOS asks for it
    /// the first time, so only when somebody wants it.
    public var overAir: Bool {
        get { air != nil }
        set {
            guard newValue != overAir else { return }
            air?.stop()
            air =
                newValue
                ? Air(
                    id: { [unowned self] in circle.me.id },
                    came: { [unowned self] in accept($0) }) : nil
            if !newValue { for s in sessions.values where s.pipe.slow { s.pipe.close() } }
            tuneAir()
        }
    }
    private func tuneAir() { air?.wanted = devices.contains { $0.kind.isPhone && !isNear($0) } }

    func accept(_ pipe: Wire) {
        // somebody who only holds connections open must not keep our own devices out
        strangers.removeAll { $0.greeted || $0.closed }
        if strangers.count >= 16 { strangers.removeFirst().close() }
        strangers.append(pipe)
        Task {
            pipe.close(after: .seconds(5)) { pipe.greeted }
            do {
                let hi = try await pipe.read()
                switch (hi.first, hi.count) {
                case (0x11, 17) where !pipe.slow: try await answerPair(pipe, Data(hi.dropFirst()))
                case (0x12, 82):
                    try await answerSession(pipe, Data(hi[1..<17]), key: Data(hi[17...]))
                case (0x13, 17) where !pipe.slow:
                    let id = Data(hi.dropFirst())
                    // it is back, and a call from just before that is never answered
                    if let old = calling[id] {
                        hurry.insert(id)
                        old.close(after: .milliseconds(300)) { self.calling[id] !== old }
                    } else if let s = sessions[id] {
                        ping(s, id)  // it lost this one, and we did not notice
                    } else {
                        wake(id)
                    }
                default: break
                }
            } catch {}
            pipe.close()
        }
    }

    // MARK: pairing

    public func startPairing() { if pairing == .off { pairing = .looking } }
    public func stopPairing() {
        asking?.task.cancel()
        asking = nil
        pairingPipe?.close()
        pairingPipe = nil
        agree = nil
        unanswered = false
        pairing = .off
    }
    /// The person here says the numbers match.
    public func confirm() { agree?() }

    public func pair(with f: Found) {
        guard pairing == .looking else { return }
        pairingPipe?.close()  // somebody who asked us, and has no number yet
        pairingPipe = nil
        unanswered = false
        pairing = .asking(f.name)
        asking = (
            f.id,
            Task { [weak self] in
                var answered = false
                while !Task.isCancelled, let self {
                    let pipe = Wire(NWConnection(to: f.endpoint, using: Wire.calling))
                    pipe.close(after: .seconds(5)) { pipe.greeted }
                    do {
                        try await self.askPair(pipe, f.id) { answered = true }
                        break
                    } catch WireError.refused {
                        try? await Task.sleep(for: .seconds(1))  // until it is adding devices too
                    } catch { break }
                }
                guard !Task.isCancelled, let self else { return }
                self.asking = nil
                self.unanswered = !answered
                if self.pairing != .off { self.pairing = .looking }
            }
        )
    }

    private func askPair(_ pipe: Wire, _ id: Data, answered: () -> Void) async throws {
        defer {
            pipe.close()
            if pairingPipe === pipe {
                pairingPipe = nil
                agree = nil
            }
        }
        let key = P256.KeyAgreement.PrivateKey()
        let mine = key.publicKey.x963Representation + randomBytes(16)
        pipe.write([0x11] + circle.me.id)
        let commit = try await pipe.read()
        answered()
        guard commit.count == 32 else { throw WireError.refused }
        pipe.write(mine)
        let theirs = try await pipe.read()
        guard theirs.count == 97, theirs.prefix(16) == id,
            sha256(Data(theirs.dropFirst(16))) == commit
        else { throw WireError.badMessage }
        try await compare(
            pipe, id, try ecdh(key, Data(theirs[16..<81])),
            sha256(circle.me.id + commit + mine + theirs), called: false)
    }

    private func answerPair(_ pipe: Wire, _ id: Data) async throws {
        // both people tapped each other: the lower id is the one that asks
        let crossed = asking.map { $0.id == id && id.precedes(circle.me.id) } ?? false
        guard pairingPipe == nil, guesses < 5, pairing == .looking || crossed else {
            return await pipe.say(last: Data([0]))
        }
        asking?.task.cancel()
        asking = nil
        pairingPipe = pipe
        defer {
            if pairingPipe === pipe {
                pairingPipe = nil
                agree = nil
                if pairing != .off { pairing = .looking }
            }
        }
        let key = P256.KeyAgreement.PrivateKey()
        let pub = key.publicKey.x963Representation
        let nonce = randomBytes(16)
        let commit = sha256(pub + nonce)
        pipe.write(commit)
        let theirs = try await pipe.read()
        guard theirs.count == 81 else { throw WireError.badMessage }
        // whoever hangs up now knows the number, and may try until it fits: five times a minute
        guesses += 1
        Task {
            try? await Task.sleep(for: .seconds(60))
            guesses = max(0, guesses - 1)
        }
        pipe.write(circle.me.id + pub + nonce)
        try await compare(
            pipe, id, try ecdh(key, theirs.prefix(65)),
            sha256(id + commit + theirs + circle.me.id + pub + nonce), called: true)
    }

    /// The same for both sides: show the number, and remember each other once both people said yes.
    private func compare(_ pipe: Wire, _ id: Data, _ shared: Data, _ transcript: Data, called: Bool)
        async throws
    {
        let s = Session(
            pipe,
            Channel(
                shared: shared, pairSecret: hkdf(shared, salt: transcript, info: "shlorp2 pair"),
                transcript: transcript, called: called))
        s.post(.hello, circle.hello(kind, name))
        let (k, body) = try await s.next()
        guard k == .hello else { throw WireError.badMessage }
        let hi = try Hello(body)
        // a slow stranger must not change the number while you look at another one
        try Task.checkCancellation()
        guard pairing != .off, pairingPipe === (called ? pipe : nil) else {
            throw WireError.refused
        }
        pairingPipe = pipe
        pipe.greeted = true
        pipe.limit = maxRoster  // many devices do not fit in a tiny message
        pipe.close(after: .seconds(120)) { [weak self] in self?.pairingPipe !== pipe }

        var mine = false
        var yours = false
        let both = { [weak self] in if let self, mine, yours { s.post(.roster, self.circle.roster) }
        }
        let code = pairingCode(shared, transcript: transcript)
        agree = { [weak self] in
            guard !mine else { return }
            mine = true
            s.post(.confirm)
            self?.pairing = .code(code, agreed: true)
            both()
        }
        pairing = .code(code, agreed: false)
        while true {
            let (k, body) = try await s.next()
            if k == .confirm, !yours {
                yours = true
                both()
            }
            guard k == .roster, mine, yours else { continue }
            // one of us was removed while it was away: it has just heard so, and has to come back
            // as somebody new. Both of us may have removed the other.
            if circle.removed.contains(id) {
                var copy = circle
                if try copy.merge(body).me { try heard(body) }
                throw WireError.badMessage
            }
            let old = circle.me.id
            let device = Device(
                id: id, key: hi.key, kind: hi.kind, name: hi.name, host: pipe.host, port: hi.port)
            try heard(body)
            guard old == circle.me.id else { throw WireError.badMessage }
            drop(id)
            circle.devices.append(device)
            pairingPipe = nil
            agree = nil
            guesses = 0
            pairing = .off
            rosterChanged()
            keep(id)
            joined(device)
            break
        }
        try? await Task.sleep(for: .milliseconds(200))  // our last word has to get there
    }

    // MARK: the devices we know

    /// Removes it everywhere: the others hear it from us or from each other.
    public func forget(_ device: Device) {
        circle.removed.insert(device.id)
        circle.devices.removeAll { $0.id == device.id }
        let s = sessions[device.id]
        rosterChanged()  // it hears so as well, while it is still connected
        Task {
            try? await Task.sleep(for: .milliseconds(200))
            s?.pipe.close()
            if !self.devices.contains(where: { $0.id == device.id }) { self.drop(device.id) }
        }
    }
    public func mute(_ device: Device, _ on: Bool) {
        guard let i = devices.firstIndex(where: { $0.id == device.id }) else { return }
        circle.devices[i].muted = on
        save(circle)
        changed()
    }

    private func drop(_ id: Data) {
        callers.removeValue(forKey: id)?.cancel()
        naps.removeValue(forKey: id)?.cancel()
        waiting[id] = nil
        sessions.removeValue(forKey: id)?.pipe.close()
        circle.devices.removeAll { $0.id == id }
        forgetBig(id)
    }

    private func rosterChanged() {
        save(circle)
        tuneAir()
        for (_, s) in sessions { s.post(.roster, circle.roster) }
        changed()
    }

    private func heard(_ roster: Data) throws {
        var now = circle
        let (new, gone, me) = try now.merge(roster)
        circle = now
        if me {  // removed by another device: start clean, as somebody new
            for d in devices { drop(d.id) }
            let port = circle.port
            circle = Circle()
            circle.port = port
            save(circle)
            listener?.service = card
            return changed()
        }
        gone.forEach(drop)
        guard !new.isEmpty || !gone.isEmpty else { return }
        rosterChanged()
        for d in new {
            keep(d.id)
            joined(d)
        }
    }

    // MARK: sessions

    private func weCall(_ d: Device) -> Bool {
        kind.isPhone == d.kind.isPhone ? circle.me.id.precedes(d.id) : kind.isPhone
    }

    /// One task per device that we have to call. It never gives up, only waits longer.
    private func keep(_ id: Data) {
        guard let d = devices.first(where: { $0.id == id }), weCall(d), callers[id] == nil else {
            return wake(id)
        }
        startCalling(id)
    }
    /// It should have called by now. A firewall on this Mac keeps calls out, but lets ours through.
    private func callBack(_ id: Data) {
        guard let d = devices.first(where: { $0.id == id }), !weCall(d), sessions[id] == nil,
            callers[id] == nil, around[id] != nil
        else { return }
        startCalling(id)
    }
    /// `silent`: when a PING went out that the session there is has not answered.
    private func startCalling(_ id: Data, silent: ContinuousClock.Instant? = nil) {
        callers[id] = Task { [weak self] in
            var tries = 0
            while !Task.isCancelled {
                guard let self, let d = self.devices.first(where: { $0.id == id }) else { return }
                // it can be in our place only while that device is around
                if !self.weCall(d), self.around[id] == nil {
                    self.callers[id] = nil
                    return
                }
                if self.isFree(id, silent), let to = self.around[id]?.endpoint ?? d.endpoint {
                    let pipe = Wire(NWConnection(to: to, using: Wire.calling))
                    pipe.close(after: .seconds(5)) { pipe.greeted }
                    self.calling[id] = pipe
                    try? await self.call(pipe, d, silent) {
                        tries = 0
                        self.calling[id] = nil
                        self.hurry.remove(id)
                    }
                    // another loop may have taken over, with a call of its own
                    if self.calling[id] === pipe { self.calling[id] = nil }
                    pipe.close()
                }
                if Task.isCancelled { return }
                if self.hurry.remove(id) != nil { continue }
                let wait = [1, 2, 4, 8, 15, 30, 60][min(tries, 6)]
                tries += 1
                let nap = Task { _ = try? await Task.sleep(for: .seconds(wait)) }
                self.naps[id] = nap
                await nap.value
            }
        }
    }

    /// Try now instead of later. If it is the other side that calls, ask it to.
    private func wake(_ id: Data) {
        guard sessions[id] == nil, let d = devices.first(where: { $0.id == id }) else { return }
        if weCall(d) || callers[id] != nil {
            naps[id]?.cancel()
            return
        }
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(3))
            self?.callBack(id)
        }
        ask(d)
    }
    private func ask(_ d: Device) {
        guard let to = around[d.id]?.endpoint ?? d.endpoint else { return }
        let pipe = Wire(NWConnection(to: to, using: Wire.calling))
        let me = circle.me.id
        pipe.close(after: .seconds(5)) { false }
        Task { await pipe.say(last: [0x13] + me) }
    }

    /// No session that works would be lost: there is none, it is over Bluetooth, or it is silent.
    private func isFree(_ id: Data, _ silent: ContinuousClock.Instant?) -> Bool {
        guard let s = sessions[id], !s.pipe.slow else { return true }
        return silent.map { s.pipe.lastHeard <= $0 } ?? false
    }

    private func call(
        _ pipe: Wire, _ d: Device, _ silent: ContinuousClock.Instant?, known: () -> Void
    ) async throws {
        let key = P256.KeyAgreement.PrivateKey()
        let pub = key.publicKey.x963Representation
        pipe.write([0x12] + circle.me.id + pub)
        let theirs = try await pipe.read()
        // or it got through by itself, or the old session has answered after all
        guard theirs.count == 65, callers[d.id] != nil, isFree(d.id, silent)
        else { throw WireError.refused }
        let secret = hkdf(
            try ecdh(circle.me.key, d.key), salt: circle.me.id + d.id, info: "shlorp2 pair")
        let channel = Channel(
            shared: try ecdh(key, theirs), pairSecret: secret,
            transcript: sha256(circle.me.id + pub + d.id + theirs), called: false)
        let s = Session(pipe, channel)
        s.weCalled = true
        try await run(s, d, known)
    }

    private func answerSession(_ pipe: Wire, _ id: Data, key theirs: Data) async throws {
        guard let d = devices.first(where: { $0.id == id }) else {
            return await pipe.say(last: Data([0]))
        }
        let key = P256.KeyAgreement.PrivateKey()
        let pub = key.publicKey.x963Representation
        let shared = try ecdh(key, theirs)
        let secret = hkdf(
            try ecdh(circle.me.key, d.key), salt: id + circle.me.id, info: "shlorp2 pair")
        pipe.write(pub)
        try await run(
            Session(
                pipe,
                Channel(
                    shared: shared, pairSecret: secret,
                    transcript: sha256(id + theirs + circle.me.id + pub), called: true)), d
        ) { if !weCall(d) { callers.removeValue(forKey: id)?.cancel() } }
    }

    private func run(_ s: Session, _ device: Device, _ known: () -> Void = {}) async throws {
        let id = device.id
        s.post(.hello, circle.hello(kind, name))
        let (k, body) = try await s.next()
        guard k == .hello,
            let at = devices.firstIndex(where: { $0.id == id && $0.key == device.key })
        else { throw WireError.badMessage }
        let hi = try Hello(body)
        guard hi.key == device.key else { throw WireError.badMessage }
        s.pipe.greeted = true
        known()
        s.pipe.limit = maxFrame
        var now = devices[at]
        (now.name, now.port) = (hi.name, hi.port)
        if !s.pipe.slow { now.host = s.pipe.host }
        if now != devices[at] {
            circle.devices[at] = now
            save(circle)
        }
        sessions.updateValue(s, forKey: id)?.pipe.close()
        let who = "\(hi.kind) \(id.prefix(2).hex)"
        log.notice("\(who, privacy: .public) came, Bluetooth: \(s.pipe.slow)")
        defer {
            if sessions[id] === s {
                log.notice("\(who, privacy: .public) left")
                sessions[id] = nil
                naps[id]?.cancel()  // a loop that stood by for this one
                tuneAir()
                changed()
            }
        }
        s.post(.roster, circle.roster)
        s.post(.ping, Data([2]))  // files are welcome
        s.post(.ping, Data([6]))  // also several at once
        s.post(.ping, Data([7]))  // and what is too big for that
        tuneAir()
        changed()
        flush(id)

        while true {
            let (kind, body) = try await s.next()
            guard sessions[id] === s else { return }
            // removed a moment ago: it only still hears so, and cannot bring somebody new
            guard devices.contains(where: { $0.id == id }) else { continue }
            switch kind {
            case .clip:
                var clip = try Clip(wire: body, from: hi.name, began: s.pipe.began)
                // computers send by themselves, people with a phone mean it
                clip.byPhone = hi.kind.isPhone
                clip.late = !clip.byPhone && clip.date < .now - 300
                s.post(.ack, clip.id)
                if !seen.contains(clip.id) {
                    seen = seen.suffix(200) + [clip.id]
                    if case .big = clip.body { offered[clip.id] = id }
                    arrived(clip)
                }
            case .ack:
                guard body == s.sending else { continue }
                s.sending = nil
                waiting[id]?.removeAll { $0.id == body }
                changed()
                flush(id)
            case .ping:
                s.dozes = body.first == 1 || s.dozes
                s.post(.pong)
                if body.first == 3 || body.first == 4 { s.isUsed = body.first == 3 }
                let could = (s.takesFiles, s.takesSeveral, s.takesBig)
                switch body.first {
                case 2: s.takesFiles = true
                case 6: (s.takesFiles, s.takesSeveral) = (true, true)
                case 7: s.takesBig = true
                default: break
                }
                if could != (s.takesFiles, s.takesSeveral, s.takesBig) {
                    changed()
                    flush(id)
                }
            case .pong where !s.hasSaid:
                s.hasSaid = true
                flush(id)
            case .roster: try heard(body)
            case .get: try asked(body, by: id, s)
            case .files, .end: try heardAbout(kind, body)
            default: break
            }
        }
    }

    public func isNear(_ device: Device) -> Bool { sessions[device.id] != nil }

    /// Waiting because a device is away, not because it is on its way right now.
    public func isWaiting(_ clip: Clip) -> Bool {
        waiting.contains { id, clips in
            clips.contains {
                let sent = $0
                return clip.isSame(as: sent)
                    && !(sessions[id].map { s in fits(sent, s) } ?? false)
            }
        }
    }

    /// To every device that gets our copies, or only to these. It stays in line until that device
    /// says it has it.
    public func send(_ clip: Clip, to chosen: [Device]? = nil) {
        guard clip.size > 0 else { return }  // nobody takes an empty one
        if case .big(let big) = clip.body {
            mine[clip.id] = big
        } else {
            mine[clip.id] = clip.source
        }
        for d in chosen ?? devices.filter({ !$0.muted })
        where waiting[d.id]?.contains(where: { $0.id == clip.id }) != true {
            waiting[d.id, default: []].append(clip)
            sessions[d.id] == nil ? wake(d.id) : flush(d.id)
        }
        keepAwake(for: .seconds(5))  // the next copy often comes soon
        changed()
    }

    /// Who still waits for which of these copies, to be saved. Never an offer.
    public func queued(of kept: [Clip]) -> [Data: [Data]] {
        waiting.mapValues { clips in
            clips.compactMap { c in
                if case .big = c.body { return nil }
                return c.source == nil ? kept.first { $0.isSame(as: c) }?.id : nil
            }
        }.filter { !$0.value.isEmpty }
    }
    /// After a restart. What is older than a day is not waited for any more.
    public func restore(_ queued: [Data: [Data]], from kept: [Clip]) {
        let fresh = kept.filter { $0.date > .now - 86400 }
        for d in devices {
            let ids = Set(queued[d.id] ?? []).subtracting(waiting[d.id, default: []].map(\.id))
            waiting[d.id, default: []] += fresh.filter { ids.contains($0.id) }
            flush(d.id)
        }
        changed()
    }

    /// Only what is still in the history can still leave.
    public func keepWaiting(_ kept: [Clip]) {
        for (id, clips) in waiting {
            waiting[id] = clips.filter { c in
                c.id == sessions[id]?.sending || kept.contains { $0.isSame(as: c) }
            }
        }
        mine = mine.filter { mine in
            kept.contains { $0.source == mine.value || $0.body == .big(mine.value) }
        }
        offered = offered.filter { offer in kept.contains { $0.id == offer.key } }
    }

    /// What is small goes first, so a text never waits behind photos. The newest of each first.
    private func flush(_ id: Data) {
        guard let s = sessions[id], s.sending == nil else { return }
        func rank(_ c: Clip) -> (Int, Date) {
            let isOffer = s.takesBig && c.source != nil
            return (isOffer || c.wireSize <= 256 << 10 ? 1 : 0, c.date)
        }
        guard
            let clip = waiting[id]?.filter({ fits($0, s) }).max(by: { rank($0) < rank($1) })
        else { return }
        s.sending = clip.id
        let wire = clip.wire(offered: s.takesBig)
        s.post(.clip, wire)
        let wait = Duration.seconds(5 + (s.pipe.slow ? wire.count / 5000 : 4 * (wire.count >> 20)))
        s.pipe.close(after: wait, quiet: .seconds(3)) { s.sending != clip.id }
    }

    private func fits(_ clip: Clip, _ s: Session) -> Bool {
        if clip.source != nil, !s.hasSaid || s.pipe.slow { return s.takesBig && !s.pipe.slow }
        if s.pipe.slow, clip.size > maxAir { return false }
        return switch clip.body {
        case .text, .image: true
        case .file: s.takesFiles
        case .files: s.takesSeveral
        case .big: s.takesBig && !s.pipe.slow
        }
    }

    /// The Wi-Fi of a phone naps between messages, and a copy then waits a tenth of a second for it.
    /// Small talk keeps it awake: only around a copy, and only while somebody looks at that phone.
    public func keepAwake(for time: Duration) {
        for s in sessions.values where s.isUsed && !s.pipe.slow {
            s.talksUntil = max(s.talksUntil, .now + time)
            if s.talks { continue }
            s.talks = true
            Task {
                while s.talksUntil > .now, s.isUsed, !s.pipe.closed {
                    if s.sending == nil { s.post(.ping, Data([5])) }
                    try? await Task.sleep(for: .milliseconds(100))
                }
                s.talks = false
            }
        }
    }

    /// Somebody uses this computer, and may be about to ask for a login code.
    public func wakePhones() { for s in sessions.values where s.dozes { s.post(.ping) } }

    /// Notice a device that left without saying so, and look again for the ones that are away.
    public func check() {
        for (id, s) in sessions { ping(s, id) }
        devices.forEach { wake($0.id) }
    }
    private func ping(_ s: Session, _ id: Data) {
        let asked = ContinuousClock.now
        s.post(.ping)
        // most likely dead: get the next one going while this one still has its three seconds
        Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(700))
            guard let self, self.sessions[id] === s, !s.pipe.closed, !s.pipe.slow,
                s.sending == nil, s.pipe.lastHeard <= asked
            else { return }
            self.redial(id, silent: asked)
        }
        s.pipe.close(after: .seconds(3)) { s.pipe.lastHeard > asked || s.sending != nil }
    }

    private func redial(_ id: Data, silent: ContinuousClock.Instant) {
        guard let d = devices.first(where: { $0.id == id }), calling[id] == nil else { return }
        guard weCall(d) || callers[id] != nil else { return ask(d) }
        // the loop is inside the old session: a new one takes its place
        callers[id]?.cancel()
        naps[id]?.cancel()
        startCalling(id, silent: silent)
    }

    /// Quitting: tell the others, or they think we are still there.
    public func stop() {
        network.cancel()
        changes += 1
        callers.values.forEach { $0.cancel() }
        browser?.cancel()
        browser = nil
        listener?.cancel()
        listener = nil
        air?.stop()
        sessions.values.forEach { $0.pipe.close() }
    }
}

extension Data { fileprivate func precedes(_ o: Data) -> Bool { lexicographicallyPrecedes(o) } }
extension Device {
    fileprivate var endpoint: NWEndpoint? {
        host.isEmpty || port == 0 ? nil : .hostPort(host: .init(host), port: .init(rawValue: port)!)
    }
}
