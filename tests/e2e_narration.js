// THE NARRATION IN THE BROWSER (docs/narration.md; the rules: tests/test_narration.cpp, the house: MM_SLICE_VOICE_ONLY).
//
// A new game in headless MICROSOFT EDGE with ?nolock=1:
//   * no clip of it is fetched before a line is due: none joins the first load;
//   * the letter set down (G): its line sounds on the voice bus, its first caption is up, the music is under it, and the
//     captions follow the sound;
//   * the journal opened over it: it stops where it was, its caption goes; closed: it goes on;
//   * Backspace: it is over, and it is heard;
//   * Settings: Narration and Voice rows, Voice's bar sets the voice bus; switched off, nothing speaks;
//   * on again, two books shut one after the other: their lines follow each other, one voice at a time.
// Screenshots go to --shots (default build/review-shots/narration). Any console or page error, or failed request, fails.
//
//   node tests/e2e_narration.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'narration')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const clips = [];
    H.on('request', q => { const m = /\/(vo_[a-z0-9_]+)\.ogg/.exec(q.url()); if (m) clips.push(m[1]); });
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    const until = async (f, ms = 20000) => { const t = Date.now(); while (Date.now() - t < ms * L.SLOW) { if (await f()) return true; await game.frames(H, 2); } return false; };
    const check = (ok, what, more = '') => (ok ? r.ok(what) : r.fail(what + (more ? ': ' + more : '')));
    const voice = () => H.evaluate(() => UTF8ToString(Module._mm_debug_voice()));
    const sound = () => H.evaluate(() => { const s = [...AUDIO.shots.values()][0];
      return s ? { name: s.name, sounding: !!s.src, paused: s.paused, at: audioShotAt(s), bus: s.bus } : null; });
    const caption = () => H.evaluate(() => Module._bliss_captions_count() ? UTF8ToString(Module._bliss_caption_text(Module._bliss_captions_count() - 1)) : '');
    const musicDuck = () => H.evaluate(() => AUDIO.ducks[1].gain.value);

    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    await H.mouse.click(640, 360);                               // (the browser's sound gate)
    await game.frames(H, 30);
    const ids = await game.ids(H, ['Librarian', 'HUD Pause Card', 'HUD Pause Button 1', 'Sound Panel']);
    await H.waitForTimeout(4000);
    const running = await H.evaluate(() => AUDIO.ctx && AUDIO.ctx.state);
    check(running === 'running', 'the page has sound', String(running));
    check(clips.length === 0 && !(await sound()), 'the letter is in hand: nothing is said, and no clip of the narration has been fetched', clips.join());
    const lines = require(path.join(L.ROOT, 'project', 'data', 'voice_lines.json')).voice_lines.lines;

    // ---- the letter set down ----
    await H.keyboard.press('KeyG');
    const spoke = await until(async () => { const s = await sound(); return s && s.sounding && s.at > 0.5; });
    const s0 = await sound();
    check(spoke && s0.name === 'vo_flett_opening_1' && s0.bus === 3, 'the letter is set down: its line sounds, on the voice bus', JSON.stringify(s0) + ' ' + await voice());
    if (!spoke) throw new Error('nothing was said');
    const opening = lines.find(l => l.id === 'vo_flett_opening_1');
    check(await until(async () => (await caption()) === opening.captions[0][1], 3000), 'its first caption is up', await caption());
    await H.waitForTimeout(1500);
    check(await musicDuck() < 0.5, 'the music is down under it', String(await musicDuck()));
    await shot('01_the_opening');
    const second = opening.captions[1], third = opening.captions[2];
    // (every frame, from the page itself: how many captions are up, and where the band's lower edge and the words are)
    await H.evaluate(() => {
      const w = window.__caps = { most: 0, frames: 0, texts: [], made: captionWrap.made || 0 };
      const f = () => { const n = Module._bliss_captions_count(); w.frames++; w.most = Math.max(w.most, n);
        const t = n ? UTF8ToString(Module._bliss_caption_text(n - 1)) : ''; if (t && t !== w.texts[w.texts.length - 1]) w.texts.push(t);
        if (!w.stop) requestAnimationFrame(f); };
      f();
    });
    await shot('06_caption_before');
    await until(async () => (await caption()) === second[1], 30000);
    await shot('07_caption_after');
    const at = (await sound()).at * 1000;
    check(Math.abs(at - second[0]) < 700, `its second caption comes with its words (${Math.round(at)} ms, written for ${second[0]})`);

    // ---- one caption takes the other's place, and each is wrapped once, however many frames it is up ----
    await until(async () => (await caption()) === third[1], 30000);
    await game.frames(H, 20);
    const caps = await H.evaluate(() => { __caps.stop = true; return { ...__caps, made: captionWrap.made - __caps.made }; });
    check(caps.most === 1 && caps.texts.length === 3, 'the next words take the last ones\' place: never two captions at once', JSON.stringify(caps));
    check(caps.made === 2 && caps.frames > 100, `each caption is measured once (${caps.made} new ones over ${caps.frames} frames)`, JSON.stringify(caps));

    // ---- the journal over it ----
    await H.keyboard.press('KeyJ');
    const held = await until(async () => { const s = await sound(); return s && s.paused && !s.sounding; }, 5000);
    await H.waitForTimeout(600);
    const p0 = (await sound()).at;
    await H.waitForTimeout(1500);
    check(held && (await sound()).at === p0 && (await caption()) === '', 'the journal opened: it is held where it was, with no caption', JSON.stringify(await sound()));
    await H.keyboard.press('KeyJ');
    check(await until(async () => { const s = await sound(); return s && s.sounding; }, 8000), 'the journal closed: it goes on');
    check(await until(async () => (await caption()) === third[1], 4000), '...from the phrase it was in', await caption());

    // ---- its key ----
    await H.keyboard.press('Backspace');
    check(await until(async () => !(await sound()) && /heard 1,/.test(await voice()), 4000), 'Backspace: it is over, and heard', await voice());
    check(await until(async () => await musicDuck() > 0.95, 8000), 'the music comes back', String(await musicDuck()));

    // ---- Settings ----
    const nodeRect = e => H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)]; }, e);
    const click = async (x, y) => { await H.mouse.move(x, y); await game.frames(H, 4); await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8); };
    const byText = t => H.evaluate(([t, panel]) => {
      const a = Module._mm_debug_ui_high ? [[0, Module._bliss_high_index()], [Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : [[0, Module._bliss_high_index()]];
      for (const [lo, hi] of a) for (let e = lo; e <= hi; e++) { const p = Module._bliss_ui_text(e); if (p && UTF8ToString(p) === t && Module._bliss_ui_parent(e) === panel) return e; }
      return -1;
    }, [t, ids['Sound Panel']]);
    await H.keyboard.press('Escape');
    await until(() => game.shown(H, ids['HUD Pause Card']), 5000);
    const b1 = await nodeRect(ids['HUD Pause Button 1']);
    await click(b1[0] + b1[2] / 2, b1[1] + b1[3] / 2);
    await until(() => game.shown(H, ids['Sound Panel']), 5000);
    await game.frames(H, 10);
    const narr = await byText('Narration'), vo = await byText('Voice');
    check(narr > 0 && vo > 0, 'Settings has a Narration row and a Voice row');
    const panel = await nodeRect(ids['Sound Panel']);
    check(panel[1] >= 0 && panel[1] + panel[3] <= 720, 'Settings fits a 720-px screen', panel.map(Math.round).join());
    await shot('02_settings');
    if (vo > 0) {
      const v = await nodeRect(vo), k = panel[2] / 460, bar = [panel[0] + 158 * k, v[1] + 13 * k, 190 * k];   // (its bar: mm_settings.cpp add_runtime_rows; the UI's scale)
      await click(bar[0] + bar[2] / 3, bar[1]);                  // a third of 150 %
      const level = await H.evaluate(() => Module._bliss_bus_value(3));
      check(Math.abs(level - 0.5) < 0.11, "a click on Voice's bar sets the voice bus", String(level));
      await shot('03_voice_half');
      await click(bar[0] + bar[2] * 2 / 3, bar[1]);
    }
    if (narr > 0) { const n = await nodeRect(narr); await click(n[0] + 20, n[1] + 12); }
    check(/on 0,/.test(await voice()), 'the Narration row switches it off', await voice());
    await shot('04_switched_off');
    await H.keyboard.press('Escape'); await game.frames(H, 10);
    await H.keyboard.press('Escape');
    await until(async () => !(await game.shown(H, ids['HUD Pause Card'])), 5000);
    await game.frames(H, 20);
    // a register read and shut, its time long come: nothing while it is off
    const pl = ids['Librarian'], reg = await game.byField0(H, 'MMItem', 'register-of-keepers-second');
    const read = async reg => {
      await game.standBy(H, pl, reg, [0, 0, 0]); await game.cmd(H, OP.GRAB, pl, reg); await game.frames(H, 20);
      await H.keyboard.press('KeyF'); await H.waitForTimeout(4500);
      await H.keyboard.press('KeyF'); await H.waitForTimeout(400);
      await H.keyboard.press('KeyG'); await H.waitForTimeout(600);
    };
    const had = clips.length;
    await read(reg);
    check(clips.length === had && !(await sound()), 'switched off, a book closed says nothing and fetches nothing', clips.join() + ' ' + await voice());
    // ---- on again: two books shut one after the other: two lines, one voice at a time, a pause between ----
    await H.keyboard.press('Escape');
    await until(() => game.shown(H, ids['HUD Pause Card']), 5000);
    await click(b1[0] + b1[2] / 2, b1[1] + b1[3] / 2);
    await until(() => game.shown(H, ids['Sound Panel']), 5000);
    { const n = await nodeRect(narr); await click(n[0] + 20, n[1] + 12); }
    await H.keyboard.press('Escape'); await game.frames(H, 10);
    await H.keyboard.press('Escape');
    await until(async () => !(await game.shown(H, ids['HUD Pause Card'])), 5000);
    check(/on 1,/.test(await voice()), 'the Narration row switches it on again', await voice());
    // (every frame: how many of its sounds are playing, by the page's own nodes; and when each began and ended)
    await H.evaluate(() => {
      const w = window.__two = { most: 0, log: [], was: '' };
      const f = () => { const on = [...AUDIO.shots.values()].filter(s => s.src); w.most = Math.max(w.most, on.length);
        const now = on.length ? on[0].name : ''; if (now !== w.was) { w.log.push([Math.round(performance.now()), now]); w.was = now; } requestAnimationFrame(f); };
      f();
    });
    const other = await game.byField0(H, 'MMItem', 'things-found-1.v19');
    await read(reg); await read(other);
    check(await until(async () => { const s = await sound(); return s && s.sounding && s.at > 1; }, 10000), 'two books shut one after the other: the first one\'s line sounds', await voice());
    check(/waiting things-found \(1\)/.test(await voice()), '...and the second one\'s waits its turn', await voice());
    const one = (await sound()).name;
    const len = lines.find(l => l.id === one).ms;
    check(await until(async () => { const s = await sound(); return s && s.sounding && s.name !== one; }, len + 25000), 'then it is said', await voice());
    await H.waitForTimeout(1500);
    await shot('05_the_second_book');
    const two = await H.evaluate(() => window.__two);
    const gap = two.log.length >= 2 ? two.log[two.log.length - 1][0] - two.log[two.log.length - 2][0] : -1;
    check(two.most === 1, 'never two voices at once', String(two.most));
    check(gap > 7500 && gap < 11000, `a pause of ${(gap / 1000).toFixed(1)} s between the two`, JSON.stringify(two.log));
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
