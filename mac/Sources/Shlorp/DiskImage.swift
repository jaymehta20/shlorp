import Foundation

/// The disk image Shlorp came in. Once the app is in Applications it is only in the way, so it is
/// ejected and goes in the Bin. Asks hdiutil and never looks inside the image, because macOS would
/// ask you about that.
enum DiskImage {
    /// `folder`: only images in there, for the tests.
    static func putAway(from folder: String = "/") {
        let volumes = (try? FileManager.default.contentsOfDirectory(atPath: "/Volumes")) ?? []
        guard volumes.contains(where: { $0.hasPrefix("Shlorp") }),
            !Bundle.main.bundlePath.hasPrefix("/Volumes/"),
            let info = hdiutil("info", "-plist").flatMap({
                try? PropertyListSerialization.propertyList(from: $0, format: nil) as? [String: Any]
            })
        else { return }
        for image in info["images"] as? [[String: Any]] ?? [] {
            guard let path = image["image-path"] as? String, path.hasPrefix(folder),
                let parts = image["system-entities"] as? [[String: Any]],
                let volume = parts.lazy.compactMap({ $0["mount-point"] as? String }).first,
                volume.hasPrefix("/Volumes/Shlorp")
            else { continue }
            let file = URL(fileURLWithPath: path)
            guard file.lastPathComponent.hasPrefix("Shlorp"), file.pathExtension == "dmg",
                hdiutil("detach", volume) != nil
            else { continue }
            try? FileManager.default.trashItem(at: file, resultingItemURL: nil)
        }
    }

    /// What it says, or nil when it did not work.
    private static func hdiutil(_ words: String...) -> Data? {
        let p = Process()
        let output = Pipe()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/hdiutil")
        (p.arguments, p.standardOutput, p.standardError) = (words, output, FileHandle.nullDevice)
        guard (try? p.run()) != nil else { return nil }
        let said = output.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        return p.terminationStatus == 0 ? said : nil
    }
}
