const net = require('node:net');
const dgram = require('node:dgram');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const assert = require('node:assert/strict');
const { setTimeout: delay } = require('node:timers/promises');

async function main() {
    const [backend, client, capture, scratch, txProbe] = process.argv.slice(2);
    const children = new Set(), sockets = new Set();
    const requests = [];
    let failSource = false, transmit = false, slowCat = true, playbackLog = '', playbackDone;
    const server = net.createServer(socket => {
        sockets.add(socket);
        const txSession = transmit;
        const child = spawn(backend, failSource ? ['--fail-source'] : txSession ? ['--tx'] :
            slowCat ? ['--slow-cat'] : [], { windowsHide: true });
        if (txSession) playbackDone = new Promise(resolve => child.once('close', resolve));
        children.add(child);
        socket.on('data', data => requests.push(data.toString()));
        socket.pipe(child.stdin);
        child.stdout.pipe(socket);
        child.stderr.on('data', data => {
            process.stderr.write(data);
            if (txSession) playbackLog += data;
        });
        child.on('error', error => socket.destroy(error));
        child.stdin.on('error', error => {
            if (error.code !== 'EPIPE' && error.code !== 'ERR_STREAM_DESTROYED') {
                console.error(error);
            }
            socket.destroy();
        });
        socket.on('error', error => console.error(`Fixture TCP: ${error.message}`));
        socket.on('close', () => {
            sockets.delete(socket);
            child.stdin.end();
            if (!txSession) child.kill();
        });
        child.on('exit', () => { children.delete(child); socket.end(); });
    });
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    const endpoint = `127.0.0.1:${server.address().port}`;
    const wav = path.join(scratch, 'hamlib-native-rx-test.wav');
    let udp, other, control;
    try {
        control = net.createConnection(server.address().port, '127.0.0.1');
        await new Promise((resolve, reject) => {
            control.once('connect', resolve);
            control.once('error', reject);
        });
        let response = '', waiting;
        control.on('data', data => {
            response += data;
            const end = /(?:^|\n)RPRT (-?\d+)\r?\n/.exec(response);
            if (end && waiting) {
                const text = response.slice(0, end.index + end[0].length);
                response = response.slice(text.length);
                waiting(text);
                waiting = undefined;
            }
        });
        const command = line => new Promise((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error(`CAT timeout: ${line}`)), 3000);
            waiting = text => { clearTimeout(timer); resolve(text); };
            control.write(`+\\${line}\n`);
        });
        assert.match(await command('stream_caps'), /type=AUDIO_RX formats=PCM_S16 rates=48000 channels=1/);
        assert.match(await command('stream_open AUDIO_TX PCM_S16 48000 channels=1'), /RPRT -11\n/);
        assert.match(await command('stream_open AUDIO_RX PCM_S16 24000 channels=1'), /RPRT -11\n/);
        assert.match(await command('stream_open AUDIO_RX PCM_S16 48000 channels=1 channels=1'), /RPRT -1\n/);
        const opened = await command('stream_open AUDIO_RX PCM_S16 48000 channels=1 require_native=ALL');
        assert.match(opened, /conversions: NONE\nRPRT 0\n/);
        const field = name => Number(new RegExp(`^${name}: (\\d+)$`, 'm').exec(opened)[1]);
        const id = field('stream_id'), port = field('udp_port'), token = field('subscribe_token');
        assert.match(await command('stream_open AUDIO_RX PCM_S16 48000 channels=1'), /RPRT -11\n/);
        udp = dgram.createSocket('udp4');
        other = dgram.createSocket('udp4');
        await Promise.all([udp, other].map(socket => new Promise(resolve => socket.bind(0, '127.0.0.1', resolve))));
        const packets = [], otherPackets = [];
        udp.on('message', data => packets.push(data));
        other.on('message', data => otherPackets.push(data));
        const subscribe = (socket, value = token, bits = 4) => {
            const header = Buffer.alloc(32);
            header[0] = 1;
            header.writeUInt16BE(id, 2);
            header.writeUInt32BE(value, 4);
            header.writeUInt16BE(bits, 28);
            socket.send(header, port, '127.0.0.1');
        };
        subscribe(udp, token ^ 1);
        await delay(80);
        assert.equal(packets.length, 0, 'wrong token must not receive audio');
        subscribe(udp);
        await delay(120);
        assert(packets.some(packet => packet.readUInt16BE(28) === 8), 'missing SUBSCRIBE_ACK');
        const audio = packets.find(packet => packet.length > 32);
        assert(audio, 'missing native PCM audio');
        assert.equal(audio.length, 992);
        assert.equal(audio.readUInt32BE(4), token);
        assert.equal(audio.readUInt32BE(20), 48000);
        assert.equal(audio[24], 2);
        assert.equal(audio[25], 1);
        assert.equal(audio.readUInt16BE(30), 960);
        const beforeBlockedCat = packets.length;
        assert.match(await command('get_freq'), /RPRT 0\n/);
        const duringBlockedCat = packets.slice(beforeBlockedCat).filter(packet => packet.length > 32);
        assert(duringBlockedCat.length >= 30, 'RX must deliver at least 300 ms of PCM during a 600 ms CAT block');
        for (let i = 1; i < duringBlockedCat.length; ++i) {
            assert.equal(duringBlockedCat[i].readUInt32BE(8), duringBlockedCat[i - 1].readUInt32BE(8) + 1);
            assert.equal(duringBlockedCat[i].readBigUInt64BE(12), duringBlockedCat[i - 1].readBigUInt64BE(12) + 480n);
        }
        assert.match(await command(`stream_status ${id}`), /overruns: 0\n/);
        subscribe(other);
        subscribe(udp, token, 0x100);
        await delay(60);
        assert.equal(otherPackets.length, 0, 'another UDP port must not take over');
        assert.match(await command(`stream_status ${id}`), /source_failed: 0\nRPRT 0\n/);
        assert.match(await command(`stream_close ${id}`), /RPRT 0\n/);
        await delay(30);
        const received = packets.length;
        await delay(60);
        assert.equal(packets.length, received, 'stream_close must stop UDP audio');
        assert.match(await command(`stream_close ${id}`), /RPRT -1\n/);
        control.destroy();
        control = undefined;
        slowCat = false;
        udp.close(); udp = undefined;
        other.close(); other = undefined;
        await delay(80);

        const run = (official = false, tx = false) => new Promise((resolve, reject) => {
            const args = tx ? [endpoint] : official ? ['-m', '2', '-r', endpoint, '-t', 'audio_rx',
                '-s', '48000', '-c', '1', '--format', 's16', '--require-native',
                '-d', '2'] : [endpoint, wav, '2'];
            const child = spawn(tx ? txProbe : official ? client : capture, args, { windowsHide: true });
            children.add(child);
            let stdout = '', stderr = '';
            const timer = setTimeout(() => {
                child.kill();
                reject(new Error(`Native client timed out\n${stdout}\n${stderr}\n${requests.join('')}`));
            }, 15000);
            child.stdout.on('data', data => { stdout += data; });
            child.stderr.on('data', data => { stderr += data; });
            child.once('error', error => { clearTimeout(timer); reject(error); });
            child.once('exit', code => {
                clearTimeout(timer);
                children.delete(child);
                resolve({ code, stdout, stderr });
            });
        });
        const official = await run(true);
        assert.equal(official.code, 0, `${official.stdout}\n${official.stderr}\n${requests.join('')}`);
        assert.match(official.stdout, /native stream/);
        assert(!official.stderr.includes("missing required 'type'"), 'ERP echo must not be parsed as caps');
        for (let session = 0; session < 2; ++session) {
            const result = await run();
            assert.equal(result.code, 0, `${result.stdout}\n${result.stderr}\n${requests.join('')}`);
            assert.match(result.stdout, /native stream/);
            assert(!result.stderr.includes("missing required 'type'"));
            assert(!result.stderr.includes('netrigctl_close: close error'));
            const bytes = fs.readFileSync(wav);
            assert.equal(bytes.toString('ascii', 0, 4), 'RIFF');
            assert.equal(bytes.readUInt16LE(22), 1);
            assert.equal(bytes.readUInt32LE(24), 48000);
            assert.equal(bytes.readUInt16LE(34), 16);
            const frames = bytes.readUInt32LE(40) / 2;
            assert.equal(frames, 96000, 'capture must contain exactly two seconds');
            assert.equal(bytes.length, 44 + frames * 2);
            let peak = 0, crossings = 0, previous = bytes.readInt16LE(44);
            for (let offset = 44; offset < bytes.length; offset += 2) {
                const sample = bytes.readInt16LE(offset);
                peak = Math.max(peak, Math.abs(sample));
                if (previous < 0 && sample >= 0) ++crossings;
                previous = sample;
            }
            assert(peak >= 8100 && peak <= 8250, `unexpected PCM amplitude: ${peak}`);
            const frequency = crossings / (frames / 48000);
            assert(frequency >= 990 && frequency <= 1010, `unexpected PCM frequency: ${frequency}`);
        }
        failSource = true;
        const failed = await run();
        assert.equal(failed.code, 1, 'source failure must fail the native client');
        assert.match(failed.stderr, /rig_stream_read:[\s\S]*\(-6\)/);
        assert(!requests.join('').match(/^T [123]/m), 'receive-only tests must not key PTT');
        console.log('Native Hamlib RX: negotiation, token/port binding, close, two native WAV captures and source-failure propagation passed');
        failSource = false;
        transmit = true;
        const tx = await run(false, true);
        assert.equal(tx.code, 0, `${tx.stdout}\n${tx.stderr}\n${requests.join('')}`);
        assert.match(tx.stdout, /frames=96000 conversions=CHANNELS duplex_rx_bytes=[1-9]\d*/);
        let playbackTimer;
        try {
            const code = await Promise.race([playbackDone, new Promise((_, reject) => {
                playbackTimer = setTimeout(() => reject(new Error('TX fixture did not close')), 3000);
            })]);
            assert.equal(code, 0, 'TX fixture must finish cleanly');
        } finally {
            clearTimeout(playbackTimer);
        }
        assert.match(playbackLog, /TX playback: frames=96000 valid=1/);
        assert.match(requests.join(''), /stream_open AUDIO_TX PCM_S16 48000 channels=1/);
        assert.match(requests.join(''), /stream_drain \d+/);
        console.log('Native Hamlib TX: exact 96000 playback frames, mono/stereo conversion, simultaneous RX, remote drain, normal PTT release and close passed');
    } finally {
        control?.destroy();
        udp?.close();
        other?.close();
        for (const socket of sockets) socket.destroy();
        for (const child of children) child.kill();
        await new Promise(resolve => server.close(resolve));
        fs.rmSync(wav, { force: true });
    }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
