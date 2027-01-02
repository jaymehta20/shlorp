import CoreImage
import CryptoKit
import Network
import PhoneSide
import XCTest

@testable import Core

@MainActor final class CoreTests: XCTestCase {
    var link: Link!, clips: [Clip] = []
    var here: NWEndpoint { .hostPort(host: "127.0.0.1", port: .init(rawValue: link.port)!) }

    func start() async {
        link = Link(Circle(), name: "Test Mac", service: nil)
        link.arrived = { [unowned self] in clips.append($0) }
        link.start()
        await until("listening") { self.link.port != 0 }
    }
    func until(_ what: String, _ seconds: Double = 8, _ done: @escaping @MainActor () -> Bool) async
    {
        let end = Date.now + seconds
        while !done() {
            if .now > end { return XCTFail("timed out: \(what)") }
            try? await Task.sleep(for: .milliseconds(5))
        }
    }
    func paired(_ name: String = "Pixel 7") async throws -> Phone {
        let p = Phone(name)
        link.startPairing()
        let (code, finish) = try await p.pair(here)
        await until("code") { self.link.pairing == .code(code, agreed: false) }
        link.confirm()
        try await finish()
        await until("saved") {
            self.link.pairing == .off && self.link.devices.contains { $0.id == p.id }
        }
        return p
    }
    func online(_ p: Phone) async throws {
        try await p.connect(here)
        Task { await p.listen() }
        await until("online") {
            self.link.devices.contains { $0.id == p.id && self.link.isNear($0) }
        }
    }

    func testPairSendBothWays() async throws {
        await start()
        let p = try await paired()
        XCTAssertEqual(p.computer, "Test Mac")
        try await online(p)
        link.send(Clip(.text("hé 👋")))
        await until("to phone") { p.got.first?.2 == Data("hé 👋".utf8) }
        let photo = randomBytes(20 << 20)
        try p.send(2, photo)
        await until("20 MB photo to the computer") { self.clips.first?.body == .image(photo) }
        link.send(Clip(.image(photo)))
        await until("20 MB photo to the phone") { p.got.last?.2 == photo }
        XCTAssertEqual(clips.first?.from, "Pixel 7")
    }

    /// Streams instead of a network, as Bluetooth gives them: text goes, a photo waits for Wi-Fi.
    func testOverTheAir() async throws {
        await start()
        let p = try await paired()
        let host = link.devices[0].host
        func ends() -> (AirLine, AirLine) {
            var a: (InputStream?, OutputStream?)
            var b: (InputStream?, OutputStream?)
            Stream.getBoundStreams(withBufferSize: 200, inputStream: &a.0, outputStream: &b.1)
            Stream.getBoundStreams(withBufferSize: 200, inputStream: &b.0, outputStream: &a.1)
            return (AirLine(a.0!, a.1!), AirLine(b.0!, b.1!))
        }
        let (here, there) = ends()
        link.accept(Wire(here))
        try await p.connect(over: Wire(there))
        Task { await p.listen() }
        await until("near") { self.link.isNear(self.link.devices[0]) }
        XCTAssertEqual(link.devices[0].host, host, "still knows where it is on the Wi-Fi")
        let photo = Clip(.image(randomBytes(100_000)))
        let long = String(repeating: "é", count: maxAir / 2)
        link.send(photo)
        link.send(Clip(.text(long)))
        await until("text overtakes the photo") { p.got.map(\.2) == [Data(long.utf8)] }
        XCTAssertTrue(link.isWaiting(photo))
        try p.send(1, Data("back".utf8))
        await until("the other way") { self.clips.first?.title == "back" }

        let air = p.pipe
        try await p.connect(self.here)
        Task { await p.listen() }
        await until("the photo, now on Wi-Fi") { p.got.count == 2 }
        await until("the air is free again") { air!.closed || !self.link.isWaiting(photo) }
        XCTAssertTrue(link.isNear(link.devices[0]))

        // nobody can pair that way
        let (inside, stranger) = ends()
        link.startPairing()
        link.accept(Wire(inside))
        let s = Wire(stranger)
        s.write([0x11] + randomBytes(16))
        let answer = try? await s.read()
        XCTAssertNil(answer)
    }

    func testNamesAreTidy() {
        XCTAssertEqual("a\u{7F}b\u{85}c\u{2028}d\u{202E}e\u{2066}f".tidy, "abcdef")
        let face = "\u{1F600}"
        XCTAssertEqual(String(repeating: face, count: 50).tidy, String(repeating: face, count: 30))
        XCTAssertEqual(
            ("ab" + String(repeating: face, count: 30)).tidy,
            "ab" + String(repeating: face, count: 29))
    }

    func testNameInTheAir() {
        let id = Data(0..<16)
        XCTAssertEqual(
            airName(id, day: 20817, door: 0x80).hex, "73686c6f72703261fa34196d34bd0080")
        XCTAssertNotEqual(airName(id, day: 20818, door: 0x80), airName(id, day: 20817, door: 0x80))
    }

    func testWaitsWhileAwayAndKeepsOrder() async throws {
        await start()
        let p = try await paired()
        let list = (1...5).map { Clip(.text("\($0)")) }
        list.forEach { link.send($0) }
        XCTAssertTrue(link.isWaiting(list[0]))
        try await online(p)
        await until("all five") { p.got.count == 5 }
        XCTAssertEqual(
            p.got.map { String(decoding: $0.2, as: UTF8.self) }, ["5", "4", "3", "2", "1"])
        await until("none waiting") { !self.link.isWaiting(list[4]) }
    }

    func testLostAnswerSendsAgainAndNeverTwice() async throws {
        await start()
        let p = try await paired()
        p.answers = false
        try await online(p)
        link.send(Clip(.text("once")))
        await until("first try") { p.got.count == 1 }
        await until("gives up on silence", 9) { !self.link.isNear(self.link.devices[0]) }
        p.answers = true
        try await online(p)
        await until("second try") { p.got.count == 2 }
        XCTAssertEqual(p.got[0].0, p.got[1].0)
        let id = randomBytes(16)
        try p.send(1, Data("twice".utf8), id: id)
        try p.send(1, Data("twice".utf8), id: id)
        await until("both answered") { p.acked.filter { $0 == id }.count == 2 }
        XCTAssertEqual(clips.count, 1)
    }

    /// A photo takes longer than an answer may take, and the answer is behind it.
    func testSlowPhotoAndACopyTheOtherWay() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        p.answers = false
        link.send(Clip(.image(Data())))  // nobody takes this, so it must not hold up the rest
        link.send(Clip(.text("meanwhile")))
        await until("on its way") { p.got.count == 1 }
        link.check()
        let photo = randomBytes(4 << 20)
        try await p.sendSlowly(photo, over: .seconds(9))
        try p.post(.ack, p.got[0].0)
        await until("the photo") { self.clips.first?.body == .image(photo) }
        XCTAssertTrue(link.isNear(link.devices[0]))
    }

    func testTwoPhones() async throws {
        await start()
        let a = try await paired("A")
        let b = try await paired("B")
        try await online(a)
        try await online(b)
        link.send(Clip(.text("all")))
        await until("both") { a.got.count == 1 && b.got.count == 1 }
        link.forget(link.devices[0])
        XCTAssertEqual(link.devices.map(\.name), ["B"])
        await until("the line is cut") { !a.listening }
        do {
            try await a.connect(here)
            XCTFail("a forgotten phone got in")
        } catch { XCTAssertEqual(error as? WireError, .refused) }
    }

    func testStrangersStayOut() async throws {
        await start()
        do {
            _ = try await Phone("x").pair(here)
            XCTFail("paired with the screen closed")
        } catch { XCTAssertEqual(error as? WireError, .refused) }
        let p = try await paired()
        try await online(p)
        // knows the id but not the secret: must not get in, and must not push the real phone out
        let real = p.them!
        let device = link.devices[0]
        let thief = NWConnection(to: here, using: Wire.tcp)
        let pipe = Wire(thief)
        pipe.write(Data([0x12]) + device.id + randomBytes(65))
        do {
            _ = try await pipe.read()
            XCTFail("bad key accepted")
        } catch {}
        XCTAssertTrue(link.isNear(device))
        p.them = (real.id, P256.KeyAgreement.PrivateKey().publicKey.x963Representation)
        do {
            try await p.connect(here)
            XCTFail("wrong secret accepted")
        } catch {}
        p.them = real
        // a stranger cannot make us read a huge message
        let big = Wire(NWConnection(to: here, using: Wire.tcp))
        big.write(Data(count: 4096))
        do {
            _ = try await big.read()
            XCTFail("answered")
        } catch {}
    }

    /// Whoever sees the number and hangs up may be guessing. And nobody can keep the place taken.
    func testNobodyCanTryNumbers() async throws {
        await start()
        link.startPairing()
        for i in 1...6 {
            let thief = Wire(NWConnection(to: here, using: Wire.tcp))
            thief.write([0x11] + randomBytes(16))
            let commit = try await thief.read()
            XCTAssertEqual(commit.count, i < 6 ? 32 : 1, "try \(i)")
            if i == 6 { break }
            let key = P256.KeyAgreement.PrivateKey().publicKey
            thief.write(key.x963Representation + randomBytes(16))
            _ = try await thief.read()
            if i > 1 {
                thief.close()
                try await Task.sleep(for: .milliseconds(100))
            } else {  // the first one just stays there
                _ = try await thief.read()  // our HELLO, and then we hang up
                let more = try? await thief.read()
                XCTAssertNil(more)
            }
        }
        XCTAssertEqual(link.pairing, .looking)
    }

    /// It still has its connection for a moment, to hear that it was removed.
    func testRemovedCannotBringSomebody() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        link.forget(link.devices[0])
        let key = P256.KeyAgreement.PrivateKey().publicKey.x963Representation
        try p.post(.roster, [1] + randomBytes(16) + [3] + key + Data([0, 0, 0, 1, 65]))
        try await Task.sleep(for: .milliseconds(400))
        XCTAssertEqual(link.devices, [])
    }

    func testRosterStaysSmall() throws {
        var circle = Circle()
        let known = Device(
            id: randomBytes(16), key: Data(count: 65), kind: .phone, name: "", host: "", port: 0)
        circle.devices = [known]
        let many = (0..<3000).reduce(into: Data()) { all, _ in all += [0] + randomBytes(16) }
        _ = try circle.merge(many + [0] + known.id)
        XCTAssertEqual(circle.devices, [], "one of ours can always be removed")
        XCTAssertLessThan(circle.roster.count, maxRoster / 2)
        XCTAssertThrowsError(try circle.merge(many + many))
    }

    func testIdleStrangersKeepNobodyOut() async throws {
        await start()
        let p = try await paired()
        try await Task.sleep(for: .milliseconds(300))  // the one that paired has left
        let idle = (0..<40).map { _ in Wire(NWConnection(to: here, using: Wire.tcp)) }
        try await Task.sleep(for: .milliseconds(200))
        try await online(p)
        idle.forEach { $0.close() }
    }

    /// The phone lost the network and is back, and this side still believes in the old connection.
    func testBackWhileTheOldLineLooksAlive() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        p.answers = false
        Wire(NWConnection(to: here, using: Wire.tcp)).write([0x13] + p.id)
        await until("the old one is gone", 5) { !self.link.isNear(self.link.devices[0]) }
    }

    func testNoticesASilentPhone() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        link.check()
        try await Task.sleep(for: .seconds(3.4))
        XCTAssertTrue(link.isNear(link.devices[0]), "a phone that answers stays")
        p.answers = false
        link.check()
        await until("gone") { !self.link.isNear(self.link.devices[0]) }
    }

    /// Only a phone that waits for login codes is kept awake: it costs a little.
    func testWakesPhonesThatAsk() async throws {
        await start()
        let a = try await paired("A")
        let b = try await paired("B")
        try await online(a)
        try await online(b)
        try a.post(.ping, Data([1]))
        try a.send(1, Data("then".utf8))
        await until("heard") { !self.clips.isEmpty }
        link.wakePhones()
        link.send(Clip(.text("both")))
        await until("both") { a.got.count == 1 && b.got.count == 1 }
        XCTAssertEqual([a.pings, b.pings], [1, 0])
    }

    /// The Wi-Fi of a phone is kept awake around a copy, but not when nobody looks at it.
    func testKeepsPhonesAwake() async throws {
        await start()
        let a = try await paired("A")
        let b = try await paired("B")
        try await online(a)
        try await online(b)
        try a.post(.ping, Data([3]))
        try a.send(1, Data("then".utf8))
        await until("heard") { !self.clips.isEmpty }
        link.keepAwake(for: .milliseconds(500))
        try await Task.sleep(for: .seconds(1))
        XCTAssertTrue((3...6).contains(a.smallTalk), "\(a.smallTalk)")
        XCTAssertEqual(b.smallTalk, 0)
        try a.post(.ping, Data([4]))
        try a.send(1, Data("screen off".utf8))
        await until("heard again") { self.clips.count == 2 }
        let before = a.smallTalk
        link.send(Clip(.text("later")))
        await until("it came") { a.got.count == 1 }
        try await Task.sleep(for: .milliseconds(300))
        XCTAssertEqual(a.smallTalk, before)
    }

    /// An older version hangs up on a file, so it only goes to a device that said it takes them.
    func testFiles() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        let pdf = randomBytes(3 << 20)
        link.send(Clip(.file("Tax 2026.pdf", pdf)))
        link.send(Clip(.text("goes past it")))
        await until("text") { p.got.count == 1 }
        XCTAssertTrue(link.isWaiting(Clip(.file("Tax 2026.pdf", pdf))))
        try p.post(.ping, Data([2]))
        await until("the file") { p.got.count == 2 }
        XCTAssertEqual(p.got[1].1, 3)
        XCTAssertEqual(p.got[1].2, Data([12]) + Data("Tax 2026.pdf".utf8) + pdf)
        try p.send(3, Data([8]) + Data("../a.zip".utf8) + pdf)
        await until("and back") { self.clips.first?.body == .file(".._a.zip", pdf) }
        XCTAssertEqual(clips[0].look, .file)
        for bad in [Data([0]), Data([4]) + Data("a.b".utf8), Data([3]) + Data("a.b".utf8)] {
            XCTAssertThrowsError(
                try Clip(wire: randomBytes(16) + Data(count: 4) + [3] + bad, from: "x"))
        }
    }

    /// Who cannot ask for a file gets it as before: older versions, and Android 10.
    func testFilesWithoutGet() async throws {
        await start()
        let p = try await paired()
        var clip = Clip(.file("a.txt", Data("words".utf8)))
        clip.source = Big(name: "a.txt", size: 5, urls: [URL(filePath: "/a.txt")])
        link.send(clip)
        p.answers = false
        try await online(p)
        try p.post(.ping, Data([2]))
        try await Task.sleep(for: .milliseconds(200))
        XCTAssertEqual(p.got.count, 0, "it may still say that it can")
        try p.post(.pong)
        await until("the file") { p.got.count == 1 }
        XCTAssertEqual(p.got[0].1, 3)
    }

    /// The same names as in WireTest.kt and win/test/peer.cpp.
    /// Versions from before this only take one at a time.
    func testSeveralFiles() async throws {
        await start()
        let p = try await paired()
        try await online(p)
        let all = [
            Clip.File(name: "a.txt", data: Data("one".utf8)),
            Clip.File(name: "A.txt", data: Data()),
            Clip.File(name: "../b", data: randomBytes(1 << 20)),
        ]
        let clip = Clip(.files(all))
        XCTAssertEqual(clip.title, "3 files: a.txt, A 2.txt, .._b")
        XCTAssertEqual(clip.look, .file)
        try p.post(.ping, Data([2]))
        link.send(clip)
        link.send(Clip(.text("goes past it")))
        await until("the text") { p.got.count == 1 }
        XCTAssertTrue(link.isWaiting(clip))
        try p.post(.ping, Data([6]))
        await until("the files") { p.got.count == 2 }
        XCTAssertEqual(p.got[1].1, 4)
        XCTAssertEqual(p.got[1].2, clip.files.packed)
        try p.send(4, p.got[1].2)
        await until("and back") { self.clips.first?.body == clip.body }
    }
    func testDamagedFiles() {
        let one = Data([1, 97, 0, 0, 0, 1, 7])
        XCTAssertNoThrow(try [Clip.File](packed: one + one))
        let empty = Data([1, 97, 0, 0, 0, 0])
        let bad = [
            Data(), one, one + one.dropLast(), one + [0, 0, 0, 0, 1, 7], empty + empty,
            one + [1, 97, 255, 255, 255, 255, 7], one + [9, 97], one + [1, 0xff, 0, 0, 0, 1, 7],
            Data(repeatElement(one, count: maxFiles + 1).joined()),
        ]
        for packed in bad { XCTAssertThrowsError(try [Clip.File](packed: packed)) }
    }

    /// The history after a restart, and nothing that anybody else could read.
    func testShelf() async throws {
        let folder = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: folder) }
        let me = Identity()
        let files = [
            Clip.File(name: "a", data: Data([1])), Clip.File(name: "b", data: Data()),
        ]
        let when = Date(timeIntervalSince1970: 1_800_000_000)
        let clips = [
            Clip(.text("hé 👋"), from: "Pixel 7", date: when),
            Clip(.image(randomBytes(300 << 10)), date: when - 1),
            Clip(.file("x.pdf", Data("words".utf8)), date: when - 2),
            Clip(.files(files), date: when - 3),
        ]
        func onDisk() throws -> [URL] {
            try FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)
        }
        let shelf = Shelf(folder, me)
        let nothing = await shelf.load()
        XCTAssertEqual(nothing, [])
        shelf.keep(clips, me)
        shelf.finish()
        for file in try onDisk() {
            XCTAssertNil(try Data(contentsOf: file).range(of: Data("words".utf8)))
        }

        let again = Shelf(folder, me)
        let back = await again.load()
        XCTAssertEqual(back, clips)
        again.keep([clips[0], clips[3]], me)
        again.finish()
        XCTAssertEqual(try onDisk().count, 2)

        // who still waits for which, and nothing after it was damaged
        let queue = [me.id: [clips[0].id]]
        again.keep(waiting: queue, me)
        again.finish()
        let second = Shelf(folder, me)
        _ = await second.load()
        let read = await second.waiting()
        XCTAssertEqual(read, queue)
        try Data([1, 2, 3]).write(to: folder.appending(path: "waiting"))
        let damaged = await Shelf(folder, me).waiting()
        XCTAssertEqual(damaged, [:])

        // one that was damaged, and one under the name of another
        let names = try onDisk()
        try Data([1, 2, 3]).write(to: names[0])
        try FileManager.default.moveItem(
            at: names[1], to: folder.appending(path: randomBytes(16).hex))
        let left = await Shelf(folder, me).load()
        XCTAssertEqual(left, [])
        XCTAssertEqual(try onDisk(), [])

        // removed by another device: a new key, and nothing under the old one
        again.keep([clips[0]], me)
        let new = Identity()
        again.keep([clips[1]], new)
        again.finish()
        let mine = await Shelf(folder, new).load()
        XCTAssertEqual(mine, [clips[1]])
        let old = await Shelf(folder, me).load()
        XCTAssertEqual(old, [])
    }
    func testOldCopiesComeUnderNewOnes() {
        var h = History()
        let old = [Clip(.text("b"), date: .now - 5), Clip(.text("a"), date: .now - 9)]
        h.add(Clip(.text("a")))
        h.add(old: old)
        XCTAssertEqual(h.clips.map(\.title), ["a", "b"])
    }

    func testFileNames() {
        for (name, safe) in [
            ("Tax 2026.pdf", "Tax 2026.pdf"), (".env", ".env"), ("..", "File"), ("", "File"),
            ("../a/b.txt", ".._a_b.txt"), ("a:b?.pdf ", "a_b_.pdf"), ("a. . ", "a"),
            ("a\u{202E}gpj.exe", "agpj.exe"), ("नमस्ते 👋.md", "नमस्ते 👋.md"),
            (
                String(repeating: "x", count: 300) + ".pdf",
                String(repeating: "x", count: 176) + ".pdf"
            ),
            (
                String(repeating: "x", count: 175) + ".exe and twenty letters",
                String(repeating: "x", count: 175) + ".exe"
            ),
        ] { XCTAssertEqual(name.asFileName, safe) }
    }

    func testHistory() {
        var h = History(maxCount: 3, maxBytes: 100)
        for t in ["a", "b", "a", "c", "d"] { h.add(Clip(.text(t))) }
        XCTAssertEqual(h.clips.map(\.title), ["d", "c", "a"])
        h.add(Clip(.image(Data(count: 99))))
        XCTAssertEqual(h.clips.count, 2)
        h.add(Clip(.image(Data(count: 500))))
        XCTAssertEqual(h.clips.count, 1, "one big photo is still kept")
        h = History(maxCount: 3, maxBytes: 100)
        h.add(Clip(.text("old")))
        h.add(Clip(.image(Data(count: 60))))
        h.add(Clip(.image(Data(count: 61))))
        XCTAssertEqual(h.clips.map(\.size), [61, 3], "only what does not fit leaves")
        h.add(Clip(.text("https://www.Example.com/x")))
        XCTAssertEqual(h.search("example").first?.title, "Example.com/x")
    }

    func testSearchInside() {
        var h = History()
        let photo = Clip(.image(Data(count: 9)))
        h.add(photo)
        h.add(Clip(.text("4242 4242 4242 4242")))
        XCTAssertEqual(h.search("receipt", inside: [photo.id: "Your Receipt"]), [photo])
        XCTAssertEqual(h.search("4242 4242"), [], "a secret is not found by what is in it")
        h.remove(photo.id)
        XCTAssertEqual(h.clips.map(\.title), ["•••• 4242"])
    }

    /// Forty photos of 2 MB wait in the history without costing 80 MB, and leave no file behind.
    func testPhotosStayOutOfMemory() throws {
        func memory() -> Int {
            var info = task_vm_info_data_t()
            var n = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / 4)
            _ = withUnsafeMutablePointer(to: &info) {
                $0.withMemoryRebound(to: integer_t.self, capacity: Int(n)) {
                    task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &n)
                }
            }
            return Int(info.phys_footprint)
        }
        let before = memory()
        var clips: [Clip] = []
        for i in 0..<40 {
            autoreleasepool {
                clips.append(Clip(.image(Data(repeating: UInt8(i), count: 2 << 20))))
            }
        }
        XCTAssertLessThan(memory() - before, 20 << 20)
        for (i, c) in clips.enumerated() {
            XCTAssertEqual(c.body, .image(Data(repeating: UInt8(i), count: 2 << 20)))
        }
        XCTAssertFalse(
            try FileManager.default.contentsOfDirectory(
                atPath: FileManager.default.temporaryDirectory.path
            ).contains { $0.hasPrefix("shlorp-") && $0.count == 43 })
    }
    func testLooks() {
        for (text, look) in [
            ("#2F6FED", Clip.Look.color(0x2F6FED)), ("https://a.b/c", .link),
            ("github.com/x", .link), ("npm run build && x", .code),
            ("Order 40-2291", .text), ("e.g. this/that", .text), ("Moved to 4:30.", .text),
        ] { XCTAssertEqual(Clip(.text(text)).look, look, text) }
        XCTAssertEqual(Clip(.text("  two\n\tlines ")).title, "two lines")
        XCTAssertLessThanOrEqual(
            Clip(.text(String(repeating: "x", count: 1 << 20))).title.count, 400)
    }

    /// The examples that every system shares.
    func testCopies() throws {
        let file = URL(fileURLWithPath: #filePath).appending(path: "../../../../test/copies.txt")
        let lines = try String(contentsOf: file.standardized, encoding: .utf8)
            .replacing("~", with: "").split(separator: "\n").filter { !$0.hasPrefix("#") }
        XCTAssertGreaterThan(lines.count, 30)
        for line in lines {
            let part = line.split(separator: "\t", omittingEmptySubsequences: false).map(
                String.init)
            let clip = Clip(.text(part[1]))
            switch part[0] {
            case "secret":
                XCTAssertEqual(clip.look, .secret, part[1])
                XCTAssertEqual(clip.title, part[2])
            case "plain": XCTAssertNotEqual(clip.look, .secret, part[1])
            case "clean": XCTAssertEqual(clip.body.clean, .text(part[2]))
            case "open": XCTAssertEqual(clip.opens ?? "", part[2], part[1])
            case "call": XCTAssertEqual(clip.calls ?? "", part[2], part[1])
            default: XCTFail(String(line))
            }
        }
    }
    /// Looking for secrets must never be felt, whatever was copied.
    func testLongTextsAreFast() {
        for text in ["sk-", "eyJ", "a ", "1 ", "AIza-", "https://a.b/?utm_x&"] {
            let long = String(repeating: text, count: 1 << 20)
            let took = ContinuousClock().measure { _ = Clip(Clip.Body.text(long).clean) }
            XCTAssertLessThan(took, .milliseconds(60), text)
        }
    }
}

/// Real devices with each other: the same code on every side.
@MainActor final class ManyDevices: XCTestCase {
    final class Node {
        let link: Link
        var got: [Clip] = [], saved = Circle(), joined: [String] = []
        @MainActor init(_ name: String, _ kind: DeviceKind = .mac, _ circle: Circle = Circle()) {
            link = Link(circle, name: name, kind: kind, service: nil)
            link.arrived = { [unowned self] in got.append($0) }
            link.save = { [unowned self] in saved = $0 }
            link.joined = { [unowned self] in joined.append($0.name) }
            link.start()
        }
        var texts: [String] { got.map(\.title) }
        @MainActor var names: [String] { link.devices.map(\.name).sorted() }
        @MainActor var near: Int { link.devices.filter(link.isNear).count }
        @MainActor var found: Found {
            Found(
                id: link.circle.me.id, name: "x", kind: .mac,
                endpoint: .hostPort(host: "127.0.0.1", port: .init(rawValue: link.port)!))
        }
        @MainActor func device(_ n: String) -> Device { link.devices.first { $0.name == n }! }
    }
    var all: [Node] = []
    func node(_ name: String, _ kind: DeviceKind = .mac, _ circle: Circle = Circle()) async -> Node
    {
        let n = Node(name, kind, circle)
        all.append(n)
        await until("\(name) listens") { n.link.port != 0 }
        return n
    }
    override func tearDown() async throws {
        await MainActor.run {
            all.forEach { $0.link.stop() }
            all = []
        }
    }
    func until(_ what: String, _ seconds: Double = 8, _ done: @escaping @MainActor () -> Bool) async
    {
        let end = Date.now + seconds
        while !done() {
            if .now > end { return XCTFail("timed out: \(what)") }
            try? await Task.sleep(for: .milliseconds(5))
        }
    }
    func pair(_ a: Node, _ b: Node) async {
        a.link.startPairing()
        b.link.startPairing()
        a.link.pair(with: b.found)
        await until("codes") {
            if case .code(let x, _) = a.link.pairing, case .code(let y, _) = b.link.pairing {
                x == y
            } else {
                false
            }
        }
        b.link.confirm()
        a.link.confirm()
        await until("paired") { a.link.pairing == .off && b.link.pairing == .off }
    }
    /// Two Macs, a Windows laptop and two phones, each one connected only once.
    func five() async -> [Node] {
        let n = [
            await node("Mac A"), await node("Mac B"), await node("Windows", .windows),
            await node("Pixel 7", .phone), await node("Pixel 8", .phone),
        ]
        await pair(n[3], n[0])
        await pair(n[1], n[0])
        await pair(n[2], n[3])
        await pair(n[4], n[1])
        await until("everybody is connected to everybody") { n.allSatisfy { $0.near == 4 } }
        return n
    }

    func testOnePairingReachesEverybody() async {
        let n = await five()
        XCTAssertEqual(n[2].names, ["Mac A", "Mac B", "Pixel 7", "Pixel 8"])
        for (i, from) in n.enumerated() { from.link.send(Clip(.text("from \(i)"))) }
        await until("all copies everywhere") { n.allSatisfy { $0.got.count == 4 } }
        for (i, to) in n.enumerated() {
            XCTAssertEqual(Set(to.texts), Set((0..<5).filter { $0 != i }.map { "from \($0)" }))
        }
        // the ones you choose
        n[3].link.mute(n[3].device("Windows"), true)
        n[3].link.send(Clip(.text("not for Windows")))
        n[3].link.send(Clip(.text("only Windows")), to: [n[3].device("Windows")])
        await until("chosen ones") {
            n[0].texts.last == "not for Windows" && n[1].texts.last == "not for Windows"
                && n[4].texts.last == "not for Windows" && n[2].texts.last == "only Windows"
        }
        XCTAssertFalse(n[2].texts.contains("not for Windows"))
        XCTAssertFalse(n[0].texts.contains("only Windows"))
    }

    func testRemovedEverywhereAndCanComeBack() async {
        let n = await five()
        let old = n[2].link.circle.me.id
        n[2].link.stop()  // the laptop is closed when it is removed
        await until("away") { n[4].near == 3 }
        n[4].link.forget(n[4].device("Windows"))
        await until("gone everywhere") {
            [0, 1, 3, 4].allSatisfy { !n[$0].names.contains("Windows") }
        }
        let back = await node("Windows", .windows, n[2].saved)
        try? await Task.sleep(for: .milliseconds(600))
        XCTAssertEqual(back.near, 0, "nobody lets it in")
        back.link.startPairing()
        n[0].link.startPairing()
        back.link.pair(with: n[0].found)
        await until("code") { if case .code = n[0].link.pairing { true } else { false } }
        n[0].link.confirm()
        back.link.confirm()
        await until("it starts clean") {
            back.link.circle.me.id != old && back.link.devices.isEmpty
                && back.link.pairing == .looking && n[0].link.pairing == .looking
        }
        await pair(back, n[0])
        await until("back with everybody") { back.near == 4 }
    }

    func testBothRemovedEachOther() async {
        var n = [await node("A"), await node("B")]
        await pair(n[0], n[1])
        n.forEach { $0.link.stop() }
        await until("apart") { n.allSatisfy { $0.near == 0 } }
        n.forEach { $0.link.forget($0.link.devices[0]) }
        n = [await node("A", .mac, n[0].saved), await node("B", .mac, n[1].saved)]
        let old = n.map(\.link.circle.me.id)
        n[0].link.startPairing()
        n[1].link.startPairing()
        n[0].link.pair(with: n[1].found)
        await until("code") { if case .code = n[1].link.pairing { true } else { false } }
        n.forEach { $0.link.confirm() }
        await until("both start clean") {
            !zip(n, old).contains { $0.link.circle.me.id == $1 }
                && n.allSatisfy { $0.link.pairing == .looking }
        }
        await pair(n[0], n[1])
        await until("connected") { n.allSatisfy { $0.near == 1 } }
    }

    /// One who asked, and waits until you look at the number of another device.
    func testSlowStrangerCannotChangeTheNumber() async throws {
        let a = await node("A")
        let b = await node("B")
        a.link.startPairing()
        b.link.startPairing()
        let port = NWEndpoint.Port(rawValue: a.link.port)!
        let thief = Wire(
            NWConnection(to: .hostPort(host: "127.0.0.1", port: port), using: Wire.tcp))
        thief.write([0x11] + randomBytes(16))
        let commit = try await thief.read()
        XCTAssertEqual(commit.count, 32)
        a.link.pair(with: b.found)
        await until("the number") { if case .code = a.link.pairing { true } else { false } }
        let number = a.link.pairing
        thief.write(P256.KeyAgreement.PrivateKey().publicKey.x963Representation + randomBytes(16))
        let answer = try? await thief.read()
        XCTAssertNil(answer)
        XCTAssertEqual(a.link.pairing, number)
        await until("on both") { if case .code = b.link.pairing { true } else { false } }
        a.link.confirm()
        b.link.confirm()
        await until("connected") { a.near == 1 && b.near == 1 }
    }

    func testBothTapEachOther() async {
        let a = await node("A")
        let b = await node("B")
        a.link.startPairing()
        b.link.startPairing()
        a.link.pair(with: b.found)
        b.link.pair(with: a.found)
        await until("one code") {
            if case .code(let x, _) = a.link.pairing, case .code(let y, _) = b.link.pairing {
                x == y
            } else {
                false
            }
        }
        a.link.confirm()
        b.link.confirm()
        await until("connected") { a.near == 1 && b.near == 1 }
    }

    func testComesBackByItself() async {
        let n = [await node("Mac A"), await node("Pixel", .phone)]
        await pair(n[1], n[0])
        await until("connected") { n[0].near == 1 }
        // the phone restarts; the Mac is the one that is called, and copies meanwhile
        n[1].link.stop()
        await until("away") { n[0].near == 0 }
        let phone = await node("Pixel", .phone, n[1].saved)
        n[0].link.send(Clip(.text("while away")))
        await until("arrives", 3) { phone.texts == ["while away"] }
    }

    /// A firewall on a computer keeps out whoever calls it, and lets its own calls leave.
    func testBehindAFirewall() async {
        let (mac, phone) = (await node("Mac A"), await node("Pixel", .phone))
        let blocked = Found(
            id: mac.found.id, name: "Mac A", kind: .mac,
            endpoint: .hostPort(host: "127.0.0.1", port: 1))
        phone.link.see([blocked.id: blocked])
        mac.link.see([phone.found.id: phone.found])
        phone.link.startPairing()
        phone.link.pair(with: blocked)
        await until("the phone says that nobody answered") {
            phone.link.unanswered && phone.link.pairing == .looking
        }
        await pair(mac, phone)
        await until("the Mac calls the phone") { mac.near == 1 && phone.near == 1 }
        mac.link.send(Clip(.text("there")))
        phone.link.send(Clip(.text("back")))
        await until("both ways") { phone.texts == ["there"] && mac.texts == ["back"] }
        mac.link.stop()
        let again = await node("Mac A", .mac, mac.saved)
        again.link.see([phone.found.id: phone.found])
        await until("after a restart too") { again.near == 1 && phone.near == 1 }
    }

    /// What a computer sent by itself is not wanted on the clipboard ten minutes later. What
    /// somebody sent with a phone is.
    func testLate() async {
        let n = [await node("Mac A"), await node("Mac B"), await node("Pixel", .phone)]
        await pair(n[0], n[1])
        await pair(n[2], n[1])
        await until("connected") { n[1].near == 2 }
        n[0].link.send(Clip(.text("old"), date: .now - 600), to: [n[0].device("Mac B")])
        n[0].link.send(Clip(.text("new"), date: .now - 200), to: [n[0].device("Mac B")])
        n[2].link.send(Clip(.text("meant"), date: .now - 600), to: [n[2].device("Mac B")])
        await until("all three") { n[1].got.count == 3 }
        XCTAssertEqual(n[1].got.filter(\.late).map(\.title), ["old"])
    }

    func testLateCopyKeepsItsPlace() {
        var h = History()
        h.add(Clip(.text("new")))
        h.add(Clip(.text("old"), date: .now - 60))
        h.add(Clip(.text("newest")))
        XCTAssertEqual(h.clips.map(\.title), ["newest", "new", "old"])
        let late = Clip(.text("x"), date: .now - 90)
        XCTAssertEqual(
            try! Clip(wire: late.wire(), from: "a").date.timeIntervalSinceNow, -90, accuracy: 0.1)
        XCTAssertEqual(
            try! Clip(wire: late.wire(), from: "a", began: .now - 5).date.timeIntervalSinceNow, -95,
            accuracy: 0.1, "five seconds on its way")
        XCTAssertThrowsError(try Circle().merge2(Data([1, 2, 3])))
    }
}
extension Circle {
    fileprivate func merge2(_ d: Data) throws {
        var c = self
        _ = try c.merge(d)
    }
}

final class SameNumbers: XCTestCase {
    /// The Windows (peer.cpp) and Android (WireTest) tests read the same list.
    func testUpdates() {
        let list = Data(contentsOfFile: "release/test.txt")
        let key = String(decoding: Data(contentsOfFile: "release/test.key"), as: UTF8.self)
        XCTAssertEqual(Update.newer(in: list, for: "mac", than: 1, key: key)?.version, "0.2")
        XCTAssertNil(Update.newer(in: list, for: "mac", than: 2, key: key), "not newer")
        XCTAssertNil(Update.newer(in: list, for: "windows", than: 1, key: key), "not https")
        XCTAssertNil(Update.newer(in: list, for: "mac", than: 1), "somebody else's key")
        var bad = list
        bad[bad.count - 5] ^= 1
        XCTAssertNil(Update.newer(in: bad, for: "mac", than: 1, key: key), "changed on the way")
        for n in [0, 1, 40, 128, 129, 140] {
            XCTAssertNil(Update.newer(in: list.prefix(n), for: "mac", than: 1, key: key))
        }
    }
    /// What the camera of a phone sees in the first window.
    func testTheCodeOpensTheWebsite() {
        let page = CGRect(x: 0, y: 0, width: 370, height: 370)
        let code = CIImage(data: Data(contentsOfFile: "shared/qr.png"))!.samplingNearest()
            .transformed(by: .init(a: 10, b: 0, c: 0, d: 10, tx: 40, ty: 40))
            .composited(over: CIImage(color: .white).cropped(to: page))
        let found = CIDetector(ofType: CIDetectorTypeQRCode, context: nil)!.features(in: code)
        let says = found.compactMap { ($0 as? CIQRCodeFeature)?.messageString }
        XCTAssertEqual(says, ["https://getshlorp.vercel.app"])
    }
    /// WireTest.sameNumbersAsTheMac in the Android app checks the same three.
    func testSameNumbersAsAndroid() throws {
        let one = Data(repeating: 1, count: 32)
        let two = Data(repeating: 2, count: 32)
        let three = Data(repeating: 3, count: 32)
        var phone = Channel(shared: one, pairSecret: three, transcript: two, called: false)
        let hex = { (d: Data) in d.map { String(format: "%02x", $0) }.joined() }
        let got = [
            hex(hkdf(one, salt: two, info: "shlorp2 pair")), pairingCode(one, transcript: two),
            hex(try phone.seal(.hello, Data("Pixel".utf8))),
        ]
        print("NUMBERS", got.joined(separator: " "))
        XCTAssertEqual(
            got,
            [
                "6443f94780f62200f7c136208eeba59324fd60e7bd2e278b65aa6b43107a76c8", "229202",
                "0ad6441ee1d390a51f65b5dc0c4e5bfb0e508b9a292e",
            ])
    }
}
extension Data {
    fileprivate init(contentsOfFile path: String) {
        self = try! Data(
            contentsOf: URL(fileURLWithPath: #filePath).appending(path: "../../../../" + path)
                .standardized)
    }
}
