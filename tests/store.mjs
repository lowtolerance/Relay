// Run in the Relay checkout. Only the fixture generator needs JS and checkouts.
import {mkdirSync,writeFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
const load=(dir,p)=>import(pathToFileURL(resolve(dir,p)));
const {createStoreHost,frameStore}=await load(process.env.TAF||'../TAF','src/store/index.js');
const {chatView}=await load(process.env.NIGHTLINE||'../Nightline','bbs/src/chat/store-view.js');
const host=createStoreHost({epoch:'fixture',verifyEvery:1});
const log=Array.from({length:200},(_,i)=>({h:'A',at:0,t:'History line '+i}));
const room=host.scope('chat/main',{topic:'value',online:'value',who:'map',log:{list:200}},
  {topic:'Joined',online:200,who:{a:{h:'Ada'}},log});
const me=host.scope('me/1',{draft:'value',h:'value'},{h:'You',draft:''});
const lines=[];
let blocked=false;
const link=host.connect({allow:()=>true,write(t){lines.push(frameStore(t));return !blocked;}});
const hash=host.view(chatView);
link.subscribe('chat/main');link.subscribe('me/1');
link.show(hash,{room:'chat/main',me:'me/1'});
lines.push(frameStore(JSON.stringify(['V',hash])));
link.receive(JSON.stringify(['V',hash]));
room.commit(tx=>{
  tx.patch('who','a',{typing:true});
  tx.append('log',{h:'Ada',at:3660000,t:'hello "world" \\ 雪 🌲\x1b[2J'});
});
me.set('draft','writing');
room.set('topic','Good frame');
lines[lines.length-1]=lines.at(-1).replace('Good frame','Bad frame');
link.receive('["r",1]');
blocked=true;
room.remove('who','a');
room.set('topic','Merged');
room.put('who','b',{h:'Bea'});
blocked=false;link.drain();
link.unsubscribe('me/1');link.unsubscribe('chat/main');
mkdirSync('build',{recursive:true});
writeFileSync('build/store.txt',lines.join('\n')+'\n');
