#!/usr/bin/env python3
# core/tools/asi-opcodes.py -- <game>/engine/opcodes.h of the game repo: the number of each script command the game's own ASI files name as OP_<NAME>
# (<game>/*.cpp), from plugin-sdk's eScriptCommands.h (asi_game.commands). Not run by the build: opcodes.h is committed; run it after
# naming a new OP_ in a game file (needs plugin-sdk). The cases both games share (core/shared/coop_script_cmds_*.inc) count as each game's.
import re, sys, glob, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import asi_game as AG
root = AG.root; game = AG.name
names = AG.commands()
num = {n: i for i, n in enumerate(names) if n}
for n, v in () if game != 'iii' else (('NOP', 0), ('IS_PLAYER_IN_AREA_2D', 0x56), ('CREATE_PLAYER', 83), ('LOCATE_PLAYER_IN_CAR_3D', 247), ('SET_PLAYER_CONTROL', 436)): assert num[n] == v, n
used = sorted({m for f in glob.glob(root + '/%s/*.cpp' % game) + glob.glob(AG.core + '/shared/coop_script_cmds_*.inc') for m in re.findall(r'\bOP_([A-Z0-9_]+)', open(f).read())}, key=lambda n: num.get(n, -1))
bad = [n for n in used if n not in num]
if bad: sys.exit('asi-opcodes.py: no such script command: ' + ' '.join(bad))
open(root + '/%s/engine/opcodes.h' % game, 'w').write('// written by tools/asi-opcodes.py: script command numbers\nenum {\n' + ''.join('\tOP_%s = 0x%03X,\n' % (n, num[n]) for n in used) + '};\n')
