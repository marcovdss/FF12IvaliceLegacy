"""Write the menu backdrop zone table into the module's sources (host tool, not part of the DLL).

tools/backdrop_zones.json holds our own data: every location id's zone, and each zone's HD map, camera record, cut
boxes, dropped texture prefixes and build options. No game asset, text or name is in it: a zone's id is its map's id.

  python gen_backdrop_zones.py                       rewrite src/overlay/backdrop_zones.inc
  python gen_backdrop_zones.py --check               exit 1 if the file differs from what the json gives
  python gen_backdrop_zones.py --from-table T.json   rewrite the json from an authoring table, then the .inc
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
COOP = HERE.parent
SOURCE = HERE / 'backdrop_zones.json'
OUT = COOP / 'src' / 'overlay' / 'backdrop_zones.inc'
FORMAT = 1
NAME_MAX = 15
DROP_MAX = 16
DROP_NAME_MAX = 31
CAMERA_MAX = 16
LOCATION_MAX = 0xFFFF
ZONE_MAX = 255
VIEW_NAME = re.compile(r'^[A-Za-z0-9_.-]{1,15}$')
MAP = re.compile(r'^[a-z]{3}[0-9]{4}$')
FOLDER = re.compile(r'^[a-z]{3}[0-9]{2}/[a-z]{3}[0-9]{4}$')
DROP = re.compile(r'^[A-Za-z0-9_.-]{1,31}$')
# The authoring tool adds this record to every rbn1009 pack; the builder must write it too.
RBN1009_BAR = ['bar', 67.2, 1.6, 46.2, 61.0, 1.5, 44.6, 46.0, 0.1, 200.0]


def view_ok(v: list) -> bool:
    name, nums = v[0], v[1:]
    return (isinstance(name, str) and VIEW_NAME.match(name) is not None
            and len(nums) == 9 and all(isinstance(x, (int, float)) and math.isfinite(x) for x in nums)
            and 10.0 <= nums[6] <= 120.0 and 0.0 < nums[7] < nums[8] <= 1e5)


def check(data: dict) -> None:
    if data.get('format') != FORMAT:
        raise SystemExit(f'backdrop_zones.json: format {data.get("format")} is not {FORMAT}')
    zones = data['zones']
    if not 0 < len(zones) <= ZONE_MAX:
        raise SystemExit('zone count')
    keys = [z['key'] for z in zones]
    if len(set(keys)) != len(keys):
        raise SystemExit('a zone key twice')
    for z in zones:
        where = z['key']
        if z['key'] != z['map'] or not MAP.match(z['map']) or not FOLDER.match(z['folder']):
            raise SystemExit(f'{where}: the key is the map id; map or folder')
        if z['folder'].rsplit('/', 1)[1] != z['map']:
            raise SystemExit(f'{where}: the folder does not end in the map')
        if z['pack'] not in (1, 2) or not isinstance(z['max_tex'], int) or not 64 <= z['max_tex'] <= 4096:
            raise SystemExit(f'{where}: pack version or max_tex')
        if not isinstance(z['bgnpc'], bool):
            raise SystemExit(f'{where}: bgnpc')
        views = z['views']
        if not 0 < len(views) <= CAMERA_MAX - 1 or not all(view_ok(v) for v in views):
            raise SystemExit(f'{where}: views')
        names = [v[0] for v in views]
        if 'menu' not in names or len(set(names)) != len(names):
            raise SystemExit(f'{where}: one "menu" view, distinct names')
        for c in z['cuts']:
            if len(c) != 6 or not all(math.isfinite(x) for x in c):
                raise SystemExit(f'{where}: cut box')
        if len(z['drop_tex']) > DROP_MAX or not all(DROP.match(d) for d in z['drop_tex']):
            raise SystemExit(f'{where}: drop_tex')
        if not set(z['cull']) <= set(names) or len(set(z['cull'])) != len(z['cull']):
            raise SystemExit(f'{where}: cull names a view that is not written')
        ca = z.get('cull_aspect', 0)
        if not isinstance(ca, (int, float)) or not (ca == 0 or 1.0 <= ca <= 4.0) or (ca and not z['cull']):
            raise SystemExit(f'{where}: cull_aspect 0 or 1.0 .. 4.0, only with a cull')
        locs = z['locations']
        if not locs or not all(isinstance(x, int) and 0 <= x <= LOCATION_MAX for x in locs):
            raise SystemExit(f'{where}: locations')
    every = [x for z in zones for x in z['locations']]
    if len(set(every)) != len(every):
        raise SystemExit('a location id in two zones')


def from_table(path: Path) -> dict:
    """The authoring table (location id -> zone -> map + "menu" camera argument) as our json. The authoring tools key
    zones by descriptive names; here each zone is keyed by its map id."""
    t = json.loads(path.read_text(encoding='utf-8'))
    old = json.loads(SOURCE.read_text(encoding='utf-8')) if SOURCE.exists() else {'zones': []}
    keep_cull = {z['key']: (z['cull'], z.get('cull_aspect', 0)) for z in old['zones']}
    by_lab_key = {}
    zones = []
    for lab_key, z in t['zones'].items():
        key = z['map']
        by_lab_key[lab_key] = key
        name, _, args = z['camera_arg'].partition('=')
        nums = [float(x) for x in args.split(',')]
        if len(nums) == 7:
            nums += [0.1, 200.0]
        views = [[name] + nums]
        if z['map'] == 'rbn1009':
            views.insert(0, list(RBN1009_BAR))
        drops = []
        for rx in z['build'].get('drop_tex', []):
            m = re.fullmatch(r'\^([A-Za-z0-9_.-]+)', rx)
            if not m:
                raise SystemExit(f'{key}: drop_tex {rx!r} is not "^prefix"')
            drops.append(m.group(1))
        cull, aspect = keep_cull.get(key, ([], 0))
        zones.append({'key': key, 'map': z['map'], 'folder': z['map_path'], 'pack': z['build'].get('format', 2),
                      'max_tex': z['build']['max_tex'], 'bgnpc': bool(z['build']['bgnpc']), 'views': views,
                      'cuts': [list(map(float, c)) for c in z['cuts']], 'drop_tex': drops,
                      'cull': cull, 'cull_aspect': aspect, 'locations': sorted(int(x) for x in z['locations'])})
    for loc, lab_key in t['locations'].items():
        key = by_lab_key.get(lab_key)
        if not any(z['key'] == key and int(loc) in z['locations'] for z in zones):
            raise SystemExit(f'location {loc}: zone {lab_key} does not list it')
    out = {'about': 'Menu backdrop zones: location id -> zone -> HD map, camera records, cut boxes, dropped texture '
                    'prefixes and build options. Our own numbers; no game asset.',
           'format': FORMAT, 'zones': zones}
    check(out)
    return out


def num(x: float) -> str:
    r = repr(float(x))
    return r if ('.' in r or 'e' in r or 'inf' in r or 'nan' in r) else r + '.0'


def render(data: dict, digest: str) -> str:
    check(data)
    zones = data['zones']
    lines = ['// GENERATED by tools/gen_backdrop_zones.py from tools/backdrop_zones.json; do not edit.',
             f'// zones-sha256: {digest}', '']
    for k, z in enumerate(zones):
        views = ', '.join('{"%s", {%s, %s, %s}, {%s, %s, %s}, %s, %s, %s}' % (v[0], *map(num, v[1:]))
                          for v in z['views'])
        lines.append(f'constexpr view Z{k}_VIEWS[] = {{{views}}};')
        if z['cuts']:
            cuts = ', '.join('{%s}' % ', '.join(map(num, c)) for c in z['cuts'])
            lines.append(f'constexpr box Z{k}_CUTS[] = {{{cuts}}};')
        if z['drop_tex']:
            lines.append(f'constexpr const char* Z{k}_DROP[] = {{{", ".join(json.dumps(d) for d in z["drop_tex"])}}};')
        if z['cull']:
            lines.append(f'constexpr const char* Z{k}_CULL[] = {{{", ".join(json.dumps(c) for c in z["cull"])}}};')
    lines += ['', 'struct zone_row {', '    const char* key;', '    spec row;', '};', 'constexpr zone_row ZONES[] = {']
    for k, z in enumerate(zones):
        cuts = (f'Z{k}_CUTS', len(z['cuts'])) if z['cuts'] else ('nullptr', 0)
        cull = (f'Z{k}_CULL', len(z['cull'])) if z['cull'] else ('nullptr', 0)
        drop = (f'Z{k}_DROP', len(z['drop_tex'])) if z['drop_tex'] else ('nullptr', 0)
        lines.append(f'    {{"{z["key"]}", {{"{z["map"]}", "{z["folder"]}", {z["max_tex"]}, {int(z["bgnpc"])}, '
                     f'{cuts[0]}, {cuts[1]}, Z{k}_VIEWS, {len(z["views"])}, {cull[0]}, {cull[1]}, {z["pack"]}, '
                     f'{drop[0]}, {drop[1]}, {num(z.get("cull_aspect", 0))}}}}},')
    lines += ['};', f'constexpr uint32_t ZONE_COUNT = {len(zones)};',
              'static_assert(sizeof(ZONES) / sizeof(ZONES[0]) == ZONE_COUNT, "zone rows");', '']
    locs = sorted((x, k) for k, z in enumerate(zones) for x in z['locations'])
    lines += ['struct location_row {', '    uint16_t location;', '    uint8_t zone;', '};',
              '// Sorted by location id.', 'constexpr location_row LOCATIONS[] = {']
    for at in range(0, len(locs), 8):
        lines.append('    ' + ' '.join(f'{{{x}, {k}}},' for x, k in locs[at:at + 8]))
    lines += ['};', f'constexpr uint32_t LOCATION_COUNT = {len(locs)};',
              'static_assert(sizeof(LOCATIONS) / sizeof(LOCATIONS[0]) == LOCATION_COUNT, "location rows");', '']
    return '\n'.join(lines)


def source_digest() -> str:
    return hashlib.sha256(SOURCE.read_bytes().replace(b'\r\n', b'\n')).hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--from-table', type=Path)
    a = ap.parse_args()
    if a.from_table:
        data = from_table(a.from_table)
        SOURCE.write_text(json.dumps(data, indent=1) + '\n', encoding='utf-8', newline='\n')
        print(f'wrote {SOURCE}')
    data = json.loads(SOURCE.read_text(encoding='utf-8'))
    text = render(data, source_digest())
    if a.check:
        current = OUT.read_text(encoding='utf-8') if OUT.exists() else ''
        if current != text:
            print(f'{OUT} was not generated from the current {SOURCE.name} (run gen_backdrop_zones.py)',
                  file=sys.stderr)
            return 1
        print(f'{OUT.name} is current')
        return 0
    OUT.write_text(text, encoding='utf-8', newline='\n')
    print(f'wrote {OUT}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
