from pathlib import Path
import statistics as st, re, json
def fields(line):
    return {k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
def median(a):
    return round(st.median(a),2)
def p95(a):
    return round(sorted(a)[(95*len(a)+99)//100-1],2)
root=Path(__file__).parent/'results'
out={}
for f in sorted(root.glob('bridge-Release*.log')):
    if '-build' in f.name: continue
    lines=f.read_text(encoding='utf-8-sig').splitlines()
    if not any('PASSED  ]' in l for l in lines):continue
    counts=fields(next(l for l in lines if l.startswith('direct Restream')))
    counts['physicalOverlap']=sum('distinctCoreOverlap=1' in l for l in lines) if 'observed' in f.name else None
    ipc=fields(next(l for l in lines if l.startswith('ipc pid=')))
    data=dict(direct=counts,ipc=ipc)
    trials=[fields(l) for l in lines if l.startswith("replay ")]
    rows=[]
    if trials:
        for n in (256,4096,8192):
            for mov in range(4):
                row=dict(n=n,motion=mov)
                for m,name in enumerate(('stock','serial','adaptive','routed')):
                    a=[t for t in trials if t['n']==n and t['motion']==mov and t['mode']==m]
                    assert len(a)==48
                    us=[t['ownerTicks']*1e6/t['hz'] for t in a]
                    row[name]=dict(medianCycles=median([t['ownerCycles'] for t in a]),medianUs=median(us),p95Us=p95(us),
                                   sent=sum(t['sent'] for t in a),used=sum(t['used'] for t in a),late=sum(t['late'] for t in a))
                for base in ('stock','serial'):
                    row['deltaVs'+base.title()]=round(100*(row['routed']['medianCycles']/row[base]['medianCycles']-1),1)
                rows.append(row)
        data['decisions']=rows
    out[f.stem]=data
    print(f.stem,counts)
    for r in rows:print(r['n'],r['motion'],*[r[k]['medianUs'] for k in ('stock','serial','adaptive','routed')],r['adaptive']['used'],r['deltaVsStock'],r['deltaVsSerial'])
(root/'evidence.json').write_text(json.dumps(out,indent=2)+'\n')
