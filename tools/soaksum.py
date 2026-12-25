#!/usr/bin/env python3
"""soaksum.py <outdir>: summarise soak.py runs. Per board and mode: free
internal heap in the first and last quarter of the run (a leak shows as a
fall), the lowest sample and the rate; then the run-time heap low, faults
and resets, and each task's lowest stack headroom."""
import sys, glob, os, csv, collections, re
d = sys.argv[1]
for f in sorted(glob.glob(f'{d}/*.csv')):
    n = os.path.basename(f)[:-4]
    rows = list(csv.DictReader(open(f)))
    if not rows: print(n, 'no samples'); continue
    print(f'== {n}: {len(rows)} samples over {int(rows[-1]["t"])/3600:.2f} h, uptime {rows[-1]["up"]} s')
    by = collections.defaultdict(list)
    for r in rows: by[r['mode']].append(r)
    for m, rs in sorted(by.items()):
        fr = [int(r['free']) for r in rs]; k = max(1, len(fr) // 4)
        rates = [float(r['rate'][:-1]) for r in rs if r['rate']]
        print(f'  {m:8s} n={len(rs):4d} free first-quarter {sum(fr[:k])//k:6d} last-quarter {sum(fr[-k:])//k:6d} min {min(fr):6d}'
              + (f' | rate min {min(rates):.1f} med {sorted(rates)[len(rates)//2]:.1f}' if rates else ''))
    print(f'  runmin {min(int(r["runmin"]) for r in rows)}  largest min {min(int(r["largest"]) for r in rows)}')
    e = f'{d}/{n}.events'
    lines = open(e).read().splitlines() if os.path.exists(e) else []
    faults = [l for l in lines if 'FAULT' in l or 'RESET' in l]
    print(f'  events: {len(faults)} faults/resets' + (':' if faults else ''))
    for l in faults[:15]: print('   ', l)
    tl = open(f'{d}/{n}.log', errors='replace').read()
    st = collections.defaultdict(lambda: 10**9)
    for t, b in re.findall(r'@INFO task (\S+(?: Svc)?)\s+prio\s+\d+ free_stack_min\s+(\d+)', tl): st[t] = min(st[t], int(b))
    print('  stack headroom min:', ', '.join(f'{k} {v}' for k, v in sorted(st.items())))
