#!/usr/bin/env python3
"""Synthesizes every sound effect and both music loops for Saltgrave.

Usage: gen_audio.py OUT_DIR   ->  OUT_DIR/*.wav (mono, 16-bit)

Nothing is sampled or borrowed: each sound is built from oscillators, noise
and simple filters, seeded so the output is identical on every build.
Standard library only.
"""
import math
import os
import random
import struct
import sys
import wave

SR = 22050          # sound effects
SR_MUSIC = 16000    # music loops (streamed from the cartridge)
TAU = 2 * math.pi


def save(path, buf, sr, peak=0.9):
    m = max(1e-9, max(abs(v) for v in buf))
    k = peak * 32767.0 / m
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(struct.pack('<%dh' % len(buf), *[int(v * k) for v in buf]))


def lowpass(buf, cutoff, sr=SR):
    """One-pole low-pass; cutoff may be a number or a function of time."""
    out, y = [0.0] * len(buf), 0.0
    fn = cutoff if callable(cutoff) else None
    a = 1 - math.exp(-TAU * (cutoff if not fn else 1000.0) / sr)
    for i, v in enumerate(buf):
        if fn and (i & 31) == 0:
            a = 1 - math.exp(-TAU * max(20.0, fn(i / sr)) / sr)
        y += a * (v - y)
        out[i] = y
    return out


def highpass(buf, cutoff, sr=SR):
    lp = lowpass(buf, cutoff, sr)
    return [v - l for v, l in zip(buf, lp)]


def bandpass(buf, lo, hi, sr=SR):
    return highpass(lowpass(buf, hi, sr), lo, sr)


def noise(n, rnd):
    return [rnd.uniform(-1, 1) for _ in range(n)]


def env(buf, attack, decay_rate, sr=SR):
    """Linear attack (seconds) then exponential decay."""
    out = []
    for i, v in enumerate(buf):
        t = i / sr
        e = min(1.0, t / attack) if attack > 0 else 1.0
        out.append(v * e * math.exp(-decay_rate * max(0.0, t - attack)))
    return out


def osc(dur, freq, shape='sine', sr=SR, phase=0.0):
    """freq: number or function of time (Hz)."""
    n = int(dur * sr)
    out, ph = [0.0] * n, phase
    fn = freq if callable(freq) else None
    f = 0.0 if fn else float(freq)
    for i in range(n):
        if fn:
            f = fn(i / sr)
        ph += f / sr
        x = ph - math.floor(ph)
        if shape == 'sine':
            out[i] = math.sin(TAU * x)
        elif shape == 'saw':
            out[i] = 2 * x - 1
        elif shape == 'square':
            out[i] = 1.0 if x < 0.5 else -1.0
        else:
            out[i] = 4 * abs(x - 0.5) - 1
    return out


def mix(*parts):
    """parts: (buffer, gain[, offset seconds]) tuples -> one buffer."""
    n = 0
    for p in parts:
        off = int((p[2] if len(p) > 2 else 0.0) * SR)
        n = max(n, off + len(p[0]))
    out = [0.0] * n
    for p in parts:
        off = int((p[2] if len(p) > 2 else 0.0) * SR)
        g = p[1]
        for i, v in enumerate(p[0]):
            out[off + i] += v * g
    return out


def fade_out(buf, seconds, sr=SR):
    n = min(len(buf), int(seconds * sr))
    for i in range(n):
        buf[len(buf) - 1 - i] *= i / n
    return buf


def echo(buf, delay, feedback, tail, sr=SR):
    d = int(delay * sr)
    out = buf + [0.0] * int(tail * sr)
    for i in range(d, len(out)):
        out[i] += out[i - d] * feedback
    return out


# ---- Sound effects ------------------------------------------------------------

def sfx(rnd):
    s = {}

    def whoosh(dur, f0, f1, q=0.5):
        n = noise(int(dur * SR), rnd)
        b = bandpass(n, lambda t: (f0 + (f1 - f0) * t / dur) * (1 - q), lambda t: (f0 + (f1 - f0) * t / dur) * (1 + q))
        return [v * math.sin(math.pi * min(1.0, i / (dur * SR))) ** 1.5 for i, v in enumerate(b)]

    s['swing'] = whoosh(0.16, 900, 2600)
    s['swing_heavy'] = mix((whoosh(0.26, 500, 2000), 1.0), (env(osc(0.2, lambda t: 150 - 300 * t), 0.02, 14), 0.5))
    thud = env(osc(0.16, lambda t: 170 * math.exp(-t * 14) + 50), 0.002, 22)
    crunch = env(lowpass(noise(int(0.12 * SR), rnd), 2600), 0.001, 38)
    s['hit'] = mix((thud, 1.0), (crunch, 0.8))
    ring = env(mix((osc(0.4, 1760), 0.6), (osc(0.4, 2637), 0.4), (osc(0.4, 3520, 'tri'), 0.2)), 0.001, 11)
    s['crit'] = mix((thud, 1.0), (crunch, 0.9), (ring, 0.55))
    crumble = env(lowpass(noise(int(0.45 * SR), rnd), lambda t: 2200 * math.exp(-t * 5) + 200), 0.004, 8)
    groan = env(osc(0.4, lambda t: 130 * math.exp(-t * 2.2), 'saw'), 0.01, 7)
    s['kill'] = mix((crumble, 1.0), (lowpass(groan, 700), 0.6))
    s['hurt'] = mix((env(osc(0.3, lambda t: 110 * math.exp(-t * 5) + 45), 0.002, 9), 1.0),
                    (env(lowpass(noise(int(0.2 * SR), rnd), 900), 0.002, 16), 0.9),
                    (env(osc(0.22, lambda t: 300 - 500 * t, 'saw'), 0.005, 12), 0.25))
    s['dodge'] = whoosh(0.2, 1800, 500, 0.6)
    boom = env(osc(0.7, lambda t: 95 * math.exp(-t * 4) + 38), 0.004, 5)
    roar = env(lowpass(noise(int(0.7 * SR), rnd), lambda t: 3800 * math.exp(-t * 4) + 300), 0.01, 5.5)
    s['sweep'] = mix((boom, 1.0), (roar, 0.9), (whoosh(0.3, 600, 3200), 0.5))
    zing = env(osc(0.3, lambda t: 500 + 2600 * t, 'saw'), 0.004, 12)
    s['lance'] = mix((lowpass(zing, 4200), 0.45), (whoosh(0.3, 1200, 4200, 0.4), 0.9),
                     (env(lowpass(noise(int(0.3 * SR), rnd), 1500), 0.002, 12), 0.5))
    s['wave'] = mix((whoosh(0.42, 400, 2400, 0.7), 1.0), (env(osc(0.4, lambda t: 80 + 40 * t), 0.02, 6), 0.6))
    ting = mix((osc(0.5, 2217), 0.6), (osc(0.5, 3322), 0.35), (osc(0.5, 4435), 0.25))
    s['parry'] = mix((env(ting, 0.001, 9), 1.0), (env(highpass(noise(int(0.04 * SR), rnd), 3000), 0.0, 80), 0.5))
    s['spit'] = mix((env(osc(0.18, lambda t: 700 * math.exp(-t * 16) + 160), 0.002, 18), 1.0),
                    (env(bandpass(noise(int(0.1 * SR), rnd), 800, 2400), 0.002, 30), 0.6))
    s['warn'] = env(mix((osc(0.22, lambda t: 420 + 500 * t, 'tri'), 0.7), (osc(0.22, lambda t: 630 + 750 * t), 0.3)), 0.02, 9)
    slam = env(osc(0.9, lambda t: 70 * math.exp(-t * 3.5) + 30), 0.003, 4)
    debris = env(lowpass(noise(int(0.8 * SR), rnd), lambda t: 1800 * math.exp(-t * 5) + 150), 0.004, 5)
    s['slam'] = mix((slam, 1.0), (debris, 0.8))
    rumble = lowpass(noise(int(0.5 * SR), rnd), 220)
    s['charge'] = mix(([v * min(1.0, i / (0.4 * SR)) for i, v in enumerate(rumble)], 1.6),
                      (env(osc(0.5, lambda t: 60 + 90 * t, 'saw'), 0.25, 6), 0.25))
    s['wallhit'] = mix((env(osc(0.5, lambda t: 120 * math.exp(-t * 7) + 36), 0.002, 7), 1.0),
                       (env(lowpass(noise(int(0.4 * SR), rnd), 3200), 0.001, 12), 1.0))

    def chime(freqs, step, decay=7.0, dur=0.5):
        parts = []
        for i, f in enumerate(freqs):
            note = env(mix((osc(dur, f), 0.7), (osc(dur, f * 2.0), 0.2), (osc(dur, f * 3.01), 0.1)), 0.003, decay)
            parts.append((note, 1.0, i * step))
        return mix(*parts)

    s['pickup'] = chime([1318, 1760], 0.05, 12, 0.25)
    s['orb'] = chime([660, 880, 1320], 0.035, 12, 0.25)
    s['legend'] = echo(chime([587, 880, 1175, 1480, 1760, 2349], 0.07, 4.5, 0.9), 0.19, 0.35, 0.4)
    s['drop_rare'] = chime([1760, 2217, 2637], 0.045, 9, 0.35)
    glug = [math.sin(TAU * (220 + 180 * math.sin(TAU * 9 * i / SR)) * i / SR) *
            math.sin(math.pi * i / (0.34 * SR)) for i in range(int(0.34 * SR))]
    s['potion'] = mix((glug, 1.0), (chime([988, 1318], 0.08, 9, 0.3), 0.35, 0.18))
    s['levelup'] = echo(chime([392, 523, 659, 784, 1047, 1568], 0.085, 3.8, 1.0), 0.17, 0.3, 0.35)
    bell = env(mix((osc(1.6, 196), 0.5), (osc(1.6, 392.5), 0.35), (osc(1.6, 587), 0.25), (osc(1.6, 831), 0.12)), 0.004, 2.6)
    s['clear'] = mix((bell, 1.0), (env(osc(0.8, 98), 0.01, 4), 0.5))
    grind = lowpass(noise(int(0.5 * SR), rnd), 500)
    clank = env(mix((osc(0.3, 310, 'square'), 0.3), (osc(0.3, 467, 'square'), 0.25),
                    (highpass(noise(int(0.3 * SR), rnd), 2500), 0.6)), 0.001, 16)
    s['gate'] = mix(([v * math.sin(math.pi * i / len(grind)) for i, v in enumerate(grind)], 1.4), (clank, 0.9, 0.42))
    creak = env(osc(0.4, lambda t: 180 + 120 * math.sin(t * 30), 'saw'), 0.05, 5)
    s['chest'] = mix((lowpass(creak, 1200), 0.6), (chime([1047, 1318, 1568, 2093], 0.06, 5, 0.7), 0.8, 0.25))
    growl = [v * (0.6 + 0.4 * math.sin(TAU * 27 * i / SR)) for i, v in
             enumerate(osc(1.5, lambda t: 62 + 26 * math.sin(t * 5) - 12 * t, 'saw'))]
    growl = lowpass(growl, lambda t: 500 + 900 * math.sin(math.pi * min(1.0, t / 1.5)))
    hiss = bandpass(noise(int(1.5 * SR), rnd), 900, 2800)
    s['roar'] = fade_out(mix((env(growl, 0.12, 1.2), 1.0), (env(hiss, 0.2, 2.0), 0.35)), 0.3)
    s['phase'] = mix((s['roar'][:int(0.9 * SR)], 0.9), (boom, 0.9), (env(osc(0.9, lambda t: 220 - 150 * t, 'saw'), 0.01, 3), 0.25))
    s['victory'] = echo(mix((chime([294, 440, 587, 740, 880, 1175], 0.13, 2.2, 1.6), 1.0),
                            (env(osc(2.2, 73.4), 0.05, 1.4), 0.6)), 0.25, 0.35, 0.6)
    drone = env(osc(2.4, lambda t: 110 * math.exp(-t * 0.5), 'saw'), 0.05, 1.3)
    s['death'] = mix((lowpass(drone, 600), 1.0), (env(osc(2.2, lambda t: 220 * math.exp(-t * 0.5)), 0.05, 1.5), 0.4),
                     (env(lowpass(noise(int(1.2 * SR), rnd), 400), 0.01, 3), 0.7))
    s['ui_move'] = env(osc(0.05, 880, 'tri'), 0.002, 60)
    s['ui_ok'] = chime([784, 1175], 0.04, 18, 0.16)
    s['denied'] = env(mix((osc(0.14, 140, 'square'), 0.5), (osc(0.14, 147, 'square'), 0.5)), 0.003, 16)
    s['burn'] = env(bandpass(noise(int(0.14 * SR), rnd), 1500, 5000), 0.01, 22)
    return s


# ---- Music --------------------------------------------------------------------
# Loops are rendered into a ring buffer, so every tail wraps around and the
# loop point is seamless.

def midi(n):
    return 440.0 * 2 ** ((n - 69) / 12.0)


class Loop:
    def __init__(self, seconds):
        self.n = int(seconds * SR_MUSIC)
        self.buf = [0.0] * self.n

    def note(self, start, dur, freq, gain, shape, attack, release, vibrato=0.0, detune=0.0):
        """Sustained tone with linear attack/release."""
        n = int((dur + release) * SR_MUSIC)
        i0 = int(start * SR_MUSIC)
        a_n, d_n = max(1, int(attack * SR_MUSIC)), int(dur * SR_MUSIC)
        r_n = max(1, n - d_n)
        buf, size = self.buf, self.n
        ph1, ph2 = 0.0, 0.37
        f2 = freq * (1 + detune)
        sin = math.sin
        for i in range(n):
            e = i / a_n if i < a_n else (1.0 if i < d_n else 1.0 - (i - d_n) / r_n)
            f = freq
            if vibrato:
                f = freq * (1 + vibrato * sin(TAU * 5.2 * i / SR_MUSIC))
            ph1 += f / SR_MUSIC
            ph2 += f2 / SR_MUSIC
            if shape == 'sine':
                v = sin(TAU * ph1) + sin(TAU * ph2)
            elif shape == 'tri':
                x1, x2 = ph1 % 1.0, ph2 % 1.0
                v = (4 * abs(x1 - 0.5) - 1) + (4 * abs(x2 - 0.5) - 1)
            else:   # soft saw: a few harmonics
                a, b = TAU * ph1, TAU * ph2
                v = (sin(a) + sin(2 * a) * 0.5 + sin(3 * a) * 0.33 + sin(4 * a) * 0.2 +
                     sin(b) + sin(2 * b) * 0.5 + sin(3 * b) * 0.33)
            buf[(i0 + i) % size] += v * e * gain

    def bell(self, start, freq, gain, decay=2.2, ratio=3.51, depth=2.2):
        """FM bell with an exponential decay."""
        n = int(min(6.0, 7.0 / decay) * SR_MUSIC)
        i0 = int(start * SR_MUSIC)
        buf, size, sin, exp = self.buf, self.n, math.sin, math.exp
        for i in range(n):
            t = i / SR_MUSIC
            e = exp(-decay * t)
            v = sin(TAU * freq * t + depth * e * sin(TAU * freq * ratio * t))
            buf[(i0 + i) % size] += v * e * gain * min(1.0, i / 40.0)

    def drum(self, start, f0, f1, gain, decay, noise_gain, rnd):
        n = int(min(1.5, 6.0 / decay) * SR_MUSIC)
        i0 = int(start * SR_MUSIC)
        buf, size = self.buf, self.n
        ph, lp = 0.0, 0.0
        for i in range(n):
            t = i / SR_MUSIC
            ph += (f1 + (f0 - f1) * math.exp(-t * 18)) / SR_MUSIC
            lp += 0.2 * (rnd.uniform(-1, 1) - lp)
            e = math.exp(-decay * t)
            buf[(i0 + i) % size] += (math.sin(TAU * ph) + lp * noise_gain * math.exp(-t * 30)) * e * gain

    def pluck(self, start, freq, gain, decay=7.0):
        n = int(min(1.2, 6.0 / decay) * SR_MUSIC)
        i0 = int(start * SR_MUSIC)
        buf, size, sin = self.buf, self.n, math.sin
        for i in range(n):
            t = i / SR_MUSIC
            a = TAU * freq * t
            bright = math.exp(-t * 9)
            v = sin(a) + bright * (sin(2 * a) * 0.6 + sin(3 * a) * 0.4 + sin(4 * a) * 0.25)
            buf[(i0 + i) % size] += v * math.exp(-decay * t) * gain * min(1.0, i / 30.0)

    def echo(self, delay, feedback, passes=3):
        d, size, buf = int(delay * SR_MUSIC), self.n, self.buf
        for _ in range(passes):
            src = list(buf)
            for i in range(size):
                buf[i] += src[(i - d) % size] * feedback
            feedback *= feedback


def music_crypt():
    """The dungeon: a slow, cold drone in D with distant bells and dripping."""
    rnd = random.Random(40117)
    bar = 8.0
    chords = [(38, 50, 53, 57), (34, 46, 50, 53), (31, 43, 46, 50), (38, 50, 53, 57),
              (39, 46, 51, 55), (33, 45, 50, 52)]
    L = Loop(bar * len(chords))
    for i, ch in enumerate(chords):
        t = i * bar
        L.note(t, bar - 1.0, midi(ch[0] - 12), 0.34, 'saw', 2.0, 3.0, detune=0.004)
        for n in ch[1:]:
            L.note(t + 0.5, bar - 2.0, midi(n), 0.085, 'tri', 3.0, 3.5, vibrato=0.002, detune=0.006)
        L.note(t + 2.0, bar - 3.0, midi(ch[1] + 12), 0.03, 'sine', 3.0, 3.0, vibrato=0.004)
        L.drum(t, 70, 38, 0.5, 3.0, 0.0, rnd)
        L.drum(t + 0.42, 60, 36, 0.3, 3.5, 0.0, rnd)
    scale = [62, 65, 67, 69, 72, 74, 77]
    t = 1.5
    while t < L.n / SR_MUSIC - 1:
        n = rnd.choice(scale)
        L.bell(t, midi(n), 0.16, decay=1.6)
        if rnd.random() < 0.45:
            L.bell(t + 0.75, midi(rnd.choice(scale) + 12), 0.07, decay=2.4)
        t += rnd.choice([3.0, 4.0, 5.0, 6.5])
    for _ in range(22):                                    # drips
        t = rnd.uniform(0, L.n / SR_MUSIC)
        f = rnd.uniform(1400, 2600)
        L.bell(t, f, 0.05, decay=14, ratio=1.5, depth=0.6)
    L.echo(0.47, 0.38)
    return L.buf


def music_prior():
    """The boss: a driving low ostinato, war drums and a tolling bell."""
    rnd = random.Random(90210)
    beat = 0.6
    bar = beat * 4
    roots = [38, 38, 39, 38, 36, 36, 39, 37]       # D D Eb D C C Eb C#
    L = Loop(bar * len(roots))
    pattern = [0, 0, 3, 0, 1, 0, 7, 0]             # semitone offsets per eighth note
    for b, root in enumerate(roots):
        t = b * bar
        for e in range(8):
            L.pluck(t + e * beat / 2, midi(root - 12 + pattern[e]), 0.36 if e % 2 == 0 else 0.26, decay=6.0)
        for hit, g in ((0, 0.9), (1.5, 0.55), (2.5, 0.6), (3, 0.8), (3.5, 0.45)):
            L.drum(t + hit * beat, 110, 46, g * 0.62, 6.5, 0.8, rnd)
        third = 3 if root != 39 else 4
        for n in (root + 12, root + 12 + third, root + 19):
            L.note(t, bar - 0.2, midi(n), 0.05, 'saw', 0.5, 0.6, vibrato=0.006, detune=0.007)
        if b % 2 == 0:
            L.bell(t, midi(50), 0.3, decay=1.1, ratio=2.76, depth=3.0)
        if b % 4 == 3:
            for k in range(6):
                L.drum(t + bar - (6 - k) * beat / 4, 150, 70, 0.26 + 0.05 * k, 12, 1.2, rnd)
    lead = [(0, 74), (1.5, 72), (2, 70), (4, 69), (6, 70), (8, 75), (9.5, 74), (10, 72), (12, 70),
            (14, 69), (16, 72), (18, 70), (19, 69), (20, 67), (24, 75), (26, 74), (28, 73), (30, 74)]
    for bt, n in lead:
        L.note(bt * beat, beat * 1.4, midi(n), 0.045, 'tri', 0.08, 0.5, vibrato=0.008, detune=0.003)
    L.echo(beat * 0.75, 0.3, passes=2)
    return L.buf


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/assets'
    os.makedirs(out, exist_ok=True)
    sounds = sfx(random.Random(7))
    for name, buf in sounds.items():
        save(os.path.join(out, 'sfx_%s.wav' % name), fade_out(list(buf), 0.01), SR)
    save(os.path.join(out, 'mus_crypt.wav'), music_crypt(), SR_MUSIC, peak=0.8)
    save(os.path.join(out, 'mus_prior.wav'), music_prior(), SR_MUSIC, peak=0.8)
    print('gen_audio: wrote %d effects and 2 music loops to %s' % (len(sounds), out))


if __name__ == '__main__':
    main()
