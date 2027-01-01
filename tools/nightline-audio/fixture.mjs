// Isolated loopback fixture using an existing Nightline checkout's vendored TAF.
// No Nightline server, board database, saved keys, users or settings are loaded.
import {createServer} from 'node:net';
import {once} from 'node:events';
import {fixtureKey} from '../../tests/fixture-key.mjs';
import {randomBytes} from 'node:crypto';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import {resolve} from 'node:path';
import {runPulse} from './adapter.mjs';

const [, , folder, protocol, optin] = process.argv;
if (!folder || !['ssh','telnet'].includes(protocol) || optin!=='--consent')
    throw Error('Usage: node fixture.mjs <Nightline/bbs folder> ssh|telnet --consent');

const source = name => import(pathToFileURL(resolve(folder,'vendor/taf',name+'.js')));
const {openRemoteSession} = await source('term/client');
const {telnetTransport,sshTransport} = await source('transport/'+protocol);
let sshOptions;
if (protocol==='ssh') {
    const {Server,utils} = createRequire(resolve(folder,'package.json'))('ssh2');
    const {key,fp} = fixtureKey(utils);
    const password = randomBytes(14).toString('hex');
    console.log('Ephemeral account relay, password '+password);
    console.log('Host fingerprint '+fp);
    sshOptions = {Server,hostKeys:[key],setupMs:60000,
        authenticate:async request => request.method==='password' &&
            request.username==='relay' && request.password===password};
}
const server = createServer();
server.maxConnections=1;
server.listen(0,'127.0.0.1');
await once(server,'listening');
console.log('Connect once to 127.0.0.1 port '+server.address().port+' over '+protocol+' with Relay audio enabled');
let socket;
try {
    [socket]=await once(server,'connection',{signal:AbortSignal.timeout(90000)});
    server.close();
    socket.on('error',()=>socket.destroy());
    await new Promise((done,fail)=>{
        const guard=setTimeout(()=>socket.destroy(),85000);
        socket.once('close',()=>{clearTimeout(guard);fail(Error('Disconnected before completion'));});
        async function probe(link) {
            try {
                const terminal=await openRemoteSession(link,{detect:false});
                const session={t:link,terminal,binary:callback=>terminal.binary(callback)};
                for (const format of ['module','midi','module','midi']) {
                    const result=await runPulse(session,{consent:true,format});
                    console.log(JSON.stringify(result));
                    if(result.status!=='completed')throw Error('Probe did not complete');
                }
                clearTimeout(guard);
                done();
            }catch(e){fail(e);}
        }
        if(protocol==='ssh')sshTransport(socket,sshOptions,probe);
        else telnetTransport(socket,{allowPlaintext:true},probe);
    });
}finally{
    socket?.destroy();
    if(server.listening)server.close();
}
