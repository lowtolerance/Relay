// Portable CTerm probe for an explicitly selected, otherwise idle terminal.
// No file lookup, automatic activation, persistent caller state or media library.
import {createHash} from 'node:crypto';

const forms = Object.freeze({
    module: {id: 103, op: 'QueueModule', ext: 'mod'},
    midi: {id: 102, op: 'QueueMIDI', ext: 'mid'}
});
const apc = body => '\x1b_SyncTERM:' + body + '\x1b\\';
const digest = (bytes, algorithm) => createHash(algorithm).update(bytes).digest('hex');
const kind = format => {
    if (format !== 'module' && format !== 'midi') throw TypeError('Expected module or midi');
    return forms[format];
};

export function pulse(format) {
    kind(format);
    if (format === 'midi') {
        // One short unpitched percussion event on MIDI channel 10.
        const event = Buffer.from([0, 0x99, 42, 80, 30, 0x89, 42, 0, 0, 0xff, 0x2f, 0]);
        const header = Buffer.from('4d546864000000060000000100784d54726b00000000','hex');
        header.writeUInt32BE(event.length,18);
        return Buffer.concat([header,event]);
    }
    // ProTracker container with one synthetic, decaying noise impulse.
    const sampleSize = 640, bytes = Buffer.alloc(1084 + 1024 + sampleSize);
    bytes.writeUInt16BE(sampleSize / 2,42);
    bytes[45] = 36;
    bytes.writeUInt16BE(1,48);
    bytes[950] = 1;
    bytes.write('M.K.',1080);
    bytes.set([1,172,0x1d,0],1084); // sample 1, break after the first row
    let random = 17;
    for (let i = 0; i < sampleSize; ++i) {
        random = (Math.imul(1664525,random) + 1013904223) >>> 0;
        const gain = (1 - i/sampleSize) ** 2;
        bytes.writeInt8(Math.trunc(((random >>> 24)-128) * gain),2108+i);
    }
    return bytes;
}

// Split only at byte boundaries. Each chunk is base64 encoded independently.
// A report every 256 KiB prevents large writes filling the remote audio queue.
export function prepare(format, bytes, chunkSize=16384) {
    const {ext,op,id} = kind(format);
    if (!Buffer.isBuffer(bytes) || !bytes.length || bytes.length > 2*1024*1024)
        throw RangeError('Audio entry must contain 1 to 2097152 bytes');
    if (!Number.isInteger(chunkSize) || chunkSize < 512 || chunkSize > 32768)
        throw RangeError('Choose a chunk size from 512 through 32768 bytes');
    const key = 'relay-pulse-' + digest(bytes,'sha256') + '.' + ext;
    // Relay's exact-name cache listing uses MD5 for interoperability.
    const list = apc('C;L;' + key);
    const expected = hash => apc('C;L\n' + key + '\t' + hash);
    const chunks = [];
    const current = createHash('md5');
    for (let offset=0,count=0; offset<bytes.length; offset+=chunkSize) {
        const part = bytes.subarray(offset,offset+chunkSize);
        current.update(part);
        ++count;
        const end = offset + part.length === bytes.length;
        const checkpoint = end || count >= Math.min(48,Math.floor(262144/chunkSize));
        chunks.push({
            wire: apc('C;' + (offset ? 'A;' : 'S;') + key + ';' + part.toString('base64')),
            expect: checkpoint ? expected(current.copy().digest('hex')) : null
        });
        if (checkpoint) count = 0;
    }
    return {id,key,list,chunks,expected: chunks.at(-1).expect,queue: apc('A;' + op + ';' + key)};
}

// A dedicated binary session owns the byte stream while the user waits. No
// user input is recorded, logged or replayed through the board's key decoder.
export async function runPulseIO(io, {consent=false,format='module',timeoutMs=4000}={}) {
    if (consent !== true) return {status:'disabled'};
    return deliver(io,format,prepare(format,pulse(format),1024),timeoutMs,true);
}

// The host supplies an explicitly selected in-memory track. No path arguments.
// Release the keyboard when the player starts so doors can remain interactive.
export async function queueTrack(session, {consent=false, format, bytes, timeoutMs=4000}={}){
    if(consent!==true)return {status:'disabled'};
    if(!['ssh','telnet'].includes(session?.t?.kind))return {status:'unavailable'};
    if(session.closed||session.rawInput||session.interruptFn||session.terminal?.transferring)
        return {status:'busy'};
    const plan=prepare(format,bytes);
    return session.binary(io=>deliver(io,format,plan,timeoutMs,false));
}
async function deliver(io,format,plan,timeoutMs,waitForEnd){
    if (!Number.isInteger(timeoutMs) || timeoutMs < 10 || timeoutMs > 15000)
        throw RangeError('Invalid timeout');
    let pending, buffer = '', failed;
    const abort = () => {
        failed = new Error('Probe canceled');
        pending?.reject(failed);
    };
    const off = io.onData(bytes => {
        if (bytes.length > 4096 || buffer.length + bytes.length > 4096 || bytes.includes(3)) return abort();
        buffer += Buffer.from(bytes).toString('latin1');
        pending?.check();
    });
    io.signal?.addEventListener('abort',abort,{once:true});
    async function send(text) {
        if (failed || io.signal?.aborted) throw failed ?? new Error('Probe canceled');
        io.write(Buffer.from(text,'ascii'));
        if (io.drain) await io.drain();
    }
    async function waitFor(regex) {
        if (failed || io.signal?.aborted) throw failed ?? new Error('Probe canceled');
        let timer;
        try {
            return await new Promise((resolve,reject) => {
                timer = setTimeout(() => reject(new Error('CTerm response timeout')),timeoutMs);
                pending = {reject,check() {
                    const m = regex.exec(buffer);
                    if (!m) return;
                    buffer = buffer.slice(m.index + m[0].length);
                    pending = null;
                    resolve(m[0]);
                }};
                pending.check();
            });
        } finally { clearTimeout(timer); pending=null; }
    }
    const listing = async () => {
        await send(plan.list);
        return waitFor(/\x1b_SyncTERM:C;L\n[^\x1b]{0,256}\x1b\\/);
    };
    try {
        await send(apc('Q;' + format));
        const response = await waitFor(new RegExp('\x1b\\[=7;' + plan.id + ';[01]n'));
        if (response.endsWith(';0n')) return {status:'unsupported',format};
        await send('\x1b[=7;0n');
        if ((await waitFor(/\x1b\[=7;0;[01]n/)).endsWith(';1n')) return {status:'busy',format};
        const hit = (await listing()) === plan.expected;
        if (!hit) {
            for (const chunk of plan.chunks) {
                await send(chunk.wire);
                if (chunk.expect && await listing() !== chunk.expect)
                    throw new Error('CTerm cache verification failed');
            }
        }
        // One write keeps the start query and completion subscription together.
        await send(plan.queue + (waitForEnd?apc('A;Update;C=0'):'') + '\x1b[=7;0n');
        const start = await waitFor(/\x1b\[=7;0;[01]n/);
        if (!start.endsWith(';1n')) throw new Error('No channel 0 start report');
        if(waitForEnd)await waitFor(/\x1b\[=7;0;0n/);
        return {status:waitForEnd?'completed':'started',format,cacheHit:hit,key:plan.key,uploads:hit?0:plan.chunks.length};
    } finally {
        io.signal?.removeEventListener('abort',abort);
        off();
        buffer='';
    }
}

export async function runPulse(session, options={}) {
    if (options.consent !== true) return {status:'disabled'};
    if (!['ssh','telnet'].includes(session?.t?.kind)) return {status:'unavailable'};
    if (session.closed || session.rawInput || session.interruptFn || session.terminal?.transferring)
        return {status:'busy'};
    return session.binary(io => runPulseIO(io, options));
}
