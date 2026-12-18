"""Tests of the Mic Leveler DSP with real speech.

Builds test recordings from a speech WAV (any speech, at least ~75 s; it is
looped if shorter), runs them through the leveler with `MicLevelerTest process`
and checks the results with an independent BS.1770 loudness meter. Also plots
one session to <work dir>/session_test.png.

usage: python tests/run_tests.py <MicLevelerTest executable> <speech.wav> <work dir>

Needs numpy and scipy (and matplotlib for the plot).

Mic Leveler - automatic gain control for spoken word
Copyright (C) 2026 the Mic Leveler authors
SPDX-License-Identifier: AGPL-3.0-only
"""

import csv
import os
import subprocess
import sys

import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sig

TARGET = -20.0
FS = 48000


# ---------------------------------------------------------------- loudness meter
def k_weight(x, fs):
    f0, g, q = 1681.974450955533, 3.999843853973347, 0.7071752369554196
    k = np.tan(np.pi * f0 / fs)
    vh = 10 ** (g / 20)
    vb = vh ** 0.4996667741545416
    a0 = 1 + k / q + k * k
    b1 = [(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0]
    a1 = [1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0]
    f0, q = 38.13547087602444, 0.5003270373238773
    k = np.tan(np.pi * f0 / fs)
    a0 = 1 + k / q + k * k
    b2 = [1, -2, 1]
    a2 = [1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0]
    return sig.lfilter(b2, a2, sig.lfilter(b1, a1, x))


def integrated_lufs(x, fs):
    """BS.1770-4 gated integrated loudness of a mono signal."""
    y = k_weight(np.asarray(x, dtype=np.float64), fs)
    block, step = int(0.4 * fs), int(0.1 * fs)
    if len(y) < block:
        return -120.0
    ms = np.array([np.mean(y[i:i + block] ** 2) for i in range(0, len(y) - block + 1, step)])
    lk = -0.691 + 10 * np.log10(np.maximum(ms, 1e-20))
    ms = ms[lk > -70]
    if len(ms) == 0:
        return -120.0
    rel = -0.691 + 10 * np.log10(np.mean(ms)) - 10
    ms = ms[-0.691 + 10 * np.log10(ms) > rel]
    return -0.691 + 10 * np.log10(np.mean(ms))


def set_lufs(x, lufs):
    return x * 10 ** ((lufs - integrated_lufs(x, FS)) / 20)


def pink_noise(n, rng):
    b = [0.049922035, -0.095993537, 0.050612699, -0.004408786]
    a = [1, -2.494956002, 2.017265875, -0.522189400]
    return sig.lfilter(b, a, rng.standard_normal(n + 5000))[5000:]


def noise_at(n, lufs, rng):
    x = pink_noise(n, rng)
    y = k_weight(x, FS)
    return x * 10 ** ((lufs - (-0.691 + 10 * np.log10(np.mean(y ** 2)))) / 20)


# ---------------------------------------------------------------- helpers
def write(path, x, fs=FS):
    wavfile.write(path, fs, np.asarray(x, dtype=np.float32))


def run(exe, workdir, name, x, fs=FS, extra=()):
    inp = os.path.join(workdir, name + "_in.wav")
    out = os.path.join(workdir, name + "_out.wav")
    log = os.path.join(workdir, name + "_log.csv")
    write(inp, x, fs)
    subprocess.run([exe, "process", inp, out, log, *map(str, extra)], check=True)
    _, y = wavfile.read(out)
    with open(log) as f:
        rows = list(csv.DictReader(f))
    t = np.array([float(r["time"]) for r in rows])
    cols = {k: np.array([float(r[k]) for r in rows]) for k in rows[0] if k != "time"}
    return y, t, cols


results = []


def check(name, ok, detail):
    results.append((name, ok, detail))
    print(f"[{'PASS' if ok else 'FAIL'}] {name}: {detail}")


# ---------------------------------------------------------------- tests
def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    exe, speech_path, workdir = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]
    os.makedirs(workdir, exist_ok=True)
    rng = np.random.default_rng(1)

    sr, s = wavfile.read(speech_path)
    s = s.astype(np.float64) / (32768.0 if s.dtype == np.int16 else 1.0)
    if s.ndim > 1:
        s = s.mean(axis=1)
    if sr != FS:
        g = np.gcd(int(sr), FS)
        s = sig.resample_poly(s, FS // g, int(sr) // g)
    if len(s) < 75 * FS:
        s = np.tile(s, int(np.ceil(75 * FS / len(s))))
    seg = [s[i * 25 * FS:(i + 1) * 25 * FS] for i in range(3)]

    # 0. Meter calibration: 1 kHz sine at -20 dBFS peak in mono = -23.0 LUFS.
    tone = 0.1 * np.sin(2 * np.pi * 997 * np.arange(10 * FS) / FS)
    py = integrated_lufs(tone, FS)
    _, _, c = run(exe, workdir, "tone", tone, extra=(TARGET, 3, 0, 0))
    check("meter calibration", abs(py + 23.01) < 0.05 and abs(c["momentary"][-1] + 23.01) < 0.05,
          f"python {py:.2f}, plugin {c['momentary'][-1]:.2f} LUFS (expected -23.01)")

    # 1. Different days: same speech recorded at very different interface gains.
    #    Each one is a fresh plugin instance, like a new session.
    for level in (-40.0, -32.0, -20.0, -12.0):
        x = set_lufs(np.concatenate(seg), level) + noise_at(75 * FS, level - 40, rng)
        y, t, c = run(exe, workdir, f"day_{int(-level)}", x)
        settled = integrated_lufs(y[5 * FS:], FS)
        check(f"input at {level:.0f} LUFS", abs(settled - TARGET) < 1.0,
              f"output {settled:.2f} LUFS after 5 s (target {TARGET:.0f}), first speech learned at {t[np.argmax(c['learned'] > 0)]:.2f} s")

    # 2. One session: quiet start, pause, interface gain turned up 20 dB,
    #    then the speaker gradually gets 10 dB quieter over 25 s. Room noise at -70 LUFS.
    quiet = set_lufs(seg[0], -34)
    pause = np.zeros(4 * FS)
    hot = set_lufs(seg[1], -14)
    fade = set_lufs(seg[2], -14) * 10 ** (np.linspace(0, -10, len(seg[2])) / 20)
    x = np.concatenate([quiet, pause, hot, fade])
    x = x + noise_at(len(x), -70, rng)
    edges = np.cumsum([0, len(quiet), len(pause), len(hot), len(fade)]) / FS
    y, t, c = run(exe, workdir, "session", x)

    for name, a, b in (("quiet part", edges[0] + 5, edges[1]),
                       ("after +20 dB knob change", edges[2] + 6, edges[3]),
                       ("speaker fading -10 dB", edges[3] + 3, edges[4])):
        lin = integrated_lufs(x[int(a * FS):int(b * FS)], FS)
        lout = integrated_lufs(y[int(a * FS):int(b * FS)], FS)
        tol = 2.0 if "fading" in name else 1.5  # a moving level is followed with some lag
        check(f"session, {name}", abs(lout - TARGET) < tol, f"in {lin:.1f} LUFS -> out {lout:.1f} LUFS")

    in_pause = (t > edges[1] + 0.5) & (t < edges[2])
    swing = c["gain_db"][in_pause].max() - c["gain_db"][in_pause].min()
    check("gain holds during pause", swing < 0.5, f"gain moved {swing:.2f} dB during 3.5 s of silence")
    check("pause not detected as speech", c["speech"][in_pause].sum() == 0,
          f"{int(c['speech'][in_pause].sum())} hops flagged as speech")

    # How fast does it catch the +20 dB jump?
    after = t > edges[2]
    out_level = c["momentary"] + c["gain_db"]
    catch = float("inf")
    for i in np.where(after & (c["speech"] > 0))[0]:
        win = (t > t[i] - 1.0) & (t <= t[i]) & (c["speech"] > 0)
        if abs(np.mean(out_level[win]) - TARGET) < 3:
            catch = t[i] - edges[2]
            break
    check("recovers from +20 dB jump", catch < 6.0, f"within 3 dB of target {catch:.1f} s after the jump")

    # 3. Noisy room: noise only 22 dB below speech, with long pauses.
    noisy_speech = np.concatenate([set_lufs(seg[0], -30), np.zeros(5 * FS), set_lufs(seg[1], -30)])
    xn = noisy_speech + noise_at(len(noisy_speech), -52, rng)
    yn, tn, cn = run(exe, workdir, "noisy", xn)
    gap = (tn > 25.5) & (tn < 30)
    swing = cn["gain_db"][gap].max() - cn["gain_db"][gap].min()
    settled = integrated_lufs(yn[35 * FS:], FS)
    check("noisy room: gain holds in pause", swing < 0.5, f"gain moved {swing:.2f} dB, noise floor read {cn['noise_floor'][gap].mean():.1f} LUFS")
    check("noisy room: speech level", abs(settled - TARGET) < 1.5, f"output {settled:.1f} LUFS")

    # 4. A sudden 1.5 s shout/laugh 12 dB louder than normal speech.
    base = set_lufs(np.concatenate(seg[:2]), -26)
    shout = base.copy()
    i0, i1 = 20 * FS, int(21.5 * FS)
    shout[i0:i1] *= 10 ** (12 / 20)
    ys, ts, cs = run(exe, workdir, "shout", shout + noise_at(len(shout), -70, rng))
    before = cs["gain_db"][(ts > 18) & (ts < 20)].mean()
    dip = before - cs["gain_db"][(ts > 21.5) & (ts < 30)].min()
    later = before - cs["gain_db"][(ts > 30) & (ts < 32)].mean()
    check("shout causes only a short dip", dip < 4.0 and later < 1.5,
          f"gain dipped {dip:.1f} dB, {later:.1f} dB below normal 8.5 s later")

    # 5. Stereo input with the mic on the left channel only reads like mono.
    mono = set_lufs(seg[0], -30) + noise_at(len(seg[0]), -70, rng)
    ym, _, cm = run(exe, workdir, "mono", mono)
    st = np.stack([mono, np.zeros_like(mono)], axis=1)
    yst, _, cst = run(exe, workdir, "stereo_left", st)
    diff = np.max(np.abs(cst["gain_db"] - cm["gain_db"]))
    check("mono on one stereo side", diff < 0.01, f"max gain difference {diff:.4f} dB")

    # 6. Same result at 44.1 kHz.
    m441 = sig.resample_poly(mono, 147, 160)
    y441, _, _ = run(exe, workdir, "sr44100", m441, fs=44100)
    l441 = integrated_lufs(y441[5 * 44100:], 44100)
    l48 = integrated_lufs(ym[5 * FS:], FS)
    check("44.1 kHz matches 48 kHz", abs(l441 - l48) < 0.3, f"{l441:.2f} vs {l48:.2f} LUFS")

    # 7. Host block size must not matter.
    yb, _, _ = run(exe, workdir, "block64", mono, extra=(TARGET, 3, 18, 18, -60, 64))
    yB, _, _ = run(exe, workdir, "block4096", mono, extra=(TARGET, 3, 18, 18, -60, 4096))
    d = np.max(np.abs(yb - yB))
    check("block size independent", d < 1e-6, f"max sample difference {d:.2e}")

    # 8. Digital silence stays silent and finite.
    ysil, _, csil = run(exe, workdir, "silence", np.zeros(5 * FS))
    check("silence in -> silence out", np.all(ysil == 0) and np.all(np.isfinite(csil["gain_db"])), "ok")

    # Plot the session test.
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt

        fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(12, 6.5), sharex=True, gridspec_kw={"height_ratios": [2, 1]})
        ax1.plot(t, c["momentary"], color="#8b919d", lw=0.8, label="Input (momentary)")
        ax1.plot(t, out_level, color="#1e88e5", lw=1.0, label="Output (momentary)")
        ax1.axhline(TARGET, color="k", ls="--", lw=1, label="Target")
        ax1.fill_between(t, -80, 0, where=c["speech"] > 0, color="#66bb6a", alpha=0.12, lw=0, label="Detected as speech")
        ax1.set_ylim(-80, -5)
        ax1.set_ylabel("LUFS")
        ax1.legend(loc="lower left", ncol=4, fontsize=8)
        for e, label in zip(edges[:-1], ["quiet (-34 LUFS)", "pause", "interface +20 dB (-14)", "speaker fades -10 dB"]):
            ax1.axvline(e, color="#999", lw=0.6)
            ax1.text(e + 0.3, -9, label, fontsize=8)
        ax2.plot(t, c["gain_db"], color="#fb8c00", lw=1.5)
        ax2.axhline(0, color="#999", lw=0.6)
        ax2.set_ylabel("Gain (dB)")
        ax2.set_xlabel("Time (s)")
        fig.suptitle("Mic Leveler offline test: one session with level changes")
        fig.tight_layout()
        fig.savefig(os.path.join(workdir, "session_test.png"), dpi=110)
    except ImportError:
        pass

    failed = [r for r in results if not r[1]]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
