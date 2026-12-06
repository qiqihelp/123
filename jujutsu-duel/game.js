'use strict';

(() => {
  const canvas = document.getElementById('battleCanvas');
  const ctx = canvas.getContext('2d', { alpha: false });
  const W = 1280;
  const H = 720;
  const GROUND = 610;
  const LEFT_EDGE = 76;
  const RIGHT_EDGE = 1204;
  const ROUND_SECONDS = 60;
  const $ = id => document.getElementById(id);

  const ui = {
    intro: $('introScreen'), pause: $('pauseScreen'), result: $('resultScreen'), help: $('helpScreen'),
    round: $('roundReadout'), phase: $('phaseText'), lamp: $('statusLamp'),
    energy: $('energyReadout'), miniEnergy: $('energyMiniBar'), ready: $('abilityReady'), charge: $('domainCharge'),
    gojoWins: $('gojoWins'), sukunaWins: $('sukunaWins'), resultTitle: $('resultTitle'),
    resultBody: $('resultBody'), resultEyebrow: $('resultEyebrow'), resultAction: $('resultAction'),
    resultSymbol: $('resultSymbol'), resultPanel: document.querySelector('.result-panel'),
    mobileGojoHp: $('mobileGojoHp'), mobileGojoBar: $('mobileGojoBar'),
    mobileSukunaHp: $('mobileSukunaHp'), mobileSukunaBar: $('mobileSukunaBar'),
    mobileClock: $('mobileClock'), mobileRound: $('mobileRound'),
    mobileEnergyBar: $('mobileEnergyBar'), mobileSukunaEnergyBar: $('mobileSukunaEnergyBar')
  };

  const keyMap = new Map([
    ['a', 'left'], ['arrowleft', 'left'], ['d', 'right'], ['arrowright', 'right'],
    ['w', 'jump'], ['arrowup', 'jump'], [' ', 'jump'], ['s', 'guard'], ['arrowdown', 'guard'], ['shift', 'guard'],
    ['j', 'light'], ['k', 'heavy'], ['q', 'blue'], ['e', 'red'], ['r', 'domain']
  ]);
  const heldKeys = new Set();
  const heldPointers = new Set();
  const holdButtons = new Map();
  const actionButtons = new Map();
  document.querySelectorAll('[data-hold]').forEach(button => holdButtons.set(button.dataset.hold, button));
  document.querySelectorAll('[data-action]').forEach(button => actionButtons.set(button.dataset.action, button));

  let pixelRatio = 1;
  function resizeCanvas() {
    pixelRatio = Math.min(2, window.devicePixelRatio || 1);
    const width = Math.round(W * pixelRatio);
    const height = Math.round(H * pixelRatio);
    if (canvas.width !== width || canvas.height !== height) {
      canvas.width = width;
      canvas.height = height;
    }
    ctx.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);
    ctx.imageSmoothingEnabled = true;
  }
  window.addEventListener('resize', resizeCanvas, { passive: true });
  resizeCanvas();

  let mode = 'menu';
  let round = 1;
  let wins = { player: 0, enemy: 0 };
  let player = makeFighter('player');
  let enemy = makeFighter('enemy');
  let timeLeft = ROUND_SECONDS;
  let visualTime = 0;
  let matchTime = 0;
  let message = '等待双方入场';
  let messageTimer = 0;
  let messageTone = 'normal';
  let comboDisplay = 0;
  let comboDisplayTimer = 0;
  let projectiles = [];
  let effects = [];
  let floaters = [];
  let domainEffect = null;
  let domainWarning = null;
  let cameraShake = 0;
  let screenFlash = 0;
  let lastFrame = 0;
  let hudTimer = 0;
  let helpReturnMode = 'playing';
  let soundOn = true;
  let audioContext = null;

  function makeFighter(side) {
    const isPlayer = side === 'player';
    return {
      side,
      x: isPlayer ? 420 : 860,
      y: GROUND,
      vx: 0,
      vy: 0,
      hp: 100,
      maxHp: 100,
      energy: isPlayer ? 0 : 0,
      facing: isPlayer ? 1 : -1,
      grounded: true,
      guard: false,
      guardTimer: 0,
      hitstun: 0,
      invuln: 0,
      attack: null,
      castTimer: 0,
      castKind: '',
      combo: 0,
      comboTimer: 0,
      cooldowns: { light: 0, heavy: 0, blue: 0, red: 0, domain: 0, melee: 0, slash: isPlayer ? 0 : 1.4 },
      phase: isPlayer ? .6 : 2.2,
      aiTimer: .12,
      aiMove: 0,
      domainCooldown: isPlayer ? 0 : 17,
      damageFlash: 0,
      hitPulse: 0
    };
  }

  let seed = 92371;
  function seeded() {
    seed = (seed * 16807) % 2147483647;
    return (seed - 1) / 2147483646;
  }
  const buildings = [];
  for (let x = -15; x < 1320;) {
    const width = 22 + seeded() * 45;
    buildings.push({ x, width, height: 58 + seeded() * 132, floor: 492 + seeded() * 14, tone: Math.floor(seeded() * 4), lit: seeded() });
    x += width - 3 + seeded() * 10;
  }
  const stars = Array.from({ length: 82 }, () => ({ x: seeded() * W, y: 148 + seeded() * 205, r: .5 + seeded() * 1.25, phase: seeded() * 6.28 }));
  const ambient = Array.from({ length: 42 }, () => ({
    x: seeded() * W, y: 160 + seeded() * 430, speed: 7 + seeded() * 20,
    drift: (seeded() - .5) * 9, size: .7 + seeded() * 1.8, phase: seeded() * 6.28,
    tint: seeded() > .5 ? 'blue' : 'red'
  }));

  const clamp = (v, min, max) => Math.max(min, Math.min(max, v));
  const lerp = (a, b, t) => a + (b - a) * t;
  const rand = (min, max) => min + Math.random() * (max - min);
  const held = action => heldKeys.has(action) || heldPointers.has(action);
  const dist = (a, b) => Math.abs(a.x - b.x);

  function pathRoundRect(c, x, y, w, h, r) {
    const radius = Math.min(r, w / 2, h / 2);
    c.beginPath();
    c.moveTo(x + radius, y);
    c.arcTo(x + w, y, x + w, y + h, radius);
    c.arcTo(x + w, y + h, x, y + h, radius);
    c.arcTo(x, y + h, x, y, radius);
    c.arcTo(x, y, x + w, y, radius);
    c.closePath();
  }

  function showMessage(text, tone = 'normal', duration = 1.7) {
    message = text;
    messageTone = tone;
    messageTimer = duration;
  }

  function playTone(freq, duration = .11, type = 'sine', volume = .03, delay = 0, slide = null) {
    if (!soundOn) return;
    try {
      if (!audioContext) audioContext = new (window.AudioContext || window.webkitAudioContext)();
      if (audioContext.state === 'suspended') audioContext.resume();
      const osc = audioContext.createOscillator();
      const gain = audioContext.createGain();
      const start = audioContext.currentTime + delay;
      osc.type = type;
      osc.frequency.setValueAtTime(freq, start);
      if (slide) osc.frequency.exponentialRampToValueAtTime(Math.max(25, slide), start + duration);
      gain.gain.setValueAtTime(volume, start);
      gain.gain.exponentialRampToValueAtTime(.001, start + duration);
      osc.connect(gain);
      gain.connect(audioContext.destination);
      osc.start(start);
      osc.stop(start + duration + .02);
    } catch (_) { /* Audio is optional; the game works without it. */ }
  }

  function sound(name) {
    if (name === 'light') {
      playTone(260, .075, 'triangle', .022, 0, 110);
      playTone(115, .08, 'square', .012, .025, 60);
    } else if (name === 'heavy') {
      playTone(165, .16, 'sawtooth', .035, 0, 54);
      playTone(420, .08, 'triangle', .018, .04, 120);
    } else if (name === 'hit') {
      playTone(108, .11, 'square', .026, 0, 42);
      playTone(670, .045, 'triangle', .018, 0);
    } else if (name === 'block') {
      playTone(360, .1, 'triangle', .018, 0, 190);
      playTone(88, .075, 'square', .012, .02, 50);
    } else if (name === 'blue') {
      playTone(510, .3, 'sine', .025, 0, 155);
      playTone(810, .16, 'triangle', .015, .04, 390);
    } else if (name === 'red') {
      playTone(165, .27, 'sawtooth', .028, 0, 780);
      playTone(300, .11, 'triangle', .02, .12, 110);
    } else if (name === 'domain') {
      playTone(92, .72, 'sine', .042, 0, 36);
      playTone(680, .55, 'triangle', .022, .1, 180);
      playTone(140, .7, 'sawtooth', .012, .18, 700);
    } else if (name === 'warning') {
      playTone(185, .32, 'triangle', .024, 0, 92);
    } else if (name === 'win') {
      playTone(440, .18, 'sine', .03, 0);
      playTone(587, .22, 'sine', .03, .12);
      playTone(784, .34, 'sine', .035, .24);
    } else if (name === 'lose') {
      playTone(255, .28, 'triangle', .03, 0, 145);
      playTone(155, .48, 'triangle', .03, .2, 75);
    } else if (name === 'jump') {
      playTone(300, .09, 'triangle', .015, 0, 480);
    }
  }

  function setModeStatus() {
    const lamp = ui.lamp;
    lamp.classList.remove('warning', 'danger');
    if (mode === 'menu') {
      ui.phase.textContent = '等待双方入场';
      return;
    }
    if (mode === 'paused') {
      ui.phase.textContent = '战斗暂停';
      lamp.classList.add('warning');
      return;
    }
    if (mode === 'roundover' || mode === 'finished') {
      ui.phase.textContent = mode === 'finished' ? '对决已结束' : `第 ${round} 局结束`;
      lamp.classList.add(mode === 'finished' && wins.player === 0 ? 'danger' : 'warning');
      return;
    }
    if (messageTimer > 0) {
      ui.phase.textContent = message;
      if (messageTone === 'warning') lamp.classList.add('warning');
      if (messageTone === 'danger') lamp.classList.add('danger');
    } else {
      ui.phase.textContent = '交战中 · 找准时机，打出你的连段';
    }
  }

  function updateHud() {
    ui.round.textContent = `第 ${round} 局 · BO3`;
    ui.energy.textContent = `${Math.floor(player.energy)}%`;
    ui.miniEnergy.style.width = `${player.energy}%`;
    ui.charge.style.width = `${player.energy}%`;
    ui.mobileGojoHp.textContent = String(Math.ceil(player.hp));
    ui.mobileGojoBar.style.width = `${clamp(player.hp / player.maxHp, 0, 1) * 100}%`;
    ui.mobileSukunaHp.textContent = String(Math.ceil(enemy.hp));
    ui.mobileSukunaBar.style.width = `${clamp(enemy.hp / enemy.maxHp, 0, 1) * 100}%`;
    ui.mobileEnergyBar.style.width = `${player.energy}%`;
    ui.mobileSukunaEnergyBar.style.width = `${(1 - clamp(enemy.domainCooldown / 21, 0, 1)) * 100}%`;
    ui.mobileRound.textContent = `R${round}`;
    ui.mobileClock.textContent = String(Math.max(0, Math.ceil(timeLeft)));
    const ready = mode === 'playing' && player.energy >= 100 && player.cooldowns.domain <= 0;
    ui.ready.textContent = mode !== 'playing' ? '等待开战' : ready ? '领域就绪 · 按 R' : `咒力蓄积中 · ${Math.floor(player.energy)}%`;
    ui.ready.classList.toggle('ready', ready);
    ui.gojoWins.textContent = String(wins.player);
    ui.sukunaWins.textContent = String(wins.enemy);

    const requirements = { light: 0, heavy: 0, blue: 24, red: 34, domain: 100 };
    for (const [action, button] of actionButtons) {
      const enough = player.energy + .001 >= (requirements[action] || 0);
      const cooling = action !== 'light' && action !== 'heavy' && player.cooldowns[action] > .04;
      button.disabled = mode !== 'playing' || !enough || cooling;
    }
    setModeStatus();
  }

  function clearScreens() {
    ui.intro.hidden = true;
    ui.pause.hidden = true;
    ui.result.hidden = true;
    ui.help.hidden = true;
  }

  function resetRound() {
    player = makeFighter('player');
    enemy = makeFighter('enemy');
    timeLeft = ROUND_SECONDS;
    projectiles = [];
    effects = [];
    floaters = [];
    domainEffect = null;
    domainWarning = null;
    cameraShake = 0;
    screenFlash = 0;
    comboDisplay = 0;
    comboDisplayTimer = 0;
  }

  function startMatch() {
    wins = { player: 0, enemy: 0 };
    round = 1;
    matchTime = 0;
    resetRound();
    mode = 'playing';
    clearScreens();
    showMessage('开战！', 'normal', 1.4);
    sound('domain');
    updateHud();
  }

  function startNextRound() {
    if (mode !== 'roundover') return;
    round += 1;
    resetRound();
    mode = 'playing';
    clearScreens();
    showMessage(`第 ${round} 局 · 再战！`, 'normal', 1.5);
    updateHud();
  }

  function finishRound() {
    if (mode !== 'playing') return;
    const playerWon = player.hp >= enemy.hp;
    if (playerWon) wins.player += 1;
    else wins.enemy += 1;
    const matchFinished = wins.player >= 2 || wins.enemy >= 2 || round >= 3;
    mode = matchFinished ? 'finished' : 'roundover';
    ui.result.hidden = false;
    ui.pause.hidden = true;
    ui.intro.hidden = true;
    ui.help.hidden = true;
    ui.resultPanel.classList.toggle('is-defeat', !playerWon);
    ui.resultSymbol.textContent = playerWon ? '✦' : '斩';
    ui.gojoWins.textContent = String(wins.player);
    ui.sukunaWins.textContent = String(wins.enemy);

    if (matchFinished) {
      const playerChampion = wins.player > wins.enemy;
      ui.resultEyebrow.textContent = '最终战报 / 新宿决战';
      ui.resultTitle.textContent = playerChampion ? '最强，依然是五条悟。' : '诅咒之王，赢下了对决。';
      ui.resultBody.textContent = playerChampion
        ? '领域散去，废墟间只剩无下限术式的蓝色余光。再来一场，试试更快地展开领域。'
        : '斩击划开了无量空处。调整节奏、守住距离，再向宿傩发起挑战。';
      ui.resultAction.querySelector('span').textContent = '再战一次';
      sound(playerChampion ? 'win' : 'lose');
    } else {
      ui.resultEyebrow.textContent = `回合 ${round} / 三局两胜`;
      ui.resultTitle.textContent = playerWon ? '这一局，五条悟胜。' : '这一局，宿傩占上风。';
      ui.resultBody.textContent = '双方回到战场两端。胜负尚未定下，下一局即将开始。';
      ui.resultAction.querySelector('span').textContent = '开始下一局';
      sound(playerWon ? 'win' : 'lose');
    }
    updateHud();
  }

  function pauseMatch() {
    if (mode === 'playing') {
      mode = 'paused';
      ui.pause.hidden = false;
      ui.intro.hidden = true;
      ui.result.hidden = true;
      showMessage('战斗暂停', 'warning', 99);
    } else if (mode === 'paused') {
      mode = 'playing';
      ui.pause.hidden = true;
      showMessage('继续战斗！', 'normal', .8);
    }
    updateHud();
  }

  function openHelp() {
    helpReturnMode = mode;
    if (mode === 'playing') mode = 'paused';
    ui.help.hidden = false;
    ui.intro.hidden = true;
    ui.pause.hidden = true;
    updateHud();
  }

  function closeHelp() {
    ui.help.hidden = true;
    if (helpReturnMode === 'menu') {
      mode = 'menu';
      ui.intro.hidden = false;
    } else if (helpReturnMode === 'paused') {
      mode = 'paused';
      ui.pause.hidden = false;
    } else if (helpReturnMode === 'playing') {
      mode = 'playing';
    } else if (helpReturnMode === 'roundover' || helpReturnMode === 'finished') {
      mode = helpReturnMode;
      ui.result.hidden = false;
    }
    updateHud();
  }

  function showEffect(kind, x, y, color = '#f4ffff', size = 1, duration = .42) {
    effects.push({ kind, x, y, color, size, life: duration, max: duration, phase: rand(0, 6.28) });
  }

  function addFloater(text, x, y, color) {
    floaters.push({ text, x, y, color, life: .72, max: .72, vy: -42 });
  }

  function startMelee(fighter, kind) {
    if (fighter.hitstun > 0 || fighter.castTimer > 0) return false;
    const playerSide = fighter.side === 'player';
    if (kind === 'light') {
      if (fighter.cooldowns.light > 0 || (fighter.attack && fighter.attack.elapsed < .17)) return false;
      if (fighter.comboTimer <= 0) fighter.combo = 0;
      fighter.combo = fighter.combo % 3 + 1;
      fighter.comboTimer = .72;
      const chain = fighter.combo;
      fighter.attack = {
        kind: 'light', elapsed: 0, duration: .32, start: .085, active: .14,
        damage: [0, 6, 7, 10][chain], range: [0, 108, 118, 137][chain],
        knock: chain === 3 ? 250 : 105, stun: chain === 3 ? .35 : .18, hit: false, chain
      };
      fighter.cooldowns.light = chain === 3 ? .38 : .19;
      if (playerSide) {
        sound('light');
        if (chain === 3) showMessage('三段连击！继续压制宿傩。', 'normal', 1.1);
      }
      return true;
    }
    if (kind === 'heavy') {
      if (fighter.cooldowns.heavy > 0 || (fighter.attack && fighter.attack.elapsed < .2)) return false;
      fighter.attack = {
        kind: 'heavy', elapsed: 0, duration: .53, start: .24, active: .12,
        damage: playerSide ? 13 : 12, range: 131, knock: 310, stun: .42, hit: false
      };
      fighter.cooldowns.heavy = playerSide ? .83 : 1.05;
      if (playerSide) sound('heavy');
      return true;
    }
    if (kind === 'claw') {
      if (fighter.cooldowns.melee > 0 || (fighter.attack && fighter.attack.elapsed < .2)) return false;
      fighter.attack = {
        kind: 'claw', elapsed: 0, duration: .47, start: .18, active: .15,
        damage: 9, range: 125, knock: 185, stun: .24, hit: false
      };
      fighter.cooldowns.melee = .72;
      return true;
    }
    if (kind === 'cleave') {
      if (fighter.cooldowns.melee > 0 || (fighter.attack && fighter.attack.elapsed < .2)) return false;
      fighter.attack = {
        kind: 'cleave', elapsed: 0, duration: .62, start: .29, active: .13,
        damage: 14, range: 150, knock: 335, stun: .4, hit: false
      };
      fighter.cooldowns.melee = 1.18;
      return true;
    }
    return false;
  }

  function activate(action) {
    if (mode !== 'playing') return;
    if (action === 'jump') {
      if (player.grounded && player.hitstun <= 0 && player.castTimer <= 0) {
        player.vy = -625;
        player.grounded = false;
        player.guard = false;
        sound('jump');
        showEffect('dust', player.x, GROUND - 4, '#9eddf1', .8, .35);
      }
      return;
    }
    if (action === 'light' || action === 'heavy') {
      startMelee(player, action);
      return;
    }
    if (action === 'blue') {
      if (player.energy < 24 || player.cooldowns.blue > 0 || player.hitstun > 0) {
        if (player.energy < 24) showMessage('咒力不足，先用近战命中积攒咒力。', 'warning', 1.3);
        return;
      }
      player.energy = Math.max(0, player.energy - 24);
      player.cooldowns.blue = 1.35;
      player.castKind = 'blue';
      player.castTimer = .32;
      player.attack = null;
      fireProjectile(player, 'blue', 650, 12, 22, 135, .22);
      showMessage('术式顺转 · 苍！', 'normal', 1.1);
      sound('blue');
      updateHud();
      return;
    }
    if (action === 'red') {
      if (player.energy < 34 || player.cooldowns.red > 0 || player.hitstun > 0) {
        if (player.energy < 34) showMessage('咒力不足，继续压迫对手。', 'warning', 1.2);
        return;
      }
      player.energy = Math.max(0, player.energy - 34);
      player.cooldowns.red = 2.2;
      player.castKind = 'red';
      player.castTimer = .42;
      player.attack = null;
      fireProjectile(player, 'red', 830, 18, 25, 310, .3);
      showMessage('术式反转 · 赫！', 'danger', 1.2);
      sound('red');
      updateHud();
      return;
    }
    if (action === 'domain') {
      if (player.energy < 100 || player.cooldowns.domain > 0 || player.hitstun > 0) {
        if (player.energy < 100) showMessage('咒力尚未满格，命中与受击都会积攒咒力。', 'warning', 1.4);
        return;
      }
      player.energy = 0;
      player.cooldowns.domain = 5;
      player.castKind = 'domain';
      player.castTimer = 1.05;
      player.attack = null;
      enemy.attack = null;
      enemy.hitstun = Math.max(enemy.hitstun, 1.25);
      enemy.guard = false;
      domainEffect = { owner: 'player', life: 1.55, max: 1.55 };
      applyDamage(enemy, 27, player, { kind: 'domain', knock: 250, stun: 1.25, ignoreGuard: true, energyGain: 0 });
      cameraShake = .42;
      screenFlash = .32;
      showMessage('领域展开 · 无量空处', 'danger', 1.55);
      sound('domain');
      updateHud();
    }
  }

  function fireProjectile(owner, kind, speed, damage, radius, knock, stun) {
    const facing = owner.facing || (owner.side === 'player' ? 1 : -1);
    projectiles.push({
      owner,
      kind,
      x: owner.x + facing * 48,
      y: owner.y - (kind === 'purple' ? 99 : 91),
      vx: facing * speed,
      radius,
      damage,
      knock,
      stun,
      life: kind === 'purple' ? 1.7 : 1.55,
      hit: false,
      trail: []
    });
    showEffect(kind === 'blue' ? 'chargeBlue' : kind === 'red' ? 'chargeRed' : 'chargeWhite', owner.x + facing * 42, owner.y - 91, kind === 'blue' ? '#6bd5ff' : kind === 'red' ? '#ff635b' : '#d5c5ff', .8, .3);
  }

  function applyDamage(target, rawDamage, source, move = {}) {
    if (target.invuln > 0 || target.hp <= 0) return false;
    const directionToAttacker = source.x < target.x ? -1 : 1;
    const facingCorrect = target.facing === directionToAttacker;
    const blocked = target.guard && facingCorrect && !move.ignoreGuard;
    const damage = Math.max(1, rawDamage * (blocked ? (move.kind === 'heavy' || move.kind === 'cleave' ? .38 : .24) : 1));
    target.hp = Math.max(0, target.hp - damage);
    target.damageFlash = .16;
    target.hitPulse = .2;
    target.invuln = blocked ? .08 : .1;
    target.attack = blocked ? target.attack : null;
    target.castTimer = blocked ? target.castTimer : 0;
    target.vx = (source.x < target.x ? 1 : -1) * (blocked ? (move.knock || 100) * .22 : (move.knock || 120));
    target.hitstun = Math.max(target.hitstun, blocked ? .12 : (move.stun || .22));
    target.guard = blocked;

    if (source.side === 'player') {
      const gain = move.energyGain !== undefined ? move.energyGain : blocked ? 3 : move.kind === 'domain' ? 0 : 8;
      player.energy = clamp(player.energy + gain, 0, 100);
      if (!blocked && move.kind !== 'domain') {
        comboDisplay = Math.min(99, comboDisplay + 1);
        comboDisplayTimer = 1.15;
      }
    }
    if (target.side === 'player') player.energy = clamp(player.energy + (blocked ? 2.5 : 6), 0, 100);

    const impactX = target.x - target.facing * 22;
    const impactY = target.y - (target.grounded ? 85 : 95);
    showEffect(blocked ? 'block' : 'impact', impactX, impactY, blocked ? '#bdeaff' : source.side === 'player' ? '#c5f1ff' : '#ff887d', blocked ? .75 : 1.1, blocked ? .3 : .42);
    addFloater(blocked ? '格挡' : `${Math.round(damage)}`, target.x + rand(-13, 13), target.y - 136, blocked ? '#b9e7f6' : source.side === 'player' ? '#c3f2ff' : '#ffaaa0');
    cameraShake = Math.max(cameraShake, blocked ? .13 : .23);
    if (blocked) sound('block'); else sound('hit');

    if (!blocked && source.side === 'player') {
      showMessage(move.kind === 'domain' ? '宿傩陷入无量空处！' : '命中！咒力正在积攒。', 'normal', .85);
    } else if (target.side === 'player' && !blocked) {
      showMessage('被斩击命中！跳跃或正面防御来规避。', 'danger', 1.2);
    }
    return true;
  }

  function updateMelee(attacker, target, dt) {
    if (!attacker.attack) return;
    const attack = attacker.attack;
    attack.elapsed += dt;
    if (!attack.hit && attack.elapsed >= attack.start && attack.elapsed <= attack.start + attack.active) {
      const forwardDistance = (target.x - attacker.x) * attacker.facing;
      const verticalDistance = Math.abs(target.y - attacker.y);
      if (forwardDistance >= -8 && forwardDistance <= attack.range && verticalDistance <= 86) {
        attack.hit = true;
        applyDamage(target, attack.damage, attacker, attack);
      }
    }
    if (attack.elapsed >= attack.duration) attacker.attack = null;
  }

  function fireEnemySlash() {
    enemy.cooldowns.slash = rand(2.05, 2.8);
    fireProjectile(enemy, 'cleave', 610, 13, 13, 255, .32);
    showMessage('宿傩挥出一道斩击！', 'warning', 1.15);
    sound('warning');
  }

  function updateEnemyAI(dt) {
    enemy.aiTimer -= dt;
    enemy.guardTimer = Math.max(0, enemy.guardTimer - dt);
    enemy.guard = enemy.guardTimer > 0 && enemy.hitstun <= 0;
    enemy.domainCooldown -= dt;
    enemy.cooldowns.slash = Math.max(0, enemy.cooldowns.slash - dt);
    const distance = dist(player, enemy);

    if (enemy.domainCooldown <= 0 && distance < 540 && !domainWarning && enemy.hitstun <= 0) {
      enemy.domainCooldown = 21;
      domainWarning = { x: enemy.x, timer: 1.08, life: .52, applied: false };
      showMessage('宿傩正在展开领域！跳起来躲开地面斩击。', 'danger', 1.4);
      sound('warning');
    }

    if (domainWarning && !domainWarning.applied) {
      domainWarning.timer -= dt;
      if (domainWarning.timer <= 0) {
        domainWarning.applied = true;
        domainWarning.life = .48;
        const inRange = Math.abs(player.x - domainWarning.x) < 540;
        if (inRange && player.grounded) {
          applyDamage(player, 17, enemy, { kind: 'domain', knock: 300, stun: .4, ignoreGuard: false });
        } else {
          showMessage('漂亮的跳跃！避开了伏魔御厨子的斩击。', 'normal', 1.2);
          showEffect('evade', player.x, player.y - 40, '#b4e5ff', .95, .4);
        }
        showEffect('domainImpact', domainWarning.x, GROUND - 4, '#ff655e', 1.8, .58);
        cameraShake = Math.max(cameraShake, .4);
      }
    } else if (domainWarning) {
      domainWarning.life -= dt;
      if (domainWarning.life <= 0) domainWarning = null;
    }

    if (enemy.hitstun > 0 || enemy.castTimer > 0) {
      enemy.aiMove = 0;
      return;
    }

    if (enemy.aiTimer <= 0) {
      enemy.aiTimer = rand(.09, .17);
      const range = 125;
      if (distance > range + 5) enemy.aiMove = player.x < enemy.x ? -1 : 1;
      else enemy.aiMove = 0;

      const playerThreat = player.attack && player.attack.elapsed < player.attack.start + player.attack.active && distance < player.attack.range + 24;
      if (playerThreat && enemy.guardTimer <= 0 && Math.random() < .48) {
        enemy.guardTimer = rand(.2, .36);
      }

      if (distance <= 142 && enemy.cooldowns.melee <= 0) {
        const kind = Math.random() < .38 ? 'cleave' : 'claw';
        startMelee(enemy, kind);
        enemy.aiMove = 0;
      } else if (distance > 155 && distance < 620 && enemy.cooldowns.slash <= 0 && Math.random() < .74) {
        fireEnemySlash();
      } else if (distance < 89 && Math.random() < .15) {
        enemy.aiMove = player.x < enemy.x ? 1 : -1;
      }
    }
  }

  function updateMovement(fighter, dt, isPlayer) {
    if (isPlayer) {
      fighter.guard = held('guard') && fighter.hitstun <= 0 && fighter.castTimer <= 0;
      const direction = (held('right') ? 1 : 0) - (held('left') ? 1 : 0);
      let speed = 276;
      if (fighter.guard) speed = 103;
      else if (fighter.attack) speed = 135;
      else if (fighter.castTimer > 0) speed = 55;
      if (fighter.hitstun > 0) {
        fighter.vx *= Math.pow(.035, dt);
      } else {
        const desired = direction * speed;
        fighter.vx = lerp(fighter.vx, desired, Math.min(1, dt * (direction ? 14 : 12)));
      }
    } else {
      if (fighter.hitstun > 0 || fighter.castTimer > 0 || fighter.attack) {
        fighter.vx *= Math.pow(.035, dt);
      } else {
        fighter.vx = lerp(fighter.vx, fighter.aiMove * 178, Math.min(1, dt * 9));
      }
    }

    fighter.x += fighter.vx * dt;
    fighter.x = clamp(fighter.x, LEFT_EDGE, RIGHT_EDGE);
    fighter.vy += 1680 * dt;
    fighter.y += fighter.vy * dt;
    if (fighter.y >= GROUND) {
      if (!fighter.grounded && fighter.vy > 180) showEffect('dust', fighter.x, GROUND - 3, fighter.side === 'player' ? '#79cffa' : '#ef7a70', .8, .3);
      fighter.y = GROUND;
      fighter.vy = 0;
      fighter.grounded = true;
    } else {
      fighter.grounded = false;
    }
    fighter.facing = fighter.x <= (isPlayer ? enemy.x : player.x) ? 1 : -1;
  }

  function separateFighters() {
    if (Math.abs(player.y - enemy.y) > 54) return;
    const difference = enemy.x - player.x;
    const minimum = 74;
    if (Math.abs(difference) < minimum) {
      const direction = difference >= 0 ? 1 : -1;
      const push = (minimum - Math.abs(difference)) * .5;
      player.x = clamp(player.x - direction * push, LEFT_EDGE, RIGHT_EDGE);
      enemy.x = clamp(enemy.x + direction * push, LEFT_EDGE, RIGHT_EDGE);
    }
  }

  function updateProjectiles(dt) {
    for (let i = projectiles.length - 1; i >= 0; i -= 1) {
      const projectile = projectiles[i];
      projectile.x += projectile.vx * dt;
      projectile.life -= dt;
      projectile.trail.push({ x: projectile.x, y: projectile.y });
      if (projectile.trail.length > 8) projectile.trail.shift();
      const target = projectile.owner.side === 'player' ? enemy : player;
      const collisionX = Math.abs(projectile.x - target.x) < projectile.radius + 31;
      const collisionY = Math.abs(projectile.y - (target.y - 87)) < 78;
      if (!projectile.hit && collisionX && collisionY) {
        projectile.hit = true;
        applyDamage(target, projectile.damage, projectile.owner, {
          kind: projectile.kind,
          knock: projectile.kind === 'blue' ? -projectile.knock : projectile.knock,
          stun: projectile.stun,
          ignoreGuard: false
        });
        if (projectile.kind === 'red') {
          showEffect('burst', projectile.x, projectile.y, '#ff675d', 1.55, .52);
          cameraShake = Math.max(cameraShake, .34);
        } else if (projectile.kind === 'blue') {
          showEffect('pull', projectile.x, projectile.y, '#64d5ff', 1.25, .48);
        } else {
          showEffect('slashHit', projectile.x, projectile.y, projectile.kind === 'purple' ? '#e3d8ff' : '#ff9386', 1.1, .4);
        }
        if (projectile.kind !== 'purple') projectile.life = 0;
      }
      if (projectile.life <= 0 || projectile.x < -90 || projectile.x > W + 90) projectiles.splice(i, 1);
    }
  }

  function update(dt) {
    visualTime += dt;
    if (mode !== 'playing') {
      if (domainEffect) {
        domainEffect.life -= dt;
        if (domainEffect.life <= 0) domainEffect = null;
      }
      updateVisuals(dt);
      return;
    }

    matchTime += dt;
    timeLeft -= dt;
    if (messageTimer > 0) messageTimer -= dt;
    if (comboDisplayTimer > 0) comboDisplayTimer -= dt;
    if (player.comboTimer > 0) {
      player.comboTimer -= dt;
      if (player.comboTimer <= 0) player.combo = 0;
    }
    for (const fighter of [player, enemy]) {
      fighter.hitstun = Math.max(0, fighter.hitstun - dt);
      fighter.invuln = Math.max(0, fighter.invuln - dt);
      fighter.castTimer = Math.max(0, fighter.castTimer - dt);
      fighter.damageFlash = Math.max(0, fighter.damageFlash - dt);
      fighter.hitPulse = Math.max(0, fighter.hitPulse - dt);
      for (const key of Object.keys(fighter.cooldowns)) fighter.cooldowns[key] = Math.max(0, fighter.cooldowns[key] - dt);
    }
    updateEnemyAI(dt);
    updateMovement(player, dt, true);
    updateMovement(enemy, dt, false);
    separateFighters();
    updateMelee(player, enemy, dt);
    updateMelee(enemy, player, dt);
    updateProjectiles(dt);
    if (domainEffect) {
      domainEffect.life -= dt;
      if (domainEffect.life <= 0) domainEffect = null;
    }
    updateVisuals(dt);
    cameraShake = Math.max(0, cameraShake - dt * 1.6);
    screenFlash = Math.max(0, screenFlash - dt * 1.5);
    if (timeLeft <= 0 || player.hp <= 0 || enemy.hp <= 0) finishRound();
    hudTimer -= dt;
    if (hudTimer <= 0) {
      updateHud();
      hudTimer = .08;
    }
  }

  function updateVisuals(dt) {
    for (const particle of ambient) {
      particle.y -= particle.speed * dt;
      particle.x += Math.sin(visualTime * .8 + particle.phase) * particle.drift * dt;
      if (particle.y < 140) {
        particle.y = 620 + Math.random() * 70;
        particle.x = Math.random() * W;
      }
    }
    for (let i = effects.length - 1; i >= 0; i -= 1) {
      effects[i].life -= dt;
      if (effects[i].life <= 0) effects.splice(i, 1);
    }
    for (let i = floaters.length - 1; i >= 0; i -= 1) {
      const floater = floaters[i];
      floater.life -= dt;
      floater.y += floater.vy * dt;
      if (floater.life <= 0) floaters.splice(i, 1);
    }
  }

  function drawBackground() {
    const sky = ctx.createLinearGradient(0, 0, 0, 540);
    sky.addColorStop(0, '#080d19');
    sky.addColorStop(.49, '#141a29');
    sky.addColorStop(1, '#32303a');
    ctx.fillStyle = sky;
    ctx.fillRect(0, 0, W, H);

    const blueGlow = ctx.createRadialGradient(275, 325, 8, 275, 325, 350);
    blueGlow.addColorStop(0, 'rgba(49,145,202,.23)');
    blueGlow.addColorStop(1, 'rgba(40,120,174,0)');
    ctx.fillStyle = blueGlow;
    ctx.fillRect(0, 125, 640, 390);
    const redGlow = ctx.createRadialGradient(1040, 330, 4, 1040, 330, 375);
    redGlow.addColorStop(0, 'rgba(205,67,63,.19)');
    redGlow.addColorStop(1, 'rgba(177,55,52,0)');
    ctx.fillStyle = redGlow;
    ctx.fillRect(650, 130, 630, 400);

    ctx.save();
    for (const star of stars) {
      const pulse = .45 + Math.sin(visualTime * 1.25 + star.phase) * .28;
      ctx.globalAlpha = pulse;
      ctx.fillStyle = star.phase > 3 ? '#d6a7a0' : '#b9dff0';
      ctx.beginPath();
      ctx.arc(star.x, star.y, star.r, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.globalAlpha = 1;
    ctx.restore();

    drawMoon(280, 293, 42, '#b8eaff', 'rgba(102,196,236,.3)');
    drawMoon(1010, 306, 53, '#f0a395', 'rgba(219,93,80,.25)');
    drawCloud(160 + Math.sin(visualTime * .06) * 11, 290, 1.05, 'rgba(63,88,111,.2)');
    drawCloud(580 + Math.sin(visualTime * .04 + 1) * 15, 246, .72, 'rgba(79,83,103,.14)');
    drawCloud(970 + Math.sin(visualTime * .045 + 2) * 13, 336, .82, 'rgba(129,71,78,.14)');

    drawSkyline();
    drawShrine();
    drawDistantPowerLines();
    drawFloor();
    drawAmbientParticles();
  }

  function drawMoon(x, y, radius, color, glowColor) {
    const glow = ctx.createRadialGradient(x, y, radius * .12, x, y, radius * 2.8);
    glow.addColorStop(0, glowColor);
    glow.addColorStop(1, 'rgba(0,0,0,0)');
    ctx.fillStyle = glow;
    ctx.fillRect(x - radius * 3, y - radius * 3, radius * 6, radius * 6);
    ctx.fillStyle = color;
    ctx.globalAlpha = .7;
    ctx.beginPath();
    ctx.arc(x, y, radius, 0, Math.PI * 2);
    ctx.fill();
    ctx.globalAlpha = 1;
    ctx.fillStyle = 'rgba(21,31,48,.25)';
    ctx.beginPath();
    ctx.arc(x + radius * .32, y - radius * .13, radius * .86, .35, 5.55);
    ctx.fill();
  }

  function drawCloud(x, y, scale, color) {
    ctx.save();
    ctx.translate(x, y);
    ctx.scale(scale, scale * .5);
    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.ellipse(0, 0, 104, 22, 0, 0, Math.PI * 2);
    ctx.ellipse(-43, -10, 49, 21, -.12, 0, Math.PI * 2);
    ctx.ellipse(24, -16, 57, 29, 0, 0, Math.PI * 2);
    ctx.ellipse(63, -4, 44, 19, .08, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }

  function drawSkyline() {
    for (let i = 0; i < buildings.length; i += 1) {
      const b = buildings[i];
      const top = b.floor - b.height;
      const palettes = ['#111927', '#151b27', '#1a1d2a', '#151923'];
      ctx.fillStyle = palettes[b.tone];
      ctx.fillRect(b.x, top, b.width, b.height + 25);
      ctx.fillStyle = 'rgba(126,153,176,.15)';
      ctx.fillRect(b.x + 2, top + 7, Math.max(2, b.width - 4), 1);
      if (i % 4 === 1) {
        ctx.fillStyle = '#202736';
        ctx.fillRect(b.x + b.width * .3, top - 12, 3, 12);
        ctx.fillRect(b.x + b.width * .3 - 10, top - 5, 22, 2);
      }
      for (let wy = top + 14; wy < b.floor - 5; wy += 13) {
        for (let wx = b.x + 6; wx < b.x + b.width - 4; wx += 11) {
          const lit = ((Math.floor(wx * .7 + wy * .3) + i * 7) % 5 === 0) || (b.lit > .82 && (Math.floor(wx + wy) % 3 === 0));
          if (!lit) continue;
          ctx.fillStyle = i % 2 ? 'rgba(224,174,113,.32)' : 'rgba(111,189,221,.29)';
          ctx.fillRect(wx, wy, 3, 5);
        }
      }
    }
    const haze = ctx.createLinearGradient(0, 355, 0, 512);
    haze.addColorStop(0, 'rgba(127,126,139,0)');
    haze.addColorStop(1, 'rgba(22,28,39,.42)');
    ctx.fillStyle = haze;
    ctx.fillRect(0, 345, W, 170);
    ctx.fillStyle = 'rgba(10,15,24,.72)';
    ctx.fillRect(0, 492, W, 42);
  }

  function drawShrine() {
    ctx.save();
    ctx.globalAlpha = .58;
    ctx.translate(1000, 0);
    ctx.fillStyle = '#281a23';
    ctx.fillRect(24, 397, 15, 93);
    ctx.fillRect(142, 397, 15, 93);
    ctx.beginPath();
    ctx.moveTo(0, 397); ctx.lineTo(13, 380); ctx.lineTo(160, 380); ctx.lineTo(177, 398); ctx.lineTo(164, 406); ctx.lineTo(10, 406); ctx.closePath();
    ctx.fill();
    ctx.fillStyle = 'rgba(238,94,83,.48)';
    ctx.fillRect(8, 403, 158, 5);
    ctx.fillStyle = '#19141d';
    ctx.fillRect(61, 420, 61, 70);
    ctx.fillRect(47, 414, 89, 8);
    ctx.strokeStyle = 'rgba(224,86,75,.37)';
    ctx.lineWidth = 3;
    ctx.beginPath(); ctx.moveTo(49, 434); ctx.lineTo(130, 472); ctx.moveTo(130, 434); ctx.lineTo(48, 472); ctx.stroke();
    ctx.restore();
  }

  function drawDistantPowerLines() {
    ctx.strokeStyle = 'rgba(75,92,111,.26)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, 350); ctx.bezierCurveTo(260, 328, 450, 357, 680, 341);
    ctx.moveTo(640, 347); ctx.bezierCurveTo(870, 330, 1070, 352, 1280, 333);
    ctx.stroke();
    ctx.strokeStyle = 'rgba(79,100,119,.18)';
    ctx.beginPath();
    ctx.moveTo(180, 372); ctx.quadraticCurveTo(440, 350, 650, 370);
    ctx.moveTo(650, 365); ctx.quadraticCurveTo(920, 345, 1150, 370);
    ctx.stroke();
  }

  function drawFloor() {
    ctx.beginPath();
    ctx.moveTo(0, 468);
    ctx.lineTo(W, 468);
    ctx.lineTo(W, H);
    ctx.lineTo(0, H);
    ctx.closePath();
    const floor = ctx.createLinearGradient(0, 470, 0, H);
    floor.addColorStop(0, '#34323a');
    floor.addColorStop(.23, '#24252e');
    floor.addColorStop(.68, '#141a24');
    floor.addColorStop(1, '#090e17');
    ctx.fillStyle = floor;
    ctx.fill();

    const horizonGlow = ctx.createLinearGradient(0, 465, 0, 515);
    horizonGlow.addColorStop(0, 'rgba(242,167,128,.09)');
    horizonGlow.addColorStop(1, 'rgba(242,167,128,0)');
    ctx.fillStyle = horizonGlow;
    ctx.fillRect(0, 464, W, 54);

    ctx.save();
    ctx.lineWidth = 1;
    for (let i = -8; i <= 8; i += 1) {
      const bottomX = 640 + i * 116;
      ctx.strokeStyle = i % 2 ? 'rgba(132,150,173,.095)' : 'rgba(115,190,222,.075)';
      ctx.beginPath();
      ctx.moveTo(640 + i * 16, 473);
      ctx.lineTo(bottomX, 720);
      ctx.stroke();
    }
    [489, 503, 526, 558, 601, 662, 711].forEach((y, i) => {
      ctx.strokeStyle = `rgba(150,163,180,${.105 - i * .009})`;
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(W, y + (y - 470) * .035);
      ctx.stroke();
    });
    ctx.restore();

    drawCrack(142, 534, 1.05, -1);
    drawCrack(488, 500, .7, 1);
    drawCrack(801, 562, 1.25, -1);
    drawCrack(1090, 500, .78, 1);
    drawRubble(84, 583, .95, '#454550');
    drawRubble(1143, 550, 1.13, '#433942');
    drawRubble(659, 679, .68, '#44434a');

    for (const side of [{ x: player.x, color: 'rgba(57,166,225,.16)' }, { x: enemy.x, color: 'rgba(224,72,66,.14)' }]) {
      const glow = ctx.createRadialGradient(side.x, GROUND - 2, 1, side.x, GROUND - 2, 130);
      glow.addColorStop(0, side.color);
      glow.addColorStop(1, 'rgba(0,0,0,0)');
      ctx.fillStyle = glow;
      ctx.fillRect(side.x - 140, GROUND - 90, 280, 160);
    }
  }

  function drawCrack(x, y, scale, direction) {
    ctx.save();
    ctx.translate(x, y);
    ctx.scale(scale * direction, scale);
    ctx.strokeStyle = 'rgba(6,10,16,.73)';
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.moveTo(0, 0); ctx.lineTo(17, 10); ctx.lineTo(29, 5); ctx.lineTo(41, 23); ctx.lineTo(59, 28);
    ctx.moveTo(28, 6); ctx.lineTo(26, -11); ctx.lineTo(39, -21);
    ctx.moveTo(41, 23); ctx.lineTo(35, 38); ctx.lineTo(46, 47);
    ctx.stroke();
    ctx.restore();
  }

  function drawRubble(x, y, scale, color) {
    ctx.save();
    ctx.translate(x, y);
    ctx.scale(scale, scale);
    ctx.fillStyle = color;
    ctx.beginPath();
    ctx.moveTo(-30, 12); ctx.lineTo(-22, -5); ctx.lineTo(-7, -12); ctx.lineTo(1, -1); ctx.lineTo(15, -10); ctx.lineTo(29, 3); ctx.lineTo(34, 14); ctx.closePath();
    ctx.fill();
    ctx.fillStyle = 'rgba(185,190,194,.12)';
    ctx.beginPath(); ctx.moveTo(-22, -4); ctx.lineTo(-7, -12); ctx.lineTo(-1, -2); ctx.closePath(); ctx.fill();
    ctx.restore();
  }

  function drawAmbientParticles() {
    ctx.save();
    for (const particle of ambient) {
      const alpha = .18 + (Math.sin(visualTime * 1.6 + particle.phase) + 1) * .13;
      ctx.globalAlpha = alpha;
      ctx.fillStyle = particle.tint === 'blue' ? '#8ddcff' : '#ff9b83';
      ctx.beginPath();
      ctx.arc(particle.x, particle.y, particle.size, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.globalAlpha = 1;
    ctx.restore();
  }

  function drawFighter(fighter) {
    const isPlayer = fighter.side === 'player';
    const moving = Math.min(1, Math.abs(fighter.vx) / 160);
    const stride = Math.sin(visualTime * 11 + fighter.phase) * 9 * moving;
    const bob = fighter.grounded ? Math.sin(visualTime * 4.5 + fighter.phase) * 1.4 * (1 - moving) : 0;
    const jumpHeight = GROUND - fighter.y;
    const scale = 1 + Math.min(.12, jumpHeight / 1500);

    ctx.save();
    ctx.translate(fighter.x, fighter.y + bob);
    ctx.scale(fighter.facing, 1);
    ctx.scale(scale, scale);

    ctx.save();
    ctx.globalAlpha = .38;
    ctx.fillStyle = '#03060b';
    ctx.beginPath();
    ctx.ellipse(0, 2 + jumpHeight * .045, 43 + jumpHeight * .12, 9, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();

    const auraColor = isPlayer ? 'rgba(87,190,244,' : 'rgba(237,81,76,';
    if (fighter.energy > 22 || fighter.castTimer > 0 || fighter.hitstun > 0) {
      const auraAlpha = .045 + Math.min(.09, fighter.energy / 850) + (fighter.castTimer > 0 ? .08 : 0);
      const glow = ctx.createRadialGradient(0, -88, 9, 0, -88, 94);
      glow.addColorStop(0, auraColor + `${auraAlpha})`);
      glow.addColorStop(1, auraColor + '0)');
      ctx.fillStyle = glow;
      ctx.fillRect(-100, -192, 200, 200);
    }

    if (fighter.damageFlash > 0) {
      ctx.globalAlpha = Math.min(.52, fighter.damageFlash * 3.5);
      ctx.fillStyle = '#fff';
      ctx.beginPath(); ctx.ellipse(0, -83, 44, 78, 0, 0, Math.PI * 2); ctx.fill();
      ctx.globalAlpha = 1;
    }

    const coat = isPlayer ? '#101b2b' : '#21141a';
    const trim = isPlayer ? '#3d708c' : '#8f3435';
    const pants = isPlayer ? '#111927' : '#21171d';
    const skin = isPlayer ? '#d9bca9' : '#e5bba8';
    const hair = isPlayer ? '#e8eff2' : '#c97869';
    const shoe = '#0b1119';
    const attack = fighter.attack;
    const attackPhase = attack ? clamp(attack.elapsed / attack.duration, 0, 1) : 0;
    const swinging = !!attack;
    const reach = swinging ? Math.sin(attackPhase * Math.PI) : 0;
    const frontArmX = swinging ? 31 + reach * (attack.kind === 'heavy' || attack.kind === 'cleave' ? 43 : 30) : 30 + stride * .45;
    const frontArmY = swinging ? -91 - reach * (attack.kind === 'heavy' || attack.kind === 'cleave' ? 20 : 5) : -69 + Math.abs(stride) * .2;
    const rearArmX = -29 - stride * .4;
    const rearArmY = -65 - Math.abs(stride) * .15;

    // Back leg and forward leg.
    drawLimb(-9, -50, -14 - stride * .65, -25, -18 - stride, -1, 13, pants, trim);
    drawBoot(-18 - stride, -2, shoe, trim);
    drawLimb(10, -51, 13 + stride * .65, -27, 15 + stride, -1, 14, pants, trim);
    drawBoot(15 + stride, -2, shoe, trim);

    // Back arm, then the high-collar uniform silhouette.
    drawLimb(-19, -100, lerp(-25, rearArmX, .48), -83, rearArmX, rearArmY, 12, coat, trim);
    ctx.fillStyle = coat;
    ctx.beginPath();
    if (isPlayer) {
      ctx.moveTo(-21, -107); ctx.lineTo(21, -107); ctx.lineTo(26, -70); ctx.lineTo(34, -49);
      ctx.lineTo(18, -44); ctx.lineTo(0, -52); ctx.lineTo(-17, -44); ctx.lineTo(-34, -49); ctx.lineTo(-25, -72); ctx.closePath();
    } else {
      ctx.moveTo(-23, -104); ctx.lineTo(22, -104); ctx.lineTo(29, -72); ctx.lineTo(27, -49);
      ctx.lineTo(4, -45); ctx.lineTo(-23, -49); ctx.lineTo(-28, -76); ctx.closePath();
    }
    const torsoGradient = ctx.createLinearGradient(-30, -105, 28, -48);
    torsoGradient.addColorStop(0, isPlayer ? '#23364b' : '#432029');
    torsoGradient.addColorStop(.5, coat);
    torsoGradient.addColorStop(1, isPlayer ? '#0c1421' : '#160f16');
    ctx.fillStyle = torsoGradient;
    ctx.fill();
    ctx.strokeStyle = isPlayer ? 'rgba(132,216,255,.22)' : 'rgba(255,120,101,.23)';
    ctx.lineWidth = 1.4;
    ctx.stroke();

    if (isPlayer) {
      ctx.fillStyle = '#b5dce8';
      ctx.beginPath(); ctx.moveTo(-9, -105); ctx.lineTo(0, -91); ctx.lineTo(8, -105); ctx.lineTo(4, -67); ctx.lineTo(0, -60); ctx.lineTo(-4, -68); ctx.closePath(); ctx.fill();
      ctx.fillStyle = '#0a121f';
      ctx.beginPath(); ctx.moveTo(-22, -99); ctx.lineTo(-34, -104); ctx.lineTo(-33, -70); ctx.lineTo(-22, -61); ctx.closePath(); ctx.fill();
      ctx.beginPath(); ctx.moveTo(22, -99); ctx.lineTo(33, -104); ctx.lineTo(33, -71); ctx.lineTo(22, -61); ctx.closePath(); ctx.fill();
      ctx.fillStyle = 'rgba(120,204,238,.42)';
      ctx.fillRect(-2, -79, 4, 24);
    } else {
      ctx.strokeStyle = '#c64d4e';
      ctx.lineWidth = 3;
      ctx.beginPath(); ctx.moveTo(-15, -92); ctx.lineTo(14, -63); ctx.moveTo(13, -94); ctx.lineTo(-12, -65); ctx.stroke();
      ctx.fillStyle = '#2b151b';
      ctx.fillRect(-5, -55, 10, 4);
      ctx.strokeStyle = 'rgba(235,105,91,.45)';
      ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(-17, -75); ctx.lineTo(-8, -70); ctx.moveTo(16, -76); ctx.lineTo(7, -68); ctx.stroke();
    }

    // Front striking arm.
    drawLimb(18, -99, lerp(25, frontArmX, .48), lerp(-84, frontArmY, .5), frontArmX, frontArmY, 13, coat, trim);
    drawHand(frontArmX, frontArmY, skin, isPlayer ? '#d8e8ec' : '#4e2028');
    drawHand(rearArmX, rearArmY, skin, isPlayer ? '#d8e8ec' : '#4e2028');

    // Neck and face.
    ctx.fillStyle = skin;
    ctx.fillRect(-6, -124, 12, 17);
    ctx.beginPath();
    ctx.ellipse(0, -137, 22, 25, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = 'rgba(40,34,37,.22)';
    ctx.lineWidth = 1;
    ctx.beginPath(); ctx.ellipse(0, -137, 22, 25, 0, .2, 2.85); ctx.stroke();

    if (isPlayer) {
      // Signature dark blindfold and bright, unruly white hair.
      ctx.fillStyle = '#101a29';
      pathRoundRect(ctx, -23, -146, 46, 13, 5);
      ctx.fill();
      ctx.strokeStyle = 'rgba(135,221,255,.48)';
      ctx.lineWidth = 1.4;
      ctx.beginPath(); ctx.moveTo(-19, -139); ctx.lineTo(20, -140); ctx.stroke();
      ctx.fillStyle = hair;
      ctx.beginPath();
      ctx.moveTo(-25, -143); ctx.lineTo(-29, -163); ctx.lineTo(-17, -154); ctx.lineTo(-14, -174);
      ctx.lineTo(-5, -159); ctx.lineTo(2, -177); ctx.lineTo(8, -157); ctx.lineTo(20, -169);
      ctx.lineTo(18, -153); ctx.lineTo(31, -158); ctx.lineTo(23, -140); ctx.lineTo(16, -149);
      ctx.lineTo(8, -143); ctx.lineTo(-1, -151); ctx.lineTo(-9, -143); ctx.lineTo(-18, -151); ctx.closePath();
      ctx.fill();
      ctx.strokeStyle = 'rgba(121,151,171,.48)';
      ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(-14, -157); ctx.lineTo(-5, -150); ctx.moveTo(4, -159); ctx.lineTo(8, -150); ctx.moveTo(20, -155); ctx.lineTo(14, -149); ctx.stroke();
      ctx.strokeStyle = '#543d43';
      ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.moveTo(3, -127); ctx.lineTo(9, -128); ctx.stroke();
    } else {
      // Short rose hair, dark eyebrows and Sukuna's red facial markings.
      ctx.fillStyle = hair;
      ctx.beginPath();
      ctx.moveTo(-24, -144); ctx.lineTo(-28, -161); ctx.lineTo(-15, -155); ctx.lineTo(-14, -170);
      ctx.lineTo(-4, -159); ctx.lineTo(5, -171); ctx.lineTo(12, -157); ctx.lineTo(25, -164);
      ctx.lineTo(22, -146); ctx.lineTo(16, -151); ctx.lineTo(7, -145); ctx.lineTo(-1, -151);
      ctx.lineTo(-11, -144); ctx.closePath();
      ctx.fill();
      ctx.strokeStyle = '#9f3b3a';
      ctx.lineWidth = 2.5;
      ctx.beginPath();
      ctx.moveTo(-19, -140); ctx.lineTo(-5, -137); ctx.lineTo(-14, -131);
      ctx.moveTo(4, -139); ctx.lineTo(19, -143); ctx.lineTo(11, -134);
      ctx.moveTo(6, -129); ctx.lineTo(14, -126); ctx.moveTo(-16, -128); ctx.lineTo(-19, -122);
      ctx.stroke();
      ctx.strokeStyle = '#372025';
      ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.moveTo(-12, -132); ctx.lineTo(-5, -133); ctx.moveTo(7, -133); ctx.lineTo(14, -135); ctx.stroke();
      ctx.fillStyle = '#a94545';
      ctx.fillRect(-2, -117, 5, 2);
    }

    if (fighter.castTimer > 0) {
      const castColor = fighter.castKind === 'blue' ? '#71d6ff' : fighter.castKind === 'red' ? '#ff6c5f' : '#cdbaff';
      ctx.globalAlpha = .55 + Math.sin(visualTime * 18) * .18;
      ctx.shadowColor = castColor;
      ctx.shadowBlur = 19;
      ctx.fillStyle = castColor;
      ctx.beginPath(); ctx.arc(frontArmX + 8, frontArmY + 1, fighter.castKind === 'domain' ? 16 : 10, 0, Math.PI * 2); ctx.fill();
      ctx.shadowBlur = 0;
      ctx.globalAlpha = 1;
    }

    if (fighter.guard) {
      ctx.strokeStyle = isPlayer ? 'rgba(133,216,255,.7)' : 'rgba(255,125,112,.65)';
      ctx.lineWidth = 2;
      ctx.beginPath(); ctx.arc(0, -83, 52 + Math.sin(visualTime * 13) * 2, -1.2, 1.2); ctx.stroke();
    }

    if (attack) drawAttackArc(attack, attackPhase, isPlayer ? '#95e1ff' : '#ff786f');
    ctx.restore();
  }

  function drawLimb(x1, y1, x2, y2, x3, y3, width, color, trim) {
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.strokeStyle = '#080d14';
    ctx.lineWidth = width + 3;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.lineTo(x3, y3); ctx.stroke();
    ctx.strokeStyle = color;
    ctx.lineWidth = width;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.lineTo(x3, y3); ctx.stroke();
    ctx.strokeStyle = trim;
    ctx.globalAlpha = .55;
    ctx.lineWidth = Math.max(1, width * .14);
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
    ctx.globalAlpha = 1;
  }

  function drawBoot(x, y, color, trim) {
    ctx.fillStyle = '#080c12';
    pathRoundRect(ctx, x - 9, y - 8, 24, 10, 4); ctx.fill();
    ctx.fillStyle = color;
    pathRoundRect(ctx, x - 8, y - 10, 22, 9, 4); ctx.fill();
    ctx.fillStyle = trim;
    ctx.fillRect(x - 2, y - 10, 5, 2);
  }

  function drawHand(x, y, skin, glove) {
    ctx.fillStyle = glove;
    ctx.beginPath(); ctx.arc(x + 1, y + 1, 7.5, 0, Math.PI * 2); ctx.fill();
    ctx.fillStyle = skin;
    ctx.beginPath(); ctx.arc(x + 2, y, 4.2, 0, Math.PI * 2); ctx.fill();
  }

  function drawAttackArc(attack, progress, color) {
    if (progress < .08 || progress > .82) return;
    const alpha = Math.sin(progress * Math.PI) * .8;
    ctx.save();
    ctx.globalAlpha = alpha;
    ctx.strokeStyle = color;
    ctx.shadowColor = color;
    ctx.shadowBlur = 11;
    ctx.lineWidth = attack.kind === 'heavy' || attack.kind === 'cleave' ? 5 : 3;
    const start = attack.kind === 'heavy' || attack.kind === 'cleave' ? -1.15 : -1.65;
    const end = attack.kind === 'heavy' || attack.kind === 'cleave' ? .76 : .9;
    ctx.beginPath(); ctx.arc(17, -88, attack.kind === 'heavy' ? 63 : 48, start, end); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(21, -118); ctx.lineTo(73, -104); ctx.stroke();
    ctx.shadowBlur = 0;
    ctx.restore();
  }

  function drawDomainEffects() {
    if (domainWarning) {
      const warning = domainWarning;
      const p = warning.applied ? clamp(warning.life / .48, 0, 1) : 1 - clamp(warning.timer / 1.08, 0, 1);
      ctx.save();
      const pulse = .35 + Math.sin(visualTime * 23) * .13;
      ctx.globalAlpha = warning.applied ? p * .45 : pulse + p * .35;
      ctx.fillStyle = 'rgba(209,57,56,.15)';
      ctx.beginPath(); ctx.ellipse(warning.x, GROUND - 6, 440 * (.74 + p * .25), 35 + p * 13, 0, 0, Math.PI * 2); ctx.fill();
      ctx.strokeStyle = '#ff6159';
      ctx.lineWidth = warning.applied ? 3 : 2;
      ctx.setLineDash(warning.applied ? [] : [10, 8]);
      ctx.beginPath(); ctx.ellipse(warning.x, GROUND - 7, 440 * (.74 + p * .25), 26 + p * 13, 0, 0, Math.PI * 2); ctx.stroke();
      ctx.setLineDash([]);
      if (!warning.applied) {
        ctx.fillStyle = '#ffd1c8';
        ctx.font = '800 13px system-ui, sans-serif';
        ctx.textAlign = 'center';
        ctx.shadowColor = '#ff443f'; ctx.shadowBlur = 12;
        ctx.fillText('伏魔御厨子 · 跳跃闪避', warning.x, GROUND - 42);
        ctx.shadowBlur = 0;
      }
      ctx.restore();
    }

    if (domainEffect) {
      const p = clamp(domainEffect.life / domainEffect.max, 0, 1);
      const strength = Math.sin((1 - p) * Math.PI) * .18 + p * .12;
      ctx.save();
      ctx.fillStyle = `rgba(14,34,83,${.28 + strength})`;
      ctx.fillRect(0, 142, W, H - 142);
      for (let i = 0; i < 7; i += 1) {
        const radius = 95 + i * 88 + Math.sin(visualTime * 2 + i) * 8;
        ctx.globalAlpha = .2 + p * .18;
        ctx.strokeStyle = i % 2 ? '#81cfff' : '#d2c5ff';
        ctx.lineWidth = i % 3 === 0 ? 2 : 1;
        ctx.beginPath(); ctx.ellipse(640, 388, radius, radius * .48, (i - 3) * .035, 0, Math.PI * 2); ctx.stroke();
      }
      ctx.globalAlpha = .28 + p * .23;
      ctx.strokeStyle = '#c8e7ff';
      ctx.lineWidth = 1;
      for (let i = 0; i < 12; i += 1) {
        const x = 100 + i * 98 + Math.sin(visualTime * 3 + i) * 12;
        ctx.beginPath(); ctx.moveTo(x, 175); ctx.lineTo(640 + (x - 640) * .62, 610); ctx.stroke();
      }
      ctx.globalAlpha = .92;
      ctx.fillStyle = '#e7f5ff';
      ctx.font = '900 24px system-ui, sans-serif';
      ctx.textAlign = 'center';
      ctx.shadowColor = '#7ccfff'; ctx.shadowBlur = 24;
      ctx.fillText('無量空処', 640, 186);
      ctx.shadowBlur = 0;
      ctx.restore();
    }
  }

  function drawProjectiles() {
    for (const projectile of projectiles) {
      const color = projectile.kind === 'blue' ? '#78ddff' : projectile.kind === 'red' ? '#ff625a' : projectile.kind === 'purple' ? '#d4baff' : '#ff786f';
      ctx.save();
      if (projectile.kind === 'cleave') {
        ctx.translate(projectile.x, projectile.y);
        ctx.rotate(projectile.vx < 0 ? Math.PI : 0);
        ctx.globalAlpha = .88;
        ctx.shadowColor = color; ctx.shadowBlur = 16;
        ctx.strokeStyle = color; ctx.lineWidth = 3;
        ctx.beginPath(); ctx.moveTo(-25, 9); ctx.quadraticCurveTo(-4, -12, 31, -6); ctx.stroke();
        ctx.strokeStyle = 'rgba(255,224,215,.88)'; ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(-16, 14); ctx.quadraticCurveTo(1, -3, 25, -3); ctx.stroke();
      } else {
        for (let i = 0; i < projectile.trail.length; i += 1) {
          const point = projectile.trail[i];
          ctx.globalAlpha = (i / projectile.trail.length) * .35;
          ctx.fillStyle = color;
          ctx.beginPath(); ctx.arc(point.x, point.y, projectile.radius * (i / projectile.trail.length) * .7, 0, Math.PI * 2); ctx.fill();
        }
        ctx.globalAlpha = .92;
        ctx.shadowColor = color;
        ctx.shadowBlur = projectile.kind === 'purple' ? 36 : 21;
        if (projectile.kind === 'blue') {
          const glow = ctx.createRadialGradient(projectile.x, projectile.y, 2, projectile.x, projectile.y, projectile.radius * 1.8);
          glow.addColorStop(0, '#f2ffff'); glow.addColorStop(.2, '#8de7ff'); glow.addColorStop(.65, '#3594e3'); glow.addColorStop(1, 'rgba(42,116,220,0)');
          ctx.fillStyle = glow;
          ctx.beginPath(); ctx.arc(projectile.x, projectile.y, projectile.radius * 1.8, 0, Math.PI * 2); ctx.fill();
          ctx.strokeStyle = 'rgba(196,244,255,.88)'; ctx.lineWidth = 2;
          ctx.beginPath(); ctx.arc(projectile.x, projectile.y, projectile.radius * (.78 + Math.sin(visualTime * 15) * .08), 0, Math.PI * 2); ctx.stroke();
        } else if (projectile.kind === 'red') {
          ctx.translate(projectile.x, projectile.y);
          ctx.rotate(visualTime * 2.4);
          ctx.fillStyle = '#ff6e5e';
          ctx.beginPath();
          for (let i = 0; i < 12; i += 1) {
            const angle = i * Math.PI / 6;
            const radius = i % 2 === 0 ? projectile.radius * 1.25 : projectile.radius * .68;
            if (i === 0) ctx.moveTo(Math.cos(angle) * radius, Math.sin(angle) * radius);
            else ctx.lineTo(Math.cos(angle) * radius, Math.sin(angle) * radius);
          }
          ctx.closePath(); ctx.fill();
          ctx.fillStyle = '#ffe3cd'; ctx.beginPath(); ctx.arc(0, 0, projectile.radius * .38, 0, Math.PI * 2); ctx.fill();
        } else {
          ctx.translate(projectile.x, projectile.y);
          ctx.rotate(projectile.vx < 0 ? Math.PI : 0);
          const pulse = 1 + Math.sin(visualTime * 22) * .07;
          ctx.scale(pulse, 1);
          const beam = ctx.createLinearGradient(-58, 0, 58, 0);
          beam.addColorStop(0, 'rgba(183,151,255,0)'); beam.addColorStop(.26, '#b28bff'); beam.addColorStop(.52, '#ffffff'); beam.addColorStop(.75, '#bbf2ff'); beam.addColorStop(1, 'rgba(153,223,255,0)');
          ctx.fillStyle = beam;
          ctx.beginPath(); ctx.ellipse(0, 0, 62, projectile.radius * 1.4, 0, 0, Math.PI * 2); ctx.fill();
        }
      }
      ctx.restore();
    }
  }

  function drawEffects() {
    for (const effect of effects) {
      const progress = 1 - effect.life / effect.max;
      const alpha = clamp(effect.life / effect.max, 0, 1);
      const radius = (14 + progress * 46) * effect.size;
      ctx.save();
      ctx.globalAlpha = alpha;
      if (effect.kind === 'impact' || effect.kind === 'block' || effect.kind === 'evade' || effect.kind === 'slashHit') {
        ctx.strokeStyle = effect.color;
        ctx.shadowColor = effect.color; ctx.shadowBlur = effect.kind === 'block' ? 9 : 16;
        ctx.lineWidth = effect.kind === 'block' ? 2 : 3;
        ctx.beginPath(); ctx.arc(effect.x, effect.y, radius, 0, Math.PI * 2); ctx.stroke();
        for (let i = 0; i < 6; i += 1) {
          const angle = i * Math.PI / 3 + effect.phase;
          ctx.beginPath(); ctx.moveTo(effect.x + Math.cos(angle) * radius * .35, effect.y + Math.sin(angle) * radius * .35);
          ctx.lineTo(effect.x + Math.cos(angle) * radius * 1.35, effect.y + Math.sin(angle) * radius * 1.35); ctx.stroke();
        }
      } else if (effect.kind === 'burst' || effect.kind === 'domainImpact') {
        const gradient = ctx.createRadialGradient(effect.x, effect.y, 0, effect.x, effect.y, radius * 1.8);
        gradient.addColorStop(0, effect.color); gradient.addColorStop(.25, `${effect.color}aa`); gradient.addColorStop(1, `${effect.color}00`);
        ctx.fillStyle = gradient;
        ctx.beginPath(); ctx.arc(effect.x, effect.y, radius * 1.8, 0, Math.PI * 2); ctx.fill();
        ctx.strokeStyle = effect.color; ctx.lineWidth = 3;
        ctx.beginPath(); ctx.arc(effect.x, effect.y, radius, 0, Math.PI * 2); ctx.stroke();
      } else if (effect.kind === 'dust') {
        ctx.fillStyle = effect.color;
        for (let i = 0; i < 7; i += 1) {
          const angle = i / 7 * Math.PI * 2 + effect.phase;
          const r = progress * 25 * effect.size;
          ctx.beginPath(); ctx.arc(effect.x + Math.cos(angle) * r, effect.y + Math.sin(angle) * r * .35, 2.5 * (1 - progress), 0, Math.PI * 2); ctx.fill();
        }
      } else if (effect.kind === 'pull') {
        ctx.strokeStyle = effect.color; ctx.lineWidth = 2;
        for (let i = 0; i < 4; i += 1) {
          ctx.beginPath(); ctx.arc(effect.x, effect.y, radius * (.55 + i * .25), visualTime * 3 + i, visualTime * 3 + i + 1.4); ctx.stroke();
        }
      } else {
        ctx.fillStyle = effect.color;
        ctx.shadowColor = effect.color; ctx.shadowBlur = 18;
        ctx.beginPath(); ctx.arc(effect.x, effect.y, (4 + 7 * alpha) * effect.size, 0, Math.PI * 2); ctx.fill();
      }
      ctx.shadowBlur = 0;
      ctx.restore();
    }
    for (const floater of floaters) {
      ctx.save();
      ctx.globalAlpha = clamp(floater.life / floater.max, 0, 1);
      ctx.textAlign = 'center';
      ctx.font = '900 17px system-ui, sans-serif';
      ctx.lineWidth = 3;
      ctx.strokeStyle = 'rgba(10,14,23,.76)';
      ctx.strokeText(floater.text, floater.x, floater.y);
      ctx.fillStyle = floater.color;
      ctx.shadowColor = floater.color; ctx.shadowBlur = 10;
      ctx.fillText(floater.text, floater.x, floater.y);
      ctx.restore();
    }
  }

  function drawHealthPanel(x, y, width, side, fighter) {
    const isPlayer = side === 'player';
    const color = isPlayer ? '#5ec9f5' : '#ee7168';
    const accent = isPlayer ? 'rgba(99,202,246,.18)' : 'rgba(238,113,104,.17)';
    const gradient = ctx.createLinearGradient(x, y, x + width, y + 106);
    gradient.addColorStop(0, 'rgba(17,25,39,.93)');
    gradient.addColorStop(1, 'rgba(9,14,23,.88)');
    pathRoundRect(ctx, x, y, width, 111, 12);
    ctx.fillStyle = gradient; ctx.fill();
    ctx.strokeStyle = isPlayer ? 'rgba(101,199,239,.29)' : 'rgba(240,118,107,.28)';
    ctx.lineWidth = 1; ctx.stroke();
    ctx.fillStyle = color; ctx.globalAlpha = .72;
    ctx.fillRect(isPlayer ? x + 13 : x + width - 16, y + 13, 3, 20);
    ctx.globalAlpha = 1;
    ctx.fillStyle = isPlayer ? '#83d9fa' : '#ffa097';
    ctx.font = '800 9px system-ui, sans-serif';
    ctx.textAlign = isPlayer ? 'left' : 'right';
    ctx.fillText(isPlayer ? 'SIX EYES · LIMITLESS' : 'KING OF CURSES · RYOMEN', isPlayer ? x + 27 : x + width - 26, y + 21);
    ctx.fillStyle = '#f2f4f4';
    ctx.font = '900 25px "PingFang SC", "Microsoft YaHei", system-ui, sans-serif';
    ctx.fillText(isPlayer ? '五条悟' : '两面宿傩', isPlayer ? x + 24 : x + width - 24, y + 54);
    ctx.fillStyle = '#8997a8';
    ctx.font = '700 8px system-ui, sans-serif';
    ctx.fillText(isPlayer ? 'GOJO SATORU' : 'RYOMEN SUKUNA', isPlayer ? x + 111 : x + width - 111, y + 52);

    const barX = x + 16;
    const barY = y + 66;
    const barWidth = width - 32;
    pathRoundRect(ctx, barX, barY, barWidth, 13, 6);
    ctx.fillStyle = 'rgba(2,5,10,.72)'; ctx.fill();
    const hp = clamp(fighter.hp / fighter.maxHp, 0, 1);
    const hpWidth = Math.max(0, barWidth * hp);
    const hpGradient = ctx.createLinearGradient(barX, barY, barX + barWidth, barY);
    if (isPlayer) {
      hpGradient.addColorStop(0, '#53bce8'); hpGradient.addColorStop(1, '#9ce6ff');
    } else {
      hpGradient.addColorStop(0, '#b84e51'); hpGradient.addColorStop(1, '#ff9a82');
    }
    if (hpWidth > 0) {
      pathRoundRect(ctx, isPlayer ? barX : barX + barWidth - hpWidth, barY, hpWidth, 13, 6);
      ctx.fillStyle = hpGradient; ctx.shadowColor = color; ctx.shadowBlur = 8; ctx.fill(); ctx.shadowBlur = 0;
    }
    ctx.fillStyle = '#f4f6f7';
    ctx.font = '800 8px system-ui, sans-serif';
    ctx.textAlign = isPlayer ? 'right' : 'left';
    ctx.fillText(`${Math.ceil(fighter.hp)} / 100`, isPlayer ? x + width - 17 : x + 17, y + 62);

    ctx.fillStyle = '#8493a4';
    ctx.font = '800 7px system-ui, sans-serif';
    ctx.textAlign = 'left';
    ctx.fillText(isPlayer ? '咒力' : '呪力', x + 16, y + 97);
    const energyX = x + 48;
    const energyWidth = width - 64;
    pathRoundRect(ctx, energyX, y + 91, energyWidth, 5, 3);
    ctx.fillStyle = 'rgba(1,5,11,.65)'; ctx.fill();
    const eWidth = energyWidth * clamp(fighter.energy / 100, 0, 1);
    if (eWidth > 0) {
      pathRoundRect(ctx, isPlayer ? energyX : energyX + energyWidth - eWidth, y + 91, eWidth, 5, 3);
      ctx.fillStyle = isPlayer ? '#7acfff' : '#f4776c'; ctx.fill();
    }
    ctx.fillStyle = accent;
    ctx.fillRect(x + 16, y + 104, width - 32, 1);
  }

  function drawHud() {
    // On compact viewports, the CSS-sized HUD above the canvas is much easier to read
    // than shrinking these desktop labels into a phone-sized 16:9 canvas.
    if (window.innerWidth <= 820) return;
    drawHealthPanel(27, 18, 431, 'player', player);
    drawHealthPanel(822, 18, 431, 'enemy', enemy);

    pathRoundRect(ctx, 507, 23, 266, 102, 15);
    const center = ctx.createLinearGradient(507, 23, 773, 125);
    center.addColorStop(0, 'rgba(23,29,42,.94)'); center.addColorStop(1, 'rgba(12,16,25,.94)');
    ctx.fillStyle = center; ctx.fill();
    ctx.strokeStyle = 'rgba(221,224,226,.12)'; ctx.lineWidth = 1; ctx.stroke();
    ctx.textAlign = 'center';
    ctx.fillStyle = '#8995a5'; ctx.font = '800 8px system-ui, sans-serif';
    ctx.fillText(`ROUND ${String(round).padStart(2, '0')}  ·  BEST OF THREE`, 640, 44);
    const seconds = Math.max(0, Math.ceil(timeLeft));
    const timeText = `0${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, '0')}`;
    ctx.fillStyle = seconds <= 10 ? '#ff9b87' : '#f1f1ee';
    ctx.font = '900 29px ui-monospace, SFMono-Regular, Menlo, monospace';
    ctx.fillText(timeText, 640, 79);
    ctx.fillStyle = '#6f7b8b'; ctx.font = '700 7px system-ui, sans-serif';
    ctx.fillText('回合胜场', 640, 95);
    for (let i = 0; i < 2; i += 1) {
      ctx.beginPath(); ctx.arc(605 + i * 15, 109, 4.2, 0, Math.PI * 2);
      ctx.fillStyle = i < wins.player ? '#76d8ff' : 'rgba(125,190,220,.18)'; ctx.fill();
      ctx.beginPath(); ctx.arc(660 + i * 15, 109, 4.2, 0, Math.PI * 2);
      ctx.fillStyle = i < wins.enemy ? '#ff8478' : 'rgba(223,126,120,.18)'; ctx.fill();
    }
    if (comboDisplay > 1 && comboDisplayTimer > 0) {
      ctx.textAlign = 'left';
      ctx.globalAlpha = Math.min(1, comboDisplayTimer * 2);
      ctx.fillStyle = '#c9f1ff';
      ctx.font = '900 17px system-ui, sans-serif';
      ctx.shadowColor = '#6bd0ff'; ctx.shadowBlur = 12;
      ctx.fillText(`${comboDisplay} HIT`, 50, 157);
      ctx.shadowBlur = 0; ctx.globalAlpha = 1;
    }
  }

  function render() {
    ctx.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);
    ctx.clearRect(0, 0, W, H);
    drawBackground();

    ctx.save();
    if (cameraShake > .005) {
      const intensity = cameraShake * 11;
      ctx.translate(rand(-intensity, intensity), rand(-intensity * .6, intensity * .6));
    }
    drawDomainEffects();
    const fighters = [player, enemy].sort((a, b) => a.y - b.y);
    fighters.forEach(drawFighter);
    drawProjectiles();
    drawEffects();
    ctx.restore();

    if (screenFlash > 0) {
      ctx.globalAlpha = screenFlash * .5;
      ctx.fillStyle = '#d9f4ff';
      ctx.fillRect(0, 138, W, H - 138);
      ctx.globalAlpha = 1;
    }
    drawHud();
    const vignette = ctx.createRadialGradient(640, 400, 220, 640, 400, 780);
    vignette.addColorStop(.55, 'rgba(0,0,0,0)'); vignette.addColorStop(1, 'rgba(1,4,9,.32)');
    ctx.fillStyle = vignette; ctx.fillRect(0, 138, W, H - 138);
  }

  function frame(timestamp) {
    const now = timestamp / 1000;
    const dt = lastFrame ? clamp(now - lastFrame, 0, .04) : 0;
    lastFrame = now;
    update(dt);
    render();
    updateControllerButtons();
    requestAnimationFrame(frame);
  }

  function updateControllerButtons() {
    for (const [action, button] of holdButtons) button.classList.toggle('is-pressed', held(action));
    for (const [action, button] of actionButtons) {
      if (button.classList.contains('is-pressed') && !button.matches(':active')) button.classList.remove('is-pressed');
    }
  }

  function pressPointerButton(event, button) {
    event.preventDefault();
    const holdAction = button.dataset.hold;
    if (holdAction) {
      heldPointers.add(holdAction);
      button.classList.add('is-pressed');
      try { button.setPointerCapture(event.pointerId); } catch (_) { /* Not supported on every input. */ }
      return;
    }
    const tapAction = button.dataset.tap;
    const action = button.dataset.action;
    if (tapAction) activate(tapAction);
    if (action) {
      button.classList.add('is-pressed');
      activate(action);
    }
  }

  function releasePointerButton(_event, button) {
    const holdAction = button.dataset.hold;
    if (holdAction) heldPointers.delete(holdAction);
    if (button.dataset.action) button.classList.remove('is-pressed');
  }

  document.querySelectorAll('[data-hold], [data-tap], [data-action]').forEach(button => {
    button.addEventListener('pointerdown', event => pressPointerButton(event, button));
    button.addEventListener('pointerup', event => releasePointerButton(event, button));
    button.addEventListener('pointercancel', event => releasePointerButton(event, button));
    button.addEventListener('lostpointercapture', event => releasePointerButton(event, button));
    button.addEventListener('contextmenu', event => event.preventDefault());
  });
  window.addEventListener('pointerup', () => heldPointers.clear());
  window.addEventListener('blur', () => { heldKeys.clear(); heldPointers.clear(); });

  window.addEventListener('keydown', event => {
    const key = event.key.toLowerCase();
    if (['arrowleft', 'arrowright', 'arrowup', 'arrowdown', ' '].includes(key)) event.preventDefault();
    if (key === 'escape') {
      if (!ui.help.hidden) closeHelp();
      else if (mode === 'playing' || mode === 'paused') pauseMatch();
      return;
    }
    const action = keyMap.get(key);
    if (!action) return;
    if (action === 'left' || action === 'right' || action === 'guard') {
      heldKeys.add(action);
      return;
    }
    if (!event.repeat) activate(action);
  });

  window.addEventListener('keyup', event => {
    const action = keyMap.get(event.key.toLowerCase());
    if (action) heldKeys.delete(action);
  });

  $('startBtn').addEventListener('click', startMatch);
  $('pauseBtn').addEventListener('click', () => {
    if (mode === 'playing' || mode === 'paused') pauseMatch();
  });
  $('resumeBtn').addEventListener('click', pauseMatch);
  $('pauseRestartBtn').addEventListener('click', startMatch);
  $('restartBtn').addEventListener('click', startMatch);
  $('resultRestart').addEventListener('click', startMatch);
  $('resultAction').addEventListener('click', () => {
    if (mode === 'roundover') startNextRound();
    else if (mode === 'finished') startMatch();
  });
  $('helpBtn').addEventListener('click', openHelp);
  $('helpClose').addEventListener('click', closeHelp);
  $('helpDone').addEventListener('click', closeHelp);
  $('soundBtn').addEventListener('click', () => {
    soundOn = !soundOn;
    $('soundBtn').textContent = soundOn ? '♫' : '♪';
    $('soundBtn').setAttribute('aria-label', soundOn ? '关闭音效' : '开启音效');
    $('soundBtn').classList.toggle('muted', !soundOn);
    if (soundOn) sound('light');
  });

  document.addEventListener('visibilitychange', () => {
    if (document.hidden && mode === 'playing') pauseMatch();
  });

  updateHud();
  requestAnimationFrame(frame);
})();
