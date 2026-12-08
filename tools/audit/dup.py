#!/usr/bin/env python3
"""dup.py -- how much of the III game directory (iii/*.cpp, shared/iii/*) is line-for-line identical to VC's (vc/*.cpp, shared/vc/*): per file the share of code lines (over 40 chars, comments stripped) found in the other game, and the longest identical runs. Run: python3 core/tools/audit/dup.py. Read only.
"""
import re,glob,os
import os
P=os.environ.get('ASI_PROJECTS') or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','..'))+'/'
def norm(l): return re.sub(r'\s+',' ',re.sub(r'//.*','',l)).strip()
def load(g):
    d={}
    for f in sorted(glob.glob(g)):
        d[os.path.basename(f)]=[norm(l) for l in open(f,errors='replace')]
    return d
for a,b in ((P+'gta3-coop-asi/iii/*.cpp',P+'gtavc-coop-asi/vc/*.cpp'),(P+'gta3-coop-asi/shared/iii/*',P+'gtavc-coop-asi/shared/vc/*')):
    A=load(a);B=load(b)
    allB={}
    for fb,ls in B.items():
        for i,l in enumerate(ls):
            if len(l)>40: allB.setdefault(l,(fb,i+1))
    print('==',a.split('/')[-2],'vs',b.split('/')[-2])
    for fa,ls in A.items():
        sig=[(i,l) for i,l in enumerate(ls) if len(l)>40]
        hit=[(i,allB[l]) for i,l in sig if l in allB]
        by={}
        for i,(fb,j) in hit: by[fb]=by.get(fb,0)+1
        print(f'{fa}: {len(sig)} code lines, {len(hit)} identical in VC ({100*len(hit)//max(1,len(sig))}%) -> {by}')
        # runs of consecutive identical significant lines
        runs=[];cur=[]
        hs=set(i for i,_ in hit); idx=[i for i,_ in sig]
        for i in idx:
            if i in hs: cur.append(i)
            else:
                if len(cur)>=8: runs.append((cur[0]+1,cur[-1]+1,len(cur)))
                cur=[]
        if len(cur)>=8: runs.append((cur[0]+1,cur[-1]+1,len(cur)))
        d=dict(hit)
        for r in sorted(runs,key=lambda r:-r[2])[:6]: print(f'    {fa}:{r[0]}-{r[1]} ({r[2]} lines) = {d[r[0]-1][0]}:{d[r[0]-1][1]}')
