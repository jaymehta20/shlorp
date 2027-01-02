import AppKit
import SwiftUI

/// The black shape that grows out of the notch. The shape is animated by the window server, not by
/// us, so it stays smooth at 120 Hz whatever the app is doing. At rest the window is exactly the
/// notch, or gone on a Mac without one.
@MainActor final class Notch {
    private final class Panel: NSPanel {
        var key: (NSEvent) -> Bool = { _ in false }
        override var canBecomeKey: Bool { true }
        override func sendEvent(_ e: NSEvent) {
            if e.type == .keyDown, key(e) { return }
            super.sendEvent(e)
        }
        override func constrainFrameRect(_ r: NSRect, to screen: NSScreen?) -> NSRect { r }
    }
    private final class Host: NSHostingView<NotchView> {
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    }

    private let model: Model, menu: (NSView) -> Void
    private let panel = Panel(
        contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered,
        defer: false)
    private let stage = NSView(), black = NSView(), mask = CAShapeLayer(), shadow = CAShapeLayer()
    private var face = Face.idle, turn = 0, notch = CGSize.zero, screen: NSScreen?
    private let canvas = CGSize(width: 500, height: 620)
    /// Where the menu bar icon is on screen.
    var icon: () -> NSRect? = { nil }
    private var under = false, builtUnder = false, keyedForSetup = false
    private var inset: CGFloat { under ? 24 : 0 }  // room for the shadow above the drop-down

    init(model: Model, menu: @escaping (NSView) -> Void) {
        (self.model, self.menu) = (model, menu)
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = false
        panel.level = .statusBar + 2
        panel.collectionBehavior = [
            .canJoinAllSpaces, .stationary, .fullScreenAuxiliary, .ignoresCycle,
        ]
        panel.animationBehavior = .none
        panel.isReleasedWhenClosed = false
        panel.setAccessibilityLabel("Shlorp")

        let root = NSView()
        panel.contentView = root
        stage.frame.size = canvas
        stage.wantsLayer = true
        shadow.frame = stage.bounds
        (shadow.shadowColor, shadow.shadowRadius, shadow.shadowOffset, shadow.shadowOpacity) = (
            .black, 18, CGSize(width: 0, height: -10), 0
        )
        stage.layer?.addSublayer(shadow)
        black.frame = stage.bounds
        black.wantsLayer = true
        black.layer?.backgroundColor = .black
        black.layer?.mask = mask
        stage.addSubview(black)
        root.addSubview(stage)

        panel.key = { [weak model] e in
            guard let model else { return false }
            // still typing Japanese, say
            if (e.window?.firstResponder as? NSTextView)?.hasMarkedText() == true { return false }
            switch e.keyCode {
            case 125 where model.face == .list: model.move(1)
            case 126 where model.face == .list: model.move(-1)
            case 36, 76:
                guard model.face == .list else { return false }
                if e.modifierFlags.contains(.command) {
                    model.takeOffer()
                } else {
                    model.copySelected(byKeyboard: true)
                }
            case 51 where model.face == .list && model.query.isEmpty:
                guard e.modifierFlags.contains(.command), !e.isARepeat else { return false }
                model.removeSelected()
            case 49 where model.face == .list && e.modifierFlags.isDisjoint(with: .command):
                return e.isARepeat && model.peek != nil || model.space()
            case 53 where model.peek != nil: model.stopLooking()
            case 53 where model.face == .list && !model.query.isEmpty: model.query = ""
            case 53: model.close(animated: false)
            default: return false
            }
            return true
        }
        let center = NotificationCenter.default
        center.addObserver(forName: NSWindow.didResignKeyNotification, object: panel, queue: .main)
        { [weak model] _ in
            MainActor.assumeIsolated { model?.clickedElsewhere() }
        }
        center.addObserver(
            forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated { self?.settle() }
        }
        settle()
    }

    /// At rest it lives on the screen that has a notch; when it opens, on the screen you are using.
    private func place(on s: NSScreen?) {
        guard let s,
            s != screen || under != builtUnder || black.subviews.isEmpty || s.frame != screen?.frame
        else { return }
        builtUnder = under
        screen = s
        if under {
            notch = CGSize(width: 0, height: 6)
        } else if let l = s.auxiliaryTopLeftArea, let r = s.auxiliaryTopRightArea {
            notch = CGSize(width: s.frame.width - l.width - r.width, height: s.safeAreaInsets.top)
        } else {
            notch = CGSize(width: 150, height: max(24, s.frame.maxY - s.visibleFrame.maxY))
        }
        black.subviews.forEach { $0.removeFromSuperview() }
        let host = Host(
            rootView: NotchView(model: model, notch: notch, isReal: hasNotch, menu: menu))
        host.sizingOptions = []
        host.frame = black.bounds.offsetBy(dx: 0, dy: -inset)
        black.addSubview(host)
        mask.path = path(notch, open: false)
        shadow.shadowPath = mask.path
    }
    private var hasNotch: Bool { screen?.auxiliaryTopLeftArea != nil }

    private func frame(_ size: CGSize) -> NSRect {
        let s = screen?.frame ?? .zero
        if under, let i = icon() {  // centred under the icon, but never off the screen
            let room = Peek.width / 2 + 8  // it stays in its place when a copy is shown big
            let x = min(max(i.midX, s.minX + room), s.maxX - room)
            return NSRect(
                x: (x - size.width / 2).rounded(), y: i.minY - 5 + inset - size.height,
                width: size.width, height: size.height)
        }
        return NSRect(
            x: (s.midX - size.width / 2).rounded(), y: s.maxY - size.height, width: size.width,
            height: size.height)
    }

    /// The drawing always hangs from the top middle of the window. Set by hand: autoresizing from
    /// an empty window put it outside.
    private func resize(_ size: CGSize) {
        panel.setFrame(frame(size), display: false)
        stage.setFrameOrigin(
            NSPoint(x: (size.width - canvas.width) / 2, y: size.height - canvas.height))
    }

    private func settle() {
        if face == .carrying { return resize(NotchView.size(model, face, notch: notch)) }
        guard face == .idle else { return }
        under = false
        stage.layer?.removeAnimation(forKey: "drop")
        place(
            on: NSScreen.screens.first { $0.auxiliaryTopLeftArea != nil } ?? NSScreen.screens.first)
        resize(notch)
        hasNotch ? panel.orderFrontRegardless() : panel.orderOut(nil)
    }

    func show(_ next: Face, underIcon: Bool, animated: Bool, change: () -> Void) {
        let calm = !animated || NSWorkspace.shared.accessibilityDisplayShouldReduceMotion
        let wasUnder = under
        if next != .idle {
            if next == .carrying {
                under = false
            } else if case .news = next {
                under = false
            } else {
                under = underIcon && icon() != nil
            }
        }
        let appears = next != .idle && (face == .idle || under != wasUnder)
        if appears {
            stage.layer?.removeAnimation(forKey: "drop")
            place(
                on: under
                    ? NSScreen.screens.first { s in icon().map { s.frame.intersects($0) } ?? false }
                        ?? .main : .main)
        }
        let sameFace = next == face
        face = next
        turn += 1
        if next != .idle { resize(canvas) }
        if calm {
            mask.removeAllAnimations()  // one that is still running would win from the new shape
            shadow.removeAllAnimations()
            var t = Transaction()
            t.disablesAnimations = true
            withTransaction(t, change)
        } else {
            withAnimation(.timingCurve(0.23, 1, 0.32, 1, duration: 0.22), change)
        }

        if under, appears || next == .idle { return drop(next, animated: !calm) }
        let to = path(
            NotchView.size(model, next, notch: notch), open: next != .idle && next != .carrying)
        let from = mask.presentation()?.path ?? mask.path
        let growing = to.boundingBox.height > (from?.boundingBox.height ?? 0)
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        let mine = turn
        CATransaction.setCompletionBlock { [weak self] in
            MainActor.assumeIsolated { if let self, self.turn == mine { self.settle() } }
        }
        let lift: Float = next == .idle || next == .carrying ? 0 : 0.45
        let was = shadow.presentation()?.shadowOpacity ?? shadow.shadowOpacity
        (mask.path, shadow.shadowPath, shadow.shadowOpacity) = (to, to, lift)
        if !calm {
            for (layer, key, a, b) in [
                (mask, "path", from as Any, to as Any),
                (shadow, "shadowPath", from as Any, to as Any),
                (shadow, "shadowOpacity", was as Any, lift as Any),
            ] {
                let s = CASpringAnimation(
                    perceptualDuration: growing ? 0.36 : 0.28,
                    bounce: growing && !sameFace && key != "shadowOpacity" ? 0.22 : 0)
                (s.keyPath, s.fromValue, s.toValue, s.duration) = (key, a, b, s.settlingDuration)
                s.preferredFrameRateRange = .init(minimum: 80, maximum: 120, preferred: 120)
                layer.add(s, forKey: key)
            }
        }
        CATransaction.commit()
        focus(next)
    }

    private func focus(_ next: Face) {
        let setup =
            switch next {
            case .looking, .code: model.choseToAdd
            default: false
            }
        if next == .list || setup {
            panel.makeKeyAndOrderFront(nil)
        } else if panel.isKeyWindow, keyedForSetup || next == .idle || next == .carrying {
            // hands the keyboard straight back to the app you were in
            panel.orderOut(nil)
            panel.orderFrontRegardless()
        } else if next != .idle {
            panel.orderFrontRegardless()
        }
        keyedForSetup = setup
    }

    /// Under the menu bar icon it behaves like a menu: a quick fade out of the icon, nothing
    /// springy.
    private func drop(_ next: Face, animated: Bool) {
        let shows = next != .idle
        let mine = turn
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        CATransaction.setCompletionBlock { [weak self] in
            MainActor.assumeIsolated { if let self, self.turn == mine { self.settle() } }
        }
        if shows {
            mask.removeAllAnimations()
            shadow.removeAllAnimations()
            mask.path = path(NotchView.size(model, next, notch: notch), open: true)
            (shadow.shadowPath, shadow.shadowOpacity) = (mask.path, 0.45)
        }
        if animated {
            let x = canvas.width / 2
            let y = canvas.height - inset
            let small = CATransform3DTranslate(
                CATransform3DScale(CATransform3DMakeTranslation(x, y, 0), 0.96, 0.96, 1), -x, -y, 0)
            let size = CABasicAnimation(keyPath: "transform")
            let fade = CABasicAnimation(keyPath: "opacity")
            let both = CAAnimationGroup()
            if shows {
                size.fromValue = small
                fade.fromValue = 0
            } else {
                size.toValue = CATransform3DIdentity
                fade.toValue = 0
            }
            both.animations = [size, fade]
            both.duration = shows ? 0.16 : 0.1
            both.timingFunction = CAMediaTimingFunction(controlPoints: 0.23, 1, 0.32, 1)
            (both.fillMode, both.isRemovedOnCompletion) = (.both, shows)
            stage.layer?.add(both, forKey: "drop")
        } else if !shows {
            panel.orderOut(nil)
        }
        CATransaction.commit()
        focus(next)
    }

    /// Always the same number of points, so any size can turn into any other.
    private func path(_ size: CGSize, open: Bool) -> CGPath {
        let c = canvas.width / 2
        let t = canvas.height - inset
        let l = c - size.width / 2
        let r = c + size.width / 2
        let b = t - size.height
        let k: CGFloat = under ? 18 : open ? 26 : 9
        let s = k * 0.36
        // where it meets the top: flares out like the notch does, or is rounded like a menu
        let x: CGFloat = under ? -k : open ? 9 : 0.01
        let y = abs(x)
        let p = CGMutablePath()
        p.move(to: .init(x: l - x, y: t))
        p.addCurve(
            to: .init(x: l, y: t - y), control1: .init(x: l - x * 0.36, y: t),
            control2: .init(x: l, y: t - y * 0.36))
        p.addLine(to: .init(x: l, y: b + k))
        p.addCurve(
            to: .init(x: l + k, y: b), control1: .init(x: l, y: b + s),
            control2: .init(x: l + s, y: b))
        p.addLine(to: .init(x: r - k, y: b))
        p.addCurve(
            to: .init(x: r, y: b + k), control1: .init(x: r - s, y: b),
            control2: .init(x: r, y: b + s))
        p.addLine(to: .init(x: r, y: t - y))
        p.addCurve(
            to: .init(x: r + x, y: t), control1: .init(x: r, y: t - y * 0.36),
            control2: .init(x: r + x * 0.36, y: t))
        p.closeSubpath()
        return p
    }
    #if DEBUG
        var window: NSWindow { panel }
        /// What macOS really has on screen for this window. An app may always see its own windows.
        /// Says how much of it is not empty.
        func picture(to file: String) -> Int {
            typealias Make = @convention(c) (CGRect, UInt32, UInt32, UInt32) -> Unmanaged<CGImage>?
            let make = unsafeBitCast(
                dlsym(dlopen(nil, RTLD_NOW), "CGWindowListCreateImage"), to: Make.self)
            guard let i = make(.null, 8, UInt32(panel.windowNumber), 1)?.takeRetainedValue() else {
                return 0
            }
            let r = NSBitmapImageRep(cgImage: i)
            try? r.representation(using: .png, properties: [:])?.write(
                to: URL(fileURLWithPath: file))
            var solid = 0
            var all = 0
            for y in stride(from: 0, to: r.pixelsHigh, by: 10) {
                for x in stride(from: 0, to: r.pixelsWide, by: 10) {
                    all += 1
                    if (r.colorAt(x: x, y: y)?.alphaComponent ?? 0) > 0.9 { solid += 1 }
                }
            }
            return solid * 100 / max(1, all)
        }
    #endif
}
