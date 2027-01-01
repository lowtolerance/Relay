import {createRequire} from 'node:module';
import {createServer} from 'node:net';
import {once} from 'node:events';
import {spawn} from 'node:child_process';
import {resolve} from 'node:path';
import {readFileSync,mkdirSync,writeFileSync,rmSync} from 'node:fs';
import {fixtureKey} from './fixture-key.mjs';
import assert from 'node:assert/strict';
const ssh2=createRequire(import.meta.url)('ssh2');
const {key,fp}=fixtureKey(ssh2.utils);
const seen=[],clients=[];
const keyLogin=process.argv.includes('--key');
const identity=keyLogin?fixtureKey(ssh2.utils):null;
const clientKey=identity?ssh2.utils.parseKey(identity.key):null;
let verified=false;
function block(ssh){
  const bytes=Buffer.alloc(128,ssh?83:84);
  let crc=0;
  for(const c of bytes){
    crc^=c<<8;
    for(let i=0;i<8;i++)crc=((crc<<1)^((crc&0x8000)?0x1021:0))&65535;
  }
  const packet=Buffer.concat([Buffer.from([1,1,254]),bytes,Buffer.from([crc>>8,crc&255])]);
  return ssh?packet:Buffer.from([...packet].flatMap(x=>x===255?[255,255]:[x]));
}
function board(stream,ssh){
  const id=ssh?'SSH':'TEL';
  stream.on('error',()=>{});
  stream.write('\x1b[2J\x1b[H'+(ssh?'Lo':'Ha'));
  setTimeout(()=>stream.write(ssh?'gin: ':'ndle: '),110);
  let buf='',stage=0;
  stream.on('data',b=>{
    buf+=b.toString('latin1');
    if(stage===2)assert(!buf.includes('!'),'review leaked input');
    if(!stage&&buf.includes('guest\r')){
      seen.push(id+' guest');stage=ssh?1:2;buf='';
      stream.write(ssh?'\r\nPassword: ':'\r\nREADY TEL');
    }else if(stage===1&&buf.includes('site-fixture\r')){
      seen.push(id+' site');stage=2;buf='';stream.write('\r\nREADY SSH');
    }else if(stage===2&&buf.includes(ssh?'a':'b')){
      seen.push(id+' key');stage=3;buf='';stream.write('\r\nOK '+id);
    }else if(stage===3&&buf.includes('C')){
      stage=4;buf='';setTimeout(()=>stream.write(block(ssh)),350);
    }else if(stage===4&&buf.includes('\x06')){
      stage=5;buf='';stream.write(Buffer.from([4]));
    }else if(stage===5&&buf.includes('\x06')){
      stage=6;seen.push(id+' file');
    }
  });
}
const tel=createServer(s=>{clients.push(s);board(s,false)});
const ssh=new ssh2.Server({hostKeys:[key]},c=>{
  clients.push(c);c.on('error',()=>{});
  c.on('authentication',ctx=>{
    if(keyLogin){
      if(ctx.method==='publickey'&&ctx.username==='relay'&&ctx.key.data.equals(clientKey.getPublicSSH())){
        if(!ctx.signature)return ctx.accept();
        verified=clientKey.verify(ctx.blob,ctx.signature,ctx.hashAlgo)===true;
        if(verified)return ctx.accept();
      }
      return ctx.reject(['publickey']);
    }
    return ctx.method==='password'&&ctx.username==='relay'&&ctx.password==='transport-fixture'?ctx.accept():ctx.reject(['password']);
  });
  c.on('ready',()=>c.on('session',accept=>{
    const s=accept();s.on('env',ok=>ok?.());s.on('pty',ok=>ok?.());s.on('shell',ok=>board(ok(),true));
  }));
});
const cwd=resolve(keyLogin?'dual-key':'dual');mkdirSync(cwd);
const keyfile=resolve(cwd,'ephemeral.key');
try{
  if(keyLogin)writeFileSync(keyfile,identity.key,{mode:0o600,flag:'wx'});
  for(const s of [ssh,tel]){s.listen(0,'127.0.0.1');await once(s,'listening');}
  const child=spawn(resolve(process.argv[2]),['127.0.0.1',String(ssh.address().port),'relay',fp,'127.0.0.1',String(tel.address().port)],{cwd,timeout:30000});
  child.stdin.end(keyLogin?'':'transport-fixture\n');
  const [rc]=await once(child,'exit');
  for(const f of ['result','status','failure'])try{console.log(readFileSync(resolve(cwd,f),'utf8'));}catch{}
  assert.equal(rc,0);
  assert.equal(verified,keyLogin);
  assert.deepEqual(seen.sort(),['SSH file','SSH guest','SSH key','SSH site','TEL file','TEL guest','TEL key']);
  console.log('PASS simultaneous SSH and Telnet, '+(keyLogin?'client key':'password')+', login branches, two replays and two XMODEM receives in the manager');
}finally{
  for(const c of clients)c.destroy?.();
  ssh.close();tel.close();
  if(keyLogin)rmSync(keyfile,{force:true});
}
