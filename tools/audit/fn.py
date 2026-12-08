#!/usr/bin/env python3
"""fn.py fn -- per source file of the plugins (core shared/ and src/, both game repos' game directories): line count, function count, lines over 180/300 chars, longest line, and every function of 70+ lines or 9k+ chars. Run: python3 core/tools/audit/fn.py fn
Sources are found as siblings of the core (gta3-coop-asi, gtavc-coop-asi next to gta-coop-core; ASI_PROJECTS=<dir> overrides). Read only.
"""
import re,sys,os,glob
import os
P=os.environ.get('ASI_PROJECTS') or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','..'))+'/'
files=sorted(glob.glob(P+'gta-coop-core/shared/*')+glob.glob(P+'gta-coop-core/src/*')+glob.glob(P+'gta3-coop-asi/iii/*.cpp')+glob.glob(P+'gta3-coop-asi/shared/iii/*')+glob.glob(P+'gtavc-coop-asi/vc/*.cpp')+glob.glob(P+'gtavc-coop-asi/shared/vc/*'))
start=re.compile(r'^[A-Za-z_][\w:~]*\(')
def funcs(lines):
    out=[];i=0;n=len(lines)
    while i<n:
        l=lines[i]
        if start.match(l) and not l.startswith(('static_assert','COOP_','ASI_','DEFINE','if(','for(','while(','switch(')) and not l.rstrip().endswith(';'):
            name=l.split('(')[0]
            # find opening brace then matching close at col 0
            j=i
            while j<n and not lines[j].startswith('{'):
                if lines[j].rstrip().endswith('}') and '{' in lines[j]: break
                j+=1
                if j-i>3: break
            if j<n and lines[j].startswith('{'):
                k=j+1
                while k<n and not lines[k].startswith('}'): k+=1
                out.append((name,i+1,k-i+1,sum(len(x) for x in lines[i:k+1])))
                i=k
        i+=1
    return out
mode=sys.argv[1]
for f in files:
    lines=open(f,errors='replace').read().split('\n')
    short=f.replace(P,'')
    if mode=='fn':
        fs=funcs(lines)
        big=[x for x in fs if x[2]>=70 or x[3]>=9000]
        long=sum(1 for l in lines if len(l)>180)
        vlong=sum(1 for l in lines if len(l)>300)
        print(f'## {short}: {len(lines)} lines, {len(fs)} fns, lines>180ch {long}, >300ch {vlong}, maxline {max(map(len,lines))}')
        for x in sorted(big,key=lambda x:-x[3]): print(f'   {x[0]}:{x[1]} {x[2]} lines {x[3]//1000}k chars')
