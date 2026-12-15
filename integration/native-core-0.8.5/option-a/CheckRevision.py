"""Read-only checkout probe. Only an isolated temporary index receives the changes."""
import hashlib, argparse, json, os, subprocess, tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
ap=argparse.ArgumentParser()
ap.add_argument("checkout",type=Path)
ap.add_argument("series",choices=["master","release-1.6"])
ap.add_argument("revision",nargs="?",default="HEAD")
args=ap.parse_args()
meta=json.loads((here/'revisions.json').read_text())[args.series]
env=os.environ.copy()
def git(*opts,check=True):
    return subprocess.run(["git","-C",str(args.checkout),*opts],env=env,check=check,capture_output=True)
def out(*opts):return git(*opts).stdout.decode().strip()
rev=out("rev-parse","--verify","--end-of-options",args.revision+"^{commit}")
patch=here/"patches"/(args.series+".diff")
with tempfile.TemporaryDirectory() as temp:
    env["GIT_INDEX_FILE"]=str(Path(temp)/"index")
    git("read-tree",rev)
    reverse=git("apply","--cached","--check","--reverse",str(patch),check=False)
    if reverse.returncode==0:
        print(args.series,rev,"already present in matching source contexts. Rebuild and retest.")
    else:
        result=git("apply","--cached","--check",str(patch),check=False)
        if result.returncode:
            print(result.stderr.decode(errors="replace"))
            raise SystemExit("Review required. Do not apply automatically.")
        print(args.series,rev,"clean contextual application. No compatibility guarantee.")
    if rev==meta['base']:
        # Compare each patch's postimage without writing to the checkout or its index.
        # Use a throwaway object store to keep the source repository unchanged.
        objects=Path(temp)/'objects'
        objects.mkdir()
        env["GIT_ALTERNATE_OBJECT_DIRECTORIES"]=out('rev-parse','--path-format=absolute','--git-path','objects')
        env["GIT_OBJECT_DIRECTORY"]=str(objects)
        git("apply","--cached",str(patch))
        for f,expected in meta['postimages'].items():
            actual=git("show",":"+f).stdout
            if hashlib.sha256(actual).hexdigest()!=expected:
                raise SystemExit('replay mismatch '+f)
        print("All six expected source files reproduced from the branch diff.")
