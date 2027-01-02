import Core
import SwiftUI

/// Everything inside the black shape. Sizes are fixed per face, so the shape knows where to grow
/// before it is drawn.
struct NotchView: View {
    let model: Model
    let notch: CGSize
    /// There is a camera in the middle.
    let isReal: Bool
    let menu: (NSView) -> Void

    /// The top row sits beside the notch, or simply on top when there is none.
    static func head(_ notch: CGSize) -> CGFloat { max(40, notch.height + 4) }

    static func size(_ model: Model, _ face: Face, notch: CGSize) -> CGSize {
        switch face {
        case .idle: notch
        case .carrying: CGSize(width: notch.width + 84, height: notch.height)
        case .news: CGSize(width: max(330, notch.width + 130), height: notch.height + 62)
        case .list:
            if let peek = model.peek {
                CGSize(width: Peek.width, height: head(notch) + peek.height)
            } else {
                CGSize(width: max(400, notch.width + 210), height: head(notch) + model.listHeight)
            }
        case .looking(let found, _):
            CGSize(
                width: 340,
                height: notch.height
                    + (found.isEmpty ? 354 : 152 + 50 * CGFloat(min(found.count, 5))))
        case .first: CGSize(width: 340, height: notch.height + 268)
        case .code: CGSize(width: 340, height: notch.height + 188)
        case .allow: CGSize(width: 340, height: notch.height + 236)
        }
    }

    var body: some View {
        let size = Self.size(model, model.face, notch: notch)
        ZStack(alignment: .top) {
            Group {
                switch model.face {
                case .idle:
                    Color.clear.contentShape(Rectangle()).onTapGesture { model.openUp() }
                        .accessibilityHidden(true)
                case .carrying: CarryingView(model: model, room: isReal ? notch.width : 0)
                case .news(let n):
                    NewsView(model: model, news: n).onHover { model.reading = $0 }.id(n.id)
                case .list: ListView(model: model, notch: notch, menu: menu)
                case .looking(let found, let asking):
                    Ask(
                        title: found.isEmpty
                            ? model.devices.isEmpty
                                ? "Now get it on your phone" : "Open Shlorp on your other device"
                            : found.count == 1 ? "Is this yours?" : "Which one is yours?",
                        text: asking != nil
                            ? "Now open Add a device there"
                            : found.isEmpty
                                ? model.devices.isEmpty
                                    ? "Point its camera here, on the same Wi-Fi."
                                    : "It shows up here on the same Wi-Fi."
                                : model.link.unanswered
                                    ? "No answer. Try from that device."
                                    : "Found on your Wi-Fi"
                    ) {
                        Choice(asking == nil ? "Not now" : "Cancel") { model.close() }
                    } middle: {
                        // shortcut: the first five, scroll if anyone ever has more new devices at
                        // once
                        VStack(spacing: 6) {
                            ForEach(found.prefix(5)) { f in
                                Pick(
                                    icon: f.kind.isPhone ? .phone : .laptop, name: f.name,
                                    how: f.name == asking ? "Waiting" : "Connect",
                                    waits: f.name == asking
                                ) { model.link.pair(with: f) }
                            }
                        }.padding(.top, found.isEmpty ? 0 : 10)
                        if found.isEmpty { Address() }
                    }
                case .first(let phone):
                    Ask(
                        title: "Copy something on this Mac",
                        text: "Then look at your \(phone ? "phone" : "other computer").", dog: true
                    ) {
                        Choice("Skip") { model.skipLesson() }
                    } middle: {
                        Pick(name: Model.example, how: "Copy") { model.copyExample() }
                            .padding(.top, 9)
                    }
                case .allow:
                    Ask(
                        title: "Let Shlorp see what you copy",
                        text:
                            "In Settings, set Shlorp to Allow. macOS asks this for every clipboard app.",
                        dog: true
                    ) {
                        Choice("Not now") { model.close() }
                        Choice("Open Settings", main: true) { model.allow() }
                    }
                case .code(let code, let agreed):
                    Ask(title: "Same number on both?") {
                        if agreed {
                            Text("Now press Connect there").font(.shlorp(14)).foregroundStyle(
                                Color.soft
                            ).frame(height: 36)
                        } else {
                            Choice("No") { model.close() }
                            Choice("Connect", main: true) { model.link.confirm() }
                        }
                    } middle: {
                        Text(code.prefix(3) + " " + code.suffix(3)).font(.shlorp(46, 500)).tracking(
                            -1
                        ).padding(.vertical, 6)
                            .accessibilityLabel(code.map(String.init).joined(separator: " "))
                    }
                }
            }
            .padding(.top, [.idle, .list, .carrying].contains(model.face) ? 0 : notch.height)
            .frame(
                width: size.width,
                height: size.height, alignment: .top
            )
            .transition(
                .asymmetric(
                    insertion: .modifier(active: Fog(on: true), identity: Fog(on: false)),
                    removal: .opacity))
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
        .foregroundStyle(.white)
        .environment(\.colorScheme, .dark)
    }
}

private struct Fog: ViewModifier {
    let on: Bool
    func body(content: Content) -> some View {
        content.opacity(on ? 0 : 1).blur(radius: on ? 4 : 0)
    }
}

/// The husky. Pixels stay sharp: 32 of them, at 32 or 64 points.
struct Husky: View {
    var size: CGFloat = 32
    @State private var blink = false
    static let open = NSImage.bundled("dog"), shut = NSImage.bundled("dog-blink")
    var body: some View {
        Image(nsImage: blink ? Self.shut : Self.open).resizable().interpolation(.none).frame(
            width: size, height: size
        ).accessibilityHidden(true)
            .task {
                while !Task.isCancelled, !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion
                {
                    try? await Task.sleep(
                        for: .milliseconds(blink ? 130 : 900 + .random(in: 0...2600)))
                    blink.toggle()
                }
            }
    }
}

private struct NewsView: View {
    let model: Model, news: News
    var body: some View {
        HStack(spacing: 12) {
            Button {
                model.openUp()
            } label: {
                HStack(spacing: 12) {
                    Husky()
                    VStack(alignment: .leading, spacing: 1) {
                        Text(news.title).font(.shlorp(14, 600)).lineLimit(1)
                        Text(news.detail).font(.shlorp(12.5)).foregroundStyle(Color.soft)
                            .lineLimit(1)
                    }
                    Spacer(minLength: 0)
                }.contentShape(Rectangle())
            }.buttonStyle(.plain)
            if let clip = news.clip {
                let thumb = model.thumbs[clip.id]
                if thumb != nil || clip.isColor {
                    Glyph(look: clip.look, thumb: thumb)
                } else if let offer = model.offer(for: clip.id), offer != .send {
                    Button {
                        model.takeOffer(of: clip)
                    } label: {
                        Text(offer.name).font(.shlorp(13, 500)).foregroundStyle(Color.green)
                            .padding(.horizontal, 12).frame(height: 30).background(
                                .white.opacity(0.1), in: .rect(cornerRadius: 9, style: .continuous))
                    }.buttonStyle(Press())
                }
            }
        }
        .padding(.horizontal, 18).padding(.top, 6).frame(maxHeight: .infinity, alignment: .top)
    }
}

/// On both sides of the camera: what is on its way, and how far.
private struct CarryingView: View {
    let model: Model
    /// For the camera.
    let room: CGFloat
    var body: some View {
        // the one that takes longest
        let (id, p) = model.progress.min { $0.value.part < $1.value.part } ?? (Data(), nil)
        HStack(spacing: 8) {
            Icon.file.view(15).foregroundStyle(Color(white: 0.78)).frame(width: 26)
            if room > 0 {
                Spacer(minLength: room)
            } else {
                Text(model.rows.first { $0.id == id }?.title ?? "").font(.shlorp(12.5))
                    .lineLimit(1).truncationMode(.middle).frame(maxWidth: .infinity)
            }
            ZStack {
                Circle().stroke(.white.opacity(0.2), lineWidth: 2.5)
                Circle().trim(from: 0, to: max(0.03, p?.part ?? 0))
                    .stroke(Color.green, style: .init(lineWidth: 2.5, lineCap: .round))
                    .rotationEffect(.degrees(-90))
                    .animation(.linear(duration: 0.15), value: p?.part)
            }.frame(width: 14, height: 14).frame(width: 26).opacity(p?.waits == true ? 0.5 : 1)
        }
        .padding(.horizontal, 7).frame(maxHeight: .infinity)
        .contentShape(Rectangle()).onTapGesture { model.openUp() }
        .accessibilityElement().accessibilityLabel("On its way")
        .accessibilityValue("\(Int((p?.part ?? 0) * 100)) %")
    }
}

extension Carried {
    /// "1.2 of 4.2 GB · 12 s left"
    var words: String {
        let size = { (n: Int) in n.formatted(.byteCount(style: .file)) }
        let (here, all) = (size(done).split(separator: " "), size(total).split(separator: " "))
        let far = "\(here.last == all.last ? String(here[0]) : size(done)) of \(size(total))"
        if waits { return far + " · waiting" }
        guard let left else { return far }
        let s = Int(left) + 1
        return far
            + (s < 60
                ? " · \(s) s left"
                : s < 3600
                    ? " · \((s + 59) / 60) min left" : " · \(s / 3600) h \(s % 3600 / 60) min left")
    }
}

extension Clip { fileprivate var isColor: Bool { if case .color = look { true } else { false } } }

private struct Glyph: View {
    let look: Clip.Look, thumb: CGImage?
    var body: some View {
        let shape = RoundedRectangle(cornerRadius: 8, style: .continuous)
        Group {
            switch look {
            case .color(let rgb): shape.fill(Color(rgb: rgb))
            case .image:
                if let thumb {
                    Image(decorative: thumb, scale: 2).resizable().scaledToFill()
                } else {
                    shape.fill(.white.opacity(0.1))
                }
            case .text: icon(.text)
            case .link: icon(.link)
            case .code: icon(.code)
            case .file: icon(.file)
            case .secret: icon(.lock)
            }
        }
        .frame(width: 28, height: 28).clipShape(shape).overlay(
            shape.strokeBorder(.white.opacity(0.08)))
    }
    private func icon(_ i: Icon) -> some View {
        i.view().foregroundStyle(Color(white: 0.78)).frame(width: 28, height: 28).background(
            .white.opacity(0.1))
    }
}

private struct ListView: View {
    @Bindable var model: Model
    let notch: CGSize
    let menu: (NSView) -> Void
    @FocusState private var searching: Bool
    private var lessMotion: Bool { NSWorkspace.shared.accessibilityDisplayShouldReduceMotion }

    var body: some View {
        VStack(spacing: 0) {
            HStack {  // either side of the notch
                ViewThatFits(in: .horizontal) {
                    Text(status)
                    Text(model.devices.count == 1 && !model.devices[0].near ? "Away" : status)
                }
                .font(.shlorp(12, 500)).foregroundStyle(Color.soft).lineLimit(1).frame(
                    maxWidth: notch.width == 0 ? 280 : 88, alignment: .leading)
                Spacer()
                if Model.isAlpha {
                    Text("Alpha").font(.shlorp(12, 500)).foregroundStyle(Color.soft)
                }
                GearButton(menu: menu).frame(width: 30, height: 30)
            }
            .padding(.leading, 18).padding(.trailing, 9).frame(height: NotchView.head(notch))

            // it stays there under a copy that is shown big, with the keyboard and its place
            ZStack(alignment: .top) {
                VStack(spacing: 0) { content }
                    .opacity(model.peek == nil ? 1 : 0)
                    .allowsHitTesting(model.peek == nil)
                    .accessibilityHidden(model.peek != nil)
                if let peek = model.peek {
                    PeekView(
                        peek: peek, age: age(peek.clip.date), copy: { model.copySelected() },
                        close: model.stopLooking
                    ).frame(height: peek.height).id(peek.clip.id).transition(.opacity)
                }
            }
        }
        .onAppear { searching = true }
    }

    @ViewBuilder private var content: some View {
        HStack(spacing: 10) {
            Icon.search.view().foregroundStyle(Color.soft)
            TextField("", text: $model.query)
                .textFieldStyle(.plain).font(.shlorp(17)).focused($searching)
                .accessibilityLabel("Search copies")
                .overlay(alignment: .leading) {
                    if model.query.isEmpty {
                        Text("Search").font(.shlorp(17)).foregroundStyle(Color(white: 0.55))
                            .allowsHitTesting(false).accessibilityHidden(true)
                    }
                }
        }
        .padding(.horizontal, 19).frame(height: 40)

        if !model.allowed { todo("Shlorp can’t see what you copy", "Allow") { model.allow() } }
        if model.devices.isEmpty {
            todo("Get copies from your other devices", "Add") { model.addDevice() }
        }
        if let v = model.update {
            todo("Shlorp \(v) is ready", "Restart") { model.installUpdate() }
        }
        if model.showsTooBig, let name = model.tooBig { tooBig(name) }
        if model.rows.isEmpty { empty } else { list }
    }

    private func todo(_ what: String, _ how: String, act: @escaping () -> Void) -> some View {
        Button(action: act) {
            HStack {
                Text(what).font(.shlorp(13))
                Spacer()
                Text(how).font(.shlorp(13, 500)).foregroundStyle(Color.green)
            }
            .padding(.horizontal, 12).frame(height: 38).background(
                .white.opacity(0.1), in: .rect(cornerRadius: 11, style: .continuous))
        }.buttonStyle(Press()).padding(.horizontal, 7).padding(.vertical, 3)
    }

    /// Looks like a copy, but quieter: it is on the clipboard and goes nowhere.
    private func tooBig(_ name: String) -> some View {
        HStack(spacing: 11) {
            Glyph(look: name == "Photo" ? .image : name == "Text" ? .text : .file, thumb: nil)
            Text(name).font(.shlorp(14)).lineLimit(1).truncationMode(.middle)
            Spacer(minLength: 0)
            Text("Too big, stays here").font(.shlorp(12)).fixedSize()
        }
        .foregroundStyle(Color.soft).padding(.horizontal, 18).frame(height: 44)
        .accessibilityElement(children: .combine)
    }

    private var status: String {
        if model.devices.isEmpty { return "Only this Mac" }
        let near = model.devices.filter(\.near)
        if model.devices.count == 1 {
            return near.isEmpty ? "\(model.devices[0].name) is away" : model.devices[0].name
        }
        return near.isEmpty
            ? "All away"
            : near.count == model.devices.count
                ? "\(near.count) devices" : "\(near.count) of \(model.devices.count) near"
    }

    private var list: some View {
        ScrollViewReader { reader in
            ScrollView {
                LazyVStack(spacing: 0) {
                    ForEach(model.rows) { clip in
                        Row(
                            clip: clip, thumb: model.thumbs[clip.id],
                            selected: clip.id == model.selected,
                            done: clip.id == model.justCopied
                                ? "Copied"
                                : clip.id == model.note?.id && !model.waiting.contains(clip.id)
                                    ? model.note?.says : nil,
                            waiting: model.waiting.contains(clip.id),
                            progress: model.progress[clip.id],
                            trouble: model.troubles[clip.id], isFar: model.isFar(clip),
                            age: age(clip.date),
                            offer: clip.id == model.selected
                                ? model.offer(for: clip.id)?.name : nil,
                            action: model.offer(for: clip.id)?.name,
                            take: { model.takeOffer(of: clip) }
                        )
                        .equatable()
                        .onHover { if $0, Mouse.moved { model.select(clip.id) } }
                        .onTapGesture {
                            model.select(clip.id)
                            model.copySelected()
                        }
                        .help(clip.title)
                        .contextMenu {
                            let all = model.link.devices
                            if let offer = model.offer(for: clip.id), offer != .send {
                                Button(offer.name) { model.takeOffer(of: clip) }
                            }
                            Button("Look closer") {
                                model.select(clip.id)
                                model.look()
                            }
                            if clip.look == .image {
                                Button("Copy the text in it") { model.copyWords(in: clip) }
                            }
                            ForEach(all) { d in
                                Button("Send to \(d.name)") { model.send(clip, to: [d]) }
                            }
                            if all.count > 1 {
                                Button("Send to all devices") { model.send(clip, to: all) }
                            }
                            Divider()
                            Button("Delete") { model.remove(clip.id) }
                        }
                        .transition(
                            clip.id == model.arrivedID && !lessMotion
                                ? .opacity.combined(with: .offset(y: -12)) : .identity)
                    }
                }
                .padding(.horizontal, 7).padding(.top, 4).padding(
                    .bottom, model.listScrolls ? 24 : 12
                )
                .animation(
                    lessMotion ? nil : .timingCurve(0.23, 1, 0.32, 1, duration: 0.28),
                    value: model.arrivedID)
            }
            .scrollIndicators(.never)
            .mask(
                LinearGradient(
                    stops: [
                        .init(color: .black, location: 0.88),
                        .init(color: model.listScrolls ? .clear : .black, location: 1),
                    ], startPoint: .top, endPoint: .bottom)
            )
            // instant: this happens all day long
            .onChange(of: model.scrollTo) { _, id in reader.scrollTo(id) }
        }
    }

    private var empty: some View {
        VStack(spacing: 3) {
            if model.query.isEmpty {
                Husky(size: 64).padding(.bottom, 9)
                Text("Nothing here yet").font(.shlorp(15, 600))
                Text("What you copy shows up here").font(.shlorp(13)).foregroundStyle(Color.soft)
            } else {
                Text(model.isReading ? "Looking in your pictures" : "Nothing found")
                    .font(.shlorp(15, 600))
            }
        }.frame(maxWidth: .infinity, maxHeight: .infinity)
            .padding(.bottom, model.query.isEmpty ? 26 : 12)
    }

    private func age(_ date: Date) -> String {
        let s = Int(model.now.timeIntervalSince(date))
        return s < 60
            ? "now" : s < 3600 ? "\(s / 60)m" : s < 86400 ? "\(s / 3600)h" : "\(s / 86400)d"
    }
}

/// Rows sliding under a still mouse must not steal the selection from the arrow keys.
@MainActor private enum Mouse {
    static var last = NSPoint.zero
    static var moved: Bool {
        let p = NSEvent.mouseLocation
        defer { last = p }
        return p != last
    }
}

private struct Row: View, Equatable {
    let clip: Clip, thumb: CGImage?
    let selected: Bool, done: String?, waiting: Bool
    let progress: Carried?, trouble: String?, isFar: Bool, age: String
    let offer: String?, action: String?, take: () -> Void
    nonisolated static func == (a: Row, b: Row) -> Bool {
        a.clip.id == b.clip.id && a.thumb === b.thumb && a.selected == b.selected
            && a.done == b.done && a.waiting == b.waiting && a.age == b.age
            && a.offer == b.offer && a.progress == b.progress && a.trouble == b.trouble
            && a.isFar == b.isFar && a.action == b.action
    }
    var body: some View {
        HStack(spacing: 11) {
            Glyph(look: clip.look, thumb: thumb)
            Text(clip.title).font(.shlorp(14)).lineLimit(1)
            Spacer(minLength: 0)
            Group {
                if let done {
                    HStack(spacing: 5) {
                        if done != Model.reading { Icon.check.view(14) }
                        Text(done)
                    }
                } else if let progress {
                    HStack(spacing: 14) {
                        Text(
                            selected ? progress.words : "\(Int(progress.part * 100))%"
                        ).monospacedDigit().foregroundStyle(selected ? .white : Color.soft)
                        if selected { button("Stop") }
                    }.fixedSize()
                } else if let trouble, !selected || offer == nil {
                    Text(trouble).foregroundStyle(Color.soft)
                } else if waiting {
                    Icon.clock.view().foregroundStyle(Color(red: 0.89, green: 0.63, blue: 0.25))
                } else if selected {
                    HStack(spacing: 14) {
                        if isFar {
                            Text(trouble ?? size).foregroundStyle(Color.soft)
                            if offer != nil { Text("↵ Get").foregroundStyle(Color.green) }
                        } else {
                            if let offer { button(offer) }
                            Text("↵ Copy")
                        }
                    }.fixedSize()
                } else {
                    Text(age).foregroundStyle(Color.soft)
                }
            }.font(.shlorp(12))
        }
        .padding(.horizontal, 11).frame(height: 44)
        .background {
            ZStack(alignment: .leading) {
                Color.white.opacity(selected ? 0.13 : progress == nil ? 0 : 0.07)
                if let progress {
                    GeometryReader { all in
                        Color.green.opacity(0.28)
                            .frame(width: all.size.width * max(0.02, progress.part))
                            .animation(.linear(duration: 0.15), value: progress.part)
                    }
                }
            }.clipShape(.rect(cornerRadius: 11, style: .continuous))
        }
        .contentShape(Rectangle())
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(clip.title)
        .accessibilityValue(progress?.words ?? done ?? trouble ?? (waiting ? "waiting" : age))
        .accessibilityActions { if let action { Button(action, action: take) } }
        .accessibilityAddTraits(selected ? [.isButton, .isSelected] : .isButton)
    }
    private func button(_ name: String) -> some View {
        Button(action: take) {
            Text("⌘↵ \(name)").foregroundStyle(Color.green)
                .frame(height: 44).contentShape(Rectangle())
        }.buttonStyle(.plain)
    }
    private var size: String {
        if case .big(let big) = clip.body {
            big.size.formatted(.byteCount(style: .file))
        } else {
            ""
        }
    }
}

private struct GearButton: NSViewRepresentable {
    let menu: (NSView) -> Void
    func makeNSView(context: Context) -> NSHostingView<Face> {
        NSHostingView(rootView: Face(act: {}))
    }
    func updateNSView(_ v: NSHostingView<Face>, context: Context) {
        v.rootView = Face { [weak v] in if let v { menu(v) } }
    }
    struct Face: View {
        let act: () -> Void
        @State private var over = false
        var body: some View {
            Button(action: act) {
                Icon.gear.view().foregroundStyle(over ? .white : Color.soft).frame(
                    width: 30, height: 30
                )
                .background(
                    .white.opacity(over ? 0.1 : 0), in: .rect(cornerRadius: 9, style: .continuous)
                ).contentShape(Rectangle())
            }.buttonStyle(Press()).onHover { over = $0 }.accessibilityLabel("Settings")
        }
    }
}

private struct Ask<Buttons: View, Middle: View>: View {
    let title: String
    var text = ""
    var dog = false
    @ViewBuilder var buttons: Buttons
    @ViewBuilder var middle: Middle
    var body: some View {
        VStack(spacing: 5) {
            if dog { Husky(size: 64).padding(.bottom, 10) }
            Text(title).font(.shlorp(18, 600)).tracking(-0.2)
            if !text.isEmpty {
                Text(text).font(.shlorp(14)).foregroundStyle(Color.soft).lineSpacing(2)
                    .multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true)
            }
            middle
            Spacer(minLength: 0)
            HStack(spacing: 8) { buttons }
        }.padding(.horizontal, 22).padding(.top, 14).padding(.bottom, 20)
    }
}
extension Ask where Middle == EmptyView {
    fileprivate init(title: String, text: String, dog: Bool, @ViewBuilder buttons: () -> Buttons) {
        self.init(title: title, text: text, dog: dog, buttons: buttons) { EmptyView() }
    }
}

/// Where to get Shlorp. The code is `shared/qr.png`, 29 points wide, so its squares stay sharp.
private struct Address: View {
    static let site = "getshlorp.vercel.app"
    var body: some View {
        Image(nsImage: .bundled("qr")).resizable().interpolation(.none)
            .frame(width: 145, height: 145).padding(14)
            .background(.white, in: .rect(cornerRadius: 18, style: .continuous))
            .padding(.top, 11).padding(.bottom, 5)
            .accessibilityLabel("A code for your phone’s camera. It opens \(Self.site)")
        Text("Or open \(Self.site)").font(.shlorp(13)).foregroundStyle(Color.soft)
            .textSelection(.enabled)
    }
}

/// Something you can take: a device to add, or a first copy.
private struct Pick: View {
    var icon: Icon?
    let name: String, how: String
    var waits = false
    let act: () -> Void
    var body: some View {
        Button(action: act) {
            HStack(spacing: 11) {
                icon?.view(18)
                Text(name).font(.shlorp(14, 500)).lineLimit(1)
                Spacer(minLength: 0)
                Text(how).font(.shlorp(13, 500)).foregroundStyle(waits ? Color.soft : .green)
            }
            .padding(.horizontal, 14).frame(height: 44).background(
                .white.opacity(0.1), in: .rect(cornerRadius: 12, style: .continuous)
            ).contentShape(Rectangle())
        }.buttonStyle(Press()).disabled(waits)
    }
}

private struct Choice: View {
    let title: String, main: Bool, act: () -> Void
    init(_ title: String, main: Bool = false, act: @escaping () -> Void) {
        (self.title, self.main, self.act) = (title, main, act)
    }
    var body: some View {
        Button(action: act) {
            Text(title).font(.shlorp(14, 500)).foregroundStyle(main ? Color.onGreen : .white).frame(
                maxWidth: .infinity
            ).frame(height: 38)
                .background(
                    main ? Color.green : .white.opacity(0.13),
                    in: .rect(cornerRadius: 12, style: .continuous))
        }.buttonStyle(Press())
    }
}
private struct Press: ButtonStyle {
    func makeBody(configuration c: Configuration) -> some View {
        let still = NSWorkspace.shared.accessibilityDisplayShouldReduceMotion
        return c.label.scaleEffect(c.isPressed && !still ? 0.97 : 1).animation(
            .timingCurve(0.23, 1, 0.32, 1, duration: 0.14), value: c.isPressed)
    }
}
