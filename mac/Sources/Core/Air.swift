@preconcurrency import CoreBluetooth
import Foundation

/// What fits through the air in a few seconds. Bigger copies wait for the Wi-Fi.
let maxAir = 64 << 10

/// What a computer calls itself over Bluetooth: 8 bytes that say Shlorp, 6 that only your own
/// devices can read, and the 2 a phone needs to connect. The 6 change every day, or anybody could
/// follow this Mac around.
package func airName(_ id: Data, day: Int, door: UInt16) -> Data {
    let when = withUnsafeBytes(of: UInt32(day).bigEndian) { Data($0) }
    return Data("shlorp2a".utf8) + sha256(id + when).prefix(6)
        + Data([UInt8(door >> 8), UInt8(door & 0xff)])
}

/// Lets your phone in over Bluetooth while it is not on the same Wi-Fi. It is the phone that looks
/// and calls, so all this costs is a tiny message now and then, and nothing once it is connected.
@MainActor final class Air: NSObject {
    private var radio: CBPeripheralManager!
    private var midnight: NSObjectProtocol?
    private var door: CBL2CAPPSM = 0
    private var shown = Data()
    private let id: () -> Data, came: (Wire) -> Void
    /// Is there a phone to wait for?
    var wanted = false { didSet { show() } }

    init(id: @escaping () -> Data, came: @escaping (Wire) -> Void) {
        (self.id, self.came) = (id, came)
        super.init()
        radio = CBPeripheralManager(delegate: self, queue: .main)
        midnight = NotificationCenter.default.addObserver(  // another day, another name
            forName: .NSCalendarDayChanged, object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { self?.show() } }
    }

    private func show() {
        guard radio.state == .poweredOn, door != 0 else { return }
        let name = airName(id(), day: Int(Date.now.timeIntervalSince1970) / 86400, door: door)
        if radio.isAdvertising, !wanted || name != shown { radio.stopAdvertising() }
        guard wanted, !radio.isAdvertising || name != shown else { return }
        shown = name
        radio.startAdvertising([CBAdvertisementDataServiceUUIDsKey: [CBUUID(data: name)]])
    }

    func stop() {
        radio.stopAdvertising()
        NotificationCenter.default.removeObserver(midnight!)
        if door != 0 { radio.unpublishL2CAPChannel(door) }
        radio.delegate = nil
    }
}

extension Air: @preconcurrency CBPeripheralManagerDelegate {
    func peripheralManagerDidUpdateState(_ p: CBPeripheralManager) {
        door = 0  // Bluetooth forgets it when it is switched off
        if p.state == .poweredOn { p.publishL2CAPChannel(withEncryption: false) }  // we have our own
    }
    func peripheralManager(
        _ p: CBPeripheralManager, didPublishL2CAPChannel psm: CBL2CAPPSM, error: Error?
    ) {
        guard error == nil else { return }
        door = psm
        show()
    }
    func peripheralManager(
        _ p: CBPeripheralManager, didOpen channel: CBL2CAPChannel?, error: Error?
    ) {
        guard let channel, let input = channel.inputStream, let output = channel.outputStream
        else { return }
        came(Wire(AirLine(input, output, keep: channel)))
    }
}

/// Two streams of bytes, as Bluetooth gives them.
@MainActor package final class AirLine: NSObject, Line {
    private let input: InputStream, output: OutputStream, keep: AnyObject?
    private var came = Data(), leaving = Data()
    private var reader: CheckedContinuation<Data, Error>?, most = 0
    private var done = false

    package init(_ input: InputStream, _ output: OutputStream, keep: AnyObject? = nil) {
        (self.input, self.output, self.keep) = (input, output, keep)
        super.init()
        for s in [input, output] as [Stream] {
            s.delegate = self
            s.schedule(in: .main, forMode: .common)
            s.open()
        }
    }

    package var host: String { "" }
    package var slow: Bool { true }

    package func receive(_ count: Int) async throws -> Data {
        guard came.isEmpty else { return take(count) }
        guard !done else { throw WireError.closed }
        return try await withCheckedThrowingContinuation {
            (reader, most) = ($0, count)
            fill()
        }
    }
    private func take(_ count: Int) -> Data {
        let part = Data(came.prefix(count))
        came = Data(came.dropFirst(count))
        return part
    }
    /// Only while somebody reads, so nobody can fill the memory.
    private func fill() {
        guard let go = reader, input.hasBytesAvailable else { return }
        var part = [UInt8](repeating: 0, count: 4096)
        let n = input.read(&part, maxLength: part.count)
        guard n > 0 else { return end() }
        came += part.prefix(n)
        reader = nil
        go.resume(returning: take(most))
    }

    package func send(_ data: Data) {
        guard !done else { return }
        leaving += data
        drain()
    }
    private func drain() {
        while !leaving.isEmpty, output.hasSpaceAvailable {
            let n = leaving.withUnsafeBytes {
                output.write($0.bindMemory(to: UInt8.self).baseAddress!, maxLength: $0.count)
            }
            guard n > 0 else { return end() }
            leaving = Data(leaving.dropFirst(n))
        }
    }
    package func send(last data: Data) async {
        send(data)
        for _ in 0..<50 where !leaving.isEmpty { try? await Task.sleep(for: .milliseconds(20)) }
        try? await Task.sleep(for: .milliseconds(200))  // it has left us, but not yet the Mac
    }

    package func end() {
        guard !done else { return }
        done = true
        for s in [input, output] as [Stream] {
            s.delegate = nil
            s.close()
        }
        reader?.resume(throwing: WireError.closed)
        reader = nil
    }
}

extension AirLine: @preconcurrency StreamDelegate {
    package func stream(_ s: Stream, handle event: Stream.Event) {
        switch event {
        case .hasBytesAvailable: fill()
        case .hasSpaceAvailable: drain()
        case .endEncountered, .errorOccurred: end()
        default: break
        }
    }
}
