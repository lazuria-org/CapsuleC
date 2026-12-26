#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
python3 -B - <<'PY'
import json,sys
from pathlib import Path
from tempfile import TemporaryDirectory
sys.path.insert(0,'evals')
from compare import compare
from review import compare as grade, DECK
with TemporaryDirectory(dir='/dev/shm') as tmp:
    good,bad = (Path(tmp)/name for name in ('good.c','bad.c'))
    good.write_text('''#include <stdint.h>
typedef struct { uint32_t left,held; } pair;
pair move_items(uint32_t stock,uint32_t held,uint32_t n,uint32_t cap) {
    if (stock<n) n=stock;
    if (held>=cap) n=0;
    else if (cap-held<n) n=cap-held;
    return (pair){stock-n,held+n};
}
''')
    bad.write_text(good.read_text().replace('held+n','held'))
    result,code = compare(good,bad)
    assert code==1 and result['outcome']=='regression', result
    assert set(result['control']['checks'].values())=={'pass'}
    assert set(result['candidate']['checks'].values())=={'fail'}
scores = {t['id']:[True]*len(t['criteria']) for t in json.loads(DECK.read_text())}
worse = dict(scores,slice=[False,True,True])
assert grade(scores,worse)[1]==1
assert grade(worse,scores)[0]['outcome']=='improved'
assert grade(scores,scores)[0]['outcome']=='tie'
for x in ({},dict(scores,slice=[1,True,True]),dict(scores,slice=[True])):
    try:
        grade(scores,x)
        raise AssertionError(x)
    except ValueError:
        pass
print('beautiful: paired grading and anti-regression checks passed')
PY
