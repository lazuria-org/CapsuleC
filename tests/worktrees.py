"""Measure a committed snapshot, in a private Git clone and an empty runner cache."""
import concurrent.futures as jobs
import json
import os
from pathlib import Path
import selectors
import statistics
import subprocess as sp
from tempfile import TemporaryDirectory
from time import perf_counter

def git(root, *args):
    return sp.check_output(['git', '-C', root, *args], text=True, stderr=sp.PIPE).strip()

def occupied(root):
    return int(sp.check_output(['du', '-sB1', root]).split()[0])

def read_line(process):
    with selectors.DefaultSelector() as sel:
        sel.register(process.stdout, selectors.EVENT_READ)
        if not sel.select(20):
            raise TimeoutError('watch did not report')
        row = json.loads(process.stdout.readline())
        if row['outcome'] != 'pass':
            raise RuntimeError(row)
        return row

def measure(tree):
    command = ['./capc', 'watch', 'capsules/face_masks', '--json']
    source = tree / 'capsules/face_masks/face_masks.c'
    text = source.read_bytes()
    with sp.Popen(command, cwd=tree, stdout=sp.PIPE) as process:
        try:
            read_line(process)
            observations = []
            for i in range(5):
                part = source.with_suffix('.edit')
                part.write_bytes(text + f'\n/* edit {i} */\n'.encode())
                start = perf_counter()
                part.replace(source)
                row = read_line(process)
                wall = 1000 * (perf_counter() - start)
                build = next(c['ms'] for c in row['criteria'] if c['id'] == 'build')
                observations.append((wall, build))
            return observations
        finally:
            process.terminate()
            process.wait(timeout=5)
            source.write_bytes(text)

def distribution(xs):
    return {'p50': round(statistics.median(xs), 2), 'p95': round(sorted(xs)[int(.95 * len(xs))], 2)}

with TemporaryDirectory(prefix='capc-checkouts-') as temp, TemporaryDirectory(dir='/dev/shm') as bins:
    root = Path(temp)
    os.environ['CAPC_BIN_DIR'] = bins
    git(root, 'clone', '-q', '--shared', '--no-checkout', os.environ['CAPC_HOME'], 'repository')
    repo = root / 'repository'
    trees = [root / str(n) for n in range(10)]
    for t in trees:
        git(repo, 'worktree', 'add', '-q', '--detach', t, 'HEAD')
    before = occupied(root)
    start = perf_counter()
    sp.run(['./capc', 'fast', 'capsules/face_masks'], cwd=trees[0], stdout=sp.DEVNULL, check=True)
    cold = (perf_counter() - start) * 1000
    with jobs.ThreadPoolExecutor(max_workers=10) as pool:
        rows = sum(pool.map(measure, trees), [])
    if any(git(t, 'status', '--porcelain') for t in trees):
        raise RuntimeError('a build left artifacts in a worktree')
    runners = [f for f in Path(bins).iterdir() if f.suffix != '.lock']
    if len(runners) != 1:
        raise RuntimeError('expected one shared runner')
    print(json.dumps(dict(revision=git(repo, 'rev-parse', 'HEAD'), worktrees=len(trees), edits=len(rows),
        cold_first_verdict_ms=round(cold, 2), save_to_verdict_ms=distribution([v[0] for v in rows]),
        tcc_ms=distribution([v[1] for v in rows]), allocated_checkout_bytes=before,
        checkout_delta_bytes=occupied(root)-before, runner_bytes=runners[0].stat().st_size, runners=len(runners))))
