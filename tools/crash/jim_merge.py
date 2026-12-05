# jim_merge.py - add the animation slots one jim.json lacks from another one of the
# SAME Jim (same vertices and rest pose), e.g. the shirt Jim of Level 3 plus the
# moves only the boss fights have:
#   python jim_merge.py jim_L07.json jim_L16.json jim_shirt.json
import json, sys

base, extra = json.load(open(sys.argv[1])), json.load(open(sys.argv[2]))
if base['nv'] != extra['nv'] or base['rest'] != extra['rest']:
    sys.exit("these are two different Jims (vertex count or rest pose differ) - not merged")
added = []
for s, ri in sorted(extra['slots'].items(), key=lambda kv: int(kv[0])):
    if s in base['slots']: continue
    base['records'].append(extra['records'][ri])
    base['slots'][s] = len(base['records']) - 1
    added.append(int(s))
base['nslots'] = max(base['nslots'], extra['nslots'])
json.dump(base, open(sys.argv[3], 'w'))
print(f"{sys.argv[3]}: {base['nv']} vertices, {len(base['slots'])} slots in use "
      f"(added from {sys.argv[2]}: {added or 'none'}), {len(base['records'])} animations")
