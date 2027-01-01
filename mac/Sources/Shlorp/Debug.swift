#if DEBUG
    import AppKit
    import Core

    /// What was on the clipboard before another Mac copied something.
    @MainActor private var covered: [NSPasteboardItem] = []

    /// Lets the test script drive the real app through stdin. Not in the released app.
    extension App {
        func remoteControl() {
            model.open = { print("opens \($0)") }
            Thread.detachNewThread {
                while let line = readLine() {
                    DispatchQueue.main.async {
                        MainActor.assumeIsolated { (NSApp.delegate as? App)?.obey(line) }
                    }
                }
                DispatchQueue.main.async { NSApp.terminate(nil) }
            }
        }

        private func obey(_ line: String) {
            let word = line.prefix { $0 != " " }
            let rest = String(line.dropFirst(word.count + 1))
            let board = NSPasteboard(name: .init(Saved.folder.lastPathComponent))
            switch word {
            case "open": model.openUp()
            case "hotkey": model.toggle(animated: false)
            case "speed":  // how long the main thread needs, from key press to a finished picture
                var all: [Duration] = []
                for _ in 0..<40 {
                    model.close(animated: false)
                    notch.window.displayIfNeeded()
                    CATransaction.flush()
                    all.append(
                        ContinuousClock().measure {
                            model.toggle(animated: false)
                            notch.window.layoutIfNeeded()
                            notch.window.displayIfNeeded()
                            CATransaction.flush()
                        })
                }
                all.sort()
                print("speed open: middle \(all[20]), worst \(all[39])")
            case "icon": model.iconClicked()
            case "click":  // a real click on the menu bar icon: "click left", "click right"
                guard let b = item.button, let w = b.window else { break }
                for t in rest == "right"
                    ? [NSEvent.EventType.rightMouseDown, .rightMouseUp]
                    : [.leftMouseDown, .leftMouseUp]
                {
                    NSApp.postEvent(
                        .mouseEvent(
                            with: t,
                            location: b.convert(
                                NSPoint(x: b.bounds.midX, y: b.bounds.midY), to: nil),
                            modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                            windowNumber: w.windowNumber, context: nil, eventNumber: 0,
                            clickCount: 1, pressure: 1)!, atStart: false)
                }
            case "rowmenu":  // a real right click on the first row: says what is in the menu
                let w = notch.window
                let y = w.frame.height - NotchView.head(CGSize(width: 0, height: 32)) - 70
                nonisolated(unsafe) var watch: NSObjectProtocol?
                watch = NotificationCenter.default.addObserver(
                    forName: NSMenu.didBeginTrackingNotification, object: nil, queue: nil
                ) { n in
                    nonisolated(unsafe) let n = n
                    MainActor.assumeIsolated {
                        guard let m = n.object as? NSMenu else { return }
                        print("menu \(m.items.map(\.title)) key \(w.isKeyWindow)")
                        fflush(stdout)
                        let pick = m.items.firstIndex { $0.title == rest }
                        DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) {
                            MainActor.assumeIsolated {  // once it is really open
                                m.cancelTracking()
                                if let pick { m.performActionForItem(at: pick) }
                            }
                        }
                        NotificationCenter.default.removeObserver(watch!)
                    }
                }
                for t in [NSEvent.EventType.rightMouseDown, .rightMouseUp] {
                    NSApp.postEvent(
                        .mouseEvent(
                            with: t, location: NSPoint(x: w.frame.width / 2, y: y),
                            modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                            windowNumber: w.windowNumber, context: nil, eventNumber: 0,
                            clickCount: 1, pressure: 1)!, atStart: false)
                }
            case "menuoff":
                print("menu open \(shownMenu != nil)")
                shownMenu?.cancelTracking()
            case "connect": model.addDevice()
            case "reopen": _ = applicationShouldHandleReopen(NSApp, hasVisibleWindows: false)
            case "iconshot":
                let r = NSBitmapImageRep(
                    bitmapDataPlanes: nil, pixelsWide: 36, pixelsHigh: 36, bitsPerSample: 8,
                    samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB,
                    bytesPerRow: 0, bitsPerPixel: 0)!
                r.size = NSSize(width: 18, height: 18)
                NSGraphicsContext.saveGraphicsState()
                NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r)
                item.button?.image?.draw(in: NSRect(x: 0, y: 0, width: 18, height: 18))
                NSGraphicsContext.restoreGraphicsState()
                try? r.representation(using: .png, properties: [:])?.write(
                    to: URL(fileURLWithPath: rest))
            case "close": model.close()
            case "yes": model.link.confirm()
            case "example": model.copyExample()
            case "skip": model.skipLesson()
            case "wake": model.link.wakePhones()
            case "soon": model.clipboard.lookClosely()
            case "pair": model.link.startPairing()
            case "tap": model.link.found.first { $0.name == rest }.map(model.link.pair)
            case "sendto":
                if let clip = model.rows.first {
                    model.send(clip, to: model.link.devices.filter { $0.name == rest })
                }
            case "mute":
                model.link.devices.filter { $0.name == rest }.forEach {
                    model.link.mute($0, !$0.muted)
                }
            case "remove": model.link.devices.filter { $0.name == rest }.forEach(model.link.forget)
            case "remote":  // what Apple's Universal Clipboard does, and two minutes later
                covered = (board.pasteboardItems ?? []).map { old in
                    let copy = NSPasteboardItem()
                    for t in old.types {
                        old.data(forType: t).map { _ = copy.setData($0, forType: t) }
                    }
                    return copy
                }
                board.clearContents()
                board.setString(rest, forType: .string)
                board.setString("", forType: .init("com.apple.is-remote-clipboard"))
            case "uncover":
                board.clearContents()
                board.writeObjects(covered)
            case "clear": model.clear()
            case "install": model.installUpdate()
            case "tidy": DiskImage.putAway(from: rest)
            case "updates": model.updater.check(asked: true)
            case "find": model.query = rest
            case "copy":
                board.clearContents()
                board.setString(rest, forType: .string)
            case "secret":
                board.clearContents()
                board.setString(rest, forType: .string)
                board.setString("", forType: .init("org.nspasteboard.ConcealedType"))
            case "old":  // copied ten minutes ago, when the others were away
                model.link.send(Clip(.text(rest), date: .now - 600))
            case "copyfile":  // or several: a|b
                board.clearContents()
                board.writeObjects(
                    rest.split(separator: "|").map { NSURL(fileURLWithPath: String($0)) })
            case "copyimage":
                board.clearContents()
                board.setData(try! Data(contentsOf: URL(fileURLWithPath: rest)), forType: .tiff)
            case "forget": model.forgetAfter = .seconds(Double(rest)!)
            case "key", "command":
                let e = NSEvent.keyEvent(
                    with: .keyDown, location: .zero, modifierFlags: word == "key" ? [] : .command,
                    timestamp: 0,
                    windowNumber: notch.window.windowNumber,
                    context: nil, characters: "", charactersIgnoringModifiers: "", isARepeat: false,
                    keyCode: UInt16(rest)!)!
                notch.window.sendEvent(e)
            case "shot": print("solid \(notch.picture(to: rest))")
            default: break
            }
            let f = notch.window.frame
            let i = notch.icon() ?? .zero
            let link = model.link
            let devices = link.circle.devices.map {
                $0.name + ($0.muted ? " muted" : "") + (link.isNear($0) ? "" : " away")
            }
            let selected = model.rows.firstIndex { $0.id == model.selected } ?? -1
            let copied =
                NSURL(from: board)?.path ?? board.string(forType: .string)
                ?? board.types?.first?.rawValue ?? "-"
            let state = [
                word,
                "port \(link.port)",
                "\(model.face)",
                "id \(link.circle.me.id.hex)",
                "found \(link.found.map(\.name))",
                "devices \(devices)",
                "rows \(model.rows.map(\.title))",
                "at \(selected)",
                "offer \(model.selected.flatMap(model.offer)?.name ?? "-")",
                "big \(model.tooBig ?? "-")",
                "far \(model.rows.filter(model.isFar).count)",
                "progress \(model.progress.values.map { "\($0.words) \($0.done) \(Int($0.perSecond))" })",
                "trouble \(model.troubles.values.map { $0 })",
                "peek \(model.peek?.detail ?? "-")",
                "tall \(Int(model.listHeight))",
                "waiting \(model.waiting.count)",
                "update \(model.update ?? "-")",
                "board \(copied.replacing("\n", with: " "))",
                "window \(Int(f.width))x\(Int(f.height)) key \(notch.window.isKeyWindow)",
                "middle \(Int(f.midX)) top \(Int(f.maxY)) icon \(Int(i.midX)) \(Int(i.minY))",
            ]
            print(state.joined(separator: " | "))
            fflush(stdout)
        }
    }
#endif
