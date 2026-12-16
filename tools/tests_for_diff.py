#!/usr/bin/env python3
"""Which tests a change needs (docs/test-map.md; the director, 2026-12-10: section runs per change, the full run on merge day).

  python tools/tests_for_diff.py                 # this branch against origin/integration/game (their merge base)
  python tools/tests_for_diff.py A..B            # a range
  python tools/tests_for_diff.py --files a b c   # a list of paths

Prints the native and web tests to run and, for mm_slice, the MM_SLICE_SECTIONS value: the sections that name a touched room
(read from tests/test_slice.cpp's SECTION_BLOCK lines, so the numbers follow the file) plus the always-with sections a kind of
change needs. "FULL" means the whole slice: the sim, the hands or the engine pin changed. A section run loads the last full
run's checkpoints (build/slice-checkpoints); a change upstream of a section is run from the earliest section it touches.
"""
import fnmatch
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# a room id -> the words a section label may use for it (besides its id, which puzzle labels carry: "reading-room.passage")
ALIAS = {'keepers-quarters': ["Keepers' Study", 'Quarters'], 'flett-shelves': ["Flett's shelves", "Flett's Shelves"],
         'own-timeline-wing': ['wing', "your timeline"], 'returns': ['the Returns'], 'keepers-bedroom': ['bedroom', 'Bedroom'],
         'chronicle-stacks': ['Chronicle Stacks'], 'long-stair': ['Long Stair'], 'map-gallery': ['Map Gallery']}
# which act's room ids live in which recipe / data file (tools/rooms_actN.py, project/data/rooms/actN.json)
ACTS = {'act1': ['vestibule', 'reading-room', 'bindery', 'long-stair', 'map-gallery', 'chandlery', 'scriptorium', 'chronicle-stacks'],
        'act2': ['orrery', 'still-room', 'cipher-cabinet', 'dream-gallery', 'memory-theatre'],
        'act3': ['counting-house', 'hearth-hall', 'lens-room', 'automaton-workshop', 'chapel-of-rites'],
        'act3b': ['music-room', 'little-theatre', 'catalogue-hall', 'keepers-quarters'],
        'act4': ['cellar-archive', 'tablet-vault', 'ash-stack', 'lead-stack', 'loop-stack'],
        'act5': ['returns', 'lodestone-stack', 'flett-shelves', 'own-timeline-wing'],
        'bedroom': ['keepers-bedroom']}
BUDGET_AND_REACH = ['THE SCENE\'S BUDGET', 'the slice\'s 42 books', 'EVERY HOME SLOT REACHABLE', 'a grand stair', 'NO DOOR INTO']

# (pattern, what it needs). First match wins; "rooms:<from>" names the rooms by the path
RULES = [
    ('docs/**', {}), ('*.md', {}),
    ('bliss', {'full': True, 'engine': True}),
    ('bliss/shell/rhi_lighting.js', {'full': True, 'e2e': ['e2e_lit_finite', 'e2e_boot']}),
    ('src/logic/**', {'full': True, 'mm_tests': True, 'mm_world': True}),
    ('src/mm_types.h', {'full': True, 'mm_tests': True, 'mm_world': True}),
    ('src/mm_components.cpp', {'full': True, 'mm_world': True}),
    ('src/mm_library.cpp', {'full': True, 'mm_world': True}),
    ('src/mm_bodies.cpp', {'full': True, 'mm_world': True}),
    ('src/mm_hands.cpp', {'full': True, 'e2e': ['e2e_hands']}),
    ('src/mm_player.cpp', {'full': True, 'e2e': ['e2e_hands', 'e2e_hud_menus']}),
    ('src/mm_pet.cpp', {'e2e': ['e2e_novel'], 'sections': ['bedroom', 'Novel']}),
    ('src/mm_hud.cpp', {'e2e': ['e2e_hud_menus', 'e2e_hands'], 'editor_rooms': True}),
    ('src/mm_teach.cpp', {'mm_world': True, 'e2e': ['e2e_hud_menus']}),
    ('src/mm_settings.cpp', {'e2e': ['e2e_hud_menus']}),
    ('src/mm_audio.cpp', {'mm_tests': True, 'e2e': ['audio e2e']}),
    ('src/**', {'full': True}),
    ('audio/**', {'mm_tests': True, 'e2e': ['audio e2e']}),
    ('project/assets/audio/**', {'mm_tests': True, 'e2e': ['audio e2e']}),
    ('project/data/audio_cues.json', {'mm_tests': True, 'e2e': ['audio e2e']}),
    ('project/data/rooms/*.json', {'mm_tests': True, 'rooms': 'act'}),
    ('project/data/**', {'mm_tests': True, 'full': True}),
    ('project/scenes/**', {'budget': True, 'editor_rooms': True, 'rooms': 'all'}),
    ('project/project.json', {'full': True, 'e2e': ['e2e_boot']}),
    ('project/sprites/**', {'e2e': ['e2e_hud_menus'], 'editor_rooms': True}),
    ('project/assets/**', {'budget': True, 'editor_rooms': True}),
    ('tools/hud_ops.py', {'e2e': ['e2e_hud_menus'], 'editor_rooms': True}),
    ('tools/rooms_*.py', {'budget': True, 'editor_rooms': True, 'rooms': 'act'}),
    ('tools/author_*.py', {'budget': True, 'editor_rooms': True, 'rooms': 'all'}),
    ('tools/relayout*', {'budget': True, 'editor_rooms': True, 'rooms': 'relayout'}),
    ('art/layouts/*.json', {'budget': True, 'editor_rooms': True, 'rooms': 'layout'}),
    ('writing/**', {'mm_tests': True, 'rooms': 'writing'}),
    ('tests/test_logic.cpp', {'mm_tests': True}),
    ('tests/test_world.cpp', {'mm_world': True}),
    ('tests/test_slice.cpp', {'full': True}),
    ('tests/e2e_*.js', {'e2e': ['<that file>']}),
    ('tools/**', {}),
    ('**', {'full': True}),
]


def changed(argv):
    if '--files' in argv:
        return argv[argv.index('--files') + 1:]
    rng = argv[0] if argv else None
    if not rng:
        base = subprocess.run(['git', '-C', ROOT, 'merge-base', 'HEAD', 'origin/integration/game'], capture_output=True, text=True).stdout.strip()
        rng = f'{base}..HEAD'
    out = subprocess.run(['git', '-C', ROOT, 'diff', '--name-only', rng], capture_output=True, text=True).stdout
    return [l.strip() for l in out.splitlines() if l.strip()]


def sections():
    out = []
    for line in open(os.path.join(ROOT, 'tests', 'test_slice.cpp'), encoding='utf-8'):
        m = re.match(r'\s*SECTION_BLOCK\((\d+), "(.*)"\)', line)
        if m:
            out.append((int(m.group(1)), m.group(2)))
    return out


def room_sections(secs, room):
    words = [room, room.replace('-', ' ')] + ALIAS.get(room, [])
    title = ' '.join(w.capitalize() for w in room.split('-'))
    words.append(title)
    return [n for n, label in secs if any(w.lower() in label.lower() for w in words)]


def rooms_for(path, how):
    base = os.path.basename(path)
    if how == 'act':
        key = re.sub(r'^(rooms_|)', '', os.path.splitext(base)[0])
        return ACTS.get(key, [])
    if how == 'layout':
        return [os.path.splitext(base)[0]]
    if how == 'writing':
        m = re.search(r'writing/(?:books|works)/([a-z-]+)', path.replace('\\', '/'))
        return [m.group(1)] if m else []
    if how in ('all', 'relayout'):
        return [r for rs in ACTS.values() for r in rs]
    return []


def main():
    files = changed(sys.argv[1:])
    if not files:
        print('nothing changed')
        return
    need = {'full': False, 'mm_tests': False, 'mm_world': False, 'budget': False, 'editor_rooms': False, 'engine': False}
    e2e, rooms, extra_words, why = set(), set(), set(), []
    for f in files:
        g = f.replace('\\', '/')
        for pat, what in RULES:
            if fnmatch.fnmatch(g, pat):
                for k in need:
                    if what.get(k):
                        need[k] = True
                for t in what.get('e2e', []):
                    e2e.add(os.path.splitext(os.path.basename(g))[0] if t == '<that file>' else t)
                if what.get('rooms'):
                    rooms.update(rooms_for(g, what['rooms']))
                extra_words.update(what.get('sections', []))
                why.append(f'{g}  ->  {pat}')
                break
    secs = sections()
    print(f'{len(files)} files changed')
    print('native: mm_tests' + (' mm_world' if need['mm_world'] or need['full'] else '') + ('  + the engine\'s own suites' if need['engine'] else ''))
    if need['full']:
        print('mm_slice: FULL (the sim, the hands or the pin changed; the full run also refreshes the checkpoints)')
    else:
        want = set()
        for r in rooms:
            want.update(room_sections(secs, r))
        if need['budget']:
            want.update(n for n, label in secs if any(label.startswith(w) or w in label for w in BUDGET_AND_REACH))
        for w in extra_words:
            want.update(n for n, label in secs if w.lower() in label.lower())
        if want:
            print('mm_slice: MM_SLICE_SECTIONS=' + ','.join(str(n) for n in sorted(want)))
            for n in sorted(want):
                print(f'    {n:3d} {dict(secs)[n][:90]}')
        else:
            print('mm_slice: none')
    if e2e:
        print('e2e: ' + ', '.join(sorted(e2e)))
    if need['editor_rooms']:
        print('editor-rooms: yes (every room seen and modified in the bliss editor)')
    if '-v' in sys.argv:
        print('\nwhy:')
        for w in why:
            print('  ' + w)


if __name__ == '__main__':
    main()
