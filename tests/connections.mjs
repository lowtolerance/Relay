// Standalone Node fixtures with disposable, process-local trust. No npm packages.
import assert from 'node:assert/strict'
import {execFileSync,spawn} from 'node:child_process'
import {createHash} from 'node:crypto'
import {once} from 'node:events'
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs'
import net from 'node:net'
import {tmpdir} from 'node:os'
import {join,resolve} from 'node:path'
import tls from 'node:tls'

const exe=resolve(process.argv[2] ?? ('build/connections'+(process.platform==='win32'?'.exe':'')))
const host='127.0.0.1'
const bytes=x=>Buffer.from(x,'latin1')
const sample=bytes('\xff\0\x11\x13OK')
const echo=bytes('A\xff\0B')
function fixture(dnsOnly=false){
  const pem=execFileSync(exe,[dnsOnly?'cert-dns':'cert'],{encoding:'ascii',timeout:15000})
  const offset=pem.indexOf('-----BEGIN PRIVATE KEY-----')
  assert(offset>0,'fixture generation failed')
  return {cert:pem.slice(0,offset),key:pem.slice(offset)}
}
execFileSync(exe,{stdio:'inherit',timeout:15000})
const trusted=fixture(),dnsOnly=fixture(true)
const work=mkdtempSync(join(tmpdir(),'relay-connections-'))

async function test(mode) {
  const wss=mode==='wss',secure=(wss||mode.startsWith('tls')) && mode!=='tls-plain'
  const telnet=mode==='tls-telnet'||mode==='telnet'
  const rejected=mode==='tls-mismatch'||mode==='tls-untrusted'
  const cert=mode==='tls-mismatch'?dnsOnly:trusted
  writeFileSync(join(work,'test.crt'),mode==='tls-untrusted'?dnsOnly.cert:cert.cert)
  let complete=false,connected=false
  const handler=s=>{
    connected=true
    s.on('error',()=>{})
    assert(!rejected,'certificate failure expected')
    if(mode==='tls-plain') {s.end('No TLS');complete=true;return}
    if(mode==='tls-raw')assert.equal(s.servername,'localhost')
    let pending=Buffer.alloc(0)
    let hello=wss||mode.startsWith('rlogin')
    if(telnet) {
      // Split IAC across TLS records. Negotiate size and terminal type.
      s.write(bytes('\xff'))
      setTimeout(()=>s.write(bytes('\xfd\x1f\xff\xfd\x18\xff\xfa\x18\x01\xff\xf0\xff'+sample.toString('latin1'))),10)
    } else if(!hello) s.write(sample)
    s.on('data',chunk=>{
      pending=Buffer.concat([pending,chunk])
      if(hello){
        if(wss){
          const request=pending.toString('ascii')
          if(!request.includes('\r\n\r\n'))return
          assert(request.startsWith('GET /fixture HTTP/1.1\r\n'))
          const key=/Sec-WebSocket-Key: (.+)\r\n/i.exec(request)[1]
          const accept=createHash('sha1').update(key+'258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64')
          const header='HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: '+accept+'\r\n\r\n'
          s.write(Buffer.concat([bytes(header),Buffer.from([130,sample.length]),sample]))
        }else{
          const user=mode==='rlogin-guest'?'guest':'Unit'
          const login=bytes('\0Relay\0'+user+'\0ansi/38400\0')
          if(pending.length<login.length)return
          assert.deepEqual(pending,login)
          if(mode==='rlogin-deny'){complete=true;s.end(bytes('\x01Denied'));return}
          s.write(Buffer.concat([Buffer.from([0]),sample]))
        }
        hello=false;pending=Buffer.alloc(0);return
      }
      if(wss){
        if(pending.length<10)return
        assert.deepEqual(pending.subarray(0,2),Buffer.from([130,132]))
        assert.deepEqual(pending.subarray(6).map((b,i)=>b^pending[2+i%4]),echo)
        s.end(bytes('\x82\x03BYE'))
      } else {
        const expected=telnet?
          bytes('\xff\xfb\x1f\xff\xfa\x1f\0\x50\0\x19\xff\xf0\xff\xfb\x18\xff\xfa\x18\0ansi\xff\xf0A\xff\xff\0B'):echo
        if(pending.length<expected.length)return
        assert.deepEqual(pending,expected)
        s.end('BYE')
      }
      complete=true
    })
  }
  const server=secure?tls.createServer({...cert,minVersion:'TLSv1.2'},handler):net.createServer(handler)
  server.on('tlsClientError',()=>{})
  server.listen(0,host);await once(server,'listening')
  try {
    const child=spawn(exe,[mode,String(server.address().port)],{
      stdio:'inherit',timeout:15000,cwd:work,env:{...process.env,SSL_CERT_FILE:'test.crt'}
    })
    const [status]=await once(child,'exit')
    assert.equal(status,0,mode)
    assert(rejected?!connected:complete,mode+' unexpected server outcome')
  } finally {server.close()}
}
try {
  for(const mode of ['raw','telnet','rlogin','rlogin-guest','rlogin-deny','tls-telnet','tls-raw','wss',
                     'tls-untrusted','tls-mismatch','tls-plain']) await test(mode)
} finally {rmSync(work,{recursive:true,force:true})}
