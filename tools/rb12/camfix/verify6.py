"""Per venue: shots seen during the sampled song, any disabled shot seen, solid-colour / black frames.
usage: verify6.py <venue> <log>"""
import os, sys
sys.path.insert(0, '../tools'); sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shotfix, camscan
v, log = sys.argv[1:3]
t = f'v6_{v}'
curs = camscan.cur_lines(log)
files = sorted(f for f in os.listdir(camscan.SHOTS) if f.startswith(f'cp-{t}-'))
t0 = os.path.getmtime(os.path.join(camscan.SHOTS, files[0])) - 15
t1 = os.path.getmtime(os.path.join(camscan.SHOTS, files[-1]))
seen = {n for tt, k, n in curs if k == 'CUR' and t0 <= tt <= t1}
dis = sorted(seen & set(shotfix.DISABLE[v]))
solid, black = [], []
for f in files:
    fl, dk = camscan.score(os.path.join(camscan.SHOTS, f))
    if fl >= .95:
        (solid if dk < .5 else black).append(f[len(t) + 4:-4])
print(f"{v}\t{len(files)}\t{len(seen)}\t{dis or '-'}\t{solid or '-'}\t{len(black)}")
