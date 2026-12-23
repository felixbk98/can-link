# kompakte Zeitleiste: z2.py bits.txt maxn von bis  (Rausch-IDs ausgeblendet)
import sys,re,collections
NO=set('391 328 6B0 6B7 6B8 6B2 640 647 65E 3EB 395 176 486 485 663 464 5F4 650 5E9 3BE 3DC 65A 116 107 147 32F 3EA 108 3DA 30F 642 0FD 101 040 6B6 3D4 394 66E'.split())
f,maxn,a,b=sys.argv[1],int(sys.argv[2]),sys.argv[3],sys.argv[4]
extra=set(sys.argv[5:])
out=collections.OrderedDict()
for l in open(f):
    p=l.split()
    if not (a<=p[0]<b) or len(p[1])!=3 or p[1] in NO|extra: continue
    keep=[m.group(1)+'='+m.group(2) for m in re.finditer(r'(\d+)=(\d)\(n(\d+)\)',p[5]) if int(m.group(3))<=maxn]
    if keep: out.setdefault((p[0][:8],p[1]),[]).append(p[2]+':'+p[3])
cur=None
for (t,i),v in out.items():
    print(t,i,' '.join(v))
