# SPDX-License-Identifier: GPL-3.0-only
"""Mede o piano (Salamander Grand, Yamaha C5, Alexander Holm, CC BY 3.0) e gera dsp/piano_data.h:
cada harmonico vira modos amortecidos (frequencia, decaimento, amplitude complexa por camada); o que sobra nos
primeiros instantes (martelo, caixa) fica gravado em ADPCM."""
import sys, re
from pathlib import Path
from concurrent.futures import ProcessPoolExecutor
import numpy as np, soundfile as sf
from scipy.signal import resample_poly, fftconvolve, firwin
from scipy.linalg import hankel
from scipy.optimize import least_squares

ROOT = Path(__file__).resolve().parents[2]
FS = 22050
LAYERS = (3, 9, 15)
MAXM = 64
NAMES = {"C": 0, "D#": 3, "F#": 6, "A": 9}


def midi(n):
    m = re.match(r"([A-G]#?)(\d)", n)
    return NAMES[m[1]] + 12 * (int(m[2]) + 1)


def load(n, v):
    x, fs = sf.read(ROOT / "amostras" / f"{n}v{v}.flac", always_2d=True)
    x = resample_poly(x, 147, 320, axis=0) if fs == 48000 else resample_poly(x, 1, 2, axis=0)
    return x[:FS * 9]


def onset(x):
    e = np.abs(x).max(1)
    return max(0, int(np.argmax(e > e.max() * 0.02)) - 40)


def refine_f0(X, f, guess):
    """f0 e inarmonicidade pelos picos"""
    best = (guess, 1e-4)
    for _ in range(2):
        pts = []
        for n in range(1, 25):
            c = n * best[0] * np.sqrt(1 + best[1] * n * n)
            if c > 9000:
                break
            w = (f > c - guess * (0.05 if n == 1 else 0.2)) & (f < c + guess * (0.05 if n == 1 else 0.2))
            if w.any():
                i = np.flatnonzero(w)[np.argmax(X[w])]
                pts.append((n, f[i], X[i]))
        P = np.array(pts)
        if len(P) < 3:
            return (P[0, 1] if len(P) else guess), 0.0
        W = np.sqrt(P[:, 2] / P[:, 2].max()) + 1e-3
        A = np.c_[np.ones(len(P)), P[:, 0] ** 2]
        y = (P[:, 1] / P[:, 0]) ** 2
        s = np.linalg.lstsq(A * W[:, None], y * W, rcond=None)[0]
        if s[0] <= 0:
            break
        best = (np.sqrt(s[0]), float(np.clip(s[1] / s[0], 0, 0.02)))
    return best


def poles(x2, fc, bw, t0, t1):
    """modos dentro de fc +- bw: desce para banda base, decima, chuta por subespaco e refina (projecao variavel)"""
    n = np.arange(len(x2))
    D = max(1, int(FS / (bw * 4.0)))
    L = min(len(x2) // 3, D * 8 + 1) | 1
    h = firwin(L, min(bw * 1.4, FS / 2 * 0.95), fs=FS)
    z = np.stack([fftconvolve(x2[:, c] * np.exp(-2j * np.pi * fc / FS * n), h, mode="same") for c in (0, 1)], 1)
    z = z[int(t0 * FS):int(t1 * FS)][::D]
    if len(z) < 16:
        return []
    t = np.arange(len(z))
    # peso que segue a cauda: o segundo estagio do decaimento, mais fraco e mais longo, conta tanto quanto o ataque
    en = np.sqrt(np.mean(np.abs(z) ** 2, 1))
    k = max(3, int(0.12 * FS / D)) | 1
    en = np.convolve(np.pad(en, k // 2, mode="edge"), np.ones(k) / k, "valid")
    wt = ((en / en.max() + 2e-3) ** -0.65)[:, None]
    M = min(len(z) // 2, 70)
    q = z[:M * 4]
    Y = np.concatenate([hankel(q[:len(q) - M, c], q[len(q) - M - 1:, c]) for c in (0, 1)])
    U = np.linalg.svd(Y.T, full_matrices=False)[0]

    def fit(p, sol=False):
        K = len(p) // 2
        lim = np.pi * 0.9
        E = np.exp((-np.exp(np.clip(p[K:], -14, 1)) + 1j * np.clip(p[:K], -lim, lim))[None] * t[:, None]) * wt
        C = np.linalg.lstsq(E, z * wt, rcond=1e-6)[0]
        r = z * wt - E @ C
        return (r, C) if sol else np.r_[r.real.ravel(), r.imag.ravel()]
    best, be = None, np.sum(np.abs(z * wt) ** 2)
    tot = be
    for K in (1, 2, 3):
        u = U[:, :K]
        ev = np.linalg.eigvals(np.linalg.pinv(u[:-1]) @ u[1:])
        dmin = 6.9 / (FS * 40) * D
        p0 = np.r_[np.angle(ev), np.log(np.clip(-np.log(np.abs(ev) + 1e-9), dmin, 0.5))]
        try:
            r = least_squares(fit, p0, max_nfev=40, x_scale=np.r_[np.full(K, 0.02), np.full(K, 0.5)])
        except Exception:
            continue
        e = 2 * r.cost
        if e < be * 0.75 and e > 0:
            R, C = fit(r.x, True)
            if np.abs(C).max() > 30 * np.abs(z).max():       # dois modos quase iguais que se cancelam: nao serve
                continue
            best, be = r.x, e
        if be < tot * 0.002:
            break
    if best is None:
        return []
    K = len(best) // 2
    out = []
    for w, d in zip(best[:K], np.exp(best[K:]) / D):
        fr = fc + w / (2 * np.pi) * FS / D
        if abs(fr - fc) < bw * 1.3 and d < 0.006:
            out.append((fr, max(d, 6.9 / (FS * 40))))
    return out


def adpcm(x):
    STEP = [int(v) for v in re.search(r"STEP\[89\] = \{([^}]*)\}", (ROOT / "app/dsp/palco.c").read_text())[1].replace("\n", "").split(",")]
    IDX = [-1, -1, -1, -1, 2, 4, 6, 8]
    p, i, codes = 0, 20, []
    dec = np.zeros(len(x))
    for k, s in enumerate(x):
        st = STEP[i]
        d = int(s) - p
        c = 8 if d < 0 else 0
        d = abs(d)
        if d >= st: c |= 4; d -= st
        if d >= st >> 1: c |= 2; d -= st >> 1
        if d >= st >> 2: c |= 1
        df = st >> 3
        if c & 4: df += st
        if c & 2: df += st >> 1
        if c & 1: df += st >> 2
        p = max(-32768, min(32767, p + (-df if c & 8 else df)))
        i = max(0, min(88, i + IDX[c & 7]))
        codes.append(c)
        dec[k] = p
    if len(codes) & 1:
        codes.append(0)
    return bytes(codes[a] | codes[a + 1] << 4 for a in range(0, len(codes), 2)), dec


def note(name):
    m = midi(name)
    X = [load(name, v) for v in LAYERS]
    # alinha as camadas no mesmo instante do martelo
    X = [x[onset(x):] for x in X]
    ref = X[2]
    for k in (1, 0):
        a = ref[:FS // 4].sum(1)
        b = X[k][:FS // 4].sum(1)
        c = np.correlate(a, b, "full")
        lag = np.arange(-len(b) + 1, len(a))
        w = np.abs(lag) < 50
        s = lag[w][np.argmax(c[w])]
        X[k] = np.pad(X[k], ((s, 0), (0, 0))) if s > 0 else X[k][-s:]
    n = min(min(len(x) for x in X), FS * 8)
    X = [x[:n] for x in X]
    mono = X[2].mean(1)
    nf = 1 << 18
    S = np.abs(np.fft.rfft(mono[:FS * 3] * np.hanning(min(FS * 3, len(mono[:FS * 3]))), nf))
    f = np.fft.rfftfreq(nf, 1 / FS)
    f0, B = refine_f0(S, f, 440 * 2 ** ((m - 69) / 12))
    P = []
    bw = min(f0 * 0.42, 12 + f0 * 0.05)
    for h in range(1, 120):
        fc = h * f0 * np.sqrt(1 + B * h * h)
        if fc > 10300:
            break
        t1 = float(np.clip(6.0 - h * 0.12, 1.2, 6.0))
        P += poles(X[2], fc, bw, 0.02, t1)
    # duplicatas
    P.sort()
    Q = []
    for p in P:
        if Q and abs(p[0] - Q[-1][0]) < 0.02 and abs(np.log(p[1] / Q[-1][1])) < 0.2:
            continue
        Q.append(p)
    fr = np.array([q[0] for q in Q])
    dc = np.array([q[1] for q in Q])
    T = min(n, int(FS * 5.0))
    t = np.arange(T)
    en = np.convolve(np.mean(X[2][:T] ** 2, 1), np.ones(2205) / 2205, "same") ** 0.5
    wt = (en / en.max() + 3e-3) ** -0.55 * np.clip(t / (FS * 0.02), 0.15, 1)

    def solve(fr, dc, ridge=2e-4):
        E = np.exp((-dc[:, None] + 2j * np.pi * fr[:, None] / FS) * t[None])
        A = np.r_[E.real, -E.imag] * wt                # Re(C e) = re*cos - im*sin
        G = A @ A.T
        G[np.diag_indices_from(G)] *= 1 + ridge
        G[np.diag_indices_from(G)] += 1e-9 * np.trace(G) / len(G)
        Y = np.stack([x[:T, c] * wt for x in X for c in (0, 1)], 1)
        sol = np.linalg.solve(G, A @ Y)
        K = len(fr)
        return (sol[:K] + 1j * sol[K:]).T, E           # [camada*2+canal][modo]

    C, E = solve(fr, dc)
    en = np.sum(np.abs(C[4:6]) ** 2, 0) / dc * (1 + (fr / 1500) ** 2) ** 0.35
    keep = np.sort(np.argsort(-en)[:MAXM])
    fr, dc = fr[keep], dc[keep]
    C, E = solve(fr, dc)
    en = np.sum(np.abs(C[4:6]) ** 2, 0) / dc
    o = np.argsort(-en)
    fr, dc, C, E = fr[o], dc[o], C[:, o], E[o]
    # o canal esquerdo e exato; o direito repete cada modo com um de tres ganhos (0.45, 1, 2)
    nl = np.sum(np.abs(C[0::2]) ** 2, 0)
    nr = np.sum(np.abs(C[1::2]) ** 2, 0)
    rt = np.sqrt(nr / nl)
    bus = np.where(rt < 0.67, 0, np.where(rt > 1.41, 1, 2))
    cc = C[0::2]
    model = lambda k: (cc[k][:, None] * E).real.sum(0)
    La = int(FS * np.interp(m, [21, 60, 84, 108], [0.42, 0.34, 0.30, 0.24]))
    res = []
    fade = np.ones(La)
    q = int(La * 0.55)
    fade[-q:] = 0.5 + 0.5 * np.cos(np.linspace(0, np.pi, q))
    for k in range(3):
        res.append((X[k][:T, 0] - model(k)[:T])[:La] * fade)
    codes, sc = b"", []
    for k in (1, 2):
        s = 30000 / max(1e-9, np.abs(res[k]).max())
        c, d = adpcm(np.round(res[k] * s))
        codes += c
        sc.append(1 / s)
    k0 = float(np.dot(res[0], res[1]) / np.dot(res[1], res[1]))
    k0 = float(np.clip(np.sqrt(np.sum(res[0] ** 2) / np.sum(res[1] ** 2)), 0, 1)) if k0 < 0.05 else k0
    k = 2
    err = X[k][:T, 0] - model(k)[:T]
    err[:La] -= res[k]
    body = X[k][:T, 0]
    snr = 10 * np.log10(np.sum(body[La:] ** 2) / np.sum(err[La:] ** 2))
    return dict(name=name, midi=m, f0=f0, B=B, fr=fr, dc=dc, cc=cc, bus=bus, codes=codes, alen=La, sc=sc, k0=k0, snr=snr,
                peak=[np.abs(x).max() for x in X], res=np.sqrt(np.mean(res[2] ** 2)), tot=np.sqrt(np.mean(body[:La] ** 2)))


def main():
    names = sorted({p.name.split("v")[0] for p in (ROOT / "amostras").glob("*.flac")}, key=midi)
    names.remove("C8")
    with ProcessPoolExecutor(8) as ex:
        Z = list(ex.map(note, names))
    modes, atk, zones, first = [], b"", [], 0
    for z in Z:
        tune = 440 * 2 ** ((z["midi"] - 69) / 12) / (z["f0"] * np.sqrt(1 + z["B"]))
        st = np.log2(tune) * 1200
        stretch = np.interp(z["midi"], [21, 48, 72, 108], [-8, -1, 1, 14])  # afinacao esticada suave, como um afinador faria
        w = 2 * np.pi * z["fr"] / FS * tune * 2 ** (stretch / 1200)
        for i in range(len(w)):
            modes.append("{%.7gf,%.5gf,{%s},{%s},%d}" % (w[i], z["dc"][i], ",".join("%.4gf" % v for v in z["cc"][:, i].real),
                                                         ",".join("%.4gf" % v for v in z["cc"][:, i].imag), z["bus"][i]))
        g = 2.2
        zones.append("{%d,%d,%d,%d,%d,%.4ff,%.4ff,{%.5gf,%.5gf}}" % (z["midi"], len(w), first, len(atk), z["alen"], g, z["k0"], *z["sc"]))
        first += len(w)
        atk += z["codes"]
        print(f"{z['name']:4} f0 {z['f0']:8.2f} ({st:+5.1f}c) B {z['B']:.6f} modos {len(w):3d}  corpo {z['snr']:5.1f} dB  "
              f"ataque/total {z['res'] / z['tot']:.2f}  picos {' '.join('%.3f' % p for p in z['peak'])}")
    with open(ROOT / "app/dsp/piano_data.h", "w", newline="\n") as f:
        f.write("/* Gerado por tools/medir_piano.py. Medido do Salamander Grand Piano V3 (Yamaha C5), Alexander Holm, CC BY 3.0. */\n"
                "#pragma once\n#include <stdint.h>\n"
                "typedef struct { float w, s, re[3], im[3]; uint32_t bus; } pk_mode;\n"
                "typedef struct { int16_t note, n; int32_t first, atk, alen; float scale, k0, sc[2]; } pk_zone;\n"
                f"#define PK_NZONE {len(zones)}\n")
        f.write("static const pk_mode PK_MODE[] = {\n" + ",\n".join(modes) + "};\n")
        f.write("static const pk_zone PK_ZONE[PK_NZONE] = {\n" + ",\n".join(zones) + "};\n")
        f.write("static const uint8_t PK_ATK[] = {\n" + ",\n".join(",".join(map(str, atk[i:i + 40])) for i in range(0, len(atk), 40)) + "};\n")
    print(f"{first} modos ({first * 36 // 1024} KB), ataques {len(atk) // 1024} KB")


if __name__ == "__main__":
    main()
