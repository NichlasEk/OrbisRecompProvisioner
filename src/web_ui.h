#pragma once

namespace orbis_provisioner {

/// Embedded single-page HTML5/JS/CSS provisioning UI served directly from RAM on GET /.
inline constexpr const char kEmbeddedWebUiHtml[] = R"HTML(<!DOCTYPE html>
<html lang="sv">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>OrbisRecompProvisioner</title>
<style>
:root{--bg:#070b16;--card:#10182b;--accent:#00e5ff;--accent2:#ff2e93;--ok:#22e58b;--warn:#ffbd2e;--err:#ff4757;--txt:#e6eefc;--mut:#8b9bb8}
*{box-sizing:border-box}
body{margin:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:radial-gradient(circle at 20% 0%,#162447 0%,var(--bg) 60%);color:var(--txt);min-height:100vh;padding:20px}
.wrap{max-width:860px;margin:0 auto}
header{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;margin-bottom:18px;border-bottom:1px solid #1e2d4d;padding-bottom:14px}
h1{margin:0;font-size:1.45rem;letter-spacing:.04em;background:linear-gradient(90deg,var(--accent),var(--accent2));-webkit-background-clip:text;-webkit-text-fill-color:transparent}
.badge{display:inline-block;background:#192744;border:1px solid #2b4270;color:var(--accent);padding:3px 10px;border-radius:999px;font-family:monospace;font-size:.85rem}
.controls{display:flex;gap:8px}
button{background:#192744;color:var(--txt);border:1px solid #2c4575;padding:8px 14px;border-radius:8px;cursor:pointer;font-weight:600;transition:.15s}
button:hover{border-color:var(--accent);color:var(--accent)}
button.primary{background:linear-gradient(90deg,#00b4d8,#0077b6);border:none;color:#fff}
.card{background:rgba(16,24,43,.92);border:1px solid #1f3154;border-radius:14px;padding:18px;margin-bottom:16px;box-shadow:0 12px 32px rgba(0,0,0,.35)}
.card h2{margin:0 0 10px 0;font-size:1.05rem;color:var(--accent);text-transform:uppercase;letter-spacing:.06em}
.instr{line-height:1.55;color:#cfdcf5;white-space:pre-line}
.drop{border:2px dashed #2e4a7d;border-radius:12px;padding:30px 18px;text-align:center;transition:.2s;background:#0b1222}
.drop.over{border-color:var(--accent);background:#0f1d38;transform:scale(1.01)}
.drop p{margin:0 0 14px 0;color:var(--mut)}
.pickers{display:flex;gap:10px;justify-content:center;flex-wrap:wrap}
.bar-wrap{background:#090f1d;border:1px solid #22365d;border-radius:10px;height:24px;overflow:hidden;margin:12px 0 8px}
.bar{height:100%;width:0%;background:linear-gradient(90deg,var(--accent),var(--accent2));transition:width .12s linear}
.stats{display:flex;justify-content:space-between;flex-wrap:wrap;gap:8px;font-family:monospace;font-size:.88rem;color:var(--mut)}
ul.files{list-style:none;padding:0;margin:8px 0 0}
ul.files li{display:flex;justify-content:space-between;align-items:center;padding:8px 10px;border-bottom:1px solid #192642;font-family:monospace;font-size:.9rem}
ul.files li:last-child{border-bottom:none}
.pill{padding:2px 8px;border-radius:6px;font-size:.78rem;font-weight:700}
.pill.ok{background:rgba(34,229,139,.15);color:var(--ok);border:1px solid rgba(34,229,139,.4)}
.pill.miss{background:rgba(255,189,46,.15);color:var(--warn);border:1px solid rgba(255,189,46,.4)}
.pill.err{background:rgba(255,71,87,.15);color:var(--err);border:1px solid rgba(255,71,87,.4)}
.msg{margin-top:8px;font-size:.92rem}
.msg.err{color:var(--err)}
.msg.ok{color:var(--ok)}
footer{text-align:center;color:var(--mut);font-size:.8rem;margin-top:16px}
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div>
      <h1 id="gameTitle">OrbisRecompProvisioner</h1>
      <span class="badge" id="titleIdBadge">TITLEID</span>
      <span class="badge" id="phaseBadge">WAITING</span>
    </div>
    <div class="controls">
      <button id="langBtn" onclick="toggleLang()">SV / EN</button>
      <button id="musicBtn" onclick="toggleMusic()">&#127925; Chiptune: OFF</button>
    </div>
  </header>

  <div class="card">
    <h2 id="instrHdr">Instruktioner / Instructions</h2>
    <div class="instr" id="instrText">Laddar spelmanifest...</div>
  </div>

  <div class="card">
    <h2 id="uploadHdr">Ladda upp speldata / Upload Game Data</h2>
    <div class="drop" id="dropZone">
      <p id="dropHint">Släpp din ISO / XISO / ZIP eller spelfiler här (strömmas direkt till PS4 utan RAM-buffring)</p>
      <div class="pickers">
        <button class="primary" onclick="document.getElementById('fileInput').click()" id="pickFileBtn">Välj filer / Choose Files</button>
        <button onclick="document.getElementById('dirInput').click()" id="pickDirBtn">Välj mapp / Choose Folder</button>
        <button onclick="triggerVerify()" id="verifyBtn">Verifiera igen / Re-Verify</button>
      </div>
      <input type="file" id="fileInput" multiple style="display:none">
      <input type="file" id="dirInput" webkitdirectory directory multiple style="display:none">
    </div>
    <div class="bar-wrap"><div class="bar" id="progBar"></div></div>
    <div class="stats">
      <span id="curFile">-</span>
      <span id="speedStat">0.00 MB/s</span>
      <span id="pctStat">0%</span>
    </div>
    <div class="msg" id="statusMsg"></div>
  </div>

  <div class="card">
    <h2 id="filesHdr">Krävda filer / Required Files</h2>
    <ul class="files" id="fileList"></ul>
  </div>

  <footer>OrbisRecompProvisioner &bull; Local LAN HTTP Provisioning &bull; Zero Copyrighted Assets Bundled</footer>
</div>

<script>
let lang = 'sv';
let lastStatus = null;
let uploading = false;

const i18n = {
  sv: {
    instrHdr: 'Instruktioner',
    uploadHdr: 'Ladda upp speldata till PS4',
    dropHint: 'Släpp din ISO / XISO / ZIP eller spelfiler här — strömmas direkt i 256 KB-block till /data/recomp/',
    pickFileBtn: 'Välj filer / ISO / ZIP',
    pickDirBtn: 'Välj katalog',
    verifyBtn: 'Verifiera filer',
    filesHdr: 'Krävda filer i spelmanifestet',
    ok: 'VERIFIERAD',
    miss: 'SAKNAS',
    bad: 'FEL HASH/STORLEK',
    done: 'All speldata är verifierad! PS4:an startar spelet...'
  },
  en: {
    instrHdr: 'Instructions',
    uploadHdr: 'Upload Game Data to PS4',
    dropHint: 'Drop your ISO / XISO / ZIP or game files here — streamed directly in 256 KB chunks to /data/recomp/',
    pickFileBtn: 'Choose Files / ISO / ZIP',
    pickDirBtn: 'Choose Folder',
    verifyBtn: 'Re-Verify Files',
    filesHdr: 'Required Manifest Files',
    ok: 'VERIFIED',
    miss: 'MISSING',
    bad: 'MISMATCH',
    done: 'All game data verified! PS4 is launching the game...'
  }
};

function applyLang() {
  const t = i18n[lang];
  document.getElementById('instrHdr').textContent = t.instrHdr;
  document.getElementById('uploadHdr').textContent = t.uploadHdr;
  document.getElementById('dropHint').textContent = t.dropHint;
  document.getElementById('pickFileBtn').textContent = t.pickFileBtn;
  document.getElementById('pickDirBtn').textContent = t.pickDirBtn;
  document.getElementById('verifyBtn').textContent = t.verifyBtn;
  document.getElementById('filesHdr').textContent = t.filesHdr;
  if (lastStatus) renderStatus(lastStatus);
}

function toggleLang() {
  lang = (lang === 'sv') ? 'en' : 'sv';
  applyLang();
}

function renderStatus(st) {
  lastStatus = st;
  const t = i18n[lang];
  document.getElementById('gameTitle').textContent = st.title || 'OrbisRecompProvisioner';
  document.getElementById('titleIdBadge').textContent = st.titleId || '';
  document.getElementById('phaseBadge').textContent = (st.state || 'waiting').toUpperCase();
  document.getElementById('instrText').textContent =
    (lang === 'sv' ? (st.instructionsSv || st.instructionsEn) : (st.instructionsEn || st.instructionsSv)) || '';

  if (!uploading) {
    const pct = Math.round((st.progress || 0) * 100);
    document.getElementById('progBar').style.width = pct + '%';
    document.getElementById('pctStat').textContent = pct + '%';
    document.getElementById('curFile').textContent = st.currentFile || '-';
    document.getElementById('speedStat').textContent = (st.speedMBps || 0).toFixed(2) + ' MB/s';
  }

  const msgEl = document.getElementById('statusMsg');
  if (st.error) {
    msgEl.className = 'msg err';
    msgEl.textContent = st.error;
  } else if (st.state === 'complete') {
    msgEl.className = 'msg ok';
    msgEl.textContent = t.done;
  } else {
    msgEl.className = 'msg';
    msgEl.textContent = st.message || '';
  }

  const ul = document.getElementById('fileList');
  ul.innerHTML = '';
  (st.files || []).forEach(f => {
    const li = document.createElement('li');
    const name = document.createElement('span');
    name.textContent = f.path + (f.expectedSize ? (' (' + (f.expectedSize / (1024*1024)).toFixed(2) + ' MB)') : '');
    const pill = document.createElement('span');
    if (f.present && f.sizeOk && f.hashOk) {
      pill.className = 'pill ok'; pill.textContent = t.ok;
    } else if (!f.present) {
      pill.className = 'pill miss'; pill.textContent = t.miss;
    } else {
      pill.className = 'pill err'; pill.textContent = t.bad;
    }
    li.appendChild(name);
    li.appendChild(pill);
    ul.appendChild(li);
  });
}

async function pollStatus() {
  try {
    const r = await fetch('/status');
    if (r.ok) {
      const st = await r.json();
      renderStatus(st);
    }
  } catch (e) {}
}
setInterval(pollStatus, 750);
pollStatus();

function uploadSingleFile(file, relPath) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    const startTs = performance.now();
    xhr.open('POST', '/upload', true);
    xhr.setRequestHeader('X-Filename', encodeURIComponent(relPath));
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.upload.onprogress = (ev) => {
      if (ev.lengthComputable && ev.total > 0) {
        const pct = Math.min(100, Math.round((ev.loaded / ev.total) * 100));
        const sec = Math.max(0.05, (performance.now() - startTs) / 1000);
        const mbps = (ev.loaded / (1024 * 1024)) / sec;
        document.getElementById('progBar').style.width = pct + '%';
        document.getElementById('pctStat').textContent = pct + '%';
        document.getElementById('curFile').textContent = relPath;
        document.getElementById('speedStat').textContent = mbps.toFixed(2) + ' MB/s';
      }
    };
    xhr.onload = () => {
      if (xhr.status >= 200 && xhr.status < 300) resolve(xhr.responseText);
      else reject(new Error('HTTP ' + xhr.status + ': ' + xhr.responseText));
    };
    xhr.onerror = () => reject(new Error('Network error uploading ' + relPath));
    xhr.send(file);
  });
}

async function handleFiles(fileList) {
  if (!fileList || !fileList.length || uploading) return;
  uploading = true;
  const msgEl = document.getElementById('statusMsg');
  try {
    for (let i = 0; i < fileList.length; i++) {
      const f = fileList[i];
      const rel = f.webkitRelativePath ? f.webkitRelativePath.replace(/^[^/]+\//, '') : f.name;
      msgEl.className = 'msg';
      msgEl.textContent = 'Uploading (' + (i + 1) + '/' + fileList.length + '): ' + rel;
      await uploadSingleFile(f, rel);
    }
    await pollStatus();
  } catch (err) {
    msgEl.className = 'msg err';
    msgEl.textContent = err.message;
  } finally {
    uploading = false;
    pollStatus();
  }
}

async function triggerVerify() {
  try { await fetch('/verify', { method: 'POST' }); await pollStatus(); } catch (e) {}
}

const dz = document.getElementById('dropZone');
dz.addEventListener('dragover', e => { e.preventDefault(); dz.classList.add('over'); });
dz.addEventListener('dragleave', () => dz.classList.remove('over'));
dz.addEventListener('drop', e => { e.preventDefault(); dz.classList.remove('over'); handleFiles(e.dataTransfer.files); });
document.getElementById('fileInput').addEventListener('change', e => handleFiles(e.target.files));
document.getElementById('dirInput').addEventListener('change', e => handleFiles(e.target.files));

// --- Built-in Web Audio API Chiptune Cracktro Synth ---
let audioCtx = null, synthTimer = null, synthPlaying = false, stepIdx = 0;
const leadNotes = [659.25,0,783.99,987.77,1046.5,987.77,783.99,659.25,587.33,0,659.25,783.99,880,783.99,659.25,523.25];
const bassNotes = [164.81,164.81,196.0,196.0,130.81,130.81,146.83,146.83];

function playNote(freq, type, dur, vol) {
  if (!audioCtx || freq <= 0) return;
  const osc = audioCtx.createOscillator();
  const gain = audioCtx.createGain();
  osc.type = type;
  osc.frequency.setValueAtTime(freq, audioCtx.currentTime);
  gain.gain.setValueAtTime(vol, audioCtx.currentTime);
  gain.gain.exponentialRampToValueAtTime(0.001, audioCtx.currentTime + dur);
  osc.connect(gain);
  gain.connect(audioCtx.destination);
  osc.start();
  osc.stop(audioCtx.currentTime + dur);
}

function toggleMusic() {
  const btn = document.getElementById('musicBtn');
  if (!synthPlaying) {
    if (!audioCtx) audioCtx = new (window.AudioContext || window.webkitAudioContext)();
    if (audioCtx.state === 'suspended') audioCtx.resume();
    synthPlaying = true;
    btn.innerHTML = '&#127925; Chiptune: ON';
    synthTimer = setInterval(() => {
      const l = leadNotes[stepIdx % leadNotes.length];
      const b = bassNotes[Math.floor(stepIdx / 2) % bassNotes.length];
      if (l > 0) playNote(l, 'square', 0.12, 0.06);
      playNote(b, 'triangle', 0.14, 0.09);
      stepIdx++;
    }, 135);
  } else {
    synthPlaying = false;
    clearInterval(synthTimer);
    btn.innerHTML = '&#127925; Chiptune: OFF';
  }
}

applyLang();
</script>
</body>
</html>
)HTML";

} // namespace orbis_provisioner
