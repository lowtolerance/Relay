// Single-use, synthetic-only fixture. Linux listens. Windows makes all
// outbound WAN connections, including the reverse leg for Linux clients.
import {fixture} from './idx-server.mjs'
import net from 'node:net'
import {once} from 'node:events'
import {spawn} from 'node:child_process'
import assert from 'node:assert/strict'
import {createInterface} from 'node:readline'
const [role,peer,baseText]=process.argv.slice(2)
const base=Number(baseText)
assert(['listen','dial'].includes(role)&&net.isIPv4(peer)&&base>=1024&&base<=65529&&Number.isInteger(base))
const loop='127.0.0.1'
const deadline=setTimeout(()=>process.exit(3),150000)
async function listen(host,port,allowed){
  const server=net.createServer({pauseOnConnect:true})
  const pending=[]
  const next=[]
  server.on('connection',s=>{
    s.on('error',()=>s.destroy())
    if(s.remoteAddress!==allowed||pending.length>=1)return s.destroy()
    s.setTimeout(50000,()=>s.destroy())
    if(next.length)next.shift()(s);else pending.push(s)
  })
  server.listen(port,host);await once(server,'listening')
  return {port:server.address().port,close:()=>server.close(),take:()=>pending.shift()||new Promise(r=>next.push(r))}
}
function join(a,b){
  for(const [s,t] of [[a,b],[b,a]]){
    s.setNoDelay(true);s.on('error',()=>t.destroy())
    s.on('close',()=>t.destroy());s.pipe(t)
  }
}
async function client(mode,host,port,pin){
  const child=spawn('./build/idx'+(process.platform==='win32'?'.exe':''),[mode,host,port,pin],{stdio:'inherit'})
  const [rc]=await once(child,'exit')
  assert.equal(rc,0)
}
async function run(){
  const modes=['ssh','telnet','ws']
  const fixtures=await Promise.all(modes.map(fixture))
  if(role==='listen'){
    const ports=await Promise.all(Array.from({length:7},(_,i)=>listen('0.0.0.0',base+i,peer)))
    console.log('READY')
    const ctl=await ports[0].take()
    ctl.write(fixtures[0].pin+'\n')
    const lines=createInterface({input:ctl})[Symbol.asyncIterator]()
    const remotePin=(await lines.next()).value
    for(const [i,f] of fixtures.entries()){
      const incoming=await ports[1+i].take()
      join(incoming,net.connect(f.port,loop))
      assert.equal((await lines.next()).value,'OK')
      const reverse=await ports[i+4].take()
      const local=await listen(loop,0,loop)
      const result=client(modes[i],loop,local.port,remotePin)
      join(await local.take(),reverse)
      await result;local.close();ctl.write('OK\n')
    }
    ports.forEach(p=>p.close());ctl.end()
  }else{
    const ctl=net.connect(base,peer)
    const lines=createInterface({input:ctl})[Symbol.asyncIterator]()
    ctl.write(fixtures[0].pin+'\n')
    const remotePin=(await lines.next()).value
    for(const [i,f] of fixtures.entries()){
      await client(modes[i],peer,base+i+1,remotePin)
      ctl.write('OK\n')
      join(net.connect(base+i+4,peer),net.connect(f.port,loop))
      assert.equal((await lines.next()).value,'OK')
    }
    ctl.end()
  }
  fixtures.forEach(f=>f.server.close())
  clearTimeout(deadline)
}
run().catch(e=>{console.error(e);process.exit(1)})
