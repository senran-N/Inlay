import { fork } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';
import { createDocument, openDocument, connectDocument, compactDocument } from '../src/modules/rich.mjs';

const self = fileURLToPath(import.meta.url);

function workerStep(doc, actor, epoch, i) {
  const tag = actor + '-e' + epoch + '-s' + i;
  const mode = i % 4;
  if (mode === 0) {
    const table = doc.marksAt(0)?.table;
    const rows = table ? table.length : 0;
    if (rows > 1) doc.editCells(0, [{ row: 1 + (i % Math.min(3, rows - 1)), column: i % 2, value: tag.slice(0, 10) }]);
  } else if (mode === 1) {
    try { doc.insertAxis(0, 'row', 1 + (i % 3)); } catch { doc.replace(doc.length, doc.length, ' ' + tag); }
  } else if (mode === 2) {
    doc.replace(doc.length, doc.length, ' ' + tag);
  } else {
    doc.replace(doc.length, doc.length, ' ' + tag);
    if (i % 8 === 3) doc.undo();
  }
  return { length: doc.length };
}

if (process.argv[2] === '--worker') {
  const actor = process.argv[3];
  let doc = null;
  let connection = null;
  const reset = (json) => {
    if (connection) { try { connection.close(); } catch {} }
    doc = openDocument(actor, json);
    connection = connectDocument(doc, packet => process.send({ type: 'packet', actor, packet }));
  };
  process.on('message', msg => {
    if (!msg || typeof msg !== 'object') return;
    if (msg.type === 'packet') {
      try { connection.receive(msg.packet); } catch (err) { /* lossy/reordered packets may arrive before deps; protocol tolerates */ }
      return;
    }
    const reply = data => { if (msg.id !== undefined) process.send({ id: msg.id, ...data }); };
    try {
      if (msg.cmd === 'init' || msg.cmd === 'reset') { reset(msg.json); reply({ ok: true }); }
      else if (msg.cmd === 'packet') { connection.receive(msg.packet); reply({ ok: true }); }
      else if (msg.cmd === 'step') { workerStep(doc, actor, msg.epoch, msg.i); reply({ ok: true }); }
      else if (msg.cmd === 'sync') { connection.sync(); reply({ ok: true }); }
      else if (msg.cmd === 'snapshot') { reply({ ok: true, json: doc.serialize(), text: doc.text, blocks: doc.blocks() }); }
      else if (msg.cmd === 'exit') { connection?.close(); reply({ ok: true }); setTimeout(() => process.exit(0), 5); }
      else reply({ ok: false, error: 'unknown command ' + msg.cmd });
    } catch (err) { reply({ ok: false, error: String(err && err.stack || err) }); }
  });
  process.on('disconnect', () => process.exit(0));
} else {
  let seed = 0x51a7e5;
  const rnd = () => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return seed / 4294967296; };
  const pick = n => Math.floor(rnd() * n);
  const actors = ['p0', 'p1', 'p2', 'p3'];
  const workers = new Map();
  const queue = [];
  let delivered = 0, dropped = 0, duplicated = 0, steps = 0, packets = 0;
  let nextId = 1;

  function spawnWorker(actor) {
    const child = fork(self, ['--worker', actor], { stdio: ['ignore', 'ignore', 'inherit', 'ipc'] });
    const pending = new Map();
    const entry = { actor, child, pending };
    child.on('message', msg => {
      if (!msg || typeof msg !== 'object') return;
      if (msg.type === 'packet') { enqueue(msg.actor || actor, msg.packet); return; }
      if (msg.id !== undefined && pending.has(msg.id)) {
        const p = pending.get(msg.id); pending.delete(msg.id); clearTimeout(p.timer);
        if (msg.ok) p.resolve(msg); else p.reject(new Error(msg.error || 'worker error'));
      }
    });
    child.on('exit', code => {
      for (const p of pending.values()) { clearTimeout(p.timer); p.reject(new Error('worker exited ' + code)); }
      pending.clear();
    });
    workers.set(actor, entry);
    return entry;
  }

  function call(entry, msg, timeout = 15000) {
    return new Promise((resolve, reject) => {
      const id = nextId++;
      const timer = setTimeout(() => { entry.pending.delete(id); reject(new Error('worker timeout ' + entry.actor + ' ' + msg.cmd)); }, timeout);
      entry.pending.set(id, { resolve, reject, timer });
      entry.child.send({ ...msg, id });
    });
  }

  function enqueue(fromActor, packet) {
    packets++;
    for (let round = 0; round < (rnd() < 0.08 ? 2 : 1); round++) {
      for (const actor of actors) {
        if (actor === fromActor) continue;
        if (rnd() < 0.18) { dropped++; continue; }
        queue.push({ to: actor, packet: structuredClone(packet) });
        if (rnd() < 0.08) { duplicated++; queue.push({ to: actor, packet: structuredClone(packet) }); }
      }
    }
  }

  async function pump(lossy, maxBatches = 400) {
    let batches = 0;
    while (queue.length && batches++ < maxBatches) {
      if (lossy && rnd() < 0.15) { queue.splice(pick(queue.length), 1); dropped++; continue; }
      const item = queue.splice(pick(queue.length), 1)[0];
      const entry = workers.get(item.to);
      if (!entry || entry.child.exitCode !== null) continue;
      await call(entry, { cmd: 'packet', packet: item.packet });
      delivered++;
      if (batches % 12 === 0) await new Promise(r => setImmediate(r));
    }
    // Let newly emitted protocol replies enter the queue.
    await new Promise(r => setImmediate(r));
  }

  async function synchronize() {
    for (let round = 0; round < 6; round++) {
      for (const actor of actors) await call(workers.get(actor), { cmd: 'sync' });
      // reliable pump until empty
      let guard = 0;
      while (queue.length && guard++ < 2000) await pump(false, 50);
      const snaps = [];
      for (const actor of actors) snaps.push(await call(workers.get(actor), { cmd: 'snapshot' }));
      const same = snaps.every(s => s.json === snaps[0].json);
      if (same) return snaps[0];
      if (round === 5) throw new Error('multi-process replicas did not converge');
    }
  }

  try {
    const baseDoc = createDocument('seedman');
    baseDoc.insertObject(0, 'table', [['H1', 'H2'], ['A', 'B']]);
    baseDoc.replace(1, 1, '\nRoot\nAlpha\nBeta');
    const baseJson = baseDoc.serialize();
    for (const actor of actors) {
      const entry = spawnWorker(actor);
      await call(entry, { cmd: 'init', json: baseJson });
    }
    const epochs = 30, perEpoch = 40;
    let checkpoint = '';
    let previousLength = baseJson.length;
    for (let epoch = 0; epoch < epochs; epoch++) {
      await Promise.all(actors.map(async actor => {
        const entry = workers.get(actor);
        for (let i = 0; i < perEpoch; i++) {
          await call(entry, { cmd: 'step', epoch, i });
          steps++;
          if (i % 3 === 2) await pump(true, 40);
        }
      }));
      await pump(true, 300);
      const snap = await synchronize();
      assert.ok(snap.json.length > 0);
      assert.ok(snap.text.includes('Root'));
      // Process restart mid-run: replace one worker with a fresh OS process from the converged snapshot.
      if (epoch === 5 || epoch === 15 || epoch === 25) {
        const old = workers.get('p3');
        await call(old, { cmd: 'exit' });
        const replacement = spawnWorker('p3');
        await call(replacement, { cmd: 'init', json: snap.json });
        await synchronize();
      }
      // Compact the converged checkpoint and reset every worker process from it.
      const opened = openDocument('compact', snap.json);
      checkpoint = compactDocument(opened);
      assert.ok(checkpoint.length <= snap.json.length);
      for (const actor of actors) await call(workers.get(actor), { cmd: 'reset', json: checkpoint });
      await synchronize();
      previousLength = checkpoint.length;
    }
    const finalSnap = await synchronize();
    assert.ok(finalSnap.text.includes('Root'));
    assert.equal(finalSnap.json, openDocument('verify', finalSnap.json).serialize());
    console.log(JSON.stringify({ result: 'PASS', processes: actors.length, epochs, perEpoch, steps, packets, delivered, dropped, duplicated, finalCheckpointBytes: previousLength, finalTextLength: finalSnap.text.length }));
  } finally {
    await Promise.allSettled([...workers.values()].map(async entry => {
      try { await call(entry, { cmd: 'exit' }, 3000); } catch { try { entry.child.kill(); } catch {} }
    }));
  }
}
