import Foundation

/// What Shlorp notices about a text. Android and pc/smart.cpp have the same rules, and
/// test/copies.txt has examples for all of them.
enum Smart {
    /// The keys that the big services hand out, wherever they are in the text, such as in a .env
    /// file. What only looks random is left alone: being wrong would be worse.
    private static let keys = try! NSRegularExpression(
        pattern: #"(?<![A-Za-z0-9_-])(?:"#
            + #"(?:sk-|[sr]k_live_|gh[opsu]_|github_pat_|glpat-|xox[abprs]-|npm_|hf_)"#
            // sixteen letters and numbers in a row, with a number in it: not just words with dashes
            + #"(?=[A-Za-z0-9_-]*?(?=[A-Za-z]{0,15}[0-9])[A-Za-z0-9]{16})[A-Za-z0-9_-]+"#
            + #"|A[KS]IA[A-Z0-9]{16}(?![A-Za-z0-9])|AIza[A-Za-z0-9_-]{35}"#
            + #"|eyJ[A-Za-z0-9_-]{8,}\.eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]+)"#
            + #"|-----BEGIN [A-Z ]*PRIVATE KEY-----"#)

    /// What the list shows instead of a key or a card number, or nil when it is neither.
    static func hidden(_ text: String) -> String? {
        let start = String(text.prefix(16384)) as NSString  // more than that is a document
        if let found = keys.firstMatch(
            in: start as String, range: NSRange(location: 0, length: start.length))
        {
            let key = start.substring(with: found.range)
            return key.hasPrefix("-") ? "Private key" : "•••• " + key.suffix(4)
        }
        let card = text.prefix(40).trimmingCharacters(in: .whitespacesAndNewlines)
        guard text.utf8.count <= 40, card.wholeMatch(of: /[0-9]+([ -][0-9]+)*/) != nil else {
            return nil
        }
        let digits = card.filter(\.isNumber)
        guard
            digits.wholeMatch(of: /(4|5[1-5]|2[2-7]|6|8[12]|508)[0-9]*/) != nil
                ? digits.count == 16 : digits.wholeMatch(of: /3[47][0-9]{13}/) != nil
        else { return nil }
        let sum = digits.reversed().enumerated().reduce(0) { sum, next in
            let n = next.element.wholeNumberValue! * (next.offset % 2 + 1)
            return sum + n / 10 + n % 10
        }
        return sum % 10 == 0 ? "•••• " + digits.suffix(4) : nil
    }

    /// A link without the parts that only tell its owner where you came from. The rest stays
    /// exactly as it was.
    static func clean(_ text: String) -> String {
        let link = text.prefix(8192).trimmingCharacters(in: .whitespacesAndNewlines)
        guard text.utf8.count <= 8192, let ask = link.firstIndex(of: "?"),
            let host = link.wholeMatch(of: /https?:\/\/([^\/?#\s]+)\S*/)?.1.lowercased()
        else { return text }
        let end = link[ask...].firstIndex(of: "#") ?? link.endIndex
        let shares = ["youtube.com", "youtu.be", "spotify.com"].contains {
            host == $0 || host.hasSuffix("." + $0)
        }
        let parts = link[link.index(after: ask)..<end].split(
            separator: "&", omittingEmptySubsequences: false)
        let kept = parts.filter {
            let name = $0.prefix { $0 != "=" }.lowercased()
            return !name.hasPrefix("utm_") && !follows.contains(name) && !(shares && name == "si")
        }
        if kept.count == parts.count { return text }
        return link[..<ask] + (kept.isEmpty ? "" : "?" + kept.joined(separator: "&")) + link[end...]
    }
    private static let follows: Set = [
        "fbclid", "gclid", "gbraid", "wbraid", "msclkid", "twclid", "ttclid", "yclid", "igsh",
        "igshid", "mc_cid", "mc_eid", "_ga", "ref_src",
    ]
}

extension Clip {
    /// The page or the email this is the address of.
    public var opens: String? {
        guard case .text(let text) = body, text.utf8.count <= 8192 else { return nil }
        let t = text.trimmingCharacters(in: .whitespacesAndNewlines)
        if look == .link { return t.contains(/^https?:\/\//) ? t : "https://" + t }
        return t.wholeMatch(of: /[A-Za-z0-9._+-]+@([A-Za-z0-9-]+\.)+[A-Za-z]{2,}/) != nil
            ? "mailto:" + t : nil
    }
    /// The number, when this is one to call and not one of an order, an address or a clock.
    public var calls: String? {
        guard look == .text, case .text(let text) = body, text.utf8.count <= 40 else { return nil }
        let t = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard t.wholeMatch(of: /[+(]?[0-9][0-9 ()-]*/) != nil else { return nil }
        let number = t.filter { $0 == "+" || $0.isNumber }
        return number.wholeMatch(of: /\+[0-9]{8,15}|0[0-9]{9,11}|[2-9][0-9]{9,11}/) != nil
            ? number : nil
    }
    /// Four to eight digits and nothing else: from a phone that is a login code.
    public var isCode: Bool {
        if case .text(let t) = body { t.wholeMatch(of: /[0-9]{4,8}/) != nil } else { false }
    }
}

extension Clip.Body {
    /// As it goes to the list and to the other devices.
    public var clean: Clip.Body {
        if case .text(let text) = self { .text(Smart.clean(text)) } else { self }
    }
}
