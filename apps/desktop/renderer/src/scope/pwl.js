// Captured waveform -> SPICE piecewise-linear source (LTspice: "PWL file=").
// Time in seconds, value in volts, one "t v" pair per line.

export function toPwl(samplesMv, sampleNs, { decimate = 1 } = {}) {
  const step = Math.max(1, Math.floor(decimate));
  const lines = [`* OpenScope F2C23T capture, ${samplesMv.length} samples, ${sampleNs} ns/sample`];
  for (let i = 0; i < samplesMv.length; i += step) {
    lines.push(`${((i * sampleNs) / 1e9).toExponential(6)} ${(samplesMv[i] / 1000).toFixed(4)}`);
  }
  return `${lines.join('\n')}\n`;
}
