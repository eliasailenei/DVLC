'use strict';
// Traces how the host (Media Player) drives DolbyVisionPlugin.dll's IMFTransform.
const P = Process.pointerSize;
const hooked = new Set();
const watchedAttrs = new Set();
let nIn = 0, nOut = 0;

function log(s) { send(s); }
function hx(b) { return Array.from(new Uint8Array(b)).map(x => ('0' + x.toString(16)).slice(-2)).join(''); }
function guid(p) {
  const b = new Uint8Array(p.readByteArray(16));
  const h = i => ('0' + b[i].toString(16)).slice(-2);
  return h(3) + h(2) + h(1) + h(0) + '-' + h(5) + h(4) + '-' + h(7) + h(6) + '-' + h(8) + h(9) + '-' + h(10) + h(11) + h(12) + h(13) + h(14) + h(15);
}
function guidBytes(s) {
  const x = s.replace(/-/g, ''); const m = Memory.alloc(16); const o = [3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15];
  for (let i = 0; i < 16; i++) m.add(i).writeU8(parseInt(x.substr(o[i] * 2, 2), 16));
  return m;
}
function vt(obj, slot) { return obj.readPointer().add(slot * P).readPointer(); }
function fn(obj, slot, ret, args) { return new NativeFunction(vt(obj, slot), ret, args); }
function qi(obj, iid) {
  const out = Memory.alloc(P); out.writePointer(NULL);
  const hr = fn(obj, 0, 'int', ['pointer', 'pointer', 'pointer'])(obj, guidBytes(iid), out);
  return hr === 0 ? out.readPointer() : NULL;
}
function release(obj) { try { fn(obj, 2, 'uint', ['pointer'])(obj); } catch (e) { } }

const IID = {
  IMFTransform: 'bf94c121-5b05-4e6f-8000-ba598961414d', IMFCollection: '5bc8a76b-869a-46a3-9b03-fa218a66aebe',
  IMFSample: 'c40a00f2-b93a-4d80-ae8c-5a1c634f58e4', IMFMediaBuffer: '045fa593-8799-42b8-bc8d-8968c6453507',
  IMFDXGIBuffer: 'e7174cfa-1c9e-48b1-8866-626226bfc258', ID3D11Texture2D: '6f15aaf2-d208-4e89-9ab4-489535d34f9c',
  IMFAttributes: '2cd2d921-c447-44a7-a13c-4adabfc247e3', IMFVideoProcessorControl: 'a3f675d5-6119-4f7f-a100-1d8b280f0efb',
};

function pvToString(pv, depth) {
  const t = pv.readU16();
  switch (t) {
    case 19: return 'u32 ' + pv.add(8).readU32();
    case 21: { const v = pv.add(8).readU64(); return 'u64 ' + v + ' (' + v.shr(32) + ' / ' + v.and(0xffffffff) + ')'; }
    case 5: return 'dbl ' + pv.add(8).readDouble();
    case 72: return 'guid ' + guid(pv.add(8).readPointer());
    case 31: return 'str "' + pv.add(8).readPointer().readUtf16String() + '"';
    case 0x1011: { const n = pv.add(8).readU32(); const p = pv.add(16).readPointer(); return 'blob[' + n + '] ' + hx(p.readByteArray(Math.min(n, 64))); }
    case 13: return 'unknown* ' + describeUnknown(pv.add(8).readPointer(), depth);
    default: return 'vt=' + t;
  }
}
function describeBuffer(buf) {
  let s = '';
  try {
    const pp = Memory.alloc(P), mx = Memory.alloc(4), cur = Memory.alloc(4);
    const dx = qi(buf, IID.IMFDXGIBuffer);
    if (!dx.isNull()) {
      const res = Memory.alloc(P); const sub = Memory.alloc(4);
      if (fn(dx, 3, 'int', ['pointer', 'pointer', 'pointer'])(dx, guidBytes(IID.ID3D11Texture2D), res) === 0) {
        const tex = res.readPointer(); const desc = Memory.alloc(64);
        fn(tex, 10, 'void', ['pointer', 'pointer'])(tex, desc);
        fn(dx, 4, 'int', ['pointer', 'pointer'])(dx, sub);
        s += 'DXGI tex ' + desc.readU32() + 'x' + desc.add(4).readU32() + ' mips=' + desc.add(8).readU32() + ' array=' + desc.add(12).readU32() + ' fmt=' + desc.add(16).readU32() +
          ' usage=' + desc.add(28).readU32() + ' bind=0x' + desc.add(32).readU32().toString(16) + ' misc=0x' + desc.add(40).readU32().toString(16) + ' subres=' + sub.readU32();
        release(tex);
      }
      release(dx);
    } else if (fn(buf, 3, 'int', ['pointer', 'pointer', 'pointer', 'pointer'])(buf, pp, mx, cur) === 0) {
      const n = cur.readU32(); s += 'mem[' + n + '] ' + hx(pp.readPointer().readByteArray(Math.min(n, 48)));
      fn(buf, 4, 'int', ['pointer'])(buf);
    }
  } catch (e) { s += ' <buf err ' + e + '>'; }
  return s;
}
function describeSample(smp, depth, indent) {
  let s = '';
  try {
    const t = Memory.alloc(8), d = Memory.alloc(8), c = Memory.alloc(4);
    fn(smp, 35, 'int', ['pointer', 'pointer'])(smp, t); fn(smp, 37, 'int', ['pointer', 'pointer'])(smp, d);
    fn(smp, 39, 'int', ['pointer', 'pointer'])(smp, c);
    s += 'sample time=' + t.readS64() + ' dur=' + d.readS64() + ' buffers=' + c.readU32();
    for (let i = 0; i < c.readU32(); i++) {
      const b = Memory.alloc(P);
      if (fn(smp, 40, 'int', ['pointer', 'uint', 'pointer'])(smp, i, b) === 0) { s += '\n' + indent + '  buf' + i + ': ' + describeBuffer(b.readPointer()); release(b.readPointer()); }
    }
    s += dumpAttrs(smp, depth, indent + '  ');
  } catch (e) { s += ' <sample err ' + e + '>'; }
  return s;
}
function describeUnknown(unk, depth) {
  if (unk.isNull()) return 'null';
  if (depth > 2) return unk.toString();
  let s = unk.toString();
  try {
    const coll = qi(unk, IID.IMFCollection);
    if (!coll.isNull()) {
      const c = Memory.alloc(4); fn(coll, 3, 'int', ['pointer', 'pointer'])(coll, c);
      s += ' IMFCollection count=' + c.readU32();
      for (let i = 0; i < Math.min(c.readU32(), 4); i++) {
        const e = Memory.alloc(P);
        if (fn(coll, 4, 'int', ['pointer', 'uint', 'pointer'])(coll, i, e) === 0) {
          const el = e.readPointer(); const sm = qi(el, IID.IMFSample);
          if (!sm.isNull()) { s += '\n          [' + i + '] ' + describeSample(sm, depth + 1, '          '); release(sm); }
          else { const mb = qi(el, IID.IMFMediaBuffer); if (!mb.isNull()) { s += '\n          [' + i + '] buffer ' + describeBuffer(mb); release(mb); } else s += '\n          [' + i + '] unknown element'; }
          release(el);
        }
      }
      release(coll); return s;
    }
    const sm = qi(unk, IID.IMFSample);
    if (!sm.isNull()) { s += ' ' + describeSample(sm, depth + 1, '        '); release(sm); return s; }
    const at = qi(unk, IID.IMFAttributes);
    if (!at.isNull()) { s += ' IMFAttributes' + dumpAttrs(at, depth + 1, '          '); release(at); return s; }
  } catch (e) { s += ' <unk err ' + e + '>'; }
  return s;
}
const PropVariantClear = new NativeFunction(Process.getModuleByName('ole32.dll').getExportByName('PropVariantClear'), 'int', ['pointer']);
function dumpAttrs(a, depth, indent) {
  let s = '';
  try {
    const c = Memory.alloc(4);
    if (fn(a, 30, 'int', ['pointer', 'pointer'])(a, c) !== 0) return s;
    const k = Memory.alloc(16), pv = Memory.alloc(32);
    for (let i = 0; i < c.readU32(); i++) {
      pv.writeByteArray(new Array(32).fill(0));
      if (fn(a, 31, 'int', ['pointer', 'uint', 'pointer', 'pointer'])(a, i, k, pv) !== 0) continue;
      s += '\n' + indent + guid(k) + ' = ' + pvToString(pv, depth || 0);
      PropVariantClear(pv);
    }
  } catch (e) { s += ' <attr err ' + e + '>'; }
  return s;
}

function hookOnce(addr, name, cbs) {
  const key = addr.toString();
  if (hooked.has(key)) return;
  hooked.add(key);
  try { Interceptor.attach(addr, cbs); } catch (e) { log('hook ' + name + ' failed: ' + e); }
}

function hookAttrStore(attrs, label) {
  watchedAttrs.add(attrs.toString());
  const names = { 18: 'SetItem', 19: 'DeleteItem', 21: 'SetUINT32', 22: 'SetUINT64', 23: 'SetDouble', 24: 'SetGUID', 25: 'SetString', 26: 'SetBlob', 27: 'SetUnknown' };
  Object.keys(names).forEach(slotS => {
    const slot = parseInt(slotS); const nm = names[slot];
    hookOnce(vt(attrs, slot), 'attr.' + nm, {
      onEnter(args) {
        if (!watchedAttrs.has(args[0].toString())) return;
        let v = '';
        try {
          if (slot === 21) v = 'u32 ' + args[2].toUInt32();
          else if (slot === 22) v = 'u64 ' + args[2];
          else if (slot === 24) v = 'guid ' + guid(args[2]);
          else if (slot === 25) v = 'str "' + args[2].readUtf16String() + '"';
          else if (slot === 26) { const n = args[3].toUInt32(); v = 'blob[' + n + '] ' + hx(args[2].readByteArray(Math.min(n, 96))); }
          else if (slot === 27) v = 'unknown* ' + describeUnknown(args[2], 0);
          else if (slot === 18) v = pvToString(args[2], 0);
        } catch (e) { v = '<' + e + '>'; }
        log('ATTR[' + label + '] ' + nm + ' ' + guid(args[1]) + ' ' + v);
      }
    });
  });
}

function hookMft(inst) {
  const mft = qi(inst, IID.IMFTransform);
  if (mft.isNull()) { log('instance has no IMFTransform'); return; }
  log('MFT instance ' + inst + ' IMFTransform ' + mft);
  [inst, mft].forEach((o, idx) => hookOnce(vt(o, 0), 'QI' + idx, {
    onEnter(args) { this.iid = guid(args[1]); this.out = args[2]; },
    onLeave(ret) { log('QI ' + this.iid + ' -> 0x' + (ret.toUInt32()).toString(16)); }
  }));
  hookOnce(vt(mft, 8), 'GetAttributes', { onEnter(a) { this.o = a[1]; }, onLeave(r) { if (r.toInt32() === 0) { const at = this.o.readPointer(); log('GetAttributes -> ' + at + dumpAttrs(at, 0, '      ')); hookAttrStore(at, 'mft'); } } });
  hookOnce(vt(mft, 9), 'GetInputStreamAttributes', { onEnter(a) { this.o = a[2]; }, onLeave(r) { log('GetInputStreamAttributes hr=0x' + r.toUInt32().toString(16)); if (r.toInt32() === 0) { const at = this.o.readPointer(); log('   ' + dumpAttrs(at, 0, '      ')); hookAttrStore(at, 'instream'); } } });
  hookOnce(vt(mft, 10), 'GetOutputStreamAttributes', { onEnter(a) { this.o = a[2]; }, onLeave(r) { log('GetOutputStreamAttributes hr=0x' + r.toUInt32().toString(16)); if (r.toInt32() === 0) { const at = this.o.readPointer(); log('   ' + dumpAttrs(at, 0, '      ')); hookAttrStore(at, 'outstream'); } } });
  hookOnce(vt(mft, 13), 'GetInputAvailableType', { onEnter(a) { this.i = a[2].toUInt32(); }, onLeave(r) { log('GetInputAvailableType[' + this.i + '] hr=0x' + r.toUInt32().toString(16)); } });
  hookOnce(vt(mft, 14), 'GetOutputAvailableType', { onEnter(a) { this.i = a[2].toUInt32(); }, onLeave(r) { log('GetOutputAvailableType[' + this.i + '] hr=0x' + r.toUInt32().toString(16)); } });
  hookOnce(vt(mft, 15), 'SetInputType', { onEnter(a) { this.s = 'SetInputType flags=' + a[3].toUInt32() + (a[2].isNull() ? ' (null)' : dumpAttrs(a[2], 0, '      ')); }, onLeave(r) { log(this.s + '\n   -> hr=0x' + r.toUInt32().toString(16)); } });
  hookOnce(vt(mft, 16), 'SetOutputType', { onEnter(a) { this.s = 'SetOutputType flags=' + a[3].toUInt32() + (a[2].isNull() ? ' (null)' : dumpAttrs(a[2], 0, '      ')); }, onLeave(r) { log(this.s + '\n   -> hr=0x' + r.toUInt32().toString(16)); } });
  hookOnce(vt(mft, 21), 'SetOutputBounds', { onEnter(a) { log('SetOutputBounds ' + a[1] + ' ' + a[2]); } });
  hookOnce(vt(mft, 22), 'ProcessEvent', { onEnter(a) { log('ProcessEvent stream=' + a[1].toUInt32()); } });
  hookOnce(vt(mft, 23), 'ProcessMessage', { onEnter(a) { this.s = 'ProcessMessage 0x' + a[1].toUInt32().toString(16) + ' param=' + a[2]; }, onLeave(r) { log(this.s + ' -> hr=0x' + r.toUInt32().toString(16)); } });
  hookOnce(vt(mft, 24), 'ProcessInput', {
    onEnter(a) { nIn++; this.v = nIn <= 4 || nIn % 60 === 0; if (this.v) this.s = 'ProcessInput #' + nIn + ' flags=' + a[3].toUInt32() + ' ' + describeSample(a[2], 0, '    '); },
    onLeave(r) { if (this.v) log(this.s + '\n   -> hr=0x' + r.toUInt32().toString(16)); }
  });
  hookOnce(vt(mft, 25), 'ProcessOutput', {
    onEnter(a) { nOut++; this.v = nOut <= 4 || nOut % 60 === 0; this.b = a[3]; this.st = a[4]; if (this.v) { this.s = 'ProcessOutput #' + nOut + ' flags=' + a[1].toUInt32() + ' count=' + a[2].toUInt32() + ' pSample(in)=' + a[3].add(8).readPointer(); } },
    onLeave(r) {
      if (!this.v) return; let s = this.s + ' -> hr=0x' + r.toUInt32().toString(16) + ' status=0x' + this.st.readU32().toString(16) + ' bufStatus=0x' + this.b.add(16).readU32().toString(16);
      const smp = this.b.add(8).readPointer(); if (!smp.isNull() && r.toInt32() === 0) s += '\n    out ' + describeSample(smp, 0, '    ');
      log(s);
    }
  });
  const vpc = qi(inst, IID.IMFVideoProcessorControl);
  if (!vpc.isNull()) {
    const n = { 3: 'SetBorderColor', 4: 'SetSourceRectangle', 5: 'SetDestinationRectangle', 6: 'SetMirror', 7: 'SetRotation', 8: 'SetConstrictionSize' };
    Object.keys(n).forEach(sl => hookOnce(vt(vpc, parseInt(sl)), n[sl], {
      onEnter(a) { let v = a[1].toString(); try { if (sl === '4' || sl === '5') v = a[1].isNull() ? 'null' : [0, 4, 8, 12].map(o => a[1].add(o).readS32()).join(','); if (sl === '8') v = a[1].isNull() ? 'null' : a[1].readS32() + 'x' + a[1].add(4).readS32(); } catch (e) { } log('VPC.' + n[sl] + ' ' + v); }
    }));
  }
}

function hookPlugin(m, prefetch) {
  log('plugin module at ' + m.base);
  hookOnce(m.getExportByName('DllGetActivationFactory'), 'DllGetActivationFactory', {
    onEnter(a) { this.o = a[1]; },
    onLeave(r) {
      if (r.toInt32() !== 0) return; const fac = this.o.readPointer(); log('activation factory ' + fac);
      hookOnce(vt(fac, 6), 'ActivateInstance', { onEnter(a) { this.o = a[1]; }, onLeave(r2) { if (r2.toInt32() === 0) { try { hookMft(this.o.readPointer()); } catch (e) { log('hookMft err ' + e + '\n' + e.stack); } } } });
    }
  });
  // The host may already hold the factory: fetch it ourselves and hook ActivateInstance directly.
  if (prefetch) try {
    const cls = 'DolbyVisionPlugin.RendererEffect';
    const wcs = new NativeFunction(Process.getModuleByName('combase.dll').getExportByName('WindowsCreateString'), 'int', ['pointer', 'uint', 'pointer']);
    const hs = Memory.alloc(P); wcs(Memory.allocUtf16String(cls), cls.length, hs);
    const out = Memory.alloc(P); out.writePointer(NULL);
    const hr = new NativeFunction(m.getExportByName('DllGetActivationFactory'), 'int', ['pointer', 'pointer'])(hs.readPointer(), out);
    log('own DllGetActivationFactory hr=0x' + (hr >>> 0).toString(16));
    if (hr === 0) {
      const fac = out.readPointer();
      hookOnce(vt(fac, 6), 'ActivateInstance', { onEnter(a) { this.o = a[1]; }, onLeave(r2) { if (r2.toInt32() === 0) { try { hookMft(this.o.readPointer()); } catch (e) { log('hookMft err ' + e + '\n' + e.stack); } } } });
      log('hooked ActivateInstance at ' + vt(fac, 6));
    }
  } catch (e) { log('factory prefetch err ' + e); }
}

let done = false;
function check(prefetch) {
  if (done) return; const m = Process.findModuleByName('DolbyVisionPlugin.dll');
  if (m) { done = true; try { hookPlugin(m, prefetch); } catch (e) { log('hookPlugin err ' + e); } }
}
check(true);
['LoadLibraryExW', 'LoadPackagedLibrary'].forEach(n => { try { Interceptor.attach(Process.getModuleByName('kernelbase.dll').getExportByName(n), { onLeave() { check(false); } }); } catch (e) { log('no ' + n + ': ' + e); } });
log('tracer ready, plugin loaded already: ' + done);
