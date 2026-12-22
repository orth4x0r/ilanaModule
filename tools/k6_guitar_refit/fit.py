import json, os, sys, copy, subprocess, tempfile, shutil, glob, numpy as np
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..')); import db_error as D
BIN = os.path.join(os.path.dirname(__file__), '../../build/ilanaTableTest_artefacts/Release/ilanaTableTest')
K = os.environ.get('K6_WORK', '/tmp/k6')   # holds p0/ (the built-in parts, written by the first ILANA_K6_PARTS run) and base/ (ILANA_K6_DUMP renders)
BASE = {k: json.load(open(f'{K}/p0/{k}.json')) for k in ('exciter', 'string', 'body')}
REF = {}
for f in glob.glob(f'{K}/base/replay-*.f32'):
    tag = os.path.basename(f)[7:]
    REF[tag] = np.fromfile(f, np.float32).reshape(2, -1).T
GROUPS = [0, 80, 160, 320, 640, 1280, 1e9]
# params: name -> (start, step, lo, hi)
P = {'noiseLog': (-3.0, 0.25, -5, 0), 'dyn': (1.799, 0.3, 0, 3), 'burstMs': (3.0, 4, 0.3, 20), 'colour': (0.6, 0.08, 0, 1), 'bright': (0.0, 0.5, -3, 3)}
for g in range(6):
    P[f'bOff{g}'] = (0.0, 4.0, -30, 30); P[f'bDead{g}'] = (-84.0, 8.0, -84, 0); P[f'bRing{g}'] = (0.0, 0.3, -2, 2)
for r in range(5):
    P[f'sDb{r}'] = (0.0, 2.0, -20, 20); P[f'sTilt{r}'] = (0.0, 1.5, -12, 12)

def parts(x):
    e = copy.deepcopy(BASE['exciter']); s = copy.deepcopy(BASE['string']); b = copy.deepcopy(BASE['body'])
    e['noise'] = 10 ** x['noiseLog'] if x['noiseLog'] > -4.9 else 0.0; e['dynamics'] = x['dyn']; e['contactMs'] = x['burstMs']; e['bounce'] = x['colour']; e['brightness'] = x['bright']
    for m in b['modes']:
        g = max(i for i in range(6) if m['hz'] >= GROUPS[i])
        if m['db'] <= -60: m['db'] = max(m['db'], x[f'bDead{g}'])
        else: m['db'] = m['db'] + x[f'bOff{g}']
        m['ring'] = max(0.2, min(30, m['ring'] * 2 ** x[f'bRing{g}']))
    for r, a in enumerate(s['registers']):
        a['db'] += x[f'sDb{r}']; a['tilt'] += x[f'sTilt{r}']
    return e, s, b

def render(x):
    d = tempfile.mkdtemp(dir=f'{K}/tmp')
    for k, v in zip(('exciter', 'string', 'body'), parts(x)):
        json.dump(v, open(f'{d}/{k}.json', 'w'))
    env = dict(os.environ, ILANA_TEST_ONLY='k6', ILANA_K6_PARTS=d, ILANA_K6_DUMP=d + '/out', ILANA_K6_DUMP_ONLY='kit')
    subprocess.run([BIN], env=env, stdout=subprocess.DEVNULL, check=True)
    return d

def score(d, detail=False):
    W, A, G = [], [], []
    for tag, ref in REF.items():
        syn = np.fromfile(f'{d}/out/kit-{tag}', np.float32).reshape(2, -1).T
        if not np.isfinite(syn).all() or np.abs(syn).max() > 50: return 99.0, {}
        syn = D.align(ref, syn)
        E, g, t = D.cells(ref, syn, aligned=True)
        Ea, _, _ = D.cells(ref, syn, 0, 0.1, aligned=True)
        W.append(E.mean()); A.append(Ea.mean()); G.append((tag, g))
    gains = np.array([g for _, g in G])
    obj = np.mean(W) + 0.3 * np.mean(A) + 0.2 * gains.std()
    info = dict(whole=float(np.mean(W)), attack=float(np.mean(A)), gainSpread=float(gains.std()))
    return float(obj), info

def evaluate(x):
    d = render(x)
    try: return score(d)
    finally: shutil.rmtree(d, ignore_errors=True)

if __name__ == '__main__':
    os.makedirs(f'{K}/tmp', exist_ok=True)
    state = f'{K}/fit/state.json'
    x = json.load(open(state)) if os.path.exists(state) else {k: v[0] for k, v in P.items()}
    for k, v in P.items(): x.setdefault(k, v[0])
    steps = {k: v[1] for k, v in P.items()}
    best, info = evaluate(x)
    print('start', round(best, 3), info, flush=True)
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 6
    for rnd in range(rounds):
        improved = 0
        for k in P:
            lo, hi = P[k][2], P[k][3]
            cands = []
            for sgn in (1, -1):
                y = dict(x); y[k] = min(hi, max(lo, x[k] + sgn * steps[k]))
                if y[k] != x[k]: cands.append(y)
            with ThreadPoolExecutor(2) as ex:
                res = list(ex.map(evaluate, cands))
            j = int(np.argmin([r[0] for r in res])) if res else -1
            if j >= 0 and res[j][0] < best - 1e-3:
                x = cands[j]; best, info = res[j]; improved += 1
                # try going further in the same direction once
                y = dict(x); y[k] = min(hi, max(lo, x[k] + (x[k] - (cands[1 - j][k] if len(cands) > 1 else x[k])) / 2))
                print(f'  {k} -> {x[k]:.3f}  {best:.3f} {info}', flush=True)
                json.dump(x, open(state, 'w'))
            else:
                steps[k] *= 0.6
        print('round', rnd, round(best, 3), info, 'improved', improved, flush=True)
    json.dump(x, open(state, 'w'))
