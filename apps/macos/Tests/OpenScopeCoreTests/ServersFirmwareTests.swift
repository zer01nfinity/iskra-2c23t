// FirmwareImage and FlashLauncher: port of the firmware case in
// apps/desktop/test/main.test.mjs. Nothing is launched.
import Foundation
import XCTest
@testable import OpenScopeCore

final class ServersFirmwareTests: XCTestCase {
    static let repoRoot = URL(fileURLWithPath: #filePath).resolvingSymlinksInPath()
        .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
        .deletingLastPathComponent().deletingLastPathComponent()

    func image(sp: UInt32, reset: UInt32, size: Int = 4096, text: String = "") -> Data {
        var d = Data(count: size)
        for (i, w) in [sp, reset].enumerated() {
            for k in 0..<4 { d[i * 4 + k] = UInt8((w >> (8 * UInt32(k))) & 0xFF) }
        }
        d.replaceSubrange(512..<(512 + text.utf8.count), with: Data(text.utf8))
        return d
    }

    func testBuiltImagesPass() throws {
        let dist = Self.repoRoot.appendingPathComponent("dist")
        let files = (try? FileManager.default.contentsOfDirectory(atPath: dist.path))?.filter { $0.hasSuffix(".bin") } ?? []
        try XCTSkipIf(files.isEmpty, "no images in dist/")
        for f in files {
            let info = try FirmwareImage.inspect(Data(contentsOf: dist.appendingPathComponent(f)))
            XCTAssertEqual(info.hw == "HW4.0", f.contains("HW4.0"), f)
            XCTAssertTrue(info.version.hasPrefix("v20"), "\(f): \(info.version)")
            XCTAssertTrue(f.contains(info.version), "\(f): \(info.version)")
        }
    }

    func testBadImagesAreRefused() {
        XCTAssertThrowsError(try FirmwareImage.inspect(Data(count: 10))) { XCTAssertEqual($0 as? FirmwareError, .tooSmall) }
        XCTAssertThrowsError(try FirmwareImage.inspect(Data(count: 225 * 1024))) {
            XCTAssertEqual(($0 as? LocalizedError)?.errorDescription, "larger than 224 KB")
        }
        XCTAssertThrowsError(try FirmwareImage.inspect(image(sp: 0x1234_5678, reset: 0x0800_7101))) {
            XCTAssertTrue(($0 as? LocalizedError)?.errorDescription?.contains("stack pointer") == true)
        }
        XCTAssertThrowsError(try FirmwareImage.inspect(image(sp: 0x2003_6002, reset: 0x0800_7101))) {
            XCTAssertEqual($0 as? FirmwareError, .badStackPointer)   // not word aligned
        }
        XCTAssertThrowsError(try FirmwareImage.inspect(image(sp: 0x2003_6000, reset: 0x0800_7100))) {
            XCTAssertEqual($0 as? FirmwareError, .notThumb)
        }
        XCTAssertThrowsError(try FirmwareImage.inspect(image(sp: 0x2003_6000, reset: 0x0800_0101))) {   // into the bootloader
            XCTAssertTrue(($0 as? LocalizedError)?.errorDescription?.contains("outside") == true)
        }
    }

    func testBaseAndVersion() throws {
        let hw4 = try FirmwareImage.inspect(image(sp: 0x2003_6000, reset: 0x0800_7135, text: "xx v2026.10.1-u10\0"))
        XCTAssertEqual(hw4.base, 0x0800_7000)
        XCTAssertEqual(hw4.hw, "HW4.0")
        XCTAssertEqual(hw4.version, "v2026.10.1-u10")
        XCTAssertEqual(hw4.size, 4096)
        XCTAssertEqual(hw4.stackPointer, 0x2003_6000)
        let lt = try FirmwareImage.inspect(image(sp: 0x2000_8000, reset: 0x0800_8201, text: "v12.1.1 v2026.3.12-ux"))
        XCTAssertEqual(lt.hw, "LT / older")
        XCTAssertEqual(lt.version, "v2026.3.12")
        XCTAssertEqual(try FirmwareImage.inspect(image(sp: 0x2000_8000, reset: 0x0800_8201)).version, "")
        XCTAssertEqual(FirmwareImage.findVersion(Array("v20261.1.1 v2026.1".utf8)), "")
    }

    func testShellQuoteAndScript() {
        XCTAssertEqual(FlashLauncher.shellQuote("it's"), #"'it'\''s'"#)
        XCTAssertEqual(FlashLauncher.shellQuote(""), "''")
        let s = FlashLauncher.script(repoRoot: "/repo", imagePath: "/tmp/a b'.bin")
        XCTAssertEqual(s, """
        #!/bin/zsh
        cd '/repo' || exit 1
        python3 scripts/flash_macos.py --wait 600 '/tmp/a b'\\''.bin'
        echo
        read -k1 "?Press any key to close…"

        """)
    }

    func testLaunchWritesScriptAndOpensIt() throws {
        let fm = FileManager.default
        let repo = fm.temporaryDirectory.appendingPathComponent("openscope-test-\(UUID().uuidString)")
        defer { try? fm.removeItem(at: repo) }
        try fm.createDirectory(at: repo, withIntermediateDirectories: true)
        let image = repo.appendingPathComponent("fw $(x).bin")
        final class Opened: @unchecked Sendable { var url: URL? }
        let opened = Opened()
        let launcher = FlashLauncher(repoRoot: repo) { opened.url = $0 }
        XCTAssertThrowsError(try launcher.launch(image: image)) { XCTAssertEqual($0 as? FirmwareError, .flasherMissing) }
        XCTAssertNil(opened.url)

        try fm.createDirectory(at: repo.appendingPathComponent("scripts"), withIntermediateDirectories: true)
        fm.createFile(atPath: repo.appendingPathComponent("scripts/flash_macos.py").path, contents: Data())
        let file = try launcher.launch(image: image)
        defer { try? fm.removeItem(at: file.deletingLastPathComponent()) }
        XCTAssertEqual(opened.url, file)
        XCTAssertEqual(file.lastPathComponent, "flash.command")
        let text = try String(contentsOf: file, encoding: .utf8)
        XCTAssertEqual(text, FlashLauncher.script(repoRoot: repo.path, imagePath: image.path))
        XCTAssertTrue(text.contains("'\(image.path)'"))
        let mode = try XCTUnwrap(fm.attributesOfItem(atPath: file.path)[.posixPermissions] as? Int)
        XCTAssertEqual(mode & 0o777, 0o700)
    }
}
