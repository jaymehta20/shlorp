import Foundation
import Network

/// What a Wire runs over: a connection on the network, or one over Bluetooth.
@MainActor package protocol Line: AnyObject {
    /// Where the other side is, as an address that works from other devices too, or nothing.
    var host: String { get }
    /// Too slow for photos.
    var slow: Bool { get }
    /// At most this many bytes, as soon as there are some.
    func receive(_ count: Int) async throws -> Data
    func send(_ data: Data)
    /// Returns once it has left.
    func send(last data: Data) async
    func end()
}

@MainActor private final class NetLine: Line {
    private let connection: NWConnection
    init(_ connection: NWConnection, lost: @escaping @MainActor () -> Void) {
        self.connection = connection
        // nobody there: macOS would wait for a better network, and we would miss the other side
        // saying it is back
        connection.stateUpdateHandler = { state in
            if case .waiting = state { MainActor.assumeIsolated { lost() } }
        }
        connection.start(queue: .main)
    }
    var slow: Bool { false }
    var host: String {
        guard
            case .hostPort(let h, _) = connection.currentPath?.remoteEndpoint ?? connection.endpoint
        else { return "" }
        let s = "\(h)".split(separator: "%").first.map(String.init) ?? ""
        return s.hasPrefix("::ffff:") ? String(s.dropFirst(7)) : s
    }
    func receive(_ count: Int) async throws -> Data {
        try await withCheckedThrowingContinuation { go in
            connection.receive(
                minimumIncompleteLength: min(count, 64 << 10), maximumLength: count
            ) { data, _, _, error in
                if let data, !data.isEmpty {
                    go.resume(returning: data)
                } else {
                    go.resume(throwing: error ?? WireError.closed)
                }
            }
        }
    }
    func send(_ data: Data) { connection.send(content: data, completion: .idempotent) }
    func send(last data: Data) async {
        await withCheckedContinuation { go in
            connection.send(
                content: data, contentContext: .finalMessage, isComplete: true,
                completion: .contentProcessed { _ in go.resume() })
        }
    }
    func end() { connection.cancel() }
}

/// Length-prefixed messages over one connection. Everything runs on the main queue: the work per
/// message is tiny (AES runs at gigabytes a second), and it rules out races.
@MainActor public final class Wire {
    private var line: Line!
    public var limit = maxHandshake
    public private(set) var lastHeard = ContinuousClock.now
    public private(set) var closed = false
    /// The other side has said HELLO, so it has the keys it says it has.
    var greeted = false
    /// When the message that was read last started to come in.
    private(set) var began = Date.now

    public init(_ connection: NWConnection) {
        line = NetLine(connection) { [weak self] in self?.close() }
    }
    package init(_ line: Line) { self.line = line }

    var host: String { line.host }
    var slow: Bool { line.slow }

    public static var tcp: NWParameters {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        tcp.connectionTimeout = 5
        let p = NWParameters(tls: nil, tcp: tcp)
        p.serviceClass = .responsiveData  // somebody waits for it: goes before other traffic
        p.allowLocalEndpointReuse = true  // the same port again right after a restart
        return p
    }

    /// For calling: the address of a device is passed on to the others, and only an IPv4 one works
    /// from everywhere at home.
    public static var calling: NWParameters {
        let p = tcp
        (p.defaultProtocolStack.internetProtocol as? NWProtocolIP.Options)?.version = .v4
        return p
    }

    public func read() async throws -> Data {
        let count = try await exactly(4).reduce(0) { $0 << 8 | Int($1) }
        began = .now
        guard count > 0, count <= limit else { throw WireError.badMessage }
        return try await exactly(count)
    }

    private func exactly(_ count: Int) async throws -> Data {
        var all = Data()
        while all.count < count {
            // in parts, so that a photo on a slow network counts as being heard
            all += try await line.receive(count - all.count)
            lastHeard = .now
        }
        return all
    }

    public func write(_ body: Data) { push(frame(body)) }
    package func push(_ part: Data) { line.send(part) }

    public func close() {
        guard !closed else { return }
        closed = true
        line.end()
    }

    /// For a last word before hanging up: returns once it has left.
    func say(last body: Data) async { await line.send(last: frame(body)) }

    /// `quiet`: not while something is still coming in, because an answer can be behind a photo.
    public func close(
        after wait: Duration, quiet: Duration = .zero, unless done: @escaping @MainActor () -> Bool
    ) {
        Task { [weak self] in
            try? await Task.sleep(for: wait)
            while !done(), let self, self.lastHeard.duration(to: .now) < quiet {
                try? await Task.sleep(for: quiet)
            }
            if !done() { self?.close() }
        }
    }
}
