// Statistics of a series of readings: histogram, drift (least-squares
// slope) and the overlapping Allan deviation.
import Foundation

public struct Histogram: Equatable, Sendable {
    public var min: Double
    public var max: Double
    /// Bin width (1 for a constant series).
    public var width: Double
    public var counts: [Int]
    public var mean: Double
    /// Sample standard deviation (n - 1).
    public var std: Double
    public var n: Int

    /// Bins by the Freedman–Diaconis rule, between 5 and 60 of them, unless
    /// `bins` is given. Nil for no values.
    public init?(_ values: [Double], bins: Int = 0) {
        let n = values.count
        guard n > 0 else { return nil }
        let sorted = values.sorted()
        let lo = sorted[0]
        let hi = sorted[n - 1]
        var count = bins
        if count == 0 {
            let q = { (p: Double) in sorted[Swift.min(n - 1, Int((p * Double(n - 1)).rounded(.down)))] }
            let iqr = q(0.75) - q(0.25)
            let w = 2 * iqr / cbrt(Double(n))
            let c = w > 0 ? ((hi - lo) / w).rounded(.up) : Double(n).squareRoot().rounded(.up)
            count = c.isFinite ? Int(Swift.min(1e6, c)) : 60
        }
        count = hi > lo ? Swift.max(5, Swift.min(60, count)) : 1
        let width = hi > lo ? (hi - lo) / Double(count) : 1
        var counts = [Int](repeating: 0, count: count)
        for v in values {
            let x = ((v - lo) / width).rounded(.down)
            counts[x.isFinite ? Int(Swift.max(0, Swift.min(Double(count - 1), x))) : 0] += 1
        }
        var mean = 0.0
        for v in values { mean += v }
        mean /= Double(n)
        var sq = 0.0
        for v in values { sq += (v - mean) * (v - mean) }
        min = lo
        max = hi
        self.width = width
        self.counts = counts
        self.mean = mean
        std = n > 1 ? (sq / Double(n - 1)).squareRoot() : 0
        self.n = n
    }
}

/// y = intercept + slope · x by least squares; r2 = coefficient of determination.
public struct LinearFit: Equatable, Sendable {
    public var slope: Double
    public var intercept: Double
    public var r2: Double

    /// Nil below two points or when all x are equal.
    public init?(xs: [Double], ys: [Double]) {
        let n = Swift.min(xs.count, ys.count)
        guard n >= 2 else { return nil }
        var sx = 0.0, sy = 0.0
        for k in 0..<n {
            sx += xs[k]
            sy += ys[k]
        }
        let mx = sx / Double(n)
        let my = sy / Double(n)
        var sxx = 0.0, sxy = 0.0, syy = 0.0
        for k in 0..<n {
            sxx += (xs[k] - mx) * (xs[k] - mx)
            sxy += (xs[k] - mx) * (ys[k] - my)
            syy += (ys[k] - my) * (ys[k] - my)
        }
        guard sxx != 0 else { return nil }
        slope = sxy / sxx
        intercept = my - slope * mx
        r2 = syy > 0 ? sxy * sxy / (sxx * syy) : 1
    }
}

/// Drift of readings over time: slope per second, minute and hour.
public struct Drift: Equatable, Sendable {
    public var perS: Double
    public var perMin: Double
    public var perHour: Double
    public var r2: Double

    /// `times` in milliseconds.
    public init?(times: [Double], values: [Double]) {
        guard let t0 = times.first, let fit = LinearFit(xs: times.map { ($0 - t0) / 1000 }, ys: values) else {
            return nil
        }
        perS = fit.slope
        perMin = fit.slope * 60
        perHour = fit.slope * 3600
        r2 = fit.r2
    }
}

public struct AllanPoint: Equatable, Sendable {
    /// Averaging time, s.
    public var tau: Double
    public var adev: Double
    /// Number of differences averaged.
    public var terms: Int
}

public enum Statistics {
    /// Overlapping Allan deviation of equally spaced readings `y` (period
    /// `tau0` s) for averaging times tau = m·tau0, m = 1, 2, 4, … while at
    /// least `minTerms` differences remain.
    public static func allanDeviation(_ y: [Double], tau0: Double = 1, minTerms: Int = 3) -> [AllanPoint] {
        let n = y.count
        var x = [Double](repeating: 0, count: n + 1)   // cumulative sums
        for k in 0..<n { x[k + 1] = x[k] + y[k] }
        var out: [AllanPoint] = []
        var m = 1
        while n - 2 * m + 1 >= minTerms {
            var s = 0.0
            let terms = n - 2 * m + 1
            for j in 0..<terms {
                let d = x[j + 2 * m] - 2 * x[j + m] + x[j]
                s += d * d
            }
            out.append(AllanPoint(tau: Double(m) * tau0, adev: (s / (2 * Double(m * m) * Double(terms))).squareRoot(),
                                  terms: terms))
            m *= 2
        }
        return out
    }

    /// Typical spacing of sample times (ms in, seconds out): the median of the differences.
    public static func medianStep(_ times: [Double]) -> Double? {
        guard times.count >= 2 else { return nil }
        var d: [Double] = []
        for k in 1..<times.count { d.append(times[k] - times[k - 1]) }
        d.sort()
        return d[d.count / 2] / 1000
    }
}
