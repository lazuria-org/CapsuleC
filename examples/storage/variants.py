"""Prepare a single candidate and a separate, fixed evaluation set before the search."""
from pathlib import Path
import sys

def generate(out):
    out.mkdir()
    source = (Path(__file__).parent / 'capsules/transfer/transfer.c').read_text()
    def variant(path, line):
        text = source.replace('  while (', f'  {line}\n  while (', 1)
        if source == text:
            raise ValueError('reference loop changed')
        path.write_text(text)
    variant(out/'candidate.c', 'if (request > allowance(held)) return (stacks){stock, held};')
    reserved = out/'reserved'
    reserved.mkdir()
    for name, line in {
        'unlimited': 'if (held < 64 && request > 64 - held && stock > 64 - held) return (stacks){stock - 1, held + 1};',
        'overfull': 'if (held < 64 && stock > 64 - held && request > 64 - held) return (stacks){stock - 1, 65};',
        'one-short': 'if (held && held < 64 && stock >= 64 - held && request >= 64 - held) request = 63 - held;',
        'skip-last': 'if (held == 63) request = 0;',
        'no-partial': 'if (request > stock) request = 0;',
        'double': 'if (request < 32) request *= 2;',
        'zero': 'if (!request) request = 1;',
        'only-empty': 'if (held != 0) request = 0;',
        'limit': 'if (stock == 64 && request == 64) request = 32;',
        'transpose': 'unsigned t = request; request = stock; stock = t;',
        'round': 'request &= ~1u;',
        'single': 'if (stock == 1) request = 0;',
    }.items():
        variant(reserved/(name+'.c'), line)

if __name__ == '__main__':
    generate(Path(sys.argv[1]))
