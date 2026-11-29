"""Chart consistency against hand-made maps (songs whose map keeps one or two timing lines).
    consist.py OUTDIR DIFF   (OUTDIR/N.txt: listen_tool's output for 'Example N' in SONGS)
Of the bar pairs a mapper charted with the same rhythm, how many we chart alike; how many of our
bars repeat an earlier bar's rhythm, against the map's."""
import os, sys, glob, numpy as np, itertools
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from maps import parse_osu
out, D = sys.argv[1], int(sys.argv[2])
import os
SONGS = os.environ.get('SONGS', 'Songs')
tot = dict(mp=0, mp_ours=0, mp_ours_ex=0, ours=0, ours_mp=0, lanes_same=0, lanes_n=0, bars=0, our_rep=0, map_rep=0)
for i in range(1, 12):
    f = f'{SONGS}/Example {i}/'
    k, audio, red, rows = parse_osu(glob.glob(f + '*.osu')[0])
    if len(red) > 2: continue
    t0, bl = red[0][0] / 1000, red[0][1] / 1000
    def q(t): return int(round((t - t0) / bl * 4))
    M = {}
    for r in rows: M.setdefault(q(r) // 16, set()).add(q(r) % 16)
    O = {}; L = {}
    for l in open(f'{out}/{i}.txt'):
        if not l.startswith(f'note {D} '): continue
        x = l.split(); t = float(x[2]); qq = q(t)
        if abs((t - t0) / bl * 4 - qq) * bl / 4 > 0.03: continue
        O.setdefault(qq // 16, set()).add(qq % 16); L.setdefault(qq // 16, {})[qq % 16] = (int(x[3]), float(x[4]) > 0)
    bars = sorted(b for b in M if b in O and len(M[b]) >= 3 and len(O[b]) >= 2)
    tot['bars'] += len(bars)
    alike = lambda a, b: len(a & b) >= 0.8 * len(a | b)
    for a, b in itertools.combinations(bars, 2):
        if M[a] == M[b]:
            tot['mp'] += 1; tot['mp_ours'] += alike(O[a], O[b]); tot['mp_ours_ex'] += O[a] == O[b]
        if O[a] == O[b]:
            tot['ours'] += 1; tot['ours_mp'] += alike(M[a], M[b])
            la = [L[a][p][0] for p in sorted(O[a])]; lb = [L[b][p][0] for p in sorted(O[b])]
            mir = [{1: 4, 4: 1}.get(x, x) for x in lb]
            tot['lanes_n'] += 1; tot['lanes_same'] += la == lb or la == mir
    for b in bars:
        tot['map_rep'] += any(M[b] == M[c] for c in bars if c < b)
        tot['our_rep'] += any(O[b] == O[c] for c in bars if c < b)
t = tot
print(f'diff {D}: bars {t["bars"]}; repeating an earlier bar exactly: map {t["map_rep"]/t["bars"]:.2f}, ours {t["our_rep"]/t["bars"]:.2f}')
print(f'  pairs the mapper charted alike: {t["mp"]}; ours alike {t["mp_ours"]/t["mp"]:.2f} (exactly {t["mp_ours_ex"]/t["mp"]:.2f})')
print(f'  pairs we charted alike: {t["ours"]}; the mapper alike {t["ours_mp"]/max(1,t["ours"]):.2f}; same lanes (or mirrored) {t["lanes_same"]/max(1,t["lanes_n"]):.2f}')
