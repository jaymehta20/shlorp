// swift-tools-version:6.0
import PackageDescription

let package = Package(
    name: "Shlorp",
    platforms: [.macOS(.v14)],
    targets: [
        .target(name: "Core"),
        .executableTarget(name: "Shlorp", dependencies: ["Core"]),
        // The phone's side of the protocol, for tests only. It is never put in the app.
        .target(name: "PhoneSide", dependencies: ["Core"]),
        .executableTarget(name: "fakephone", dependencies: ["PhoneSide"]),
        .testTarget(name: "CoreTests", dependencies: ["Core", "PhoneSide"]),
    ]
)
