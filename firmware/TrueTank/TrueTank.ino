// True Tank - Team OffGrid
//
// The two copper plates of the probe are the timing capacitor of an NE555 astable.
// When the probe goes into a liquid with a higher dielectric constant the capacitance
// goes up and the 555 frequency goes down. The ESP32 counts that frequency, compares it
// with the frequency it saw in air at power-on, and shows the result on the LCD and on a
// dashboard served over its own Wi-Fi (http://192.168.4.1).

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <OneWire.h>
#include <DallasTemperature.h>

// ---------- Pins ----------
const int NE555_OUTPUT_PIN = 4;    // 555 pin 3, through a 5V -> 3.3V divider
const int TEMP_SENSOR_PIN  = 27;   // DS18B20 data, 4.7k pull-up to 3.3V
const int LCD_SDA_PIN      = 21;
const int LCD_SCL_PIN      = 22;

// ---------- Wi-Fi ----------
const char* WIFI_NAME     = "TrueTank_v2";
const char* WIFI_PASSWORD = "12345678";   // needs to be at least 8 characters

// ---------- Thresholds ----------
// How far the frequency has dropped below the air reading (in Hz).
// Dip the probe in each test liquid, note the "D:" value on the LCD,
// and put each limit halfway between two neighbouring liquids.
const float AIR_LIMIT_HZ    = 800;     // drop below this          -> Air / Dry
const float PETROL_LIMIT_HZ = 4500;    // between air and this     -> Pure Petrol
const float E20_LIMIT_HZ    = 12000;   // between petrol and this  -> E20 Blend
                                       // anything bigger          -> Water Detected

// ---------- Timing ----------
const int SAMPLES_PER_READING     = 5;     // we take the median of these
const int SAMPLE_WINDOW_MS        = 20;    // how long each sample counts pulses
const int AIR_READINGS            = 10;    // averaged to get the air baseline
const unsigned long READ_EVERY_MS = 400;
const unsigned long TEMP_EVERY_MS = 1000;
const float SMOOTHING             = 0.2;   // weight of a new reading
const float IGNORE_CHANGE_HZ      = 25;    // smaller changes are treated as noise

WebServer webServer(80);
LiquidCrystal_I2C lcd(0x27, 16, 2);
OneWire oneWireBus(TEMP_SENSOR_PIN);
DallasTemperature tempSensor(&oneWireBus);

volatile uint32_t pulseCount = 0;
float frequencyHz   = 0;        // smoothed reading
float airBaselineHz = 0;        // reading with the probe dry
float fuelTempC     = NAN;      // stays NAN if the DS18B20 isn't connected
String fuelStatus   = "Calibrating";

const char DASHBOARD_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>True Tank v2.0</title>
<style>
:root {
  color-scheme: dark;
  --bg: #0a0e12; --card: #11181e; --card-dark: #0c1217; --text: #e3e9ee; --muted: #8a97a3;
  --border: #222d36; --brand: #f5a524; --good: #22c55e; --bad: #ef4444;
  --status-color: #64748b;
  --sans: Bahnschrift, "Segoe UI", Roboto, system-ui, sans-serif;
  --mono: Consolas, "SF Mono", Menlo, monospace;
  --ease: cubic-bezier(.22, 1, .36, 1);
}
* { box-sizing: border-box }
html, body { margin: 0 }
body { background: var(--bg); color: var(--text); font: 15px/1.5 var(--sans); min-height: 100vh; overflow-x: hidden }

/* grid pattern and a coloured glow behind everything */
.background { position: fixed; inset: 0; z-index: -1; pointer-events: none;
  background-image: linear-gradient(rgba(255,255,255,.03) 1px, transparent 1px), linear-gradient(90deg, rgba(255,255,255,.03) 1px, transparent 1px);
  background-size: 32px 32px }
.background .glow { position: absolute; left: -10vmax; top: -18vmax; width: 60vmax; height: 50vmax; border-radius: 50%;
  background: var(--status-color); opacity: .16; filter: blur(80px); transition: background 1s; animation: drift 20s ease-in-out infinite alternate }
@keyframes drift { to { transform: translate(14vmax, 10vmax) scale(1.1) } }

/* header */
header { position: sticky; top: 0; z-index: 5; background: rgba(10,14,18,.8); backdrop-filter: blur(12px); -webkit-backdrop-filter: blur(12px); border-bottom: 1px solid var(--border) }
.header-row { max-width: 1180px; margin: 0 auto; padding: 12px 16px; display: flex; flex-wrap: wrap; gap: 10px 18px; align-items: center }
.brand { display: flex; align-items: center; gap: 12px; margin-right: auto }
.brand b { display: block; font-size: 23px; letter-spacing: .12em; line-height: 1 }
.brand b span { color: var(--brand) }
.brand b em { font-style: normal; font-size: 13px; letter-spacing: .05em; color: var(--muted); margin-left: 4px; font-family: var(--mono) }
.brand small { display: block; font-size: 11px; letter-spacing: .16em; text-transform: uppercase; color: var(--muted); margin-top: 4px }
.logo { width: 32px; height: 38px; flex: none }
.logo-tank { fill: none; stroke: var(--text); stroke-width: 2 }
.logo-plate { stroke: var(--brand); stroke-width: 2; stroke-linecap: round }
.liquid-fill { fill: var(--status-color); transition: fill .8s }
.logo-wave { animation: logo-wave 2.6s linear infinite }
@keyframes logo-wave { to { transform: translateX(-20px) } }

/* demo mode switch */
.switch { display: flex; align-items: center; gap: 9px; cursor: pointer; font-size: 14px; color: var(--muted); user-select: none }
.switch input { position: absolute; opacity: 0; width: 1px; height: 1px }
.switch-track { width: 42px; height: 24px; border-radius: 99px; background: #1b252d; border: 1px solid var(--border); position: relative; transition: background .3s }
.switch-track:after { content: ""; position: absolute; left: 3px; top: 3px; width: 16px; height: 16px; border-radius: 50%; background: var(--muted); transition: transform .35s var(--ease), background .3s }
.switch input:checked + .switch-track { background: color-mix(in srgb, var(--brand) 35%, #1b252d) }
.switch input:checked + .switch-track:after { transform: translateX(18px); background: var(--brand) }
.switch input:focus-visible + .switch-track { outline: 2px solid var(--brand); outline-offset: 2px }

/* connection status */
.pill { display: inline-flex; align-items: center; gap: 8px; padding: 6px 12px; border-radius: 99px; font-size: 13px; font-weight: 600; white-space: nowrap; border: 1px solid }
.pill i { width: 9px; height: 9px; border-radius: 50%; background: currentColor; animation: pulse 1.4s infinite }
.pill.ok { color: var(--good); background: rgba(34,197,94,.1); border-color: rgba(34,197,94,.35) }
.pill.bad { color: var(--bad); background: rgba(239,68,68,.1); border-color: rgba(239,68,68,.4) }
.pill.bad i { animation: blink 1s steps(2) infinite }
.pill.demo { color: var(--brand); background: rgba(245,165,36,.1); border-color: rgba(245,165,36,.4) }
@keyframes pulse { 0% { box-shadow: 0 0 0 0 currentColor } 70%, 100% { box-shadow: 0 0 0 7px transparent } }
@keyframes blink { 50% { opacity: .25 } }

/* layout */
main { max-width: 1180px; margin: 0 auto; padding: 16px; display: grid; gap: 16px; grid-template-columns: repeat(12, minmax(0, 1fr)) }
.card { grid-column: span 12; background: var(--card); border: 1px solid var(--border); border-radius: 18px; padding: 18px; min-width: 0;
  animation: rise .7s var(--ease) both; animation-delay: calc(var(--order, 0) * 70ms) }
@keyframes rise { from { opacity: 0; transform: translateY(20px) } }
.card h2 { margin: 0 0 12px; font-size: 12px; letter-spacing: .16em; text-transform: uppercase; color: var(--muted); font-weight: 600 }
.third { grid-column: span 4 }
.wide { grid-column: span 7 }
.narrow { grid-column: span 5 }
@media (max-width: 900px) { .third, .wide, .narrow { grid-column: span 12 } }
.stale .live { opacity: .5; filter: saturate(.4); transition: opacity .4s, filter .4s }

/* water alarm */
.alarm { grid-column: span 12; display: none; align-items: center; gap: 12px; padding: 14px 18px; border-radius: 14px; background: rgba(239,68,68,.16);
  border: 1px solid var(--bad); color: #fecaca; font-weight: 600; animation: alarm 1.2s ease-in-out infinite }
.alarm.on { display: flex }
.alarm b { font-size: 22px; line-height: 1 }
@keyframes alarm { 50% { background: rgba(239,68,68,.34); box-shadow: 0 0 28px rgba(239,68,68,.45) } }

/* main status card */
.status-card { display: grid; grid-template-columns: 140px minmax(0, 1fr); gap: 20px 28px; align-items: center; padding: 24px 28px;
  background: linear-gradient(120deg, color-mix(in srgb, var(--status-color) 16%, transparent), transparent 60%), var(--card);
  border-color: color-mix(in srgb, var(--status-color) 45%, var(--border)); transition: border-color .8s }
@media (max-width: 560px) { .status-card { grid-template-columns: 1fr; justify-items: center; text-align: center; padding: 20px } .status-card .row { justify-content: center } }
.status-label { font-size: 12px; letter-spacing: .2em; text-transform: uppercase; color: var(--status-color); font-weight: 700; margin-bottom: 6px; transition: color .8s }
#status-text { display: block; font-size: clamp(34px, 7vw, 64px); font-weight: 700; line-height: 1; letter-spacing: .02em; text-transform: uppercase;
  color: var(--status-color); transition: color .8s; word-break: break-word; text-shadow: 0 0 30px color-mix(in srgb, var(--status-color) 40%, transparent) }
#status-text.swap { animation: swap .55s var(--ease) }
@keyframes swap { from { opacity: .2; transform: translateY(12px); filter: blur(6px) } }
#status-description { color: var(--muted); margin: 10px 0 0 }
.row { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-top: 12px }
.tag { font-size: 12px; padding: 4px 10px; border-radius: 99px; background: #19232b; color: var(--muted); font-family: var(--mono) }

/* tank drawing */
.tank { width: 140px; height: 186px }
.tank-glass { fill: none; stroke: var(--muted); stroke-width: 2.5; opacity: .6 }
.tank-plate { stroke: #c27a3e; stroke-width: 4; stroke-linecap: round }
#liquid { transition: transform 1.3s var(--ease); transform: translateY(150px) }
.wave-front { animation: wave 3s linear infinite }
.wave-back { animation: wave 5s linear infinite reverse; opacity: .45 }
@keyframes wave { to { transform: translateX(-60px) } }
.bubble { fill: #fff; opacity: 0; animation: bubble 3.4s ease-in infinite }
.bubble:nth-of-type(2) { animation-delay: 1.2s }
.bubble:nth-of-type(3) { animation-delay: 2.2s }
@keyframes bubble { 15% { opacity: .6 } to { transform: translateY(-110px); opacity: 0 } }
.dry .bubble { display: none }

/* number cards */
.label { font-size: 13px; color: var(--muted) }
.value { font-family: var(--mono); font-size: 34px; font-weight: 700; line-height: 1.15; margin: 4px 0 2px; font-variant-numeric: tabular-nums }
.value small { font-size: 15px; color: var(--muted); font-weight: 500; margin-left: 4px }
.index-track { height: 12px; border-radius: 99px; background: #19232b; overflow: hidden; margin: 10px 0 6px; position: relative }
#index-bar { position: absolute; inset: 0 auto 0 0; width: 0; border-radius: 99px; background: linear-gradient(90deg, #10b981, #f59e0b 55%, #ef4444);
  background-size: var(--bar-width, 100%) 100%; transition: width .8s var(--ease) }
.scale { display: flex; justify-content: space-between; font-size: 11px; color: var(--muted) }
canvas { display: block; width: 100%; height: 260px }

/* calibration card */
.btn { font: inherit; font-weight: 600; cursor: pointer; border-radius: 10px; padding: 9px 16px; border: 1px solid var(--border); background: #19232b; color: var(--text);
  transition: transform .18s var(--ease), box-shadow .2s }
.btn:hover { transform: translateY(-2px); box-shadow: 0 8px 18px rgba(0,0,0,.4) }
.btn:active { transform: scale(.96) }
.btn.primary { background: var(--brand); color: #1c1200; border-color: transparent }
.baseline-boxes { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; margin: 12px 0 }
.box { background: var(--card-dark); border: 1px solid var(--border); border-radius: 12px; padding: 10px 12px }
.box .value { font-size: 22px }
table { width: 100%; border-collapse: collapse; font-size: 14px }
th, td { text-align: left; padding: 8px 6px; border-bottom: 1px solid var(--border) }
th { font-size: 12px; color: var(--muted); font-weight: 600 }
td.mono { font-family: var(--mono) }
tbody tr:first-child { animation: slide-in .4s var(--ease) }
@keyframes slide-in { from { opacity: 0; transform: translateX(-8px) } }
.dot { display: inline-block; width: 9px; height: 9px; border-radius: 50%; margin-right: 7px }

footer { max-width: 1180px; margin: 0 auto; padding: 16px 16px 30px; color: var(--muted); font-size: 13px; display: flex; flex-wrap: wrap; justify-content: space-between; gap: 6px }
#toast { position: fixed; left: 50%; bottom: 22px; transform: translate(-50%, 90px); opacity: 0; background: var(--text); color: var(--bg); padding: 10px 16px;
  border-radius: 12px; font-size: 14px; transition: transform .4s var(--ease), opacity .3s; max-width: calc(100% - 32px) }
#toast.show { transform: translate(-50%, 0); opacity: 1 }
@media (prefers-reduced-motion: reduce) { *, *:before, *:after { animation: none !important; transition: none !important } }
</style>
</head>
<body>
<div class="background"><div class="glow"></div></div>

<header><div class="header-row">
  <div class="brand">
    <svg class="logo" viewBox="0 0 34 40" aria-hidden="true">
      <defs><clipPath id="logo-clip"><rect x="3" y="7" width="28" height="30" rx="6"/></clipPath></defs>
      <g clip-path="url(#logo-clip)"><path class="liquid-fill logo-wave" d="M0 21Q5 18 10 21T20 21T30 21T40 21T50 21T60 21V40H0Z"/></g>
      <rect class="logo-tank" x="3" y="7" width="28" height="30" rx="6"/>
      <line class="logo-plate" x1="13" y1="2" x2="13" y2="31"/><line class="logo-plate" x1="21" y1="2" x2="21" y2="31"/>
    </svg>
    <div><b>TRUE <span>TANK</span><em>v2.0</em></b><small>Fuel quality &amp; ethanol blend analyzer</small></div>
  </div>
  <label class="switch"><input type="checkbox" id="demo-toggle"><span class="switch-track"></span>Demo Simulation Mode</label>
  <span class="pill bad" id="connection-pill" role="status"><i></i><span id="connection-text">Disconnected / Reconnecting...</span></span>
</div></header>

<main id="main">
  <div class="alarm" id="alarm" role="alert"><b>⚠️</b><span>WATER DETECTED. Do not use this fuel. Drain the tank and inspect it before refuelling.</span></div>

  <section class="card status-card live" style="--order:0" aria-live="polite">
    <svg class="tank dry" id="tank" viewBox="0 0 120 170" aria-hidden="true">
      <defs><clipPath id="tank-clip"><rect x="12" y="14" width="96" height="148" rx="16"/></clipPath></defs>
      <g clip-path="url(#tank-clip)"><g id="liquid">
        <path class="liquid-fill wave-back" d="M0 14Q15 4 30 14T60 14T90 14T120 14T150 14T180 14T210 14V220H0Z"/>
        <path class="liquid-fill wave-front" d="M0 18Q15 10 30 18T60 18T90 18T120 18T150 18T180 18T210 18V220H0Z"/>
        <circle class="bubble" cx="40" cy="140" r="3"/><circle class="bubble" cx="66" cy="150" r="2.2"/><circle class="bubble" cx="84" cy="135" r="2.6"/>
      </g></g>
      <rect class="tank-glass" x="12" y="14" width="96" height="148" rx="16"/>
      <line class="tank-plate" x1="50" y1="2" x2="50" y2="138"/><line class="tank-plate" x1="70" y1="2" x2="70" y2="138"/>
    </svg>
    <div>
      <div class="status-label">Fuel status</div>
      <span id="status-text">Waiting…</span>
      <p id="status-description">Waiting for the first reading from the ESP32.</p>
      <div class="row" id="tags"></div>
    </div>
  </section>

  <section class="card third live" style="--order:1">
    <div class="label">Capacitance frequency</div>
    <div class="value"><span id="frequency">--</span><small>Hz</small></div>
    <div class="label">NE555 output, counted by the ESP32</div>
  </section>
  <section class="card third live" style="--order:2">
    <div class="label">Fuel temperature</div>
    <div class="value"><span id="temperature">--</span><small>°C</small></div>
    <div class="label">Probe temperature sensor</div>
  </section>
  <section class="card third live" style="--order:3">
    <div class="label">Ethanol / contamination index (estimated)</div>
    <div class="value"><span id="index-value">--</span><small>%</small></div>
    <div class="index-track"><i id="index-bar"></i></div>
    <div class="scale"><span>Pure</span><span>E20 range</span><span>Water</span></div>
    <div class="label" id="index-note" style="margin-top:6px">Set the air baseline to enable</div>
  </section>

  <section class="card wide live" style="--order:4">
    <h2>Frequency, last 40 readings</h2>
    <canvas id="chart" aria-label="Line chart of the last 40 frequency readings"></canvas>
  </section>

  <section class="card narrow" style="--order:5">
    <h2>Calibration / tare</h2>
    <div class="label">Hold the clean, dry probe in air, then press <b>Set Air Baseline</b>. Each liquid you dip is then shown as a drop from that baseline.</div>
    <div class="baseline-boxes">
      <div class="box"><div class="label">Air baseline</div><div class="value" id="baseline-value">--</div></div>
      <div class="box"><div class="label">Drop now</div><div class="value" id="drop-value">--</div></div>
    </div>
    <div class="row" style="margin-top:0">
      <button class="btn primary" id="set-baseline">Set Air Baseline</button>
      <button class="btn" id="clear-baseline">Clear</button>
    </div>
    <table style="margin-top:14px">
      <thead><tr><th>Time</th><th>Sample</th><th>Hz</th><th>Drop</th></tr></thead>
      <tbody id="sample-rows"><tr><td colspan="4" class="label">Dipped samples appear here.</td></tr></tbody>
    </table>
  </section>
</main>

<footer><span><b>TRUE TANK v2.0</b> · ESP32 + NE555 capacitive probe</span><span>Runs offline from the ESP32</span></footer>
<div id="toast" role="status"></div>

<script>
(function () {
  'use strict';

  var POLL_INTERVAL_MS = 500;
  var REQUEST_TIMEOUT_MS = 1500;
  var CHART_POINTS = 40;
  var DEMO_BASELINE_HZ = 7600;

  // The contamination index goes from 0 at this % drop (clean petrol) to 100 (water)
  var PETROL_DROP_PERCENT = 45;
  var WATER_DROP_PERCENT = 90;

  var FUEL_TYPES = {
    air:    { color: '#64748b', description: 'Probe is in open air or the tank is dry.' },
    petrol: { color: '#10b981', description: 'Clean petrol. Safe to use.' },
    e20:    { color: '#f59e0b', description: 'Petrol blended with about 20% ethanol. Check that the vehicle supports E20.' },
    water:  { color: '#ef4444', description: 'Water contamination detected. Do not use this fuel.' },
    other:  { color: '#38bdf8', description: 'Status reported by the ESP32.' }
  };

  var reduceMotion = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  function byId(id) {
    return document.getElementById(id);
  }

  // Map the status text from the ESP32 to one of the FUEL_TYPES
  function getFuelType(status) {
    var text = String(status || '').toLowerCase();
    if (/water/.test(text)) return 'water';
    if (/e\s?20|ethanol|blend/.test(text)) return 'e20';
    if (/petrol|gasoline/.test(text)) return 'petrol';
    if (/air|dry/.test(text)) return 'air';
    return 'other';
  }

  // localStorage throws in some private browsing modes, so don't let that break the page
  function loadSetting(key) {
    try { return localStorage.getItem(key); } catch (e) { return null; }
  }
  function saveSetting(key, value) {
    try {
      if (value === null) localStorage.removeItem(key);
      else localStorage.setItem(key, value);
    } catch (e) {}
  }

  var state = {
    demoMode: false,
    failedRequests: 0,
    waitingForReply: false,
    history: [],          // last CHART_POINTS frequencies for the chart
    lastUpdate: 0,        // when the last reading came in (for the chart animation)
    lastFrequency: null,
    fuelType: '',
    status: '',
    baseline: null,
    samples: [],          // rows of the samples table, newest first
    currentSample: null,
    candidateStatus: '',
    candidateCount: 0
  };

  function baselineKey() {
    return state.demoMode ? 'truetank.baseline.demo' : 'truetank.baseline';
  }

  function loadBaseline() {
    var saved = parseFloat(loadSetting(baselineKey()));
    if (saved > 0) state.baseline = saved;
    else state.baseline = state.demoMode ? DEMO_BASELINE_HZ : null;
    showBaseline();
  }

  function showBaseline() {
    byId('baseline-value').textContent = state.baseline ? Math.round(state.baseline) + ' Hz' : 'Not set';
  }

  var toastTimer = null;
  function showToast(message) {
    var toast = byId('toast');
    toast.textContent = message;
    toast.classList.add('show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(function () { toast.classList.remove('show'); }, 2600);
  }

  // Roll a number to its new value instead of jumping
  function animateNumber(element, target, decimals) {
    if (target == null || !isFinite(target)) {
      element.shownValue = null;
      element.textContent = '--';
      return;
    }
    var start = element.shownValue == null ? target : element.shownValue;
    element.shownValue = target;
    if (reduceMotion || start === target) {
      element.textContent = target.toFixed(decimals);
      return;
    }
    var startTime = performance.now();
    cancelAnimationFrame(element.animationId);
    function step(now) {
      var progress = Math.min(1, (now - startTime) / 400);
      var eased = 1 - Math.pow(1 - progress, 3);
      element.textContent = (start + (target - start) * eased).toFixed(decimals);
      if (progress < 1) element.animationId = requestAnimationFrame(step);
    }
    step(startTime);
  }

  function setConnection(connected) {
    var pill = byId('connection-pill');
    var text = byId('connection-text');
    if (state.demoMode) {
      pill.className = 'pill demo';
      text.textContent = 'Demo simulation';
    } else if (connected) {
      pill.className = 'pill ok';
      text.textContent = 'Connected';
    } else {
      pill.className = 'pill bad';
      text.textContent = 'Disconnected / Reconnecting...';
    }
    // fade out the old numbers while the ESP32 isn't answering
    byId('main').classList.toggle('stale', !connected && !state.demoMode && state.lastFrequency != null);
  }

  function fetchReading() {
    if (state.demoMode) return Promise.resolve(nextDemoReading());

    var controller = new AbortController();
    var timer = setTimeout(function () { controller.abort(); }, REQUEST_TIMEOUT_MS);
    return fetch('/data', { cache: 'no-store', signal: controller.signal }).then(
      function (response) {
        clearTimeout(timer);
        if (!response.ok) throw new Error('HTTP ' + response.status);
        return response.json();
      },
      function (error) {
        clearTimeout(timer);
        throw error;
      }
    );
  }

  function poll() {
    if (state.waitingForReply) return;
    state.waitingForReply = true;

    fetchReading()
      .then(function (data) {
        var frequency = Number(data && data.freq);
        if (!isFinite(frequency)) throw new Error('bad data');
        state.failedRequests = 0;
        setConnection(true);
        var temperature = data.temp == null ? null : Number(data.temp);
        showReading(frequency, temperature, String(data.status || 'Unknown'));
      })
      .catch(function () {
        state.failedRequests++;
        if (state.failedRequests >= 2 || state.lastFrequency == null) setConnection(false);
      })
      .then(function () {
        state.waitingForReply = false;
      });
  }

  // ---------- Demo mode: fake readings that go through each liquid ----------
  var DEMO_STEPS = [
    { status: 'Air / Dry',      frequency: 7600 },
    { status: 'Pure Petrol',    frequency: 3825 },
    { status: 'Air / Dry',      frequency: 7600 },
    { status: 'E20 Blend',      frequency: 2600 },
    { status: 'Air / Dry',      frequency: 7600 },
    { status: 'Water Detected', frequency: 700 }
  ];
  var DEMO_STEP_MS = 6000;
  var demo = {};

  function resetDemo() {
    demo = { step: 0, stepStart: 0, frequency: DEMO_BASELINE_HZ, temperature: 27.6 };
  }

  function nextDemoReading() {
    var now = Date.now();
    if (!demo.stepStart) demo.stepStart = now;
    if (now - demo.stepStart > DEMO_STEP_MS) {
      demo.step = (demo.step + 1) % DEMO_STEPS.length;
      demo.stepStart = now;
    }

    var target = DEMO_STEPS[demo.step].frequency;
    demo.frequency += (target - demo.frequency) * 0.6;

    var status;
    if (demo.frequency > 6000) status = 'Air / Dry';
    else if (demo.frequency > 3200) status = 'Pure Petrol';
    else if (demo.frequency > 1700) status = 'E20 Blend';
    else status = 'Water Detected';

    demo.temperature += (28.4 - demo.temperature) * 0.05 + (Math.random() - 0.5) * 0.1;
    var noise = 1 + (Math.random() - 0.5) * 0.006;

    return {
      freq: Math.round(demo.frequency * noise),
      temp: Number(demo.temperature.toFixed(1)),
      status: status
    };
  }

  // ---------- Showing a reading ----------
  // How far (in %) the frequency is below the air baseline
  function dropPercent(frequency) {
    if (!state.baseline) return null;
    return (state.baseline - frequency) / state.baseline * 100;
  }

  function showReading(frequency, temperature, status) {
    state.lastFrequency = frequency;
    var fuelType = getFuelType(status);
    var fuel = FUEL_TYPES[fuelType];

    if (status !== state.status) {
      state.status = status;
      var statusText = byId('status-text');
      statusText.textContent = status;
      statusText.classList.remove('swap');
      void statusText.offsetWidth;   // forces the animation to restart
      statusText.classList.add('swap');
      byId('status-description').textContent = fuel.description;
    }
    if (fuelType !== state.fuelType) {
      state.fuelType = fuelType;
      document.documentElement.style.setProperty('--status-color', fuel.color);
    }
    byId('alarm').classList.toggle('on', fuelType === 'water');

    // fill the tank drawing
    var level = 0.7;
    if (fuelType === 'air') level = 0;
    if (fuelType === 'water') level = 0.85;
    byId('liquid').style.transform = 'translateY(' + (148 * (1 - level) - 2) + 'px)';
    byId('tank').classList.toggle('dry', level === 0);

    animateNumber(byId('frequency'), frequency, 0);
    animateNumber(byId('temperature'), temperature, 1);

    var drop = dropPercent(frequency);
    byId('drop-value').textContent = drop == null ? '--' : drop.toFixed(1) + '%';

    var tags = byId('tags');
    tags.innerHTML = '';
    if (drop != null) addTag(tags, 'Drop ' + drop.toFixed(1) + '% from air');
    if (temperature != null) addTag(tags, temperature.toFixed(1) + ' °C');

    showContaminationIndex(drop, fuelType);
    recordSample(fuelType, status, frequency);

    state.history.push(frequency);
    if (state.history.length > CHART_POINTS) state.history.shift();
    state.lastUpdate = performance.now();
  }

  function showContaminationIndex(drop, fuelType) {
    var note = byId('index-note');
    if (drop == null || fuelType === 'air') {
      animateNumber(byId('index-value'), drop == null ? null : 0, 0);
      setIndexBar(0);
      note.textContent = drop == null ? 'Set the air baseline to enable' : 'No liquid on the probe';
      return;
    }

    var index = (drop - PETROL_DROP_PERCENT) / (WATER_DROP_PERCENT - PETROL_DROP_PERCENT) * 100;
    index = Math.max(0, Math.min(100, index));
    animateNumber(byId('index-value'), index, 0);
    setIndexBar(index);

    if (index < 15) note.textContent = 'Clean fuel';
    else if (index < 35) note.textContent = 'Low ethanol content';
    else if (index < 75) note.textContent = 'Ethanol blend range';
    else note.textContent = 'Water / heavy contamination';
  }

  function addTag(parent, text) {
    var tag = document.createElement('span');
    tag.className = 'tag';
    tag.textContent = text;
    parent.appendChild(tag);
  }

  // Stretch the gradient so its colours stay in place while the bar grows
  function setIndexBar(percent) {
    var bar = byId('index-bar');
    bar.style.width = percent + '%';
    bar.style.setProperty('--bar-width', (percent > 0 ? 10000 / percent : 100) + '%');
  }

  // ---------- Samples table ----------
  // A new row is added once the same status has been seen 3 times in a row,
  // and it keeps collecting readings until the status changes.
  function recordSample(fuelType, status, frequency) {
    if (fuelType === 'air') {
      state.currentSample = null;
      state.candidateCount = 0;
      return;
    }
    if (state.candidateStatus !== status) {
      state.candidateStatus = status;
      state.candidateCount = 0;
    }
    state.candidateCount++;

    var isNewSample = !state.currentSample || state.currentSample.status !== status;
    if (isNewSample && state.candidateCount < 3) return;

    if (isNewSample) {
      state.currentSample = {
        status: status,
        fuelType: fuelType,
        readings: [],
        time: new Date().toLocaleTimeString()
      };
      state.samples.unshift(state.currentSample);
      if (state.samples.length > 6) state.samples.pop();
    }

    state.currentSample.readings.push(frequency);
    if (state.currentSample.readings.length > 60) state.currentSample.readings.shift();
    showSamples();
  }

  function median(values) {
    var sorted = values.slice().sort(function (a, b) { return a - b; });
    var middle = Math.floor(sorted.length / 2);
    if (sorted.length % 2) return sorted[middle];
    return (sorted[middle - 1] + sorted[middle]) / 2;
  }

  function makeCell(text) {
    var cell = document.createElement('td');
    cell.className = 'mono';
    cell.textContent = text;
    return cell;
  }

  function showSamples() {
    var tableBody = byId('sample-rows');
    tableBody.innerHTML = '';
    if (!state.samples.length) {
      tableBody.innerHTML = '<tr><td colspan="4" class="label">Dipped samples appear here.</td></tr>';
      return;
    }

    state.samples.forEach(function (sample) {
      var medianHz = median(sample.readings);
      var drop = dropPercent(medianHz);

      var dot = document.createElement('span');
      dot.className = 'dot';
      dot.style.background = FUEL_TYPES[sample.fuelType].color;
      var nameCell = document.createElement('td');
      nameCell.appendChild(dot);
      nameCell.appendChild(document.createTextNode(sample.status));

      var row = document.createElement('tr');
      row.appendChild(makeCell(sample.time));
      row.appendChild(nameCell);
      row.appendChild(makeCell(Math.round(medianHz)));
      row.appendChild(makeCell(drop == null ? '--' : drop.toFixed(1) + '%'));
      tableBody.appendChild(row);
    });
  }

  // ---------- Frequency chart ----------
  var canvas = byId('chart');
  var ctx = canvas.getContext('2d');
  var axisMin = null;   // the y axis range eases towards the data instead of jumping
  var axisMax = null;

  function drawFrame(now) {
    var pixelRatio = window.devicePixelRatio || 1;
    var width = canvas.clientWidth;
    var height = canvas.clientHeight;
    if (width && height) {
      var pixelWidth = Math.round(width * pixelRatio);
      var pixelHeight = Math.round(height * pixelRatio);
      if (canvas.width !== pixelWidth || canvas.height !== pixelHeight) {
        canvas.width = pixelWidth;
        canvas.height = pixelHeight;
      }
      ctx.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);
      ctx.clearRect(0, 0, width, height);
      drawChart(now, width, height);
    }
    requestAnimationFrame(drawFrame);
  }

  function drawChart(now, width, height) {
    var history = state.history;
    var lineColor = getComputedStyle(document.documentElement).getPropertyValue('--status-color').trim() || '#64748b';
    ctx.font = '11px ' + getComputedStyle(document.body).getPropertyValue('--mono');

    if (!history.length) {
      var dots = '...'.slice(0, 1 + Math.floor(now / 400) % 3);
      ctx.fillStyle = '#8a97a3';
      ctx.textAlign = 'center';
      ctx.fillText('Waiting for readings' + dots, width / 2, height / 2);
      return;
    }

    // y range covers the readings and the baseline, plus some padding
    var low = Math.min.apply(null, history);
    var high = Math.max.apply(null, history);
    if (state.baseline) {
      low = Math.min(low, state.baseline);
      high = Math.max(high, state.baseline);
    }
    var padding = Math.max(50, (high - low) * 0.15);
    low -= padding;
    high += padding;
    if (axisMin == null || reduceMotion) {
      axisMin = low;
      axisMax = high;
    } else {
      axisMin += (low - axisMin) * 0.12;
      axisMax += (high - axisMax) * 0.12;
    }

    var marginLeft = 50, marginRight = 12, marginTop = 10, marginBottom = 10;
    var plotWidth = width - marginLeft - marginRight;
    var plotHeight = height - marginTop - marginBottom;
    var spacing = plotWidth / (CHART_POINTS - 1);

    // slide the line to the left smoothly between two readings
    var progress = reduceMotion ? 1 : Math.min(1, (now - state.lastUpdate) / POLL_INTERVAL_MS);
    var slide = Math.pow(1 - progress, 3) * spacing;

    function xFor(i) {
      return marginLeft + plotWidth - (history.length - 1 - i) * spacing + slide;
    }
    function yFor(value) {
      return marginTop + plotHeight * (1 - (value - axisMin) / (axisMax - axisMin));
    }

    // grid lines with Hz labels
    ctx.strokeStyle = '#222d36';
    ctx.fillStyle = '#8a97a3';
    ctx.textAlign = 'right';
    ctx.lineWidth = 1;
    for (var line = 0; line <= 4; line++) {
      var value = axisMin + (axisMax - axisMin) * line / 4;
      var y = yFor(value);
      ctx.beginPath();
      ctx.moveTo(marginLeft, y);
      ctx.lineTo(width - marginRight, y);
      ctx.stroke();
      ctx.fillText(Math.round(value), marginLeft - 8, y + 4);
    }

    // dashed air baseline
    if (state.baseline) {
      var baselineY = yFor(state.baseline);
      ctx.setLineDash([6, 5]);
      ctx.strokeStyle = '#f5a524';
      ctx.beginPath();
      ctx.moveTo(marginLeft, baselineY);
      ctx.lineTo(width - marginRight, baselineY);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.fillStyle = '#f5a524';
      ctx.textAlign = 'left';
      ctx.fillText('Air baseline', marginLeft + 6, baselineY - 6);
    }

    ctx.save();
    ctx.beginPath();
    ctx.rect(marginLeft, 0, plotWidth, height);
    ctx.clip();

    var points = history.map(function (value, i) { return [xFor(i), yFor(value)]; });
    var newest = points[points.length - 1];

    // smooth curve through the points
    function tracePath() {
      ctx.moveTo(points[0][0], points[0][1]);
      for (var i = 1; i < points.length - 1; i++) {
        var midX = (points[i][0] + points[i + 1][0]) / 2;
        var midY = (points[i][1] + points[i + 1][1]) / 2;
        ctx.quadraticCurveTo(points[i][0], points[i][1], midX, midY);
      }
      if (points.length > 1) ctx.lineTo(newest[0], newest[1]);
    }

    var areaFill = ctx.createLinearGradient(0, marginTop, 0, height);
    areaFill.addColorStop(0, lineColor + '55');
    areaFill.addColorStop(1, lineColor + '00');
    ctx.beginPath();
    tracePath();
    ctx.lineTo(newest[0], height);
    ctx.lineTo(points[0][0], height);
    ctx.closePath();
    ctx.fillStyle = areaFill;
    ctx.fill();

    ctx.beginPath();
    tracePath();
    ctx.strokeStyle = lineColor;
    ctx.lineWidth = 2.5;
    ctx.lineJoin = 'round';
    ctx.stroke();

    // pulsing dot on the newest reading
    var pulse = reduceMotion ? 0 : (now % 1400) / 1400;
    var pulseAlpha = Math.round(90 * (1 - pulse)).toString(16).padStart(2, '0');
    ctx.beginPath();
    ctx.arc(newest[0], newest[1], 4 + pulse * 12, 0, Math.PI * 2);
    ctx.fillStyle = lineColor + pulseAlpha;
    ctx.fill();
    ctx.beginPath();
    ctx.arc(newest[0], newest[1], 4.5, 0, Math.PI * 2);
    ctx.fillStyle = lineColor;
    ctx.fill();

    ctx.restore();
  }

  // ---------- Buttons ----------
  byId('demo-toggle').onchange = function () {
    state.demoMode = this.checked;
    state.failedRequests = 0;
    state.history = [];
    state.samples = [];
    state.currentSample = null;
    state.lastFrequency = null;
    state.status = '';
    state.fuelType = '';
    axisMin = null;
    resetDemo();
    loadBaseline();
    showSamples();
    setConnection(state.demoMode);
    poll();
  };

  byId('set-baseline').onclick = function () {
    if (state.lastFrequency == null) {
      showToast('No reading yet. Connect to the ESP32 or turn on demo mode.');
      return;
    }
    // re-zero the ESP32 as well, so the LCD and the dashboard agree
    if (!state.demoMode) fetch('/zero', { cache: 'no-store' }).catch(function () {});
    state.baseline = state.lastFrequency;
    saveSetting(baselineKey(), String(state.baseline));
    showBaseline();
    showSamples();
    showToast('Air baseline set to ' + Math.round(state.baseline) + ' Hz');
  };

  byId('clear-baseline').onclick = function () {
    state.baseline = null;
    saveSetting(baselineKey(), null);
    showBaseline();
    showSamples();
    byId('drop-value').textContent = '--';
    showToast('Baseline cleared');
  };

  resetDemo();
  loadBaseline();
  setConnection(false);
  poll();
  setInterval(poll, POLL_INTERVAL_MS);
  requestAnimationFrame(drawFrame);
})();
</script>
</body>
</html>
)rawliteral";

// Runs on every rising edge from the 555
void IRAM_ATTR onPulse() {
  pulseCount++;
}

// Counts pulses for SAMPLE_WINDOW_MS a few times and returns the median in Hz.
// The median throws away the odd sample that gets disturbed by Wi-Fi.
uint32_t measureFrequencyHz() {
  uint32_t samples[SAMPLES_PER_READING];

  for (int i = 0; i < SAMPLES_PER_READING; i++) {
    uint32_t startTime = micros();
    noInterrupts();
    pulseCount = 0;
    interrupts();

    delay(SAMPLE_WINDOW_MS);

    noInterrupts();
    uint32_t pulses = pulseCount;
    uint32_t elapsedMicros = micros() - startTime;
    interrupts();

    samples[i] = (uint32_t)((pulses * 1000000ULL) / elapsedMicros);
  }

  // insertion sort, it's only 5 numbers
  for (int i = 1; i < SAMPLES_PER_READING; i++) {
    uint32_t value = samples[i];
    int j = i - 1;
    while (j >= 0 && samples[j] > value) {
      samples[j + 1] = samples[j];
      j--;
    }
    samples[j + 1] = value;
  }
  return samples[SAMPLES_PER_READING / 2];
}

String getFuelStatus(float dropHz) {
  if (dropHz < AIR_LIMIT_HZ)    return "Air / Dry";
  if (dropHz < PETROL_LIMIT_HZ) return "Pure Petrol";
  if (dropHz < E20_LIMIT_HZ)    return "E20 Blend";
  return "Water Detected";
}

// Probe has to be dry for this
void measureAirBaseline() {
  float total = 0;
  for (int i = 0; i < AIR_READINGS; i++) {
    total += measureFrequencyHz();
  }
  airBaselineHz = total / AIR_READINGS;
  frequencyHz = airBaselineHz;
}

void handleDashboard() {
  webServer.send_P(200, "text/html", DASHBOARD_HTML);
}

// GET /data  ->  {"freq":..,"base":..,"drop":..,"temp":..,"status":".."}
void handleData() {
  int dropHz = (int)(airBaselineHz - frequencyHz);
  String temp = isnan(fuelTempC) ? String("null") : String(fuelTempC, 1);

  String json = "{";
  json += "\"freq\":" + String((int)frequencyHz) + ",";
  json += "\"base\":" + String((int)airBaselineHz) + ",";
  json += "\"drop\":" + String(dropHz) + ",";
  json += "\"temp\":" + temp + ",";
  json += "\"status\":\"" + fuelStatus + "\"";
  json += "}";
  webServer.send(200, "application/json", json);
}

// GET /zero  ->  measure air again (the "Set Air Baseline" button calls this)
void handleZero() {
  measureAirBaseline();
  webServer.send(200, "application/json", "{\"base\":" + String((int)airBaselineHz) + "}");
}

void updateLcd(float dropHz) {
  lcd.setCursor(0, 0);
  lcd.print(fuelStatus + "        ");

  lcd.setCursor(0, 1);
  lcd.print("D:");
  lcd.print((int)dropHz);
  lcd.print(" T:");
  if (isnan(fuelTempC)) lcd.print("--.-");
  else lcd.print(fuelTempC, 1);
  lcd.print("C   ");
}

void setup() {
  Serial.begin(115200);

  Wire.begin(LCD_SDA_PIN, LCD_SCL_PIN);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Keep Probe Dry!");
  lcd.setCursor(0, 1);
  lcd.print("Zeroing Air...");

  // Don't wait the ~750 ms for each temperature conversion, we pick it up in loop()
  tempSensor.begin();
  tempSensor.setWaitForConversion(false);
  tempSensor.requestTemperatures();

  pinMode(NE555_OUTPUT_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(NE555_OUTPUT_PIN), onPulse, RISING);

  delay(500);
  measureAirBaseline();

  WiFi.softAP(WIFI_NAME, WIFI_PASSWORD);
  webServer.enableCORS(true);
  webServer.on("/", HTTP_GET, handleDashboard);
  webServer.on("/data", HTTP_GET, handleData);
  webServer.on("/zero", HTTP_GET, handleZero);
  webServer.begin();

  Serial.printf("Wi-Fi: %s   dashboard: http://%s\n", WIFI_NAME, WiFi.softAPIP().toString().c_str());
  Serial.printf("Air baseline: %.0f Hz\n", airBaselineHz);

  lcd.clear();
}

void loop() {
  webServer.handleClient();

  static unsigned long lastReadTime = 0;
  static unsigned long lastTempTime = 0;

  if (millis() - lastReadTime < READ_EVERY_MS) return;
  lastReadTime = millis();

  // smooth the reading, and ignore tiny changes so the display doesn't flicker
  float newReading = SMOOTHING * measureFrequencyHz() + (1 - SMOOTHING) * frequencyHz;
  if (fabsf(newReading - frequencyHz) > IGNORE_CHANGE_HZ) {
    frequencyHz = newReading;
  }

  // Temperature once a second. The pulse interrupt is switched off while we talk
  // to the DS18B20 because OneWire needs exact timing.
  if (millis() - lastTempTime >= TEMP_EVERY_MS) {
    lastTempTime = millis();
    detachInterrupt(digitalPinToInterrupt(NE555_OUTPUT_PIN));
    float reading = tempSensor.getTempCByIndex(0);
    tempSensor.requestTemperatures();   // start the next one, returns straight away
    attachInterrupt(digitalPinToInterrupt(NE555_OUTPUT_PIN), onPulse, RISING);
    fuelTempC = (reading == DEVICE_DISCONNECTED_C) ? NAN : reading;
  }

  float dropHz = airBaselineHz - frequencyHz;
  fuelStatus = getFuelStatus(dropHz);
  updateLcd(dropHz);

  Serial.printf("freq=%.0f Hz  drop=%.0f Hz  temp=%.1f C  status=%s\n",
                frequencyHz, dropHz, fuelTempC, fuelStatus.c_str());
}
