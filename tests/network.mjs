import {fixtureKey} from './fixture-key.mjs';
// With a TAF checkout and ssh2 from the test environment:
// RELAY_TAF_ROOT=/path/to/TAF node tests/network.mjs <path to C++ test executable>
import {createServer} from 'node:net';
import {once} from 'node:events';
import {spawn} from 'node:child_process';
import {createRequire} from 'node:module';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
const ssh2=createRequire(import.meta.url)('ssh2');
const root=resolve(process.env.RELAY_TAF_ROOT||'../taf');
const source=name=>import(pathToFileURL(resolve(root,'src/transport/'+name+'.js')));
const {sshTransport}=await source('ssh'),{telnetTransport}=await source('telnet');
const {key,fp}=fixtureKey(ssh2.utils);
const termModule=name=>import(pathToFileURL(resolve(root,'src/term/'+name+'.js')));
const {openRemoteSession,inspectClient}=await termModule('client');
const {adaptiveDisplay,rasterFrame}=await termModule('bitmap');
const frame=rasterFrame({width:256,height:128,sample(x,y){
  const i=x+256*y;
  return ((i>>11)<<19) | (((i>>5)&63)<<10) | ((i&31)<<3);
}});
const modes=['reject','password','interactive','telnet','pixels-ssh','pixels-telnet'];
if(process.argv[3])modes.push('timing-ssh','timing-telnet');
for(const mode of modes){
  const telnet=mode.endsWith('telnet');
  const timing=mode.startsWith('timing-');
  async function roundtrip(link) {
    const session=await openRemoteSession(link);
    const display=adaptiveDisplay(session,{request:'auto'});
    const raster=rasterFrame({width:320,height:200,sample(x,y){
      return ((x^y)&255)<<16|(y*7&255)<<8|(x*3&255);
    }});
    for(let i=0;i<=240;i++) {
      if(i)assert.equal((await session.key()).ch,'x');
      raster.pixels[0]=(i&1)?65535:0;
      assert.equal(display.present(raster),'kitty');
    }
    received=true;
    while(!session.closed) await session.key().catch(()=>session.close());
  }
  async function pixels(link) {
    const session=await openRemoteSession(link);
    const {status,features}=inspectClient(link);
    assert.equal(status,'complete');
    assert.equal(features.kittyGraphics,true);
    assert.equal(features.cellWidth,8);
    assert.equal(features.cellHeight,16);
    const display=adaptiveDisplay(session,{request:'auto'});
    session.screen.clear();
    session.screen.put(1,1,'TAF native',{fg:14});
    session.flush();
    assert.equal(display.presentRegion(frame,{x:4,y:3,w:48,h:12,fit:'stretch'}),'kitty');
    const key=await session.key();
    assert.equal(key.ch,'x');
    display.release();
    received=true;
    session.screen.put(1,3,'Echo: '+key.ch,{fg:14});
    session.flush();
    while(!session.closed) await session.key().catch(()=>session.close());
  }
  let received=false,signIn=false;
  const server=createServer(socket=>{
    function onConnect(link){
      assert.equal(link.caps.term,'xterm-kitty');
      assert.equal(link.caps.color,'truecolor');
      assert.deepEqual([link.cols,link.rows],[80,25]);
      if(timing)return roundtrip(link);
      if(mode.startsWith('pixels-'))return pixels(link);
      link.on('resize',dims=>{
        assert.deepEqual(dims,{cols:100,rows:32});
        link.write(Buffer.from('FRAME-2'));
      });
      let bytes=Buffer.alloc(0);
      link.on('data',chunk=>{
        bytes=Buffer.concat([bytes,chunk]);
        if(bytes.length<4)return;
        assert.deepEqual([...bytes],[65,255,0,66]);
        received=true;
        link.write(Buffer.from([71,255,0,84]));
      });
      link.write(Buffer.from('FRAME-1'));
    }
    if(telnet)telnetTransport(socket,{allowPlaintext:true},onConnect);
    else sshTransport(socket,{Server:ssh2.Server,hostKeys:[key],authenticate:async req=>{
      signIn=true;
      if(mode==='interactive'&&req.method!=='keyboard-interactive')return false;
      const pass=req.password??await req.prompt('Password');
      return req.username==='relay'&&pass==='relay';
    }},onConnect);
  });
  server.listen(0,'127.0.0.1');await once(server,'listening');
  try{
    const child=spawn(resolve(process.argv[timing?3:2]),[mode,String(server.address().port),mode==='reject'?'untrusted':fp],{stdio:'inherit',timeout:timing?30000:16000,cwd:timing?process.argv[4]:undefined});
    const [rc]=await once(child,'exit');
    assert.equal(rc,0);
    assert.equal(received,mode!=='reject');
    assert.equal(signIn,mode!=='reject'&&!telnet);
  }finally{server.close();server.closeAllConnections?.()}
}
