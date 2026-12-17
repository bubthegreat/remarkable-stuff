import sys,statistics as st
for p in sys.argv[1:]:
    rows=[l.strip().split(',') for l in open(p)]; rows=[(w,int(a),int(b)) for w,a,b,_ in rows]
    downs=[]; last=0
    for w,a,b in rows:
        if w=='sample':
            if a-last>1e9: downs.append(a)
            last=a
    res=[]
    for d in downs:
        f=[a for w,a,_ in rows if w=='frame' and a>d][:1]; s=[a for w,a,_ in rows if w=='settled' and a>d]
        s=[x for x in s if x<d+1.9e9]
        if f and s: res.append(((f[0]-d)/1e6,(s[0]-d)/1e6,(s[-1]-d)/1e6,len(s)))
    print(p.split('/')[-1], 'marks',len(res),'| to driver %.0f | first refresh finished %.0f | all finished %.0f ms | refreshes %.0f'%tuple(st.median(x) for x in zip(*res)))
