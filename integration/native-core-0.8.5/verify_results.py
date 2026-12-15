"""Recompute published medians and comparisons. Python 3, standard library only."""
import json
from pathlib import Path
from statistics import median
from math import isclose

base = Path(__file__).resolve().parent
def load(name):
    return json.loads((base / name).read_text(encoding="utf-8"))

def check(condition, message):
    if not condition:
        raise ValueError(message)

def change(old, new):
    return (new / old - 1) * 100

results = load("results.json")
laps = load("world-laps.json")
world = results["world"]
check([x["lap"] for x in laps] == list(range(1, 22)), "lap coverage")
for start in (0, 7, 14):
    block = {x["method"]: x for x in laps[start:start + 7]}
    check(block.keys() == world.keys(), "round coverage")
    d = {k:change(block["control"][k],block["combined"][k]) for k in ("fps","cpu")}
    print(f"Round {1 + start//7}   FPS {d['fps']:+.2f}%   main CPU {d['cpu']:+.2f}%")
for name, values in world.items():
    group = [row for row in laps if row["method"] == name]
    for key in group[0].keys() - {"method","lap"}:
        fn = sum if key in {"zoneSent","zoneUsed","zoneLate","long8","long16"} else median
        check(isclose(fn(x[key] for x in group), values[key], abs_tol=0.000002), f"{name} {key}")
for key in ("fps","low","cpu","process","p95","p99","displayed","zoneMs"):
    print(f"{key:12} {change(world['control'][key],world['combined'][key]):+.2f}%")
for scene, reference, candidate in [
    ("streaming","list","two"), ("streaming","previous","two"),
    ("static","pipeline","combined"), ("actors","pipeline","model+worker"),
    ("scaling","two","four"), ("dense","two","four"),
    ("world","index","indexedWorker")]:
    data = results[scene]
    print(scene,reference,candidate,*(f"{k} {change(data[reference][k],data[candidate][k]):+.2f}%" for k in ("fps","cpu","p99","object")))
trace = load("overlap.json")
check(0 < trace["overlap"] <= trace["covered"] <= trace["total"], "job coverage")
check(0 < trace["overlapTicks"] <= trace["workerTicks"], "timing")
print(f"Overlap {trace['overlap']}/{trace['covered']} jobs, {trace['overlapTicks']*1000/trace['ticksPerSecond']:.4f} ms")
