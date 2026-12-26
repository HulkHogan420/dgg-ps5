// The login page for the user's phone or laptop, where a long key is easier to paste than on the TV.
#pragma once

static const char PAGE_HTML[] = R"PAGE(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>Log in to DGG on PS5</title>
<link rel=stylesheet href=/app.css>
<h1>DGG on PS5</h1>
<form id=pair hidden><p>Type the code that the TV shows.</p><input id=code inputmode=numeric autocomplete=off maxlength=7 placeholder=Code><button>Continue</button></form>
<form id=login hidden><p>Paste a login key from the Developer page of your destiny.gg profile.</p><input id=key type=password autocomplete=off autocapitalize=off><button>Log in</button></form>
<p id=note hidden></p>
<script src=/app.js></script></html>)PAGE";

static const char PAGE_CSS[] = R"PAGE(*{box-sizing:border-box}[hidden]{display:none!important}html{color-scheme:dark}
body{background:#0b0d12;color:#e9edf5;font:16px/1.45 system-ui,sans-serif;max-width:440px;margin:auto;padding:24px}
form{display:flex;flex-direction:column;gap:8px}form p{margin:0}#note{color:#f2c14e}
input,button{font:inherit;color:inherit;background:#171b25;border:1px solid #2f3747;border-radius:12px;padding:12px;width:100%}
button{background:#5cb0ff;color:#0b0d12;font-weight:700;border:0;cursor:pointer}
)PAGE";

static const char PAGE_JS[] = R"PAGE('use strict';
const $ = id => document.getElementById(id);
const post = (to, values) => fetch(to, {method: 'POST', headers: {'X-DGG': '1', 'Content-Type': 'application/x-www-form-urlencoded'}, body: new URLSearchParams(values)});
const show = (form, note) => { for (const id of ['pair', 'login']) $(id).hidden = id !== form; $('note').textContent = note; $('note').hidden = !note; };
const GONE = "Couldn't reach the PS5. Open the login screen on the TV again.";
/** How the login is going, asked again while the key is being checked. */
async function state() {
    try {
        const answer = await fetch('/state');
        if (answer.status === 401) return show('pair', '');
        const how = await answer.text();
        if (how === 'in') show('', "You're logged in. You can close this page.");
        else if (how === 'checking') { show('', 'Checking the key...'); setTimeout(state, 700); }
        else show('login', how === 'refused' ? "DGG didn't accept that key." : '');
    } catch (e) { show('', GONE); }
}
$('pair').onsubmit = async e => {
    e.preventDefault();
    try {
        const a = await post('/pair', {code: $('code').value.replace(/\s/g, '')});
        $('code').value = '';
        if (a.ok) state(); else show('pair', await a.text());
    } catch (e) { show('pair', GONE); }
};
$('login').onsubmit = async e => {
    e.preventDefault();
    const key = $('key').value;
    $('key').value = '';
    try {
        const a = await post('/key', {key});
        if (!a.ok) return show('login', await a.text());
        show('', 'Checking the key...');
        setTimeout(state, 700);
    } catch (e) { show('login', GONE); }
};
state();
)PAGE";
