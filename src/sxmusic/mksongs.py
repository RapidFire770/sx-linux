#!/usr/bin/env python3
"""mksongs.py - write the Music Player's sample songs (MIDI files).

Old tunes that are in the public domain, in simple arrangements made for
SX-ELKS: Ode to Joy (Beethoven), Greensleeves (traditional) and the Minuet
in G (Petzold). The .mid files are kept in git (songs/), so the build needs
no Python; run this again after changing a song:

    python3 src/sxmusic/mksongs.py      (writes src/sxmusic/songs/*.mid)

Notes are written as names with octaves (C4 = middle C, F#4, Bb3) and a
length in beats; "r" is a rest. A chord is notes joined by "+".
Standard library only.
"""
import os
import struct

DIV = 96                      # ticks per beat
NOTE = {'C': 0, 'D': 2, 'E': 4, 'F': 5, 'G': 7, 'A': 9, 'B': 11}


def pitch(name):
    n = NOTE[name[0]]
    i = 1
    while i < len(name) and name[i] in '#b':
        n += 1 if name[i] == '#' else -1
        i += 1
    return n + 12 * (int(name[i:]) + 1)


def vlq(v):
    out = [v & 0x7f]
    v >>= 7
    while v:
        out.insert(0, 0x80 | (v & 0x7f))
        v >>= 7
    return bytes(out)


def track(events):
    """events: (tick, bytes) -> an MTrk chunk"""
    data = b''
    now = 0
    for t, ev in sorted(events, key=lambda e: (e[0], e[1][0] & 0xf0 != 0x80)):
        data += vlq(t - now) + ev
        now = t
    data += vlq(0) + b'\xff\x2f\x00'
    return b'MTrk' + struct.pack('>I', len(data)) + data


def part(ch, program, notes, vel=90, legato=0.9, start=0):
    """a list of (notes, beats) -> MIDI events on channel ch"""
    ev = []
    if program is not None:
        ev.append((start, bytes([0xc0 | ch, program])))
    t = start
    for spec, beats in notes:
        length = int(beats * DIV)
        if spec != 'r':
            for name in spec.split('+'):
                p = pitch(name)
                ev.append((t, bytes([0x90 | ch, p, vel])))
                ev.append((t + int(length * legato), bytes([0x80 | ch, p, 0])))
        t += length
    return ev


def seq(text):
    """'E4 1, F4 0.5' -> [('E4', 1.0), ('F4', 0.5)]"""
    out = []
    for item in text.replace('\n', ' ').split(','):
        item = item.strip()
        if item:
            n, b = item.split()
            out.append((n, float(b)))
    return out


def song(path, title, bpm, parts):
    head = [(0, b'\xff\x03' + vlq(len(title)) + title.encode()),
            (0, b'\xff\x51\x03' + struct.pack('>I', 60000000 // bpm)[1:])]
    chunks = [track(head)] + [track(p) for p in parts]
    with open(path, 'wb') as f:
        f.write(b'MThd' + struct.pack('>IHHH', 6, 1, len(chunks), DIV))
        f.write(b''.join(chunks))
    print(path, os.path.getsize(path), 'bytes')


def drums(bars, beats=4):
    """a quiet beat: kick on 1 and 3, snare on 2 and 4, hi-hat on eighths"""
    ev = []
    for bar in range(bars):
        for b in range(beats * 2):
            t = (bar * beats * 2 + b) * DIV // 2
            ev.append((t, bytes([0x99, 42, 50])))
            ev.append((t + 20, bytes([0x89, 42, 0])))
            if b % 2 == 0:
                d = 36 if (b // 2) % 2 == 0 else 38
                ev.append((t, bytes([0x99, d, 70])))
                ev.append((t + 40, bytes([0x89, d, 0])))
    return ev


def ode(path):
    a = 'E4 1, E4 1, F4 1, G4 1, G4 1, F4 1, E4 1, D4 1, C4 1, C4 1, D4 1, E4 1,'
    end1 = 'E4 1.5, D4 0.5, D4 2,'
    end2 = 'D4 1.5, C4 0.5, C4 2,'
    mid = ('D4 1, D4 1, E4 1, C4 1, D4 1, E4 0.5, F4 0.5, E4 1, C4 1,'
           'D4 1, E4 0.5, F4 0.5, E4 1, D4 1, C4 1, D4 1, G3 2,')
    tune = seq(a + end1 + a + end2 + mid + a + end2)
    chords = {'C': 'C3+E3+G3', 'G': 'B2+D3+G3', 'G7': 'B2+F3+G3'}
    prog = 'C G C G C G C C G G G C C G C C'.split()
    harm = [(chords[c], 4) for c in prog]
    bass = []
    for c in prog:
        root = 'C2' if c == 'C' else 'G2'
        fifth = 'G2' if c == 'C' else 'D2'
        bass += [(root, 2), (fifth, 2)]
    song(path, 'Ode to Joy', 116,
         [part(0, 0, tune, 100), part(1, 48, harm, 55, 1.0),
          part(2, 32, bass, 80), drums(16)])


def greensleeves(path):
    tune = seq('A4 1,'
               'C5 2, D5 1, E5 1.5, F5 0.5, E5 1, D5 2, B4 1, G4 1.5, A4 0.5, B4 1,'
               'C5 2, A4 1, A4 1.5, G#4 0.5, A4 1, B4 2, G#4 1, E4 2, A4 1,'
               'C5 2, D5 1, E5 1.5, F5 0.5, E5 1, D5 2, B4 1, G4 1.5, A4 0.5, B4 1,'
               'C5 1.5, B4 0.5, A4 1, G#4 1.5, F#4 0.5, G#4 1, A4 3, A4 2, r 1,'
               'G5 3, G5 1.5, F#5 0.5, E5 1, D5 2, B4 1, G4 1.5, A4 0.5, B4 1,'
               'C5 2, A4 1, A4 1.5, G#4 0.5, A4 1, B4 2, G#4 1, E4 3,'
               'G5 3, G5 1.5, F#5 0.5, E5 1, D5 2, B4 1, G4 1.5, A4 0.5, B4 1,'
               'C5 1.5, B4 0.5, A4 1, G#4 1.5, F#4 0.5, G#4 1, A4 3, A4 3')
    # one chord a bar (3 beats), played as a broken chord on the guitar
    bars = ('Am C G Em Am F E E Am C G Em Am E Am Am '
            'C G Em G Am F E E C G Em G Am E Am Am').split()
    shape = {'Am': ('A2', 'E3', 'A3', 'C4'), 'C': ('C3', 'G3', 'C4', 'E4'),
             'G': ('G2', 'D3', 'G3', 'B3'), 'Em': ('E2', 'B2', 'E3', 'G3'),
             'F': ('F2', 'C3', 'F3', 'A3'), 'E': ('E2', 'B2', 'E3', 'G#3')}
    gtr = []
    for c in bars:
        r, f, o, t = shape[c]
        gtr += [(r, 1), (f, 0.5), (o, 0.5), (t, 0.5), (o, 0.5)]
    song(path, 'Greensleeves', 96,
         [part(0, 73, tune, 100, 0.95, 0),
          part(1, 24, gtr, 70, 1.0, DIV)])


def minuet(path):
    a = ('D5 1, G4 0.5, A4 0.5, B4 0.5, C5 0.5, D5 1, G4 1, G4 1,'
         'E5 1, C5 0.5, D5 0.5, E5 0.5, F#5 0.5, G5 1, G4 1, G4 1,'
         'C5 1, D5 0.5, C5 0.5, B4 0.5, A4 0.5, B4 1, C5 0.5, B4 0.5, A4 0.5, G4 0.5,')
    end1 = 'F#4 1, G4 0.5, A4 0.5, B4 0.5, G4 0.5, A4 3,'
    end2 = 'A4 1, B4 0.5, A4 0.5, G4 0.5, F#4 0.5, G4 3,'
    tune = seq(a + end1 + a + end2)
    bass = seq('G3+B3 2, A3 1, B3 3, C4 3, B3 3, A3 3, G3 3, D4 3, D3 2, r 1,'
               'G3+B3 2, A3 1, B3 3, C4 3, B3 3, A3 3, G3 3, D4 1, D3 1, F#3 1, G3 2, r 1')
    song(path, 'Minuet in G', 120,
         [part(0, 6, tune, 95, 0.85), part(1, 6, bass, 75, 0.9)])


def main():
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'songs')
    os.makedirs(out, exist_ok=True)
    ode(os.path.join(out, 'ode.mid'))
    greensleeves(os.path.join(out, 'greensl.mid'))
    minuet(os.path.join(out, 'minuet.mid'))


if __name__ == '__main__':
    main()
