// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "DGRHost",
    platforms: [.macOS(.v14)],
    targets: [
        // The portable C core of the Vita app (links to vita/src/core), so both sides run the same code.
        .target(name: "CDGR"),
        .target(name: "DGRCore", dependencies: ["CDGR"]),
        .executableTarget(name: "dgr-host", dependencies: ["DGRCore"]),
        .executableTarget(name: "DGRApp", dependencies: ["DGRCore", "CDGR"]),
        .executableTarget(name: "dgr-testclient", dependencies: ["DGRCore"]),
        .executableTarget(name: "dgr-testpattern"),
        .testTarget(name: "DGRCoreTests", dependencies: ["DGRCore", "CDGR"]),
    ],
    swiftLanguageVersions: [.v5]
)
