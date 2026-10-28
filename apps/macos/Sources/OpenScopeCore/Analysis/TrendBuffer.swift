// Time series of samples (t, v) with a fixed capacity (ring buffer). Times
// are increasing, so a time window is found by binary search.

public struct TrendPoint: Equatable, Sendable {
    public var t: Double
    public var v: Double

    public init(t: Double, v: Double) {
        self.t = t
        self.v = v
    }
}

/// A log marker drawn on the chart.
public struct TrendMark: Equatable, Sendable {
    public var t: Double
    public var text: String
}

/// Min / max of the samples falling in one pixel column.
public struct TrendColumn: Equatable, Sendable {
    /// Time of the last sample in the column.
    public var t: Double
    public var lo: Double
    public var hi: Double
    public var first: Double
    public var last: Double
}

public struct TrendColumns: Equatable, Sendable {
    public var cols: [TrendColumn]
    /// Overall range (infinite when empty).
    public var min: Double
    public var max: Double
}

public struct TrendBuffer: Equatable, Sendable {
    public static let maxMarks = 500

    public let capacity: Int
    private var ts: [Double]
    private var vs: [Double]
    /// Index of the oldest sample.
    private var head = 0
    public private(set) var count = 0
    /// Unit family of the series (V, Ω, ...).
    public private(set) var base = ""
    public private(set) var marks: [TrendMark] = []

    public init(capacity: Int = 100_000) {
        self.capacity = Swift.max(1, capacity)
        ts = [Double](repeating: 0, count: self.capacity)
        vs = [Double](repeating: 0, count: self.capacity)
    }

    public var isEmpty: Bool { count == 0 }

    public mutating func clear(base: String = "") {
        head = 0
        count = 0
        self.base = base
        marks = []
    }

    public mutating func mark(t: Double, text: String) {
        marks.append(TrendMark(t: t, text: text))
        if marks.count > Self.maxMarks { marks.removeFirst() }
    }

    /// Starts a new series when the unit family changes (V -> Ω).
    public mutating func push(t: Double, v: Double, base: String) {
        if base != self.base { clear(base: base) }
        let i = (head + count) % capacity
        ts[i] = t
        vs[i] = v
        if count < capacity {
            count += 1
        } else {
            head = (head + 1) % capacity
        }
    }

    public mutating func push(_ sample: MeterSample) {
        push(t: sample.t, v: sample.v, base: sample.base)
    }

    /// The k-th sample, oldest first.
    public func at(_ k: Int) -> TrendPoint {
        let i = (head + k) % capacity
        return TrendPoint(t: ts[i], v: vs[i])
    }

    public var first: TrendPoint? { count > 0 ? at(0) : nil }
    public var last: TrendPoint? { count > 0 ? at(count - 1) : nil }

    /// All samples, oldest first.
    public var points: [TrendPoint] { (0..<count).map(at) }

    /// Index of the first sample with t >= t0.
    public func lowerBound(_ t0: Double) -> Int {
        var lo = 0
        var hi = count
        while lo < hi {
            let mid = (lo + hi) >> 1
            if at(mid).t < t0 { lo = mid + 1 } else { hi = mid }
        }
        return lo
    }

    /// Min/max per pixel column between t0 and t1, so drawing costs O(width)
    /// whatever the number of samples.
    public func columns(t0: Double, t1: Double, width: Int) -> TrendColumns {
        var cols: [TrendColumn] = []
        var lo = Double.infinity
        var hi = -Double.infinity
        let span = Swift.max(1, t1 - t0)
        let w = Swift.max(1, width)
        var colIndex = -1
        var k = lowerBound(t0)
        while k < count {
            let p = at(k)
            if p.t > t1 { break }
            let c = Swift.min(w - 1, Int(((p.t - t0) / span * Double(w)).rounded(.down)))
            if c != colIndex || cols.isEmpty {
                cols.append(TrendColumn(t: p.t, lo: p.v, hi: p.v, first: p.v, last: p.v))
                colIndex = c
            } else {
                let j = cols.count - 1
                if p.v < cols[j].lo { cols[j].lo = p.v }
                if p.v > cols[j].hi { cols[j].hi = p.v }
                cols[j].last = p.v
                cols[j].t = p.t
            }
            if p.v < lo { lo = p.v }
            if p.v > hi { hi = p.v }
            k += 1
        }
        return TrendColumns(cols: cols, min: lo, max: hi)
    }

    /// Sample nearest to time t (for the hover tooltip).
    public func nearest(_ t: Double) -> TrendPoint? {
        guard count > 0 else { return nil }
        let k = lowerBound(t)
        if k <= 0 { return at(0) }
        if k >= count { return at(count - 1) }
        let a = at(k - 1)
        let b = at(k)
        return t - a.t <= b.t - t ? a : b
    }
}
