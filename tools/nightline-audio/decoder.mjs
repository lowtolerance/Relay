import {spawn} from 'node:child_process';
import {once} from 'node:events';
import assert from 'node:assert/strict';
import {runPulseIO} from './adapter.mjs';

const child=spawn(process.argv[2],[],{stdio:['pipe','pipe','inherit']});
const done=once(child,'close');
try {
    const io={
        write(bytes){child.stdin.write(bytes.toString('hex')+'\n')},
        onData(cb){child.stdout.on('data',cb);return ()=>child.stdout.off('data',cb)}
    };
    for(const format of ['module','midi']){
        for(const hit of [false,true]){
            const result=await runPulseIO(io,{consent:true,format});
            assert.equal(result.status,'completed');
            assert.equal(result.cacheHit,hit);
            console.log(result);
        }
    }
}finally{
    child.stdin.end();
}
assert.equal((await done)[0],0);
