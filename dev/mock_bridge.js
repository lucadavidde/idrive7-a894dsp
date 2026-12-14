// finto a894dsp_bridge + finto DSP, per l'anteprima dell'app
const net = require('net'), fs = require('fs');
const P = process.env.A894DSP_SOCKET;
try { fs.unlinkSync(P); } catch (e) {}
let vol = -300, src = 1;                       // readback: dB x10; sorgente Bluetooth
const rxf = (cmd, val, ch) => { const b = Buffer.alloc(8); b[0] = 0xAA; b[1] = ch || 0; b[2] = cmd; b.writeInt16LE(val, 4); return 'RX ' + b.toString('hex') + '\n'; };
net.createServer((s) => {
  s.write('READY\n'); let acc = '';
  s.on('data', (d) => { acc += d; let i; while ((i = acc.indexOf('\n')) >= 0) {
    const l = acc.slice(0, i).trim(); acc = acc.slice(i + 1);
    const f = Buffer.from(l.slice(3), 'hex'); console.log('TX', f.toString('hex'));
    if (f[2] === 11) s.write(rxf(23, vol) + rxf(35, src) + rxf(19, 0));
    if (f[2] === 18) { vol = f.readInt32BE(4) * 10; }
    if (f[2] === 35) { src = f.readInt32BE(4); }
  } });
}).listen(P);
