import {Encoder,probe,advertised,wrap} from '../indexed/index.mjs'
import {spawn} from 'node:child_process'
import {randomBytes} from 'node:crypto'
import {once} from 'node:events'
import net from 'node:net'
import ssh from 'ssh2'
import WS,{WebSocketServer} from 'ws'
import assert from 'node:assert/strict'

const host='127.0.0.1'
const expected=[]
const e=new Encoder()
let rgb=randomBytes(768),pix=randomBytes(64000)
const packets=[]
function frame(opts){
  const item=e.prepare(rgb,pix,opts)
  const out=Buffer.alloc(256001)
  out[0]=item.seq
  for(let i=0;i<pix.length;i++)out.writeUInt32LE(0xff000000+rgb.readUIntBE(3*pix[i],3),1+i*4)
  packets.push(item.wire)
  expected.push(out)
  item.commit()
  assert.throws(item.commit)
}
frame()
frame()
rgb=randomBytes(768);frame()
const discarded=e.prepare(rgb,randomBytes(64000))
pix=Buffer.concat([pix.subarray(16),randomBytes(16)])
frame()
assert.throws(discarded.commit)
packets.push(wrap(Buffer.from([9,0])))
expected.push(expected.at(-1))
rgb=randomBytes(768);pix=randomBytes(64000);frame({offsets:[]})
for(let i=0;i<26;i++)frame()
assert.equal(expected.at(-1)[0],0)
assert(!advertised('\x1bP>|Other\x1b\\'))
const target=Buffer.concat(expected)
const offer=Buffer.from([255,251,1]),accept=Buffer.from([255,253,1])
async function test(mode){
  const proc=spawn('./build/receiver'+(process.platform==='win32'?'.exe':''))
  const timer=setTimeout(()=>{proc.kill();throw Error(mode+' timeout')},15000)
  const tel=mode==='telnet', ws=mode==='ws'
  const event=ws?'message':'data'
  const send=(socket,data)=>ws?socket.send(Buffer.from(data)):socket.write(data)
  function serve(s){
    let reply=Buffer.alloc(0),started=false
    s.on(event,b=>{
      reply=Buffer.concat([reply,b])
      if(!reply.toString().endsWith('\x1b\\'))return
      if(tel)assert(reply.subarray(0,3).equals(accept))
      assert(advertised(reply.subarray(tel?3:0).toString()))
      assert(!started);started=true
      for(const p of packets)for(let i=0;i<p.length;i+=777)send(s,p.slice(i,i+777))
    })
    if(tel)send(s,offer)
    send(s,probe)
  }
  let server,client,session
  if(ws){
    server=new WebSocketServer({host,port:0})
    server.on('connection',serve)
  }else if(tel)server=net.createServer(serve).listen(0,host)
  else{
    const hostKey=ssh.utils.generateKeyPairSync('ed25519').private
    server=new ssh.Server({hostKeys:[hostKey]},c=>{
      c.on('authentication',a=>a.method==='none'?a.accept():a.reject())
      c.on('ready',()=>c.on('session',ok=>ok().on('shell',open=>serve(open()))))
    }).listen(0,host)
  }
  await once(server,'listening')
  const port=server.address().port
  if(ws)client=new WS('ws://'+host+':'+port)
  else if(tel)client=net.connect(port,host)
  else{
    session=new ssh.Client()
    session.connect({host,port,username:'fixture'})
    await once(session,'ready')
    client=await new Promise((resolve,reject)=>session.shell(false,(err,s)=>err?reject(err):resolve(s)))
  }
  let data='',neg=tel
  proc.stderr.on('data',b=>send(client,b))
  client.on(event,b=>{
    data+=b.toString('latin1')
    if(neg){
      if(data.length<3)return
      assert(Buffer.from(data.slice(0,3),'latin1').equals(offer))
      send(client,accept);neg=false;data=data.slice(3)
    }
    if(data.startsWith(probe)){proc.stdin.write(probe+'\n');data=data.slice(probe.length)}
    for(;;){
      const pos=data.indexOf('m=0;')
      if(pos<0)break
      const end=data.indexOf('\x1b\\',pos)
      if(end<0)break
      proc.stdin.write(data.slice(0,end+2)+'\n')
      data=data.slice(end+2)
    }
  })
  let written=0
  for await(const b of proc.stdout){
    assert(target.subarray(written,written+b.length).equals(b),mode+' mismatch at '+written)
    written+=b.length
    if(written===target.length)proc.stdin.end()
  }
  assert.equal(written,target.length)
  clearTimeout(timer)
  if(ws)client.close();else client.end()
  session?.end();server.close()
  console.log(process.platform,mode,'PASS',expected.length,'snapshots',written,'bytes')
}
for(const mode of ['ssh','telnet','ws'])await test(mode)
