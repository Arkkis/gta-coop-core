#!/usr/bin/env python3
"""hdr.py -- which names of core/shared/coop_internal.h are used in only one file (candidates for static) or none, which CCoop members of coop.h are referenced nowhere, and counts of repeated idioms across the shared files. Run: python3 core/tools/audit/hdr.py. Read only.
"""
import re,glob,os
import os
P=os.environ.get('ASI_PROJECTS') or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),'..','..','..'))+'/'
S=P+'gta-coop-core/shared/'
src={os.path.relpath(f,P):open(f,errors='replace').read() for f in glob.glob(S+'*.cpp')+glob.glob(S+'*.inc')+glob.glob(P+'gta3-coop-asi/shared/iii/*')+glob.glob(P+'gtavc-coop-asi/shared/vc/*')+glob.glob(P+'gta3-coop-asi/iii/*.cpp')+glob.glob(P+'gtavc-coop-asi/vc/*.cpp')}
h=open(S+'coop_internal.h',errors='replace').read()
names=set()
for l in h.split('\n'):
    if l.startswith('extern'):
        for m in re.finditer(r'[\*&\s](\w+)\s*(\[[^\]]*\])*\s*[,;]',re.sub(r'//.*','',l)): names.add(m.group(1))
    m=re.match(r'^(?!static|inline|struct|enum|typedef|#|//|\s)[\w:\*&<> ]+?[\s\*&](\w+)\((?!.*\{)',l)
    if m: names.add(m.group(1))
one=[];zero=[]
for n in sorted(names):
    r=re.compile(r'\b'+re.escape(n)+r'\b')
    users=[f for f,t in src.items() if r.search(t)]
    core=[u for u in users]
    if len(users)==1: one.append((n,users[0].split('/')[-1]))
    if len(users)==0: zero.append(n)
print('coop_internal.h names:',len(names),'| used in ONE file:',len(one),'| used in NO file:',len(zero))
by={}
for n,f in one: by.setdefault(f,[]).append(n)
for f,ns in sorted(by.items()): print(' ',f,len(ns),':',' '.join(ns)[:420])
print('  none:',' '.join(zero)[:400])
# coop.h: CCoop members naming a game in their comment
ch=open(S+'coop.h',errors='replace').read().split('\n')
iii=sum(1 for l in ch if re.search(r'//\s*III\b',l)); vc=sum(1 for l in ch if re.search(r'//\s*VC\b',l))
print('coop.h members commented III-only:',iii,'VC-only:',vc,'members:',sum(1 for l in ch if l.startswith('\tstatic ')))
# CCoop members never referenced outside coop.h
mem=[]
for l in ch:
    m=re.match(r'^\tstatic [^;(]*?[\s\*&](\w+)\s*[(;\[=]',l)
    if m: mem.append(m.group(1))
dead=[n for n in mem if not any(re.search(r'\b'+n+r'\b',t) for t in src.values())]
print('CCoop members referenced nowhere:',len(dead),' '.join(dead)[:600])
# patterns
tot=lambda rx:{f.split('/')[-1]:len(re.findall(rx,t)) for f,t in src.items() if re.search(rx,t)}
print('log throttle idiom:',sum(tot(r'static uint32 (said|lastSaid)\w*;').values()))
print('out[COOP_MAX_PACKET] send buffers:',tot(r'uint8 out\[(COOP_MAX_PACKET|sizeof)'))
print('pool walks GetPedPool/GetVehiclePool loops:',sum(tot(r'for\(int \w+ = 0; \w+ < \w+->GetSize\(\)').values()), sum(tot(r'->GetSize\(\)').values()))
print('isHost ? "guest" : "host":',sum(tot(r'isHost \? "(guest|host)" : "(guest|host)"').values()))
print('CVector(x[0], x[1], x[2]) from wire floats:',sum(tot(r'CVector \w+\((\w+[.>-]+)*\w+\[0\], ').values()))
print('raw exe addresses in game dirs (0x4-0x9 6 hex):',{f.split('/')[-1]:len(re.findall(r'\b0x[4-9A-F][0-9A-F]{5}\b',t)) for f,t in src.items() if '/iii/' in f or '/vc/' in f})
