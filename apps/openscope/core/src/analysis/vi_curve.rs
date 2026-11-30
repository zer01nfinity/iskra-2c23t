// XY display and V-I curve tracer. The DUT sits in series with a shunt:
// CH1 across the DUT (voltage), CH2 across the shunt (current = V / R).

#[derive(Debug, Clone, PartialEq, Default)]
pub struct XyPairs {
    /// Volts (CH1).
    pub x: Vec<f64>,
    /// Volts (CH2), or amps when a shunt is given.
    pub y: Vec<f64>,
}

impl XyPairs {
    /// Pairs CH1 with CH2 (millivolts in), CH2 divided by `shunt_ohm` when set (and not 0).
    pub fn from_channels(ch1_mv: &[f64], ch2_mv: &[f64], shunt_ohm: Option<f64>) -> Self {
        let n = ch1_mv.len().min(ch2_mv.len());
        let shunt = shunt_ohm.filter(|r| *r != 0.0);
        XyPairs {
            x: ch1_mv[..n].iter().map(|v| v / 1000.0).collect(),
            y: ch2_mv[..n]
                .iter()
                .map(|v| {
                    let volts = v / 1000.0;
                    shunt.map_or(volts, |r| volts / r)
                })
                .collect(),
        }
    }
}

/// A symmetric 1-2-5 axis range that holds |values| (with 10 % room).
pub fn nice_range(values: &[f64]) -> f64 {
    let mut m = 0.0_f64;
    for v in values {
        if v.abs() > m {
            m = v.abs();
        }
    }
    if m == 0.0 {
        return 1.0;
    }
    m *= 1.1;
    let p = 10f64.powf(m.log10().floor());
    for f in [1.0, 2.0, 5.0, 10.0] {
        if m <= f * p {
            return f * p;
        }
    }
    10.0 * p
}

/// Summary of a V-I curve: the slope resistance (least squares through all
/// points), peak voltage / current, and the forward and reverse knees, where
/// |I| first exceeds 10 % of its peak (the diode / zener voltage).
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct ViSummary {
    /// Slope resistance; infinite for a flat curve.
    pub ohms: f64,
    pub linear: bool,
    pub r2: f64,
    pub v_max: f64,
    pub i_max: f64,
    pub knee_fwd: Option<f64>,
    pub knee_rev: Option<f64>,
}

impl ViSummary {
    /// `v` volts, `i` amps. None for no points.
    pub fn new(v: &[f64], i: &[f64]) -> Option<Self> {
        let n = v.len().min(i.len());
        if n == 0 {
            return None;
        }
        let (mut sv, mut si, mut svv, mut svi, mut sii) = (0.0, 0.0, 0.0, 0.0, 0.0);
        let (mut vm, mut im) = (0.0_f64, 0.0_f64);
        for k in 0..n {
            sv += v[k];
            si += i[k];
            svv += v[k] * v[k];
            svi += v[k] * i[k];
            sii += i[k] * i[k];
            vm = vm.max(v[k].abs());
            im = im.max(i[k].abs());
        }
        let dn = n as f64;
        let cov = svi / dn - (sv / dn) * (si / dn);
        let var_v = svv / dn - (sv / dn) * (sv / dn);
        let var_i = sii / dn - (si / dn) * (si / dn);
        let slope = if var_v > 0.0 { cov / var_v } else { 0.0 }; // A per V
        let r2 = if var_v > 0.0 && var_i > 0.0 { cov * cov / (var_v * var_i) } else { 0.0 };
        let mut fwd: Option<f64> = None;
        let mut rev: Option<f64> = None;
        let lim = im * 0.1;
        for k in 0..n {
            if i[k] > lim && v[k] > 0.0 && fwd.is_none_or(|f| v[k] < f) {
                fwd = Some(v[k]);
            }
            if i[k] < -lim && v[k] < 0.0 && rev.is_none_or(|r| v[k] > r) {
                rev = Some(v[k]);
            }
        }
        Some(ViSummary {
            ohms: if slope != 0.0 { 1.0 / slope } else { f64::INFINITY },
            linear: r2 > 0.98,
            r2,
            v_max: vm,
            i_max: im,
            knee_fwd: if im > 0.0 { fwd } else { None },
            knee_rev: if im > 0.0 { rev } else { None },
        })
    }
}

/// What the curve looks like, for the label in the corner.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ViKind {
    Open,
    Short,
    Resistor,
    Zener,
    Diode,
    Other,
}

impl ViKind {
    pub fn of(s: Option<&ViSummary>) -> Self {
        let Some(s) = s.filter(|s| s.i_max > 0.0) else { return ViKind::Open };
        if s.linear {
            if s.ohms.abs() < 1.0 {
                ViKind::Short
            } else {
                ViKind::Resistor
            }
        } else if s.knee_fwd.is_some() && s.knee_rev.is_some() {
            ViKind::Zener
        } else if s.knee_fwd.is_some() || s.knee_rev.is_some() {
            ViKind::Diode
        } else {
            ViKind::Other
        }
    }

    pub fn as_str(self) -> &'static str {
        match self {
            ViKind::Open => "open",
            ViKind::Short => "short",
            ViKind::Resistor => "resistor",
            ViKind::Zener => "zener",
            ViKind::Diode => "diode",
            ViKind::Other => "other",
        }
    }
}
