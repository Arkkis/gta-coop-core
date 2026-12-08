"""tokcmp.py <before> <after> -- exit 0 when two C++ files hold the same tokens (whitespace and comments ignored; a comment's words are
compared separately and must be the same in the same order). Used beside core/tools/asi-objcmp.sh for code the build does not compile
(inactive #if branches)."""
import sys,re
sys.path.insert(0,__file__.rsplit('/',1)[0])
from fmt import tokenize
def toks(path):
    code=[];words=[]
    for line in open(path,errors='replace').read().split('\n'):
        for k,x in tokenize(line):
            if k=='ws': continue
            if k in('lc','bc','bcopen'): words+=re.sub(r'(^|\s)//+|/\*|\*/',' ',x).split()
            else: code.append(x)
    return code,words
a,b=toks(sys.argv[1]),toks(sys.argv[2])
bad=0
if a[0]!=b[0]:
    bad=1
    for i,(x,y) in enumerate(zip(a[0],b[0])):
        if x!=y: print('CODE differs at token',i,repr(x[:60]),repr(y[:60])); break
    else: print('CODE length differs',len(a[0]),len(b[0]))
if a[1]!=b[1]:
    bad=1
    for i,(x,y) in enumerate(zip(a[1],b[1])):
        if x!=y: print('COMMENT words differ at',i,x,y,' ... ',' '.join(a[1][max(0,i-5):i+3])); break
    else: print('COMMENT length differs',len(a[1]),len(b[1]))
sys.exit(bad)
