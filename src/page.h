// The chat page for the user's phone or laptop. Everything people write is put in as plain text, never as code.
#pragma once

static const char PAGE_HTML[] = R"PAGE(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1,interactive-widget=resizes-content"><title>DGG chat</title>
<link rel=stylesheet href=https://cdn.destiny.gg/emotes/emotes.css referrerpolicy=no-referrer><link rel=stylesheet href=/app.css><link rel=stylesheet href=https://cdn.destiny.gg/flairs/flairs.css referrerpolicy=no-referrer>
<div id=pair hidden><h1>DGG on PS5</h1><p>On the TV, press R1 (and choose "Chat on my phone or laptop" if the keyboard opens). Then type the code it shows.</p><form id=pairform><input id=code inputmode=numeric autocomplete=off maxlength=7 placeholder=Code><button>Continue</button></form><p id=pairnote class=note></p></div>
<div id=app hidden><header><b>Chat</b><span id=people></span></header><div id=pinned hidden></div><main id=list></main>
<footer><button id=newest hidden>New messages</button><p id=note class=note hidden></p><div id=ideas></div><div id=picker hidden></div>
<form id=write hidden><button type=button id=emotes aria-label=Emotes>&#9786;</button><input id=text maxlength=512 autocomplete=off autocapitalize=sentences placeholder="Write a message"><button>Send</button></form>
<form id=login hidden><p>To write, paste a login key from the Developer page of your destiny.gg profile.</p><input id=key type=password autocomplete=off autocapitalize=off><button>Log in</button></form></footer></div>
<script src=/app.js></script></html>)PAGE";

static const char PAGE_CSS[] = R"PAGE(*{box-sizing:border-box}[hidden]{display:none!important}html,body{height:100%;margin:0;color-scheme:dark}
body{background:#0b0d12;color:#e9edf5;font:16px/1.45 system-ui,sans-serif}
#app{height:100dvh;display:flex;flex-direction:column;max-width:900px;margin:auto;background:#11141c;position:relative;overflow:hidden}
#pair{max-width:440px;margin:auto;padding:24px}
header{display:flex;justify-content:space-between;padding:12px 16px;border-bottom:1px solid #222836}#people{color:#98a2b6}
#pinned{margin:8px 12px 0;padding:8px 12px;border-radius:12px;background:#222836;max-height:25vh;overflow:auto}#pinned:before{content:"PINNED";display:block;font-size:11px;font-weight:700;color:#f2c14e}
main{flex:1;overflow-y:auto;padding:8px 16px;overflow-wrap:anywhere}
.m{padding:3px 0}.m.me{background:#1b2a3d;margin:0 -16px;padding:3px 16px;box-shadow:inset 4px 0 #5cb0ff}.m time{color:#5d6679;font-size:12px;margin-right:6px}
.m .n{font-weight:700;color:#dcdcdc;cursor:pointer;position:relative}.marks{display:inline-flex;vertical-align:middle}.flair{background-repeat:no-repeat;margin-right:4px}.m .sub{color:#5cb0ff}.m .mod{color:#f2c14e}.green{color:#8bc34a}.quiet{color:#98a2b6}
.special{background:#222836;border-left:4px solid #f2c14e;border-radius:6px;padding:6px 10px;margin:4px 0;font-weight:600}.x{color:#f2c14e;font-weight:700}
.emote{position:relative;display:inline-block;background-repeat:no-repeat;vertical-align:middle;overflow:hidden;font-size:0}
a{color:#5cb0ff}footer{position:relative;padding:8px 12px calc(8px + env(safe-area-inset-bottom));border-top:1px solid #222836}
input,button{font:inherit;color:inherit;background:#171b25;border:1px solid #2f3747;border-radius:12px;padding:12px}
input{width:100%;min-width:0}button{background:#5cb0ff;color:#0b0d12;font-weight:700;border:0;cursor:pointer}
form{display:flex;gap:8px}#login,#pairform{flex-direction:column}#login p{margin:0;color:#98a2b6}
#emotes{background:#222836;color:#e9edf5}.note{color:#f2c14e;margin:4px 0}
#ideas{display:flex;gap:6px;overflow-x:auto;scrollbar-width:thin}#ideas:not(:empty){padding-bottom:8px}#ideas button{flex:none}#ideas button,#picker button{background:#222836;color:#e9edf5;font-weight:400;padding:6px 10px;white-space:nowrap;position:relative;overflow:hidden}
#picker{display:flex;flex-wrap:wrap;gap:6px;max-height:35vh;overflow:auto;padding-bottom:8px}
#newest{position:absolute;left:50%;transform:translateX(-50%);bottom:calc(100% + 10px);border-radius:24px;padding:8px 18px}
)PAGE";

static const char PAGE_JS[] = R"PAGE('use strict';
const $ = id => document.getElementById(id), list = $('list');
let run = '', rev = 0, me = '', emotes = new Set(), rows = new Map(), nicks = new Map(), sent = '', timer = 0, stick = true, busy = false, assets = false, shownFor = '', here = new Map(), asked = 0;
const make = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };
const post = (to, values) => fetch(to, {method: 'POST', headers: {'X-DGG': '1', 'Content-Type': 'application/x-www-form-urlencoded'}, body: new URLSearchParams(values)});
const emote = name => { const e = make('span', '', name); e.classList.add('emote', name); e.title = name; return e; };

function words(to, text) {
    for (const part of text.split(/(\s+)/)) {
        if (emotes.has(part)) to.append(emote(part));
        else if (/^https?:\/\/[^\s]+$/i.test(part)) {
            const a = make('a', '', part); a.href = part; a.target = '_blank'; a.rel = 'noopener noreferrer'; to.append(a);
        } else to.append(part);
    }
}
function draw(m) {
    const row = make('div', 'm');
    if (m.k === 1) { row.classList.add('quiet'); words(row, m.t); return row; }
    if (m.k === 2) { row.classList.add('special'); words(row, m.t); return row; }
    if (m.w) row.append(make('time', '', new Date(m.w).toLocaleTimeString([], {hour: '2-digit', minute: '2-digit'})));
    if (shownFor && m.n !== shownFor && m.t.toLowerCase().split(/[^a-z0-9_]+/).includes(shownFor.toLowerCase())) row.classList.add('me');
    if (m.c > 1) { words(row, m.t + ' '); row.append(make('span', 'x', 'x' + m.c)); return row; }
    const name = make('span', 'n' + (m.m ? ' mod' : m.s ? ' sub' : ''), m.n), marks = make('span', 'marks');
    // The site's own styles give the colours and badges.
    for (const f of m.f) if (/^[a-z0-9_]+$/i.test(f)) { marks.append(make('i', 'flair ' + f)); name.classList.add('user', f); }
    name.onclick = () => insert(m.n + ' ', true);
    row.append(marks, name, m.a ? ' ' : ': ');
    const body = make('span', m.t === '<message removed>' ? 'quiet' : m.g ? 'green' : '');
    words(body, m.t); row.append(body);
    nicks.delete(m.n); nicks.set(m.n, 1);
    return row;
}
const low = () => list.scrollHeight - list.scrollTop - list.clientHeight < 60;
const bottom = () => { stick = true; list.scrollTop = list.scrollHeight; $('newest').hidden = true; };
function note(text) { $('note').textContent = text; $('note').hidden = !text; }

async function turn() {
    clearTimeout(timer);
    if (busy) return;
    busy = true;
    let wait = document.hidden ? 5000 : 1000;
    try {
        const answer = await fetch('/chat?after=' + rev + '&run=' + run);
        if (answer.status === 401) { $('pair').hidden = false; $('app').hidden = true; busy = false; return; }
        const d = await answer.json();
        $('pair').hidden = true; $('app').hidden = false;
        // With the emotes in hand, everything is drawn again from the start.
        if (!assets && await loadAssets()) { busy = false; return turn(); }
        if (d.run !== run) { run = d.run; rows.clear(); list.replaceChildren(); }
        me = d.me;
        // Older messages with your name were drawn before it was known. While chat reconnects it is empty, but hasn't changed.
        if (d.me !== shownFor && (d.me || d.login === 0 || d.login === 3)) { shownFor = d.me; if (rev) { rev = 0; run = ''; busy = false; return turn(); } }
        for (const m of d.messages) {
            const row = draw(m), old = rows.get(m.id);
            if (old) old.replaceWith(row); else list.append(row);
            rows.set(m.id, row);
        }
        while (rows.size > 300) { const [id, row] = rows.entries().next().value; row.remove(); rows.delete(id); }
        rev = d.rev;
        if (!stick && d.messages.length) $('newest').hidden = false;
        $('people').textContent = d.connected ? d.people.toLocaleString() + ' people' : 'Connecting...';
        const pin = JSON.stringify(d.pinned) + emotes.size;
        if ($('pinned').dataset.was !== pin) {
            $('pinned').dataset.was = pin; $('pinned').hidden = !d.pinned; $('pinned').replaceChildren();
            if (d.pinned) { $('pinned').append(make('b', '', d.pinned.n + ': ')); words($('pinned'), d.pinned.t); }
        }
        $('write').hidden = !me; $('login').hidden = !!me;
        $('text').placeholder = me ? 'Chat as ' + me : '';
        if (d.trouble) { note(d.trouble); if (sent && d.said === sent && !$('text').value) $('text').value = sent; sent = ''; }
        else if (d.login === 1) note('Checking the key...');
        else if (d.login === 3) note("DGG didn't accept that key.");
        else if ($('note').textContent) note('');
        if (stick) bottom();
    } catch (e) { $('people').textContent = 'DGG is closed on the PS5'; wait = 4000; }
    busy = false;
    timer = setTimeout(turn, wait);
}
async function loadAssets() {
    try {
        const d = await (await fetch('/emotes')).json();
        if (!d.emotes.length) return false;
        emotes = new Set(d.emotes); assets = true;
        rev = 0; run = '';
        return true;
    } catch (e) { return false; }
}
function insert(word, start) {
    const box = $('text');
    if (!me) return;
    if (start) box.value = box.value ? box.value.replace(/\s*$/, ' ') + word : word;
    else box.value = box.value.replace(/\S*$/, '') + word;
    box.focus(); ideas();
}
/** Everyone in chat, asked for while writing and at most twice a minute. */
async function whoIsHere() {
    if (Date.now() - asked < 30000) return;
    asked = Date.now();
    try {
        const answer = await fetch('/people');
        if (answer.ok) { here = new Map((await answer.json()).map(n => [n.toLowerCase(), n])); ideas(); }
    } catch (e) { asked = 0; }
}
function ideas() {
    if ($('text').value) whoIsHere();
    const last = ($('text').value.match(/\S+$/) || [''])[0], bare = last.replace(/^@/, '').toLowerCase(), found = [];
    if (bare.length > 1 || last === '@') {
        // Whoever spoke last comes first, then everyone else in chat.
        const spoke = [...nicks.keys()].reverse().filter(n => !here.size || here.has(n.toLowerCase())), known = new Set(spoke.map(n => n.toLowerCase()));
        const names = [...spoke, ...[...here].filter(p => !known.has(p[0])).map(p => p[1])].filter(n => n !== me);
        const pick = (from, begins, most) => { for (const w of from) {
            if (most < 1 || found.length >= 12) break;
            const at = w.toLowerCase().indexOf(bare);
            if ((begins ? at === 0 : at > 0) && w !== last && !found.includes(w)) { found.push(w); most--; }
        } };
        const some = last[0] === '@' ? [] : emotes;
        pick(some, true, 3); pick(names, true, 3); pick(some, true, 12); pick(names, true, 12); pick(some, false, 12); pick(names, false, 12);
    }
    $('ideas').replaceChildren(...found.map(w => {
        const b = make('button'); b.type = 'button';
        const face = emotes.has(w) && last[0] !== '@';
        if (face) b.append(emote(w), ' ');
        b.append(face ? w : '@' + w); b.onclick = () => insert(w + ' '); return b;
    }));
}
$('text').oninput = ideas;
$('text').onkeydown = e => { const first = $('ideas').firstChild; if (e.key === 'Tab' && first) { e.preventDefault(); first.click(); } };
$('emotes').onclick = () => {
    const p = $('picker'); p.hidden = !p.hidden;
    if (!p.hidden && !p.firstChild) for (const w of emotes) { const b = make('button'); b.type = 'button'; b.title = w; b.append(emote(w)); b.onclick = () => insert(w + ' ', true); p.append(b); }
};
$('newest').onclick = bottom;
list.onscroll = () => { stick = low(); if (stick) $('newest').hidden = true; };
// Opening the keyboard or loading emotes must not lose the newest message.
new ResizeObserver(() => { if (stick) bottom(); }).observe(list);
$('write').onsubmit = async e => {
    e.preventDefault();
    const text = $('text').value.trim();
    if (!text) return;
    try {
        const answer = await post('/say', {text});
        if (!answer.ok) { note(await answer.text()); return; }
        sent = text; $('text').value = ''; $('picker').hidden = true; ideas(); bottom();
        setTimeout(turn, 300);
    } catch (e) { note("Couldn't reach the PS5. Is DGG open?"); }
};
$('login').onsubmit = async e => { e.preventDefault(); const key = $('key').value; $('key').value = ''; const a = await post('/key', {key}); note(a.ok ? 'Checking the key...' : await a.text()); };
$('pairform').onsubmit = async e => {
    e.preventDefault();
    try {
        const a = await post('/pair', {code: $('code').value.replace(/\s/g, '')});
        $('code').value = ''; $('pairnote').textContent = a.ok ? '' : await a.text();
        if (a.ok) turn();
    } catch (e) { $('pairnote').textContent = "Couldn't reach the PS5. Is DGG open?"; }
};
document.onvisibilitychange = () => { if (!document.hidden) turn(); };
turn();
)PAGE";
