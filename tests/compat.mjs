// Windows-only integration check. No Internet access or saved profiles.
import { createServer } from 'node:net';
import { once } from 'node:events';
import { spawn } from 'node:child_process';
import { mkdtemp, readFile, writeFile, rename, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { resolve, join } from 'node:path';
import { setTimeout as wait } from 'node:timers/promises';
import { createHash } from 'node:crypto';
import assert from 'node:assert/strict';

const exe=resolve(process.argv[2]);
async function run(profile, exercise) {
    const dir=await mkdtemp(join(tmpdir(),'relay-'));
    const file=name=>join(dir,name);
    const server=createServer();
    let child, peer, closed, wire='', status='';
    try {
        server.listen(0,'127.0.0.1');
        await once(server,'listening');
        const connect=once(server,'connection',{signal:AbortSignal.timeout(8000)});
        child=spawn(exe,['127.0.0.1',String(server.address().port),String(profile)],
                    {cwd:dir,windowsHide:true,stdio:'ignore',timeout:25000});
        closed=once(child,'close');
        [peer]=await Promise.race([connect,closed.then(()=>{throw Error('Early exit')})]);
        peer.on('data',buf=>wire+=buf.toString('latin1'));
        const send=text=>peer.write(text,'latin1');
        const until=async check=>{
            for(let n=0;n<120;++n) {
                await wait(50);
                try {status=(await readFile(file('screen'),'utf8')).split('\n')[0]}catch {continue}
                if(check(wire,status))return;
            }
            throw Error('Timed out on '+check+' '+status+' '+JSON.stringify(wire.slice(-300)));
        };
        const action=async command=>{
            await writeFile(file('pending'),command+'\n');
            await rename(file('pending'),file('action'));
        };
        await until((w,s)=>s.includes('online=1'));
        await exercise({send,until,action});
        console.log('PASS profile',profile,status);
        await action('!STOP');
        assert.equal((await closed)[0],0);
    } finally {
        if(child && child.exitCode===null)child.kill();
        if(closed)await closed.catch(()=>{});
        peer?.destroy();
        server.close();
        await rm(dir,{recursive:true,force:true,maxRetries:10});
    }
}
await run(6,async({send,until,action})=>{
    send('\x1b[!');
    await until(w=>w.includes('RIPSCRIP015400'));
    send('\r\n!|*|1B00000200ZM0000080F080700000E07000000|1U0K1C3C282520<>Mail<>M^M\r\n');
    await until((w,s)=>s.includes('regions=1')&&!w.includes('M\r'));
    await action('!CLICK');
    await until(w=>w.includes('M\r'));
    await action('!CHAR');
    await until(w=>w.replaceAll('\x00','').includes('M\rM\r'));
    send('!|1K\r\n');
    await until((w,s)=>s.includes('regions=0'));
});
await run(9,async({send,until})=>{
    send('\x1b[2J\x1b[H\x1b#3HEAD\x1b[2;1H\x1b#4HEAD\x1b[6n');
    await until(w=>w.includes('\x1b[2;5R'));
});
await run(11,async({send,until})=>{
    const apc=body=>send('\x1b_SyncTERM:'+body+'\x1b\\');
    send('\x1b[c\x1b[<0c');
    apc('Q;libsndfile');apc('Q;libsndfileFormat;1;2');apc('Q;module');
    await until(w=>['=67;84;101;114;109;1;329c','<0;4;7c','=7;100;1n','=7;101;1;2;1n','=7;103;1n'].every(x=>w.includes('\x1b['+x)));
    // Short filtered noise burst with a decaying envelope, mono signed 16-bit PCM.
    const pcm=Buffer.alloc(44+8820*2);
    pcm.write('RIFF');pcm.writeUInt32LE(pcm.length-8,4);pcm.write('WAVEfmt ',8);
    pcm.writeUInt32LE(16,16);pcm.writeUInt16LE(1,20);pcm.writeUInt16LE(1,22);
    pcm.writeUInt32LE(44100,24);pcm.writeUInt32LE(88200,28);
    pcm.writeUInt16LE(2,32);pcm.writeUInt16LE(16,34);pcm.write('data',36);
    pcm.writeUInt32LE(pcm.length-44,40);
    let state=101,sample=0;
    for(let i=44;i<pcm.length;i+=2){
        state=(Math.imul(state,1664525)+1013904223)>>>0;
        sample=0.7*sample+0.3*((state>>>16)-32768);
        pcm.writeInt16LE(sample*(1-i/pcm.length),i);
    }
    apc('C;S;test.wav;'+pcm.toString('base64'));apc('C;L;test.wav');
    const digest=createHash('md5').update(pcm).digest('hex');
    await until(w=>w.includes('test.wav\t'+digest));
    apc('A;Load;S=7;test.wav');apc('A;Queue;C=2;S=7');apc('A;Update;C=2');
    await until((w,s)=>w.includes('\x1b[=7;2;0n') && s.includes('audioError=0') &&
        Number(/sessionPeak=([^ ]+)/.exec(s)?.[1])>0);
});

import {pulses} from './tracker-pulses.mjs';
for(const [ext,bytes] of Object.entries(pulses)){
    await run(11,async({send,until})=>{
        const apc=body=>'\x1b_SyncTERM:'+body+'\x1b\\';
        const key='noise.'+ext;
        send(apc('C;S;'+key+';'+bytes.toString('base64'))+apc('A;QueueModule;'+key)+
            apc('A;Update;C=0')+'\x1b[=7;0n');
        await until((w,s)=>w.includes('\x1b[=7;0;1n')&&w.includes('\x1b[=7;0;0n')&&
            s.includes('audioError=0')&&Number(/sessionPeak=([^ ]+)/.exec(s)?.[1])>0);
        console.log('PASS tracker',ext);
    });
}
