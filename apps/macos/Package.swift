// swift-tools-version:5.10
// OpenScope for macOS: native SwiftUI companion for the FNIRSI 2C23T running
// the OpenScope firmware. OpenScopeCore holds everything testable (serial
// link, protocol, session, analysis, servers); OpenScope is the app.
import PackageDescription

let settings: [SwiftSetting] = [.enableUpcomingFeature("BareSlashRegexLiterals")]

let package = Package(
    name: "OpenScope",
    platforms: [.macOS(.v14)],
    products: [
        .executable(name: "OpenScope", targets: ["OpenScope"]),
        .library(name: "OpenScopeCore", targets: ["OpenScopeCore"]),
    ],
    targets: [
        .target(name: "OpenScopeCore", path: "Sources/OpenScopeCore", swiftSettings: settings),
        .executableTarget(name: "OpenScope", dependencies: ["OpenScopeCore"], path: "Sources/OpenScope",
                         swiftSettings: settings),
        .testTarget(
            name: "OpenScopeCoreTests",
            dependencies: ["OpenScopeCore"],
            path: "Tests/OpenScopeCoreTests",
            swiftSettings: settings
        ),
    ]
)
