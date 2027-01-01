// node tests/key_pair.mjs build/key_pair.exe  (ssh2 installed locally)
import {fixtureKey} from './fixture-key.mjs';
import {once} from 'node:events';
import {generateKeyPairSync} from 'node:crypto';
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {resolve,join} from 'node:path';
import {mkdtemp,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import assert from 'node:assert/strict';
const ssh2=createRequire(import.meta.url)('ssh2');
const {key,fp}=fixtureKey(ssh2.utils);
const plain=fixtureKey(ssh2.utils).key;
const passphrase='relay-test-only';
let locked;
for(let tries=0;tries<4;++tries) {
  const pair=ssh2.utils.generateKeyPairSync('ed25519',{passphrase,cipher:'aes256-ctr'});
  const parsed=ssh2.utils.parseKey(pair.private,passphrase);
  if(parsed instanceof Error || !parsed.getPublicSSH().equals(Buffer.from(pair.public.trim().split(/\s+/)[1],'base64'))) continue;
  locked=pair.private;
  break;
}
assert.ok(locked,'Unable to initialize the encrypted fixture');
const ec=generateKeyPairSync('ec',{namedCurve:'prime256v1'}).privateKey;
const ecPublic=ssh2.utils.parseKey(ec.export({type:'sec1',format:'pem'})).getPublicSSH();
const pem=ec.export({type:'sec1',format:'pem',passphrase,cipher:'aes-256-cbc'});
const pkcs8=ec.export({type:'pkcs8',format:'pem',passphrase,cipher:'aes-256-cbc'});
for(const mode of ['plain','encrypted','pem','pkcs8','crlf','denied','changed','untrusted','missing','telnet',
                  'challenge','anonymous','cancel','wrong','malformed','absent']){
  const cwd=await mkdtemp(join(tmpdir(),'relay-ssh-'));
  const sockets=[],methods=[];
  const unlocked=mode==='plain'||mode==='denied';
  const usingEC=mode==='pem'||mode==='pkcs8';
  const fixture=mode==='pem'?pem:mode==='pkcs8'?pkcs8:mode==='crlf'?locked.replace(/\r?\n/g,'\r\n'):unlocked?plain:locked;
  const clientKey=ssh2.utils.parseKey(usingEC?ec.export({type:'sec1',format:'pem'}):unlocked?plain:locked,
                                      unlocked||usingEC?undefined:passphrase);
  const expected=usingEC?ecPublic:clientKey.getPublicSSH();
  let verified=0,shells=0;
  const server=new ssh2.Server({hostKeys:[key]},client=>{
    sockets.push(client);
    client.setNoDelay(true);
    client.on('error',()=>{});
    client.on('authentication',ctx=>{
      methods.push(ctx.method);
      if(mode==='anonymous'&&ctx.method==='none')return ctx.accept();
      if(mode==='challenge')return ctx.reject(['keyboard-interactive','password']);
      if(ctx.method==='publickey'&&ctx.username==='relay'&&ctx.key.data.equals(expected)){
        if(!ctx.signature)return ctx.accept();
        if(clientKey.verify(ctx.blob,ctx.signature,ctx.hashAlgo)===true){
          ++verified;
          if(mode!=='denied')return ctx.accept();
          return ctx.reject(['keyboard-interactive','password']);
        }
      }
      ctx.reject(['publickey','password','keyboard-interactive']);
    });
    client.on('ready',()=>client.on('session',accept=>{
      const session=accept();
      session.on('pty',ok=>ok?.());
      session.on('shell',ok=>{
        ++shells;
        const channel=ok();
        channel.on('error',()=>{});
        channel.write('READY');
      });
    }));
  });
  try{
    if(mode!=='absent')await writeFile(join(cwd,'fixture.key'),mode==='malformed'?'not a key':fixture,
                                          {flag:'wx',mode:0o600});
    server.listen(0,'127.0.0.1');await once(server,'listening');
    const child=spawn(resolve(process.argv[2]),[mode,String(server.address().port),fp],{cwd,stdio:'inherit',timeout:20000});
    const [rc,signal]=await once(child,'exit');
    assert.equal(rc,0,mode+' exit '+rc+' '+signal);
    const success=['plain','encrypted','crlf','pem','pkcs8'].includes(mode);
    assert.equal(shells,Number(success));
    assert.equal(verified,Number(success||mode==='denied'));
    assert.ok(methods.every(m=>m==='none'||m==='publickey'));
    if(!success&&mode!=='denied')assert.ok(!methods.includes('publickey'));
    if(['changed','missing','untrusted','telnet'].includes(mode))assert.equal(methods.length,0);
    if(['missing','telnet'].includes(mode))assert.equal(sockets.length,0);
    console.log('PASS SSH key',mode);
  }finally{
    for(const s of sockets)s.end();
    server.close();server.closeAllConnections?.();
    await rm(cwd,{force:true,recursive:true});
  }
}
