"""Exercise the complete bounded domain against two local builds, twice per JVM adapter."""
import itertools
import os
from pathlib import Path
import struct
import subprocess as sp
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GRAPH = HERE / 'capsules'
T = GRAPH / 'transfer'
MAPPED = Path(os.environ['WORLDLINE2']) / 'local/workspaces/b1.7.3/minecraft_server/bin'
JDK = Path(os.environ['JAVA_HOME']) / 'bin'
COUNT = 65 ** 3

def framed(stream):
    n, = struct.unpack('<I', stream.read(4))
    data = stream.read(n)
    if len(data) != n:
        raise ValueError('truncated oracle output')
    return data

def twin(folder):
    # Use the same harness with the public names of the locally mapped classes.
    src = (T/'oracle/ChestOracle.java').read_text()
    for a,b in [('gk ', 'TileEntityChest '), ('new gk()', 'new TileEntityChest()'),
                ('fy ', 'ItemStack '), ('new fy(', 'new ItemStack('),
                ('chest.a(0, new', 'chest.setInventorySlotContents(0, new'),
                ('chest.a(0, count)', 'chest.decrStackSize(0, count)'),
                ('chest.d_(', 'chest.getStackInSlot('), ('chest.d()', 'chest.getInventoryStackLimit()'),
                ('left.a)', 'left.stackSize)'), ('taken.a)', 'taken.stackSize)')]:
        src = src.replace(a, b)
    bridge = folder/'ChestOracle.java'
    bridge.write_text('import net.minecraft.src.TileEntityChest; import net.minecraft.src.ItemStack;\n' + src)
    sp.run([JDK/'javac', '-proc:none', '-cp', MAPPED, '-d', folder, bridge], check=True)

def main(folder):
    questions, response = folder/'input', folder/'reply'
    with questions.open('wb') as f:
        for row in itertools.product(range(65), repeat=3):
            f.write(struct.pack('<I3B', 3, *row))
    twin(folder)
    with (T/'cases.bin').open('rb') as f:
        pin = framed(f)
    expected = None
    for oracle, cmd in [
        ('official', [ROOT/'capc', 'queue', T, 'direct', questions, response]),
        ('mapped', [JDK/'java', '-Xmx256m', '-cp', f'{folder}:{MAPPED}', 'ChestOracle', questions, response, 'mapped'])]:
        for attempt in range(2):
            sp.run(cmd, check=True, cwd=folder, timeout=90)
            with response.open('rb') as f:
                identity = framed(f)
                if oracle == 'official' and identity != pin:
                    raise ValueError('oracle identity changed')
                rows = f.read()
            if expected is None:
                expected = rows
            if rows != expected:
                raise ValueError(f'{oracle} run {attempt+1} differs')
        print(f'+ {oracle} x2', flush=True)
    with response.open('rb') as f:
        framed(f)
        answers = bytearray()
        for _ in range(COUNT):
            left, held = map(int, framed(f).split())
            answers.extend((left, held))
        if f.read(1):
            raise ValueError('extra oracle answers')
    driver = folder/'matrix.c'
    driver.write_text('''#include "capsule.h"
#include <stdio.h>
int main(void) {
  for (unsigned s=0; s<=64; ++s)
    for (unsigned h=0; h<=64; ++h)
      for (unsigned r=0; r<=64; ++r) {
        stacks out = transfer(s,h,r);
        if (out.stock > 64 || out.held > 64 || out.stock + out.held != s + h) return 1;
        putchar((int)out.stock);
        putchar((int)out.held);
      }
  return fflush(stdout) != 0;
}
''')
    for src in [T/'transfer.c', T/'lab/bulk.c']:
        for compiler in ('clang', 'gcc'):
            exe = folder/'matrix'
            sp.run([compiler, '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', T,
                    driver, src, GRAPH/'allowance/allowance.c', '-o', exe], check=True)
            result = sp.check_output([exe], timeout=5)
            if len(result) != COUNT * 2:
                raise ValueError('incomplete C output')
            if result != answers:
                i = next(i//2 for i,(a,b) in enumerate(zip(result, answers)) if a != b)
                raise ValueError(f'{compiler} {src.name} mismatch at {i//4225} {i//65%65} {i%65}')
            print(f'+ {compiler} {src.name} {COUNT}/{COUNT}', flush=True)

if __name__ == '__main__':
    with TemporaryDirectory(dir='/dev/shm') as where:
        main(Path(where))
