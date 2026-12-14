'use strict';
/*
 * A894DSP: master volume and input source of an Axton A894DSP from the head unit.
 *
 * The app does not touch Bluetooth. It talks to the a894dsp-bridge tool (a root service that owns a
 * USB Bluetooth dongle) over a Unix socket with one text line per message:
 *   to the bridge:   TX <hex>        (a 9-byte DSP frame AA ch cmd seg v3 v2 v1 v0 BB)
 *   from the bridge: READY | DISCONNECTED | RX <hex> | ERR <text>
 * Protocol notes (read from the vendor's Android app, not yet verified on a unit): see PROTOCOL.md.
 */
const net = require('net');
const mgu = require('./kit/mgu');
const G = require('./kit/gauges');
const { withAlpha } = require('./kit/canvas');

const SOCK = process.env.A894DSP_SOCKET || '/run/a894dsp/dsp.sock';
const SOURCES = ['Analog', 'Bluetooth', 'Coaxial', 'Optical', 'Auto'];
const CMD = { READ_ALL: 11, DUMP_END: 19, MASTER_READ: 23, MASTER_WRITE: 18, SOURCE: 35 };
const DB_MIN = -96, DB_MAX = 0;

function frame(ch, cmd, seg, value) {          // TX: AA ch cmd seg v3 v2 v1 v0 BB, int32 big-endian
    const b = Buffer.alloc(9);
    b[0] = 0xAA; b[1] = ch; b[2] = cmd; b[3] = seg;
    b.writeInt32BE(value | 0, 4); b[8] = 0xBB;
    return b;
}

function createLink(log) {
    const L = { bridge: false, dsp: false, loaded: false, masterDb: null, source: null, error: '' };
    let sock = null, rx = Buffer.alloc(0), acc = '', timer = null, pending = null, flushT = null;

    function onFrame(f) {                       // RX: hdr ch cmd seg lo hi x x, value int16 little-endian
        const cmd = f[2], val = f.readInt16LE(4);
        if (cmd === CMD.MASTER_READ) L.masterDb = Math.max(DB_MIN, Math.min(DB_MAX, val / 10));
        else if (cmd === CMD.SOURCE && val >= 0 && val < SOURCES.length) L.source = val;
        else if (cmd === CMD.DUMP_END) L.loaded = true;
    }
    function onLine(line) {
        if (line === 'READY') { L.dsp = true; L.error = ''; setTimeout(L.readAll, 200); }
        else if (line === 'DISCONNECTED') { L.dsp = false; L.loaded = false; }
        else if (line.indexOf('RX ') === 0) {
            rx = Buffer.concat([rx, Buffer.from(line.slice(3), 'hex')]);
            while (rx.length >= 8) { onFrame(rx.slice(0, 8)); rx = rx.slice(8); }
        } else if (line.indexOf('ERR') === 0) { L.error = line.slice(4); log.warn('bridge: ' + line); }
    }
    function connect() {
        timer = null;
        const s = net.createConnection(SOCK);
        sock = s;
        s.on('connect', () => { L.bridge = true; acc = ''; rx = Buffer.alloc(0); });
        s.on('data', (d) => {
            acc += d.toString();
            let i;
            while ((i = acc.indexOf('\n')) >= 0) { onLine(acc.slice(0, i).trim()); acc = acc.slice(i + 1); }
        });
        const gone = () => {
            if (sock !== s) return;
            sock = null; L.bridge = false; L.dsp = false; L.loaded = false;
            if (!timer) timer = setTimeout(connect, 2000);
        };
        s.on('error', gone); s.on('close', gone);
    }
    L.start = connect;
    L.write = (buf) => { if (sock && L.bridge) sock.write('TX ' + buf.toString('hex') + '\n'); };
    L.readAll = () => L.write(frame(0, CMD.READ_ALL, 0, 0));
    L.setMaster = (db) => {                      // coalesced: at most one write every 40 ms
        db = Math.max(DB_MIN, Math.min(DB_MAX, Math.round(db)));
        L.masterDb = db; pending = db;
        if (!flushT) flushT = setTimeout(() => { flushT = null; L.write(frame(0, CMD.MASTER_WRITE, 0, pending)); }, 40);
    };
    L.setSource = (i) => { L.source = i; L.write(frame(0, CMD.SOURCE, 0, i)); };
    return L;
}

mgu.run({
    async start(ctx) {
        const log = ctx.log;
        const link = createLink(log);
        link.start();

        // a volume step is only taken from a value the DSP reported: no jump from an unknown level
        function stepMaster(d) {
            if (!link.dsp || link.masterDb == null) { log.info('volume step ignored: not read yet'); return; }
            link.setMaster(link.masterDb + d);
        }
        function nextSource() { link.setSource(((link.source == null ? -1 : link.source) + 1) % SOURCES.length); }

        ctx.ui.onClick('BTN_VDN', () => stepMaster(-1));
        ctx.ui.onClick('BTN_VUP', () => stepMaster(1));
        ctx.ui.onClick('BTN_SRC', () => { if (link.dsp) nextSource(); });
        ctx.ui.onClick('BTN_READ', () => link.readAll());

        function status() {
            if (!link.bridge) return { text: 'Bridge not running', color: 'crit' };
            if (!link.dsp) return { text: 'Looking for A894DSP', color: 'warn' };
            return { text: link.loaded ? 'Connected' : 'Reading', color: 'accent' };
        }

        ctx.loop('MAIN', 10, () => {
            const t = ctx.theme();
            const cv = ctx.canvas(1600, 520).clear(t.bg);
            const st = status();
            G.frame(cv, t, ['A894DSP'], 0, [{ text: st.text }]);

            G.panel(cv, t, 24, 56, 960, 440, 'Master volume');
            G.bar(cv, t, 60, 120, 880, 70, { label: 'Master', value: link.masterDb, min: DB_MIN, max: DB_MAX, unit: 'dB', decimals: 1, step: 12 });
            const live = link.dsp && link.masterDb != null;
            [['-5', -5], ['-1', -1], ['+1', 1], ['+5', 5]].forEach((b, i) => {
                G.button(cv, t, 60 + i * 225, 250, 205, 84, b[0], () => stepMaster(b[1]), { key: 'v' + b[0], busy: !live });
            });
            G.button(cv, t, 60, 370, 0, 64, 'Read from DSP', () => link.readAll(), { key: 'read', busy: !link.dsp });
            if (link.dsp && link.masterDb == null) cv.text('Press Read: the volume is only changed from a value the DSP reported.', 60, 470, 20, t.warn);
            else if (link.error) cv.text(link.error, 60, 470, 20, t.warn);

            G.panel(cv, t, 1010, 56, 566, 440, 'Input');
            SOURCES.forEach((name, i) => {
                const x = 1040, y = 112 + i * 74, w = 506, h = 62, on = link.source === i, c = t.sel || t.accent;
                // drawn always (the list shows the input in every layout); touch only where the kit runs the screen
                cv.roundRect(x, y, w, h, 6, on ? withAlpha(c, 0.28) : '#ffffff0d');
                cv.strokeRoundRect(x, y, w, h, 6, on ? 2 : 1, on ? c : '#ffffff22');
                cv.text(name, x + 24, y + 41, 26, link.dsp ? t.text : t.dim, { font: on ? 'bold' : 'label' });
                if (on) cv.arc(x + w - 34, y + h / 2, 0, 8, 0, 360, c);
                if (cv.own && link.dsp) cv.target(x, y, w, h, () => link.setSource(i), 'src' + i, 6);
            });
            if (!cv.own) cv.text('Buttons below: Vol -, Vol +, Source (next input), Read', 60, 300, 22, t.dim);
            return ctx.ui.image('MAIN_GFX', cv);
        });
    },
});
