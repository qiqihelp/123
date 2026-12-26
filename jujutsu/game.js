(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const canvas = $('arena');
  const ctx = canvas.getContext('2d');
  const W = 1280, H = 600, GROUND = 516, ROUND_TIME = 60;
  const ratio = Math.min(window.devicePixelRatio || 1, 1.75);
  canvas.width = Math.round(W * ratio);
  canvas.height = Math.round(H * ratio);
  ctx.setTransform(ratio, 0, 0, ratio, 0, 0);

  const reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
  const ui = {
    ready: $('readyOverlay'), pause: $('pauseOverlay'), result: $('resultOverlay'),
    playerHP: $('playerHealth'), enemyHP: $('enemyHealth'), playerBar: $('playerHealthBar'), enemyBar: $('enemyHealthBar'),
    timer: $('timer'), energy: $('energyValue'), energyBar: $('energyBar'), energyHint: $('energyHint'),
    status: $('statusText'), announcement: $('announcement'), combo: $('combo'), banner: $('skillBanner'),
    sound: $('soundButton'), dialog: $('infoDialog'), dialogContent: $('dialogContent'), arena: $('arenaSection')
  };
  const skillButtons = [...document.querySelectorAll('.skill-button')];
  const assets = {}, spriteCache = {};
  let backgroundCache = null;
  function cacheSprite(name,image) {
    const artH=400, artW=Math.round(artH*image.naturalWidth/image.naturalHeight), pad=14;
    const cached=document.createElement('canvas'); cached.width=artW+pad*2; cached.height=artH+pad*2;
    const c=cached.getContext('2d'); c.shadowColor=name==='gojo'?'#5ee8ff':'#ff526b'; c.shadowBlur=11; c.drawImage(image,pad,pad,artW,artH); c.shadowBlur=0; c.drawImage(image,pad,pad,artW,artH);
    spriteCache[name]={image:cached,artW,artH,pad};
  }
  function cacheBackground(image) {
    const cached=document.createElement('canvas');cached.width=W;cached.height=H;const c=cached.getContext('2d');const scale=Math.max(W/image.naturalWidth,H/image.naturalHeight),w=image.naturalWidth*scale,h=image.naturalHeight*scale;c.drawImage(image,(W-w)/2,(H-h)/2,w,h);const tint=c.createLinearGradient(0,0,W,0);tint.addColorStop(0,'rgba(20,152,220,.11)');tint.addColorStop(.5,'rgba(8,14,32,0)');tint.addColorStop(1,'rgba(210,29,76,.12)');c.fillStyle=tint;c.fillRect(0,0,W,H);backgroundCache=cached;
  }
  for (const [name, file] of Object.entries({background:'shinjuku.webp', gojo:'gojo-sprite.webp', sukuna:'sukuna-sprite.webp'})) {
    const image = new Image(); image.onload=()=>name==='background'?cacheBackground(image):cacheSprite(name,image); image.src=`assets/${file}`; assets[name]=image;
  }

  const keys = new Set();
  const held = new Set();
  let state = 'ready', previous = performance.now(), visualTime = 0, elapsed = 0, timer = ROUND_TIME;
  let player, enemy, projectiles = [], particles = [], texts = [], trails = [];
  let shake = 0, hitStop = 0, combo = 0, maxCombo = 0, comboTimer = 0, hits = 0;
  let bannerTimer = 0, announcementTimer = 0, domainTime = 0, domainOwner = null, uiTimer = 0;
  let aiTimer = .9, aiDecision = 0, aiDomainUsed = false, dialogPaused = false;
  let sound = true, audio = null, noiseBuffer = null, wins = 0;
  try { sound = localStorage.getItem('jujutsu-sound') !== 'off'; wins = Number(localStorage.getItem('jujutsu-wins')) || 0; } catch (_) { /* storage may be unavailable */ }

  const random = (min, max) => min + Math.random() * (max - min);
  const clamp = (n, min, max) => Math.max(min, Math.min(max, n));
  const approach = (n, target, amount) => n < target ? Math.min(n + amount, target) : Math.max(n - amount, target);
  const color = (who) => who === player ? '#62eaff' : '#ff526f';
  const rgba = (hex, a) => {
    const n = parseInt(hex.slice(1), 16); return `rgba(${n >> 16},${(n >> 8) & 255},${n & 255},${a})`;
  };
  const ambient = Array.from({length:45}, (_, i) => ({x:random(0,W),y:random(70,H),speed:random(10,30),size:random(.6,1.8),phase:random(0,Math.PI*2),side:i%2}));

  function fighter(id, x, facing) {
    return {id, x, y:0, vy:0, facing, hp:100, energy:100, height:id==='gojo'?333:318,
      anchor:id==='gojo'?.47:.52, direction:id==='gojo'?1:-1, cooldowns:{attack:0,blue:0,red:0,domain:0,dash:0},
      attackTime:0, attackType:'', invuln:0, stun:0, guard:false, dashTime:0, moving:false, phase:random(0,6)};
  }

  function reset() {
    player = fighter('gojo',350,1); enemy = fighter('sukuna',930,-1);
    projectiles=[]; particles=[]; texts=[]; trails=[]; keys.clear(); held.clear();
    elapsed=0; timer=ROUND_TIME; combo=0; maxCombo=0; comboTimer=0; hits=0; shake=0; hitStop=0;
    domainTime=0; domainOwner=null; bannerTimer=0; announcementTimer=0; aiTimer=.8; aiDecision=0; aiDomainUsed=false;
    ui.banner.classList.remove('visible'); ui.announcement.classList.remove('show'); ui.combo.classList.remove('visible');
    ui.ready.hidden=false; ui.pause.hidden=true; ui.result.hidden=true; state='ready'; ui.arena.dataset.state=state;
    ui.status.textContent='准备就绪。按 Enter 开始对战。'; updateUI();
  }

  function soundUI() {
    ui.sound.querySelector('use').setAttribute('href',sound?'#i-sound':'#i-mute');
    ui.sound.setAttribute('aria-pressed',String(sound)); ui.sound.title=sound?'音效：开':'音效：关';
  }

  function unlockAudio() {
    if (!sound) return;
    try { if (!audio) { const A=window.AudioContext||window.webkitAudioContext; if (!A) return; audio=new A(); const buffer=audio.createBuffer(1,audio.sampleRate*.28,audio.sampleRate); const data=buffer.getChannelData(0); for(let i=0;i<data.length;i++) data[i]=(Math.random()*2-1)*(1-i/data.length); noiseBuffer=buffer; } if(audio.state==='suspended') audio.resume().catch(()=>{}); } catch (_) { /* sound is optional */ }
  }

  function tone(freq,duration,type='sine',volume=.09,end=freq) {
    if(!sound||!audio) return;
    try { const osc=audio.createOscillator(), gain=audio.createGain(), now=audio.currentTime; osc.type=type; osc.frequency.setValueAtTime(freq,now); if(end!==freq) osc.frequency.exponentialRampToValueAtTime(Math.max(end,1),now+duration); gain.gain.setValueAtTime(.001,now); gain.gain.exponentialRampToValueAtTime(volume,now+.012); gain.gain.exponentialRampToValueAtTime(.001,now+duration); osc.connect(gain); gain.connect(audio.destination); osc.start(now); osc.stop(now+duration+.02); } catch (_) { /* optional */ }
  }

  function noise(duration=.15,volume=.10) {
    if(!sound||!audio||!noiseBuffer) return;
    try { const source=audio.createBufferSource(), gain=audio.createGain(), filter=audio.createBiquadFilter(), now=audio.currentTime; source.buffer=noiseBuffer; filter.type='lowpass'; filter.frequency.value=1700; gain.gain.setValueAtTime(volume,now); gain.gain.exponentialRampToValueAtTime(.001,now+duration); source.connect(filter); filter.connect(gain); gain.connect(audio.destination); source.start(now); source.stop(now+duration); } catch (_) { /* optional */ }
  }

  function sfx(kind) {
    if(kind==='start'){tone(240,.25,'sawtooth',.035,480); setTimeout(()=>tone(600,.3,'sine',.07,900),110);}
    if(kind==='attack'){noise(.10,.07);tone(180,.13,'triangle',.08,65);}
    if(kind==='hit'){noise(.17,.13);tone(130,.18,'triangle',.13,38);}
    if(kind==='blue'){tone(330,.33,'sine',.10,950);tone(130,.28,'triangle',.05,300);}
    if(kind==='red'){tone(130,.28,'sawtooth',.045,45);noise(.22,.08);}
    if(kind==='domain'){tone(75,.8,'sawtooth',.04,240);tone(450,.75,'sine',.08,90);}
    if(kind==='dash'){noise(.12,.07);tone(260,.13,'sine',.05,80);}
    if(kind==='win'){[390,490,590,780].forEach((f,i)=>setTimeout(()=>tone(f,.28,'triangle',.065),i*125));}
    if(kind==='lose'){tone(230,.6,'triangle',.07,65);}
  }

  function announce(text) { ui.announcement.textContent=text; ui.announcement.classList.remove('show'); void ui.announcement.offsetWidth; ui.announcement.classList.add('show'); announcementTimer=.82; }
  function banner(top,title,sub,side='player') { ui.announcement.classList.remove('show'); announcementTimer=0; ui.banner.querySelector('span').textContent=top; ui.banner.querySelector('strong').textContent=title; ui.banner.querySelector('small').textContent=sub; ui.banner.style.color=side==='player'?'#5ee8ff':'#ff526b'; ui.banner.querySelector('span').style.color=side==='player'?'#a9eaff':'#ff9ba8'; ui.banner.classList.add('visible'); bannerTimer=1.25; }

  function start() {
    unlockAudio(); reset(); state='playing'; ui.arena.dataset.state=state; ui.ready.hidden=true; ui.status.textContent='战斗开始。靠近宿傩进行攻击，使用术式拉开距离。'; announce('FIGHT!'); sfx('start');
  }

  function togglePause() {
    if(state==='playing'){state='paused'; ui.pause.hidden=false; ui.status.textContent='战斗已暂停。'; keys.clear(); held.clear();}
    else if(state==='paused'){state='playing'; ui.pause.hidden=true; ui.status.textContent='战斗继续。'; unlockAudio();}
    ui.arena.dataset.state=state;
  }

  function finish(winner) {
    if(state!=='playing') return;
    state='ended'; ui.arena.dataset.state=state; keys.clear(); held.clear(); ui.banner.classList.remove('visible'); ui.combo.classList.remove('visible');
    const win=winner==='player', draw=winner==='draw';
    if(win){wins++;try{localStorage.setItem('jujutsu-wins',String(wins));}catch(_){} }
    $('resultKicker').textContent=win?'YOU ARE THE STRONGEST':draw?'A PERFECT STALEMATE':'THE KING OF CURSES';
    $('resultTitle').innerHTML=win?'胜利<span>.</span>':draw?'平局<span>.</span>':'失败<span>.</span>';
    $('resultText').textContent=win?`你击败了宿傩！累计胜场 ${wins} 场。`:draw?'两股力量势均力敌，再战一局吧。':'宿傩赢得了这一局。调整距离，再试一次。';
    $('resultCombo').textContent=maxCombo; $('resultHits').textContent=hits; $('resultTime').textContent=Math.min(ROUND_TIME,Math.round(elapsed));
    ui.result.hidden=false; ui.status.textContent=win?'胜利！你是最强的。':draw?'平局。再来一局！':'战斗结束。按 Enter 再战。';
    sfx(win?'win':'lose'); updateUI();
  }

  function emit(x,y,c,count=16,force=210) {
    for(let i=0;i<count;i++){const angle=random(0,Math.PI*2), speed=random(force*.25,force), life=random(.2,.6); particles.push({x,y,vx:Math.cos(angle)*speed,vy:Math.sin(angle)*speed,life,max:life,c,size:random(1.3,4),streak:i%3===0});}
    if(particles.length>320) particles.splice(0,particles.length-320);
  }

  function float(x,y,text,c='#fff') { texts.push({x,y,text,c,life:.75,max:.75}); }

  function damage(target,amount,source,knock=35) {
    if(state!=='playing'||target.hp<=0||target.invuln>0) return false;
    let actual=amount;
    if(target.guard&&target.y<8&&target.energy>=10){actual=Math.max(1,Math.round(amount*.22));target.energy=Math.max(0,target.energy-10);emit(target.x,GROUND-target.y-125,'#9af4ff',9,120);float(target.x,GROUND-target.y-180,'防御','#9af4ff');sfx('attack');}
    else{target.stun=.21;target.invuln=.20;shake=Math.max(shake,source===player?6:8);hitStop=.045;emit(target.x,GROUND-target.y-140,color(source),22,260);float(target.x,GROUND-target.y-185,`-${actual}`,source===player?'#e7fbff':'#ffb4c1');sfx('hit');}
    target.hp=Math.max(0,target.hp-actual); target.x=clamp(target.x+source.facing*knock,240,1040);
    if(source===player){hits++;combo++;maxCombo=Math.max(maxCombo,combo);comboTimer=1.65;ui.combo.querySelector('b').textContent=combo;ui.combo.classList.toggle('visible',combo>1);}
    else{combo=0;ui.combo.classList.remove('visible');}
    if(target.hp<=0) finish(target===enemy?'player':'enemy');
    return true;
  }

  function projectile(source,type) {
    const enemyShot=source===enemy;
    const x=source.x+source.facing*70, y=GROUND-source.y-145;
    projectiles.push({x,y,vx:source.facing*(type==='blue'?680:type==='red'?590:690),r:type==='blue'?23:type==='red'?31:22,type,source,life:2.2,trail:[]});
    emit(x,y,enemyShot?'#ff526f':type==='blue'?'#62eaff':'#ff526f',18,140);
    sfx(type==='blue'?'blue':'red');
  }

  function domain(source) {
    if(state!=='playing'||source.cooldowns.domain>0||source.energy<65) return false;
    source.energy-=65; source.cooldowns.domain=17; source.invuln=.75; source.attackTime=.6; source.attackType='domain'; domainOwner=source; domainTime=2.35; shake=8; sfx('domain');
    const target=source===player?enemy:player;
    banner(source===player?'DOMAIN EXPANSION / 领域展开':'MALEVOLENT SHRINE / 领域展开',source===player?'无量空处':'伏魔御厨子',source===player?'UNLIMITED VOID':'MALEVOLENT SHRINE',source===player?'player':'enemy');
    if(Math.abs(source.x-target.x)<760){target.stun=1.0; damage(target,source===player?24:18,source,18);emit(target.x,GROUND-target.y-160,source===player?'#b799ff':'#ff526f',42,320);}
    if(source===player) ui.status.textContent='领域展开：无量空处。'; else ui.status.textContent='宿傩展开了领域：伏魔御厨子！';
    return true;
  }

  function action(kind, source=player) {
    if(state==='ready'&&source===player) start();
    if(state!=='playing') return false;
    const target=source===player?enemy:player;
    if(kind==='left'||kind==='right'||kind==='guard') return true;
    if(kind==='jump'){if(source.y<1&&source.stun<=0){source.vy=640;source.y=1;emit(source.x,GROUND,color(source),8,100);} return true;}
    if(kind==='dash'){if(source.cooldowns.dash>0||source.stun>0) return false;source.cooldowns.dash=.85;source.dashTime=.22;source.invuln=.30;source.x=clamp(source.x+source.facing*125,240,1040);emit(source.x-source.facing*65,GROUND-source.y-80,color(source),13,115);sfx('dash');return true;}
    if(source.stun>0) return false;
    if(kind==='attack'){
      if(source.cooldowns.attack>0) return false; source.cooldowns.attack=.34; source.attackTime=.22; source.attackType='attack'; sfx('attack');
      if(Math.abs(source.x-target.x)<165&&Math.abs(source.y-target.y)<105){damage(target,source===player?7:6,source,25);}
      return true;
    }
    if(kind==='blue'||kind==='red'){
      const cost=kind==='blue'?18:28, cd=kind==='blue'?2.8:4.5;
      if(source.cooldowns[kind]>0) return false;
      if(source.energy<cost){if(source===player) ui.status.textContent='咒力不足，稍等片刻自动恢复。';return false;}
      source.energy-=cost;source.cooldowns[kind]=cd;source.attackTime=.33;source.attackType=kind;projectile(source,kind);
      if(source===player){banner(kind==='blue'?'CURSED TECHNIQUE / 顺转':'REVERSED TECHNIQUE / 反转',kind==='blue'?'苍':'赫',kind==='blue'?'LAPSE: BLUE':'REVERSAL: RED');ui.status.textContent=kind==='blue'?'术式顺转：苍。':'术式反转：赫。';}
      return true;
    }
    if(kind==='domain') {if(source===player&&source.energy<65) ui.status.textContent='领域展开需要 65 点咒力。';return domain(source);}
    return false;
  }

  function ai(dt) {
    if(state!=='playing'||enemy.stun>0) return;
    const d=player.x-enemy.x, distance=Math.abs(d); enemy.facing=d>=0?1:-1; aiTimer-=dt; aiDecision-=dt;
    const danger=projectiles.find(p=>p.source===player&&Math.abs(p.x-enemy.x)<240&&Math.sign(p.vx)===Math.sign(enemy.x-p.x));
    if(danger&&enemy.cooldowns.dash<=0&&Math.random()<dt*2.2&&distance>150){action('dash',enemy);return;}
    if(distance>155&&aiTimer>.12){enemy.x+=enemy.facing*(distance>480?190:140)*dt;enemy.moving=true;}
    else if(distance<95&&aiTimer>.25){enemy.x-=enemy.facing*115*dt;enemy.moving=true;}
    if(aiTimer>0) return;
    aiTimer=random(.43,.88); aiDecision=random(.15,.35);
    if(!aiDomainUsed&&enemy.hp<63&&enemy.energy>=65&&enemy.cooldowns.domain<=0&&elapsed>9){aiDomainUsed=true;action('domain',enemy);return;}
    if(distance<160){if(Math.random()<.68){action('attack',enemy);if(Math.random()<.22) aiTimer=.28;}else if(Math.random()<.35) action('jump',enemy);else enemy.guard=true;}
    else if(distance<590&&enemy.energy>=18&&Math.random()<.68){if(enemy.cooldowns.red<=0&&enemy.energy>=28&&Math.random()<.50){enemy.energy-=28;enemy.cooldowns.red=4.7;enemy.attackTime=.35;enemy.attackType='cleave';projectile(enemy,'cleave');}else if(enemy.cooldowns.blue<=0){enemy.energy-=18;enemy.cooldowns.blue=3.4;enemy.attackTime=.32;enemy.attackType='cleave';projectile(enemy,'cleave');}}
    else if(Math.random()<.23) action('jump',enemy);
    if(aiDecision<.3&&enemy.guard&&Math.random()<.5) enemy.guard=false;
  }

  function update(dt) {
    visualTime+=dt;
    if(announcementTimer>0){announcementTimer-=dt;if(announcementTimer<=0)ui.announcement.classList.remove('show');}
    if(bannerTimer>0){bannerTimer-=dt;if(bannerTimer<=0)ui.banner.classList.remove('visible');}
    if(domainTime>0) domainTime=Math.max(0,domainTime-dt);
    if(shake>0) shake=Math.max(0,shake-dt*25);
    if(hitStop>0){hitStop-=dt;return;}
    for(const p of particles){p.life-=dt;p.x+=p.vx*dt;p.y+=p.vy*dt;p.vx*=1-dt*2;p.vy+=105*dt;}
    particles=particles.filter(p=>p.life>0);
    for(const t of texts){t.life-=dt;t.y-=32*dt;}
    texts=texts.filter(t=>t.life>0);
    for(const t of trails) t.life-=dt; trails=trails.filter(t=>t.life>0);
    if(state!=='playing') return;
    elapsed+=dt; timer=Math.max(0,ROUND_TIME-elapsed); if(timer<=0){finish(player.hp===enemy.hp?'draw':player.hp>enemy.hp?'player':'enemy');return;}
    if(comboTimer>0){comboTimer-=dt;if(comboTimer<=0){combo=0;ui.combo.classList.remove('visible');}}
    for(const f of [player,enemy]){
      for(const key of Object.keys(f.cooldowns)) f.cooldowns[key]=Math.max(0,f.cooldowns[key]-dt);
      f.invuln=Math.max(0,f.invuln-dt);f.stun=Math.max(0,f.stun-dt);f.attackTime=Math.max(0,f.attackTime-dt);f.dashTime=Math.max(0,f.dashTime-dt);f.moving=false;
      f.energy=Math.min(100,f.energy+(f===player?8:5.2)*dt);
      f.vy-=1600*dt;f.y+=f.vy*dt;if(f.y<=0){f.y=0;f.vy=0;}
      if(f!==player) f.guard=false;
    }
    player.facing=enemy.x>=player.x?1:-1;enemy.facing=player.x>=enemy.x?1:-1;
    const left=keys.has('KeyA')||keys.has('ArrowLeft')||held.has('left'); const right=keys.has('KeyD')||keys.has('ArrowRight')||held.has('right');
    player.guard=(keys.has('KeyS')||keys.has('ArrowDown')||held.has('guard'))&&player.y<8&&player.stun<=0&&player.energy>=10;
    if(player.stun<=0){let move=(right?1:0)-(left?1:0);if(move){player.x=clamp(player.x+move*(player.guard?100:275)*dt,240,1040);player.moving=true;}}
    if(keys.has('KeyJ')||held.has('attack')) action('attack');
    if(keys.has('Space')||held.has('dash')) action('dash');
    if(Math.abs(player.x-enemy.x)<73&&Math.abs(player.y-enemy.y)<90){const dir=player.x<enemy.x?-1:1;player.x=clamp(player.x+dir*65*dt,240,1040);enemy.x=clamp(enemy.x-dir*65*dt,240,1040);}
    ai(dt);
    for(const f of [player,enemy]) if(f.dashTime>0&&Math.random()<dt*35) trails.push({x:f.x,y:f.y,id:f.id,facing:f.facing,life:.18,max:.18});
    for(const p of projectiles){p.x+=p.vx*dt;p.life-=dt;p.trail.unshift({x:p.x,y:p.y});if(p.trail.length>8)p.trail.pop();const target=p.source===player?enemy:player;
      if(Math.abs(p.x-target.x)<42+p.r&&Math.abs(p.y-(GROUND-target.y-145))<68){if(damage(target,p.type==='blue'?12:p.type==='red'?17:10,p.source,p.type==='blue'?-30:p.type==='red'?80:34))p.life=0;else if(target.invuln>0){p.life=0;emit(p.x,p.y,color(target),8,100);}}
      if(p.x<-80||p.x>W+80)p.life=0;
    }
    projectiles=projectiles.filter(p=>p.life>0);
    uiTimer-=dt;if(uiTimer<=0){updateUI();uiTimer=.08;}
  }

  function updateUI() {
    if(!player||!enemy) return;
    const p=Math.ceil(player.hp), e=Math.ceil(enemy.hp), energy=Math.floor(player.energy);
    ui.playerHP.textContent=p;ui.enemyHP.textContent=e;ui.playerBar.style.width=`${player.hp}%`;ui.enemyBar.style.width=`${enemy.hp}%`;
    ui.timer.textContent=String(Math.ceil(timer)).padStart(2,'0');ui.timer.parentElement.classList.toggle('urgent',timer<=15&&state==='playing');
    ui.energy.textContent=energy;ui.energyBar.style.width=`${player.energy}%`;
    ui.energyHint.textContent=energy>=65?'术式就绪 · 释放你的力量':energy>=28?'赫已就绪 · 继续积蓄咒力':'咒力恢复中 · 保持距离';
    for(const button of skillButtons){const kind=button.dataset.action, cost=kind==='blue'?18:kind==='red'?28:kind==='domain'?65:0, cd=player.cooldowns[kind]||0, max=kind==='attack'?.34:kind==='blue'?2.8:kind==='red'?4.5:17;const cover=button.querySelector('.cooldown-cover');cover.style.height=`${Math.min(100,cd/max*100)}%`;button.classList.toggle('cooling',cd>0||player.energy<cost);button.setAttribute('aria-disabled',String(cd>0||player.energy<cost));}
  }

  function fallback() {
    const sky=ctx.createLinearGradient(0,0,0,H);sky.addColorStop(0,'#101a34');sky.addColorStop(.68,'#20273c');sky.addColorStop(1,'#0b1423');ctx.fillStyle=sky;ctx.fillRect(0,0,W,H);
    ctx.fillStyle='#a7a8c9';ctx.shadowColor='#8f8bff';ctx.shadowBlur=25;ctx.beginPath();ctx.arc(650,115,38,0,Math.PI*2);ctx.fill();ctx.shadowBlur=0;
    for(let i=0;i<24;i++){const x=i*58-20,h=85+((i*67)%155);ctx.fillStyle=i%2?'#101d30':'#15243b';ctx.fillRect(x,410-h,48,h);ctx.fillStyle=i%3?'#244b65':'#69324c';for(let y=420-h;y<400;y+=19)ctx.fillRect(x+8,y,5,8);}
    ctx.fillStyle='#172334';ctx.fillRect(0,410,W,190);ctx.strokeStyle='#38536d';for(let i=-4;i<10;i++){ctx.beginPath();ctx.moveTo(640,400);ctx.lineTo(i*210,600);ctx.stroke();}
  }

  function drawBackground() {
    if(backgroundCache){ctx.drawImage(backgroundCache,0,0);return;}
    const bg=assets.background;
    if(bg.complete&&bg.naturalWidth){const scale=Math.max(W/bg.naturalWidth,H/bg.naturalHeight);const w=bg.naturalWidth*scale,h=bg.naturalHeight*scale;ctx.drawImage(bg,(W-w)/2,(H-h)/2,w,h);}
    else fallback();
    const tint=ctx.createLinearGradient(0,0,W,0);tint.addColorStop(0,'rgba(20,152,220,.11)');tint.addColorStop(.5,'rgba(8,14,32,0)');tint.addColorStop(1,'rgba(210,29,76,.12)');ctx.fillStyle=tint;ctx.fillRect(0,0,W,H);
  }

  function drawAmbient() {
    for(const a of ambient){const x=(a.x+visualTime*a.speed*.25)%W,y=(a.y+Math.sin(visualTime*.6+a.phase)*12)%H;ctx.globalAlpha=.25+Math.sin(visualTime+a.phase)*.14;ctx.fillStyle=a.side?'#ff6e8a':'#6eeaff';ctx.beginPath();ctx.arc(x,y,a.size,0,Math.PI*2);ctx.fill();}
    ctx.globalAlpha=1;
    if(!reducedMotion){ctx.strokeStyle='rgba(139,185,220,.10)';ctx.lineWidth=1;for(let i=0;i<18;i++){const x=(i*137+visualTime*18)%W,y=(i*89+visualTime*90)%H;ctx.beginPath();ctx.moveTo(x,y);ctx.lineTo(x-7,y+15);ctx.stroke();}}
  }

  function magicCircle(x,y,c,scale=1) {
    ctx.save();ctx.translate(x,y);ctx.scale(scale,scale*.23);ctx.strokeStyle=rgba(c,.25);ctx.lineWidth=2;ctx.beginPath();ctx.arc(0,0,85,0,Math.PI*2);ctx.stroke();ctx.setLineDash([8,14]);ctx.strokeStyle=rgba(c,.19);ctx.beginPath();ctx.arc(0,0,100,visualTime*.22,visualTime*.22+Math.PI*2);ctx.stroke();ctx.setLineDash([]);ctx.restore();
  }

  function drawAura(f) {
    const c=color(f), pulse=1+Math.sin(visualTime*3+f.phase)*.07;
    const g=ctx.createRadialGradient(f.x,GROUND+1,4,f.x,GROUND+1,115*pulse);g.addColorStop(0,rgba(c,.28));g.addColorStop(.38,rgba(c,.11));g.addColorStop(1,rgba(c,0));ctx.fillStyle=g;ctx.beginPath();ctx.ellipse(f.x,GROUND+2,115*pulse,25*pulse,0,0,Math.PI*2);ctx.fill();
    magicCircle(f.x,GROUND+5,c, f===player?1:.96);
    ctx.globalCompositeOperation='lighter';ctx.strokeStyle=rgba(c,.42);ctx.lineWidth=1.3;ctx.beginPath();ctx.ellipse(f.x,GROUND-12,73,16,0,Math.PI*.06,Math.PI*.88);ctx.stroke();ctx.globalCompositeOperation='source-over';
  }

  function drawSprite(f,ghost=false,alpha=1) {
    const image=assets[f.id]; if(!image||!image.complete||!image.naturalWidth) return;
    const h=f.height, w=h*image.naturalWidth/image.naturalHeight, bob=f.y<1&&state!=='paused'?Math.sin(visualTime*2.6+f.phase)*2:0;
    let tilt=0, x=f.x, y=GROUND-f.y+bob;
    if(f.attackTime>0&&f.attackType==='attack') tilt=f.facing*.055*Math.sin(f.attackTime/.22*Math.PI);
    if(f.moving) tilt=f.facing*.018*Math.sin(visualTime*13);
    if(f.stun>0) tilt=-f.facing*.07;
    if(ghost){ctx.globalAlpha=alpha;ctx.globalCompositeOperation='lighter';}
    else if(f.invuln>0&&f.dashTime<=0&&Math.floor(visualTime*25)%2===0) ctx.globalAlpha=.60;
    ctx.save();ctx.translate(x,y);ctx.rotate(tilt);ctx.scale(f.facing*f.direction,1);
    const cached=spriteCache[f.id];
    if(cached&&!ghost){const pad=cached.pad*h/cached.artH;ctx.drawImage(cached.image,-w*f.anchor-pad,-h-pad,w+pad*2,h+pad*2);}
    else ctx.drawImage(image,-w*f.anchor,-h,w,h);
    ctx.restore();ctx.globalAlpha=1;ctx.globalCompositeOperation='source-over';
  }

  function drawFighter(f) {
    drawAura(f);
    ctx.save();ctx.fillStyle='rgba(2,6,14,.55)';ctx.beginPath();ctx.ellipse(f.x,GROUND+8,68,11,0,0,Math.PI*2);ctx.fill();ctx.restore();
    if(f.guard){ctx.save();ctx.globalCompositeOperation='lighter';ctx.strokeStyle='rgba(116,232,255,.68)';ctx.lineWidth=3;ctx.shadowColor='#5ee8ff';ctx.shadowBlur=15;ctx.beginPath();ctx.ellipse(f.x+f.facing*37,GROUND-f.y-125,53,83,0,-1.5,1.5);ctx.stroke();ctx.restore();}
    if(f.dashTime>0){ctx.save();ctx.strokeStyle=rgba(color(f),.65);ctx.lineWidth=3;for(let i=0;i<4;i++){ctx.beginPath();ctx.moveTo(f.x-f.facing*(45+i*18),GROUND-f.y-75-i*17);ctx.lineTo(f.x-f.facing*(83+i*22),GROUND-f.y-80-i*17);ctx.stroke();}ctx.restore();}
    drawSprite(f);
    if(f.attackTime>0&&f.attackType==='attack') drawMelee(f);
    if(state==='ready'||state==='playing'){const y=GROUND-f.y-f.height-20;ctx.save();ctx.font='700 11px Rajdhani, sans-serif';ctx.textAlign='center';ctx.fillStyle=f===player?'#8df2ff':'#ff8498';ctx.shadowColor=f===player?'#5ee8ff':'#ff526b';ctx.shadowBlur=9;ctx.fillText(f===player?'P1':'CPU',f.x,y);ctx.beginPath();ctx.moveTo(f.x-4,y+5);ctx.lineTo(f.x+4,y+5);ctx.lineTo(f.x,y+9);ctx.closePath();ctx.fill();ctx.restore();}
  }

  function drawMelee(f) {
    const progress=1-f.attackTime/.22, c=color(f), x=f.x+f.facing*(70+progress*38),y=GROUND-f.y-145;
    ctx.save();ctx.translate(x,y);ctx.scale(f.facing,1);ctx.globalCompositeOperation='lighter';ctx.strokeStyle=rgba(c,.8);ctx.lineWidth=3;ctx.shadowColor=c;ctx.shadowBlur=13;ctx.beginPath();ctx.ellipse(0,0,55+progress*25,70,-.35,-1.15,1.05);ctx.stroke();ctx.strokeStyle='rgba(255,255,255,.8)';ctx.lineWidth=1;ctx.beginPath();ctx.ellipse(-4,-3,50+progress*24,65,-.35,-1.02,.97);ctx.stroke();ctx.restore();
  }

  function drawProjectile(p) {
    const c=p.source===enemy?'#ff526f':p.type==='blue'?'#62eaff':'#ff526f';
    ctx.save();ctx.globalCompositeOperation='lighter';
    for(let i=p.trail.length-1;i>=0;i--){const t=p.trail[i], a=(1-i/p.trail.length)*.28;ctx.fillStyle=rgba(c,a);ctx.beginPath();ctx.arc(t.x,t.y,p.r*(1-i/(p.trail.length+2))*.68,0,Math.PI*2);ctx.fill();}
    const g=ctx.createRadialGradient(p.x,p.y,0,p.x,p.y,p.r*2.2);g.addColorStop(0,'rgba(255,255,255,.95)');g.addColorStop(.23,rgba(c,.95));g.addColorStop(.46,rgba(c,.55));g.addColorStop(1,rgba(c,0));ctx.fillStyle=g;ctx.beginPath();ctx.arc(p.x,p.y,p.r*2.2,0,Math.PI*2);ctx.fill();
    ctx.strokeStyle=rgba(c,.8);ctx.lineWidth=1.6;ctx.beginPath();ctx.arc(p.x,p.y,p.r,visualTime*4,visualTime*4+Math.PI*1.5);ctx.stroke();
    if(p.type==='cleave'){ctx.strokeStyle='#ff9ca9';ctx.lineWidth=3;ctx.beginPath();ctx.ellipse(p.x,p.y,p.r*.6,p.r*1.8,-.4,-1.2,1.2);ctx.stroke();}
    ctx.restore();
  }

  function drawDomain() {
    if(domainTime<=0) return;
    const alpha=Math.min(.52,domainTime*.5), c=domainOwner===player?'#9e7cff':'#ff456a';
    ctx.save();ctx.fillStyle=rgba(c,alpha*.42);ctx.fillRect(0,0,W,H);const x=domainOwner===player?player.x:enemy.x,y=GROUND-160;const gradient=ctx.createRadialGradient(x,y,10,x,y,720);gradient.addColorStop(0,rgba(c,.30));gradient.addColorStop(.55,rgba(c,.12));gradient.addColorStop(1,rgba(c,0));ctx.fillStyle=gradient;ctx.fillRect(0,0,W,H);
    ctx.globalCompositeOperation='lighter';ctx.translate(W/2,H/2);ctx.rotate(visualTime*.18);ctx.strokeStyle=rgba(c,.45);ctx.lineWidth=2;for(let i=0;i<3;i++){ctx.beginPath();ctx.arc(0,0,155+i*68,0,Math.PI*2);ctx.stroke();}ctx.setLineDash([13,18]);ctx.beginPath();ctx.arc(0,0,275,0,Math.PI*2);ctx.stroke();ctx.setLineDash([]);for(let i=0;i<12;i++){ctx.rotate(Math.PI/6);ctx.beginPath();ctx.moveTo(200,0);ctx.lineTo(330,0);ctx.stroke();}ctx.restore();
  }

  function drawParticles() {
    ctx.save();ctx.globalCompositeOperation='lighter';for(const p of particles){ctx.globalAlpha=p.life/p.max;ctx.fillStyle=p.c;ctx.beginPath();if(p.streak){ctx.strokeStyle=p.c;ctx.lineWidth=p.size*.55;ctx.moveTo(p.x,p.y);ctx.lineTo(p.x-p.vx*.035,p.y-p.vy*.035);ctx.stroke();}else{ctx.arc(p.x,p.y,p.size,0,Math.PI*2);ctx.fill();}}
    ctx.restore();
    for(const t of texts){ctx.save();ctx.globalAlpha=Math.min(1,t.life/.25);ctx.textAlign='center';ctx.font='700 26px Rajdhani, sans-serif';ctx.fillStyle=t.c;ctx.shadowColor='#080d19';ctx.shadowBlur=9;ctx.fillText(t.text,t.x,t.y);ctx.restore();}
  }

  function draw() {
    ctx.clearRect(0,0,W,H);ctx.save();if(shake>0&&!reducedMotion)ctx.translate(random(-shake,shake),random(-shake*.45,shake*.45));drawBackground();drawAmbient();drawDomain();
    for(const t of trails){const f=t.id==='gojo'?{...player,x:t.x,y:t.y}:{...enemy,x:t.x,y:t.y};f.facing=t.facing;drawSprite(f,true,t.life/t.max*.25);}
    drawFighter(player);drawFighter(enemy);for(const p of projectiles)drawProjectile(p);drawParticles();ctx.restore();
  }

  function tick(){const now=performance.now(),dt=Math.min((now-previous)/1000,.1);previous=now;update(dt);}
  function frame(){draw();requestAnimationFrame(frame);}

  const mappings={KeyA:'left',ArrowLeft:'left',KeyD:'right',ArrowRight:'right',KeyW:'jump',ArrowUp:'jump',KeyS:'guard',ArrowDown:'guard',Space:'dash',KeyJ:'attack',KeyK:'blue',KeyL:'red',KeyI:'domain'};
  window.addEventListener('keydown',(e)=>{
    if(ui.dialog.open){if(e.code==='Escape') closeDialog();return;}
    if(e.code==='Enter'){if(e.target instanceof HTMLButtonElement&&e.target.offsetParent!==null) return;e.preventDefault();if(state==='ready'||state==='ended')start();else if(state==='paused')togglePause();return;}
    if(e.code==='Escape'||e.code==='KeyP'){e.preventDefault();if(!e.repeat)togglePause();return;}
    if(e.code==='KeyR'){if(!e.repeat){e.preventDefault();start();}return;}
    const kind=mappings[e.code];if(!kind)return;e.preventDefault();keys.add(e.code);
    if(!e.repeat&&kind!=='left'&&kind!=='right'&&kind!=='guard'&&kind!=='attack'&&kind!=='dash')action(kind);
    if(!e.repeat&&(kind==='attack'||kind==='dash'))action(kind);
  });
  window.addEventListener('keyup',(e)=>keys.delete(e.code));
  window.addEventListener('blur',()=>{keys.clear();held.clear();if(state==='playing')togglePause();});
  document.addEventListener('visibilitychange',()=>{if(document.hidden&&state==='playing')togglePause();});

  for(const button of document.querySelectorAll('[data-action]')){
    const kind=button.dataset.action;
    button.addEventListener('pointerdown',(e)=>{e.preventDefault();button.setPointerCapture?.(e.pointerId);held.add(kind);if(kind!=='left'&&kind!=='right'&&kind!=='guard')action(kind);});
    for(const type of ['pointerup','pointercancel','lostpointercapture'])button.addEventListener(type,()=>held.delete(kind));
    button.addEventListener('click',(e)=>{if(e.detail===0)action(kind);});
  }

  $('startButton').addEventListener('click',start);$('replayButton').addEventListener('click',start);$('resumeButton').addEventListener('click',togglePause);$('restartButton').addEventListener('click',start);$('pauseButton').addEventListener('click',togglePause);
  ui.sound.addEventListener('click',()=>{sound=!sound;try{localStorage.setItem('jujutsu-sound',sound?'on':'off');}catch(_){}soundUI();if(sound){unlockAudio();tone(500,.12,'sine',.06);}});
  $('fullscreenButton').addEventListener('click',async()=>{try{if(document.fullscreenElement)await document.exitFullscreen();else if(document.documentElement.requestFullscreen)await document.documentElement.requestFullscreen();else ui.status.textContent='此浏览器不支持全屏。';}catch(_){ui.status.textContent='此浏览器不支持全屏。';}});

  const skillHelp = `<span class="dialog-eyebrow">CURSED TECHNIQUES / 术式图鉴</span><h2>六眼的力量<span>.</span></h2><p>你将操控五条悟。近身连击可以打断宿傩，远程术式可以控制距离。咒力会自动恢复。</p><div class="dialog-grid"><div class="dialog-item"><kbd>J</kbd><div><strong>普通攻击</strong><small>近距离 7 点伤害，可连击</small></div></div><div class="dialog-item"><kbd>K</kbd><div><strong>术式・苍</strong><small>18 咒力 · 12 伤害 · 吸引敌人</small></div></div><div class="dialog-item"><kbd>L</kbd><div><strong>术式・赫</strong><small>28 咒力 · 17 伤害 · 强力击退</small></div></div><div class="dialog-item"><kbd>I</kbd><div><strong>无量空处</strong><small>65 咒力 · 24 伤害 · 领域控制</small></div></div></div><p class="dialog-tip">提示：苍可将敌人拉近，赫可以击退；领域展开后及时追击。</p>`;
  const controlsHelp = `<span class="dialog-eyebrow">HOW TO PLAY / 操作说明</span><h2>准备迎战宿傩<span>.</span></h2><p>60 秒内击败宿傩，或在倒计时结束时拥有更多生命值。触屏可直接点击下方术式按钮。</p><div class="dialog-grid"><div class="dialog-item"><kbd>A D</kbd><div><strong>左右移动</strong><small>方向键左右也可以</small></div></div><div class="dialog-item"><kbd>W</kbd><div><strong>跳跃</strong><small>方向键上也可以</small></div></div><div class="dialog-item"><kbd>S</kbd><div><strong>防御</strong><small>减少 78% 伤害，每次消耗 10 咒力</small></div></div><div class="dialog-item"><kbd>SPACE</kbd><div><strong>闪避</strong><small>短暂无敌，可穿过攻击</small></div></div><div class="dialog-item"><kbd>J K L</kbd><div><strong>攻击与术式</strong><small>普通攻击 / 苍 / 赫</small></div></div><div class="dialog-item"><kbd>I</kbd><div><strong>领域展开</strong><small>需要 65 咒力</small></div></div><div class="dialog-item"><kbd>ESC</kbd><div><strong>暂停 / 继续</strong><small>P 键也可以</small></div></div><div class="dialog-item"><kbd>R</kbd><div><strong>重新开始</strong><small>Enter 可开始或再战</small></div></div></div><p class="dialog-tip">提示：靠近可连续按 J；宿傩的血量较低时会展开领域，注意闪避。</p>`;

  function openDialog(type) {if(state==='playing'){dialogPaused=true;togglePause();}else dialogPaused=false;ui.dialogContent.innerHTML=type==='skills'?skillHelp:controlsHelp;if(!ui.dialog.open)ui.dialog.showModal();}
  function closeDialog(){if(ui.dialog.open)ui.dialog.close();if(dialogPaused&&state==='paused')togglePause();dialogPaused=false;}
  for(const button of document.querySelectorAll('[data-nav]'))button.addEventListener('click',()=>{const type=button.dataset.nav;if(type==='battle'){closeDialog();ui.arena.scrollIntoView({behavior:reducedMotion?'instant':'smooth',block:'nearest'});}else openDialog(type);});
  $('helpButton').addEventListener('click',()=>openDialog('help'));$('closeDialog').addEventListener('click',closeDialog);ui.dialog.addEventListener('cancel',(e)=>{e.preventDefault();closeDialog();});ui.dialog.addEventListener('click',(e)=>{if(e.target===ui.dialog)closeDialog();});

  reset();soundUI();setInterval(tick,1000/60);requestAnimationFrame(frame);
  window.JujutsuGame=Object.freeze({getState:()=>({state,player:{hp:player.hp,x:player.x,y:player.y,energy:player.energy},enemy:{hp:enemy.hp,x:enemy.x,y:enemy.y,energy:enemy.energy},timer,combo,maxCombo,hits,elapsed})});
})();
