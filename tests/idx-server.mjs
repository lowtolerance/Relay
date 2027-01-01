import {Encoder,probe,advertised} from '../indexed/index.mjs'
import ssh from 'ssh2'
import {WebSocketServer} from 'ws'
import net from 'node:net'
import {once} from 'node:events'
import {spawn} from 'node:child_process'
import {createHash} from 'node:crypto'
import assert from 'node:assert/strict'
import https from 'node:https'
import {readFileSync} from 'node:fs'
const host='127.0.0.1'
const key=ssh.utils.generateKeyPairSync('ed25519')
const pin='SHA256:'+createHash('sha256').update(ssh.utils.parseKey(key.private).getPublicSSH()).digest('base64').replace(/=+$/,'')
const enc=new Encoder()
const packets=Array.from({length:32},(_,i)=>{
  const palette=Buffer.alloc(768),plane=Buffer.alloc(64000)
  for(let v=0;v<256;v++)palette.set([v^i,255-v,v],v*3)
  for(let j=0;j<64000;j++)plane[j]=(j*37+Math.floor(j/320)*11+i*7)&255
  const item=enc.prepare(palette,plane);item.commit();return item.wire
})
export function serve(mode,s){
  const ws=mode.startsWith('ws'),tel=mode==='telnet'
  let data='',i=0,started=false
  s.on('error',()=>{})
  const send=v=>ws?s.send(Buffer.from(v)):s.write(v)
  s.on(ws?'message':'data',b=>{
    data+=b.toString('latin1')
    if(!started){
      const start=data.indexOf('\x1bP')
      if(start===-1||!advertised(data.slice(start)))return
      started=true
    }else if(!data.includes('ACK'+(i-1)+'!'))return
    data=''
    if(i===32)return
    const wire=packets[i++]
    if(ws){
      s.send(Buffer.from(wire.slice(0,13)),{fin:false})
      s.ping('idx')
      s.send(Buffer.from(wire.slice(13)),{fin:true})
    }else send(wire)
  })
  if(tel)send(Buffer.from([255,251,1]))
  send(probe)
}
export async function fixture(mode){
  let server
  if(mode==='ssh'){
    server=new ssh.Server({hostKeys:[key.private]},c=>{
      c.on('error',()=>{})
      c.on('authentication',a=>a.method==='none'&&a.username==='fixture'?a.accept():a.reject())
      c.on('ready',()=>c.on('session',ok=>ok().on('pty',a=>a()).on('env',a=>a?.()).on('shell',a=>serve(mode,a()))))
    }).listen(0,host)
  }else if(mode==='telnet')server=net.createServer(s=>serve(mode,s)).listen(0,host)
  else{
    const tls=mode==='wss'?https.createServer({key:readFileSync('build/localhost.key'),cert:readFileSync('build/localhost.crt')}):null
    const w=new WebSocketServer({...(tls?{server:tls}:{host,port:0}),path:'/idx',maxPayload:4096})
    w.on('connection',s=>serve(mode,s))
    server=tls?tls.listen(0,host):w
  }
  await once(server,'listening')
  return {server,pin,port:server.address().port}
}
if(process.argv[1].endsWith('idx-server.mjs')){
  for(const mode of process.argv.slice(2).length?process.argv.slice(2):['ssh','telnet','ws']){
    const {server,pin,port}=await fixture(mode)
    const child=spawn('./build/idx'+(process.platform==='win32'?'.exe':''),[mode,host,port,pin],{stdio:'inherit'})
    const [status]=await once(child,'exit')
    server.close()
    assert.equal(status,0)
  }
}
