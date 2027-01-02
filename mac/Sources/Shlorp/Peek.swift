import AppKit
import Core
import SwiftUI

/// One copy, big: what Space shows, the way it does in Finder.
struct Peek: Equatable {
    enum What: Equatable {
        case text(String)
        case color(UInt32)
        case files([Item])
        /// Its shape is known at once, and the picture itself a moment later.
        case picture(CGImage?)
    }
    struct Item: Equatable { let name: String, size: Int }
    let clip: Clip
    var what: What
    let detail: String
    let height: CGFloat

    static let width: CGFloat = 480
    static let foot: CGFloat = 46
    static let letters: CGFloat = 14.5, gap: CGFloat = 3
    private static let inside = width - 24, tallest: CGFloat = 470

    init(_ clip: Clip) {
        self.clip = clip
        let size = { (n: Int) in n.formatted(.byteCount(style: .file)) }
        func text(_ all: String) -> (What, String, CGFloat) {
            let start = String(all.prefix(20_000))  // nobody reads on in here
            let lines = NSMutableParagraphStyle()
            lines.lineSpacing = Self.gap
            // the height ends at `tallest`, and this much always reaches it
            let tall = (String(start.prefix(4_000)) as NSString).boundingRect(
                with: CGSize(width: Self.inside - 24, height: 10_000),
                options: .usesLineFragmentOrigin,
                attributes: [.font: NSFont.shlorp(Self.letters), .paragraphStyle: lines]
            ).height
            let n = all.count
            return (.text(start), n == 1 ? "1 letter" : "\(n.formatted()) letters", tall + 24)
        }
        let tall: CGFloat
        switch (clip.body, clip.look) {
        case (_, .secret): (what, detail, tall) = (.text(clip.title), "Kept secret", 44)
        case (_, .color(let rgb)): (what, detail, tall) = (.color(rgb), clip.title, 180)
        case (.text(let all), _): (what, detail, tall) = text(all)
        case (.image(let data), _):
            let pixels = pictureSize(data) ?? CGSize(width: 1, height: 1)
            what = .picture(nil)
            detail = "\(Int(pixels.width)) × \(Int(pixels.height)), \(size(data.count))"
            // small ones are not blown up
            tall = min(pixels.height / 2, Self.inside * pixels.height / max(1, pixels.width))
        case (.file(let name, let data), _):
            if data.count < 1 << 20, !data.contains(0),
                let words = String(data: data, encoding: .utf8)
            {
                (what, _, tall) = text(words)
                detail = "\(name), \(size(data.count))"
            } else {
                (what, detail, tall) = (
                    .files([Item(name: clip.title, size: data.count)]), size(data.count), 60
                )
            }
        case (.files(let all), _):
            what = .files(all.map { Item(name: $0.name, size: $0.data.count) })
            tall = CGFloat(all.count) * 44 + 16
            detail = "\(all.count) files, \(size(clip.size))"
        case (.big(let big), _):
            what = .files([Item(name: clip.title, size: big.size)])
            (detail, tall) = (size(big.size), 60)
        }
        height = min(Self.tallest, max(44, tall.rounded(.up))) + Self.foot
    }
}

struct PeekView: View {
    let peek: Peek, age: String
    let copy: () -> Void, close: () -> Void
    var body: some View {
        VStack(spacing: 0) {
            Group {
                switch peek.what {
                case .text(let words):
                    ScrollView {
                        Text(words).font(.shlorp(Peek.letters)).lineSpacing(Peek.gap)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(12)
                    }.scrollIndicators(.never)
                        .background(.white.opacity(0.07), in: Self.card)
                case .color(let rgb): Self.card.fill(Color(rgb: rgb))
                case .picture(let picture):
                    ZStack {
                        if let picture {
                            Image(decorative: picture, scale: 2).resizable().scaledToFit()
                                .clipShape(Self.card).transition(.opacity)
                        }
                    }
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .animation(.easeOut(duration: 0.12), value: picture == nil)
                case .files(let all):
                    ScrollView {
                        LazyVStack(spacing: 0) {
                            ForEach(all, id: \.name) { file in
                                HStack(spacing: 11) {
                                    Icon.file.view().foregroundStyle(Color(white: 0.78))
                                    Text(file.name).font(.shlorp(14)).lineLimit(1)
                                        .truncationMode(.middle)
                                    Spacer(minLength: 0)
                                    Text(file.size.formatted(.byteCount(style: .file)))
                                        .font(.shlorp(12)).foregroundStyle(Color.soft)
                                }.padding(.horizontal, 14).frame(height: 44)
                            }
                        }.padding(.vertical, 8)
                    }.scrollIndicators(.never)
                        .background(.white.opacity(0.07), in: Self.card)
                }
            }
            .padding(.horizontal, 12)
            .contentShape(Rectangle()).onTapGesture(perform: close)

            HStack(spacing: 14) {
                Text("\(peek.detail) · \(peek.clip.from ?? "This Mac"), \(age)")
                    .foregroundStyle(Color.soft).lineLimit(1).truncationMode(.middle)
                Spacer(minLength: 0)
                Button(action: copy) {
                    Text("↵ Copy").frame(height: Peek.foot).contentShape(Rectangle())
                }.buttonStyle(.plain)
            }
            .font(.shlorp(12)).padding(.horizontal, 20).frame(height: Peek.foot)
        }
        .accessibilityElement(children: .contain).accessibilityLabel(peek.clip.title)
    }
    private static let card = RoundedRectangle(cornerRadius: 14, style: .continuous)
}
