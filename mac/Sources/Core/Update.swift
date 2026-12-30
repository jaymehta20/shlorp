import CryptoKit
import Foundation

/// A newer version, from the signed list all three apps read (made by release/release.py):
/// line 1 is the signature (P-256 over everything after it, hex), then one line per platform:
/// platform build version size sha256 url
public struct Update: Equatable, Sendable {
    public let build: Int, version: String, size: Int, sum: String, url: URL
    public static let key =
        "043c0f5004693a25088f72762607cdac117379b35826aa1a74961f5eea8fa47e0c59d3c82891f9f62836a3addc89bbbc6f38669773201bae5b6ba8388ec85285e3"

    public static func newer(
        in list: Data, for platform: String, than build: Int, key: String = key
    ) -> Update? {
        guard let end = list.firstIndex(of: 10),
            let sign = String(data: list[..<end], encoding: .utf8).flatMap(Data.init(hex:)),
            let key = Data(hex: key).flatMap({ try? P256.Signing.PublicKey(x963Representation: $0) }
            ),
            let signature = try? P256.Signing.ECDSASignature(rawRepresentation: sign),
            key.isValidSignature(signature, for: list[(end + 1)...])
        else { return nil }
        for line in String(decoding: list[(end + 1)...], as: UTF8.self).split(separator: "\n") {
            let w = line.split(separator: " ").map(String.init)
            if w.count == 6, w[0] == platform, let new = Int(w[1]), new > build,
                let size = Int(w[3]), let url = URL(string: w[5]), url.scheme == "https"
            {
                return Update(build: new, version: w[2], size: size, sum: w[4], url: url)
            }
        }
        return nil
    }
    public func matches(_ file: Data) -> Bool {
        file.count == size && Data(SHA256.hash(data: file)).hex == sum
    }
}
