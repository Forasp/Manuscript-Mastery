#!/usr/bin/env python3
"""The game's HUD as op-protocol ops (POST /api/author): the crosshair, the target line, the
status and help lines, the ledger, the room line, the timer, the Green Hand's hint, the spell
line, the message line, the reader (line nodes, and the rich page when the engine has it) and
the MMHud that drives them. Shared by tools/author_graybox.py and tools/author_slice.py."""


def hud_ops(op, obj, has_rich, has_fonts=False):
    """op(dict) appends an op; obj(name, pos, comps) creates an object. has_fonts: the engine's UiText has "font"
    (bliss mm/project-fonts), so the HUD wears the director's faces (project.json "fonts": Cinzel and Cormorant, bundled)."""
    # ---- HUD ----
    op({'op': 'ui.add', 'type': 'canvas', 'as': '$canvas'})

    # Rects here are written as edges from the anchors (right = anchor + offset_r, like Unity's
    # offsetMax); the engine's RectTransform measures offset_r / offset_b INWARD (right =
    # anchor - offset_r), so they are negated on the way in.
    def rect(fields):
        f = dict(fields)
        for k in ('offset_r', 'offset_b'):
            if k in f: f[k] = -f[k]
        return f

    # the director's HUD (docs/ui/library-hud): --font-display Cinzel for the small caps and titles (the medallion keys, the room
    # name, the chips, the almanac's period and clock, the pause card, the panels' titles); --font-body Cormorant for
    # the rest. Cormorant runs small for its size, so body text is drawn a step heavier (500) where it was regular.
    # FIGURES: Cormorant's are old-style (its 0 reads as an o, its 1 as an I: "o teja"), and the design asks for tabular
    # lining ones, so the counts (the resources, the run time, the room's progress, the date) wear Cinzel's
    DISPLAY = ('$med', '$plq_name', '$plq_chip', '$alm_period', '$alm_clock', '$run_paused_t', '$run_diff_t',
               '$pause_title', '$pause_b', '$sound_title', '$controls_l0', '$run_l0', '$stack_l0',
               '$res', '$run_line', '$plq_txt', '$alm_date', '$title_r', '$title_cn', '$title_head', '$title_cred_h')

    def text(ref, s, fields, parent='$canvas'):
        o = {'op': 'ui.add', 'parent': parent, 'type': 'text', 'text': s, 'fields': rect(fields), 'as': ref}
        if has_fonts:
            disp = ref.startswith(DISPLAY)
            o['fields']['font'] = 'Cinzel' if disp else 'Cormorant'
            if not disp and o['fields'].get('text_weight', 400) < 500:
                o['fields']['text_weight'] = 500
        op(o)

    c = {'anchor_min_x': 0.5, 'anchor_min_y': 0.5, 'anchor_max_x': 0.5, 'anchor_max_y': 0.5}
    # THE LIBRARY HUD (the director's design, docs/ui/library-hud; 2026-11-27: built in engine UI, plain translucency for the blur).
    # Authored at 1920x1080; this canvas is 1600x900, so design pixels are scaled by D. THE BOTTOM EDGE STAYS CLEAR: the
    # key-hint bar is gone (hidden), the status and spell lines moved up. Everything new is found by name in src/mm_hud.cpp
    D = 900.0 / 1080.0

    def d(v):
        return round(v * D, 1)
    BRASS = (0.831, 0.698, 0.416)                       # Lodestone brass #D4B26A: the accent (the HUD retints it per Stack)
    TXT_HI, TXT, TXT_MID, TXT_LO = (0.953, 0.925, 0.855), (0.937, 0.910, 0.839), (0.902, 0.875, 0.800), (0.851, 0.820, 0.745)
    INK = (0.082, 0.075, 0.059)

    def col(prefix, rgb, a=1.0):
        return {f'{prefix}_r': rgb[0], f'{prefix}_g': rgb[1], f'{prefix}_b': rgb[2], f'{prefix}_a': a}

    def panel(ref, fields, parent='$canvas', name=None):
        op({'op': 'ui.add', 'parent': parent, 'type': 'panel', 'as': ref, 'fields': rect(fields)})
        if name:
            op({'op': 'object.set', 'id': ref, 'name': name})

    def ntext(ref, s_, fields, parent='$canvas', name=None):
        text(ref, s_, fields, parent)
        if name:
            op({'op': 'object.set', 'id': ref, 'name': name})
    TL = {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 0, 'anchor_max_y': 0}
    TR = {'anchor_min_x': 1, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0}
    FILL = {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 1, 'offset_l': 0, 'offset_t': 0, 'offset_r': 0,
            'offset_b': 0}
    PANEL = dict(col('bg', (0.039, 0.039, 0.055), 0.58), **col('border', BRASS, 0.38), border_w=1)

    # the top scrim: rgba(6,6,9,.62) at the top, .28 at 55 %, gone at 300 px: one smooth wash (project/sprites/hud_scrim.png,
    # stretched; round 2 undid the three bands it had drifted into)
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$scrim0', 'image': 'hud_scrim',
        'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0, 'offset_l': 0, 'offset_t': 0,
                        'offset_r': 0, 'offset_b': d(300), 'bg_a': 0, 'border_a': 0, 'img_fit': 0, **col('img', (1, 1, 1))})})
    op({'op': 'object.set', 'id': '$scrim0', 'name': 'HUD Scrim 0'})

    # the reticle: a 14 px ring and a 3 px dot (children of the crosshair node, so they hide with it)
    text('$cross', '', dict(c, offset_l=-12, offset_t=-14, offset_r=12, offset_b=14, text_size=22, align=1))
    panel('$ret_ring', dict(c, offset_l=-d(7), offset_t=-d(7), offset_r=d(7), offset_b=d(7), bg_a=0,
                            **col('border', TXT_HI, 0.85), border_w=1.5, radius=d(7)), parent='$cross')
    panel('$ret_dot', dict(c, offset_l=-1.5, offset_t=-1.5, offset_r=1.5, offset_b=1.5, **col('bg', TXT_HI), border_a=0, radius=1.5),
          parent='$cross')
    # the context prompt at 33 % height (what the hands are on; the design had 40 %, where it sat on the held book's
    # marker standing in its gap: the lead, 2026-11-28); the old hover line's node, moved
    text('$target', '', {'anchor_min_x': 0.5, 'anchor_min_y': 0.33, 'anchor_max_x': 0.5, 'anchor_max_y': 0.33,
                         'offset_l': -620, 'offset_t': -18, 'offset_r': 620, 'offset_b': 18, 'text_size': d(28), 'align': 1,
                         **col('fg', TXT_HI)})
    # the status line (the reader's page keys, a held book's line): top centre, clear of both corners. THREE LINES in a
    # box ("HUD Status": the HUD wraps into them): one line ran a held book's lesson out over the medallions and the almanac
    panel('$status_box', {'anchor_min_x': 0.5, 'anchor_min_y': 0, 'anchor_max_x': 0.5, 'anchor_max_y': 0,
                          'offset_l': -330, 'offset_t': d(28), 'offset_r': 330, 'offset_b': d(28) + 66, 'bg_a': 0, 'border_a': 0},
          name='HUD Status')
    for k in range(3):
        text('$status' if k == 0 else f'$status{k + 1}', '', {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0,
                                                             'offset_l': 0, 'offset_t': k * 21, 'offset_r': 0, 'offset_b': k * 21 + 20,
                                                             'text_size': 14, 'align': 1, **col('fg', TXT_MID)}, parent='$status_box')
    # the old key-hint bar: hidden (movement keys live in Pause > Controls)
    text('$help', '', {'anchor_min_x': 0, 'anchor_min_y': 1, 'anchor_max_x': 1, 'anchor_max_y': 1, 'offset_l': 20,
                       'offset_t': -40, 'offset_r': -20, 'offset_b': -16, 'text_size': 12, 'align': 1, 'visible': 0})

    # ---- top left: the six medallions (Pause | Bag, Run Info, Journal, Upgrades, Crafting) ----
    MED = d(56)
    GAP = d(14)
    menus = (('Pause', 'Esc', 'pause'), ('Bag', 'B', 'bag'), ('Run Info', 'L', 'run'), ('Journal', 'J', 'journal'),
             ('Upgrades', 'U', 'upgrade'), ('Crafting', 'Y', 'craft'))
    pill_w = d(14) + MED * 6 + GAP * 5 + d(15) + d(18)
    panel('$menu', dict(TL, offset_l=d(40), offset_t=d(32), offset_r=d(40) + pill_w, offset_b=d(32) + d(96), radius=d(44),
                        **PANEL), name='HUD Menu')
    x = d(14)
    for k, (nm, key, glyph) in enumerate(menus):
        panel(f'$med{k}', dict(TL, offset_l=x, offset_t=d(12), offset_r=x + MED, offset_b=d(12) + MED, radius=MED / 2,
                               **col('bg', (0.071, 0.067, 0.078), 0.75), **col('border', BRASS, 0.38), border_w=1),
              parent='$menu', name=f'HUD Medallion {nm}')
        # its icon (docs/ui/library-hud's SVG, rendered white: tools/render_hud_icons.js -> project/sprites), tinted by the HUD
        op({'op': 'ui.add', 'parent': f'$med{k}', 'type': 'panel', 'as': f'$med{k}_g', 'image': f'hud_menu_{glyph}',
            'fields': rect(dict(c, offset_l=-d(13), offset_t=-d(13), offset_r=d(13), offset_b=d(13), bg_a=0, border_a=0,
                                img_fit=1, **col('img', TXT)))})
        op({'op': 'object.set', 'id': f'$med{k}_g', 'name': f'HUD Medallion {nm} Glyph'})
        # its inner ring (round 2 undid its loss): a dark 3 px band inside the rim, and a thin brass ring at its inner edge
        panel(f'$med{k}_r', dict(FILL, offset_l=1, offset_t=1, offset_r=-1, offset_b=-1, bg_a=0, **col('border', (0.039, 0.039, 0.055), 0.7),
                                 border_w=3, radius=MED / 2 - 1), parent=f'$med{k}', name=f'HUD Medallion {nm} Ring')
        panel(f'$med{k}_r2', dict(FILL, offset_l=4, offset_t=4, offset_r=-4, offset_b=-4, bg_a=0, **col('border', BRASS, 0.22),
                                  border_w=1, radius=MED / 2 - 4), parent=f'$med{k}', name=f'HUD Medallion {nm} Inner Ring')
        ntext(f'$med{k}_k', key, dict(TL, offset_l=x - 6, offset_t=d(12) + MED + d(5), offset_r=x + MED + 6,
                                      offset_b=d(12) + MED + d(5) + 13, text_size=d(11) + 1, align=1, **col('fg', TXT_LO)),
              parent='$menu')
        x += MED + (GAP if k else d(15) + d(14))
        if k == 0:                                      # the divider after Pause
            panel('$menu_div', dict(TL, offset_l=x - d(15), offset_t=d(17), offset_r=x - d(15) + 1, offset_b=d(17) + d(46),
                                    **col('bg', BRASS, 0.38), border_a=0), parent='$menu', name='HUD Menu Divider')

    # ---- under it: the room plaque (name, progress bar, "6% restored · 12 / 189", tag chips) ----
    py = d(32) + d(96) + d(22)
    ntext('$plq_name', '', dict(TL, offset_l=d(46), offset_t=py, offset_r=d(46) + 520, offset_b=py + d(30), text_size=d(24),
                                text_weight=500, **col('fg', TXT_HI)), name='HUD Room Name')
    panel('$plq_bar', dict(TL, offset_l=d(46), offset_t=py + d(40), offset_r=d(46) + d(220), offset_b=py + d(44),
                           **col('bg', (0.937, 0.910, 0.839), 0.18), border_a=0, radius=2), name='HUD Room Bar')
    panel('$plq_fill', {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 0, 'anchor_max_y': 1, 'offset_l': 0, 'offset_t': 0,
                        'offset_r': 0, 'offset_b': 0, **col('bg', BRASS), 'border_a': 0, 'radius': 2}, parent='$plq_bar',
          name='HUD Room Bar Fill')
    ntext('$plq_txt', '', dict(TL, offset_l=d(46) + d(232), offset_t=py + d(32), offset_r=d(46) + d(232) + 300,
                               offset_b=py + d(32) + 20, text_size=d(17), **col('fg', TXT_MID)), name='HUD Room Progress')
    for k in range(4):                                  # the tag chips, sized by the HUD to their words
        panel(f'$plq_chip{k}', dict(TL, offset_l=d(46) + k * 90, offset_t=py + d(58), offset_r=d(46) + k * 90 + 84,
                                    offset_b=py + d(58) + 18, **col('bg', (0.039, 0.039, 0.055), 0.55), **col('border', BRASS, 0.38),
                                    border_w=1, radius=3, visible=0), name=f'HUD Room Chip {k}')
        ntext(f'$plq_chip{k}_t', '', dict(FILL, offset_t=3, text_size=10, align=1, **col('fg', TXT_MID)), parent=f'$plq_chip{k}',
              name=f'HUD Room Chip {k} Text')
    # the old room line: hidden (the plaque says it); the spell line under the plaque (never at the bottom)
    text('$room', '', {'offset_l': 16, 'offset_t': 40, 'offset_r': 900, 'offset_b': 160, 'text_size': 13, 'visible': 0})
    text('$spell', '', dict(TL, offset_l=d(46), offset_t=py + d(84), offset_r=d(46) + 760, offset_b=py + d(84) + 20,
                            text_size=14, **col('fg', (0.82, 0.78, 1.0))))
    # THE OBJECTIVE (design ruling, 2026-12-13; game core's line, art-ui's look): under the spell line, a brass bookmark and the current
    # objective with its count; under it, as one completes, a brass check and its note, faded in and out by the HUD
    # (src/mm_hud.cpp finds the four by name; the marks show only with their line's text). Icons: art/tools/ui_icons.py
    OBJ_X = d(46) + 22
    for ref, nm, glyph, top, size, fg, tint in (('$obj', 'HUD Objective', 'hud_objective', py + d(112), 15, TXT_HI, BRASS),
                                                ('$obj_note', 'HUD Objective Note', 'hud_objective_done', py + d(136), 14, BRASS, BRASS)):
        op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': ref + '_m', 'image': f'icon_{glyph}',
            'fields': rect(dict(TL, offset_l=d(46), offset_t=top + 2, offset_r=d(46) + 16, offset_b=top + 18, bg_a=0, border_a=0,
                                img_fit=1, visible=0, **col('img', tint)))})
        op({'op': 'object.set', 'id': ref + '_m', 'name': nm + ' Mark'})
        ntext(ref, '', dict(TL, offset_l=OBJ_X, offset_t=top, offset_r=OBJ_X + 760, offset_b=top + 20, text_size=size,
                            **col('fg', fg)), name=nm)

    # ---- top right: the almanac (day dial, period, time, date), the run line, the resources ----
    AW = d(84) + d(18) + 220 + d(36)
    # its plate has a round left end (52 px) and small right corners (8): a panel has one radius, so the plate and its edge are
    # two images over a clear panel (round 2 undid the plain rectangle it had drifted into). The HUD tints the edge with the accent
    panel('$alm', dict(TR, offset_l=-d(40) - AW, offset_t=d(32), offset_r=-d(40), offset_b=d(32) + d(108), radius=d(8), bg_a=0,
                       **col('border', BRASS, 0.38), border_w=0), name='HUD Almanac')
    for ref, img, nm, tint, ta in (('$alm_plate', 'hud_almanac_plate', 'HUD Almanac Plate', (1, 1, 1), 1.0),
                                   ('$alm_edge', 'hud_almanac_edge', 'HUD Almanac Edge', BRASS, 0.38)):
        op({'op': 'ui.add', 'parent': '$alm', 'type': 'panel', 'as': ref, 'image': img,
            'fields': rect(dict(FILL, bg_a=0, border_a=0, img_fit=0, **col('img', tint, ta)))})
        op({'op': 'object.set', 'id': ref, 'name': nm})
    DIAL = d(84)
    panel('$dial', dict(TL, offset_l=d(12), offset_t=d(12), offset_r=d(12) + DIAL, offset_b=d(12) + DIAL, radius=DIAL / 2,
                        **col('bg', (0.039, 0.039, 0.055), 0.6), **col('border', BRASS), border_w=1.2), parent='$alm',
          name='HUD Dial')
    panel('$dial_night', {'anchor_min_x': 0, 'anchor_min_y': 0.5, 'anchor_max_x': 1, 'anchor_max_y': 1, 'offset_l': 4,
                          'offset_t': 0, 'offset_r': 4, 'offset_b': 4, **col('bg', (0, 0, 0), 0.35), 'border_a': 0,
                          'radius': DIAL / 2 - 4}, parent='$dial', name='HUD Dial Night')
    for k, (ox, oy) in enumerate(((0, -1), (1, 0), (0, 1), (-1, 0))):   # the four hour ticks
        cx_, cy_ = DIAL / 2 + ox * (DIAL / 2 - 5), DIAL / 2 + oy * (DIAL / 2 - 5)
        w_, h_ = (1.4, 6) if ox == 0 else (6, 1.4)
        panel(f'$dial_t{k}', dict(TL, offset_l=cx_ - w_ / 2, offset_t=cy_ - h_ / 2, offset_r=cx_ + w_ / 2, offset_b=cy_ + h_ / 2,
                                  **col('bg', BRASS), border_a=0), parent='$dial')
    # the hand: a thin bar from the middle up, turned about the dial's middle (noon at the top), its marker at the tip
    panel('$dial_hand', dict(c, offset_l=-0.8, offset_t=-DIAL * 0.40, offset_r=0.8, offset_b=0, pivot_x=0.5, pivot_y=1,
                             **col('bg', BRASS), border_a=0), parent='$dial', name='HUD Dial Hand')
    panel('$dial_mark', {'anchor_min_x': 0.5, 'anchor_min_y': 0, 'anchor_max_x': 0.5, 'anchor_max_y': 0, 'offset_l': -d(6),
                         'offset_t': -d(6), 'offset_r': d(6), 'offset_b': d(6), **col('bg', BRASS), **col('border', BRASS),
                         'border_w': 1.4, 'radius': d(6)}, parent='$dial_hand', name='HUD Dial Marker')
    panel('$dial_hub', dict(c, offset_l=-d(3), offset_t=-d(3), offset_r=d(3), offset_b=d(3), **col('bg', BRASS), border_a=0,
                            radius=d(3)), parent='$dial')
    TX = d(12) + DIAL + d(18)
    ntext('$alm_period', '', dict(TL, offset_l=TX, offset_t=d(16), offset_r=AW - d(24), offset_b=d(16) + 14,
                                  text_size=d(12) + 1, align=2, **col('fg', BRASS)), parent='$alm', name='HUD Almanac Period')
    ntext('$alm_clock', '', dict(TL, offset_l=TX, offset_t=d(34), offset_r=AW - d(24), offset_b=d(34) + d(40), text_size=d(40),
                                 align=2, text_weight=500, **col('fg', TXT_HI)), parent='$alm', name='HUD Almanac Clock')
    ntext('$alm_date', '', dict(TL, offset_l=TX, offset_t=d(78), offset_r=AW - d(24), offset_b=d(78) + 20, text_size=d(20),
                                align=2, **col('fg', TXT_MID)), parent='$alm', name='HUD Almanac Date')
    ry = d(32) + d(108) + d(12)
    panel('$run_paused', dict(TR, offset_l=-d(40) - 330, offset_t=ry, offset_r=-d(40) - 262, offset_b=ry + 18,
                              **col('bg', BRASS), **col('border', BRASS), border_w=1, radius=3, visible=0), name='HUD Paused Chip')
    ntext('$run_paused_t', 'PAUSED', dict(FILL, offset_t=3, text_size=10, align=1, text_weight=600, **col('fg', INK)),
          parent='$run_paused')
    ntext('$run_line', '', dict(TR, offset_l=-d(40) - 252, offset_t=ry, offset_r=-d(40) - 78, offset_b=ry + 20, text_size=d(19),
                                align=2, **col('fg', TXT_HI)), name='HUD Run Line')
    panel('$run_diff', dict(TR, offset_l=-d(40) - 72, offset_t=ry, offset_r=-d(40), offset_b=ry + 18,
                            **col('bg', (0.039, 0.039, 0.055), 0.55), **col('border', BRASS, 0.38), border_w=1, radius=3),
          name='HUD Difficulty Chip')
    ntext('$run_diff_t', '', dict(FILL, offset_t=3, text_size=10, align=1, **col('fg', TXT_MID)), parent='$run_diff',
          name='HUD Difficulty Chip Text')
    # the resources, one pill each (teja, pamor, candle, lamp oil, renown), the last nearest the edge
    rsy = ry + d(34)
    for k in range(5):
        x1 = -d(40) - (4 - k) * 122                        # 116 wide: Cinzel's counts ("1250 RENOWN") fit
        panel(f'$res{k}', dict(TR, offset_l=x1 - 116, offset_t=rsy, offset_r=x1, offset_b=rsy + 26, radius=13, **PANEL),
              name=f'HUD Resource {k}')
        op({'op': 'ui.add', 'parent': f'$res{k}', 'type': 'panel', 'as': f'$res{k}_i',
            'image': 'hud_res_' + ('teja', 'pamor', 'candle', 'lamp_oil', 'renown')[k],
            'fields': rect(dict(TL, offset_l=6, offset_t=5, offset_r=20, offset_b=19, bg_a=0, border_a=0, img_fit=1,
                                **col('img', BRASS)))})
        op({'op': 'object.set', 'id': f'$res{k}_i', 'name': f'HUD Resource {k} Icon'})
        # two sizes (round 2 undid one): the count in Cinzel, bold, 17 px; then its word, 15 px, quieter. The HUD writes each and
        # sets the word's left edge just after the count (src/mm_hud.cpp); an older HUD writes "17  teja" into the count alone
        ntext(f'$res{k}_t', '', dict(FILL, offset_l=24, offset_t=5, offset_r=-6, text_size=d(17), text_weight=600, **col('fg', TXT_HI)),
              parent=f'$res{k}', name=f'HUD Resource {k} Text')
        ntext(f'$rlab{k}', '', dict(FILL, offset_l=46, offset_t=6, offset_r=-6, text_size=d(15), **col('fg', TXT_LO)),
              parent=f'$res{k}', name=f'HUD Resource {k} Label')
    # the old ledger and timer lines: hidden (the resources and the almanac say them)
    text('$ledger', '', {'offset_l': 16, 'offset_t': 12, 'offset_r': 900, 'offset_b': 36, 'text_size': 15, 'visible': 0})
    text('$timer', '', {'anchor_min_x': 1, 'anchor_max_x': 1, 'offset_l': -620, 'offset_t': 12, 'offset_r': -16, 'offset_b': 36,
                        'text_size': 15, 'align': 2, 'visible': 0})

    # ---- the pause card (Esc, or the pointer let go): Resume, Settings, Controls, Save and quit, Export save, Import save
    #      (rows 4 and 5: game core 2026-12-08, save export and import; src/mm_player.cpp takes 6 rows once they are here) ----
    panel('$pause', dict(FILL, **col('bg', (0.024, 0.024, 0.035), 0.62), border_a=0, visible=0), name='HUD Pause')
    panel('$pause_card', dict(c, offset_l=-d(222), offset_t=-d(254), offset_r=d(222), offset_b=d(254), radius=d(10),
                              **col('bg', (0.047, 0.047, 0.063), 0.85), **col('border', BRASS, 0.38), border_w=1),
          parent='$pause', name='HUD Pause Card')
    ntext('$pause_title', 'PAUSED', dict(TL, offset_l=0, offset_t=d(48), offset_r=d(444), offset_b=d(48) + d(48),
                                         text_size=d(44), align=1, **col('fg', BRASS)), parent='$pause_card', name='HUD Pause Title')
    for k, label in enumerate(('Resume', 'Settings', 'Controls', 'Save and quit', 'Export save', 'Import save')):
        y0 = d(48) + d(48) + d(28) + k * (d(48) + d(10))
        panel(f'$pause_b{k}', dict(TL, offset_l=d(72), offset_t=y0, offset_r=d(72) + d(300), offset_b=y0 + d(48), radius=4,
                                   bg_a=0, **col('border', BRASS, 0.38), border_w=1), parent='$pause_card',
              name=f'HUD Pause Button {k}')
        ntext(f'$pause_b{k}_t', label, dict(FILL, offset_t=d(14), text_size=d(16) + 1, align=1, **col('fg', TXT)),
              parent=f'$pause_b{k}', name=f'HUD Pause Button {k} Text')
    # Pause > Controls: the movement keys (they were the bottom bar)
    panel('$controls', dict(c, offset_l=-300, offset_t=-180, offset_r=300, offset_b=180, radius=d(10),
                            **col('bg', (0.047, 0.047, 0.063), 0.92), **col('border', BRASS, 0.38), border_w=1, visible=0),
          name='HUD Controls')
    for k, line in enumerate(('CONTROLS', '', 'W A S D  walk      Shift  sprint      C  crouch', 'Mouse / arrow keys  look',
                              'Left click  take, place, kindle      G  set down', 'R / T  turn the held book      F  read',
                              'P  pin a passage (Hard)      X / Z  turn the page      H  a nudge, in the journal (Normal)',
                              'Right click / Q  cast      N  next spell      7 8 6  compose',
                              'B  bag      L  run info      J  journal      U  upgrades      Y  crafting',
                              '5  save      K  replay      V / I  export, import the save (paused)', '', 'Esc  back')):
        ntext(f'$controls_l{k}', line, dict(TL, offset_l=24, offset_t=20 + k * 28, offset_r=576, offset_b=44 + k * 28,
                                            text_size=18 if k == 0 else 14, align=1 if k == 0 else 0,
                                            **col('fg', BRASS if k == 0 else TXT)), parent='$controls')
    # a puzzle's hint (Easy's nudge, Normal's bought one): the HUD's own soft ink, not green (the green notes are lore,
    # never hints: design ruling 2026-11-27; writing's onboarding gap 8)
    text('$hint', '', dict(c, offset_l=-460, offset_t=116, offset_r=460, offset_b=142, text_size=15, align=1,
                           fg_r=0.86, fg_g=0.80, fg_b=0.66))
    # the message: three lines the HUD word-wraps into (a long line: Novel waking, a puzzle's solving). ITS OWN BAND (the
    # lead, round 22's shot: a long toast ran over the teja pill): below the resource pills (their foot ~187 of 900), above
    # the prompt (~279), 680 wide so it never reaches the pills or the almanac; src/mm_hud.cpp wraps at 72 characters
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$msg',
        'fields': rect({'anchor_min_x': 0.5, 'anchor_max_x': 0.5, 'offset_l': -340, 'offset_t': 196, 'offset_r': 340,
                        'offset_b': 280, 'bg_a': 0, 'border_a': 0})})
    for k in range(3):
        text(f'$msg_l{k}', '', {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0,
                                'offset_l': 0, 'offset_t': k * 28, 'offset_r': 0, 'offset_b': k * 28 + 26, 'text_size': 17,
                                'text_weight': 700, 'align': 1, 'fg_r': 1.0, 'fg_g': 0.95, 'fg_b': 0.8}, parent='$msg')
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$reader',
        'fields': rect(dict(c, offset_l=-340, offset_t=-240, offset_r=340, offset_b=170, bg_r=0.16, bg_g=0.13, bg_b=0.1, bg_a=0,
                       border_a=0, radius=8))})
    # one UiText per line: the shells draw single-line text; the HUD word-wraps into these
    for k in range(16):
        text('$reader_text' if k == 0 else f'$reader_l{k}', '',
             {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0,
              'offset_l': 28, 'offset_t': 20 + k * 23, 'offset_r': -28, 'offset_b': 42 + k * 23,
              'text_size': 17 if k == 0 else 15, 'text_weight': 700 if k == 0 else 400,
              'fg_r': 0.96, 'fg_g': 0.9, 'fg_b': 0.76}, parent='$reader')
    # THE SETTINGS MENU (M; src/mm_settings.cpp): the player's mix, the ambience bus beside music and effects,
    # then gentle possession and the difficulty. Hidden until M; found by name, so each node is named
    def named(ref, name):
        op({'op': 'object.set', 'id': ref, 'name': name})
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$sound',
        'fields': rect(dict(c, offset_l=-230, offset_t=-256, offset_r=230, offset_b=256, bg_r=0.047, bg_g=0.047, bg_b=0.063,
                            bg_a=0.94, border_r=0.831, border_g=0.698, border_b=0.416, border_a=0.38, border_w=1, radius=8,
                            visible=0))})
    named('$sound', 'Sound Panel')
    text('$sound_title', 'SETTINGS', {'offset_l': 20, 'offset_t': 14, 'offset_r': 440, 'offset_b': 40, 'text_size': 18,
                                   'text_weight': 500, 'fg_r': 0.831, 'fg_g': 0.698, 'fg_b': 0.416}, parent='$sound')
    for k, row in enumerate(('Master', 'Music', 'Effects', 'Ambience')):
        y = 52 + k * 42
        text(f'$sound_l{k}', row, {'offset_l': 20, 'offset_t': y, 'offset_r': 120, 'offset_b': y + 24, 'text_size': 15,
                                   'fg_r': 0.9, 'fg_g': 0.88, 'fg_b': 0.8}, parent='$sound')
        named(f'$sound_l{k}', f'Sound: {row}')
        for ref, label, x0, ev in ((f'$sound_dn{k}', '-', 124, 'down'), (f'$sound_up{k}', '+', 356, 'up')):
            op({'op': 'ui.add', 'parent': '$sound', 'type': 'button', 'text': label, 'event': f'sound.{k}.{ev}', 'as': ref,
                'fields': rect({'offset_l': x0, 'offset_t': y, 'offset_r': x0 + 26, 'offset_b': y + 24, 'text_size': 16,
                                'align': 1, 'bg_r': 0.25, 'bg_g': 0.2, 'bg_b': 0.15, 'bg_a': 1, 'radius': 4})})
        op({'op': 'ui.add', 'parent': '$sound', 'type': 'panel', 'as': f'$sound_bar{k}',
            'fields': rect({'offset_l': 158, 'offset_t': y + 8, 'offset_r': 348, 'offset_b': y + 16, 'bg_r': 0.3, 'bg_g': 0.27,
                            'bg_b': 0.22, 'bg_a': 1, 'border_a': 0, 'radius': 3})})
        op({'op': 'ui.add', 'parent': f'$sound_bar{k}', 'type': 'panel', 'as': f'$sound_fill{k}',
            'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 0.67, 'anchor_max_y': 1, 'offset_l': 0,
                            'offset_t': 0, 'offset_r': 0, 'offset_b': 0, 'bg_r': 0.831, 'bg_g': 0.698, 'bg_b': 0.416, 'bg_a': 1,
                            'border_a': 0, 'radius': 3})})
        named(f'$sound_fill{k}', f'Sound: {row} Fill')
        text(f'$sound_v{k}', '100 %', {'offset_l': 388, 'offset_t': y, 'offset_r': 450, 'offset_b': y + 24, 'text_size': 14,
                                       'align': 2, 'fg_r': 0.8, 'fg_g': 0.8, 'fg_b': 0.75}, parent='$sound')
        named(f'$sound_v{k}', f'Sound: {row} Value')
    # (no Difficulty row: fixed at New Game, design ruling 2026-11-28; the rows follow mm_settings.cpp's ROWS by index)
    # (render scale and the frame cap: the player's, design ruling 2026-12-02 -- the lighting options are cut, these two stay)
    for k, row in ((4, 'Gentle possession'), (5, 'Text'), (7, 'High contrast'), (8, 'Render scale'), (9, 'Frame cap')):
        y = 52 + k * 42
        text(f'$set_l{k}', row, {'offset_l': 20, 'offset_t': y, 'offset_r': 200, 'offset_b': y + 24, 'text_size': 15,
                                 'fg_r': 0.9, 'fg_g': 0.88, 'fg_b': 0.8}, parent='$sound')
        named(f'$set_l{k}', f'Setting: {row}')
        for ref, label, x0, ev in ((f'$set_dn{k}', '<', 260, 'down'), (f'$set_up{k}', '>', 410, 'up')):
            op({'op': 'ui.add', 'parent': '$sound', 'type': 'button', 'text': label, 'event': f'sound.{k}.{ev}', 'as': ref,
                'fields': rect({'offset_l': x0, 'offset_t': y, 'offset_r': x0 + 26, 'offset_b': y + 24, 'text_size': 16,
                                'align': 1, 'bg_r': 0.25, 'bg_g': 0.2, 'bg_b': 0.15, 'bg_a': 1, 'radius': 4})})
        text(f'$set_v{k}', '', {'offset_l': 290, 'offset_t': y, 'offset_r': 406, 'offset_b': y + 24, 'text_size': 14,
                                'align': 1, 'fg_r': 0.8, 'fg_g': 0.8, 'fg_b': 0.75}, parent='$sound')
        named(f'$set_v{k}', f'Setting: {row} Value')
    # the footsteps' own level (the playtest: far too loud): a bar like the buses', after the settings
    k, row = 6, 'Footsteps'
    y = 52 + k * 42
    text(f'$sound_l{k}', row, {'offset_l': 20, 'offset_t': y, 'offset_r': 120, 'offset_b': y + 24, 'text_size': 15,
                               'fg_r': 0.9, 'fg_g': 0.88, 'fg_b': 0.8}, parent='$sound')
    named(f'$sound_l{k}', f'Sound: {row}')
    for ref, label, x0, ev in ((f'$sound_dn{k}', '-', 124, 'down'), (f'$sound_up{k}', '+', 356, 'up')):
        op({'op': 'ui.add', 'parent': '$sound', 'type': 'button', 'text': label, 'event': f'sound.{k}.{ev}', 'as': ref,
            'fields': rect({'offset_l': x0, 'offset_t': y, 'offset_r': x0 + 26, 'offset_b': y + 24, 'text_size': 16,
                            'align': 1, 'bg_r': 0.25, 'bg_g': 0.2, 'bg_b': 0.15, 'bg_a': 1, 'radius': 4})})
    op({'op': 'ui.add', 'parent': '$sound', 'type': 'panel', 'as': f'$sound_bar{k}',
        'fields': rect({'offset_l': 158, 'offset_t': y + 8, 'offset_r': 348, 'offset_b': y + 16, 'bg_r': 0.3, 'bg_g': 0.27,
                        'bg_b': 0.22, 'bg_a': 1, 'border_a': 0, 'radius': 3})})
    op({'op': 'ui.add', 'parent': f'$sound_bar{k}', 'type': 'panel', 'as': f'$sound_fill{k}',
        'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 0.23, 'anchor_max_y': 1, 'offset_l': 0,
                        'offset_t': 0, 'offset_r': 0, 'offset_b': 0, 'bg_r': 0.831, 'bg_g': 0.698, 'bg_b': 0.416, 'bg_a': 1,
                        'border_a': 0, 'radius': 3})})
    named(f'$sound_fill{k}', f'Sound: {row} Fill')
    text(f'$sound_v{k}', '35 %', {'offset_l': 388, 'offset_t': y, 'offset_r': 450, 'offset_b': y + 24, 'text_size': 14,
                                  'align': 2, 'fg_r': 0.8, 'fg_g': 0.8, 'fg_b': 0.75}, parent='$sound')
    named(f'$sound_v{k}', f'Sound: {row} Value')
    text('$sound_help', 'Esc back   Up Down choose   Left Right change', {'offset_l': 20, 'offset_t': 478, 'offset_r': 440,
                                                                          'offset_b': 500, 'text_size': 12, 'fg_r': 0.65,
                                                                          'fg_g': 0.65, 'fg_b': 0.65}, parent='$sound')
    named('$sound_help', 'Sound: Help')   # (mm_settings.cpp moves it to the foot when it grows the panel for its run-time rows)

    # THE RUN PANEL (L; src/mm_hud.cpp): the categories this run is playing for, its progress and its splits.
    # Hidden until L; its children are all text lines (the HUD word-wraps into them, in order)
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$run',
        'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0.5, 'anchor_max_x': 0, 'anchor_max_y': 0.5,
                        'offset_l': 33, 'offset_t': -200, 'offset_r': 600, 'offset_b': 260, 'bg_r': 0.039, 'bg_g': 0.039,
                        'bg_b': 0.055, 'bg_a': 0.9, 'border_r': 0.831, 'border_g': 0.698, 'border_b': 0.416, 'border_a': 0.38,
                        'border_w': 1, 'radius': 8, 'visible': 0})})   # (the director's HUD tokens: the menu panels in its style)
    named('$run', 'Run Panel')
    for k in range(22):
        text(f'$run_l{k}', '', {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0,
                                'offset_l': 18, 'offset_t': 14 + k * 21, 'offset_r': -18, 'offset_b': 34 + k * 21,
                                'text_size': 16 if k == 0 else 13, 'text_weight': 600 if k == 0 else 400,
                                'fg_r': 0.831 if k == 0 else 0.937, 'fg_g': 0.698 if k == 0 else 0.910,
                                'fg_b': 0.416 if k == 0 else 0.839}, parent='$run')

    # THE HANDS' STACK (design ruling, playtest 2026-11-27d #6: "stack them visibly in the right lower corner"): the books carried,
    # the held one first; src/mm_hud.cpp fills its lines and shows it while more than one is in hand
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$stack',
        'fields': rect({'anchor_min_x': 1, 'anchor_min_y': 1, 'anchor_max_x': 1, 'anchor_max_y': 1,
                        'offset_l': -380, 'offset_t': -330, 'offset_r': -16, 'offset_b': -120,
                        'bg_r': 0.1, 'bg_g': 0.08, 'bg_b': 0.06, 'bg_a': 0.72, 'border_r': 0.6, 'border_g': 0.5, 'border_b': 0.3,
                        'border_a': 0.8, 'border_w': 1, 'radius': 6, 'visible': 0})})
    named('$stack', 'Hand Stack')
    for k in range(10):
        text(f'$stack_l{k}', '', {'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 0,
                                  'offset_l': 12, 'offset_t': 8 + k * 20, 'offset_r': -12, 'offset_b': 26 + k * 20,
                                  'text_size': 14 if k == 0 else 13, 'text_weight': 700 if k == 0 else 400, 'align': 2,
                                  'fg_r': 0.96, 'fg_g': 0.9, 'fg_b': 0.76}, parent='$stack')

    # the portal fade: a black panel over everything, transparent until a door is gone through
    op({'op': 'ui.add', 'parent': '$canvas', 'type': 'panel', 'as': '$fade',
        'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 1,
                        'offset_l': 0, 'offset_t': 0, 'offset_r': 0, 'offset_b': 0,
                        'bg_r': 0, 'bg_g': 0, 'bg_b': 0, 'bg_a': 0, 'border_a': 0})})
    hud_extra = {'fade': '$fade'}
    # THE EDGE HINT (design ruling, playtest 2026-11-27b): a faint mark at the screen's edge nearest the held book's shelf, on Easy
    # and Medium, while the shelf is out of view (src/mm_hud.cpp shows one of the four, or none)
    faint = {'text_size': 34, 'align': 1, 'fg_r': 1.0, 'fg_g': 0.86, 'fg_b': 0.55, 'fg_a': 0.55, 'visible': 0}
    for ref, glyph, f in (('$edge_l', '‹', {'anchor_min_x': 0, 'anchor_max_x': 0, 'anchor_min_y': 0.5, 'anchor_max_y': 0.5,
                                                 'offset_l': 6, 'offset_t': -24, 'offset_r': 46, 'offset_b': 24}),
                          ('$edge_r', '›', {'anchor_min_x': 1, 'anchor_max_x': 1, 'anchor_min_y': 0.5, 'anchor_max_y': 0.5,
                                                 'offset_l': -46, 'offset_t': -24, 'offset_r': -6, 'offset_b': 24}),
                          ('$edge_u', '˄', {'anchor_min_x': 0.5, 'anchor_max_x': 0.5, 'anchor_min_y': 0, 'anchor_max_y': 0,
                                                 'offset_l': -24, 'offset_t': 6, 'offset_r': 24, 'offset_b': 46}),
                          ('$edge_d', '˅', {'anchor_min_x': 0.5, 'anchor_max_x': 0.5, 'anchor_min_y': 1, 'anchor_max_y': 1,
                                                 'offset_l': -24, 'offset_t': -66, 'offset_r': 24, 'offset_b': -26})):
        text(ref, glyph, dict(f, **faint))
        hud_extra[ref[1:]] = ref
    if has_rich:
        # the paginated book page: one UiRichText filling the panel; the line nodes stay as the
        # fallback for engines without rich text
        op({'op': 'ui.add', 'parent': '$reader', 'type': 'rich', 'text': '', 'as': '$reader_rich',
            'fields': rect({'anchor_min_x': 0, 'anchor_min_y': 0, 'anchor_max_x': 1, 'anchor_max_y': 1,
                            'offset_l': 30, 'offset_t': 22, 'offset_r': -30, 'offset_b': -22, 'text_size': 16,
                            'fg_r': 0.96, 'fg_g': 0.9, 'fg_b': 0.76})})
        hud_extra['reader_rich'] = '$reader_rich'
    # ---- THE TITLE AND MAIN MENU (art's docs/ui/title-and-menus.md 1, art/renders/ui/title_menu.jpg; writing's
    #      panel-texts title_menu): over everything, shown at boot by src/mm_title.cpp (found by name) ----
    panel('$title', dict(FILL, **col('bg', (0.024, 0.024, 0.035), 1.0), border_a=0, visible=0), name='Title')
    op({'op': 'ui.add', 'parent': '$title', 'type': 'panel', 'as': '$title_bg', 'image': 'title_keyart',
        'fields': rect(dict(FILL, bg_a=0, border_a=0, img_fit=2, **col('img', (1.0, 1.0, 1.0))))})   # cover
    # the left scrim (#060609, 85 % at the edge to nothing at 58 %: four steps, the UI has no gradient) and the vignette
    # (ten steps: four showed as bands, round 21's shot; each step's alpha is the gradient's at its middle)
    steps = 10
    bands = []
    for k in range(steps):
        x0, x1 = 0.58 * k / steps, 0.58 * (k + 1) / steps
        bands.append((x0, x1, round(0.85 * (1.0 - (k + 0.5) / steps) ** 1.3, 3)))
    for k, (x0, x1, a_) in enumerate(bands):
        panel(f'$title_s{k}', {'anchor_min_x': x0, 'anchor_min_y': 0, 'anchor_max_x': x1, 'anchor_max_y': 1, 'offset_l': 0,
                               'offset_t': 0, 'offset_r': 0, 'offset_b': 0, **col('bg', (0.024, 0.024, 0.035), a_), 'border_a': 0},
              parent='$title')
    for k, (y0, y1) in enumerate(((0.0, 0.08), (0.92, 1.0))):
        panel(f'$title_v{k}', {'anchor_min_x': 0, 'anchor_min_y': y0, 'anchor_max_x': 1, 'anchor_max_y': y1, 'offset_l': 0,
                               'offset_t': 0, 'offset_r': 0, 'offset_b': 0, **col('bg', (0.0, 0.0, 0.0), 0.35), 'border_a': 0},
              parent='$title')
    lw, lh = 1400 * 0.72, 420 * 0.72
    op({'op': 'ui.add', 'parent': '$title', 'type': 'panel', 'as': '$title_lock', 'image': 'title_lockup',
        'fields': rect(dict(TL, offset_l=d(64), offset_t=d(70), offset_r=d(64 + lw), offset_b=d(70 + lh), bg_a=0, border_a=0,
                            img_fit=1, **col('img', (1.0, 1.0, 1.0))))})
    for k in range(7):                                   # Continue, New Game, NG+, Join co-op, Settings, Credits, Quit
        y0 = 430 + 70 * k
        panel(f'$title_row{k}', dict(TL, offset_l=d(120), offset_t=d(y0), offset_r=d(120 + 560), offset_b=d(y0 + 56), radius=d(28),
                                     bg_a=0, **col('border', BRASS, 0.0), border_w=1), parent='$title', name=f'Title Row {k}')
        ntext(f'$title_r{k}', '', dict(TL, offset_l=d(28), offset_t=d(14), offset_r=d(400), offset_b=d(46), text_size=d(26),
                                      text_weight=500, **col('fg', TXT)), parent=f'$title_row{k}', name=f'Title Row {k} Text')
        ntext(f'$tnote{k}', '', dict(TL, offset_l=d(250), offset_t=d(17), offset_r=d(536), offset_b=d(45), text_size=d(22), align=2,
                                     **col('fg', TXT_LO)), parent=f'$title_row{k}', name=f'Title Row {k} Note')
    # the difficulty card (New Game opens it; Up / Down choose, Enter begins, Esc back)
    panel('$title_card', dict(TL, offset_l=d(720), offset_t=d(490), offset_r=d(720 + 560), offset_b=d(490 + 372), radius=d(14),
                              **col('bg', (0.039, 0.039, 0.055), 0.86), **col('border', BRASS, 0.38), border_w=1, visible=0),
          parent='$title', name='Title Card')
    ntext('$title_head', 'DIFFICULTY', dict(TL, offset_l=d(28), offset_t=d(22), offset_r=d(532), offset_b=d(50), text_size=d(20),
                                            text_weight=600, **col('fg', BRASS)), parent='$title_card', name='Title Card Head')
    for k in range(3):
        y0 = 62 + 86 * k
        panel(f'$title_opt{k}', dict(TL, offset_l=d(16), offset_t=d(y0), offset_r=d(544), offset_b=d(y0 + 80), radius=d(10),
                                     bg_a=0, **col('border', BRASS, 0.0), border_w=1), parent='$title_card', name=f'Title Card Option {k}')
        ntext(f'$title_cn{k}', '', dict(TL, offset_l=d(16), offset_t=d(10), offset_r=d(512), offset_b=d(40), text_size=d(24),
                                        **col('fg', TXT_HI)), parent=f'$title_opt{k}', name=f'Title Card Option {k} Name')
        ntext(f'$tcl{k}', '', dict(TL, offset_l=d(16), offset_t=d(42), offset_r=d(512), offset_b=d(70), text_size=d(20),
                                   **col('fg', TXT_LO)), parent=f'$title_opt{k}', name=f'Title Card Option {k} Line')
    # (fixed at New Game, design ruling 2026-11-28: writing's title_menu.difficulty.note under the three)
    ntext('$title_card_note', '', dict(TL, offset_l=d(32), offset_t=d(322), offset_r=d(528), offset_b=d(352), text_size=d(18),
                                       **col('fg', TXT_LO)), parent='$title_card', name='Title Card Note')
    # the credits (Credits): writing's roles, a line a node
    panel('$title_cred', dict(TL, offset_l=d(720), offset_t=d(300), offset_r=d(720 + 760), offset_b=d(300 + 640), radius=d(14),
                              **col('bg', (0.039, 0.039, 0.055), 0.86), **col('border', BRASS, 0.38), border_w=1, visible=0),
          parent='$title', name='Title Credits')
    ntext('$title_cred_h', 'CREDITS', dict(TL, offset_l=d(28), offset_t=d(22), offset_r=d(732), offset_b=d(50), text_size=d(20),
                                           text_weight=600, **col('fg', BRASS)), parent='$title_cred', name='Title Credits Head')
    panel('$title_cred_body', dict(TL, offset_l=d(28), offset_t=d(64), offset_r=d(732), offset_b=d(620), bg_a=0, border_a=0),
          parent='$title_cred', name='Title Credits Lines')
    for k in range(18):
        ntext(f'$tcred{k}', '', dict(TL, offset_l=0, offset_t=d(30 * k), offset_r=d(704), offset_b=d(30 * k + 28), text_size=d(20),
                                     **col('fg', TXT)), parent='$title_cred_body')
    # THE NOTICE (the director, 2026-12-23): over the title on a first visit, until Continue; a dim wash over the title and a card in
    # the middle. "opensource project" is a link the web shell opens in a new tab (src/mm_hud.cpp gives it the house's link style)
    panel('$title_notice', dict(FILL, **col('bg', (0.0, 0.0, 0.0), 0.55), border_a=0, visible=0), parent='$title', name='Title Notice')
    panel('$title_notice_card', dict(c, offset_l=-d(400), offset_t=-d(215), offset_r=d(400), offset_b=d(215), radius=d(14),
                                     **col('bg', (0.039, 0.039, 0.055), 0.94), **col('border', BRASS, 0.38), border_w=1),
          parent='$title_notice', name='Title Notice Card')
    ntext('$title_notice_h', 'BEFORE YOU BEGIN', dict(TL, offset_l=d(36), offset_t=d(28), offset_r=d(764), offset_b=d(56), text_size=d(20),
                                                      text_weight=600, **col('fg', BRASS)), parent='$title_notice_card', name='Title Notice Head')
    notice = ('Manuscript Mastery (Working Title) is an in-development and '
              '<a href="https://github.com/Forasp/Manuscript-Mastery">opensource project</a> built on the Bliss Engine. At present, '
              'most of the art assets are AI Generated; however, we are working over time to replace the remaining AI content with '
              'the work from real humans. We hope you enjoy this game in whatever state you find it.')
    nbox = dict(TL, offset_l=d(36), offset_t=d(72), offset_r=d(764), offset_b=d(338), text_size=d(31), **col('fg', TXT))
    if has_rich:
        op({'op': 'ui.add', 'parent': '$title_notice_card', 'type': 'rich', 'text': '<p=notice>' + notice, 'as': '$title_notice_t',
            'fields': rect(nbox)})
        op({'op': 'object.set', 'id': '$title_notice_t', 'name': 'Title Notice Text'})
    else:
        ntext('$title_notice_t', notice.replace('<a href="https://github.com/Forasp/Manuscript-Mastery">', '').replace('</a>', ''), nbox,
              parent='$title_notice_card', name='Title Notice Text')
    panel('$title_notice_ok', dict(TL, offset_l=d(270), offset_t=d(352), offset_r=d(530), offset_b=d(408), radius=d(28),
                                   **col('bg', BRASS, 0.22), **col('border', BRASS, 1.0), border_w=1),
          parent='$title_notice_card', name='Title Notice Continue')
    ntext('$title_notice_okt', 'Continue', dict(TL, offset_l=0, offset_t=d(14), offset_r=d(260), offset_b=d(46), text_size=d(26),
                                               text_weight=500, align=1, **col('fg', TXT_HI)), parent='$title_notice_ok')
    # the build stamp, bottom right (the bottom edge otherwise clear)
    ntext('$title_stamp', 'dev', dict({'anchor_min_x': 1, 'anchor_min_y': 1, 'anchor_max_x': 1, 'anchor_max_y': 1},
                                                    offset_l=-d(300), offset_t=-d(40), offset_r=-d(24), offset_b=-d(14), text_size=d(18),
                                                    align=2, **col('fg', TXT_LO, 0.55)), parent='$title', name='Title Stamp')
    obj('HUD', (0, 0, 0), {'MMHud': {**hud_extra, 'crosshair': '$cross', 'target': '$target', 'status': '$status', 'ledger': '$ledger',
                                     'room': '$room', 'message': '$msg', 'reader': '$reader', 'reader_text': '$reader_text',
                                     'help': '$help', 'timer': '$timer', 'hint': '$hint', 'spell': '$spell'}})
