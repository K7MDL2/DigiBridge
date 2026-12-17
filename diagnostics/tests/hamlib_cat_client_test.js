const net = require('node:net');
const { spawn } = require('node:child_process');
const assert = require('node:assert/strict');

async function main() {
    const [backend, rigctl] = process.argv.slice(2);
    const children = new Set();
    const sockets = new Set();
    const requests = [];
    const server = net.createServer(socket => {
        sockets.add(socket);
        const child = spawn(backend, ['--stdio'], { windowsHide: true });
        children.add(child);
        socket.on('data', data => requests.push(data.toString()));
        socket.pipe(child.stdin);
        child.stdout.pipe(socket);
        child.stderr.on('data', data => process.stderr.write(data));
        child.on('error', error => socket.destroy(error));
        child.stdin.on('error', () => socket.destroy());
        socket.on('error', () => {});
        socket.on('close', () => { sockets.delete(socket); child.stdin.end(); child.kill(); });
        child.on('exit', () => { children.delete(child); socket.end(); });
    });
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    const endpoint = `127.0.0.1:${server.address().port}`;
    try {
        const runClient = () => new Promise((resolve, reject) => {
            const child = spawn(rigctl, [
                '-vvvvv', '-m', '2', '-r', endpoint,
                'f', 'm', 'v', 't', 's', 'F', '14076000', 'f',
                'M', 'USB', '2400', 'm',
                'S', '1', 'VFOB', 's', 'I', '14078500', 'i',
                'X', 'LSB', '2100', 'x', 'K', '14079000', 'PKTUSB', '3200', 'k',
                'f', 'm', 'v', 'F', '7074000', 'S', '1', 'VFOB',
                'I', '7076500', 'i', 'f', 'S', '0', 'VFOA', 's',
                'l', 'SWR', 'l', 'RFPOWER_METER_WATTS',
                'T', '1', 't', 'T', '0', 't',
            ], { windowsHide: true });
            children.add(child);
            let stdout = '', stderr = '';
            const timer = setTimeout(() => {
                child.kill();
                reject(new Error(`Hamlib client timed out\n${stderr}\nRequests:\n${requests.join('')}`));
            }, 15000);
            child.stdout.on('data', data => { stdout += data; });
            child.stderr.on('data', data => { stderr += data; });
            child.on('error', reject);
            child.on('exit', code => {
                clearTimeout(timer);
                children.delete(child);
                resolve({ code, stdout, stderr });
            });
        });
        for (let session = 0; session < 2; ++session) {
            const result = await runClient();
            assert.equal(result.code, 0, `${result.stderr}\nRequests:\n${requests.join('')}`);
            assert(!result.stderr.includes('netrigctl_close: close error'),
                'Hamlib did not receive a successful quit acknowledgement');
            assert.deepEqual(result.stdout.trim().split(/\r?\n/), [
                "Opened rig model 2, 'NET rigctl'",
                '14074000', 'USB', '2400', 'VFOA', '0', '0', 'VFOA',
                '14076000', 'USB', '2400',
                '1', 'VFOB', '14078500', 'LSB', '2100',
                '14079000', 'PKTUSB', '3200',
                '14076000', 'USB', '2400', 'VFOA',
                '7076500', '7074000', '0', 'VFOA', '1.5', '25', '1', '0',
            ]);
        }
        assert(requests.join('').includes('\\dump_state'));
        assert(requests.join('').includes('S 1 VFOB\n'));
        assert.match(requests.join(''), /^I 14078500(?:\.0+)?\r?$/m);
        assert.match(requests.join(''), /^(?:X|M) LSB 2100\r?$/m);
        assert.match(requests.join(''), /^l SWR\r?$/m);
        assert.match(requests.join(''), /^l RFPOWER_METER_WATTS\r?$/m);
        assert.equal(requests.join('').split('q\n').length - 1, 2);
        console.log('Installed WSJT-X Hamlib NET rigctl client: independent RX/split CAT, acknowledged close and reconnect passed');
    } finally {
        for (const socket of sockets) socket.destroy();
        for (const child of children) child.kill();
        await new Promise(resolve => server.close(resolve));
    }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
