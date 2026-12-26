"""Local, trusted submissions only. The grader and both implementations compile separately."""
import hashlib
import json
from pathlib import Path
import subprocess as sp
import argparse
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent

def fingerprint(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def score(source, directory):
    result = {'source':fingerprint(source),'checks':{}}
    for tool in ('clang','gcc'):
        exe = directory/tool
        args = [tool,'-std=c11','-O2','-Wall','-Wextra','-Wconversion','-Werror',
                '-fsanitize=undefined','-fno-sanitize-recover=all',source,HERE.parent/'tests/beautiful/grade.c','-o',exe]
        try:
            sp.run(args, cwd=directory, check=True, timeout=20)
            answer = sp.run([exe],cwd=directory,timeout=4,capture_output=True,text=True)
            ok = answer.returncode==0 and answer.stdout.strip()=='69632'
            result['checks'][tool] = 'pass' if ok else 'fail'
        except (sp.CalledProcessError, sp.TimeoutExpired):
            result['checks'][tool] = 'fail'
    return result

def compare(control, candidate):
    with TemporaryDirectory(dir='/dev/shm') as work:
        a,b = [score(p.resolve(), Path(work)) for p in (control,candidate)]
    previous = {k for k,v in a['checks'].items() if v=='pass'}
    current = {k for k,v in b['checks'].items() if v=='pass'}
    return {'control':a,'candidate':b,'task':fingerprint(HERE/'transfer.md'),
            'grader':fingerprint(HERE.parent/'tests/beautiful/grade.c'),'skill':fingerprint(HERE.parent/'skills/c-best-practices/SKILL.md'),
            'outcome':'regression' if previous-current else 'improved' if current-previous else 'tie',
            'adoption':'review required','scope':'one paired task, two compilers'}, (0 if len(current)==2 else 1)

if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('control',type=Path)
    parser.add_argument('candidate',type=Path)
    args = parser.parse_args()
    try:
        result,status=compare(args.control, args.candidate)
    except OSError as error:
        parser.error(str(error))
    print(json.dumps(result,indent=2))
    raise SystemExit(status)
