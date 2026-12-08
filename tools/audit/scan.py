#!/usr/bin/env python3
"""scan.py <statics|rawptr|time|getenv|lit|printf|dates|commented|todo> [max] -- greps the plugin sources (as fn.py) for one pattern family and prints the hits per file (max hits per file, default 400): function statics, raw pointers kept across frames, time comparisons, getenv, literals, printf formats, dated comments, commented-out code, TODOs. Run: python3 core/tools/audit/scan.py statics. Read only.
"""
import re,sys,glob
import os
P=os.environ.get('ASI_PROJECTS') or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','..'))+'/'
files=sorted(glob.glob(P+'gta-coop-core/shared/*')+glob.glob(P+'gta-coop-core/src/*')+glob.glob(P+'gta3-coop-asi/iii/*.cpp')+glob.glob(P+'gta3-coop-asi/shared/iii/*')+glob.glob(P+'gtavc-coop-asi/vc/*.cpp')+glob.glob(P+'gtavc-coop-asi/shared/vc/*'))
what=sys.argv[1]
def th_mask(lines):
    # True where inside #ifdef COOP_TESTHOOKS
    m=[];stack=[]
    for l in lines:
        s=l.strip()
        if s.startswith('#if'):
            stack.append('COOP_TESTHOOKS' in s and 'ifndef' not in s)
        elif s.startswith('#else') and stack: stack[-1]= False if stack[-1] else stack[-1]
        elif s.startswith('#endif') and stack: stack.pop()
        m.append(any(stack))
    return m
for f in files:
    if 'cooptest' in f and what not in('dates',): continue
    lines=open(f,errors='replace').read().split('\n'); short=f.replace(P,'').replace('gta-coop-core/','').replace('gta3-coop-asi/','III:').replace('gtavc-coop-asi/','VC:')
    mask=th_mask(lines); hits=[]
    for i,l in enumerate(lines):
        code=l
        if what=='statics':
            m=re.match(r'^\s+static\s+(?!const\b)(.{0,70})',l)
            if m and not mask[i] and 'TestEnv' not in l and 'getenv' not in l: hits.append(f'{i+1}: {m.group(1).strip()[:70]}')
        elif what=='getenv':
            if 'getenv(' in l and not mask[i]: 
                k=l.find('getenv('); hits.append(f'{i+1}: {l[max(0,k-40):k+45].strip()}')
        elif what=='rawptr':
            m=re.match(r'^(static\s+)?(C\w*(Ped|Vehicle|Entity|Object|Automobile|Physical|Boat|Heli|Plane|Bike)\w*)\s*\*\s*(\w+)\s*(=[^;]*)?;',l)
            if m: hits.append(f'{i+1}: {m.group(2)} *{m.group(4)}')
            m=re.match(r'^\s+static\s+(C\w*(Ped|Vehicle|Entity|Object|Automobile|Physical)\w*)\s*\*\s*(\w+)',l)
            if m: hits.append(f'{i+1}: fnstatic {m.group(1)} *{m.group(3)}')
        elif what=='time':
            for m in re.finditer(r'(?<!\(int32\)\()(?<![\w.])(now|NowMs\(\)|CTimer::GetTimeInMilliseconds\(\))\s*-\s*[\w.\[\]>-]+\s*[<>]=?\s*\w',l):
                pre=l[max(0,m.start()-9):m.start()]
                if '(int32)' in pre or 'int32' in pre: continue
                if 'CTimer' in m.group(0): continue
                hits.append(f'{i+1}: {l[max(0,m.start()-12):m.end()+12].strip()}')
            for m in re.finditer(r'[\w.\[\]>-]+(At|Ms|Time|Since|Until)\s*[<>]=?\s*(now|NowMs\(\))',l):
                hits.append(f'{i+1}: {l[max(0,m.start()-5):m.end()+5].strip()}')
            for m in re.finditer(r'(?<![\w(])(now|NowMs\(\))\s*[<>]=?\s*[\w.\[\]>-]+',l):
                hits.append(f'{i+1}: {l[max(0,m.start()-5):m.end()+10].strip()}')
        elif what=='dates':
            pass
        elif what=='commented':
            if re.match(r'^\s*//\s*(if\(|for\(|[\w.>-]+\s*=\s*[^=].*;|[\w:]+\(.*\);|return\b.*;|printf\()',l): hits.append(f'{i+1}: {l.strip()[:90]}')
        elif what=='lit':
            if re.search(r'for\(int \w+ = 0; \w+ < (128|64|32|256)\b',l) or re.search(r'\[(128|64)\]',l): hits.append(f'{i+1}: {l.strip()[:100]}')
        elif what=='printf':
            if re.search(r'\bprintf\("(?!\[COOP\])',l) and not mask[i]: hits.append(f'{i+1}: {l.strip()[:90]}')
        elif what=='todo':
            if re.search(r'TODO|FIXME|XXX|HACK|\btemporary\b|for now\b|workaround|work around',l): hits.append(f'{i+1}: {l.strip()[:110]}')
    if what=='dates':
        d=sum(len(re.findall(r'20\d\d-\d\d-\d\d',l)) for l in lines); h=sum(l.count('hand test') for l in lines); s=sum(l.count('soak') for l in lines)
        cm=sum(1 for l in lines if l.strip().startswith('//')); print(f'{short}: dates {d}, "hand test" {h}, "soak" {s}, comment-only lines {cm}/{len(lines)}'); continue
    if hits:
        print(f'## {short} ({len(hits)})'); 
        for h in hits[:int(sys.argv[2]) if len(sys.argv)>2 else 400]: print('  '+h)
