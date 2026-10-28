// Pass/fail mask test: a band of ± tolerance around a learned waveform,
// widened by `slack` samples in time so jitter does not fail it.

public struct WaveMask: Equatable, Sendable, Codable {
    public var lo: [Double]
    public var hi: [Double]
    public var tolMv: Double
    public var slack: Int

    /// Learns a mask from one capture (millivolts).
    public init(learning samples: [Double], tolMv: Double, slack: Int = 2) {
        let n = samples.count
        var lo = [Double](repeating: 0, count: n)
        var hi = [Double](repeating: 0, count: n)
        let s = max(0, slack)
        for i in 0..<n {
            var a = Double.infinity
            var b = -Double.infinity
            for j in max(0, i - s)...min(n - 1, i + s) {
                a = min(a, samples[j])
                b = max(b, samples[j])
            }
            lo[i] = a - tolMv
            hi[i] = b + tolMv
        }
        self.lo = lo
        self.hi = hi
        self.tolMv = tolMv
        self.slack = slack
    }

    /// Checks one capture against the mask.
    public func check(_ samples: [Double]) -> MaskResult {
        let n = min(lo.count, samples.count)
        var violations = 0
        var first: Int?
        for i in 0..<n where samples[i] < lo[i] || samples[i] > hi[i] {
            violations += 1
            if first == nil { first = i }
        }
        return MaskResult(violations: violations, first: first)
    }
}

public struct MaskResult: Equatable, Sendable {
    public var violations: Int
    /// Index of the first sample outside the mask (JS: -1 when none).
    public var first: Int?
    public var pass: Bool { violations == 0 }

    public init(violations: Int, first: Int?) {
        self.violations = violations
        self.first = first
    }
}

/// Runs the mask over successive captures and counts passes and failures.
public struct MaskTester: Equatable, Sendable {
    public private(set) var mask: WaveMask?
    public private(set) var passed = 0
    public private(set) var failed = 0
    public private(set) var last: MaskResult?

    public init() {}

    public mutating func reset() {
        self = MaskTester()
    }

    public mutating func learn(_ samples: [Double], tolMv: Double, slack: Int = 2) {
        mask = WaveMask(learning: samples, tolMv: tolMv, slack: slack)
        passed = 0
        failed = 0
        last = nil
    }

    /// Nil until a mask was learned.
    @discardableResult
    public mutating func check(_ samples: [Double]) -> MaskResult? {
        guard let mask else { return nil }
        let r = mask.check(samples)
        last = r
        if r.pass { passed += 1 } else { failed += 1 }
        return r
    }
}
