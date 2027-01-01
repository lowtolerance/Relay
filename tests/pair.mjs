import {fixtureKey} from './fixture-key.mjs';
// node tests/pair.mjs build/pair.exe  (ssh2 installed locally)
import {createServer} from 'node:net';
import {once} from 'node:events';
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {resolve,join} from 'node:path';
import {mkdtemp,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import assert from 'node:assert/strict';
const ssh2=createRequire(import.meta.url)('ssh2');
const {key,fp}=fixtureKey(ssh2.utils);
const names=['XMODEM','YMODEM','YMODEM-G','ZMODEM resume','Kermit'];
for(const mode of ['telnet','ssh'])for(const [n,name] of names.entries()){
  const cwd=await mkdtemp(join(tmpdir(),'relay-pair-'));
  const ends=[],sockets=[];
  function pair(s){
    s.on('error',()=>{});
    ends.push(s);
    if(ends.length===2){
      ends[0].pipe(ends[1],{end:false});
      ends[1].pipe(ends[0],{end:false});
    }
  }
  const server=mode==='telnet'?createServer(s=>{
    s.setNoDelay(true);
    pair(s); // pass IAC doubled bytes through unchanged
  }):new ssh2.Server({hostKeys:[key]},client=>{
    sockets.push(client);
    client.setNoDelay(true);
    client.on('error',()=>{});
    client.on('authentication',ctx=>ctx.method==='password'&&ctx.username==='relay'&&ctx.password==='relay'?ctx.accept():ctx.reject(['password']));
    client.on('ready',()=>client.on('session',accept=>{
      const session=accept();
      session.on('env',ok=>ok?.());
      session.on('pty',ok=>ok?.());
      session.on('shell',ok=>pair(ok()));
    }));
  });
  server.listen(0,'127.0.0.1');await once(server,'listening');
  try{
    const child=spawn(resolve(process.argv[2]),[mode,String(n),String(server.address().port),fp],{cwd,stdio:'inherit',timeout:18000});
    const [rc,signal]=await once(child,'exit');
    assert.equal(rc,0,mode+' '+name+' exit '+rc+' '+signal);
    assert.equal(ends.length,2);
    console.log('PASS',mode,name,8192);
  }finally{
    for(const s of ends)s.destroy();
    for(const s of sockets)s.end();
    server.close();server.closeAllConnections?.();
    await rm(cwd,{force:true,recursive:true});
  }
}
