from pathlib import Path
import hashlib,json,tarfile
root=Path(__file__).parent
def sha(f):return hashlib.sha256(f.read_bytes()).hexdigest()
report={'originalSnapshotFilesChecked':0,'differences':[],'objects':{},'warnings':{}}
with tarfile.open(root/'build'/'source.tar','r') as archive:
    for member in archive:
        if not member.isfile():continue
        p=root/'upstream'/member.name
        if not p.is_file() or archive.extractfile(member).read()!=p.read_bytes():
            report['differences'].append(member.name)
        report['originalSnapshotFilesChecked']+=1
for name in ('64cb8b3a','dbd06997'):
    base=root/'build'/('final-export-'+name)
    for fn in ('CClientManager.obj','CClientStreamer.obj'):
        report['objects'][name+'/'+fn]=sha(base/fn)
    log=(root/'results'/('compile-'+name+'.log')).read_text(encoding='utf-8',errors='ignore')
    assert 'error C' not in log
    report['warnings'][name]=log.count('warning C')
report['frozen']=sha(root/'frozen/CStreamOrder.h')
assert report['frozen']=='0b69d1d014bc38af81245dd2063692c3c37251ed914ba70825557a6a9db423cb'
(root/'results'/'source-check.json').write_text(json.dumps(report,indent=2)+'\n')
print(report)
assert not report['differences']
