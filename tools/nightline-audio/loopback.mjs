import {spawn} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {once} from 'node:events';
import {createInterface} from 'node:readline';
import assert from 'node:assert/strict';
const [folder,peerPath]=process.argv.slice(2);
if(!folder||!peerPath)throw Error('Pass the local Nightline bbs directory and the compiled peer');
for(const protocol of ['telnet','ssh']){
    const server=spawn(process.execPath,[fileURLToPath(new URL('fixture.mjs',import.meta.url)),folder,protocol,'--consent'],
        {stdio:['ignore','pipe','inherit'],timeout:35000});
    const done=once(server,'close');
    let client,exit,pass='',pin='unused',results=[];
    try{
        for await(const line of createInterface({input:server.stdout})){
            if(line.startsWith('Ephemeral account relay, password '))pass=line.split(' ').pop();
            if(line.startsWith('Host fingerprint SHA256:'))pin=line.split(' ').pop();
            const m=line.match(/^Connect once to 127\.0\.0\.1 port (\d+) /);
            if(m&&!client){
                client=spawn(peerPath,[protocol,m[1],pin],{stdio:['pipe','inherit','inherit'],timeout:30000});
                exit=once(client,'close');
                client.stdin.end(pass+'\n');
            }
            if(line.startsWith('{'))results.push(JSON.parse(line));
        }
        assert.equal((await done)[0],0);
        assert(client);assert.equal((await exit)[0],0);
        assert.deepEqual(results.map(r=>[r.format,r.status,r.cacheHit]),['module','midi','module','midi'].map((name,i)=>[name,'completed',i>=2]));
        console.log('PASS Nightline transport',protocol,'4/4');
    }finally{
        if(client&&client.exitCode===null)client.kill();
        if(server.exitCode===null)server.kill();
    }
}
