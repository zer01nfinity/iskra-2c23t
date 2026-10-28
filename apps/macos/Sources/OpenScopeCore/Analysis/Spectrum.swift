// Magnitude spectrum of a real signal: Hann window, radix-2 FFT, amplitude
// in dBV (0 dBV = 1 V amplitude sine) per bin.
import Foundation

public enum FFT {
    /// In-place radix-2 FFT; both arrays must have the same power-of-two length.
    public static func inPlace(re: inout [Double], im: inout [Double]) {
        let n = re.count
        guard n > 1, im.count == n else { return }
        var j = 0
        for i in 1..<n {
            var bit = n >> 1
            while j & bit != 0 {
                j ^= bit
                bit >>= 1
            }
            j ^= bit
            if i < j {
                re.swapAt(i, j)
                im.swapAt(i, j)
            }
        }
        var len = 2
        while len <= n {
            let ang = -2 * Double.pi / Double(len)
            let wr = cos(ang)
            let wi = sin(ang)
            var i = 0
            while i < n {
                var cr = 1.0
                var ci = 0.0
                for k in 0..<(len / 2) {
                    let a = i + k
                    let b = a + len / 2
                    let tr = re[b] * cr - im[b] * ci
                    let ti = re[b] * ci + im[b] * cr
                    re[b] = re[a] - tr
                    im[b] = im[a] - ti
                    re[a] += tr
                    im[a] += ti
                    let nr = cr * wr - ci * wi
                    ci = cr * wi + ci * wr
                    cr = nr
                }
                i += len
            }
            len <<= 1
        }
    }
}

public struct Spectrum: Equatable, Sendable {
    public struct Peak: Equatable, Sendable {
        public var hz: Double
        public var db: Double
    }

    /// Width of one bin in Hz.
    public var binHz: Double
    /// dBV per bin, n/2 bins from DC.
    public var db: [Double]
    /// Highest bin above DC.
    public var peak: Peak

    /// `samplesMv`: one channel in millivolts. Uses the largest power of two
    /// that fits; nil below 16 samples.
    public init?(samplesMv: [Double], sampleNs: Double) {
        var n = 1
        while n * 2 <= samplesMv.count { n *= 2 }
        guard n >= 16 else { return nil }
        var re = [Double](repeating: 0, count: n)
        var im = [Double](repeating: 0, count: n)
        var mean = 0.0
        for i in 0..<n { mean += samplesMv[i] }
        mean /= Double(n)
        var wsum = 0.0
        for i in 0..<n {
            let w = 0.5 - 0.5 * cos(2 * Double.pi * Double(i) / Double(n - 1))
            wsum += w
            re[i] = (samplesMv[i] - mean) / 1000 * w
        }
        FFT.inPlace(re: &re, im: &im)
        var db = [Double](repeating: 0, count: n / 2)
        binHz = 1e9 / (sampleNs * Double(n))
        var pk = Peak(hz: 0, db: -.infinity)
        for k in 0..<(n / 2) {
            let amp = 2 * hypot(re[k], im[k]) / wsum
            db[k] = 20 * log10(Swift.max(amp, 1e-9))
            if k > 0 && db[k] > pk.db { pk = Peak(hz: Double(k) * binHz, db: db[k]) }
        }
        self.db = db
        peak = pk
    }
}
