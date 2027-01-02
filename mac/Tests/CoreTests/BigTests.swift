import XCTest

@testable import Core

@MainActor final class BigTests: XCTestCase {
    @MainActor final class Node {
        let link: Link
        var clips: [Clip] = [], ended: [Ended] = []
        init(_ name: String, _ kind: DeviceKind = .mac) {
            link = Link(Circle(), name: name, kind: kind, service: nil)
            link.arrived = { [unowned self] in clips.append($0) }
            link.ended = { [unowned self] in ended.append($1) }
            link.start()
        }
        var got: [URL]? { if case .here(let urls)? = ended.last { urls } else { nil } }
    }
    var a: Node!, b: Node!, folder: URL!
    var there: URL { folder.appending(path: "there") }

    override func setUp() async throws {
        folder = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        try FileManager.default.createDirectory(at: there, withIntermediateDirectories: true)
        (a, b) = (Node("A"), Node("B"))
        try await until("listening") { self.a.link.port != 0 && self.b.link.port != 0 }
        meet()
        a.link.startPairing()
        b.link.startPairing()
        a.link.pair(with: a.link.found[0])
        try await until("code") {
            if case .code = self.a.link.pairing, case .code = self.b.link.pairing {
                true
            } else {
                false
            }
        }
        a.link.confirm()
        b.link.confirm()
        try await until("together") { self.near }
    }
    var near: Bool {
        a.link.devices.first.map(a.link.isNear) == true
            && b.link.devices.first.map(b.link.isNear) == true
    }
    func meet() {
        for (x, y) in [(a!, b!), (b!, a!)] {
            let id = y.link.circle.me.id
            x.link.see([
                id: Found(
                    id: id, name: "x", kind: .mac,
                    endpoint: .hostPort(
                        host: "127.0.0.1", port: .init(rawValue: y.link.port)!))
            ])
        }
    }
    override func tearDown() async throws {
        a.link.stop()
        b.link.stop()
        try? FileManager.default.removeItem(at: folder)
    }
    func until(_ what: String, _ seconds: Double = 10, _ done: @escaping @MainActor () -> Bool)
        async throws
    {
        struct TooLate: Error { let what: String }
        let end = Date.now + seconds
        while !done() {
            if .now > end { throw TooLate(what: what) }
            try? await Task.sleep(for: .milliseconds(2))
        }
    }
    func file(_ name: String, _ size: Int) throws -> URL {
        let url = folder.appending(path: name)
        try FileManager.default.createDirectory(
            at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let part = randomBytes(max(1, min(size, 1 << 20)))
        FileManager.default.createFile(atPath: url.path, contents: nil)
        let f = try FileHandle(forWritingTo: url)
        var left = size
        while left > 0 {
            try f.write(contentsOf: part.prefix(left))
            left -= part.count
        }
        try f.close()
        return url
    }
    /// From `x` to the other one, until its offer is there.
    func offer(_ urls: [URL], from x: Node) async throws -> Clip {
        let y: Node = x === a ? b : a
        let clip = Clip(.big(try XCTUnwrap(Big(urls))))
        x.link.send(clip)
        try await until("offer") { y.clips.last?.id == clip.id }
        return try XCTUnwrap(y.clips.last)
    }
    var leftovers: [String] {
        ((try? FileManager.default.contentsOfDirectory(atPath: there.path)) ?? [])
            .filter { $0.hasPrefix(Sink.prefix) }
    }

    func testBothWays() async throws {
        let film = try file("Film 1.mov", 300 << 20 | 12345)
        for (x, y) in [(a!, b!), (b!, a!)] {
            let clip = try await offer([film], from: x)
            XCTAssertEqual(clip.title, "Film 1.mov")
            y.link.get(clip, into: there)
            try await until("all of it") { y.got != nil && x.ended.last == .sent }
            let got = try XCTUnwrap(y.got?.first)
            XCTAssertTrue(FileManager.default.contentsEqual(atPath: film.path, andPath: got.path))
            let when = { (u: URL) in
                try u.resourceValues(forKeys: [.contentModificationDateKey])
                    .contentModificationDate!.timeIntervalSince1970
            }
            XCTAssertEqual(try when(film), try when(got), accuracy: 0.002)
        }
        XCTAssertEqual(
            try FileManager.default.contentsOfDirectory(atPath: there.path).sorted(),
            ["Film 1 2.mov", "Film 1.mov"])
        XCTAssertFalse(a.link.isCarrying || b.link.isCarrying)
    }

    /// Text moves by itself. Files move when somebody says so.
    func testSmallFiles() async throws {
        let photo = try file("IMG 1.jpg", 200_000)
        let data = try Data(contentsOf: photo)
        var clip = Clip(.image(data))
        clip.source = Big(name: "IMG 1.jpg", size: data.count, urls: [photo])
        var (mine, theirs) = (History(), History())
        mine.add(clip)
        a.link.send(clip)
        a.link.keepWaiting(mine.clips)
        try await until("its name") { self.b.clips.count == 1 }
        XCTAssertEqual(b.clips[0].body, .big(Big(name: "IMG 1.jpg", size: data.count)))
        XCTAssertFalse(b.clips[0].isMeant)
        theirs.add(b.clips[0])

        b.link.get(b.clips[0], into: there)
        try await until("it") { self.b.got != nil }
        XCTAssertEqual(try Data(contentsOf: try XCTUnwrap(b.got?.first)), data)

        // Send, while nobody is there: the picture goes as the file it was
        let again = clip.again
        a.link.send(again)
        a.link.keepWaiting(mine.clips)
        try await until("the file") { self.b.clips.count == 2 }
        XCTAssertEqual(b.clips[1].body, .file("IMG 1.jpg", data))
        theirs.add(b.clips[1])
        XCTAssertEqual(theirs.clips.map(\.id), [again.id], "instead of its name")
        theirs.add(try Clip(wire: clip.wire(offered: true), from: "C"))
        XCTAssertEqual(theirs.clips.count, 2, "another device, another file")
    }
    func testSentBig() async throws {
        let trip = folder.appending(path: "Trip")
        _ = try file("Trip/a", 10)
        let clip = Clip(.big(try XCTUnwrap(Big([trip]))))
        a.link.send(clip)
        a.link.send(clip.again)
        try await until("both") { self.b.clips.count == 2 }
        XCTAssertEqual(Set(b.clips.map(\.isMeant)), [false, true])  // either may be first
        XCTAssertEqual(b.clips[0].body, b.clips[1].body)
    }

    func testFolder() async throws {
        var want: [String: Int] = [:]
        for i in 0..<3000 {
            let name = "Trip/Day \(i % 7)/Photo \(i).jpg"
            want[name] = [0, 1, 900, 70_000][i % 4]
            _ = try file(name, want[name]!)
        }
        want["Trip/Long.mov"] = 3 << 20
        _ = try file("Trip/Long.mov", 3 << 20)
        let trip = folder.appending(path: "Trip")
        try FileManager.default.createDirectory(
            at: trip.appending(path: "Empty"), withIntermediateDirectories: true)
        try FileManager.default.createSymbolicLink(
            atPath: trip.appending(path: "Out").path, withDestinationPath: "/etc/hosts")
        let clip = try await offer([trip], from: a)
        guard case .big(let big) = clip.body else { return XCTFail() }
        XCTAssertTrue(big.isFolder)
        XCTAssertEqual(big.size, want.values.reduce(0, +))
        b.link.get(clip, into: there)
        try await until("the folder") { self.b.got != nil }
        for (name, size) in want {
            let (one, two) = (folder.appending(path: name), there.appending(path: name))
            XCTAssertEqual(try Data(contentsOf: one), try Data(contentsOf: two), name)
            XCTAssertEqual(try Data(contentsOf: two).count, size)
        }
        XCTAssertTrue(FileManager.default.fileExists(atPath: there.path + "/Trip/Empty"))
        XCTAssertFalse(FileManager.default.fileExists(atPath: there.path + "/Trip/Out"))
        XCTAssertEqual(leftovers, [])
    }

    func testGoesOnAfterALostLine() async throws {
        let film = try file("Film.mov", 600 << 20)
        let clip = try await offer([film], from: a)
        b.link.get(clip, into: there)
        try await until("a part") { (self.b.link.getting[clip.id]?.sink?.received ?? 0) > 50 << 20 }
        let sink = try XCTUnwrap(b.link.getting[clip.id]?.sink)
        // everything breaks at once, as when the Wi-Fi goes
        for g in a.link.giving.values { g.lanes.forEach { $0.stop() } }
        for s in a.link.sessions.values { s.pipe.close() }
        let had = sink.received
        XCTAssertLessThan(had, 600 << 20)
        try await until("all of it") { self.b.got != nil }
        XCTAssertTrue(sink.isFull, "it went on in the same one")
        XCTAssertTrue(
            FileManager.default.contentsEqual(atPath: film.path, andPath: b.got![0].path))
        XCTAssertEqual(leftovers, [])
    }

    func testStopFromEitherSide() async throws {
        let film = try file("Film.mov", 900 << 20)
        for stopper in [a!, b!] {
            let clip = try await offer([film], from: a)
            (a.ended, b.ended) = ([], [])
            b.link.get(clip, into: there)
            try await until("a part") {
                (self.b.link.getting[clip.id]?.sink?.received ?? 0) > 1 << 20
            }
            stopper.link.stop(clip.id)
            try await until("stopped") { self.a.ended == [.stopped] && self.b.ended == [.stopped] }
            try await until("nothing left") { self.leftovers.isEmpty }
        }
        XCTAssertFalse(a.link.isCarrying || b.link.isCarrying)
    }

    /// Who is not one of yours any more gets nothing from then on, and sends nothing.
    func testRemovedMeanwhile() async throws {
        let film = try file("Film.mov", 2 << 30)
        let clip = try await offer([film], from: a)
        b.link.get(clip, into: there)
        try await until("a part") { (self.b.link.getting[clip.id]?.sink?.received ?? 0) > 1 << 20 }
        a.link.forget(a.link.devices[0])
        try await until("both end it") { self.a.ended == [.stopped] && self.b.ended == [.gone] }
        XCTAssertFalse(a.link.isCarrying || b.link.isCarrying || b.link.canGet(clip.id))
        try await until("nothing left") { self.leftovers.isEmpty }
    }

    /// The session ends between the question and the answer, and is back at once.
    func testAskedInALostSession() async throws {
        let film = try file("Film.mov", 70 << 20)
        let clip = try await offer([film], from: a)
        b.link.sessions.values.first?.pipe.close()
        b.link.get(clip, into: there)
        try await until("all of it") { self.b.got != nil }
    }

    func testGoneOrChanged() async throws {
        let film = try file("Film.mov", 70 << 20)
        let clip = try await offer([film], from: a)
        try FileManager.default.removeItem(at: film)
        b.link.get(clip, into: there)
        try await until("gone") { self.b.ended.last == .gone }

        let other = try file("Other.mov", 400 << 20)
        let second = try await offer([other], from: a)
        b.link.get(second, into: there)
        try await until("a part") {
            (self.b.link.getting[second.id]?.sink?.received ?? 0) > 1 << 20
        }
        let writer = try FileHandle(forWritingTo: other)  // saved again meanwhile
        try writer.truncate(atOffset: 200 << 20)
        try writer.close()
        try await until("the new one") { self.b.got != nil }
        XCTAssertTrue(
            FileManager.default.contentsEqual(atPath: other.path, andPath: b.got![0].path))
        XCTAssertEqual(leftovers, [])
    }

    func testNamesFromOutside() throws {
        func tree(_ paths: [String]) throws -> [String] {
            let wire = paths.reduce(Data()) {
                $0 + UInt16($1.utf8.count).bytes + Data($1.utf8) + UInt64(0).bytes + Data(count: 8)
            }
            return try Tree(wire: wire).entries.map(\.path)
        }
        XCTAssertEqual(
            try tree(["../../etc/passwd", "/a.txt", "A.txt", "b/c", "B/C", "b", "x//y", "d/", "D/"]
            ),
            ["File/File/etc/passwd", "a.txt", "A 2.txt", "b/c", "b/C 2", "b 2", "x/y", "d/", "d/"]
        )
        XCTAssertEqual(
            try tree([".env", ".ENV", "v1.5 a", "V1.5 a", "b.c", "B.c"]),
            [".env", ".ENV 2", "v1.5 a", "V1.5 a 2", "b.c", "B 2.c"])
        for bad in [[], [""], ["/"]] { XCTAssertThrowsError(try tree(bad)) }
        // longer than there is, and a folder with bytes
        XCTAssertThrowsError(try Tree(wire: Data([0, 9, 65])))
        XCTAssertThrowsError(
            try Tree(wire: Data([0, 2]) + Data("a/".utf8) + UInt64(5).bytes + Data(count: 8)))
        XCTAssertThrowsError(
            try Tree(wire: Data([0, 1, 65]) + UInt64.max.bytes + Data(count: 8)))
        XCTAssertThrowsError(try Big(bytes: Data(count: 12)))
    }

    /// `SPEED=1 swift test -c release -Xswiftc -enable-testing --filter testSpeed`
    func testSpeed() async throws {
        try XCTSkipUnless(ProcessInfo.processInfo.environment["SPEED"] != nil)
        func time(_ what: String, _ urls: [URL]) async throws {
            let clip = try await offer(urls, from: a)
            b.ended = []
            let begin = ContinuousClock.now
            b.link.get(clip, into: there)
            try await until("there", 120) { self.b.got != nil }
            let s = begin.duration(to: .now) / .seconds(1)
            guard case .big(let big) = clip.body else { return }
            var use = rusage()
            getrusage(RUSAGE_SELF, &use)
            print(
                "\(what): \(Int(Double(big.size) / s / 1e6)) MB/s, \(String(format: "%.2f", s)) s,"
                    + " most memory \(use.ru_maxrss >> 20) MB")
        }
        try await time("4 GB in one file", [try file("Film.mov", 4 << 30)])
        for i in 0..<10_000 { _ = try file("Many/\(i % 100)/\(i).jpg", 20_000) }
        try await time("10,000 files of 20 KB", [folder.appending(path: "Many")])
    }
}
