// Waveform measurements on one channel (millivolts, uniform sample period).
import Foundation

public struct WaveMeasurements: Equatable, Sendable {
    public var min: Double
    public var max: Double
    public var vpp: Double
    public var mean: Double
    public var rms: Double
    /// nil unless at least two rising edges were found.
    public var freqHz: Double?
    /// Percent of samples above the mid level; nil like `freqHz`.
    public var duty: Double?

    /// Min, max, Vpp, mean, RMS and, for a periodic signal, frequency and duty
    /// cycle. Nil for an empty capture.
    public init?(samples: [Double], sampleNs: Double) {
        let n = samples.count
        guard n > 0 else { return nil }
        var lo = Double.infinity
        var hi = -Double.infinity
        var sum = 0.0
        var sq = 0.0
        for v in samples {
            if v < lo { lo = v }
            if v > hi { hi = v }
            sum += v
            sq += v * v
        }
        min = lo
        max = hi
        vpp = hi - lo
        mean = sum / Double(n)
        rms = (sq / Double(n)).squareRoot()
        freqHz = nil
        duty = nil
        guard vpp > 0 else { return }
        // Rising crossings of the mid level with 10 % hysteresis.
        let mid = (hi + lo) / 2
        let hyst = vpp * 0.1
        var armed = samples[0] < mid - hyst
        var rises: [Double] = []
        var high = 0
        for i in 0..<n {
            let v = samples[i]
            if v > mid { high += 1 }
            if armed && v >= mid + hyst {
                // interpolate where the signal crossed `mid`
                var j = i
                while j > 0 && samples[j - 1] >= mid { j -= 1 }
                let a = samples[Swift.max(0, j - 1)]
                let b = samples[j]
                rises.append(Double(j - 1) + (b != a ? (mid - a) / (b - a) : 0.5))
                armed = false
            } else if !armed && v <= mid - hyst {
                armed = true
            }
        }
        if rises.count >= 2, let first = rises.first, let last = rises.last {
            let period = (last - first) / Double(rises.count - 1)
            freqHz = 1e9 / (period * sampleNs)
            duty = Double(high) / Double(n) * 100
        }
    }
}
