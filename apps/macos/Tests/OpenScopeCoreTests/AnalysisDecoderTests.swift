// Ported from apps/desktop/test/analysis.test.mjs: UART, I²C and SPI decoders.
import XCTest
@testable import OpenScopeCore

final class AnalysisDecoderTests: XCTestCase {
    private func bytesOf(_ s: String) -> [UInt8] { Array(s.utf8) }

    /// The same pseudo-random noise as the JS tests (same double arithmetic).
    private func noisy(_ a: [Double], amp: Double = 60, seed: Double = 1) -> [Double] {
        var x = seed
        return a.map { v in
            x = (x * 1_103_515_245 + 12345).truncatingRemainder(dividingBy: 2_147_483_648)
            return v + (x / 2_147_483_648 - 0.5) * 2 * amp
        }
    }

    private func values(_ frames: [DecodedFrame]) -> [Int] { frames.compactMap(\.value) }

    func testDigitizeThresholdHysteresisFlatLine() throws {
        let lv = try XCTUnwrap(BusDecoder.digitize([0, 3300, 1700, 1600, 0, 1700, 3000]))
        XCTAssertEqual(lv, [0, 1, 1, 1, 0, 0, 1])   // 1600 / 1700 are inside the band: no change
        XCTAssertNil(BusDecoder.digitize([Double](repeating: 1200, count: 50)))
        XCTAssertNil(BusDecoder.digitize([]))
        XCTAssertEqual(BusDecoder.digitize([10, 20, 30], threshold: 15), [0, 1, 1])
        XCTAssertEqual(BusDecoder.edges([0, 1, 1, 0]), [LogicEdge(i: 1, rise: true), LogicEdge(i: 3, rise: false)])
    }

    func testUARTBytesAutoBaudNoiseInversionParityFraming() throws {
        let text = "Hi\r\n"
        let n = 2048
        let w = BusDecoder.synthUART(bytesOf(text), baud: 115_200, sampleNs: 1000, n: n)
        let r = BusDecoder.decodeUART(samples: noisy(w), sampleNs: 1000)
        XCTAssertEqual(r.baud, 115_200)
        XCTAssertEqual(values(r.frames), bytesOf(text).map(Int.init))
        XCTAssertTrue(r.frames.allSatisfy { $0.error == nil })
        XCTAssertEqual(BusDecoder.framesText(r.frames), "Hi\\r\\n")
        XCTAssertEqual(BusDecoder.autoBaud(try XCTUnwrap(BusDecoder.digitize(w)), sampleNs: 1000), 115_200)
        XCTAssertLessThan(r.frames[0].start, r.frames[0].end)
        XCTAssertEqual(r.frames[0].startSeconds(sampleNs: 1000), Double(r.frames[0].start) * 1e-6, accuracy: 1e-15)
        // idle-low line, decoded with `invert`
        let inv = w.map { 3300 - $0 }
        XCTAssertEqual(values(BusDecoder.decodeUART(samples: inv, sampleNs: 1000,
                                                    options: UARTOptions(baud: 115_200, invert: true)).frames),
                       bytesOf(text).map(Int.init))
        // a frame cut by the end of the capture is not reported
        let cut = BusDecoder.synthUART(bytesOf("AB"), baud: 115_200, sampleNs: 1000, n: 120)
        XCTAssertEqual(values(BusDecoder.decodeUART(samples: cut, sampleNs: 1000, options: UARTOptions(baud: 115_200)).frames),
                       [0x41])
        // framing error: the stop bit held low
        var bad = BusDecoder.synthUART([0x55], baud: 9600, sampleNs: 2000, n: 2048)
        let bit = 1e9 / 9600 / 2000
        for i in Int(JSFormat.round(2 * bit + 9 * bit))..<Int(JSFormat.round(2 * bit + 10 * bit)) { bad[i] = 0 }
        XCTAssertEqual(BusDecoder.decodeUART(samples: bad, sampleNs: 2000, options: UARTOptions(baud: 9600)).frames.first?.error,
                       .framing)
        // even parity: 0x55 has four ones -> parity bit 0
        var par = [Double](repeating: 3300, count: 2048)
        let bits = [0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1]   // start, 0x55 LSB first, parity 1 (wrong for even), stop
        for (k, b) in bits.enumerated() {
            for i in (20 + k * 20)..<(40 + k * 20) { par[i] = b != 0 ? 3300 : 0 }
        }
        let pr = BusDecoder.decodeUART(samples: par, sampleNs: 1000, options: UARTOptions(baud: 50000, parity: .even))
        XCTAssertEqual(pr.frames.first?.value, 0x55)
        XCTAssertEqual(pr.frames.first?.error, .parity)
        XCTAssertNil(BusDecoder.decodeUART(samples: par, sampleNs: 1000, options: UARTOptions(baud: 50000, parity: .odd))
            .frames.first?.error)
        XCTAssertEqual(BusDecoder.frameLabel(pr.frames[0]), "0x55 'U' ✗")
        XCTAssertEqual(BusDecoder.decodeUART(samples: [Double](repeating: 0, count: 100), sampleNs: 1000).frames, [])
        XCTAssertNil(BusDecoder.decodeUART(samples: [Double](repeating: 0, count: 100), sampleNs: 1000).baud)
        XCTAssertEqual(BusDecoder.decodeUART(samples: w, sampleNs: 0, options: UARTOptions(baud: 9600)).frames, [])
    }

    func testI2CStartAddressRWDataAckNackStop() throws {
        let (scl, sda) = BusDecoder.synthI2C(addr: 0x48, rw: 0, bytes: [0x01, 0xA5], nack: [1], bitSamples: 20, n: 1200)
        let frames = BusDecoder.decodeI2C(scl: noisy(scl, amp: 40), sda: noisy(sda, amp: 40, seed: 7))
        XCTAssertEqual(frames.map(\.kind), [.start, .addr, .data, .data, .stop])
        XCTAssertEqual(frames[1].value, 0x48)
        XCTAssertEqual(frames[1].rw, .write)
        XCTAssertEqual(frames[1].ack, true)
        XCTAssertEqual([frames[2].value, frames[3].value], [0x01, 0xA5])
        XCTAssertEqual(frames[3].ack, false)
        XCTAssertEqual(BusDecoder.frameLabel(frames[1]), "@48W")
        XCTAssertEqual(frames[3].label, "0xA5!")
        XCTAssertEqual(frames[0].label, "S")
        XCTAssertEqual(frames[4].label, "P")
        let rd = BusDecoder.synthI2C(addr: 0x3C, rw: 1, bytes: [0x41], n: 800)
        let f2 = BusDecoder.decodeI2C(scl: rd.scl, sda: rd.sda)
        XCTAssertEqual(f2[1].rw, .read)
        XCTAssertEqual(f2[2].label, "0x41 'A'")
        XCTAssertEqual(BusDecoder.decodeI2C(scl: [Double](repeating: 3300, count: 10), sda: sda), [])
    }

    func testSPIAllFourModesGapsBetweenBytes() {
        let bytes: [UInt8] = [0x9F, 0x00, 0xFF, 0x5A, 0x81]
        for mode in 0..<4 {
            let cpol = mode >> 1
            let cpha = mode & 1
            let (clk, mosi) = BusDecoder.synthSPI(bytes, cpol: cpol, cpha: cpha, bitSamples: 16, n: 2048, gap: 3)
            let r = BusDecoder.decodeSPI(clk: noisy(clk, amp: 30), mosi: noisy(mosi, amp: 30, seed: 3),
                                         options: SPIOptions(mode: mode))
            XCTAssertEqual(values(r.frames), bytes.map(Int.init), "mode \(mode)")
            XCTAssertEqual(r.periodSamples, 16, "mode \(mode)")
        }
        // the wrong clock phase samples on the other edge: shifted bits
        let (clk, mosi) = BusDecoder.synthSPI([0x9F, 0x5A], cpol: 0, cpha: 0, n: 1024)
        XCTAssertNotEqual(values(BusDecoder.decodeSPI(clk: clk, mosi: mosi, options: SPIOptions(cpol: 0, cpha: 1)).frames),
                          [0x9F, 0x5A])
        // LSB first reverses the bits
        XCTAssertEqual(values(BusDecoder.decodeSPI(clk: clk, mosi: mosi, options: SPIOptions(lsbFirst: true)).frames),
                       [0xF9, 0x5A])
        XCTAssertEqual(BusDecoder.decodeSPI(clk: [0, 0], mosi: [0, 0]).frames, [])
    }

    func testDecodedFramesAsCsvAndText() {
        let frames = [
            DecodedFrame(kind: .data, value: 0x41, start: 10, end: 20),
            DecodedFrame(kind: .addr, value: 0x48, start: 30, end: 40, ack: true, rw: .write),
        ]
        XCTAssertEqual(BusDecoder.framesCsv(frames, sampleNs: 1000),
                       "index,time_us,kind,value_hex,char,ack,rw,error\n0,10.000,data,0x41,A,,,\n1,30.000,addr,0x48,H,ACK,W,\n")
        let mixed = [0x41, 0x0A, 0x0D, 0x01, 0x2C].map { DecodedFrame(kind: .data, value: $0, start: 0, end: 0) }
            + [DecodedFrame(kind: .stop, start: 0, end: 0)]
        XCTAssertEqual(BusDecoder.framesText(mixed), "A\\n\\r\\x01,")
        XCTAssertTrue(BusDecoder.framesCsv([mixed[4]], sampleNs: 1).hasSuffix(",data,0x2C,,,,\n"))
        XCTAssertEqual(DecodedFrame(kind: .restart, start: 0, end: 0).label, "Sr")
        XCTAssertEqual(DecodedFrame(kind: .addr, value: 0x50, start: 0, end: 0, ack: false, rw: .read).label, "@50R!")
    }
}
