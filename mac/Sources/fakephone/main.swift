// A pretend phone for testing the real app: fakephone <port>, then: pair | connect | text <words> |
// image <file> | takesfiles | takesseveral | file <file> | files <file>|<file> | leave
import Core
import Foundation
import Network
import PhoneSide

setvbuf(stdout, nil, _IOLBF, 0)
let phone = Phone("Pixel 7")
let to = NWEndpoint.hostPort(host: "127.0.0.1", port: .init(CommandLine.arguments[1])!)
@MainActor func obey(_ line: String) async {
    let word = line.prefix { $0 != " " }
    let rest = String(line.dropFirst(word.count + 1))
    do {
        switch word {
        case "pair":
            let (code, finish) = try await phone.pair(to)
            print("code \(code)")
            try await finish()
            print("paired with \(phone.computer)")
        case "connect":
            try await phone.connect(to)
            print("connected")
            Task { await phone.listen() }
        case "text": try phone.send(1, Data(rest.utf8))
        case "image":
            let data = try Data(contentsOf: URL(fileURLWithPath: rest))
            let n = phone.acked.count
            let start = ContinuousClock.now
            try phone.send(2, data)
            while phone.acked.count == n { try await Task.sleep(for: .milliseconds(1)) }
            print("image \(data.count) bytes answered in \(ContinuousClock.now - start)")
        case "takesfiles": try phone.post(.ping, Data([2]))
        case "takesseveral": try phone.post(.ping, Data([6]))
        case "files":
            var all = Data()
            for path in rest.split(separator: "|") {
                let url = URL(fileURLWithPath: String(path))
                let name = Data(url.lastPathComponent.utf8)
                let data = try Data(contentsOf: url)
                all += [UInt8(name.count)] + name
                all += withUnsafeBytes(of: UInt32(data.count).bigEndian, Array.init) + data
            }
            try phone.send(4, all)
        case "file":
            let url = URL(fileURLWithPath: rest)
            let name = Data(url.lastPathComponent.utf8)
            try phone.send(3, [UInt8(name.count)] + name + Data(contentsOf: url))
        case "leave": phone.pipe?.close()
        case "got":
            print(
                "got \(phone.got.map { $0.1 == 1 ? String(decoding: $0.2, as: UTF8.self) : "type \($0.1) of \($0.2.count) bytes" })"
            )
        default: break
        }
    } catch { print("\(word) failed: \(error)") }
}
Thread.detachNewThread {
    while let line = readLine() { Task { @MainActor in await obey(line) } }
    exit(0)
}
RunLoop.main.run()
