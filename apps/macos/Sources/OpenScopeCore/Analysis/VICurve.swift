// XY display and V-I curve tracer. The DUT sits in series with a shunt:
// CH1 across the DUT (voltage), CH2 across the shunt (current = V / R).
import Foundation

public struct XYPairs: Equatable, Sendable {
    /// Volts (CH1).
    public var x: [Double]
    /// Volts (CH2), or amps when a shunt is given.
    public var y: [Double]

    public init(x: [Double], y: [Double]) {
        self.x = x
        self.y = y
    }

    /// Pairs CH1 with CH2 (millivolts in), CH2 divided by `shuntOhm` when set.
    public init(ch1Mv: [Double], ch2Mv: [Double], shuntOhm: Double? = nil) {
        let n = min(ch1Mv.count, ch2Mv.count)
        let shunt = shuntOhm.flatMap { $0 != 0 ? $0 : nil }
        x = (0..<n).map { ch1Mv[$0] / 1000 }
        y = (0..<n).map { k -> Double in
            let volts = ch2Mv[k] / 1000
            return shunt.map { volts / $0 } ?? volts
        }
    }
}

public enum VICurve {
    /// A symmetric 1-2-5 axis range that holds |values| (with 10 % room).
    public static func niceRange(_ values: [Double]) -> Double {
        var m = 0.0
        for v in values where abs(v) > m { m = abs(v) }
        guard m > 0 else { return 1 }
        m *= 1.1
        let p = pow(10, floor(log10(m)))
        for f in [1.0, 2, 5, 10] where m <= f * p { return f * p }
        return 10 * p
    }
}

/// Summary of a V-I curve: the slope resistance (least squares through all
/// points), peak voltage / current, and the forward and reverse knees, where
/// |I| first exceeds 10 % of its peak (the diode / zener voltage).
public struct VISummary: Equatable, Sendable {
    /// Slope resistance; infinite for a flat curve.
    public var ohms: Double
    public var linear: Bool
    public var r2: Double
    public var vMax: Double
    public var iMax: Double
    public var kneeFwd: Double?
    public var kneeRev: Double?

    /// `v` volts, `i` amps. Nil for no points.
    public init?(v: [Double], i: [Double]) {
        let n = min(v.count, i.count)
        guard n > 0 else { return nil }
        var sv = 0.0, si = 0.0, svv = 0.0, svi = 0.0, sii = 0.0
        var vm = 0.0, im = 0.0
        for k in 0..<n {
            sv += v[k]
            si += i[k]
            svv += v[k] * v[k]
            svi += v[k] * i[k]
            sii += i[k] * i[k]
            vm = max(vm, abs(v[k]))
            im = max(im, abs(i[k]))
        }
        let dn = Double(n)
        let cov = svi / dn - (sv / dn) * (si / dn)
        let varV = svv / dn - (sv / dn) * (sv / dn)
        let varI = sii / dn - (si / dn) * (si / dn)
        let slope = varV > 0 ? cov / varV : 0   // A per V
        r2 = varV > 0 && varI > 0 ? cov * cov / (varV * varI) : 0
        var fwd: Double?
        var rev: Double?
        let lim = im * 0.1
        for k in 0..<n {
            if i[k] > lim && v[k] > 0 && (fwd.map { v[k] < $0 } ?? true) { fwd = v[k] }
            if i[k] < -lim && v[k] < 0 && (rev.map { v[k] > $0 } ?? true) { rev = v[k] }
        }
        ohms = slope != 0 ? 1 / slope : .infinity
        linear = r2 > 0.98
        vMax = vm
        iMax = im
        kneeFwd = im > 0 ? fwd : nil
        kneeRev = im > 0 ? rev : nil
    }
}

/// What the curve looks like, for the label in the corner.
public enum VIKind: String, Sendable {
    case open, short, resistor, zener, diode, other

    public init(_ s: VISummary?) {
        guard let s, s.iMax > 0 else {
            self = .open
            return
        }
        if s.linear {
            self = abs(s.ohms) < 1 ? .short : .resistor
        } else if s.kneeFwd != nil && s.kneeRev != nil {
            self = .zener
        } else if s.kneeFwd != nil || s.kneeRev != nil {
            self = .diode
        } else {
            self = .other
        }
    }
}
