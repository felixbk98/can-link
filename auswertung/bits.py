import sys,collections,time
f=sys.argv[1]; maxn=int(sys.argv[2]) if len(sys.argv)>2 else 60
last={}; cnt=collections.Counter(); ev=[]
for l in open(f):
    p=l.split()
    if len(p)<4 or '#' not in p[3]: continue
    i,d=p[3].split('#',1); t=float(p[0])
    try: b=bytes.fromhex(d)
    except: continue
    o=last.get(i)
    last[i]=b
    if o is None or o==b: continue
    n=max(len(o),len(b)); o2=o.ljust(n,b'\0'); b2=b.ljust(n,b'\0')
    for k in range(n):
        x=o2[k]^b2[k]
        if not x: continue
        for bit in range(8):
            if x>>bit&1:
                key=(i,k*8+bit); cnt[key]+=1
                ev.append((t,i,k*8+bit,(b2[k]>>bit)&1,o2[k],b2[k],k))
# rare bits
out=collections.defaultdict(list)
for t,i,bit,v,ob,nb,k in ev:
    if cnt[(i,bit)]<=maxn:
        out[(round(t,1),i,k)].append((bit,v,ob,nb))
for (t,i,k),L in sorted(out.items()):
    ob,nb=L[0][2],L[0][3]
    print(time.strftime('%H:%M:%S',time.localtime(t))+('%.1f'%(t%1))[1:],i,'B%d'%k,'%02X>%02X'%(ob,nb),'bits',','.join('%d=%d(n%d)'%(b,v,cnt[(i,b)]) for b,v,_,_ in L))
