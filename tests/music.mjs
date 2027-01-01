import {fixtureKey} from './fixture-key.mjs';
// Only a loopback board with throwaway login state is used.
import {createServer} from 'node:net';
import {once} from 'node:events';
import {spawn} from 'node:child_process';
import {mkdtemp, readFile, writeFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {resolve, join} from 'node:path';
import {setTimeout as wait} from 'node:timers/promises';
import assert from 'node:assert/strict';
import ssh2 from 'ssh2';
import {runPulseIO} from '../tools/nightline-audio/adapter.mjs';

const exe=resolve(process.argv[2]);
for(const secure of [false,true])for(const format of ['midi','module']){
    const root=await mkdtemp(join(tmpdir(),'relay-sound-'));
    const {key,fp:pin}=secure?fixtureKey(ssh2.utils):{key:null,fp:''};
    let child, done, io, screen='', stream, owner;
    const acceptPeer=peer=>{stream=peer;peer.on('error',()=>{})};
    const server=secure?new ssh2.Server({hostKeys:[key]},client=>{
        owner=client;
        client.on('error',()=>{});
        client.on('authentication',ctx=>ctx.method==='password'&&ctx.username==='qa'&&ctx.password==='temporary'?ctx.accept():ctx.reject(['password']));
        client.on('ready',()=>client.on('session',accept=>{
            const session=accept();
            session.on('pty',ok=>ok?.());
            session.on('env',ok=>ok?.());
            session.on('shell',ok=>acceptPeer(ok()));
        }));
    }):createServer(acceptPeer);
    async function until(test) {
        for(let i=0;i<160;i++){
            await wait(50);
            try {screen=(await readFile(join(root,'screen'),'utf8')).split('\n')[0]}catch{continue}
            if(test())return;
        }
        throw Error('Windows peer timed out '+screen);
    }
    try{
        server.listen(0,'127.0.0.1');await once(server,'listening');
        const args=['127.0.0.1',String(server.address().port),'11'];
        if(secure)args.push('qa',pin);
        child=spawn(exe,args,{cwd:root,stdio:['pipe','ignore','ignore'],windowsHide:true,timeout:25000});
        done=once(child,'close');
        child.stdin.end(secure?'temporary\n':'');
        await until(()=>stream&&screen.includes('online=1'));
        if(secure)assert(screen.includes('pin=1'));
        io={
            write:buf=>stream.write(buf),
            onData(fn){stream.on('data',fn);return ()=>stream.off('data',fn)},
            drain:()=>stream.writableNeedDrain?once(stream,'drain'):Promise.resolve(),
            signal:AbortSignal.timeout(10000)
        };
        const result=await runPulseIO(io,{format,consent:true});
        await until(()=>screen.includes('audioError=0')&&Number(/sessionPeak=([^ ]+)/.exec(screen)?.[1])>0);
        assert.equal(result.status,'completed');
        const again=await runPulseIO(io,{format,consent:true});
        assert.equal(again.cacheHit,true);assert.equal(again.status,'completed');
        console.log('PASS cache repeat',secure?'SSH':'Telnet',format,JSON.stringify(result),screen);
        await writeFile(join(root,'action'),'!STOP\n');
        assert.equal((await done)[0],0);
    }finally{
        if(child&&child.exitCode===null)child.kill();
        if(done)await done.catch(()=>{});
        stream?.destroy();owner?.end();server.close();
        await rm(root,{recursive:true,force:true,maxRetries:10});
    }
}
