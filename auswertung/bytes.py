# bytes.py log maxn von bis [ids...] : Bytewechsel (Bytes mit <=maxn Wechseln im ganzen Mitschnitt)
import sys,collections,time,pickle,os
f=sys.argv[1]; maxn=int(sys.argv[2]); a,b=sys.argv[3],sys.argv[4]; only=set(sys.argv[5:])
pk=f+'.by.pkl'
if os.path.exists(pk): ch=pickle.load(open(pk,'rb'))
else:
    last={}; ch=collections.defaultdict(list)
    for l in open(f):
        p=l.split()
        if len(p)<4 or '#' not in p[3]: continue
        i,d=p[3].split('#',1); t=float(p[0])
        try: bb=bytes.fromhex(d)
        except: continue
        o=last.get(i); last[i]=bb
        if o is None: continue
        for k in range(min(len(o),len(bb))):
            if o[k]!=bb[k]: ch[(i,k)].append((t,o[k],bb[k]))
    ch=dict(ch); pickle.dump(ch,open(pk,'wb'))
nm=dict(l.strip().rstrip(':').split() for l in open('namen.txt'))
rows=[]
for (i,k),L in ch.items():
    if len(L)>maxn or (only and i not in only): continue
    for t,o,n in L:
        s=time.strftime('%H:%M:%S',time.localtime(t))
        if a<=s<b: rows.append((t,s,i,k,o,n,len(L)))
rows.sort()
for t,s,i,k,o,n,c in rows: print(s,i,nm.get(i.lstrip('0'),''),'B%d'%k,'%02X>%02X'%(o,n),'n%d'%c)
