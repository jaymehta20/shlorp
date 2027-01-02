import AppKit
import Core
import Observation

/// What the notch is showing.
enum Face: Equatable {
    case idle, list, allow
    /// Something big is on its way, and the list is closed.
    case carrying
    case looking([Found], asking: String?)
    case code(String, agreed: Bool)
    case news(News)
    /// The very first copy, right after the first device: is that a phone?
    case first(phone: Bool)
}
/// What somebody who just connected their first device still has to see.
private enum Lesson { case copy, shortcut }
struct News: Equatable {
    let id = UUID()
    let title: String, detail: String
    var clip: Clip?
}

@MainActor @Observable final class Model {
    private(set) var face = Face.idle
    private(set) var rows: [Clip] = []
    private(set) var selected: Data?
    /// The selected copy, big.
    private(set) var peek: Peek?
    private(set) var justCopied: Data?
    /// A word on one row for a moment, such as Sent.
    private(set) var note: (id: Data, says: String)?
    private(set) var offers: [Data: Offer] = [:]
    /// How far something big is, and why one did not get here.
    private(set) var progress: [Data: Carried] = [:]
    private(set) var troubles: [Data: String] = [:]
    /// The name of what is on the clipboard and too big to send.
    private(set) var tooBig: String?
    private(set) var isReading = false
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
                if peek != nil { shownHeight = 0 }  // or the shape could stay as big as that
                (peek, browsing) = (nil, false)
                refresh(animated: false)  // typing is never made to wait for a movement
                select(rows.first?.id)
                query.isEmpty ? reader?.cancel() : readPictures()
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
    @ObservationIgnored let shelf: Shelf
    /// What was there before a restart is back, so from now on the disk follows the list.
    @ObservationIgnored private var isLoaded = false
    @ObservationIgnored private(set) var loading: Task<Void, Never>?
    /// Secrets and login codes: they leave by themselves, and never go on the disk.
    @ObservationIgnored private var brief: Set<Data> = []
    /// The arrow keys were used last, so Space does not belong to the search.
    @ObservationIgnored private var browsing = false
    /// Opened from the menu bar: then it hangs under the icon and leaves the notch alone.
    @ObservationIgnored private(set) var underIcon = false
    @ObservationIgnored private var isOpen = false
    /// "Add a device" was chosen, so setup may take the keyboard. By itself it never does.
    @ObservationIgnored private(set) var choseToAdd = false
    @ObservationIgnored private var shownHeight: CGFloat = 0
    @ObservationIgnored private var lostFocus = ContinuousClock.now - .seconds(9)
    @ObservationIgnored private var askAllow = false
    @ObservationIgnored private var news: News?
    @ObservationIgnored private var lesson: Lesson?
    /// The words in the pictures that were read.
    @ObservationIgnored private var words: [Data: String] = [:]
    @ObservationIgnored private var reader: Task<Void, Never>?
    @ObservationIgnored private var decoding: Task<CGImage?, Never>?
    @ObservationIgnored var forgetAfter = Duration.seconds(600)
    @ObservationIgnored private var carrySince = ContinuousClock.now
    /// Something big that is coming because somebody pressed Get in this list.
    @ObservationIgnored private var asked: Data?
    @ObservationIgnored var open: @MainActor (Offer) -> Void = { $0.open() }
    /// The mouse is on the news: then it stays.
    @ObservationIgnored var reading = false

    init(link: Link, clipboard: Clipboard, shelf: Shelf) {
        (self.link, self.clipboard, self.shelf) = (link, clipboard, shelf)
        link.changed = { [unowned self] in linkChanged() }
        link.arrived = { [unowned self] in arrived($0) }
        link.moved = { [unowned self] in moved() }
        link.ended = { [unowned self] in ended($0, $1) }
        link.joined = { [unowned self] device in
            askAllow = !clipboard.allowed
            let n = link.devices.count
            if n == 1 {
                lesson = .copy  // it says who is connected
                if !askAllow { return update() }
            }
            tell(
                News(
                    title: "\(device.name) is connected",
                    detail: n == 1 ? "Copy here, paste there" : "Copy on one, paste on all \(n + 1)"
                ))
        }
        clipboard.copied = { [unowned self] in copied($0, from: $1) }
        clipboard.tooBig = { [unowned self] in  // the list says so: a copy is not always to send
            guard tooBig != $0 else { return }
            tooBig = $0
            fit()
        }
        updater.found = { [unowned self] in looked($0, asked: $1) }
        linkChanged()
        loading = Task {
            let old = await shelf.load()
            history.add(old: old)
            let queued = await shelf.waiting()
            isLoaded = true
            link.restore(queued, from: old)
            refresh()
            if selected == nil { selected = rows.first?.id }
            tidy()
            for clip in old { await furnish(clip) }
        }
    }

    private func looked(_ answer: Updater.Answer, asked: Bool) {
        switch answer {
        case .ready(let version):
            let news = update == nil || asked
            update = version
            if isOpen { return fit() }  // the list has a row for it
            guard news else { return }  // you know that one waits
            tell(News(title: "Shlorp \(version) is ready", detail: "Click to update"))
        case .newest where asked:
            tell(News(title: "Shlorp \(Self.version)", detail: "You have the newest version"))
        case .stuck(let version) where asked:
            tell(
                News(
                    title: "Shlorp \(version) cannot install here",
                    detail: "Move Shlorp to your Applications folder"))
        case .failed where asked:
            tell(News(title: "Could not look for updates", detail: "Is this Mac online?"))
        default: break
        }
    }
    func checkForUpdates() {
        tell(News(title: "Looking for updates", detail: "One moment"))
        updater.check(asked: true)
    }
    func installUpdate() {
        let isIn = updater.swap()
        if isIn, updater.relaunch() { return }
        update = nil
        tell(
            isIn
                ? News(title: "Shlorp is updated", detail: "Quit it and open it again")
                : News(title: "The update did not work", detail: "Shlorp tries again later"))
    }
    func updated() {
        tell(News(title: "Shlorp \(Self.version)", detail: "Up to date"))
    }
    func undone() {
        tell(News(title: "The update did not work", detail: "Shlorp \(Self.version) is back"))
    }
    static let version =
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""
    static let isAlpha = version.contains("alpha")

    // MARK: copies

    private func copied(_ body: Clip.Body, from source: Big? = nil) {
        var clip = Clip(body.clean)
        clip.source = source
        add(clip)
        guard clip.look != .secret else { return }
        link.send(clip)
        if lesson == .copy, let first = link.devices.first {
            lesson = .shortcut
            guard !isOpen else { return }
            let isOffered = isBig(clip) || clip.source != nil
            tell(
                News(
                    title: clip.title,
                    detail: (!link.isNear(first)
                        ? "Waiting for " : isOffered ? "Now get it on " : "Sent to ") + first.name
                ))
        }
    }
    /// For who cannot think of anything to copy.
    func copyExample() {
        let example = Clip.Body.text(Self.example)
        clipboard.put(Clip(example))
        copied(example)
    }
    static let example = "Who’s a good dog?"
    func skipLesson() {
        lesson = nil
        tell(Self.ready)
    }
    private static let ready = News(
        title: "You’re all set", detail: "⌃⌘V shows everything you copied")

    private func arrived(_ clip: Clip) {
        clipboard.look()  // something copied here a moment ago must not be lost under this one
        arrivedID = clip.id
        add(clip)
        if case .big(let big) = clip.body {
            // who copies a file often only moves it, so that is no news
            guard clip.isMeant else { return }
            link.get(clip, into: Saved.downloads)
            guard !isOpen, !clip.late else { return }
            let size = big.size.formatted(.byteCount(style: .file))
            return tell(
                News(
                    title: clip.title, detail: "\(size) from \(clip.from ?? "") is coming",
                    clip: clip))
        }
        // it waited too long, or while something newer was copied
        guard history.clips.first?.id == clip.id, !clip.late else { return }
        clipboard.put(clip)
        if !isOpen {
            tell(
                News(
                    title: clip.title,
                    detail: devices.count > 1
                        ? "Ready to paste, from \(clip.from ?? "")" : "Ready to paste", clip: clip))
        }
    }

    private func get(_ clip: Clip) {
        troubles[clip.id] = nil
        asked = clip.id
        link.get(clip, into: Saved.downloads)
    }
    private func moved() {
        if progress.isEmpty { carrySince = .now }
        let next: [Data: Carried] = history.clips.reduce(into: [:]) {
            $0[$1.id] = link.progress(of: $1.id)
        }
        if next != progress { progress = next }
        update()
    }
    private func ended(_ id: Data, _ how: Ended) {
        progress[id] = nil
        defer { update() }
        guard let clip = history.clips.first(where: { $0.id == id }),
            case .big(var big) = clip.body
        else { return }
        switch how {
        case .here(let urls):
            big.urls = urls
            history.replace(id, .big(big))
            refresh()
            guard let now = history.clips.first(where: { $0.id == id }) else { return }
            // unless something was copied while it came
            let isNewest = history.clips.first?.id == id
            if isNewest { clipboard.put(now) }
            if isOpen, isNewest, asked == id, selected == id, peek == nil {
                closeSoon(id)  // that was Enter, and now it can be pasted
            } else if !isOpen {
                tell(
                    News(
                        title: now.title,
                        detail: isNewest ? "Ready to paste" : "Saved in Downloads", clip: now))
            }
        case .sent: say("Sent", on: id)
        case .stopped: break
        case .gone: troubles[id] = "Not there any more"
        case .noRoom: troubles[id] = "Not enough room"
        case .failed: troubles[id] = "Could not be saved"
        }
        if let trouble = troubles[id] {
            if isOpen {
                announce("\(clip.title). \(trouble)")
            } else {
                tell(News(title: clip.title, detail: trouble))
            }
        }
    }

    private func add(_ clip: Clip) {
        history.add(clip)
        Task { await furnish(clip) }
        if clip.look == .secret || clip.byPhone && clip.isCode {
            brief.insert(clip.id)
            Task {
                try? await Task.sleep(for: forgetAfter)
                remove(clip.id)
            }
        }
        let first = selected == rows.first?.id && peek == nil
        refresh()
        if first { selected = rows.first?.id }
        tidy()
    }
    /// What a row shows besides the title.
    private func furnish(_ clip: Clip) async {
        let (thumb, offer) = await Task.detached(priority: .userInitiated) {
            if case .image(let data) = clip.body {
                (thumbnail(data), Offer?.none)
            } else {
                (nil, Offer.find(in: clip))
            }
        }.value
        guard history.clips.contains(where: { $0.id == clip.id }) else { return }
        thumbs[clip.id] = thumb
        offers[clip.id] = offer
    }
    /// What is not in the history any more leaves nothing behind.
    private func tidy() {
        let ids = Set(history.clips.map(\.id))
        brief.formIntersection(ids)
        if isLoaded { shelf.keep(stored, link.circle.me) }
        thumbs = thumbs.filter { ids.contains($0.key) }
        offers = offers.filter { ids.contains($0.key) }
        words = words.filter { ids.contains($0.key) }
        troubles = troubles.filter { ids.contains($0.key) }
        clipboard.tidy(keeping: ids)
        link.keepWaiting(history.clips)
        keepQueue()
    }
    /// What goes on the disk.
    private var stored: [Clip] {
        history.clips.filter {
            if case .big = $0.body { false } else { !brief.contains($0.id) }
        }
    }
    private func keepQueue() {
        if isLoaded { shelf.keep(waiting: link.queued(of: stored), link.circle.me) }
    }
    /// Only from this list. What the clipboard has stays there.
    func remove(_ id: Data) {
        let at = rows.firstIndex { $0.id == id }
        link.stop(id)
        history.remove(id)
        refresh()
        if selected == id { selected = rows.isEmpty ? nil : rows[min(at ?? 0, rows.count - 1)].id }
        if peek != nil { look() }
        tidy()
    }
    func removeSelected() { if let selected { remove(selected) } }

    private func refresh(animated: Bool = true) {
        now = .now
        rows = history.search(query, inside: words)
        fit(animated: animated)
    }

    /// The list is as tall as what is in it, up to seven copies. Without the row beside the notch.
    var listHeight: CGFloat { min(368, wantedHeight) }
    var listScrolls: Bool { wantedHeight > 368 }
    private var wantedHeight: CGFloat {
        let todos = [!allowed, devices.isEmpty, update != nil].filter { $0 }.count
        let line = showsTooBig ? 44 : 0
        let inside = rows.isEmpty ? (query.isEmpty ? 240 : 84) : 44 * rows.count + 16
        return CGFloat(40 + 44 * todos + line + inside)
    }
    var showsTooBig: Bool { tooBig != nil && query.isEmpty }
    private func fit(animated: Bool = true) {
        guard face == .list, peek == nil, listHeight != shownHeight else { return }
        shownHeight = listHeight
        show(.list, underIcon, animated) {}
    }

    /// With the keyboard it closes at once: the next key is Paste, and belongs to the app you were
    /// in.
    func copySelected(byKeyboard: Bool = false) {
        guard justCopied == nil, let clip = rows.first(where: { $0.id == selected }) else { return }
        if isFar(clip) {
            if offer(for: clip.id) == .get { get(clip) }
            return
        }
        clipboard.put(clip)
        if byKeyboard { return close(animated: false) }
        closeSoon(clip.id)
    }
    /// Long enough to see it happened.
    private func closeSoon(_ id: Data) {
        justCopied = id
        Task {
            try? await Task.sleep(for: .milliseconds(320))
            guard justCopied == id else { return }  // the list was opened again meanwhile
            justCopied = nil
            if isOpen { close() }
        }
    }

    /// Somebody wants it there: as a new copy, so it is on top on that device.
    func send(_ clip: Clip, to devices: [Device]) {
        let again = clip.again
        guard isBig(clip) else {
            link.send(again, to: devices)
            return say("Sent", on: clip.id)
        }
        // the row shows how far it is, and the end of that says Sent
        history.rename(clip.id, to: again.id)
        offers[again.id] = offers[clip.id]
        if selected == clip.id { selected = again.id }
        refresh()
        link.send(again, to: devices)
    }
    private func say(_ what: String, on id: Data) {
        note = (id, what)
        announce(what)
        Task {
            try? await Task.sleep(for: .seconds(1.2))
            if note?.id == id { note = nil }
        }
    }

    private func isBig(_ clip: Clip) -> Bool { if case .big = clip.body { true } else { false } }
    /// Big, and not on this Mac.
    func isFar(_ clip: Clip) -> Bool {
        if case .big(let big) = clip.body { big.urls.isEmpty } else { false }
    }
    func offer(for id: Data) -> Offer? {
        if let clip = history.clips.first(where: { $0.id == id }), case .big(let big) = clip.body {
            if progress[id] != nil { return .stop }
            if big.urls.isEmpty { return link.canGet(id) ? .get : nil }
            if clip.from != nil { return .show(big.urls) }
        }
        let offer = offers[id]
        return offer == .send && devices.isEmpty ? nil : offer
    }
    /// Does what the button of a copy says, or of the selected one.
    func takeOffer(of clip: Clip? = nil) {
        guard let clip = clip ?? rows.first(where: { $0.id == selected }),
            let offer = offer(for: clip.id)
        else { return }
        if offer == .get { return get(clip) }
        if offer == .stop { return link.stop(clip.id) }
        if offer == .send { return send(clip, to: link.devices.filter { !$0.muted }) }
        close(animated: false)
        open(offer)
    }

    func clear() {
        progress.keys.forEach(link.stop)
        history.clear()
        refresh()
        stopLooking()
        tidy()
    }

    // MARK: looking closer

    /// Space: true when it was not meant for the search.
    func space() -> Bool {
        guard peek != nil || query.isEmpty || browsing, !rows.isEmpty else { return false }
        peek == nil ? look() : stopLooking()
        return true
    }
    func look() {
        guard let clip = rows.first(where: { $0.id == selected }) else { return stopLooking() }
        var next = Peek(clip)
        decoding?.cancel()
        if case .image(let data) = clip.body {
            next.what = .picture(thumbs[clip.id])  // the small one, until the big one is ready
            let work = Task.detached(priority: .userInitiated) { () -> CGImage? in
                // one that the arrows only pass by is not decoded
                try? await Task.sleep(for: .milliseconds(60))
                return Task.isCancelled ? nil : thumbnail(data, most: Int(Peek.width * 2))
            }
            decoding = work
            Task {
                if let big = await work.value, peek?.clip.id == clip.id {
                    peek?.what = .picture(big)
                }
            }
        }
        show(.list, underIcon, true) { peek = next }
    }
    func stopLooking() {
        guard peek != nil else { return }
        shownHeight = listHeight
        show(.list, underIcon, true) { peek = nil }
    }

    // MARK: words in pictures

    /// Only when somebody searches, and every picture once.
    private func readPictures() {
        let unread = pictures.filter { words[$0.id] == nil }
        guard reader == nil, !unread.isEmpty else { return }
        isReading = true
        reader = Task {
            for await (id, text) in Reader.words(in: unread) {
                words[id] = text
                refresh(animated: false)
                if selected == nil { selected = rows.first?.id }
            }
            // one that breaks the reader is not tried again
            if !Task.isCancelled { for p in unread where words[p.id] == nil { words[p.id] = "" } }
            (reader, isReading) = (nil, false)
            if !query.isEmpty { readPictures() }  // more came in, or somebody searches again
        }
    }
    private var pictures: [(id: Data, picture: Data)] {
        history.clips.compactMap { if case .image(let d) = $0.body { ($0.id, d) } else { nil } }
    }
    static let reading = "Reading"
    func copyWords(in clip: Clip) {
        Task {
            if words[clip.id] == nil {
                note = (clip.id, Self.reading)
                announce(Self.reading)
                for await (id, text) in Reader.words(in: pictures.filter({ $0.id == clip.id })) {
                    words[id] = text
                }
            }
            guard let text = words[clip.id], !text.isEmpty else {
                return say("No text", on: clip.id)
            }
            clipboard.put(Clip(.text(text)))
            copied(.text(text))
            say("Copied", on: clip.id)
        }
    }

    // MARK: moving around

    func select(_ id: Data?) { selected = id }
    func move(_ by: Int) {
        guard !rows.isEmpty else { return }
        browsing = true
        let at = rows.firstIndex { $0.id == selected } ?? 0
        selected = rows[min(rows.count - 1, max(0, at + by))].id
        scrollTo = selected
        if let clip = rows.first(where: { $0.id == selected }) { announce(clip.title) }
        if peek != nil { look() }
    }

    func toggle(animated: Bool = true) {
        face == .list ? close(animated: animated) : openUp(animated: animated)
    }

    /// A click elsewhere closes the list. If that click was on our own menu bar icon, it must not
    /// open it again.
    func clickedElsewhere() {
        if isOpen, face != .allow {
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
        choseToAdd = true
        link.startPairing()
    }

    func openUp(underIcon: Bool = false, animated: Bool = true) {
        news = nil
        if lesson == .copy { lesson = .shortcut }
        self.underIcon = underIcon
        link.check()
        allowed = clipboard.allowed
        (isOpen, query, arrivedID, scrollTo) = (true, "", nil, nil)
        if peek != nil { shownHeight = 0 }
        (peek, browsing, asked, justCopied) = (nil, false, nil, nil)
        refresh()
        selected = rows.first?.id
        // opening the list always wins over a setup message that is still up
        link.pairing == .off ? update(animated: animated) : link.stopPairing()
    }

    func close(animated: Bool = true) {
        (isOpen, askAllow, news, underIcon) = (false, false, nil, false)
        if lesson == .copy { lesson = .shortcut }  // not allowed to see one
        reader?.cancel()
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
                if lesson == .copy { return update() }
                tell(News(title: "All set", detail: "Copy here, paste there"))
            }
        }
    }

    // MARK: what to show

    private func tell(_ n: News) {
        news = n
        reading = false
        update()
        announce("\(n.title). \(n.detail)")
        Task {
            try? await Task.sleep(for: .seconds(3))
            while reading, news == n { try? await Task.sleep(for: .milliseconds(400)) }
            guard news == n else { return }
            if lesson == .shortcut, n.clip != nil {  // the first one that came back
                lesson = nil
                return tell(Self.ready)
            }
            news = nil
            update()
        }
    }

    private func announce(_ words: String) {
        NSAccessibility.post(
            element: NSApp as Any, notification: .announcementRequested,
            userInfo: [
                .announcement: words, .priority: NSAccessibilityPriorityLevel.high.rawValue,
            ])
    }

    private func linkChanged() {
        devices = link.devices.map { ($0.name, link.isNear($0)) }
        waiting = Set(history.clips.filter(link.isWaiting).map(\.id))
        keepQueue()
        if link.pairing != .off { news = nil }
        update()
        fit()
    }

    private func update(animated: Bool = true) {
        if link.pairing == .off { choseToAdd = false }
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
                } else if isOpen {
                    .list
                } else if lesson == .copy, let device = link.devices.first {
                    .first(phone: device.kind.isPhone)
                } else if !progress.isEmpty, carrySince < .now - .seconds(1.5) {
                    .carrying
                } else {
                    .idle
                }
            }
        guard next != face else { return }
        shownHeight = listHeight
        show(next, underIcon, animated) { (face, peek) = (next, nil) }
    }
}
