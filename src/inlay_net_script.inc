static constexpr char net_script[] = R"JS(
(() => {
  const start = globalThis.__inlayNetStart,
    cmd = globalThis.__inlayNetCommand,
    codec = globalThis.__inlayNetCodec;
  delete globalThis.__inlayNetStart;
  delete globalThis.__inlayNetCommand;
  delete globalThis.__inlayNetCodec;
  const pending = new Map(),
    waiting = [];
  let active = false;
  const empty = new Uint8Array();
  const activate = (f) => (active ? f() : waiting.push(f));
  function bytes(v) {
    if (typeof v === 'string') return codec(v);
    if (v instanceof ArrayBuffer) return new Uint8Array(v);
    if (ArrayBuffer.isView(v)) return new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
    throw TypeError('expected text or binary data');
  }
  class Events {
    constructor() {
      this.listeners = new Map();
    }
    addEventListener(type, fn) {
      if (typeof fn !== 'function') return;
      let group = this.listeners.get(type);
      if (!group) this.listeners.set(type, (group = new Set()));
      group.add(fn);
    }
    removeEventListener(type, fn) {
      this.listeners.get(type)?.delete(fn);
    }
    emit(type, data = {}) {
      const ev = { type, target: this, ...data };
      this['on' + type]?.(ev);
      for (const f of this.listeners.get(type) || []) f.call(this, ev);
    }
  }
  class AbortController {
    constructor() {
      this.signal = new Events();
      this.signal.aborted = false;
      this.signal.reason = undefined;
    }
    abort(reason) {
      if (this.signal.aborted) return;
      this.signal.aborted = true;
      this.signal.reason = reason ?? Object.assign(Error('aborted'), { name: 'AbortError' });
      this.signal.emit('abort');
    }
  }
  class Headers {
    constructor(raw) {
      this.values = new Map();
      if (raw instanceof Headers || Array.isArray(raw)) {
        for (const [k, v] of raw) this.append(k, v);
      } else if (raw) for (const [k, v] of Object.entries(raw)) this.append(k, v);
    }
    append(k, v) {
      k = String(k).toLowerCase();
      v = String(v);
      if (!/^[!#$%&'*+.^_\x60|~0-9a-z-]+$/.test(k) || /[\x00-\x08\x0a-\x1f\x7f]/.test(v))
        throw TypeError('invalid header');
      this.values.set(k, this.values.has(k) ? this.values.get(k) + ', ' + v : v);
    }
    get(k) {
      return this.values.get(String(k).toLowerCase()) ?? null;
    }
    has(k) {
      return this.values.has(String(k).toLowerCase());
    }
    [Symbol.iterator]() {
      return this.values[Symbol.iterator]();
    }
  }
  function fetch(url, init = {}) {
    return new Promise((resolve, reject) => {
      let id = 0,
        error,
        ended = false,
        locked = false,
        used = false,
        queued = 0,
        readerWaiting = [],
        chunks = [];
      const signal = init.signal;
      function settle() {
        while (readerWaiting.length && (error || chunks.length || ended)) {
          const [yes, no] = readerWaiting.shift();
          if (error) no(error);
          else if (chunks.length) {
            const chunk = chunks.shift();
            queued -= chunk.length;
            yes({ done: false, value: chunk });
          } else {
            cleanup();
            yes({ done: true, value: undefined });
          }
        }
      }
      function cleanup() {
        pending.delete(id);
        signal?.removeEventListener('abort', abort);
      }
      function fail(e) {
        error = e;
        ended = true;
        chunks = [];
        queued = 0;
        cleanup();
        reject(e);
        settle();
      }
      function abort() {
        if (id) cmd(id, 0, empty);
        fail(signal?.reason ?? Object.assign(Error('aborted'), { name: 'AbortError' }));
      }
      function reader() {
        if (locked) throw TypeError('response body is locked');
        locked = true;
        let released = false;
        return {
          read() {
            if (released) return Promise.reject(TypeError('reader released'));
            used = true;
            return new Promise((y, n) => {
              readerWaiting.push([y, n]);
              settle();
            });
          },
          cancel() {
            abort();
            return Promise.resolve();
          },
          releaseLock() {
            if (readerWaiting.length) throw TypeError('pending read');
            released = true;
            locked = false;
          },
        };
      }
      async function collect() {
        if (used) throw TypeError('response body already used');
        const r = reader();
        let total = 0,
          list = [];
        for (;;) {
          const item = await r.read();
          if (item.done) break;
          total += item.value.length;
          list.push(item.value);
        }
        const out = new Uint8Array(total);
        let off = 0;
        for (const chunk of list) {
          out.set(chunk, off);
          off += chunk.length;
        }
        return out;
      }
      if (signal?.aborted) {
        abort();
        return;
      }
      signal?.addEventListener('abort', abort);
      activate(() => {
        if (ended) return;
        try {
          let headers = '';
          for (const [name, value] of new Headers(init.headers))
            headers += name + ': ' + value + '\r\n';
          const method = String(init.method ?? 'GET').toUpperCase();
          if ((method === 'GET' || method === 'HEAD') && init.body != null)
            throw TypeError('body not allowed for ' + method);
          id = start(
            false,
            String(url),
            method,
            headers,
            init.body == null ? empty : bytes(init.body),
          );
          pending.set(id, (type, data) => {
            if (type === 1) {
              const lines = data.split(/\r?\n/),
                status = Number(lines.shift()),
                h = new Headers();
              for (const line of lines) {
                const sep = line.indexOf(':');
                if (sep > 0 && line.slice(0, sep).toLowerCase() !== 'set-cookie')
                  h.append(line.slice(0, sep), line.slice(sep + 1).trim());
              }
              resolve({
                status,
                ok: status >= 200 && status < 300,
                headers: h,
                url: String(url),
                body: {
                  getReader: reader,
                  cancel: () => {
                    abort();
                    return Promise.resolve();
                  },
                },
                get bodyUsed() {
                  return used;
                },
                text: async () => codec(await collect()),
                json: async () => JSON.parse(codec(await collect())),
                arrayBuffer: async () => (await collect()).buffer,
              });
            } else if (type === 2) {
              chunks.push(data);
              queued += data.length;
              if (queued > 16 * 1024 * 1024) {
                cmd(id, 0, empty);
                fail(RangeError('unread response exceeds body budget'));
              } else settle();
            } else if (type === 3) {
              ended = true;
              pending.delete(id);
              settle();
              if (!chunks.length) cleanup();
            } else if (type === 4) fail(TypeError(data));
          });
        } catch (e) {
          fail(e);
        }
      });
    });
  }
  class WebSocket extends Events {
    static CONNECTING = 0;
    static OPEN = 1;
    static CLOSING = 2;
    static CLOSED = 3;
    constructor(url) {
      super();
      this.url = String(url);
      this.readyState = 0;
      this.id = 0;
      this.binaryType = 'arraybuffer';
      activate(() => {
        if (this.readyState !== 0) return;
        try {
          this.id = start(true, this.url, 'GET', '', empty);
          pending.set(this.id, (kind, data) => {
            if (kind === 5) {
              this.readyState = 1;
              this.emit('open');
            } else if (kind === 6 || kind === 7)
              this.emit('message', { data: kind === 6 ? data : data.buffer });
            else if (kind === 4 || kind === 8) {
              pending.delete(this.id);
              this.readyState = 3;
              if (kind === 4) this.emit('error', { message: data });
              this.emit('close', {
                code: kind === 8 ? Number(data) || 1000 : 1006,
                wasClean: kind === 8,
              });
            }
          });
        } catch (e) {
          this.readyState = 3;
          Promise.resolve().then(() => {
            this.emit('error', { message: e.message });
            this.emit('close', { code: 1006, wasClean: false });
          });
        }
      });
    }
    send(v) {
      if (this.readyState !== 1) throw Error('WebSocket is not open');
      cmd(this.id, typeof v === 'string' ? 1 : 2, bytes(v));
    }
    close(code = 1000, reason = '') {
      if (code !== 1000 && (!Number.isInteger(code) || code < 3000 || code > 4999))
        throw RangeError('invalid close code');
      const text = codec(String(reason));
      if (text.length > 123) throw RangeError('close reason too long');
      if (this.readyState >= 2) return;
      if (this.readyState === 0) {
        this.readyState = 3;
        if (this.id) { cmd(this.id, 0, empty); pending.delete(this.id); }
        Promise.resolve().then(() => this.emit('close', { code: 1006, wasClean: false }));
        return;
      }
      this.readyState = 2;
      const packet = new Uint8Array(text.length + 2);
      packet[0] = code >> 8;
      packet[1] = code & 255;
      packet.set(text, 2);
      cmd(this.id, 3, packet);
    }
  }
  globalThis.fetch = fetch;
  globalThis.Headers = Headers;
  globalThis.WebSocket = WebSocket;
  globalThis.AbortController = AbortController;
  Object.defineProperty(globalThis, '__inlayNetDeliver', {
    value: function (id, kind, payload) {
      if (!arguments.length) {
        active = true;
        for (const f of waiting.splice(0)) f();
        return;
      }
      pending.get(id)?.(kind, payload);
    },
  });
})();
)JS";
