// Servo tester on the generator's square wave. The firmware takes the duty
// cycle in whole percent, which at 50 Hz is a 0.2 ms step; trimming the frame
// rate as well (servos accept 40..60 Hz) gets the pulse within a few µs.

public struct ServoSettings: Equatable, Sendable {
    public var freqHz: Int
    /// Whole percent.
    public var duty: Int
    /// The pulse that is produced, ms.
    public var pulseMs: Double
    /// |produced - wanted|, µs.
    public var errorUs: Double

    public init(freqHz: Int, duty: Int, pulseMs: Double, errorUs: Double) {
        self.freqHz = freqHz
        self.duty = duty
        self.pulseMs = pulseMs
        self.errorUs = errorUs
    }
}

public enum Servo {
    public static let minMs = 0.5
    public static let maxMs = 2.5
    public static let centerMs = 1.5

    /// Generator frequency and duty for a pulse width (clamped to 0.5..2.5 ms).
    /// Nil only when no whole-percent duty fits between `minHz` and `maxHz`.
    public static func settings(pulseMs: Double, minHz: Int = 40, maxHz: Int = 60, preferHz: Int = 50) -> ServoSettings? {
        let p = max(minMs, min(maxMs, pulseMs))
        var best: (ServoSettings, Double)?
        for duty in 1...15 {
            // pulse = duty/100 · 1000/f ms  ->  f = 10·duty / pulse
            let f = Int(JSFormat.round(10 * Double(duty) / p))
            if f < minHz || f > maxHz { continue }
            let got = 10 * Double(duty) / Double(f)
            let err = abs(got - p) * 1000
            let score = err + Double(abs(f - preferHz)) * 0.05   // ties: closest to 50 Hz
            if best.map({ score < $0.1 }) ?? true {
                best = (ServoSettings(freqHz: f, duty: duty, pulseMs: got, errorUs: err), score)
            }
        }
        return best?.0
    }

    /// Back-and-forth sweep position (ms) at `t` seconds for a period of `periodS`.
    public static func sweepPulse(t: Double, periodS: Double = 4, lo: Double = 1.0, hi: Double = 2.0) -> Double {
        let phase = t.truncatingRemainder(dividingBy: periodS) / periodS
        let tri = phase < 0.5 ? phase * 2 : 2 - phase * 2
        return lo + (hi - lo) * tri
    }
}
