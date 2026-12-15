'use strict';
// A SIGNAL POLL THE GAME GAVE UP ITSELF is not a failed request. bliss_net.js's sigPollAll aborts a poll that is not answered
// in 5 s (then 10 .. 30 s), by design, and asks again; a busy machine is enough to cause one. Exactly that is let off, counted
// and printed as the page closes: a GET of /api/signal?room=..&since=.. , aborted, WITH the game's own line about it ("signal
// poll: no answer in N ms") within 3 s, one line to one abort. Still failures: any other aborted or failed request (a post too), an abort without its
// line, and polls given up with none answered afterwards (but a joiner whose channel to the host opened has stopped polling).
// Returns let(request): true when the failed request is for this to judge, at the page's close
function signalPolls(page, t, r) {
  const aborts = [], lines = [];
  let answered = 0, joined = 0;
  const isPoll = q => {
    if (q.method() !== 'GET') return false;
    const u = new URL(q.url());
    return u.pathname.endsWith('/api/signal') && u.searchParams.has('room') && u.searchParams.has('since');
  };
  page.on('console', m => {
    const s = m.text();
    const given = /signal poll: no answer in \d+ ms(?: \(the next waits (\d+) ms\))?/.exec(s);
    if (given) lines.push({ at: Date.now(), next: +given[1] || 30000 });
    else if (/channel to the host open/.test(s)) joined = Date.now();
  });
  page.on('requestfinished', async q => {
    if (!isPoll(q)) return;
    const at = Date.now(), a = await q.response().catch(() => null);
    if (a && a.ok()) answered = Math.max(answered, at);
  });
  page.on('close', () => {
    if (!aborts.length) return;
    const left = lines.slice();
    let own = 0;
    for (const at of aborts) {
      const i = left.findIndex(l => Math.abs(l.at - at) < 3000);
      if (i >= 0) { left.splice(i, 1); own++; } else r.fail(`${t}a signal poll was aborted, and not by the game's own timeout (no line of it)`);
    }
    if (!own) return;
    console.log(`  (${t}${own} signal poll${own > 1 ? 's' : ''} given up by the game's own timeout, and asked again)`);
    // (the next poll goes out about 0.3 s later and may itself wait `next`: a page closed before that has not failed to
    //  recover. A room that closed, or that the server lost, is learnt from a poll that WAS answered)
    const last = lines[lines.length - 1], open = Date.now() - last.at;
    if (answered >= last.at || open <= last.next + 1500) return;
    if (joined >= last.at) console.log(`  (${t}none was answered after the last given up, but the channel to the host opened: a joiner's polling ends there)`);
    else r.fail(`${t}the signal polls never succeeded again after the last was given up`);
  });
  return q => {
    if (!isPoll(q) || (q.failure() || {}).errorText !== 'net::ERR_ABORTED') return false;
    aborts.push(Date.now());
    return true;
  };
}

module.exports = signalPolls;
