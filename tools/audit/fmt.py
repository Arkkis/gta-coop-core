"""fmt.py -- source formatter for the one-statement-per-line slice (docs/PLAN-refactor-merged.md, slice 2). Changes layout only, never a token.

    python3 fmt.py <file> <out>            lay out <file>: a line over ~120 columns, or a line holding several statements, is
                                           re-broken; a trailing comment that makes a line long moves above its code
    python3 fmt.py <file> <out> all        also re-join and re-break every multi-line statement
    python3 fmt.py <file> <out> post       only: `#define` lines over 140 columns wrapped with backslash continuation (at a space between
                                           tokens, never in a string), and a trailing /* comment */ on a long line moved above it as //
    python3 fmt.py <file> <out> refill     only the calls wrapped one argument per line (3+ such lines, no comment inside): re-wrapped
                                           with the arguments filling each line up to 140 columns (never inside an argument)

Breaks only at top-level commas, `&&`/`||`, `:` of a ternary and arithmetic operators; a string literal is never split. After a
format string the arguments fill the continuation lines; one per line only when a single argument is itself long.
Prints `UNBREAKABLE` for what it could not bring under 140 columns. Check the result with core/tools/asi-objcmp.sh.
"""
import sys,re
W=140; LIM=160; TRIG=120
def vis(s):
    return len(s.expandtabs(4))
def tokenize(s):
    # returns list of (kind,text); kinds: ws str lc bc word num p
    t=[];i=0;n=len(s)
    while i<n:
        c=s[i]
        if c in ' \t':
            j=i
            while j<n and s[j] in ' \t': j+=1
            t.append(('ws',s[i:j]));i=j
        elif c=='"' or c=="'":
            j=i+1
            while j<n and s[j]!=c:
                if s[j]=='\\': j+=1
                j+=1
            t.append(('str',s[i:j+1]));i=j+1
        elif s.startswith('//',i):
            t.append(('lc',s[i:]));i=n
        elif s.startswith('/*',i):
            j=s.find('*/',i+2)
            if j<0: t.append(('bcopen',s[i:]));i=n
            else: t.append(('bc',s[i:j+2]));i=j+2
        elif c.isalnum() or c=='_':
            j=i
            while j<n and (s[j].isalnum() or s[j]=='_' or s[j]=='.' and s[i].isdigit()): j+=1
            t.append(('word',s[i:j]));i=j
        else:
            if s.startswith('::',i) or s.startswith('->',i): t.append(('p',s[i:i+2]));i+=2
            else: t.append(('p',c));i+=1
    return t
CTRL={'if','for','while','switch'}
def split_comment(toks):
    for k,(kd,tx) in enumerate(toks):
        if kd=='lc':
            code=toks[:k]
            while code and code[-1][0]=='ws': code=code[:-1]
            return code,tx
    return toks,None
def wrapc(text,level,prefix='// '):
    parts=re.split(r'\s*\t+//\s*',text[2:].strip())
    if len(parts)>1:
        r=[]
        for p in parts: r+=wrapc('//'+p,level,prefix)
        return r
    body=text[2:].strip()
    words=body.split(' ')
    ind='\t'*level; lines=[];cur=''
    for w in words:
        if cur and vis(ind+prefix+cur+' '+w)>W:
            lines.append(ind+prefix+cur);cur=w
        else: cur=(cur+' '+w) if cur else w
    lines.append(ind+prefix+cur)
    return lines
class St:
    def __init__(s):
        s.stack=[]  # 'B' or 'D'
        s.kinds=[]  # parallel: 'B', 'struct', 'enum' or 'init'
        s.mem=[]    # tokens of the member being read inside a data brace
        s.paren=0
        s.inbc=False
        s.stmt=[]   # tokens since boundary
        s.ppcont=False
def update_state(st,toks):
    for kd,tx in toks:
        if kd=='ws' or kd in('lc','bc'): continue
        if kd=='bcopen': st.inbc=True;continue
        if kd=='p':
            if tx in '([': st.paren+=1
            elif tx in ')]': st.paren-=1
            elif tx=='{':
                head=st.mem if st.stack and st.stack[-1]=='D' else st.stmt
                ty=classify(st,tx)
                st.stack.append(ty)
                if ty=='B': kind='B'
                elif any(k=='word' and x=='enum' for k,x in head): kind='enum'
                elif any(k=='word' and x in('struct','class','union') for k,x in head) and not eq0(head): kind='struct'
                else: kind='init'
                st.kinds.append(kind); st.mem=[]
                if st.paren==0 and st.stack[-1]=='B': st.stmt=[]
                continue
            elif tx=='}':
                if st.stack: st.stack.pop(); st.kinds.pop()
                st.mem=[]
                if st.paren==0 and (not st.stack or st.stack[-1]=='B'): st.stmt=[]
                continue
            elif tx==';' and st.paren==0 and (not st.stack or st.stack[-1]=='B'):
                st.stmt=[];continue
            elif tx==';' and st.paren==0:
                st.mem=[];st.stmt.append((kd,tx));continue
            elif tx==':' and st.paren==0 and st.stmt and st.stmt[0][1] in('case','default','public','private','protected') and (not st.stack or st.stack[-1]=='B'):
                st.stmt=[];continue
        st.stmt.append((kd,tx))
        if st.stack and st.stack[-1]=='D': st.mem.append((kd,tx))
def eq0(s):
    d=0
    for k,x in s:
        if k=='p':
            if x in '([': d+=1
            elif x in ')]': d-=1
            elif x=='=' and d==0: return True
    return False
def classify(st,tx,prev=None):
    if st.paren>0: return 'D'
    if st.stack and st.stack[-1]=='D': return 'D'
    s=st.stmt
    if eq0(s): return 'D'
    if any(k=='word' and x in('struct','enum','union','class') for k,x in s): return 'D'
    if s and s[-1][1] in ('(',',','return','['): return 'D'
    return 'B'
FNDEF=re.compile(r'^(?!(?:if|for|while|switch|else|do|struct|class|enum|union|namespace|extern|return)\b)((?:[\w:<>*&~]+\s+)+[*&]?)((?:\w+::)*~?\w+\([^;{}]*\))\s*(const)?\s*\{$')
def fndef_split(L,t):
    """a function definition `type name(args){` at file level becomes the house form: type, name(args), brace on lines of their own"""
    if L!=0: return [(L,t)]
    m=FNDEF.match(t)
    if not m: return [(L,t)]
    return [(0,m.group(1).strip()),(0,m.group(2)+(' const' if m.group(3) else '')),(0,'{')]
def process_line(st,line):
    """returns list of new lines, or None to keep"""
    # st is state BEFORE this line.
    raw=line.rstrip('\n')
    toks=tokenize(raw)
    ind=len(raw)-len(raw.lstrip('\t'))
    code,cm=split_comment(toks)
    codes=''.join(x for _,x in code).strip()
    simple_ok = st.paren==0 and not st.inbc and (not st.stack or st.stack[-1]=='B') and not any(k in('bc','bcopen') for k,_ in toks)
    w=vis(raw)
    if w<=TRIG and not has_multi(code):
        return None
    if not simple_ok:
        return None
    if st.stmt and not hdr_pending(st) and not rtype_pending(st): return None
    r=layout(st,code,cm,ind,raw)
    if r is None or len(r)<2: return None
    return r
def rtype_pending(st):
    s=st.stmt
    return bool(s) and st.paren==0 and all(k=='word' or x in '*&:' for k,x in s) and not any(x in CTRL|{'return','else','case'} for k,x in s)
def hdr_pending(st):
    s=st.stmt
    return bool(s) and st.paren==0 and s[0][1] in CTRL|{'else'} and s[-1][1] in (')','else')
def has_multi(code):
    # block with >=2 statements on one line, or 2+ depth0 statements
    depth=0;semi=0;cnt=0
    for kd,tx in code:
        if kd=='p':
            if tx in '([': depth+=1
            elif tx in ')]': depth-=1
            elif tx==';' and depth==0: semi+=1
    return semi>=2
def layout(st0,code,cm,ind,raw):
    import copy
    st=copy.deepcopy(st0)
    toks=[t for t in code]
    # strip surrounding ws
    out=[]; cur=[]; level=[ind]
    pending=[0]
    L=ind
    def txt(ts): return ''.join(x for _,x in ts).strip()
    def flush():
        nonlocal cur
        s=txt(cur)
        if s:
            if s.startswith(('case ','default')) and out and out[-1][0]==L and out[-1][1].startswith(('case ','default')) and out[-1][1].endswith(':') and fits(L,out[-1][1]+' '+s):
                out[-1]=(L,out[-1][1]+' '+s)	# labels in a row stay on one line
            else: out.append((L,s))
        cur=[]
    i=0;n=len(toks)
    def sig(k):
        while k<n and toks[k][0]=='ws': k+=1
        return k
    def balanced_parens(k):
        # toks[k] is '(' ; return index after matching ')'
        d=0
        while k<n:
            if toks[k][0]=='p':
                if toks[k][1] in '([': d+=1
                elif toks[k][1] in ')]':
                    d-=1
                    if d==0: return k+1
            k+=1
        return -1
    def skip_data_brace(k):
        d=0
        while k<n:
            if toks[k][0]=='p':
                if toks[k][1]=='{': d+=1
                elif toks[k][1]=='}':
                    d-=1
                    if d==0: return k+1
            k+=1
        return -1
    pend=False
    while i<n:
        kd,tx=toks[i]
        if kd=='ws':
            cur.append((kd,tx)); i+=1; continue
        if kd=='word' and tx in CTRL:
            j=sig(i+1)
            if j<n and toks[j][1]=='(':
                e=balanced_parens(j)
                if e<0: return None
                cur.extend(toks[i:e]); i=e; pend=True; continue
        if kd=='word' and tx in('else','do'):
            cur.append(toks[i]); i+=1; pend=True; continue
        if kd=='word' and tx in('case','default') and not txt(cur):
            # label until ':' depth 0
            d=0;j=i
            while j<n:
                if toks[j][0]=='p':
                    if toks[j][1] in '([': d+=1
                    elif toks[j][1] in ')]': d-=1
                    elif toks[j][1]==':' and d==0 and not (j+1<n and toks[j+1][1]==':') and not toks[j-1][1]==':': break
                j+=1
            if j>=n: return None
            if level[-1]=='label' and out and out[-1][1].startswith(('case','default')):
                level.pop(); L-=1	# another label in a row: the same indentation
            cur.extend(toks[i:j+1]); i=j+1
            k=sig(i)
            if k<n and toks[k][1]=='{':
                cur.extend(toks[i:k+1]); i=k+1
                flush(); L+=1; level.append('case')
            else:
                flush(); L+=1; level.append('label')
            continue
        if kd=='p' and tx=='{':
            ty=classify(st,tx) if not cur_is_data(cur) else 'D'
            if ty=='D' or (cur_data_stmt(cur)):
                e=skip_data_brace(i)
                if e<0: return None
                if type_body(cur) and not eq0([(k,x) for k,x in cur if k!='ws']):
                    t=e
                    while t<n and toks[t][1]!=';': t+=1
                    if vis('\t'*L+txt(cur+toks[i:t]))>TRIG:
                        # a long struct/enum on one line: header, one member per line, closing brace with its declarators
                        isenum=any(k=='word' and x=='enum' for k,x in cur)
                        cur.append(toks[i]); flush()
                        for m_ in split_members(toks[i+1:e-1],isenum): out.append((L+1,m_))
                        cur=[toks[e-1]]; i=e; continue
                cur.extend(toks[i:e]); i=e; continue
            # block
            cur.append(toks[i]); i+=1
            k=sig(i)
            if k<n and toks[k][1]=='}':
                cur.extend(toks[i:k+1]); i=k+1
                pend=False
                k2=sig(i)
                if k2<n and toks[k2][1] in('else',) : pass
                else: flush()
                continue
            flush(); L+=1; level.append('blk'); pend=False; continue
        if kd=='p' and tx=='}':
            flush()
            while level and level[-1] in('label',): level.pop(); L-=1
            closed_case=False
            if level and level[-1]=='case':
                level.pop(); L-=1; closed_case=True
            if closed_case: pass
            elif not level or level[-1]!='blk':
                if len(level)==1 and not txt(cur) and not out and i==first_sig(toks): pass
                else: return None
            else:
                level.pop(); L-=1
            cur.append(toks[i]); i+=1
            k=sig(i)
            if k<n and (toks[k][1] in('else',';') or toks[k][1]=='while' and True):
                continue
            flush(); continue
        if kd=='p' and tx==';':
            cur.append(toks[i]); i+=1
            pend=False
            k=sig(i)
            if k<n and toks[k][1]=='else': continue
            flush(); continue
        cur.append(toks[i]); i+=1
    flush()
    if level!=[ind]:
        # label levels left open: fine only if only labels
        if any(l=='blk' for l in level[1:]): return None
    o2=[]
    for L_,t_ in out: o2+=fndef_split(L_,t_)
    return o2
def split_rows(t):
    """`{ a, b }, { c, d }, ...` (a table line inside an initializer) -> one `{ ... },` per line; None when the line is not made of rows"""
    rows=[];cur=[];d=0;ok=True
    for kd,tx in tokenize(t):
        if kd=='p':
            if tx in '({[': d+=1
            elif tx in ')}]': d-=1
        cur.append(tx)
        if kd=='p' and tx==',' and d==0:
            rows.append(''.join(cur).strip());cur=[]
    rest=''.join(cur).strip()
    if rest: rows.append(rest)
    if len(rows)<2 or not all(r.startswith('{') for r in rows): return None
    return rows
def type_body(cur):
    return any(k=='word' and x in('struct','class','union','enum') for k,x in cur)
def split_members(ts,isenum):
    """the tokens inside a struct/enum brace -> one text per member (`a;` / `A = 1,`); an inline function body ends a member too"""
    res=[];cur=[];d=0;func=[]
    sep=',' if isenum else ';'
    lastsig=None
    for k,(kd,tx) in enumerate(ts):
        if kd=='p' and tx in '([{':
            if tx=='{': func.append(lastsig is not None and lastsig in(')','const','noexcept','override'))
            d+=1
        elif kd=='p' and tx in ')]}':
            d-=1
            if tx=='}':
                isf=func.pop() if func else False
                cur.append((kd,tx)); lastsig=tx
                if d==0 and isf and not isenum:
                    nxt=next((x for kk,x in ts[k+1:] if kk!='ws'),None)
                    if nxt not in(';',','):
                        res.append(''.join(x for _,x in cur).strip());cur=[]
                continue
        cur.append((kd,tx))
        if kd!='ws': lastsig=tx
        if kd=='p' and tx==sep and d==0:
            res.append(''.join(x for _,x in cur).strip());cur=[]
    rest=''.join(x for _,x in cur).strip()
    if rest: res.append(rest)
    return res
def first_sig(toks):
    for k,(kd,_) in enumerate(toks):
        if kd!='ws': return k
def cur_is_data(cur): return False
def cur_data_stmt(cur):
    s=[(k,x) for k,x in cur if k!='ws']
    if eq0(s): return True
    if any(k=='word' and x in('struct','enum','union','class') for k,x in s): return True
    if s and s[-1][1] in('(',',','return','['): return True
    return False


KEYW={'return','if','while','for','switch','else','case','sizeof','do','throw','new','delete'}
class Tk:  # flat annotated token list of one statement
    pass
def analyze(text):
    toks=[(k,x) for k,x in tokenize(text)]
    n=len(toks)
    stack=[]   # (type, startidx, id)
    gid=0
    info=[None]*n   # (depth, groupid)
    groups={}       # id -> [type,start,end]
    cands=[]        # dict(pos,res,depth,gid,strong,kind)
    last=None       # previous significant token index
    qcount={}       # gid -> pending '?' count
    for i,(k,x) in enumerate(toks):
        depth=len(stack); g=stack[-1][2] if stack else -1
        info[i]=(depth,g)
        if k=='ws': continue
        gt=stack[-1][0] if stack else 'top'
        if k=='str' and x.startswith('"') and i>=2 and toks[i-1][0]=='ws' and toks[i-2][0]=='str' and toks[i-2][1].startswith('"'):
            cands.append(dict(pos=i-1,res=i,depth=depth,gid=g,strong=gt in('call','top'),kind='adj'))
        if k=='p':
            if x in '([':
                pk,px=toks[last] if last is not None else ('p','')
                if pk=='word' and px in CTRL: t='ctl'
                elif pk=='word' and px not in KEYW: t='call'
                elif pk=='p' and px in ')]' : t='call'
                else: t='grp'
                if x=='[': t='idx'
                gid+=1; stack.append((t,i,gid)); groups[gid]=[t,i,None]
            elif x=='{':
                gid+=1; stack.append(('call',i,gid)); groups[gid]=['call',i,None]
            elif x in ')]}':
                if stack:
                    t,s0,g0=stack.pop(); groups[g0][2]=i
            elif x==',' and i+1<n and toks[i+1][0]=='ws':
                if gt in('call','top','grp'):
                    cands.append(dict(pos=i+1,res=i+2,depth=depth,gid=g,strong=gt in('call','top'),kind=','))
            elif x=='&' and i+1<n and toks[i+1][1]=='&' and toks[i-1][0]=='ws' and gt!='idx':
                cands.append(dict(pos=i-1,res=i,depth=depth,gid=g,strong=gt in('ctl','grp','top'),kind='op'))
            elif x=='|' and i+1<n and toks[i+1][1]=='|' and toks[i-1][0]=='ws' and gt!='idx':
                cands.append(dict(pos=i-1,res=i,depth=depth,gid=g,strong=gt in('ctl','grp','top'),kind='op'))
            elif x=='?' and toks[i-1][0]=='ws':
                qcount[g]=qcount.get(g,0)+1
            elif x==':' and qcount.get(g,0)>0 and toks[i-1][0]=='ws' and not(i+1<n and toks[i+1][1]==':') and not toks[i-1][1]==':':
                qcount[g]-=1
                cands.append(dict(pos=i-1,res=i,depth=depth,gid=g,strong=False,kind=':'))
            elif x in '+-|^' and toks[i-1][0]=='ws' and i+1<n and toks[i+1][0]=='ws' and gt in('top','grp','call','ctl') and not (x=='|' and toks[i+2:i+3] and toks[i+2][1]=='|') :
                cands.append(dict(pos=i-1,res=i,depth=depth,gid=g,strong=False,kind='arith'))
            elif x=='=' and toks[i-1][0]=='ws' and i+1<n and toks[i+1][0]=='ws' and gt=='top':
                cands.append(dict(pos=i+1,res=i+2,depth=depth,gid=g,strong=False,kind='='))
        last=i
    # a '(' immediately after an operator word etc fine
    return toks,info,groups,cands
def tj(toks,a,b): return ''.join(x for _,x in toks[a:b]).strip()
def fits(L,text,lim=None): return vis('\t'*L+text)<=(lim or W)
def rewrap(toks,groups,cands,lo,hi,L,floor,unb):
    if isinstance(floor,int): floor=frozenset()
    """lo..hi token range, text printed at indent L (first line), continuation at L+1. returns lines"""
    text=tj(toks,lo,hi)
    ind='\t'*L
    if fits(L,text): return [ind+text]
    cs=[c for c in cands if lo<c['pos'] and c['res']<hi and (c['gid'],c['strong']) not in floor and tj(toks,lo,c['pos']) and tj(toks,c['res'],hi)]
    strong=[c for c in cs if c['strong']]
    use=strong if strong else cs
    if not use:
        unb.append(ind+text); return [ind+text]
    d=min(c['depth'] for c in use)
    # a ternary chain breaks before its `:`, not inside its condition
    tern=[c for c in cs if c['kind']==':' and c['depth']<=d]
    if tern and all(c['kind']=='op' for c in use):
        use=tern; d=min(c['depth'] for c in use)
    at=[c for c in use if c['depth']==d]
    # one group: the widest
    best=None
    for c in at:
        g=c['gid']
        if g in groups and groups[g][2] is not None: w=groups[g][2]-groups[g][1]
        else: w=hi-lo
        if best is None or w>best[0]: best=(w,g)
    g=best[1]
    at=[c for c in at if c['gid']==g]
    floorN=floor|{(g,at[0]['strong'])}
    at.sort(key=lambda c:c['pos'])
    # build segments
    cuts=[]
    # segments: [lo,at0.pos],[at0.res,at1.pos],...,[atN.res,hi]
    segs=[]; p=lo
    for c in at:
        segs.append((p,c['pos'])); p=c['res']
    segs.append((p,hi))
    isops = at[0]['kind'] in('op','?',':','=')
    cl=L+1
    lines=[]
    if at[0]['kind'] in(',','adj'):
        kinds=[c['kind'] for c in at]
        m=0
        while m<len(kinds) and kinds[m]=='adj': m+=1
        # the format string (one literal, or several adjacent ones) ends at a comma: it goes first, then the rest on one line, else one argument per line
        isfmt = m<len(kinds) and toks[segs[m][1]-1][0]=='str' and toks[segs[m][1]-1][1].startswith('"') and False
        endtok=segs[m][1]-1 if m<len(kinds) else -1
        isfmt = m<len(kinds) and kinds[m]==',' and toks[endtok-0][0]=='ws' and False
        # segs[m] ends at the ws after the comma (pos), so the comma is the last token of the text
        lastsig=segs[m][1]-1
        while lastsig>0 and toks[lastsig][0]=='ws': lastsig-=1
        isfmt = m<len(kinds) and kinds[m]==',' and toks[lastsig][1]==',' and toks[lastsig-1][0]=='str' and toks[lastsig-1][1].startswith('"') and m+1<len(segs)-0 and len(segs)>m+2
        if isfmt:
            for k in range(m+1):
                lines+=rewrap_seg(toks,groups,cands,segs[k][0],segs[k][1],L if k==0 else cl,floorN,unb)
            rest=(segs[m+1][0],segs[-1][1])
            rt=tj(toks,*rest)
            if fits(cl,rt): lines.append('\t'*cl+rt)
            else:
                cur=''
                for k in range(m+1,len(segs)):
                    t=tj(toks,segs[k][0],segs[k][1])
                    if cur and fits(cl,cur+' '+t): cur+=' '+t; continue
                    if cur: lines.append('\t'*cl+cur); cur=''
                    if fits(cl,t): cur=t
                    else: lines+=rewrap(toks,groups,cands,segs[k][0],segs[k][1],cl,floorN,unb)
                if cur: lines.append('\t'*cl+cur)
            return lines
        return pack(toks,groups,cands,segs,at,L,floorN,unb,sep=',')
    return pack(toks,groups,cands,segs,at,L,floorN,unb,sep='op')
def rewrap_seg(toks,groups,cands,a,b,L,floor,unb,suffix=''):
    # wrap a segment a..b (the suffix, e.g. a comma, is glued to the last line)
    ls=rewrap(toks,groups,cands,a,b,L,floor,unb)
    ls[-1]+=suffix
    return ls
def pack(toks,groups,cands,segs,at,L,d,unb,sep):
    cl=L+1
    lines=[]
    # segment texts with their joiner: for ',': seg + ',' ; for op: op text prefixes the following segment
    items=[]
    for k,(a,b) in enumerate(segs):
        t=tj(toks,a,b)
        if sep==',':
            pass
        else:
            if k>0:
                # operator token(s) from at[k-1].res up to a
                t=tj(toks,at[k-1]['res'],a)+t if False else t
        items.append((a,b))
    # for operator breaks, the operator belongs to the start of the next segment: resume index = c['res'] is the operator itself,
    # so the segment already starts with the operator token
    cur=''; curL=L; first=True; out=[]
    def segtext(k):
        a,b=items[k]
        t=tj(toks,a,b)
        return t
    k=0
    curtxt=None
    parts=[]
    for k in range(len(items)):
        parts.append(segtext(k))
    line=parts[0]; lvl=L; res=[]
    spans=[items[0]]
    # greedy fill
    groups_lines=[[0]]
    for k in range(1,len(parts)):
        cand=' '.join(parts[j] for j in groups_lines[-1]+[k])
        lv=L if len(groups_lines)==1 else cl
        if vis('\t'*lv+cand)<=W: groups_lines[-1].append(k)
        else: groups_lines.append([k])
    for gi,gl in enumerate(groups_lines):
        lv=L if gi==0 else cl
        txt=' '.join(parts[j] for j in gl)
        if fits(lv,txt):
            res.append('\t'*lv+txt)
        elif len(gl)==1:
            a,b=items[gl[0]]
            sub=rewrap(toks,groups,cands,a,b,lv,d,unb)
            res+=sub
        else:
            for j in gl:
                a,b=items[j]
                sub=rewrap(toks,groups,cands,a,b,lv,d,unb)
                res+=sub
    return res
HDR=re.compile(r'^(else\s+)?(if|for|while)\s*\(|^else\b')
def wrapline(L,text):
    unb=[]
    res=[]
    while True:
        if fits(L,text): res.append('\t'*L+text); break
        # control header with an unbraced body: header, then body one tab deeper
        m=HDR.match(text)
        if m:
            toks,info,groups,cands=analyze(text)
            # find end of header
            sig=[i for i,(k,x) in enumerate(toks) if k!='ws']
            i=0
            if toks[0][1]=='else':
                i=1
                while toks[i][0]=='ws': i+=1
            if toks[i][1] in CTRL:
                j=i+1
                while toks[j][0]=='ws': j+=1
                g=[gg for gg,(t,s,e) in groups.items() if s==j][0]
                if groups[g][2] is None: res+=[ '\t'*L+text ]; unb.append(text); return res,False
                e=groups[g][2]+1
            else: e=i
            rest=text[len(''.join(x for _,x in toks[:e])):].strip()
            hdr=text[:len(''.join(x for _,x in toks[:e]))].strip()
            if rest and not rest.startswith('{') and rest!=';':
                hl=wrapline(L,hdr)[0]
                if len(hl)>1:
                    # push continuation one more tab so the body is distinct
                    pass
                res+=hl
                L+=1; text=rest; continue
        toks,info,groups,cands=analyze(text)
        res+=rewrap(toks,groups,cands,0,len(toks),L,-1,unb)
        break
    return res,not unb

def depth_after(line,d):
    for kd,tx in tokenize(line):
        if kd=='p':
            if tx in '([': d+=1
            elif tx in ')]': d-=1
    return d
def brace_after(line,b):
    for kd,tx in tokenize(line):
        if kd=='p':
            if tx=='{': b+=1
            elif tx=='}': b-=1
    return b
def open_with_body(cs):
    # a line like `if(x){ stmt;` : a block opened with its first statement on the same line
    k=cs.find('{')
    pre=cs[:k]
    return k>=0 and bool(cs[k+1:].strip()) and not cs.rstrip().endswith(';}') and not re.search(r'(?<![=!<>+\-*/%&|^])=(?!=)',pre) and not re.search(r'\b(struct|enum|union|class)\b',pre)
def find_group(lines,i,st):
    """lines[i] starts a statement; return end index (inclusive) of its physical-line group, or i"""
    if st.stmt or st.paren or st.inbc or (st.stack and st.stack[-1]=='D'): return i
    j=i; d=0; b=0
    while j<len(lines):
        raw=lines[j]
        if raw.lstrip().startswith('#') or ('/*' in raw and '*/' not in raw): return i
        code,cm=split_comment(tokenize(raw))
        if not code and cm is not None:
            if j==i: return i
        else:
            d=depth_after(''.join(x for _,x in code),d)
            b=brace_after(''.join(x for _,x in code),b)
        if j+1>=len(lines): break
        nxt=lines[j+1].strip()
        cs_=''.join(x for _,x in code).rstrip()
        if d>0 or (b>0 and (j>i or open_with_body(cs_))) or nxt.startswith('&&') or nxt.startswith('||') or (code and (cs_.endswith(('&&','||','?',',')) or (cs_.endswith('=') and not cs_.endswith(('==','!=','<=','>='))) or (cs_.endswith(':') and '?' in cs_))):
            j+=1
            continue
        break
    return j
RTYPE=re.compile(r'^(static |inline |const |unsigned |struct )*[A-Za-z_][\w:<>]*( ?[*&]+)?$|^[A-Za-z_][\w:<>]*( [A-Za-z_][\w:<>]*)* ?[*&]*$')
def push(res,new):
    # comment lines made from a trailing comment go above the return type line when the statement is a function name on its own line
    k=0
    while k<len(new) and new[k].lstrip().startswith('//'): k+=1
    if k and res and res[-1] and res[-1][0]!=' ' and res[-1][0]!='\t' and not res[-1].startswith(('//','#','}','{','/*')) and RTYPE.match(res[-1]) and new[0][0]!='\t':
        rt=res.pop(); res.extend(new[:k]+[rt]+new[k:])
    else: res.extend(new)
def main(path,out,rejoin_all=False,refill_only=False):
    lines=open(path).read().split('\n')
    st=St();res=[];ppc=False;unbreak=[];asm_depth=0
    i=0
    while i<len(lines):
        ln=lines[i]; raw=ln
        if ppc or raw.lstrip().startswith('#'):
            was_pp=ppc
            ppc=raw.rstrip().endswith('\\')
            if not was_pp and not ppc and vis(raw)>W and not refill_only:
                # a preprocessor line with a long trailing comment: the comment goes above it
                c_,m_=split_comment(tokenize(raw))
                if m_ is not None and c_:
                    ind_=len(raw)-len(raw.lstrip('\t'))
                    res+=wrapc(m_,ind_); res.append(''.join(x for _,x in c_).rstrip()); i+=1; continue
            res.append(raw);i+=1;continue
        if st.inbc:
            res.append(raw)
            if '*/' in raw: st.inbc=False
            i+=1;continue
        # inline assembly (a naked stub): lines are copied as they are (a newline ends an asm statement, `;` starts its comment)
        tk_=tokenize(raw)
        if asm_depth>0 or any(k=='word' and x in('__asm','__asm__','asm') for k,x in tk_):
            asm_depth=max(asm_depth,0)
            if asm_depth==0 and not raw.lstrip().startswith('#'): asm_depth=0
            for k,x in tk_:
                if k=='p' and x=='{': asm_depth+=1
                elif k=='p' and x=='}': asm_depth-=1
            if asm_depth<0: asm_depth=0
            res.append(raw); update_state(st,tk_); i+=1; continue
        j=find_group(lines,i,st) if raw.strip() else i
        if j>i:
            grp=lines[i:j+1]
            parts=[];cms=[]
            for g in grp:
                tk=tokenize(g)
                c_,m_=split_comment(tk)
                cs=''.join(x for k_,x in c_ if k_!='bc').strip()
                for k_,x in c_:
                    if k_=='bc': cms.append('// '+x[2:-2].strip())
                if cs: parts.append(cs)
                if m_ is not None: cms.append(m_)
            if refill_only:
                need = not cms and sum(1 for g in grp[1:] if g.rstrip().endswith(','))>=3 and not any('{' in g or '}' in g for g in grp)
            else:
                need = rejoin_all or bool(cms) or any(vis(g)>W for g in grp)
            ind=len(raw)-len(raw.lstrip('\t'))
            txt=parts[0]
            for p in parts[1:]:
                txt+=('' if txt.endswith('(') or p.startswith(')') else ' ')+p
            body=txt[:-1] if txt.endswith('{') else txt
            braces='{' in body or '}' in body
            if not need:
                for g in grp:
                    res.append(g); update_state(st,tokenize(g))
                i=j+1; continue
            outg=[]
            if braces:
                lay=process_line(st,'\t'*ind+txt) if True else None
                if lay is None:
                    for g in grp:
                        res.append(g); update_state(st,tokenize(g))
                    i=j+1; continue
                for m_ in cms: outg+=wrapc(m_,ind)
                for L,t in lay:
                    w,ok=wrapline(L,t)
                    if not ok: unbreak.append(w[0])
                    outg+=w
            else:
                for m_ in cms: outg+=wrapc(m_,ind)
                w,ok=wrapline(ind,txt)
                if not ok: unbreak.append(w[0])
                outg+=w
            push(res,outg)
            for g in grp: update_state(st,tokenize(g))
            i=j+1; continue
        toks=tokenize(raw)
        if refill_only:
            res.append(raw); update_state(st,toks); i+=1; continue
        code,cm=split_comment(toks)
        ind=len(raw)-len(raw.lstrip('\t'))
        lay=process_line(st,raw) if raw.strip() else None
        outl=[]
        skipn=0
        if cm is not None and code and (lay or vis(raw)>W):
            k=i+1; extra=[]
            while k<len(lines):
                nl=lines[k]
                if nl.strip().startswith('//') and len(nl)-len(nl.lstrip('\t'))>ind:
                    extra.append(nl.strip()[2:].strip()); k+=1
                else: break
            if extra:
                cm=cm.rstrip()+' '+' '.join(extra); skipn=len(extra)
        if lay:
            if cm is not None:
                outl+=wrapc(cm,ind)
            for L,t in lay:
                w,ok=wrapline(L,t)
                if not ok: unbreak.append(w[0])
                outl+=w
        else:
            if cm is not None and vis(raw)>W and code:
                outl+=wrapc(cm,ind)
                outl.append(''.join(x for _,x in code).rstrip())
            elif not code and cm is not None and vis(raw)>LIM and raw.lstrip().startswith('//'):
                outl+=wrapc(cm,ind)
            else:
                outl.append(raw)
            o2=[]
            for l in outl:
                if vis(l)>W and not l.lstrip().startswith('//'):
                    t=l.strip();L=len(l)-len(l.lstrip('\t'))
                    c2,cm2=split_comment(tokenize(t))
                    if cm2 is None and st.paren==0 and st.kinds and st.kinds[-1] in('struct','enum') and not st.inbc:
                        ms=split_members(tokenize(t),st.kinds[-1]=='enum')
                        if len(ms)>=2:
                            o2+=['\t'*L+m_ for m_ in ms]; continue
                    if cm2 is None and st.paren==0 and st.stack and st.stack[-1]=='D' and not st.inbc:
                        rows=split_rows(t)
                        if rows:
                            o2+=['\t'*L+r for r in rows]; continue
                        w,ok=wrapline(L,t)
                        if not ok: unbreak.append(w[0])
                        o2+=w;continue
                    if cm2 is None and st.paren==0 and (not st.stmt or hdr_pending(st)):
                        w,ok=wrapline(L,t)
                        if not ok: unbreak.append(w[0])
                        o2+=w;continue
                o2.append(l)
            outl=o2
        push(res,outl)
        update_state(st,toks)
        i+=1+skipn
    open(out,'w').write('\n'.join(res))
    for u in unbreak: print('UNBREAKABLE',vis(u),u[:100].strip())
def post_pass(path,out):
    lines=open(path).read().split('\n'); res=[]; ppc=False
    for raw in lines:
        if ppc:
            ppc=raw.rstrip().endswith('\\'); res.append(raw); continue
        ppc=raw.rstrip().endswith('\\')
        t=tokenize(raw)
        ind=len(raw)-len(raw.lstrip('\t'))
        if raw.lstrip().startswith('#define') and vis(raw)>W and not ppc and not any(k in('lc','bc','bcopen') for k,_ in t):
            cur=raw.rstrip(); first=True; parts=[]; line=''
            # break after a space token that follows `,` `;` `:` `&&` `||` `)` `{` or `}` outside strings; fill to W
            pieces=[];buf=''
            sig=[(k,x) for k,x in t]
            for idx,(k,x) in enumerate(sig):
                buf+=x
                nxt=''.join(y for _,y in sig[idx+1:idx+3])[:2]
                if k=='ws' and len(buf)>1 and (prev_end(buf) or nxt in('&&','||','?')): pieces.append(buf);buf=''
            if buf: pieces.append(buf)
            out_l=[];cl=''
            for p in pieces:
                if cl and vis(cl+p.rstrip()+' \\')>W: out_l.append(cl.rstrip()+' \\'); cl='\t'+p
                else: cl+=p
            out_l.append(cl.rstrip())
            res+=out_l; continue
        if vis(raw)>W and t and t[-1][0]=='bc' and not raw.lstrip().startswith('#') and any(k not in('ws','bc') for k,_ in t):
            body=t[-1][1][2:-2].strip()
            code=''.join(x for _,x in t[:-1]).rstrip()
            res+=wrapc('// '+body,ind); res.append(code); continue
        res.append(raw)
    open(out,'w').write('\n'.join(res))
def prev_end(buf):
    b=buf.rstrip()
    return b.endswith((',',';','{','}',':'))
if __name__=='__main__':
    if len(sys.argv)>3 and sys.argv[3]=='post': post_pass(sys.argv[1],sys.argv[2]); sys.exit(0)
    main(sys.argv[1],sys.argv[2],len(sys.argv)>3 and sys.argv[3]=='all',len(sys.argv)>3 and sys.argv[3]=='refill')
