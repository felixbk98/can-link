import sys,collections,cantools
db=cantools.database.load_file(__file__.rsplit('/',1)[0]+'/vw_mqb.dbc' if '/' in __file__ else 'vw_mqb.dbc',strict=False)
names={m.frame_id:m.name for m in db.messages}
cnt=collections.Counter(); vals=collections.defaultdict(set); first={}
for l in open(sys.argv[1]):
    p=l.split()
    if len(p)<4 or '#' not in p[3]: continue
    i,d=p[3].split('#',1); cnt[i]+=1
    if len(vals[i])<1000: vals[i].add(d)
ext=[i for i in cnt if len(i)>3]; std=[i for i in cnt if len(i)<=3]
print('Kennungen',len(cnt),'std',len(std),'ext',len(ext))
known=[i for i in cnt if (int(i,16)|(0x80000000 if len(i)>3 else 0)) in names or int(i,16) in names]
print('in DBC',len(known))
for i in sorted(cnt,key=lambda x:(len(x),x)):
    n=names.get(int(i,16),'')
    print(i,cnt[i],len(vals[i]),n)
