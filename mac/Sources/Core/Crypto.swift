// Keys and messages, described in PROTOCOL.md. The Kotlin side on Android must match byte for byte.
import CryptoKit
import Foundation

/// Strangers may only send tiny messages. A paired device may send a big photo.
public let maxHandshake = 512
public let maxRoster = 64 << 10
public let maxClip = 64 << 20
public let maxFrame = maxClip + 1024

public enum Kind: UInt8 {
    case hello = 1
    case clip, ack, confirm, ping, pong, roster, get, files, end
}

public enum WireError: Error { case badMessage, closed, refused }

public func hkdf(_ secret: Data, salt: Data, info: String, count: Int = 32) -> Data {
    HKDF<SHA256>.deriveKey(
        inputKeyMaterial: SymmetricKey(data: secret), salt: salt,
        info: Data(info.utf8), outputByteCount: count
    )
    .withUnsafeBytes { Data($0) }
}

public func sha256(_ data: Data) -> Data { Data(SHA256.hash(data: data)) }

public func randomBytes(_ count: Int) -> Data {
    SymmetricKey(size: .init(bitCount: count * 8)).withUnsafeBytes { Data($0) }
}

public func ecdh(_ key: P256.KeyAgreement.PrivateKey, _ peer: Data) throws -> Data {
    try key.sharedSecretFromKeyAgreement(with: .init(x963Representation: peer)).withUnsafeBytes {
        Data($0)
    }
}

/// The six digits both people compare. The commitment in the handshake stops a
/// machine in the middle from searching for keys that produce a matching code.
public func pairingCode(_ shared: Data, transcript: Data) -> String {
    let n = hkdf(shared, salt: transcript, info: "shlorp2 code", count: 4).reduce(UInt32(0)) {
        $0 << 8 | UInt32($1)
    }
    return String(format: "%06d", n % 1_000_000)
}

public func frame(_ body: Data) -> Data {
    withUnsafeBytes(of: UInt32(body.count).bigEndian) { Data($0) } + body
}

/// One direction-separated encrypted stream. TCP keeps order, so the nonce is a counter.
public struct Channel {
    private let sendKey, receiveKey: SymmetricKey
    private var sent: UInt64 = 0, received: UInt64 = 0

    public init(shared: Data, pairSecret: Data, transcript: Data, called: Bool) {
        let toCalled = SymmetricKey(
            data: hkdf(shared + pairSecret, salt: transcript, info: "shlorp2 caller>called"))
        let toCaller = SymmetricKey(
            data: hkdf(shared + pairSecret, salt: transcript, info: "shlorp2 called>caller"))
        (sendKey, receiveKey) = called ? (toCaller, toCalled) : (toCalled, toCaller)
    }

    private static func nonce(_ n: UInt64) throws -> AES.GCM.Nonce {
        try .init(data: Data(count: 4) + withUnsafeBytes(of: n.bigEndian) { Data($0) })
    }

    public mutating func seal(_ kind: Kind, _ body: Data = Data()) throws -> Data {
        try sealLater(kind, body)()
    }

    /// Takes the next number now, for work that can be done anywhere. Send in the same order.
    mutating func sealLater(_ kind: Kind, _ body: Data) -> @Sendable () throws -> Data {
        let (key, n, type) = (sendKey, sent, kind.rawValue)
        sent += 1
        return {
            let box = try AES.GCM.seal(Data([type]) + body, using: key, nonce: Self.nonce(n))
            return box.ciphertext + box.tag
        }
    }

    public mutating func open(_ data: Data) throws -> (Kind, Data) {
        guard data.count > 16 else { throw WireError.badMessage }
        let box = try AES.GCM.SealedBox(
            nonce: Self.nonce(received), ciphertext: data.dropLast(16), tag: data.suffix(16))
        let plain = try AES.GCM.open(box, using: receiveKey)
        received += 1
        guard let first = plain.first, let kind = Kind(rawValue: first) else {
            throw WireError.badMessage
        }
        return (kind, Data(plain.dropFirst()))
    }
}
