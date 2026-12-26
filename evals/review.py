"""Score two independent reviews against the same immutable, named checklist."""
import argparse
import json
from pathlib import Path
from compare import fingerprint

DECK = Path(__file__).with_name('decision-cases.json')

def compare(first, second):
    checks = [(row['id'],row['criteria']) for row in json.loads(DECK.read_text())]
    def passes(record):
        if not isinstance(record,dict) or record.keys()!={k for k,_ in checks}:
            raise ValueError('expected one entry for every task')
        out = set()
        for key, rules in checks:
            flags = record[key]
            if type(flags)!=list or len(flags)!=len(rules) or any(type(v)!=bool for v in flags):
                raise ValueError(f'{key}: expected one boolean per check')
            out.update(f'{key}/{i+1}' for i,ok in enumerate(flags) if ok)
        return out
    a,b = passes(first),passes(second)
    return dict(rubric=fingerprint(DECK),lost=sorted(a-b),gained=sorted(b-a),
                outcome='regression' if a-b else 'improved' if b-a else 'tie',
                adoption='new withheld trial and human review required'),int(bool(a-b))

if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('control',type=Path)
    parser.add_argument('candidate',type=Path)
    args = parser.parse_args()
    try:
        result,code = compare(json.loads(args.control.read_text()),json.loads(args.candidate.read_text()))
    except (ValueError,OSError) as error:
        parser.error(str(error))
    print(json.dumps(result,indent=2))
    raise SystemExit(code)
