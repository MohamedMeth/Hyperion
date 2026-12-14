from pathlib import Path
import sys,subprocess, statistics as st, re, json
root=Path(__file__).parent
def trial(label,index):
    out=(root/"results"/f"trial-{label}-{index}.log").read_text() if "--existing" in sys.argv else subprocess.check_output([root/'bin'/label/'Tests_Client.exe','--gtest_filter=Hyperion*','--gtest_color=no'],cwd=root,text=True)
    assert 'PASSED  ]' in out and 'replay n=' in out
    if '--existing' not in sys.argv: (root/'results'/f'trial-{label}-{index}.log').write_text(out)
    return [{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)} for line in out.splitlines() if line.startswith('replay ')]
labels=['bridge-Release-16','bridge-Release']
repeats={l:[] for l in labels}
for i in range(6):
    for l in labels[::1 if i%2==0 else -1]:
        repeats[l].append(trial(l,i))
report={}
for l,runs in repeats.items():
    groups=[]
    for n in (256,4096,8192):
        for motion in range(4):
            row=dict(n=n,motion=motion)
            def median(values):return round(st.median(values),3)
            for m,mode in enumerate(('stock','serial','adaptive','routed')):
                frames=[[x for x in r if x['n']==n and x['motion']==motion and x['mode']==m] for r in runs]
                assert all(len(f)==48 for f in frames)
                allframes=sum(frames,[])
                us=[x['ownerTicks']*1e6/x['hz'] for x in allframes]
                row[mode]=dict(medianCycles=median([x['ownerCycles'] for x in allframes]),medianUs=median(us),
                    p95Us=round(sorted(us)[273],3),sent=sum(x['sent'] for x in allframes),used=sum(x['used'] for x in allframes),
                    late=sum(x['late'] for x in allframes),bypass=sum(x['bypass'] for x in allframes),byRunCycles=[median([x['ownerCycles'] for x in f]) for f in frames])
            for b in ['stock','serial']:
                row[b+'DeltaPercent']=round(100*(row['routed']['medianCycles']/row[b]['medianCycles']-1),1)
                row[b+'RunsLower']=sum(a<c for a,c in zip(row['routed']['byRunCycles'],row[b]['byRunCycles']))
            groups.append(row)
            print(l,n,motion,*(row[v]['medianUs'] for v in ('stock','serial','adaptive','routed')),row['routed']['used'],row['stockDeltaPercent'],row['stockRunsLower'],row['serialDeltaPercent'])
    report[l]=groups
(root/'results'/'repeated.json').write_text(json.dumps(report,indent=2)+'\n')

