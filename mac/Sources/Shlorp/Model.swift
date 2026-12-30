import AppKit
import Core
import Observation

/// What the notch is showing.
enum Face: Equatable {
    case idle, list, allow
    case looking([Found], asking: String?)
    case code(String, agreed: Bool)
    case news(News)
}
struct News: Equatable {
    let id = UUID()
    let title: String, detail: String
    var clip: Clip?
}

@MainActor @Observable final class Model {
    private(set) var face = Face.idle
    private(set) var rows: [Clip] = []
    private(set) var selected: Data?
    private(set) var justCopied: Data?
    private(set) var justSent: Data?
    private(set) var arrivedID: Data?
    private(set) var thumbs: [Data: CGImage] = [:]
    private(set) var waiting: Set<Data> = []
    private(set) var devices: [(name: String, near: Bool)] = []
    private(set) var allowed = true
    private(set) var now = Date.now
    private(set) var scrollTo: Data?
    /// The version that is ready to start.
    private(set) var update: String?
    var query = "" {
        didSet {
            if query != oldValue {
                refresh(animated: false)  // typing is never made to wait for a movement
                select(rows.first?.id)
            }
        }
    }

    @ObservationIgnored var show:
        (Face, _ underIcon: Bool, _ animated: Bool, _ change: () -> Void) -> Void = {
            _, _, _, change in change()
        }
    @ObservationIgnored let link: Link
    @ObservationIgnored let clipboard: Clipboard
    @ObservationIgnored let updater = Updater()
    @ObservationIgnored private var history = History()
    /// Opened from the menu bar: then it hangs under the icon and leaves the notch alone.
    @ObservationIgnored private(set) var underIcon = false
    @ObservationIgnored private var open = false
    @ObservationIgnored private var shownHeight: CGFloat = 0
    @ObservationIgnored private var lostFocus = ContinuousClock.now - .seconds(9)
    @ObservationIgnored private var askAllow = false
    @ObservationIgnored private var news: News?
    /// The mouse is on the news: then it stays.
    @ObservationIgnored var reading = false

    init(link: Link, clipboard: Clipboard) {
        (self.link, self.clipboard) = (link, clipboard)
        link.changed = { [unowned self] in linkChanged() }
        link.arrived = { [unowned self] in arrived($0) }
        link.joined = { [unowned self] device in
            askAllow = !clipboard.allowed
            let n = link.devices.count
            tell(
                News(
                    title: "\(device.name) is connected",
                    detail: n == 1 ? "Copy here, paste there" : "Copy on one, paste on all \(n + 1)"
                ))
        }
        clipboard.copied = { [unowned self] body in
            let clip = Clip(body)
            add(clip)
            link.send(clip)
        }
        clipboard.tooBig = { [unowned self] in
            tell(News(title: "Too big to send", detail: "The limit is 64 MB"))
        }
        updater.found = { [unowned self] in looked($0, asked: $1) }
        linkChanged()
    }

    private func looked(_ answer: Updater.Answer, asked: Bool) {
        switch answer {
        case .ready(let version):
            update = version
            if open { return fit() }  // the list has a row for it
            tell(News(title: "Shlorp \(version) is ready", detail: "Click to update"))
        case .newest where asked:
            tell(News(title: "Shlorp \(Self.version)", detail: "You have the newest version"))
        case .failed where asked:
            tell(News(title: "Could not look for updates", detail: "Is this Mac online?"))
        default: break
        }
    }
    func installUpdate() {
        guard !updater.restart() else { return }
        update = nil
        tell(News(title: "The update did not work", detail: "Shlorp tries again later"))
    }
    func updated() {
        tell(News(title: "Shlorp \(Self.version)", detail: "Up to date"))
    }
    static let version =
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""
    static let isAlpha = version.contains("alpha")

    // MARK: copies

    private func arrived(_ clip: Clip) {
        clipboard.look()  // something copied here a moment ago must not be lost under this one
        arrivedID = clip.id
        add(clip)
        // it waited too long, or while something newer was copied
        guard history.clips.first?.id == clip.id, !clip.late else { return }
        clipboard.put(clip)
        if !open {
            tell(
                News(
                    title: clip.title,
                    detail: devices.count > 1
                        ? "Ready to paste, from \(clip.from ?? "")" : "Ready to paste", clip: clip))
        }
    }

    private func add(_ clip: Clip) {
        history.add(clip)
        if case .image(let data) = clip.body {
            Task {
                if let small = await Task.detached(
                    priority: .userInitiated, operation: { thumbnail(data) }
                ).value {
                    thumbs[clip.id] = small
                }
            }
        }
        let first = selected == rows.first?.id
        refresh()
        if first { selected = rows.first?.id }
        let ids = Set(history.clips.map(\.id))
        for id in thumbs.keys where !ids.contains(id) { thumbs[id] = nil }
        clipboard.tidy(keeping: ids)
        link.keepWaiting(history.clips)
    }

    private func refresh(animated: Bool = true) {
        now = .now
        rows = history.search(query)
        fit(animated: animated)
    }

    /// The list is as tall as what is in it, up to seven copies. Without the row beside the notch.
    var listHeight: CGFloat { min(368, wantedHeight) }
    var listScrolls: Bool { wantedHeight > 368 }
    private var wantedHeight: CGFloat {
        let todos = [!allowed, devices.isEmpty, update != nil].filter { $0 }.count
        let inside = rows.isEmpty ? (query.isEmpty ? 240 : 84) : 44 * rows.count + 16
        return CGFloat(40 + 44 * todos + inside)
    }
    private func fit(animated: Bool = true) {
        guard face == .list, listHeight != shownHeight else { return }
        shownHeight = listHeight
        show(.list, underIcon, animated) {}
    }

    /// With the keyboard it closes at once: the next key is Paste, and belongs to the app you were
    /// in.
    func copySelected(byKeyboard: Bool = false) {
        guard justCopied == nil, let clip = rows.first(where: { $0.id == selected }) else { return }
        clipboard.put(clip)
        if byKeyboard { return close(animated: false) }
        justCopied = clip.id
        Task {  // long enough to see it happened
            try? await Task.sleep(for: .milliseconds(320))
            justCopied = nil
            close()
        }
    }

    /// From the menu of a row: only there, and as a new copy, so it is on top on that device.
    func send(_ clip: Clip, to devices: [Device]) {
        link.send(Clip(clip.body), to: devices)
        justSent = clip.id
        Task {
            try? await Task.sleep(for: .seconds(1.2))
            if justSent == clip.id { justSent = nil }
        }
    }

    func clear() {
        history.clear()
        link.keepWaiting([])
        clipboard.tidy(keeping: [])
        thumbs = [:]
        refresh()
    }

    // MARK: moving around

    func select(_ id: Data?) { selected = id }
    func move(_ by: Int) {
        guard !rows.isEmpty else { return }
        let at = rows.firstIndex { $0.id == selected } ?? 0
        selected = rows[min(rows.count - 1, max(0, at + by))].id
        scrollTo = selected
    }

    func toggle(animated: Bool = true) {
        face == .list ? close(animated: animated) : openUp(animated: animated)
    }

    /// A click elsewhere closes the list. If that click was on our own menu bar icon, it must not
    /// open it again.
    func clickedElsewhere() {
        if open, face != .allow {
            lostFocus = .now
            close()
        }
    }
    func iconClicked() {
        guard lostFocus.duration(to: .now) > .milliseconds(300) else { return }
        face == .list && underIcon ? close() : openUp(underIcon: true)
    }
    func addDevice() {
        let place = underIcon
        close(animated: false)
        underIcon = place
        link.startPairing()
    }

    func openUp(underIcon: Bool = false, animated: Bool = true) {
        news = nil
        self.underIcon = underIcon
        link.check()
        allowed = clipboard.allowed
        (open, query, arrivedID, scrollTo) = (true, "", nil, nil)
        refresh()
        selected = rows.first?.id
        // opening the list always wins over a setup message that is still up
        link.pairing == .off ? update(animated: animated) : link.stopPairing()
    }

    func close(animated: Bool = true) {
        (open, askAllow, news, underIcon) = (false, false, nil, false)
        link.pairing == .off ? update(animated: animated) : link.stopPairing()
    }

    func allow() {
        clipboard.askOnce()
        NSWorkspace.shared.open(
            URL(
                string:
                    "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Pasteboard"
            )!)
        Task {  // the moment it is allowed, move on
            for _ in 0..<600 where !clipboard.allowed {
                try? await Task.sleep(for: .milliseconds(500))
            }
            allowed = clipboard.allowed
            fit()
            if allowed, askAllow {
                askAllow = false
                tell(News(title: "All set", detail: "Copy here, paste there"))
            }
        }
    }

    // MARK: what to show

    private func tell(_ n: News) {
        news = n
        reading = false
        update()
        NSAccessibility.post(
            element: NSApp as Any, notification: .announcementRequested,
            userInfo: [
                .announcement: "\(n.title). \(n.detail)",
                .priority: NSAccessibilityPriorityLevel.high.rawValue,
            ])
        Task {
            try? await Task.sleep(for: .seconds(3))
            while reading, news == n { try? await Task.sleep(for: .milliseconds(400)) }
            if news == n {
                news = nil
                update()
            }
        }
    }

    private func linkChanged() {
        devices = link.devices.map { ($0.name, link.isNear($0)) }
        waiting = Set(history.clips.filter(link.isWaiting).map(\.id))
        if link.pairing != .off { news = nil }
        update()
        fit()
    }

    private func update(animated: Bool = true) {
        let next: Face =
            switch link.pairing {
            case .looking: .looking(link.found, asking: nil)
            case .asking(let name): .looking(link.found, asking: name)
            case .code(let c, let agreed): .code(c, agreed: agreed)
            case .off:
                if let news {
                    .news(news)
                } else if askAllow {
                    .allow
                } else if open {
                    .list
                } else {
                    .idle
                }
            }
        guard next != face else { return }
        shownHeight = listHeight
        show(next, underIcon, animated) { face = next }
    }
}
