import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import test from 'node:test';
import {queueTrack,runPulse,prepare,pulse,runPulseIO} from './adapter.mjs';

function rig(mode='ok') {
    const cache=new Map(), commands=[];
    const abort=new AbortController();
    let receive, plays=0;
    const reply=value=>{
        for (const c of value) receive(Buffer.from(c));
    };
    const io = {
        signal:abort.signal,
        onData(cb){assert.equal(receive,undefined);receive=cb;return ()=>{receive=undefined;};},
        async drain(){},
        write(bytes){
            const wire=bytes.toString('latin1');
            assert(Buffer.from(wire,'ascii').equals(bytes));
            commands.push(wire);
            if(mode==='timeout')return;
            if(mode==='cancel'){abort.abort();return;}
            const supported=mode==='unsupported'?0:1;
            if(wire==='\x1b_SyncTERM:Q;module\x1b\\')return reply('\x1b[=7;103;'+supported+'n');
            if(wire==='\x1b_SyncTERM:Q;midi\x1b\\')return reply('\x1b[=7;102;'+supported+'n');
            if(wire==='\x1b[=7;0n')return reply('\x1b[=7;0;'+(mode==='busy'?1:0)+'n');
            const cacheAction=/^\x1b_SyncTERM:C;([SAL]);([a-z0-9.-]+)(?:;([A-Za-z0-9+/=]+))?\x1b\\$/.exec(wire);
            if(cacheAction){
                const [,op,key,data]=cacheAction;
                if(op==='L') {
                    const value=cache.get(key);
                    const pair=value?key+'\t'+createHash('md5').update(value).digest('hex'):'';
                    return reply('\x1b_SyncTERM:C;L\n'+pair+'\x1b\\');
                }
                const part=Buffer.from(data,'base64');
                assert.equal(part.toString('base64'),data);
                if(mode==='corrupt')part[0]^=1;
                cache.set(key,op==='S'?part:Buffer.concat([cache.get(key),part]));
                return;
            }
            const queue=/^\x1b_SyncTERM:A;Queue(MIDI|Module);([a-z0-9.-]+)\x1b\\(?:\x1b_SyncTERM:A;Update;C=0\x1b\\)?\x1b\[=7;0n$/.exec(wire);
            assert(queue);
            assert.deepEqual(cache.get(queue[2]),pulse(queue[1].toLowerCase()));
            ++plays;
            reply('\x1b[=7;0;1n\x1b[=7;0;0n');
        }
    };
    return {io,commands,get plays(){return plays;},get detached(){return !receive;}};
}

for(const kind of ['ssh','telnet'])test(kind+' session, fragmented responses, cache hit and both queues', async()=>{
    const r=rig();
    const session={t:{kind},binary:run=>run(r.io)};
    for(const format of ['module','midi']){
        const first=await runPulse(session,{consent:true,format});
        assert.equal(first.status,'completed');
        assert.equal(first.uploads,format==='module'?3:1);
        assert.equal(first.cacheHit,false);
        const again=await runPulse(session,{consent:true,format});
        assert.equal(again.cacheHit,true);
        assert.equal(again.uploads,0);
    }
    assert.equal(r.plays,4);
    assert(r.detached);
});

test('requires opt-in and refuses other modes, busy terminal and disabled audio',async()=>{
    const r=rig();
    assert.equal((await runPulseIO(r.io)).status,'disabled');
    assert.equal((await runPulse({t:{kind:'web'}},{consent:true})).status,'unavailable');
    assert.equal((await runPulse({t:{kind:'ssh'},rawInput:true},{consent:true})).status,'busy');
    assert.equal(r.commands.length,0);
    for(const status of ['busy','unsupported']){
        const q=rig(status);
        assert.equal((await runPulseIO(q.io,{consent:true})).status,status);
        assert(q.detached && !q.plays && q.commands.length<=2);
    }
});
test('rejects changed cache contents, timeout and abort, detaches input handler',async()=>{
    for(const mode of ['corrupt','timeout','cancel']){
        const r=rig(mode);
        await assert.rejects(runPulseIO(r.io,{consent:true,timeoutMs:20}),/verification failed|timeout|canceled/);
        assert(r.detached && r.plays===0);
    }
});
test('entry bounds, generated keys, chunk fences and exact byte reassembly',()=>{
    const limit=2*1024*1024;
    for(const n of [0,limit+1])assert.throws(()=>prepare('module',Buffer.alloc(n)),RangeError);
    assert.throws(()=>prepare('raw',pulse('module')),TypeError);
    const data=Buffer.alloc(limit,89);
    const plan=prepare('module',data);
    assert.equal(plan.chunks.length,128);
    assert.equal(plan.chunks.filter(c=>c.expect).length,8);
    assert.equal(plan.key,'relay-pulse-'+createHash('sha256').update(data).digest('hex')+'.mod');
    const received=Buffer.concat(plan.chunks.map(c=>Buffer.from(c.wire.slice(0,-2).split(';').at(-1),'base64')));
    assert.deepEqual(received,data);
});

test('queueTrack releases the live session at start, no subsequent idle report requested',async()=>{
    for(const format of ['midi','module']){
        const r=rig();
        const session={t:{kind:'telnet'},binary:run=>run(r.io)};
        assert.equal((await queueTrack(session,{format})).status,'disabled');
        const out=await queueTrack(session,{format,bytes:pulse(format),consent:true});
        assert.equal(out.status,'started');
        assert.equal(out.uploads,1);
        assert(!r.commands.at(-1).includes('A;Update'));
        assert(r.detached);
    }
});
