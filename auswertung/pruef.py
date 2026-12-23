import sys,time
rows=[l.strip().split(';') for l in open(sys.argv[1]) if l.strip() and not l.startswith('#')]
R=[(r[0],r[1],int(r[2]),int(r[3]),float(r[6])) for r in rows]
ch={r[0]:[] for r in R}; last={}
for f in sys.argv[2:]:
  for l in open(f):
    p=l.split(); i,d=p[3].split('#')
    for n,k,s,ln,fa in R:
        if k!=i: continue
        v=(int.from_bytes(bytes.fromhex(d).ljust(8,b'\0'),'little')>>s)&((1<<ln)-1)
        if last.get(n)!=v:
            last[n]=v; ch[n].append(time.strftime('%H:%M:%S',time.localtime(float(p[0])))+'='+str(round(v*fa,1)))
for n,L in ch.items(): print(n,len(L),' '.join(L[:7]),'…' if len(L)>7 else '')
