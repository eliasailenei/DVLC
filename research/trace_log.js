'use strict';
// Forces DolbyVisionPlugin.dll's internal logger on and prints every message it would log.
let done = false; const hooked = new Set();
function sv(p, wide) { try { const s = p.readPointer(); const n = p.add(8).readU64().toNumber(); if (s.isNull() || n > 4000) return '?'; return wide ? s.readUtf16String(n) : s.readUtf8String(n); } catch (e) { return '<' + e + '>'; } }
function looksWide(p) { try { const s = p.readPointer(); return s.add(1).readU8() === 0; } catch (e) { return true; } }
function hookLogger(obj, fam) {
  if (obj.isNull()) return; const vt = obj.readPointer();
  const en = vt.add(8).readPointer(), lg = vt.add(16).readPointer();
  if (!hooked.has(en.toString())) { hooked.add(en.toString()); Interceptor.attach(en, { onLeave(r) { r.replace(ptr(1)); } }); send('logger ' + fam + ' IsEnabled forced on at ' + en); }
  if (!hooked.has(lg.toString())) {
    hooked.add(lg.toString());
    Interceptor.attach(lg, {
      onEnter(a) {
        try {
          const fnp = a[2], line = a[3].toUInt32(), filep = this.context.rsp.add(0x28).readPointer(), msgp = this.context.rsp.add(0x30).readPointer();
          const fn = sv(fnp, looksWide(fnp)); const file = sv(filep, looksWide(filep)); const msg = sv(msgp, looksWide(msgp));
          send('LOG[' + Process.getCurrentThreadId() + '] L' + (a[1].toUInt32() & 0xff) + ' ' + String(file).split('\\').pop() + ':' + line + ' ' + String(fn).slice(0, 70) + ' :: ' + msg);
        } catch (e) { send('log hook err ' + e); }
      }
    });
  }
}
function setup(m) {
  Interceptor.attach(m.base.add(0xc0e30), { onLeave(r) { try { hookLogger(r, 'A'); } catch (e) { send('hookLogger err ' + e); } } });
  send('log tracer installed');
}
function check() { if (done) return; const m = Process.findModuleByName('DolbyVisionPlugin.dll'); if (m) { done = true; try { setup(m); } catch (e) { send('log setup err ' + e + '\n' + e.stack); } } }
check();
['LoadLibraryExW', 'LoadPackagedLibrary'].forEach(n => { try { Interceptor.attach(Process.getModuleByName('kernelbase.dll').getExportByName(n), { onLeave() { check(); } }); } catch (e) { } });
