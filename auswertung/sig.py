import sys,collections,cantools
db=cantools.database.load_file(__file__.rsplit('/',1)[0]+'/vw_mqb.dbc' if '/' in __file__ else 'vw_mqb.dbc',strict=False)
ms={m.frame_id:m for m in db.messages}
st={}  # (msg,sig)->[n,min,max,set,first,last]
last={}
for l in open(sys.argv[1]):
    p=l.split()
    if len(p)<4 or '#' not in p[3]: continue
    i,d=p[3].split('#',1); fid=int(i,16)
    m=ms.get(fid)
    if not m or last.get(fid)==d: continue
    last[fid]=d
    try: v=m.decode(bytes.fromhex(d),decode_choices=False,allow_truncated=True)
    except Exception as e: continue
    for k,x in v.items():
        s=st.setdefault((m.name,k),[0,x,x,set(),x,x])
        s[0]+=1; s[1]=min(s[1],x); s[2]=max(s[2],x); s[5]=x
        if len(s[3])<50: s[3].add(x)
for (m,k),s in sorted(st.items()):
    if any(w in k.upper() for w in ('CRC','BZ','CHECKSUM','COUNTER')): continue
    nv=len(s[3]); u=db.get_message_by_name(m).get_signal_by_name(k).unit or ''
    print(f"{m}.{k}\t{'50+' if nv>=50 else nv} Werte\tmin {s[1]:g} max {s[2]:g}\terst {s[4]:g} zuletzt {s[5]:g} {u}")
