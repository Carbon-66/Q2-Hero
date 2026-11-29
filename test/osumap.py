#!/usr/bin/env python3
"""osu!mania maps played as Q2 Hero charts (src/osumap.c, chart_from_osu).

    test/osumap.py SONG.mp3 SONG.truth OUTDIR LISTEN_TOOL

Writes a 4-key osu!mania map of the test song beside a copy of it (kick and snare on the outer
columns, the lead between, held where it holds, chords where they fall together), and a map of
another song in the same folder that must not be taken for it; charts it with --osu, and checks
that every difficulty came from the map (its notes on the map's rows, at the difficulty's
density), that the map's holds stayed holds, that a chord is only Prev + Next, and that no button
is pressed again within 0.2 s.
"""
import json, os, shutil, subprocess, sys

song, truth, out, tool = sys.argv[1:5]
os.makedirs(out, exist_ok=True)
base = os.path.basename(song)
shutil.copy(song, os.path.join(out, base))
tr = json.load(open(truth))
step = tr['beat']
rows = {}
col = {'kick': 0, 'snare': 3, 'lead': 1, 'hat': 2}
for t, kind in tr['hits']:
    if kind not in col: continue
    ms = int(round(t * 1000))
    rows.setdefault(ms, set()).add(col[kind])
objs = []
for k, ms in enumerate(sorted(rows)):
    for c in sorted(rows[ms]):
        x = int((c + 0.5) * 512 / 4)
        if c == 1 and k % 16 == 0:  # some held lead notes, a beat and a half
            objs.append(f'{x},192,{ms},128,0,{ms + int(step * 1500)}:0:0:0:0:')
        else:
            objs.append(f'{x},192,{ms},1,0,0:0:0:0:')
def write(name, audio, version, objects):
    with open(os.path.join(out, name), 'w') as f:
        f.write('osu file format v14\n\n[General]\nAudioFilename: %s\nMode: 3\n\n[Metadata]\nVersion:%s\nCreator:test\n\n'
                '[Difficulty]\nCircleSize:4\n\n[TimingPoints]\n%d,%.3f,4,1,0,100,1,0\n\n[HitObjects]\n' % (audio, version, int(tr['start'] * 1000), step * 1000))
        f.write('\n'.join(objects) + '\n')
write('map.osu', base, 'Test 4K', objs)
shutil.copy(song, os.path.join(out, 'another song.mp3'))
write('other.osu', 'another song.mp3', 'Not this one', objs[:40])  # another song's, beside it: left alone
env = dict(os.environ, HERO_FFMPEG=os.environ.get('HERO_FFMPEG', '/usr/bin/ffmpeg'))
r = subprocess.run([tool, os.path.join(out, base), '--osu'], capture_output=True, text=True, env=env)
fail = 0
logs = [l for l in r.stderr.splitlines() if 'from the osu! map' in l or 'osu:' in l]
print('\n'.join(l.split('] ')[-1] for l in logs))
if not any('1 osu!mania map(s)' in l for l in logs): print('FAIL: the map was not found, or another song\'s was taken'); fail = 1
maprows = sorted(ms / 1000 for ms in rows)
import bisect
def on_row(t):
    i = bisect.bisect_left(maprows, t - 0.004)
    return i < len(maprows) and maprows[i] <= t + 0.004
span = maprows[-1] - maprows[0]
for d, name, rate in ((0, 'Easy', 0.9), (1, 'Medium', 1.6), (2, 'Hard', 2.6), (3, 'Expert', 3.3)):
    N = [(float(x[2]), int(x[3]), float(x[4])) for x in (l.split() for l in r.stdout.splitlines()) if x and x[0] == 'note' and x[1] == str(d)]
    on = sum(on_row(t) for t, _, _ in N) / max(1, len(N))
    dens = len(N) / span
    held = sum(1 for _, _, ln in N if ln > 0)
    bad_lanes = sum(1 for _, l, _ in N if l not in (1, 2, 4, 5))
    fast = sum(1 for L in (1, 2, 4) for a, b in zip([t for t, l, _ in N if l & L], [t for t, l, _ in N if l & L][1:]) if b - a < 0.2)
    print(f'osu_{name}: notes {len(N)} density {dens:.2f} on_map_rows {on:.2f} held {held} quick_repeats {fast}')
    if on < 0.999: print(f'FAIL: {name}: notes off the map'); fail = 1
    if not 0.6 * rate <= dens <= 1.35 * rate: print(f'FAIL: {name}: {dens:.2f} notes a second, not near {rate}'); fail = 1
    if bad_lanes or fast: print(f'FAIL: {name}: a chord Q2 Pod drops, or a button pressed again too soon'); fail = 1
    if d == 0 and held < 1: print('FAIL: Easy kept none of the held notes'); fail = 1
sys.exit(fail)
