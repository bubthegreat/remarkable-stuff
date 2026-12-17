import sys,statistics as st
for p in sys.argv[1:]:
    rows=sorted([(w,int(a),int(b),int(c)) for w,a,b,c in (l.strip().split(',') for l in open(p))],key=lambda r:r[1])
    downs=[];last=0
    for w,a,b,c in rows:
        if w=='sample':
            if a-last>1e9: downs.append(a)
            last=a
    out=[];skipped=0
    for d in downs:
        line=[a for w,a,*_ in rows if w=='sample' and d<a<d+1e8]
        fr=[a for w,a,*_ in rows if w=='frame' and a>d]
        fl=[(a,c) for w,a,b,c in rows if w=='flip' and d-3e7<a<d+1.95e9]
        before=max([c for a,c in fl if a<=d] or [0]); busy=[a for a,c in fl if a>d and c>=10]
        if before>=10 or not busy or not line or not fr: skipped+=1; continue
        t=line[0]; out.append(((fr[0]-t)/1e6,(busy[0]-t)/1e6,(busy[-1]-t)/1e6))
    if not out: print(p,'nothing usable',skipped); continue
    c=list(zip(*out)); print(f"{p.split('/')[-1]:18} {len(out)} marks ({skipped} skipped) | to driver {st.median(c[0]):4.0f} | ink voltage starts {st.median(c[1]):4.0f} (worst {max(c[1]):4.0f}) | ends {st.median(c[2]):5.0f} ms")
