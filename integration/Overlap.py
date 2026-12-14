from pathlib import Path
import subprocess,json,re
root=Path(__file__).parent
results={}
for label in ['bridge-Release-16-observed','bridge-Release-observed']:
    out=subprocess.check_output([root/'bin'/label/'Tests_Client.exe','--gtest_filter=HyperionRestream.LargePopulationChangingKeysAndDrain','--gtest_repeat=6','--gtest_color=no'],cwd=root,text=True)
    (root/'results'/('overlap-'+label+'.log')).write_text(out)
    lines=out.splitlines()
    assert sum('PASSED  ]' in l for l in lines)==6
    pulses=[dict((k,int(v)) for k,v in re.findall(r'(\w+)=(\d+)',l)) for l in lines if l.startswith('direct Restream')]
    d={k:sum(r[k] for r in pulses) for k in ('pulses','sent','accepted','late','acceptedPulsesWithCallbacks')}
    d['distinctCoreOverlap']=sum('distinctCoreOverlap=1' in l for l in lines)
    d['controls']=sum('dispatch control' in l and 'pass=1' in l for l in lines)
    d['noDispatch']=d['pulses']-d['sent']
    assert d['sent']==d['accepted']+d['late'] and d['distinctCoreOverlap']<=d['accepted']
    results[label]=d
    print(label,d)
(root/'results'/'overlap.json').write_text(json.dumps(results,indent=2)+'\n')
