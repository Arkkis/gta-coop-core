#!/usr/bin/env python3
"""objfuncs.py OBJ... -- one line per function symbol: "<name>\t<hash>". The hash covers the function's disassembled bytes
(llvm-objdump -dr) with relocations by symbol name and no addresses, so a function that only moved in its section or to another
object hashes the same. Used by core/tools/asi-objcmp.sh."""
import hashlib, re, subprocess, sys

HEAD = re.compile(r'^[0-9a-f]+ <(.+)>:$')
ADDR = re.compile(r'^\s*[0-9a-f]+:\s+')                    # "  1f:  " instruction and relocation offsets
TARGET = re.compile(r'0x[0-9a-f]+ (<[^>]+>)')              # "jmp 0x2a <f+0x1a>" -> "jmp <f+0x1a>" (section address dropped)

def functions(obj):
    text = subprocess.run(['llvm-objdump', '-dr', '--no-show-raw-insn', obj], capture_output=True, text=True, check=True).stdout
    name, body, out = None, [], {}
    for line in text.splitlines() + ['']:
        m = HEAD.match(line)
        if m or not line.strip():
            if name is not None and body:
                out.setdefault(name, []).append('\n'.join(body))
            name, body = (m.group(1) if m else None), []
        elif name is not None:
            line = TARGET.sub(r'\1', ADDR.sub('', line)).strip()
            body.append(line)
    return out

for obj in sys.argv[1:]:
    for name, bodies in functions(obj).items():
        for b in bodies:
            print(name + '\t' + hashlib.sha1(b.encode()).hexdigest()[:16])
