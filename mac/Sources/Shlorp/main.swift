import AppKit
import Carbon.HIToolbox
import Core
import CoreBluetooth
import ServiceManagement
import SystemConfiguration

/// Who this computer is and which devices it knows.
/// shortcut: a file only this user can read, not the Keychain, which would ask again after every
/// update of an app without a paid Apple certificate. Move it there once the app is signed.
enum Saved {
    static let folder =
        ProcessInfo.processInfo.environment["SHLORP_TEST"].map { URL(fileURLWithPath: $0) }
        ?? URL.applicationSupportDirectory.appending(path: "Shlorp")
    /// Where big things go.
    static let downloads =
        ProcessInfo.processInfo.environment["SHLORP_TEST"] == nil
        ? URL.downloadsDirectory : folder.appending(path: "Downloads")
    private static let file = folder.appending(path: "devices.json")
    static func load() -> Circle {
        if let data = try? Data(contentsOf: file) {
            if let saved = try? JSONDecoder().decode(Circle.self, from: data) { return saved }
            try? FileManager.default.moveItem(
                at: file,
                to: folder.appending(
                    path: "devices-broken-\(Int(Date.now.timeIntervalSince1970)).json"))
        }
        let new = Circle()
        write(new)
        return new
    }
    static func write(_ circle: Circle) {
        let fm = FileManager.default
        do {
            try fm.createDirectory(
                at: folder, withIntermediateDirectories: true,
                attributes: [.posixPermissions: 0o700])
            let next = folder.appending(path: "devices.new")
            try? fm.removeItem(at: next)
            guard
                fm.createFile(
                    atPath: next.path, contents: try JSONEncoder().encode(circle),
                    attributes: [.posixPermissions: 0o600])
            else { throw CocoaError(.fileWriteUnknown) }
            _ = try fm.replaceItemAt(file, withItemAt: next)
        } catch { NSLog("Shlorp could not save: \(error)") }
    }
}

@MainActor final class App: NSObject, NSApplicationDelegate, NSMenuDelegate {
    let testing = ProcessInfo.processInfo.environment["SHLORP_TEST"] != nil
    var model: Model!, notch: Notch!, item: NSStatusItem!, hotKey: EventHotKeyRef?

    func applicationDidFinishLaunching(_ n: Notification) {
        let env = ProcessInfo.processInfo.environment
        let name =
            env["SHLORP_NAME"] ?? SCDynamicStoreCopyComputerName(nil, nil) as String? ?? "Mac"
        let me = Saved.load()
        let link = Link(
            me, name: name, service: testing ? env["SHLORP_SERVICE"] : "_shlorp._tcp")
        link.save = Saved.write
        // tests never touch the real clipboard
        let clipboard = Clipboard(
            testing ? NSPasteboard(name: .init(Saved.folder.lastPathComponent)) : .general)
        model = Model(
            link: link, clipboard: clipboard,
            shelf: Shelf(Saved.folder.appending(path: "history"), me.me))
        notch = Notch(model: model) { [unowned self] in
            menu().popUp(positioning: nil, at: NSPoint(x: 0, y: $0.bounds.maxY + 6), in: $0)
        }
        model.show = { [unowned self] face, underIcon, animated, change in
            notch.show(face, underIcon: underIcon, animated: animated, change: change)
            let lit = underIcon && face != .idle
            // after the click itself has let go of it
            DispatchQueue.main.async { [self] in item.button?.highlight(lit) }
        }
        notch.icon = { [unowned self] in
            item.button.flatMap { b in b.window?.convertToScreen(b.convert(b.bounds, to: nil)) }
        }

        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        // black or white, whatever the menu bar is; at this size every pixel of the husky is
        // exactly one pixel of a Retina screen
        let icon = NSImage.bundled("dog-menu")
        icon.size = NSSize(width: 16, height: 16)
        icon.isTemplate = true
        item.button?.image = icon
        item.button?.setAccessibilityLabel("Shlorp")
        item.button?.target = self
        item.button?.action = #selector(iconClicked)
        // a menu opened on the way down swallows the way up, and AppKit then waits for it forever
        item.button?.sendAction(on: [.leftMouseDown, .rightMouseUp])

        if !testing { link.overAir = UserDefaults.standard.bool(forKey: "overAir") }
        listenForKeys()
        var woke = ContinuousClock.now
        clipboard.used = {  // a phone listens for five minutes at a time
            guard .now - woke > .seconds(240) else { return }
            woke = .now
            link.wakePhones()
        }
        clipboard.soon = { link.keepAwake(for: .seconds(1)) }
        clipboard.start()
        link.start()
        NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.didWakeNotification, object: nil, queue: .main
        ) { _ in
            MainActor.assumeIsolated { link.check() }
        }
        // rarely: every ping wakes the phone. Opening the list and waking the Mac check too.
        let t = Timer(timeInterval: 600, repeats: true) { _ in
            MainActor.assumeIsolated { [self] in
                link.check()
                model.updater.check()
            }
        }
        t.tolerance = 120
        RunLoop.main.add(t, forMode: .common)
        if !testing || env["SHLORP_UPDATES"] != nil {
            DispatchQueue.main.asyncAfter(deadline: .now() + (testing ? 0 : 15)) { [self] in
                model.updater.check()
            }
        }
        if !testing { Task.detached(priority: .utility) { DiskImage.putAway() } }
        if CommandLine.arguments.contains("--undone") {
            model.undone()
        } else if link.devices.isEmpty {
            link.startPairing()
        } else if CommandLine.arguments.contains("--updated") {
            model.updated()
        }
        if Kept.isOnTrial {  // it has run well once the history is back and it still lives
            Task {
                async let enough: Void? = try? Task.sleep(for: .seconds(10))
                await model.loading?.value
                _ = await enough
                Kept.confirm()
            }
        }
        #if DEBUG
            if testing { remoteControl() }
        #endif
    }

    @objc func iconClicked() {
        guard NSApp.currentEvent?.type == .rightMouseUp else { return model.iconClicked() }
        item.menu = menu()
        item.button?.performClick(nil)
        item.menu = nil
    }

    func applicationWillTerminate(_ n: Notification) {
        Kept.confirm()  // quit the normal way
        _ = model.updater.swap()  // who never clicks Restart gets it the next time
        model.link.stop()
        model.clipboard.tidy(keeping: [])
        model.shelf.finish()
        RunLoop.main.run(until: .now + 0.1)  // the goodbye has to leave the Mac first
    }
    /// Opening the app again (Finder, Spotlight) shows the list.
    func applicationShouldHandleReopen(_ a: NSApplication, hasVisibleWindows: Bool) -> Bool {
        model.openUp(underIcon: true)
        return false
    }

    // MARK: settings are one small menu

    private(set) weak var shownMenu: NSMenu?
    private func menu() -> NSMenu {
        let m = NSMenu()
        shownMenu = m
        func add(
            _ title: String, _ on: Bool = false, to m: NSMenu = m,
            _ act: @escaping @MainActor () -> Void
        ) {
            let i = NSMenuItem(title: title, action: #selector(pick), keyEquivalent: "")
            (i.target, i.representedObject, i.state) = (self, act, on ? .on : .off)
            m.addItem(i)
        }
        let login = SMAppService.mainApp
        add("Open at login", login.status == .enabled) {
            do { login.status == .enabled ? try login.unregister() : try login.register() } catch {
                SMAppService.openSystemSettingsLoginItems()
            }
        }
        add("Clear history") { [unowned self] in model.clear() }
        m.addItem(.separator())
        add("Add a device") { [unowned self] in model.addDevice() }
        let link = model.link
        if !link.devices.isEmpty {
            func sub(_ title: String) -> NSMenu {
                let i = NSMenuItem(title: title, action: nil, keyEquivalent: "")
                let s = NSMenu()
                i.submenu = s
                m.addItem(i)
                return s
            }
            let share = sub("Send my copies to")
            let out = sub("Remove")
            for d in link.devices {
                add(link.isNear(d) ? d.name : "\(d.name) (away)", !d.muted, to: share) {
                    link.mute(d, !d.muted)
                }
                add("\(d.name), from all my devices", to: out) { link.forget(d) }
            }
        }
        if link.devices.contains(where: \.kind.isPhone) {
            m.addItem(.separator())
            add("Connect without Wi-Fi", link.overAir) {
                if CBManager.authorization == .denied {
                    let page =
                        "x-apple.systempreferences:com.apple.preference.security?Privacy_Bluetooth"
                    NSWorkspace.shared.open(URL(string: page)!)
                }
                link.overAir.toggle()
                UserDefaults.standard.set(link.overAir, forKey: "overAir")
            }
            if #available(macOS 14.4, *) {
                m.items.last?.subtitle = "Text goes over Bluetooth. Your phone needs this on too."
            }
        }
        m.addItem(.separator())
        m.addItem(
            withTitle: "Version \(Model.version)", action: nil, keyEquivalent: "")
        if let v = model.update {
            add("Restart into \(v)") { [unowned self] in model.installUpdate() }
        } else {
            add("Check for updates") { [unowned self] in model.checkForUpdates() }
        }
        add("Quit Shlorp") { NSApp.terminate(nil) }
        return m
    }
    @objc private func pick(_ i: NSMenuItem) { (i.representedObject as? @MainActor () -> Void)?() }

    /// Control Command V from anywhere. The keyboard way opens at once, without animation.
    private func listenForKeys() {
        var type = EventTypeSpec(
            eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        InstallEventHandler(
            GetApplicationEventTarget(),
            { _, _, _ in
                MainActor.assumeIsolated { (NSApp.delegate as? App)?.model.toggle(animated: false) }
                return noErr
            }, 1, &type, nil, nil)
        RegisterEventHotKey(
            UInt32(kVK_ANSI_V), UInt32(controlKey | cmdKey),
            EventHotKeyID(signature: 0x5348_4C50, id: 1), GetApplicationEventTarget(), 0, &hotKey)
    }
}

switch CommandLine.arguments.dropFirst().first {
case "--try": exit(0)
case "--restore": exit(Kept.restore(Array(CommandLine.arguments.dropFirst(2))) ? 0 : 1)
default: break
}
if CommandLine.arguments.contains(Reader.argument) { Reader.run() }
Kept.check()
#if DEBUG
    // a version that ends at launch, for the update test
    if ProcessInfo.processInfo.environment["SHLORP_TEST"] != nil,
        Bundle.main.object(forInfoDictionaryKey: "ShlorpTestExit") != nil
    {
        exit(1)
    }
#endif
let app = NSApplication.shared
let delegate = App()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()
