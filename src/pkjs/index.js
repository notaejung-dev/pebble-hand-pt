// Hand PT Test — 폰 쪽 코드
// 시계가 조각으로 보낸 기록을 모아서 저장하고, 설정 화면에서 그래프·CSV로 보여 준다.

var STORE_KEY = 'handpt_captures';
var MAX_CAPTURES = 150;         // 폰에 남겨 둘 최대 기록 수 (넘으면 오래된 것부터 지움)
var pending = {};               // 조립 중인 기록 (기록 번호 → 조각들)

// 저장된 기록 불러오기
function loadCaptures() {
  try {
    return JSON.parse(localStorage.getItem(STORE_KEY)) || [];
  } catch (e) {
    return [];
  }
}

// 기록 저장 (오래된 것부터 지워서 개수 제한)
function saveCaptures(list) {
  while (list.length > MAX_CAPTURES) list.shift();
  localStorage.setItem(STORE_KEY, JSON.stringify(list));
}

// 폰의 현지 시간을 "2026-12-15T20:30:25" 모양으로 (한국 폰이면 한국 시간)
function localTime() {
  var d = new Date();
  function p(n) { return (n < 10 ? '0' : '') + n; }
  return d.getFullYear() + '-' + p(d.getMonth() + 1) + '-' + p(d.getDate()) + 'T' +
    p(d.getHours()) + ':' + p(d.getMinutes()) + ':' + p(d.getSeconds());
}

// 바이트 배열 → [x, y, z] 묶음 (시계는 리틀 엔디언 int16으로 보냄)
function bytesToSamples(bytes) {
  var out = [];
  for (var i = 0; i + 5 < bytes.length; i += 6) {
    var s = [];
    for (var a = 0; a < 3; a++) {
      var v = bytes[i + a * 2] | (bytes[i + a * 2 + 1] << 8);
      if (v & 0x8000) v -= 0x10000;
      s.push(v);
    }
    out.push(s);
  }
  return out;
}

// 시계에서 조각이 오면 모았다가, 다 모이면 저장
Pebble.addEventListener('appmessage', function (e) {
  var p = e.payload;
  var id = p.CAP_ID;
  var key = String(id);
  if (!pending[key]) {
    pending[key] = { label: p.LABEL, total: p.CHUNK_TOTAL, chunks: {} };
  }
  pending[key].chunks[p.CHUNK_INDEX] = bytesToSamples(p.DATA);

  var got = Object.keys(pending[key].chunks).length;
  if (got === pending[key].total) {
    var samples = [];
    for (var i = 0; i < pending[key].total; i++) {
      samples = samples.concat(pending[key].chunks[i]);
    }
    var list = loadCaptures();
    list.push({ label: pending[key].label, time: localTime(), hz: 100, samples: samples });
    saveCaptures(list);
    delete pending[key];
    console.log('기록 저장: ' + list[list.length - 1].label + ' (' + samples.length + '샘플), 총 ' + list.length + '개');
  }
});

// 설정 화면에 띄울 HTML 만들기: 기록마다 그래프 + 맨 아래 CSV
function buildPage(list) {
  var html = '<!DOCTYPE html><html><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<style>body{font-family:sans-serif;margin:12px;background:#fafafa}' +
    '.cap{background:#fff;border:1px solid #ddd;border-radius:8px;padding:8px;margin-bottom:10px}' +
    'canvas{width:100%;height:140px}h3{margin:0 0 4px;font-size:15px}' +
    '.k{font-size:12px;color:#666}textarea{width:100%;height:160px;font-size:11px}' +
    'button{font-size:15px;padding:10px 14px;margin:6px 6px 6px 0}</style></head><body>' +
    '<h2>Hand PT 기록 (' + list.length + '개)</h2>' +
    '<div class="k"><span style="color:#d00">■ X</span> <span style="color:#080">■ Y</span> ' +
    '<span style="color:#00c">■ Z</span> · 세로 ±4000mg, 회색선 ±1G</div><div id="caps"></div>' +
    '<h3>CSV (복사해서 보내 주세요)</h3><textarea id="csv" readonly></textarea>' +
    '<div><button onclick="copyCsv()">CSV 복사</button>' +
    '<button onclick="if(confirm(\'기록을 모두 지울까요?\'))location.href=\'pebblejs://close#clear\'">모두 지우기</button>' +
    '<button onclick="location.href=\'pebblejs://close#\'">닫기</button></div>' +
    '<script>var D=' + JSON.stringify(list) + ';' +
    // 그래프 그리기
    'var C=document.getElementById("caps"),csv="id,label,time,i,x,y,z\\n";' +
    'D.slice().reverse().forEach(function(c,ri){var n=D.length-ri;' +
    'var d=document.createElement("div");d.className="cap";' +
    'var mx=[0,0,0];c.samples.forEach(function(s){for(var a=0;a<3;a++)if(Math.abs(s[a])>Math.abs(mx[a]))mx[a]=s[a];});' +
    'd.innerHTML="<h3>#"+n+" "+c.label+"</h3><div class=k>"+c.time.replace("T"," ").slice(0,19)+' +
    '" · 최대 X "+mx[0]+" Y "+mx[1]+" Z "+mx[2]+"</div>";' +
    'var cv=document.createElement("canvas");d.appendChild(cv);C.appendChild(d);' +
    'var W=cv.width=cv.clientWidth*2,H=cv.height=280,g=cv.getContext("2d");' +
    'function Y(v){v=Math.max(-4000,Math.min(4000,v));return H/2-v*(H/2)/4000;}' +
    'g.strokeStyle="#ccc";[1000,-1000].forEach(function(v){g.beginPath();g.moveTo(0,Y(v));g.lineTo(W,Y(v));g.stroke();});' +
    'g.strokeStyle="#888";g.beginPath();g.moveTo(0,Y(0));g.lineTo(W,Y(0));g.stroke();' +
    '["#d00","#080","#00c"].forEach(function(col,a){g.strokeStyle=col;g.lineWidth=2;g.beginPath();' +
    'c.samples.forEach(function(s,i){var x=i*W/c.samples.length;if(i)g.lineTo(x,Y(s[a]));else g.moveTo(x,Y(s[a]));});g.stroke();});});' +
    // CSV 만들기
    'D.forEach(function(c,k){c.samples.forEach(function(s,i){csv+=(k+1)+","+c.label+","+c.time+","+i+","+s[0]+","+s[1]+","+s[2]+"\\n";});});' +
    'document.getElementById("csv").value=csv;' +
    'function copyCsv(){var t=document.getElementById("csv");t.select();document.execCommand("copy");alert("복사했어요");}' +
    '</script></body></html>';
  return html;
}

// Pebble 앱에서 이 앱의 설정(톱니바퀴)을 누르면 기록 화면을 연다
Pebble.addEventListener('showConfiguration', function () {
  var page = buildPage(loadCaptures());
  Pebble.openURL('data:text/html;charset=utf-8,' + encodeURIComponent(page));
});

// 설정 화면이 닫힐 때: "clear"면 기록 전부 지우기
Pebble.addEventListener('webviewclosed', function (e) {
  if (e && e.response === 'clear') {
    saveCaptures([]);
    console.log('기록을 모두 지웠어요');
  }
});

Pebble.addEventListener('ready', function () {
  console.log('Hand PT Test 준비됨, 저장된 기록 ' + loadCaptures().length + '개');
});
