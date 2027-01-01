import Foundation

/// One of the connections for the bytes of something big. Plain sockets, each with a thread of its
/// own: over Wi-Fi they are twice as fast as the connections of Network, measured to a phone.
final class Lane: Sendable {
    /// More than one, because a single one often does not fill a Wi-Fi.
    static let many = 4
    private let fd: Int32

    fileprivate init(_ fd: Int32) {
        self.fd = fd
        var on: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, 4)
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, 4)
        patience(15)
    }
    deinit { close(fd) }

    /// Calls, and says what for.
    init(_ host: String, _ port: UInt16, _ ticket: Data) throws {
        var hints = addrinfo()
        (hints.ai_flags, hints.ai_socktype) = (AI_NUMERICHOST | AI_NUMERICSERV, SOCK_STREAM)
        var found: UnsafeMutablePointer<addrinfo>?
        guard getaddrinfo(host, "\(port)", &hints, &found) == 0, let to = found?.pointee
        else { throw WireError.refused }
        defer { freeaddrinfo(found) }
        fd = socket(to.ai_family, SOCK_STREAM, 0)
        guard fd >= 0 else { throw WireError.refused }
        var on: Int32 = 1
        var seconds: Int32 = 4
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, 4)
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, 4)
        setsockopt(fd, IPPROTO_TCP, TCP_CONNECTIONTIMEOUT, &seconds, 4)
        patience(15)
        guard connect(fd, to.ai_addr, to.ai_addrlen) == 0 else { throw WireError.refused }
        try send(frame([0x14] + ticket))
    }

    private func patience(_ seconds: Int) {
        var time = timeval(tv_sec: seconds, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &time, socklen_t(MemoryLayout<timeval>.size))
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &time, socklen_t(MemoryLayout<timeval>.size))
    }

    /// Ends whatever it is doing, from any thread.
    func stop() { shutdown(fd, SHUT_RDWR) }

    func receive(_ count: Int) throws -> Data {
        var all = Data(count: count)
        try all.withUnsafeMutableBytes { to in
            var done = 0
            while done < count {
                let n = recv(fd, to.baseAddress! + done, count - done, 0)
                if n < 0, errno == EINTR { continue }
                guard n > 0 else { throw WireError.closed }
                done += n
            }
        }
        return all
    }
    func send(_ data: Data) throws {
        try data.withUnsafeBytes { from in
            var done = 0
            while done < data.count {
                let n = Darwin.send(fd, from.baseAddress! + done, data.count - done, 0)
                if n < 0, errno == EINTR { continue }
                guard n > 0 else { throw WireError.closed }
                done += n
            }
        }
    }

    /// Everything that is still missing, until there is nothing more or the line breaks.
    func fill(_ sink: Sink, _ seal: Seal) throws {
        while !sink.isFull {
            try autoreleasepool {
                let piece = Int(try receive(4).reduce(UInt32(0)) { $0 << 8 | UInt32($1) })
                guard piece < sink.tree.pieces else { throw WireError.badMessage }
                let sealed = try receive(sink.tree.length(piece) + 16)
                try sink.write(piece, try seal.open(piece, sealed))
            }
        }
    }
    /// The other side hangs up when it has all of it: hanging up first could lose the end.
    func empty(_ source: Source, _ seal: Seal) throws {
        while let piece = source.take() {
            try autoreleasepool {
                try send(try seal.close(piece, source.read(piece)))
                source.left(piece)
            }
        }
        patience(60)
        _ = try? receive(1)
    }
}

/// Where the lanes of the others arrive. Only open while something is on its way.
@MainActor final class Door {
    let port: UInt16
    private let source: DispatchSourceRead

    init(_ came: @escaping @MainActor (Lane, Data) -> Void) throws {
        let fd = socket(AF_INET6, SOCK_STREAM, 0)
        var off: Int32 = 0
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, 4)  // IPv4 too
        var at = sockaddr_in6()
        at.sin6_family = sa_family_t(AF_INET6)
        var size = socklen_t(MemoryLayout<sockaddr_in6>.size)
        let isOpen = withUnsafeMutablePointer(to: &at) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                bind(fd, $0, size) == 0 && listen(fd, 16) == 0 && getsockname(fd, $0, &size) == 0
            }
        }
        guard isOpen, fcntl(fd, F_SETFL, O_NONBLOCK) == 0 else {
            close(fd)
            throw WireError.refused
        }
        port = UInt16(bigEndian: at.sin6_port)
        source = Self.wait(fd, came)
    }
    deinit { source.cancel() }

    nonisolated private static func wait(
        _ fd: Int32, _ came: @escaping @MainActor (Lane, Data) -> Void
    ) -> DispatchSourceRead {
        let source = DispatchSource.makeReadSource(fileDescriptor: fd, queue: .global())
        // strangers that say nothing do not get more threads than this, and not for long
        let room = DispatchSemaphore(value: 32)
        source.setEventHandler {
            let next = accept(fd, nil, nil)
            guard next >= 0 else { return }
            _ = fcntl(next, F_SETFL, 0)
            let lane = Lane(next)
            guard room.wait(timeout: .now()) == .success else { return }
            Thread.detachNewThread {
                let hi = try? lane.receive(21)
                room.signal()
                guard let hi, hi.prefix(5) == frame(Data(count: 17)).prefix(4) + [0x14] else {
                    return
                }
                Task { @MainActor in came(lane, Data(hi.dropFirst(5))) }
            }
        }
        source.setCancelHandler { close(fd) }
        source.resume()
        return source
    }
}
