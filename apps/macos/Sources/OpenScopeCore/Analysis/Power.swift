// Power from a capture: CH1 = voltage (through a ×1 / ×10 probe), CH2 =
// current as a voltage (shunt or clamp, `ampsPerVolt`). Averages are taken
// over whole periods of the voltage when it is periodic.
import Foundation

public struct PowerAnalysis: Equatable, Sendable {
    /// Instantaneous power per sample, W.
    public var p: [Double]
    public var pAvg: Double
    /// Largest |p| (with its sign).
    public var pPeak: Double
    public var vRms: Double
    public var iRms: Double
    /// S = Vrms · Irms, VA.
    public var apparent: Double
    /// Q = sqrt(S² - P²), var.
    public var reactive: Double
    /// Power factor P / S; nil without current.
    public var pf: Double?
    /// Whole periods averaged over (0: the whole capture).
    public var periods: Int
    public var freqHz: Double?
    /// pAvg over the whole capture, J.
    public var energyJ: Double
    public var durationS: Double

    /// Rising crossings of the mid level with 5 % hysteresis (sample indices).
    static func risingCrossings(_ v: [Double]) -> [Int] {
        guard let lo = v.min(), let hi = v.max() else { return [] }
        let mid = (lo + hi) / 2
        let h = (hi - lo) * 0.05
        var out: [Int] = []
        var armed = v[0] < mid - h
        for i in 1..<max(1, v.count) {
            if armed && v[i] >= mid {
                out.append(i)
                armed = false
            } else if !armed && v[i] < mid - h {
                armed = true
            }
        }
        return hi - lo > 0 ? out : []
    }

    /// `ch1Mv` / `ch2Mv`: millivolts at the channel inputs. Nil below two samples.
    public init?(ch1Mv: [Double], ch2Mv: [Double], sampleNs: Double, probe: Double = 1, ampsPerVolt: Double = 1) {
        let n = min(ch1Mv.count, ch2Mv.count)
        guard n >= 2 else { return nil }
        var v = [Double](repeating: 0, count: n)
        var i = [Double](repeating: 0, count: n)
        var p = [Double](repeating: 0, count: n)
        for k in 0..<n {
            v[k] = ch1Mv[k] / 1000 * probe
            i[k] = ch2Mv[k] / 1000 * ampsPerVolt
            p[k] = v[k] * i[k]
        }
        let rises = Self.risingCrossings(v)
        let whole = rises.count >= 2
        let a = whole ? rises[0] : 0
        let b = whole ? rises[rises.count - 1] : n
        var sp = 0.0
        var sv2 = 0.0
        var si2 = 0.0
        var peak = 0.0
        for k in a..<b {
            sp += p[k]
            sv2 += v[k] * v[k]
            si2 += i[k] * i[k]
        }
        for x in p where abs(x) > abs(peak) { peak = x }
        let m = Double(b - a)
        let avg = sp / m
        let dt = sampleNs / 1e9
        self.p = p
        pAvg = avg
        pPeak = peak
        vRms = (sv2 / m).squareRoot()
        iRms = (si2 / m).squareRoot()
        let s = vRms * iRms
        apparent = s
        reactive = max(0, s * s - avg * avg).squareRoot()
        pf = s > 0 ? avg / s : nil
        periods = whole ? rises.count - 1 : 0
        freqHz = whole ? Double(rises.count - 1) / (m * dt) : nil
        energyJ = avg * Double(n) * dt   // over the whole capture
        durationS = Double(n) * dt
    }
}
