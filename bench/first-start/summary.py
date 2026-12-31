"""Median and range of every arm in the raw file run.py wrote: python summary.py raw.jsonl"""
import json, statistics, sys

ROWS = [('Average FPS', 'avg_fps', 0), ('1% low FPS', 'p1_low_fps', 0), ('Median frame, ms', 'p50_ms', 2), ('99th percentile frame, ms', 'p99_ms', 2), ('Until the chunks in sight are there, s', 'chunk_wait_ms', 1),
        ('Start to in the world, s', 't0_world_join_ms', 1), ('Chunks loaded', 'loaded_chunks', 0), ('Peak memory of the process, MB', 'rss_mb_peak', 0)]
runs = [json.loads(l) for l in open(sys.argv[1], encoding='utf-8')]
good = [r for r in runs if 'error' not in r and not r['other_games']]
arms = list(dict.fromkeys(r['arm'] for r in good))
print('| |', ' | '.join(f"{a} (n={sum(r['arm'] == a for r in good)})" for a in arms), '|')
print('|---|' + '---|' * len(arms))
for name, key, digits in ROWS:
    cells = []
    for a in arms:
        v = [r[key] / (1000 if name.endswith(', s') else 1) for r in good if r['arm'] == a and r.get(key) is not None]
        cells.append(f'{statistics.median(v):.{digits}f} ({min(v):.{digits}f} to {max(v):.{digits}f})' if v else '-')
    print('|', name, '|', ' | '.join(cells), '|')
print(f'\n{len(runs)} runs, {len(runs) - len(good)} left out: failed, or another game ran at the same time.')
